/*
 * callbacks_meters.cpp -- track current and voltage in JMRI's meter window.
 * The format and the reasoning are in callbacks_meters.h.
 *
 * Not vendored/protected; this is CommandStation's own application code.
 */

#include "callbacks_meters.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#include "Arduino.h"
#include <string.h>

#include "../openlcb/openlcb_application.h"
#include "../openlcb/openlcb_defines.h"     // RUNSTATE_RUN
#include "../openlcb/openlcb_float16.h"
#include "../config/config_mem_layout.h"    // CSCFG_*_DEFAULT
#include "../../BoardSettings.h"             // CS_HAS_VM_SENSE (board_configs/CommandStationTrackHw.h)
#include "callbacks_power.h"
#include "callbacks_protect.h"

// Location Services, as JMRI's LocationServiceUtils parses it (callbacks_meters.h).
#define METERS_EVENT_PREFIX          0x0102000000000000ULL
#define METERS_BLOCK_TYPE_ANALOG     11
#define METERS_UNIT_VOLTS            1
#define METERS_UNIT_AMPERES          2

#define EVENT_INDEX_NOT_REGISTERED   0xFFFF     // OpenLcbApplication_register_*_eventid's "array full" return

// An unchanged reading is still sent once the last report is older than this (the user, 2026-09-27).
#define METERS_MAX_QUIET_MS          60000

static const char _current_text[] = "Track Current";
static const char _voltage_text[] = "Track Voltage";
static const char _supply_text[] = "Supply Voltage";   // CS_HAS_VM_SENSE boards only (Phase 11b)

// flags + measured node ID, then the analog blocks: [len][type][float16 x2][unit][text].
#define METERS_HEADER_LEN            8
#define METERS_BLOCK_LEN(text)       (2 + 2 + 1 + (sizeof(text) - 1))
#if CS_HAS_VM_SENSE
#define METERS_PAYLOAD_LEN           (METERS_HEADER_LEN + METERS_BLOCK_LEN(_current_text) + METERS_BLOCK_LEN(_voltage_text) + METERS_BLOCK_LEN(_supply_text))
#else
#define METERS_PAYLOAD_LEN           (METERS_HEADER_LEN + METERS_BLOCK_LEN(_current_text) + METERS_BLOCK_LEN(_voltage_text))
#endif

static openlcb_node_t *_node = NULL;
static event_id_t _event_id = 0;

static bool _enabled = true;
static uint16_t _supply_decivolts = CSCFG_METERS_SUPPLY_DEFAULT_DV;
static uint32_t _interval_ms = (uint32_t) CSCFG_METERS_INTERVAL_DEFAULT_S * 1000;
static uint16_t _sens_current_ma = CSCFG_METER_SENS_CURRENT_DEFAULT_MA;
static uint8_t _sens_voltage_dv = CSCFG_METER_SENS_VOLTAGE_DEFAULT_DV;

static uint32_t _last_send_ms = 0;
static uint32_t _reports_sent = 0;
static uint32_t _reports_skipped = 0;
static uint32_t _last_check_ms = 0;
static bool _send_next = true;             // the next reading goes out whatever it is
static uint32_t _last_current_ma = 0;
static uint16_t _last_voltage_dv = 0;
static uint16_t _last_supply_dv = 0;
static bool _last_measured = false;        // the last report's voltages came from VM_SENSE, not the CDI
static bool _trace = false;

// Appends one analog block at payload[pos]; returns the position after it.
static uint16_t _put_analog_block(uint8_t *payload, uint16_t pos, float value, uint8_t unit, const char *text, uint16_t text_len) {

  uint16_t half = OpenLcbFloat16_from_float(value);

  payload[pos++] = (uint8_t) (1 + 2 + 1 + text_len);   // everything after the length byte
  payload[pos++] = METERS_BLOCK_TYPE_ANALOG;
  payload[pos++] = (uint8_t) (half >> 8);
  payload[pos++] = (uint8_t) half;
  payload[pos++] = unit;
  memcpy(&payload[pos], text, text_len);

  return (uint16_t) (pos + text_len);
}

void CallbacksMeters_initialize(openlcb_node_t *command_station_node) {

  _node = command_station_node;

  if (!_node) {

    Console.println(F("CallbacksMeters_initialize: no node -- JMRI meters NOT active"));
    return;

  }

  _event_id = METERS_EVENT_PREFIX | (_node->id & 0x0000FFFFFFFFFFFFULL);

  if (OpenLcbApplication_register_producer_eventid(_node, _event_id, EVENT_STATUS_UNKNOWN) == EVENT_INDEX_NOT_REGISTERED) {

    Console.println(F("CallbacksMeters_initialize: producer registration FAILED (list full?) -- reports still sent"));

  }
}

void CallbacksMeters_apply_settings(bool enabled, uint16_t supply_decivolts, uint8_t interval_s,
                                    uint16_t current_sensitivity_ma, uint8_t voltage_sensitivity_dv) {

  if (enabled && !_enabled) {

    _send_next = true;   // switched back on: JMRI gets a reading at once

  }

  _enabled = enabled;
  _supply_decivolts = supply_decivolts;
  _interval_ms = (uint32_t) interval_s * 1000;
  _sens_current_ma = current_sensitivity_ma;
  _sens_voltage_dv = voltage_sensitivity_dv;
}

// |a - b| > limit
static bool _moved(uint32_t a, uint32_t b, uint32_t limit) {

  return (a > b ? a - b : b - a) > limit;
}

void CallbacksMeters_run(void) {

  // A PCER needs the node's alias: not before it has logged in.
  if (!_enabled || !_node || _node->state.run_state != RUNSTATE_RUN) {

    return;

  }

  uint32_t now = millis();

  // One look per report interval, sent or not.
  if (!_send_next && (now - _last_check_ms) < _interval_ms) {

    return;

  }

  uint32_t peak_ma = 0;
  uint32_t avg_ma = 0;

  if (!CallbacksProtect_main_current_ma(&peak_ma, &avg_ma)) {

    avg_ma = 0;   // no complete window measured yet

  }

  // Written by Core 1 only, a volatile bool: reading it here is safe, at worst one loop stale.
  bool track_on = CallbacksPower_main_track_is_on();
  uint16_t voltage_dv = track_on ? _supply_decivolts : 0;
  uint16_t supply_dv = _supply_decivolts;

  // A board that measures its supply (Phase 11b): the track voltage is estimated from it, and the
  // supply goes out as a meter of its own. The CDI value stays the fallback until the first reading.
  uint32_t supply_mv = 0, track_mv = 0;
  bool measured = CallbacksProtect_voltages_mv(&supply_mv, &track_mv);

  if (measured) {

    voltage_dv = (uint16_t) ((track_mv + 50) / 100);
    supply_dv = (uint16_t) ((supply_mv + 50) / 100);

  }

  bool changed = _moved(avg_ma, _last_current_ma, _sens_current_ma)
                 || _moved(voltage_dv, _last_voltage_dv, _sens_voltage_dv)
                 || (CS_HAS_VM_SENSE && _moved(supply_dv, _last_supply_dv, _sens_voltage_dv));

  if (!_send_next && !changed && (now - _last_send_ms) <= METERS_MAX_QUIET_MS) {

    _last_check_ms = now;
    _reports_skipped++;
    return;

  }

  uint8_t payload[METERS_PAYLOAD_LEN];
  uint16_t pos = 0;

  payload[pos++] = 0;   // flags
  payload[pos++] = 0;

  for (int i = 5; i >= 0; i--) {

    payload[pos++] = (uint8_t) (_node->id >> (i * 8));   // the measured thing: this node

  }

  pos = _put_analog_block(payload, pos, (float) avg_ma / 1000.0f, METERS_UNIT_AMPERES, _current_text, sizeof(_current_text) - 1);
  pos = _put_analog_block(payload, pos, (float) voltage_dv / 10.0f, METERS_UNIT_VOLTS, _voltage_text, sizeof(_voltage_text) - 1);
#if CS_HAS_VM_SENSE
  pos = _put_analog_block(payload, pos, (float) supply_dv / 10.0f, METERS_UNIT_VOLTS, _supply_text, sizeof(_supply_text) - 1);
#endif

  if (!OpenLcbApplication_send_event_pc_report_with_payload(_node, _event_id, payload, pos)) {

    return;   // transmit buffer busy: try again next loop

  }

  _last_send_ms = now;
  _last_check_ms = now;
  _send_next = false;
  _reports_sent++;
  _last_current_ma = avg_ma;
  _last_voltage_dv = voltage_dv;
  _last_supply_dv = supply_dv;
  _last_measured = measured;
}

void CallbacksMeters_print_status(void) {

  Console.print(F("  JMRI meters: "));
  Console.print(_enabled ? F("on") : F("off"));
  Console.print(F(", every "));
  Console.print(_interval_ms / 1000);
#if CS_HAS_VM_SENSE
  Console.print(F(" s; voltages MEASURED (supply meter too; track = estimate), CDI supply "));
  Console.print(_supply_decivolts / 10);
  Console.print('.');
  Console.print(_supply_decivolts % 10);
  Console.println(F(" V only until the first reading"));
#else
  Console.print(F(" s, supply "));
  Console.print(_supply_decivolts / 10);
  Console.print('.');
  Console.print(_supply_decivolts % 10);
  Console.println(F(" V while the main track is on"));
#endif

  Console.print(F("  sent only on a change of more than "));
  Console.print(_sens_current_ma);
  Console.print(F(" mA or "));
  Console.print(_sens_voltage_dv / 10);
  Console.print('.');
  Console.print(_sens_voltage_dv % 10);
  Console.print(F(" V, or after "));
  Console.print(METERS_MAX_QUIET_MS / 1000);
  Console.println(F(" s without a report"));

  Console.print(F("  reports sent: "));
  Console.print(_reports_sent);
  Console.print(F(", skipped as unchanged: "));
  Console.print(_reports_skipped);

  if (_reports_sent != 0) {

    Console.print(F(", last: "));
    Console.print(_last_current_ma);
    Console.print(F(" mA, "));
    Console.print(_last_voltage_dv / 10);
    Console.print('.');
    Console.print(_last_voltage_dv % 10);
    Console.print(F(" V"));
#if CS_HAS_VM_SENSE
    Console.print(F(" (supply "));
    Console.print(_last_supply_dv / 10);
    Console.print('.');
    Console.print(_last_supply_dv % 10);
    Console.print(_last_measured ? F(" V measured)") : F(" V from the CDI)"));
#endif
    Console.print(F(", "));
    Console.print((millis() - _last_send_ms) / 1000);
    Console.print(F(" s ago"));

  }

  Console.println();
  Console.print(F("  CAN frame trace for reports: "));
  Console.println(_trace ? F("on") : F("off"));
}

void CallbacksMeters_set_trace(bool on) {

  _trace = on;
}

bool CallbacksMeters_trace_on(void) {

  return _trace;
}
