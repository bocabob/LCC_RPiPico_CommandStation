/*
 * callbacks_accy_map.cpp -- the Accessory Map. See callbacks_accy_map.h.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "callbacks_accy_map.h"
#include "../console_out.h"

#include "Arduino.h"

#include "../openlcb/openlcb_application.h"
#include "../openlcb/openlcb_defines.h"     // RUNSTATE_RUN
#include "callbacks_power.h"
#include "callbacks_turnouts.h"

static openlcb_node_t *_node = NULL;

static uint8_t _state[CSCFG_MAP_LINES];        // ACCY_MAP_*
static volatile uint32_t _generation = 1;

// The station's own reports waiting for the bus, oldest first, each with the line that sent it.
static event_id_t _events[ACCY_MAP_EVENT_QUEUE];
static int16_t _events_from[ACCY_MAP_EVENT_QUEUE];
static uint8_t _events_queued = 0;

static bool _refreshing = false;
static uint8_t _refresh_next = 0;
static uint32_t _refresh_last_ms = 0;
static bool _track_was_on = false;

static bool _learning = false;
static bool _learned = false;
static event_id_t _learned_event = 0;

// The console's `accy map <line> a|b`: Core 1 writes the value, then the line; Core 0 takes both.
static volatile int16_t _request_line = -1;
static volatile uint8_t _request_b = 0;

// ---- Helpers --------------------------------------------------------------------------------------

static uint16_t _number(const config_map_line_t *line) {

  return (uint16_t) ((line->number_be[0] << 8) | line->number_be[1]);
}

static void _changed(void) {

  _generation = _generation + 1;
}

// The fast clock's events (Broadcast Time, the well-known clocks 01.01.00.00.01.0x): a generator
// sends one every fast minute, so Learn would take the clock instead of the button pressed.
static bool _is_clock_event(event_id_t event_id) {

  return (event_id >> 24) == 0x0101000001ULL;
}

static void _print_event(event_id_t event_id) {

  if (event_id == 0) {

    Console.print(F("(none)"));
    return;

  }

  for (int i = 7; i >= 0; i--) {

    uint8_t b = (uint8_t) (event_id >> (i * 8));

    if (b < 0x10) {

      Console.print('0');

    }

    Console.print(b, HEX);

    if (i > 0) {

      Console.print('.');

    }

  }
}

// Every usable line (but except_line) listening for this event sends its value, with the LCC rules.
static void _match(event_id_t event_id, int16_t except_line) {

  if (event_id == 0) {

    return;

  }

  for (int i = 0; i < CSCFG_MAP_LINES; i++) {

    if (i == except_line || !CallbacksAccyMap_usable((uint8_t) i)) {

      continue;

    }

    const config_map_line_t *line = ConfigMemHelper_map_line((uint8_t) i);
    bool a = CallbacksAccyMap_event(line->event_a) == event_id;
    bool b = !a && CallbacksAccyMap_event(line->event_b) == event_id;

    if (!a && !b) {

      continue;

    }

    char source[32];
    snprintf(source, sizeof(source), "Accessory map line %d", i + 1);

    CallbacksAccessory_map_lcc(source, CallbacksAccyMap_wire(line), line->kind == CSCFG_MAP_KIND_EXTENDED, a,
                               a ? line->aspect_a : line->aspect_b, line->off_packet);

  }
}

// ---- Core 0 ---------------------------------------------------------------------------------------

void CallbacksAccyMap_initialize(openlcb_node_t *command_station_node) {

  _node = command_station_node;
}

void CallbacksAccyMap_on_pc_event_report(openlcb_node_t *openlcb_node, event_id_t *event_id) {

  if (openlcb_node != _node || !_node || !event_id) {

    return;

  }

  if (_learning && !_is_clock_event(*event_id)) {

    _learned_event = *event_id;
    _learned = true;
    _learning = false;
    _changed();

  }

  _match(*event_id, -1);
}

void CallbacksAccyMap_own_report(event_id_t event_id, int16_t except_line) {

  if (!_node) {

    return;

  }

  CallbacksAccessory_on_consumed_event_pcer(_node, 0, &event_id, NULL);   // it checks for its own event spaces
  CallbacksTurnouts_on_pc_event_report(_node, &event_id);
  _match(event_id, except_line);
}

void CallbacksAccyMap_note(uint16_t wire, bool extended, bool closed, uint8_t aspect) {

  for (int i = 0; i < CSCFG_MAP_LINES; i++) {

    if (!CallbacksAccyMap_usable((uint8_t) i)) {

      continue;

    }

    const config_map_line_t *line = ConfigMemHelper_map_line((uint8_t) i);

    if ((line->kind == CSCFG_MAP_KIND_EXTENDED) != extended || CallbacksAccyMap_wire(line) != wire) {

      continue;

    }

    uint8_t state;

    if (!extended) {

      state = closed ? ACCY_MAP_A : ACCY_MAP_B;

    } else if (aspect == line->aspect_a) {

      state = ACCY_MAP_A;

    } else if (aspect == line->aspect_b) {

      state = ACCY_MAP_B;

    } else {

      state = ACCY_MAP_UNKNOWN;   // an aspect this line does not send

    }

    if (_state[i] != state) {

      _state[i] = state;
      _changed();

    }

  }
}

void CallbacksAccyMap_config_changed(uint8_t first, uint8_t last) {

  for (int i = first; i <= last && i < CSCFG_MAP_LINES; i++) {

    _state[i] = ACCY_MAP_UNKNOWN;

  }

  _refreshing = false;
  _changed();
}

bool CallbacksAccyMap_in_use(uint8_t line) {

  const config_map_line_t *l = ConfigMemHelper_map_line(line);

  return l && l->kind != CSCFG_MAP_KIND_UNUSED;
}

bool CallbacksAccyMap_usable(uint8_t line) {

  const config_map_line_t *l = ConfigMemHelper_map_line(line);

  if (!l) {

    return false;

  }

  uint16_t n = _number(l);

  switch (l->kind) {

    case CSCFG_MAP_KIND_BASIC:     return n >= CSCFG_MAP_BASIC_MIN && n <= CSCFG_MAP_BASIC_MAX;
    case CSCFG_MAP_KIND_EXTENDED:  return n <= CSCFG_MAP_EXTENDED_MAX;
    default:                       return false;

  }
}

uint16_t CallbacksAccyMap_wire(const config_map_line_t *line) {

  uint16_t n = _number(line);

  return (line->kind == CSCFG_MAP_KIND_BASIC) ? (uint16_t) (n - 1) : n;
}

uint8_t CallbacksAccyMap_state(uint8_t line) {

  return (line < CSCFG_MAP_LINES) ? _state[line] : ACCY_MAP_UNKNOWN;
}

uint32_t CallbacksAccyMap_generation(void) {

  return _generation;
}

accy_screen_result_t CallbacksAccyMap_command(uint8_t line, bool b) {

  if (!CallbacksAccyMap_usable(line)) {

    return ACCY_SCREEN_BAD_ADDRESS;

  }

  const config_map_line_t *l = ConfigMemHelper_map_line(line);

  char source[32];
  snprintf(source, sizeof(source), "Accessory map line %u", (unsigned) line + 1);

  accy_screen_result_t result = CallbacksAccessory_map_screen(source, CallbacksAccyMap_wire(l), l->kind == CSCFG_MAP_KIND_EXTENDED,
                                                              !b, b ? l->aspect_b : l->aspect_a, l->off_packet);

  event_id_t event_id = CallbacksAccyMap_event(b ? l->event_b : l->event_a);

  if (result == ACCY_SCREEN_SENT && event_id != 0) {

    if (_events_queued < ACCY_MAP_EVENT_QUEUE) {

      _events[_events_queued] = event_id;
      _events_from[_events_queued] = (int16_t) line;
      _events_queued++;

    } else {

      Console.println(F("Accessory map: too many reports waiting for the bus -- this one is not sent"));

    }

  }

  return result;
}

bool CallbacksAccyMap_refresh(void) {

  if (!CallbacksPower_any_district_on()) {

    return false;

  }

  _refreshing = true;
  _refresh_next = 0;
  _refresh_last_ms = millis() - ACCY_MAP_REFRESH_MS;
  _changed();
  return true;
}

bool CallbacksAccyMap_refreshing(void) {

  return _refreshing;
}

void CallbacksAccyMap_learn_start(void) {

  _learning = true;
  _learned = false;
  _changed();
}

void CallbacksAccyMap_learn_stop(void) {

  if (_learning) {

    _learning = false;
    _changed();

  }
}

bool CallbacksAccyMap_learning(void) {

  return _learning;
}

bool CallbacksAccyMap_learned(event_id_t *event_id) {

  if (!_learned) {

    return false;

  }

  _learned = false;

  if (event_id) {

    *event_id = _learned_event;

  }

  return true;
}

event_id_t CallbacksAccyMap_event(const uint8_t be[8]) {

  event_id_t event_id = 0;

  for (int i = 0; i < 8; i++) {

    event_id = (event_id << 8) | be[i];

  }

  return event_id;
}

void CallbacksAccyMap_put_event(uint8_t be[8], event_id_t event_id) {

  for (int i = 7; i >= 0; i--) {

    be[i] = (uint8_t) event_id;
    event_id >>= 8;

  }
}

// The next line to send again: usable, with a known state, from _refresh_next on.
static void _refresh_step(void) {

  while (_refresh_next < CSCFG_MAP_LINES
         && (!CallbacksAccyMap_usable(_refresh_next) || _state[_refresh_next] == ACCY_MAP_UNKNOWN)) {

    _refresh_next++;

  }

  if (_refresh_next >= CSCFG_MAP_LINES) {

    _refreshing = false;
    _changed();
    Console.println(F("Accessory map: refresh done"));
    return;

  }

  const config_map_line_t *l = ConfigMemHelper_map_line(_refresh_next);
  bool b = _state[_refresh_next] == ACCY_MAP_B;

  char source[40];
  snprintf(source, sizeof(source), "Accessory map refresh, line %u", (unsigned) _refresh_next + 1);

  accy_screen_result_t result = CallbacksAccessory_map_screen(source, CallbacksAccyMap_wire(l), l->kind == CSCFG_MAP_KIND_EXTENDED,
                                                              !b, b ? l->aspect_b : l->aspect_a, l->off_packet);

  _refresh_last_ms = millis();

  if (result == ACCY_SCREEN_QUEUE_FULL) {

    return;   // the same line again next time

  }

  _refresh_next++;
}

void CallbacksAccyMap_run(void) {

  // The console's request.
  int16_t request = _request_line;

  if (request >= 0) {

    __sync_synchronize();   // the value was written before the line
    bool b = _request_b != 0;
    _request_line = -1;

    accy_screen_result_t result = CallbacksAccyMap_command((uint8_t) request, b);

    if (result == ACCY_SCREEN_BAD_ADDRESS) {

      Console.print(F("  accessory map line "));
      Console.print(request + 1);
      Console.println(F(" is not in use, or its number is out of range"));

    }

  }

  // A refresh when a track comes on (this main track or a booster, Phase 16), if the segment asks for one;
  // none while all are off.
  bool on = CallbacksPower_any_district_on();

  if (on && !_track_was_on && ConfigMemHelper_map_refresh_at_power_on()) {

    CallbacksAccyMap_refresh();

  }

  _track_was_on = on;

  if (_refreshing) {

    if (!on) {

      _refreshing = false;
      _changed();

    } else if (millis() - _refresh_last_ms >= ACCY_MAP_REFRESH_MS) {

      _refresh_step();

    }

  }

  // The station's own reports: a PCER needs the node's alias, not before it has logged in.
  if (_events_queued == 0 || !_node || _node->state.run_state != RUNSTATE_RUN) {

    return;

  }

  if (!OpenLcbApplication_send_event_pc_report(_node, _events[0])) {

    return;   // transmit buffer busy: try again next loop

  }

  CallbacksAccyMap_own_report(_events[0], _events_from[0]);

  for (uint8_t i = 1; i < _events_queued; i++) {

    _events[i - 1] = _events[i];
    _events_from[i - 1] = _events_from[i];

  }

  _events_queued--;
}

// ---- The console (Core 1) -------------------------------------------------------------------------

void CallbacksAccyMap_request_command(uint8_t line, bool b) {

  _request_b = b ? 1 : 0;
  __sync_synchronize();   // the value before the line that publishes it
  _request_line = (int16_t) line;
}

void CallbacksAccyMap_print_lines(void) {

  uint8_t used = 0;

  for (int i = 0; i < CSCFG_MAP_LINES; i++) {

    if (CallbacksAccyMap_in_use((uint8_t) i)) {

      used++;

    }

  }

  Console.print(F("  Accessory map: "));
  Console.print(used);
  Console.print(F(" of "));
  Console.print(CSCFG_MAP_LINES);
  Console.print(F(" lines in use; keypad numbering "));
  Console.print(ConfigMemHelper_map_numbering_jmri() ? F("JMRI") : F("LCC"));
  Console.print(F("; refresh at power on "));
  Console.println(ConfigMemHelper_map_refresh_at_power_on() ? F("yes") : F("no"));

  for (int i = 0; i < CSCFG_MAP_LINES; i++) {

    if (!CallbacksAccyMap_in_use((uint8_t) i)) {

      continue;

    }

    const config_map_line_t *l = ConfigMemHelper_map_line((uint8_t) i);
    bool extended = l->kind == CSCFG_MAP_KIND_EXTENDED;
    uint16_t n = _number(l);

    Console.print(F("  line "));
    Console.print(i + 1);
    Console.print(F(" \""));
    Console.print(l->name);
    Console.print(F("\": "));

    if (!CallbacksAccyMap_usable((uint8_t) i)) {

      Console.print(extended ? F("signal, packet address ") : F("turnout, accessory "));
      Console.print(n);
      Console.println(F(" -- out of range, not used"));
      continue;

    }

    if (extended) {

      Console.print(F("signal, packet address "));
      Console.print(n);

      if (n >= 4) {

        Console.print(F(" (user address "));
        Console.print(n - 3);
        Console.print(F(")"));

      }

    } else {

      Console.print(F("turnout, accessory "));
      Console.print(n);

      if (n >= 5) {

        Console.print(F(" (JMRI DCC turnout "));
        Console.print(n - 4);
        Console.print(F(")"));

      }

      Console.print(F(", off packet "));

      switch (l->off_packet) {

        case CSCFG_MAP_OFF_ALWAYS:  Console.print(F("always")); break;
        case CSCFG_MAP_OFF_NEVER:   Console.print(F("never")); break;
        default:                    Console.print(F("as the gateway's mode")); break;

      }

    }

    Console.print(F(", now "));

    switch (_state[i]) {

      case ACCY_MAP_A:  Console.println(extended ? F("aspect A") : F("closed")); break;
      case ACCY_MAP_B:  Console.println(extended ? F("aspect B") : F("thrown")); break;
      default:          Console.println(F("unknown")); break;

    }

    Console.print(extended ? F("      A (aspect ") : F("      A (closed) "));

    if (extended) {

      Console.print(l->aspect_a);
      Console.print(F(") "));

    }

    _print_event(CallbacksAccyMap_event(l->event_a));
    Console.print(extended ? F("   B (aspect ") : F("   B (thrown) "));

    if (extended) {

      Console.print(l->aspect_b);
      Console.print(F(") "));

    }

    _print_event(CallbacksAccyMap_event(l->event_b));
    Console.println();

  }
}
