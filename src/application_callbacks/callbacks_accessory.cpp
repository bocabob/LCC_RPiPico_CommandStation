/*
 * callbacks_accessory.cpp -- the DCC gateway: well-known LCC DCC accessory events -> DCC basic and
 * extended accessory packets. The encoding, the settings and the cross-core design are in
 * callbacks_accessory.h.
 *
 * Not vendored/protected; this is CommandStation's own application code.
 */

#include "callbacks_accessory.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#include "Arduino.h"

#include "../openlcb/openlcb_application.h"
#include "../openlcb/openlcb_defines.h"     // EVENT_ID_DCC_ACCESSORY_ACTIVATE / _DEACTIVATE
#include "../dcc/dcc_application_command_station_packet.h"
#include "../dcc/dcc_application_command_station_main_track.h"
#include "../config/config_mem_layout.h"    // CSCFG_GATEWAY_*, CSCFG_MAP_OFF_*
#include "callbacks_power.h"
#include "callbacks_accy_map.h"             // the Accessory Map follows every command (Phase 19b)

// 2048 outputs x 2 directions. The consumed-event callback sees every event the node consumes
// (the power events too), so each space's bounds are checked here.
#define ACCY_EVENTS_PER_SPACE    4096
#define ACCY_OUTPUTS             2048

// Extended accessories: 2048 packet addresses x 256 aspects (callbacks_accessory.h). The library's
// EVENT_ID_DCC_EXTENDED_ACCESSORY_CMD_SPACE ends in FF, so the space's base is written out here.
#define ACCY_EXT_BASE            0x0101020001000000ULL
#define ACCY_EXT_EVENTS          (2048UL * 256UL)
#define ACCY_EXT_ADDRESSES       2048

// Scheduler duplicate-combining keys: one per basic output, one per extended address, clear of
// every locomotive address (a long address is at most 10239). Only used to combine; the RailCom
// code takes the address from the packet bytes, not from this key.
#define ACCY_SCHEDULER_KEY(output)       ((uint16_t) (0xC000u | (output)))
#define ACCY_EXT_SCHEDULER_KEY(address)  ((uint16_t) (0xC800u | (address)))

// ---- Core 0 -> Core 1 command ring (callbacks_accessory.h, "Cross-core design") --------------

#define ACCY_QUEUE_DEPTH   32   // a power of two: a JMRI route throwing many turnouts at once

typedef struct {

    uint16_t output;        // basic: the output 0..2047; extended: the packet address 0..2047
    uint8_t closed;         // basic: 1 closed/normal, 0 thrown/reversed
    uint8_t activate;       // basic: 1 switch, 0 off
    uint8_t extended;       // 1: an extended accessory (signal aspect) command
    uint8_t aspect;         // extended: the aspect 0..255
    uint8_t off_rule;       // basic: CSCFG_MAP_OFF_* -- the mode decides, except for a mapped line's own choice
    uint32_t received_ms;   // millis() when the event arrived, for the queue time limit

} accy_command_t;

static accy_command_t _queue[ACCY_QUEUE_DEPTH];
static volatile uint32_t _queue_head = 0;   // next entry to write: Core 0 only
static volatile uint32_t _queue_tail = 0;   // next entry to send: Core 1 only

// ---- Settings: written by Core 0, read by Core 1 (single aligned values) ----------------------

static volatile uint8_t _mode = CSCFG_GATEWAY_ON_PULSE;
static volatile uint16_t _pulse_ms = CSCFG_GATEWAY_PULSE_DEFAULT_MS;
static volatile uint8_t _queue_limit_s = CSCFG_GATEWAY_QUEUE_DEFAULT_S;

// ---- Core 1: off packets waiting for their pulse time -----------------------------------------

#define ACCY_PENDING_OFFS   16

typedef struct {

    bool used;
    uint16_t output;
    uint8_t closed;
    uint32_t due_ms;

} accy_pending_off_t;

static accy_pending_off_t _pending[ACCY_PENDING_OFFS];

// ---- Counters (each written by one core only) ---------------------------------------------------

static openlcb_node_t *_node = NULL;

static volatile uint32_t _received = 0;          // Core 0 (basic and extended)
static volatile uint32_t _received_ext = 0;      // Core 0: of which extended
static volatile uint32_t _ignored_off = 0;       // Core 0: gateway set to off
static volatile uint32_t _dropped_power = 0;     // Core 0: track off and no queueing
static volatile uint32_t _dropped_full = 0;      // Core 0: ring full
static volatile uint32_t _from_screen = 0;       // Core 0: keypad commands put on the ring
static volatile uint32_t _from_map = 0;          // Core 0: Accessory Map commands, LCC and screen, taken
static volatile uint32_t _sent = 0;              // Core 1: switch/off commands handed to the scheduler
static volatile uint32_t _offs_sent = 0;         // Core 1: pulse-time off packets
static volatile uint32_t _dropped_stale = 0;     // Core 1: waited past the queue time limit
static volatile uint32_t _dropped_offs = 0;      // Core 1: off packet moot (track off) or no room
static volatile uint32_t _scheduler_busy = 0;    // Core 1: no free scheduler slot, retried

// ---- Helpers --------------------------------------------------------------------------------------

static void _print_dotted_hex(uint64_t value, int byte_count) {

  for (int i = byte_count - 1; i >= 0; i--) {

    uint8_t b = (uint8_t) (value >> (i * 8));

    if (b < 0x10) {

      Console.print('0');

    }

    Console.print(b, HEX);

    if (i > 0) {

      Console.print('.');

    }

  }
}

static void _print_command(uint16_t output, bool closed, bool activate) {

  Console.print(F("accessory "));
  Console.print(output + 1);
  Console.print(F(" (board "));
  Console.print(output >> 2);
  Console.print(F(" port "));
  Console.print(output & 3);
  Console.print(F(") "));
  Console.print(closed ? F("closed") : F("thrown"));
  Console.print(activate ? F("") : F(", off"));
}

// Core 1. Builds and schedules one basic accessory packet; false if the scheduler had no room.
static bool _send(uint16_t output, bool closed, bool activate) {

  dcc_packet_t packet;

  // output_pair is the packet's DDD field: the two port bits, then the direction bit.
  uint8_t output_pair = (uint8_t) (((output & 0x03) << 1) | (closed ? 1 : 0));

  if (!DccApplicationCommandStationPacket_load_accessory_basic(&packet, (uint16_t) (output >> 2), output_pair, activate)) {

    return true;   // cannot happen for output < 2048; nothing to retry

  }

  return DccApplicationCommandStationMainTrack_send_packet(&packet, ACCY_SCHEDULER_KEY(output), DCC_TAG_ACCESSORY, DCC_PRIORITY_ACCESSORY);
}

static void _print_extended(uint16_t address, uint8_t aspect) {

  Console.print(F("extended accessory, packet address "));
  Console.print(address);

  if (address >= 4) {

    Console.print(F(" (user address "));
    Console.print(address - 3);
    Console.print(F(")"));

  }

  Console.print(F(", aspect "));
  Console.print(aspect);

  // The packet's bytes, checksum included, so the encoding can be checked without a signal
  // decoder (the user, 2026-10-10: the bench has only a basic accessory decoder). Building it
  // only fills a struct, so either core may.
  dcc_packet_t packet;

  if (DccApplicationCommandStationPacket_load_accessory_extended(&packet, address, aspect)) {

    Console.print(F(" [DCC"));

    for (uint8_t i = 0; i < packet.byte_count && i < DCC_PACKET_MAX_BYTES; i++) {

      Console.print(packet.data[i] < 0x10 ? F(" 0") : F(" "));
      Console.print(packet.data[i], HEX);

    }

    Console.print(F("]"));

  }
}

// Core 1. Builds and schedules one extended accessory packet; false if the scheduler had no room.
static bool _send_extended(uint16_t address, uint8_t aspect) {

  dcc_packet_t packet;

  if (!DccApplicationCommandStationPacket_load_accessory_extended(&packet, address, aspect)) {

    return true;   // cannot happen for address < 2048; nothing to retry

  }

  return DccApplicationCommandStationMainTrack_send_packet(&packet, ACCY_EXT_SCHEDULER_KEY(address), DCC_TAG_ACCESSORY, DCC_PRIORITY_ACCESSORY);
}

// Core 1. Schedules the off packet for an output, replacing one already waiting for it -- a
// newer switch command must not be cut short by the older one's off packet.
static void _schedule_off(uint16_t output, bool closed, uint32_t now) {

  int free_slot = -1;

  for (int i = 0; i < ACCY_PENDING_OFFS; i++) {

    if (_pending[i].used && _pending[i].output == output) {

      free_slot = i;
      break;

    }

    if (!_pending[i].used && free_slot < 0) {

      free_slot = i;

    }

  }

  if (free_slot < 0) {

    _dropped_offs = _dropped_offs + 1;
    return;

  }

  _pending[free_slot].used = true;
  _pending[free_slot].output = output;
  _pending[free_slot].closed = closed ? 1 : 0;
  _pending[free_slot].due_ms = now + _pulse_ms;
}

// Core 1. Sends one command now (the track is on); true when done with it. off_rule: whether an
// off packet follows a switch command (CSCFG_MAP_OFF_*; as the mode, except for a mapped line).
static bool _carry_out(uint16_t output, bool closed, bool activate, uint32_t now, uint8_t off_rule) {

  if (!_send(output, closed, activate)) {

    _scheduler_busy = _scheduler_busy + 1;
    return false;

  }

  _sent = _sent + 1;

  bool off = (off_rule == CSCFG_MAP_OFF_ALWAYS) || (off_rule == CSCFG_MAP_OFF_AS_MODE && _mode == CSCFG_GATEWAY_ON_PULSE);

  if (activate) {

    if (off) {

      _schedule_off(output, closed, now);

    }

  } else {

    // An explicit off: any pulse-time off still waiting for this output is now redundant.
    for (int i = 0; i < ACCY_PENDING_OFFS; i++) {

      if (_pending[i].used && _pending[i].output == output) {

        _pending[i].used = false;

      }

    }

  }

  return true;
}

// ---- Core 0 ------------------------------------------------------------------------------------

// Core 0. Publishes one command on the ring; false (counted) when the ring is full. Both of its
// callers, the LCC event handler and the keypad, run in loop(), so the ring keeps one producer.
static bool _enqueue(uint16_t output, bool closed, bool activate, bool extended, uint8_t aspect, uint8_t off_rule) {

  uint32_t head = _queue_head;

  if (head - _queue_tail >= ACCY_QUEUE_DEPTH) {

    _dropped_full = _dropped_full + 1;
    return false;

  }

  accy_command_t *entry = &_queue[head % ACCY_QUEUE_DEPTH];
  entry->output = output;
  entry->closed = closed ? 1 : 0;
  entry->activate = activate ? 1 : 0;
  entry->extended = extended ? 1 : 0;
  entry->aspect = aspect;
  entry->off_rule = off_rule;
  entry->received_ms = millis();

  __sync_synchronize();   // the entry's fields must be visible before the index that publishes it
  _queue_head = head + 1;

  return true;
}

static bool _from_lcc(uint16_t output, bool closed, bool activate, bool extended, uint8_t aspect, uint8_t off_rule);

void CallbacksAccessory_initialize(openlcb_node_t *command_station_node) {

  _node = command_station_node;

  if (!_node) {

    Console.println(F("CallbacksAccessory_initialize: no node -- DCC gateway NOT active"));
    return;

  }

  bool ok = OpenLcbApplication_register_consumer_range(_node, EVENT_ID_DCC_ACCESSORY_ACTIVATE, EVENT_RANGE_COUNT_4096)
         && OpenLcbApplication_register_consumer_range(_node, EVENT_ID_DCC_ACCESSORY_DEACTIVATE, EVENT_RANGE_COUNT_4096)
         && OpenLcbApplication_register_consumer_range(_node, ACCY_EXT_BASE, EVENT_RANGE_COUNT_524288);

  if (!ok) {

    Console.println(F("CallbacksAccessory_initialize: consumer range registration FAILED (list full?) -- DCC gateway may not be announced"));

  }
}

void CallbacksAccessory_apply_settings(uint8_t mode, uint16_t pulse_ms, uint8_t queue_limit_s) {

  _mode = mode;
  _pulse_ms = pulse_ms;
  _queue_limit_s = queue_limit_s;
}

void CallbacksAccessory_on_consumed_event_pcer(openlcb_node_t *openlcb_node, uint16_t index, event_id_t *event_id, event_payload_t *payload) {

  (void) index;
  (void) payload;

  if (openlcb_node != _node || !event_id) {

    return;

  }

  event_id_t event = *event_id;
  bool activate = false;
  bool extended = false;
  uint32_t offset;

  if (event >= ACCY_EXT_BASE && event < ACCY_EXT_BASE + ACCY_EXT_EVENTS) {

    extended = true;
    offset = (uint32_t) (event - ACCY_EXT_BASE);

  } else if (event >= EVENT_ID_DCC_ACCESSORY_ACTIVATE && event < EVENT_ID_DCC_ACCESSORY_ACTIVATE + ACCY_EVENTS_PER_SPACE) {

    activate = true;
    offset = (uint32_t) (event - EVENT_ID_DCC_ACCESSORY_ACTIVATE);

  } else if (event >= EVENT_ID_DCC_ACCESSORY_DEACTIVATE && event < EVENT_ID_DCC_ACCESSORY_DEACTIVATE + ACCY_EVENTS_PER_SPACE) {

    activate = false;
    offset = (uint32_t) (event - EVENT_ID_DCC_ACCESSORY_DEACTIVATE);

  } else {

    return;   // not an accessory event (e.g. the power events, handled by callbacks_power)

  }

  // Basic: the output and the direction. Extended: the packet address and the aspect.
  uint16_t output = extended ? (uint16_t) ((offset >> 8) & (ACCY_EXT_ADDRESSES - 1)) : (uint16_t) (offset >> 1);
  bool closed = !extended && (offset & 1) != 0;
  uint8_t aspect = extended ? (uint8_t) (offset & 0xFF) : 0;

  _received = _received + 1;

  if (extended) {

    _received_ext = _received_ext + 1;

  }

  // Heard, whatever the mode: the map's lines for this accessory take its state. A switch command or
  // an aspect; an off packet changes no state.
  if (activate || extended) {

    CallbacksAccyMap_note(output, extended, closed, aspect);

  }

  if (_mode == CSCFG_GATEWAY_OFF) {

    _ignored_off = _ignored_off + 1;
    return;

  }

  Console.print(F("LCC DCC gateway: "));
  _from_lcc(output, closed, activate, extended, aspect, CSCFG_MAP_OFF_AS_MODE);
}

// Core 0. A command from an LCC event, well-known or mapped, after the mode check: the queue rule
// applies. The caller has printed where it came from; this prints the command and what became of it.
static bool _from_lcc(uint16_t output, bool closed, bool activate, bool extended, uint8_t aspect, uint8_t off_rule) {

  if (extended) {

    _print_extended(output, aspect);

  } else {

    _print_command(output, closed, activate);

  }

  // No queueing and no power: drop it now rather than let it wait.
  if (_queue_limit_s == 0 && !CallbacksPower_any_district_on()) {

    _dropped_power = _dropped_power + 1;
    Console.println(F(" -- DROPPED, no track is on (main track or booster)"));
    return false;

  }

  if (!_enqueue(output, closed, activate, extended, aspect, off_rule)) {

    Console.println(F(" -- DROPPED, queue full"));
    return false;

  }

  Console.println(CallbacksPower_any_district_on() ? F("") : F(" -- queued, no track is on (main track or booster)"));
  return true;
}

// Core 0. The station's own command (the keypad, a mapped line from the screen or the console),
// treated as the console's `accy` treats one: whatever the mode, refused with no track on (Phase 16: the main track or a booster).
// The caller has printed where it came from. A command taken is noted for the map.
static accy_screen_result_t _from_station(uint16_t output, bool closed, bool extended, uint8_t aspect, uint8_t off_rule) {

  if (extended) {

    _print_extended(output, aspect);

  } else {

    _print_command(output, closed, true);

  }

  if (!CallbacksPower_any_district_on()) {

    Console.println(F(" -- not sent, no track is on (main track or booster)"));
    return ACCY_SCREEN_TRACK_OFF;

  }

  if (!_enqueue(output, closed, true, extended, aspect, off_rule)) {

    Console.println(F(" -- DROPPED, queue full"));
    return ACCY_SCREEN_QUEUE_FULL;

  }

  Console.println();
  CallbacksAccyMap_note(output, extended, closed, aspect);
  return ACCY_SCREEN_SENT;
}

accy_screen_result_t CallbacksAccessory_screen_command(uint16_t accessory, bool closed) {

  if (accessory < 1 || accessory > ACCY_OUTPUTS) {

    return ACCY_SCREEN_BAD_ADDRESS;

  }

  Console.print(F("Keypad: "));
  accy_screen_result_t result = _from_station((uint16_t) (accessory - 1), closed, false, 0, CSCFG_MAP_OFF_AS_MODE);

  if (result == ACCY_SCREEN_SENT) {

    _from_screen = _from_screen + 1;

  }

  return result;
}

accy_screen_result_t CallbacksAccessory_screen_extended(uint16_t address, uint8_t aspect) {

  if (address >= ACCY_EXT_ADDRESSES) {

    return ACCY_SCREEN_BAD_ADDRESS;

  }

  Console.print(F("Keypad: "));
  accy_screen_result_t result = _from_station(address, false, true, aspect, CSCFG_MAP_OFF_AS_MODE);

  if (result == ACCY_SCREEN_SENT) {

    _from_screen = _from_screen + 1;

  }

  return result;
}

bool CallbacksAccessory_map_lcc(const char *source, uint16_t wire, bool extended, bool closed, uint8_t aspect, uint8_t off_rule) {

  if (wire >= ACCY_OUTPUTS) {

    return false;

  }

  CallbacksAccyMap_note(wire, extended, closed, aspect);   // heard, whatever the mode

  if (_mode == CSCFG_GATEWAY_OFF) {

    _ignored_off = _ignored_off + 1;
    return false;

  }

  Console.print(source);
  Console.print(F(": "));

  if (!_from_lcc(wire, closed, true, extended, aspect, off_rule)) {

    return false;

  }

  _from_map = _from_map + 1;
  return true;
}

accy_screen_result_t CallbacksAccessory_map_screen(const char *source, uint16_t wire, bool extended, bool closed, uint8_t aspect, uint8_t off_rule) {

  if (wire >= ACCY_OUTPUTS) {

    return ACCY_SCREEN_BAD_ADDRESS;

  }

  Console.print(source);
  Console.print(F(": "));
  accy_screen_result_t result = _from_station(wire, closed, extended, aspect, off_rule);

  if (result == ACCY_SCREEN_SENT) {

    _from_map = _from_map + 1;

  }

  return result;
}

event_id_t CallbacksAccessory_basic_event(uint16_t accessory, bool closed) {

  if (accessory < 1 || accessory > ACCY_OUTPUTS) {

    return 0;

  }

  return EVENT_ID_DCC_ACCESSORY_ACTIVATE + (uint32_t) (accessory - 1) * 2 + (closed ? 1 : 0);
}

event_id_t CallbacksAccessory_extended_event(uint16_t address, uint8_t aspect) {

  if (address >= ACCY_EXT_ADDRESSES) {

    return 0;

  }

  return ACCY_EXT_BASE + ((uint32_t) address << 8) + aspect;
}

// ---- Core 1 ------------------------------------------------------------------------------------

void CallbacksAccessory_dcc_run(void) {

  uint32_t now = millis();
  bool track_on = CallbacksPower_any_district_on();

  // Off packets whose pulse time is up.
  for (int i = 0; i < ACCY_PENDING_OFFS; i++) {

    if (!_pending[i].used || (int32_t) (now - _pending[i].due_ms) < 0) {

      continue;

    }

    if (!track_on) {

      _pending[i].used = false;   // moot: no track is powered
      _dropped_offs = _dropped_offs + 1;

    } else if (_send(_pending[i].output, _pending[i].closed != 0, false)) {

      _pending[i].used = false;
      _offs_sent = _offs_sent + 1;

    } else {

      _scheduler_busy = _scheduler_busy + 1;   // try again next pass

    }

  }

  // Queued commands, in order.
  uint32_t tail = _queue_tail;
  uint32_t head = _queue_head;

  __sync_synchronize();   // do not read an entry before having seen the index that published it

  uint32_t limit_ms = (uint32_t) _queue_limit_s * 1000u;

  while (tail != head) {

    accy_command_t *entry = &_queue[tail % ACCY_QUEUE_DEPTH];

    // Stale: waited longer than the limit (with 0, anything that got queued before the track
    // went off counts as stale once it is off).
    bool stale = (now - entry->received_ms) > limit_ms;

    if (!track_on) {

      if (stale) {

        _dropped_stale = _dropped_stale + 1;
        tail++;
        continue;

      }

      break;   // wait for the power, keeping the order

    }

    if (stale && limit_ms != 0) {

      _dropped_stale = _dropped_stale + 1;
      tail++;
      continue;

    }

    if (entry->extended) {

      if (!_send_extended(entry->output, entry->aspect)) {

        _scheduler_busy = _scheduler_busy + 1;
        break;   // no scheduler slot free: try again next pass

      }

      _sent = _sent + 1;

    } else if (!_carry_out(entry->output, entry->closed != 0, entry->activate != 0, now, entry->off_rule)) {

      break;   // no scheduler slot free: try again next pass

    }

    tail++;

  }

  __sync_synchronize();   // done with the entries before handing their space back
  _queue_tail = tail;
}

// ---- Serial console (Core 1) --------------------------------------------------------------------

void CallbacksAccessory_print_status(void) {

  Console.print(F("  DCC gateway: "));

  switch (_mode) {

    case CSCFG_GATEWAY_ON_PULSE:

      Console.print(F("on, off packet "));
      Console.print(_pulse_ms);
      Console.print(F(" ms after each switch command"));
      break;

    case CSCFG_GATEWAY_ON_NO_OFF:

      Console.print(F("on, no off packet"));
      break;

    default:

      Console.print(F("OFF (accessory events ignored)"));
      break;

  }

  Console.println();
  Console.print(F("  while no track is on (main track or booster): "));

  if (_queue_limit_s == 0) {

    Console.println(F("commands are dropped"));

  } else {

    Console.print(F("commands wait up to "));
    Console.print(_queue_limit_s);
    Console.println(F(" s"));

  }

  Console.print(F("  received "));
  Console.print(_received);
  Console.print(F(" ("));
  Console.print(_received_ext);
  Console.print(F(" extended), from the keypad "));
  Console.print(_from_screen);
  Console.print(F(", from the Accessory Map "));
  Console.print(_from_map);
  Console.print(F(", sent "));
  Console.print(_sent);
  Console.print(F(" + "));
  Console.print(_offs_sent);
  Console.print(F(" off packets, waiting "));
  Console.println((uint32_t) (_queue_head - _queue_tail));

  Console.print(F("  ignored (gateway off) "));
  Console.print(_ignored_off);
  Console.print(F(", dropped: track off "));
  Console.print(_dropped_power);
  Console.print(F(", stale "));
  Console.print(_dropped_stale);
  Console.print(F(", queue full "));
  Console.print(_dropped_full);
  Console.print(F(", off packets "));
  Console.print(_dropped_offs);
  Console.print(F("; scheduler busy (retried) "));
  Console.println(_scheduler_busy);
}

void CallbacksAccessory_print_events(uint16_t accessory) {

  if (accessory < 1 || accessory > ACCY_OUTPUTS) {

    Console.println(F("  accessory number must be 1 to 2048"));
    return;

  }

  uint16_t output = (uint16_t) (accessory - 1);

  Console.print(F("  accessory "));
  Console.print(accessory);
  Console.print(F(" = board "));
  Console.print(output >> 2);
  Console.print(F(" port "));
  Console.println(output & 3);

  Console.print(F("    closed: "));
  _print_dotted_hex(EVENT_ID_DCC_ACCESSORY_ACTIVATE + (uint32_t) output * 2 + 1, 8);
  Console.print(F("   off: "));
  _print_dotted_hex(EVENT_ID_DCC_ACCESSORY_DEACTIVATE + (uint32_t) output * 2 + 1, 8);
  Console.println();

  Console.print(F("    thrown: "));
  _print_dotted_hex(EVENT_ID_DCC_ACCESSORY_ACTIVATE + (uint32_t) output * 2, 8);
  Console.print(F("   off: "));
  _print_dotted_hex(EVENT_ID_DCC_ACCESSORY_DEACTIVATE + (uint32_t) output * 2, 8);
  Console.println();
}

bool CallbacksAccessory_console_command(uint16_t accessory, bool closed) {

  if (accessory < 1 || accessory > ACCY_OUTPUTS) {

    Console.println(F("  accessory number must be 1 to 2048"));
    return false;

  }

  if (!CallbacksPower_any_district_on()) {

    Console.println(F("  no track is on (main track or booster) -- not sent"));
    return false;

  }

  uint16_t output = (uint16_t) (accessory - 1);

  Console.print(F("  "));
  _print_command(output, closed, true);

  if (!_carry_out(output, closed, true, millis(), CSCFG_MAP_OFF_AS_MODE)) {

    Console.println(F(" -- scheduler busy, not sent"));
    return false;

  }

  Console.println(F(" -- sent"));
  return true;
}

bool CallbacksAccessory_console_extended(uint16_t address, uint8_t aspect) {

  if (address >= ACCY_EXT_ADDRESSES) {

    Console.println(F("  extended accessory packet address must be 0 to 2047"));
    return false;

  }

  Console.print(F("  "));
  _print_extended(address, aspect);
  Console.println();

  Console.print(F("    its LCC event: "));
  _print_dotted_hex(ACCY_EXT_BASE + ((uint32_t) address << 8) + aspect, 8);
  Console.println();

  if (!CallbacksPower_any_district_on()) {

    Console.println(F("  no track is on (main track or booster) -- not sent"));
    return false;

  }

  if (!_send_extended(address, aspect)) {

    _scheduler_busy = _scheduler_busy + 1;
    Console.println(F("  scheduler busy, not sent"));
    return false;

  }

  _sent = _sent + 1;
  Console.println(F("  sent"));
  return true;
}
