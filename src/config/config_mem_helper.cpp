/*
 * config_mem_helper.cpp -- this node's configuration memory. See
 * config_mem_helper.h for what is stored, how, and the threading rules;
 * config_mem_layout.h for where.
 */

#include "config_mem_helper.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#include "Arduino.h"
#include <string.h>

#include "pico/sync.h"   // critical_section_t: the console's WiFi strings, Core 1 -> Core 0

#include "node_identity.h"
#include "../pico/rpi_pico_drivers.h"
#include "../../BoardSettings.h"
#include "../openlcb/openlcb_defines.h"
#include "../openlcb/openlcb_application_train.h"   // a train node's DCC address, for its SNIP user name

// Defines DCC_COMPILE_RAILCOM (through railcom_datagram_decoder.h) and, under it,
// the presence timeout this module pushes into the presence tracker.
#include "../application_callbacks/callbacks_presence.h"

// The short circuit protection settings are pushed into the protection module.
#include "../application_callbacks/callbacks_protect.h"
#include "../application_callbacks/callbacks_meters.h"
#include "../application_callbacks/callbacks_accessory.h"
#include "../application_callbacks/callbacks_accy_map.h"   // the Accessory Map follows its lines (Phase 19b)
#include "../application_callbacks/callbacks_hub.h"
#include "../application_callbacks/callbacks_can.h"   // the console's Rx/Tx trace (Display and Console)

// Max Active Locomotives is pushed into the train-node bridge (Phase 6).
#include "../application_callbacks/callbacks_train.h"

#include "../application_callbacks/callbacks_cv_activity.h"   // the console's `eestress`: is the programming track measuring?

// Phase 16: the trip's scope is pushed into the power bridge, the Boosters segment into the boosters' tracker.
#include "../application_callbacks/callbacks_power.h"
#include "../application_callbacks/callbacks_boosters.h"

// ---- Consistency checks between the layout, the node pool and the presence module --------
// The train-pool-size asserts (CSCFG_TRAIN_SLOTS <= USER_DEFINED_TRAIN_NODE_COUNT, and Max
// Active Locomotives' CDI ceiling == it) are in config_mem_helper.h, next to config_mem_t's
// own layout asserts.

// The trip current's range is the board's, and the CDI (which cannot know which board it was
// built for) states it as plain numbers. Selecting other track driver hardware in
// BoardSettings.h changes the board's numbers; this is where the build says the CDI has to
// follow -- edit CSCFG_TRIP_CURRENT_MAX_MA / _DEFAULT_MA in config_mem_layout.h and the <max>
// and <default> of Trip Current (mA) in CDI.xml, then `py tools/check_cdi.py --fix-array`.
static_assert(CSCFG_TRIP_CURRENT_MAX_MA == MAIN_TRIP_MAX_MA,
              "CDI maximum trip current != this board's limit (board_configs/CommandStationTrackHw.h): update config_mem_layout.h and CDI.xml");
static_assert(CSCFG_TRIP_CURRENT_DEFAULT_MA == MAIN_TRIP_DEFAULT_MA,
              "CDI default trip current != this board's default (board_configs/CommandStationTrackHw.h): update config_mem_layout.h and CDI.xml");
static_assert(CSCFG_TRIP_CURRENT_MIN_MA < CSCFG_TRIP_CURRENT_DEFAULT_MA && CSCFG_TRIP_CURRENT_DEFAULT_MA <= CSCFG_TRIP_CURRENT_MAX_MA,
              "trip current min < default <= max");
static_assert(CSCFG_TRIP_TIME_MIN_MS <= CSCFG_TRIP_TIME_DEFAULT_MS && CSCFG_TRIP_TIME_DEFAULT_MS <= CSCFG_TRIP_TIME_MAX_MS, "trip time min <= default <= max");
static_assert(CSCFG_RETRY_COUNT_MIN <= CSCFG_RETRY_COUNT_DEFAULT && CSCFG_RETRY_COUNT_DEFAULT <= CSCFG_RETRY_COUNT_MAX, "retry count min <= default <= max");
static_assert(CSCFG_RETRY_DELAY_MIN_S <= CSCFG_RETRY_DELAY_DEFAULT_S && CSCFG_RETRY_DELAY_DEFAULT_S <= CSCFG_RETRY_DELAY_MAX_S, "retry delay min <= default <= max");

#if defined(DCC_COMPILE_RAILCOM)
static_assert(CSCFG_PRESENCE_TIMEOUT_MIN_MS == PRESENCE_EXIT_TIMEOUT_MIN_MS, "CDI min != callbacks_presence.h");
static_assert(CSCFG_PRESENCE_TIMEOUT_MAX_MS == PRESENCE_EXIT_TIMEOUT_MAX_MS, "CDI max != callbacks_presence.h");
static_assert(CSCFG_PRESENCE_TIMEOUT_DEFAULT_MS == PRESENCE_EXIT_TIMEOUT_DEFAULT_MS, "CDI default != callbacks_presence.h");
#endif

// ---- State -------------------------------------------------------------------------------

config_mem_t ConfigMemHelper_config_data;

static openlcb_node_t *_cs_node = NULL;        // the only node that has configuration memory
static bool _storage_ok = false;               // EEPROM answered, and keeps what is written to it
static uint8_t _boot_stored_version = 0xFF;    // what the EEPROM_VERSION marker held at boot
static bool _boot_wrote_defaults = false;      // this boot (re)initialized the image
static uint8_t _boot_reset_flag = CSCFG_RESET_NORMAL;   // the Reset Control value this boot found and carried out

// Deferred write-back of the remembered-locomotive list (config_mem_helper.h, "DEFERRED WRITES").
#define TRAINS_FLUSH_QUIET_TICKS  10           // 100 ms ticks -- one quiet second
static bool _trains_dirty = false;
static uint8_t _trains_flush_ticks = 0;

// The same for the remembered boosters (Phase 16).
static bool _boosters_dirty = false;
static uint8_t _boosters_flush_ticks = 0;
static bool _boosters_full_warned = false;

// Requests from Core 1's serial console, carried out by ConfigMemHelper_run() on Core 0.
static volatile bool _request_defaults = false;
static volatile bool _request_factory_reset = false;
static volatile bool _request_reboot = false;
static volatile int8_t _request_web_mode = -1;   // -1 none, else CSCFG_WEB_* (`web open | settings | closed`)
static volatile int8_t _request_web_screen = -1; // -1 none, else CSCFG_SCREEN_* (`web screen view | touch | off`)
static volatile int32_t _request_eestress_s = -1; // -1 none, 0 stop, else seconds (`eestress`)
static volatile bool _request_trains_clear = false;
static volatile bool _request_boosters_forget = false;   // `boosters forget` (Phase 16)
static volatile bool _request_provision_confirm = false;
static volatile int32_t _request_main_cal = -1;   // -1 none, else parts per ten thousand, 0 erase (`mcal`)

#if defined(PICO_CYW43_SUPPORTED)   // Phase 17a: the console's `wifi` commands
static volatile bool _request_wifi_print = false;
static volatile int8_t _request_wifi_mode = -1;  // -1 none, else CSCFG_WIFI_* (`wifi off | on | ap`)

// The console's `wifi ssid` / `wifi pass` (Phase 17a): the strings wait here for Core 0. Both cores
// take the lock for the copy only. Set up before main(), as console_out.cpp's is: the console can be
// read before Core 0 has finished setup().
static struct _WifiRequests {

  critical_section_t lock;
  bool ssid_pending;
  bool password_pending;
  char ssid[CSCFG_LEN_WIFI_SSID];
  char password[CSCFG_LEN_WIFI_PASSWORD];

  _WifiRequests(void) : ssid_pending(false), password_pending(false) { critical_section_init(&lock); }

} _wifi_requests;
#endif /* PICO_CYW43_SUPPORTED */

// ---- Helpers ----------------------------------------------------------------------------

static inline uint16_t _get_be16(const uint8_t *p) {

  return (uint16_t) (((uint16_t) p[0] << 8) | p[1]);
}

static inline void _put_be16(uint8_t *p, uint16_t value) {

  p[0] = (uint8_t) (value >> 8);
  p[1] = (uint8_t) value;
}

static inline uint64_t _get_be64(const uint8_t *p) {

  uint64_t value = 0;

  for (int i = 0; i < 8; i++) {
    value = (value << 8) | p[i];
  }

  return value;
}

static inline void _put_be64(uint8_t *p, uint64_t value) {

  for (int i = 7; i >= 0; i--) {
    p[i] = (uint8_t) value;
    value >>= 8;
  }
}

// The detector's default ID (the user, 2026-11-28; the same rule on the boosters): this node's ID with
// 0x0A for its first byte. 0x0A is OpenLCB's range for IDs a layout allocates itself (Unique Identifiers
// Standard 5.12): no properly allocated node or product has IDs there, and the node ID's other five bytes
// keep it unique among the user's nodes. Until then it was the node ID's .00.00.
uint64_t ConfigMemHelper_detector_default_id(uint64_t node_id) {

  return 0x0A0000000000ULL | (node_id & 0x00FFFFFFFFFFULL);
}

// RailCom Detector (2026-11-27): the default above, .00.00 after it.
static void _load_detector_defaults(config_mem_t *config) {

  _put_be64(config->detector.event_id_be, _cs_node ? (ConfigMemHelper_detector_default_id(_cs_node->id) << 16) : 0);
}

// The short circuit settings at their defaults. Also what an image from before that segment
// existed is repaired to (see _sanitize).
static void _load_short_defaults(config_mem_t *config) {

  config->short_circuit.action = CSCFG_SHORT_STAY_OFF;
  _put_be16(config->short_circuit.trip_current_ma_be, CSCFG_TRIP_CURRENT_DEFAULT_MA);
  _put_be16(config->short_circuit.trip_time_ms_be, CSCFG_TRIP_TIME_DEFAULT_MS);
  config->short_circuit.retry_count = CSCFG_RETRY_COUNT_DEFAULT;
  _put_be16(config->short_circuit.retry_delay_s_be, CSCFG_RETRY_DELAY_DEFAULT_S);
}

// A setting outside the range the CDI offers goes back to its default -- not to the nearest
// limit: a trip current is a safety setting, and whatever a corrupt or non-compliant write
// left there is a poor reason to move it to an extreme. Says so, since the value the
// configuration tool shows is now not the one in use until it reads it again.
static bool _fix_short_setting(uint16_t value, uint16_t low, uint16_t high, uint16_t fallback, const __FlashStringHelper *name, uint16_t *out) {

  if (value >= low && value <= high) {

    *out = value;
    return false;

  }

  Console.print(F("Config: "));
  Console.print(name);
  Console.print(F(" = "));
  Console.print(value);
  Console.print(F(" is outside "));
  Console.print(low);
  Console.print(F(" to "));
  Console.print(high);
  Console.print(F(" -- set to the default, "));
  Console.println(fallback);

  *out = fallback;
  return true;
}

// Brings the Short Circuit Protection group back into range; true if it changed anything.
static bool _sanitize_short(config_mem_t *config) {

  bool changed = false;
  uint16_t fixed;

  if (config->short_circuit.action > CSCFG_SHORT_RETRY) {

    config->short_circuit.action = CSCFG_SHORT_STAY_OFF;
    changed = true;

  }

  if (_fix_short_setting(_get_be16(config->short_circuit.trip_current_ma_be), CSCFG_TRIP_CURRENT_MIN_MA, CSCFG_TRIP_CURRENT_MAX_MA, CSCFG_TRIP_CURRENT_DEFAULT_MA, F("trip current (mA)"), &fixed)) {

    _put_be16(config->short_circuit.trip_current_ma_be, fixed);
    changed = true;

  }

  if (_fix_short_setting(_get_be16(config->short_circuit.trip_time_ms_be), CSCFG_TRIP_TIME_MIN_MS, CSCFG_TRIP_TIME_MAX_MS, CSCFG_TRIP_TIME_DEFAULT_MS, F("trip time (ms)"), &fixed)) {

    _put_be16(config->short_circuit.trip_time_ms_be, fixed);
    changed = true;

  }

  if (_fix_short_setting(config->short_circuit.retry_count, CSCFG_RETRY_COUNT_MIN, CSCFG_RETRY_COUNT_MAX, CSCFG_RETRY_COUNT_DEFAULT, F("retry count"), &fixed)) {

    config->short_circuit.retry_count = (uint8_t) fixed;
    changed = true;

  }

  if (_fix_short_setting(_get_be16(config->short_circuit.retry_delay_s_be), CSCFG_RETRY_DELAY_MIN_S, CSCFG_RETRY_DELAY_MAX_S, CSCFG_RETRY_DELAY_DEFAULT_S, F("retry delay (s)"), &fixed)) {

    _put_be16(config->short_circuit.retry_delay_s_be, fixed);
    changed = true;

  }

  return changed;
}

// The Track Meters settings at their defaults (Phase 11). Also what an image from before that
// segment existed is repaired to (see _sanitize).
static void _load_meter_defaults(config_mem_t *config) {

  config->meters.reports = CSCFG_METERS_ON;
  _put_be16(config->meters.supply_dv_be, CSCFG_METERS_SUPPLY_DEFAULT_DV);
  config->meters.interval_s = CSCFG_METERS_INTERVAL_DEFAULT_S;
  _put_be16(config->meter_sens.current_ma_be, CSCFG_METER_SENS_CURRENT_DEFAULT_MA);
  config->meter_sens.voltage_dv = CSCFG_METER_SENS_VOLTAGE_DEFAULT_DV;
}

// Brings the Track Meter Sensitivity segment back into range; true if it changed anything.
static bool _sanitize_meter_sens(config_mem_t *config) {

  bool changed = false;
  uint16_t fixed;

  if (_fix_short_setting(_get_be16(config->meter_sens.current_ma_be), CSCFG_METER_SENS_CURRENT_MIN_MA, CSCFG_METER_SENS_CURRENT_MAX_MA, CSCFG_METER_SENS_CURRENT_DEFAULT_MA, F("meter current sensitivity (mA)"), &fixed)) {

    _put_be16(config->meter_sens.current_ma_be, fixed);
    changed = true;

  }

  if (_fix_short_setting(config->meter_sens.voltage_dv, CSCFG_METER_SENS_VOLTAGE_MIN_DV, CSCFG_METER_SENS_VOLTAGE_MAX_DV, CSCFG_METER_SENS_VOLTAGE_DEFAULT_DV, F("meter voltage sensitivity (0.1 V)"), &fixed)) {

    config->meter_sens.voltage_dv = (uint8_t) fixed;
    changed = true;

  }

  return changed;
}

// Brings the Track Meters group back into range; true if it changed anything.
static bool _sanitize_meters(config_mem_t *config) {

  bool changed = false;
  uint16_t fixed;

  if (config->meters.reports > CSCFG_METERS_OFF) {

    config->meters.reports = CSCFG_METERS_ON;
    changed = true;

  }

  if (_fix_short_setting(_get_be16(config->meters.supply_dv_be), CSCFG_METERS_SUPPLY_MIN_DV, CSCFG_METERS_SUPPLY_MAX_DV, CSCFG_METERS_SUPPLY_DEFAULT_DV, F("meter supply voltage (0.1 V)"), &fixed)) {

    _put_be16(config->meters.supply_dv_be, fixed);
    changed = true;

  }

  if (_fix_short_setting(config->meters.interval_s, CSCFG_METERS_INTERVAL_MIN_S, CSCFG_METERS_INTERVAL_MAX_S, CSCFG_METERS_INTERVAL_DEFAULT_S, F("meter report interval (s)"), &fixed)) {

    config->meters.interval_s = (uint8_t) fixed;
    changed = true;

  }

  return changed;
}

// The DCC Gateway settings at their defaults (Phase 10). Also what an image from before that
// segment existed is repaired to (see _sanitize).
static void _load_throttle_defaults(config_mem_t *config) {

  for (uint8_t fn = 0; fn < CSCFG_THROTTLE_FUNCTIONS; fn++) {
    config->throttle_function[fn] = (CSCFG_FN_MOMENTARY_DEFAULT_MASK & (1UL << fn)) ? CSCFG_FN_MOMENTARY : CSCFG_FN_LATCHING;
  }
}

// Every byte that is neither latching nor momentary goes back to that function's default. True
// if anything changed. An image from before the segment existed is all 0 here (see the caller).
static bool _sanitize_throttle(config_mem_t *config) {

  bool changed = false;

  for (uint8_t fn = 0; fn < CSCFG_THROTTLE_FUNCTIONS; fn++) {

    uint8_t v = config->throttle_function[fn];

    if (v != CSCFG_FN_LATCHING && v != CSCFG_FN_MOMENTARY) {
      config->throttle_function[fn] = (CSCFG_FN_MOMENTARY_DEFAULT_MASK & (1UL << fn)) ? CSCFG_FN_MOMENTARY : CSCFG_FN_LATCHING;
      changed = true;
    }
  }

  return changed;
}

// A 0-terminated string of printable characters within its field; otherwise cleared. True if it was cleared.
static bool _sanitize_string(char *field, size_t size) {

  size_t len = strnlen(field, size);
  bool ok = (len < size);

  for (size_t i = 0; ok && i < len; i++) {
    uint8_t c = (uint8_t) field[i];
    ok = (c >= 32 && c <= 126);
  }

  if (!ok) {
    memset(field, 0, size);
  }

  return !ok;
}

static bool _sanitize_wifi(config_mem_t *config) {

  bool changed = false;

  if (config->wifi.mode != CSCFG_WIFI_OFF && config->wifi.mode != CSCFG_WIFI_ON && config->wifi.mode != CSCFG_WIFI_AP) {
    config->wifi.mode = CSCFG_WIFI_DEFAULT;
    changed = true;
  }

  changed |= _sanitize_string(config->wifi.ssid, sizeof(config->wifi.ssid));
  changed |= _sanitize_string(config->wifi.password, sizeof(config->wifi.password));

  return changed;
}

static void _load_gateway_defaults(config_mem_t *config) {

  config->gateway.mode = CSCFG_GATEWAY_ON_PULSE;
  _put_be16(config->gateway.pulse_ms_be, CSCFG_GATEWAY_PULSE_DEFAULT_MS);
  config->gateway.queue_limit_s = CSCFG_GATEWAY_QUEUE_DEFAULT_S;
}

// Brings the DCC Gateway group back into range; true if it changed anything.
static bool _sanitize_gateway(config_mem_t *config) {

  bool changed = false;
  uint16_t fixed;

  if (config->gateway.mode > CSCFG_GATEWAY_OFF) {

    config->gateway.mode = CSCFG_GATEWAY_ON_PULSE;
    changed = true;

  }

  if (_fix_short_setting(_get_be16(config->gateway.pulse_ms_be), CSCFG_GATEWAY_PULSE_MIN_MS, CSCFG_GATEWAY_PULSE_MAX_MS, CSCFG_GATEWAY_PULSE_DEFAULT_MS, F("DCC gateway pulse time (ms)"), &fixed)) {

    _put_be16(config->gateway.pulse_ms_be, fixed);
    changed = true;

  }

  if (_fix_short_setting(config->gateway.queue_limit_s, CSCFG_GATEWAY_QUEUE_MIN_S, CSCFG_GATEWAY_QUEUE_MAX_S, CSCFG_GATEWAY_QUEUE_DEFAULT_S, F("DCC gateway queue time limit (s)"), &fixed)) {

    config->gateway.queue_limit_s = (uint8_t) fixed;
    changed = true;

  }

  return changed;
}

static bool _train_slot_valid(uint16_t address, uint8_t type) {

  if (type == CSCFG_TRAIN_TYPE_SHORT) {

    return address >= 1 && address <= CSCFG_TRAIN_ADDRESS_SHORT_MAX;

  }

  if (type == CSCFG_TRAIN_TYPE_LONG) {

    return address >= 1 && address <= CSCFG_TRAIN_ADDRESS_LONG_MAX;

  }

  return false;
}

// Storage in 64-byte pieces, which is what the driver's configuration_memory_buffer_t
// carries. Bounded to CONFIG_MEM_SIZE by the driver, so none of this can reach the
// protected identity region.
static bool _storage_read(uint32_t address, void *dest, size_t length) {

  uint8_t *out = (uint8_t *) dest;

  while (length > 0) {

    configuration_memory_buffer_t chunk;
    uint16_t n = (length > sizeof(chunk)) ? (uint16_t) sizeof(chunk) : (uint16_t) length;

    if (RPiPicoDrivers_config_mem_read(NULL, address, n, &chunk) != n) {

      return false;

    }

    memcpy(out, chunk, n);
    address += n;
    out += n;
    length -= n;

  }

  return true;
}

static bool _storage_write(uint32_t address, const void *src, size_t length) {

  const uint8_t *in = (const uint8_t *) src;

  while (length > 0) {

    configuration_memory_buffer_t chunk;
    uint16_t n = (length > sizeof(chunk)) ? (uint16_t) sizeof(chunk) : (uint16_t) length;

    memcpy(chunk, in, n);

    if (RPiPicoDrivers_config_mem_write(NULL, address, n, &chunk) != n) {

      return false;

    }

    address += n;
    in += n;
    length -= n;

  }

  return true;
}

// ---- Defaults, validation, applying ------------------------------------------------------

static void _load_defaults(config_mem_t *config) {

  memset(config, 0, sizeof(*config));

  // strncpy pads with NULs, which is what makes these valid empty-tailed strings.
  strncpy(config->nodeid.node_name, "LCC Command Station", sizeof(config->nodeid.node_name));
  strncpy(config->nodeid.node_description, "DCC command station and programming track", sizeof(config->nodeid.node_description));

  config->reset_control.flag = CSCFG_RESET_NORMAL;

  config->wifi.mode = CSCFG_WIFI_DEFAULT;   // On: with no network name, the access point (17c)

  config->options.resume_after_emergency = CSCFG_RESUME_STAY_STOPPED;
  _put_be16(config->options.presence_timeout_ms_be, CSCFG_PRESENCE_TIMEOUT_DEFAULT_MS);
  config->options.max_active_locomotives = CSCFG_MAX_ACTIVE_LOCOMOTIVES_DEFAULT;

  _load_meter_defaults(config);
  _load_gateway_defaults(config);
  _load_short_defaults(config);
  _load_throttle_defaults(config);

  config->display.clock_format = CSCFG_CLOCK_12H;
  config->display.console_traffic = CSCFG_TRAFFIC_DEFAULT;   // hidden (config_mem_layout.h)

  config->web.mode = CSCFG_WEB_DEFAULT;     // Open (17d)
  config->web_screen.mode = CSCFG_SCREEN_DEFAULT;   // View Only (20b)

  config->trip_scope.scope = CSCFG_TRIP_SCOPE_DEFAULT;    // this district only (Phase 16)
  config->boosters.monitoring = CSCFG_BOOSTERS_DEFAULT;   // on; the list: all zero = every line empty
  _load_detector_defaults(config);                        // the node ID's .00.00 (2026-11-27)

  // Locomotive list: all zero = every slot empty.
  // Accessory Map (19b): all zero = LCC numbering, no refresh, every line unused.
}

// Accessory Map (Phase 19b): appended, so on the first boot after the update its bytes are whatever
// the chip held there. The head's two settings go back to their defaults if they are neither value,
// and its spare bytes to 0. A line whose kind is none of the three values is cleared whole (0xFF on
// a new chip); in a line in use, a name with no terminator in its field is cut, and an off packet
// setting out of range is the default. A number out of range is left for the user to see: the map
// does not use that line (callbacks_accy_map.cpp). Lines first..last only, so a configuration
// tool's write repairs just what it touched.
static bool _sanitize_map(config_mem_t *config, uint8_t first, uint8_t last) {

  bool changed = false;

  if (config->map.numbering != CSCFG_MAP_NUMBERING_LCC && config->map.numbering != CSCFG_MAP_NUMBERING_JMRI) {

    config->map.numbering = CSCFG_MAP_NUMBERING_LCC;
    changed = true;

  }

  if (config->map.refresh != CSCFG_MAP_REFRESH_OFF && config->map.refresh != CSCFG_MAP_REFRESH_ON) {

    config->map.refresh = CSCFG_MAP_REFRESH_OFF;
    changed = true;

  }

  for (size_t i = 0; i < sizeof(config->map.spare); i++) {

    if (config->map.spare[i] != 0) {

      config->map.spare[i] = 0;
      changed = true;

    }

  }

  for (int i = first; i <= last && i < CSCFG_MAP_LINES; i++) {

    config_map_line_t *line = &config->map.line[i];

    if (line->kind > CSCFG_MAP_KIND_EXTENDED) {

      memset(line, 0, sizeof(*line));
      changed = true;
      continue;

    }

    if (line->kind == CSCFG_MAP_KIND_UNUSED) {

      continue;

    }

    if (memchr(line->name, '\0', sizeof(line->name)) == NULL) {

      line->name[sizeof(line->name) - 1] = '\0';
      changed = true;

    }

    if (line->off_packet > CSCFG_MAP_OFF_NEVER) {

      line->off_packet = CSCFG_MAP_OFF_AS_MODE;
      changed = true;

    }

  }

  return changed;
}

// Display and Console (2026-10-05): appended, so its bytes are whatever the chip held there on the
// first boot after the update. Anything but the two values of each goes back to the default.
static bool _sanitize_display(config_mem_t *config) {

  bool changed = false;

  if (config->display.clock_format != CSCFG_CLOCK_12H && config->display.clock_format != CSCFG_CLOCK_24H) {

    config->display.clock_format = CSCFG_CLOCK_12H;
    changed = true;

  }

  if (config->display.console_traffic != CSCFG_TRAFFIC_SHOW && config->display.console_traffic != CSCFG_TRAFFIC_HIDE) {

    config->display.console_traffic = CSCFG_TRAFFIC_DEFAULT;
    changed = true;

  }

  return changed;
}

// Web Page (Phase 17d): appended, so on the first boot after the update its byte is whatever the
// chip held there. Anything but the three values goes back to the default, Open.
static bool _sanitize_web(config_mem_t *config) {

  if (config->web.mode == CSCFG_WEB_OPEN || config->web.mode == CSCFG_WEB_SETTINGS || config->web.mode == CSCFG_WEB_CLOSED) {
    return false;
  }

  config->web.mode = CSCFG_WEB_DEFAULT;
  return true;
}

// Web Screen (Phase 20b): appended after the Accessory Map, so on the first boot after the update its
// byte is whatever the chip held there. Anything but the three values goes back to the default, View Only.
static bool _sanitize_web_screen(config_mem_t *config) {

  uint8_t mode = config->web_screen.mode;

  if (mode == CSCFG_SCREEN_VIEW || mode == CSCFG_SCREEN_TOUCH || mode == CSCFG_SCREEN_OFF) {
    return false;
  }

  config->web_screen.mode = CSCFG_SCREEN_DEFAULT;
  return true;
}

// Trip Scope (Phase 16): appended after Web Screen. Anything but its two values goes back to the default,
// this district only.
static bool _sanitize_trip_scope(config_mem_t *config) {

  uint8_t scope = config->trip_scope.scope;

  if (scope == CSCFG_TRIP_SCOPE_DISTRICT || scope == CSCFG_TRIP_SCOPE_LAYOUT) {
    return false;
  }

  config->trip_scope.scope = CSCFG_TRIP_SCOPE_DEFAULT;
  return true;
}

// RailCom Detector (2026-11-27): appended after Boosters. A value whose upper six bytes cannot be an ID
// (all zero, or all 0xFF on a chip that never held it) goes back to the default.
static bool _sanitize_detector(config_mem_t *config) {

  uint64_t id = _get_be64(config->detector.event_id_be) >> 16;

  if (id != 0 && id != 0xFFFFFFFFFFFFULL) {
    return false;
  }

  _load_detector_defaults(config);
  return true;
}

// A string field holds a terminator, and before it printable ASCII only.
static bool _text_ok(const char *text, size_t field) {

  for (size_t i = 0; i < field; i++) {

    if (text[i] == '\0') {
      return true;
    }

    if (text[i] < 32 || text[i] > 126) {
      return false;
    }
  }

  return false;
}

// Boosters (Phase 16): appended after Trip Scope. Monitoring: anything but its two values means on. A
// line whose node ID does not read as one is emptied, and a name that is not printable text cleared.
static bool _sanitize_boosters(config_mem_t *config) {

  bool changed = false;
  uint8_t monitoring = config->boosters.monitoring;

  if (monitoring != CSCFG_BOOSTERS_ON && monitoring != CSCFG_BOOSTERS_OFF) {

    config->boosters.monitoring = CSCFG_BOOSTERS_DEFAULT;
    changed = true;

  }

  for (uint8_t i = 0; i < CSCFG_BOOSTER_SLOTS; i++) {

    config_booster_slot_t *slot = &config->boosters.slot[i];
    uint64_t id;
    bool empty = slot->node_id[0] == '\0';

    if (empty || !_text_ok(slot->node_id, sizeof(slot->node_id)) || !ConfigMemHelper_parse_node_id(slot->node_id, &id)) {

      static const config_booster_slot_t blank = {};

      if (memcmp(slot, &blank, sizeof(blank)) != 0) {
        memset(slot, 0, sizeof(*slot));
        changed = true;
      }
      continue;

    }

    if (!_text_ok(slot->name, sizeof(slot->name))) {

      memset(slot->name, 0, sizeof(slot->name));
      changed = true;

    }
  }

  return changed;
}

// A stored image can hold anything a configuration tool, an older firmware or a
// flaky write left there. Bring the values that code branches on back into range.
// Returns true if it changed anything, so the caller can write the repaired image back
// and leave the EEPROM and the RAM copy in agreement.
//
// Called AFTER the Reset Control value has been acted on, so a clear request never gets
// here; a Reset Control value that is still not Normal is one nobody defined -- an image
// from before that segment existed reads 0 in its place -- and is treated as Normal
// rather than as a reason to wipe someone's settings.
static bool _sanitize(config_mem_t *config) {

  bool changed = false;

  if (config->reset_control.flag != CSCFG_RESET_NORMAL) {

    config->reset_control.flag = CSCFG_RESET_NORMAL;
    changed = true;

  }

  if (config->options.resume_after_emergency > CSCFG_RESUME_AT_SET_SPEED) {

    config->options.resume_after_emergency = CSCFG_RESUME_STAY_STOPPED;
    changed = true;

  }

  uint16_t timeout_ms = _get_be16(config->options.presence_timeout_ms_be);

  if (timeout_ms < CSCFG_PRESENCE_TIMEOUT_MIN_MS || timeout_ms > CSCFG_PRESENCE_TIMEOUT_MAX_MS) {

    _put_be16(config->options.presence_timeout_ms_be, CSCFG_PRESENCE_TIMEOUT_DEFAULT_MS);
    changed = true;

  }

  // Byte 131: reserved space before this setting existed, reads 0 on an old image -- out of
  // range (1-32), so it repairs the same way the two checks above do.
  if (config->options.max_active_locomotives < CSCFG_MAX_ACTIVE_LOCOMOTIVES_MIN
      || config->options.max_active_locomotives > CSCFG_MAX_ACTIVE_LOCOMOTIVES_MAX) {

    config->options.max_active_locomotives = CSCFG_MAX_ACTIVE_LOCOMOTIVES_DEFAULT;
    changed = true;

  }

  // Track Meters (Phase 11), likewise added in reserved space: all zero on an older image.
  static const uint8_t zero_meters[CSCFG_LEN_METERS] = {0};

  if (memcmp(&config->meters, zero_meters, sizeof(zero_meters)) == 0) {

    _load_meter_defaults(config);
    Console.println(F("Config: no track meter settings stored yet -- defaults written"));
    changed = true;

  } else if (_sanitize_meters(config)) {

    changed = true;

  }

  // Track Meter Sensitivity (2026-09-27): appended, like WiFi below; whatever the chip held there
  // is out of range (0 or 0xFF) and repairs to the defaults.
  if (_sanitize_meter_sens(config)) {

    changed = true;

  }

  // DCC Gateway (Phase 10), likewise added in reserved space: a pulse time of 0 cannot be set
  // through the CDI (its minimum is 10 ms), so it marks an image from before the segment.
  if (_get_be16(config->gateway.pulse_ms_be) == 0) {

    _load_gateway_defaults(config);
    Console.println(F("Config: no DCC gateway settings stored yet -- defaults written"));
    changed = true;

  } else if (_sanitize_gateway(config)) {

    changed = true;

  }

  // WiFi (Phase 14): appended, so on the first boot after the update these bytes are whatever the
  // chip holds (0xFF on a new chip). A mode that is neither value is off; a string without a
  // terminator in its field, or with a character outside 32-126, is cleared.
  if (_sanitize_wifi(config)) {

    Console.println(F("Config: WiFi settings were not valid (none stored yet?) -- cleared, WiFi off"));
    changed = true;

  }

  if (_sanitize_display(config)) {

    Console.println(F("Config: no display and console settings stored yet -- defaults written"));
    changed = true;

  }

  if (_sanitize_web(config)) {

    Console.println(F("Config: no Web Page setting stored yet -- Open written"));
    changed = true;

  }

  if (_sanitize_web_screen(config)) {

    Console.println(F("Config: no Web Screen setting stored yet -- View Only written"));
    changed = true;

  }

  if (_sanitize_trip_scope(config)) {

    Console.println(F("Config: no Trip Scope setting stored yet -- this district only written"));
    changed = true;

  }

  if (_sanitize_boosters(config)) {

    Console.println(F("Config: Boosters settings or remembered boosters that were not valid (none stored yet?) -- repaired"));
    changed = true;

  }

  if (_sanitize_detector(config)) {

    Console.println(F("Config: no Detector Event ID stored yet -- the default written (the node ID with 0A for its first byte, .00.00)"));
    changed = true;

  }

  if (_sanitize_map(config, 0, CSCFG_MAP_LINES - 1)) {

    Console.println(F("Config: Accessory Map lines that were not valid (none stored yet?) -- cleared"));
    changed = true;

  }

  // LCC Hub (Phase 14): anything but the two values means the console, the default.
  if (config->hub.usb != CSCFG_USB_CONSOLE && config->hub.usb != CSCFG_USB_HUB) {

    config->hub.usb = CSCFG_USB_CONSOLE;
    Console.println(F("Config: the USB port setting was out of range -- set to the serial console"));
    changed = true;

  }

  // Throttle Screen (2026-09-26), likewise added in reserved space: an image from before it is
  // all 0 there, which is neither value.
  static const uint8_t zero_throttle[CSCFG_LEN_THROTTLE] = {0};

  if (memcmp(config->throttle_function, zero_throttle, sizeof(zero_throttle)) == 0) {

    _load_throttle_defaults(config);
    Console.println(F("Config: no throttle screen settings stored yet -- defaults written"));
    changed = true;

  } else if (_sanitize_throttle(config)) {

    Console.println(F("Config: a throttle screen function setting was out of range -- set to its default"));
    changed = true;

  }

  // The Short Circuit Protection segment was added in what used to be reserved space, so an
  // image stored before it existed has zeros there: say that once, plainly, instead of four
  // complaints about values nobody ever set.
  static const uint8_t zero_short[CSCFG_LEN_SHORT] = {0};

  if (memcmp(&config->short_circuit, zero_short, sizeof(zero_short)) == 0) {

    _load_short_defaults(config);
    Console.println(F("Config: no short circuit protection settings stored yet -- defaults written"));
    changed = true;

  } else if (_sanitize_short(config)) {

    changed = true;

  }

  for (int i = 0; i < CSCFG_TRAIN_SLOTS; i++) {

    config_train_slot_t *slot = &config->trains[i];
    uint16_t address = _get_be16(slot->address_be);

    if (address == 0 && slot->type == 0) {

      continue;   // a normal empty slot

    }

    if (!_train_slot_valid(address, slot->type)) {

      Console.print(F("Config: locomotive list entry "));
      Console.print(i + 1);
      Console.println(F(" is not a valid DCC address -- cleared"));
      memset(slot, 0, sizeof(*slot));
      changed = true;

    }

  }

  return changed;
}

// The settings other modules keep their own copy of. Call after anything that can
// change them: boot, a reset, a configuration-tool write.
static void _apply_presence_timeout(void) {

#if defined(DCC_COMPILE_RAILCOM)
  CallbacksPresence_set_exit_timeout_ms(_get_be16(ConfigMemHelper_config_data.options.presence_timeout_ms_be));
#endif
}

static void _apply_protection(void) {

  const config_mem_t *config = &ConfigMemHelper_config_data;

  CallbacksProtect_apply_settings(config->short_circuit.action,
                                  _get_be16(config->short_circuit.trip_current_ma_be),
                                  _get_be16(config->short_circuit.trip_time_ms_be),
                                  config->short_circuit.retry_count,
                                  _get_be16(config->short_circuit.retry_delay_s_be));
}

static void _apply_meters(void) {

  const config_mem_t *config = &ConfigMemHelper_config_data;

  CallbacksMeters_apply_settings(config->meters.reports == CSCFG_METERS_ON,
                                 _get_be16(config->meters.supply_dv_be),
                                 config->meters.interval_s,
                                 _get_be16(config->meter_sens.current_ma_be),
                                 config->meter_sens.voltage_dv);
}

static void _apply_gateway(void) {

  const config_mem_t *config = &ConfigMemHelper_config_data;

  CallbacksAccessory_apply_settings(config->gateway.mode,
                                    _get_be16(config->gateway.pulse_ms_be),
                                    config->gateway.queue_limit_s);
}

static void _apply_max_active_locomotives(void) {

  CallbacksTrain_apply_max_active(ConfigMemHelper_config_data.options.max_active_locomotives);
}

// The clock format needs nothing: the Status page reads it whenever it draws the clock.
static void _apply_display(void) {

  CallbacksCan_set_trace(ConfigMemHelper_config_data.display.console_traffic == CSCFG_TRAFFIC_SHOW);
}

// Phase 16: the trip's scope to the power bridge (Core 1 reads it at a trip), the Boosters segment to the
// boosters' tracker (it reloads the remembered list on its next pass).
static void _apply_boosters(void) {

  CallbacksPower_set_trip_takes_layout(ConfigMemHelper_config_data.trip_scope.scope == CSCFG_TRIP_SCOPE_LAYOUT);
  CallbacksBoosters_config_changed();
}

static void _apply_all(void) {

  _apply_boosters();
  _apply_presence_timeout();
  _apply_protection();
  _apply_meters();
  _apply_gateway();
  _apply_max_active_locomotives();
  _apply_display();
  CallbacksAccyMap_config_changed(0, CSCFG_MAP_LINES - 1);   // the map reads its lines from the image; this forgets their states
}

// The EEPROM answered, but the image it holds is not this firmware's: write the
// defaults, read them back to be sure they stuck (a write-protected chip accepts
// the transaction and keeps nothing), and only then stamp the version marker so a
// failed attempt is retried at the next boot.
static bool _write_defaults_to_storage(void) {

  _load_defaults(&ConfigMemHelper_config_data);
  _trains_dirty = false;
  _boosters_dirty = false;

  if (!_storage_write(0, &ConfigMemHelper_config_data, sizeof(ConfigMemHelper_config_data))) {

    return false;

  }

  static config_mem_t check;   // not on the stack: it is the size of the whole image (2.7 KB since 19b)

  if (!_storage_read(0, &check, sizeof(check)) || memcmp(&check, &ConfigMemHelper_config_data, sizeof(check)) != 0) {

    return false;

  }

  return NodeIdentity_write_eeprom_version(EEPROM_VERSION);
}

// The CDI's own words for the Reset Control values (CDI.xml), for the console.
static const __FlashStringHelper *_reset_flag_label(uint8_t flag) {

  switch (flag) {

    case CSCFG_RESET_NORMAL:            return F("Normal Operation");
    case CSCFG_RESET_NEW_EVENT_IDS:     return F("Clear Everything but Create New Unused EventIDs");
    case CSCFG_RESET_FACTORY_DEFAULTS:  return F("Clear Everything back to Factory Defaults");
    default:                            return F("not a defined choice, treated as Normal Operation");

  }
}

static void _print_display_settings(const __FlashStringHelper *prefix) {

  Console.print(prefix);
  Console.print(ConfigMemHelper_config_data.display.clock_format == CSCFG_CLOCK_24H ? F("fast clock 24 hour") : F("fast clock 12 hour (AM/PM)"));
  Console.println(ConfigMemHelper_config_data.display.console_traffic == CSCFG_TRAFFIC_SHOW
                  ? F(", debug messages shown (the console's Rx/Tx line for every CAN frame)") : F(", debug messages hidden"));
}

static void _print_train_address(uint16_t address, uint8_t type) {

  Console.print(address);
  Console.print(type == CSCFG_TRAIN_TYPE_LONG ? F(" (long)") : F(" (short)"));
}

// One line, the same words in the console's `cfg`, the boot banner and the log of a CDI write.
static void _print_short_settings(const __FlashStringHelper *prefix) {

  const config_mem_t *config = &ConfigMemHelper_config_data;

  Console.print(prefix);
  Console.print(F("trip above "));
  Console.print(_get_be16(config->short_circuit.trip_current_ma_be));
  Console.print(F(" mA for "));
  Console.print(_get_be16(config->short_circuit.trip_time_ms_be));
  Console.print(F(" ms, then "));

  if (config->short_circuit.action == CSCFG_SHORT_RETRY) {

    Console.print(F("retry "));
    Console.print(config->short_circuit.retry_count);
    Console.print(F(" time(s), "));
    Console.print(_get_be16(config->short_circuit.retry_delay_s_be));
    Console.println(F(" s apart"));

  } else {

    Console.println(F("stay off until power is switched on again"));

  }
}

// ---- Boot -------------------------------------------------------------------------------

void ConfigMemHelper_initialize(openlcb_node_t *command_station_node) {

  _cs_node = command_station_node;
  _storage_ok = RPiPicoDrivers_storage_ok();

  // Start from the defaults whatever happens: it is what the node runs on if there is
  // no usable EEPROM, and what fills any part of the image a partial load did not.
  _load_defaults(&ConfigMemHelper_config_data);

  if (!_storage_ok) {

    Console.println(F("*** I2C EEPROM did not answer -- running on compiled-in defaults, NOTHING WILL BE SAVED"));
    _apply_all();
    return;

  }

  _boot_stored_version = NodeIdentity_read_eeprom_version();

  if (_boot_stored_version == EEPROM_VERSION) {

    if (_storage_read(0, &ConfigMemHelper_config_data, sizeof(ConfigMemHelper_config_data))) {

      // Reset Control (the CDI segment of that name): what the last session asked this reset to
      // do. It is read from the image exactly as stored, before anything is repaired, and acted
      // on once -- the defaults it writes have the flag back at Normal Operation.
      uint8_t reset_flag = ConfigMemHelper_config_data.reset_control.flag;

      if (reset_flag == CSCFG_RESET_NEW_EVENT_IDS || reset_flag == CSCFG_RESET_FACTORY_DEFAULTS) {

        Console.print(F("Reset Control asks for: "));
        Console.println(_reset_flag_label(reset_flag));
        Console.println(F("  -> clearing the configuration to defaults, the Accessory Map too (the node ID is not touched; this node creates no event IDs of its own, so both clearing choices are the same clear)"));

        if (_write_defaults_to_storage()) {

          _boot_wrote_defaults = true;
          _boot_reset_flag = reset_flag;
          Console.println(F("  -> done, Reset Control is back at Normal Operation"));

        } else {

          Console.println(F("*** The EEPROM did not take the clear -- running on compiled-in defaults, nothing will be saved"));
          _storage_ok = false;
          _load_defaults(&ConfigMemHelper_config_data);

        }

        _apply_all();
        return;

      }

      if (_sanitize(&ConfigMemHelper_config_data)) {

        Console.println(_storage_write(0, &ConfigMemHelper_config_data, sizeof(ConfigMemHelper_config_data))
                       ? F("Configuration memory: values that were out of range were repaired, in the EEPROM too")
                       : F("Configuration memory: values that were out of range were repaired in RAM only -- the EEPROM write failed"));

      }

      Console.println(F("Configuration memory loaded from the EEPROM"));
      _apply_all();
      return;

    }

    Console.println(F("*** Configuration memory read failed -- running on compiled-in defaults, nothing will be saved"));
    _storage_ok = false;
    _load_defaults(&ConfigMemHelper_config_data);
    _apply_all();
    return;

  }

  if (_boot_stored_version == 0xFF) {

    Console.println(F("EEPROM has no configuration layout marker (blank chip, or another firmware's) -- writing defaults"));

  } else {

    Console.print(F("EEPROM layout marker is 0x"));
    Console.print(_boot_stored_version, HEX);
    Console.print(F(", this firmware's is 0x"));
    Console.print(EEPROM_VERSION, HEX);
    Console.println(F(" -- writing defaults"));

  }

  if (_write_defaults_to_storage()) {

    _boot_wrote_defaults = true;
    Console.println(F("Default configuration written"));

  } else {

    Console.println(F("*** The EEPROM answers but did not keep the write (write-protected?) -- running on compiled-in defaults, nothing will be saved"));
    _storage_ok = false;
    _load_defaults(&ConfigMemHelper_config_data);

  }

  _apply_all();
}

bool ConfigMemHelper_storage_ok(void) {

  return _storage_ok;
}

bool ConfigMemHelper_is_command_station_node(openlcb_node_t *openlcb_node) {

  return openlcb_node != NULL && openlcb_node == _cs_node;
}

// ---- LCC hooks --------------------------------------------------------------------------

// A train node has no configuration memory, but the library's SNIP reply still reads its user
// name (address 0, CONFIG_MEM_CONFIG_USER_NAME_OFFSET) and user description (address 63) through
// this hook. They are made up from the node's DCC address (the user, 2026-09-27): throttles such
// as the TCS UWT-100 list train nodes by name, and a locomotive's address is usually its road
// number. Name "143"; a long address that could also be short gets " (L)", as JMRI writes it.
// Description "DCC address 143, long". Nothing is stored; Phase 15's roster names could replace
// the name later.
static void _train_snip_user_read(openlcb_node_t *openlcb_node, uint32_t address, uint16_t count, uint8_t *out) {

  uint16_t dcc_address = OpenLcbApplicationTrain_get_dcc_address(openlcb_node);

  if (dcc_address == 0) {

    return;   // not a train node, or not set up yet: empty, as before

  }

  bool is_long = OpenLcbApplicationTrain_is_long_address(openlcb_node);

  // The user name and description as they sit in configuration memory: 63 + 64 bytes, each
  // NUL-terminated and zero-padded.
  char image[CONFIG_MEM_CONFIG_USER_DESCRIPTION_OFFSET + LEN_SNIP_USER_DESCRIPTION_BUFFER];
  memset(image, 0, sizeof(image));

  snprintf(&image[CONFIG_MEM_CONFIG_USER_NAME_OFFSET], LEN_SNIP_USER_NAME_BUFFER, "%u%s",
           dcc_address, (is_long && dcc_address <= 127) ? " (L)" : "");
  snprintf(&image[CONFIG_MEM_CONFIG_USER_DESCRIPTION_OFFSET], LEN_SNIP_USER_DESCRIPTION_BUFFER,
           "DCC address %u, %s", dcc_address, is_long ? "long" : "short");

  if (address < sizeof(image)) {

    size_t available = sizeof(image) - address;
    memcpy(out, &image[address], (available < count) ? available : count);

  }
}

uint16_t ConfigMemHelper_config_mem_read(openlcb_node_t *openlcb_node, uint32_t address, uint16_t count, configuration_memory_buffer_t *buffer) {

  uint8_t *out = (uint8_t *) buffer;

  if (count > sizeof(*buffer)) {

    count = (uint16_t) sizeof(*buffer);

  }

  // Zero first: whatever is not filled below reads as zero. That matters even for a
  // "failed" read -- the library's SNIP code copies the buffer without looking at what
  // this returns, so an untouched buffer would go out as garbage in the user name.
  memset(out, 0, count);

  if (openlcb_node == NULL) {

    return count;

  }

  if (openlcb_node != _cs_node) {

    _train_snip_user_read(openlcb_node, address, count, out);
    return count;

  }

  if (address < sizeof(ConfigMemHelper_config_data)) {

    size_t available = sizeof(ConfigMemHelper_config_data) - address;
    memcpy(out, (const uint8_t *) &ConfigMemHelper_config_data + address, (available < count) ? available : count);

  }

  // Addresses past the image are unmapped configuration space: zeros, and not an error.

  return count;
}

static void _on_config_written(uint32_t address, uint16_t count) {

  uint32_t end = address + count;

  const uint32_t reset_at = offsetof(config_mem_t, reset_control.flag);
  const uint32_t resume_at = offsetof(config_mem_t, options.resume_after_emergency);
  const uint32_t timeout_at = offsetof(config_mem_t, options.presence_timeout_ms_be);

  if (address <= reset_at && end > reset_at) {

    // Nothing happens now -- Reset Control is read at the next boot. Say so, loudly for the
    // two choices that wipe things, so a stray write to it is noticed before the reboot.
    uint8_t flag = ConfigMemHelper_config_data.reset_control.flag;

    Console.print(F("Config: Reset Control = "));
    Console.print(_reset_flag_label(flag));

    if (flag == CSCFG_RESET_NEW_EVENT_IDS || flag == CSCFG_RESET_FACTORY_DEFAULTS) {

      Console.println(F("  *** the configuration will be CLEARED at the next reset or reboot ***"));

    } else {

      Console.println(F("  (acts at the next reset)"));

    }

  }

  if (address <= resume_at && end > resume_at) {

    Console.print(F("Config: behavior after power returns = "));
    Console.println(ConfigMemHelper_config_data.options.resume_after_emergency == CSCFG_RESUME_AT_SET_SPEED
                   ? F("resume at Set Speed") : F("stay stopped until the throttle sends a new speed"));

  }

  if (address < timeout_at + 2 && end > timeout_at) {

    _apply_presence_timeout();

  }

  if (address < CSCFG_ADDR_SHORT + CSCFG_LEN_SHORT && end > CSCFG_ADDR_SHORT) {

    // A value outside what the CDI offers (a tool that ignores <min>/<max>) is put back to its
    // default, in the EEPROM as well as here, so the stored image never holds something the
    // protection is not using.
    if (_sanitize_short(&ConfigMemHelper_config_data) && _storage_ok
        && !_storage_write(CSCFG_ADDR_SHORT, &ConfigMemHelper_config_data.short_circuit, sizeof(ConfigMemHelper_config_data.short_circuit))) {

      Console.println(F("Config: writing the corrected short circuit settings to the EEPROM FAILED"));

    }

    _apply_protection();
    _print_short_settings(F("Config: short circuit protection: "));

  }

  if (address < CSCFG_ADDR_METERS + CSCFG_LEN_METERS && end > CSCFG_ADDR_METERS) {

    if (_sanitize_meters(&ConfigMemHelper_config_data) && _storage_ok
        && !_storage_write(CSCFG_ADDR_METERS, &ConfigMemHelper_config_data.meters, sizeof(ConfigMemHelper_config_data.meters))) {

      Console.println(F("Config: writing the corrected track meter settings to the EEPROM FAILED"));

    }

    _apply_meters();
    Console.println(F("Config: track meters:"));
    CallbacksMeters_print_status();

  }

  if (address < CSCFG_ADDR_METER_SENS + CSCFG_LEN_METER_SENS && end > CSCFG_ADDR_METER_SENS) {

    if (_sanitize_meter_sens(&ConfigMemHelper_config_data) && _storage_ok
        && !_storage_write(CSCFG_ADDR_METER_SENS, &ConfigMemHelper_config_data.meter_sens, sizeof(ConfigMemHelper_config_data.meter_sens))) {

      Console.println(F("Config: writing the corrected meter sensitivity settings to the EEPROM FAILED"));

    }

    _apply_meters();
    Console.println(F("Config: track meters:"));
    CallbacksMeters_print_status();

  }

  if (address < CSCFG_ADDR_DISPLAY + CSCFG_LEN_DISPLAY && end > CSCFG_ADDR_DISPLAY) {

    if (_sanitize_display(&ConfigMemHelper_config_data) && _storage_ok
        && !_storage_write(CSCFG_ADDR_DISPLAY, &ConfigMemHelper_config_data.display, sizeof(ConfigMemHelper_config_data.display))) {

      Console.println(F("Config: writing the corrected display and console settings to the EEPROM FAILED"));

    }

    _apply_display();
    _print_display_settings(F("Config: "));

  }

  // Web Page (17d): callbacks_web.cpp follows the setting by itself; a reply under way still goes
  // out before the page closes.
  if (address < CSCFG_ADDR_WEB + CSCFG_LEN_WEB && end > CSCFG_ADDR_WEB) {

    if (_sanitize_web(&ConfigMemHelper_config_data) && _storage_ok
        && !_storage_write(CSCFG_ADDR_WEB, &ConfigMemHelper_config_data.web, sizeof(ConfigMemHelper_config_data.web))) {

      Console.println(F("Config: writing the corrected Web Page setting to the EEPROM FAILED"));

    }

    Console.print(F("Config: web page "));
    Console.println(ConfigMemHelper_web_mode_name(ConfigMemHelper_config_data.web.mode));

  }

  // Web Screen (20b): callbacks_web.cpp reads it on every /draw, so a browser follows it at its next request.
  if (address < CSCFG_ADDR_WEB_SCREEN + CSCFG_LEN_WEB_SCREEN && end > CSCFG_ADDR_WEB_SCREEN) {

    if (_sanitize_web_screen(&ConfigMemHelper_config_data) && _storage_ok
        && !_storage_write(CSCFG_ADDR_WEB_SCREEN, &ConfigMemHelper_config_data.web_screen, sizeof(ConfigMemHelper_config_data.web_screen))) {

      Console.println(F("Config: writing the corrected Web Screen setting to the EEPROM FAILED"));

    }

    Console.print(F("Config: web screen "));
    Console.println(ConfigMemHelper_web_screen_name(ConfigMemHelper_config_data.web_screen.mode));

  }

  // Trip Scope (Phase 16): read by Core 1 at the next trip.
  if (address < CSCFG_ADDR_TRIP_SCOPE + CSCFG_LEN_TRIP_SCOPE && end > CSCFG_ADDR_TRIP_SCOPE) {

    if (_sanitize_trip_scope(&ConfigMemHelper_config_data) && _storage_ok
        && !_storage_write(CSCFG_ADDR_TRIP_SCOPE, &ConfigMemHelper_config_data.trip_scope, sizeof(ConfigMemHelper_config_data.trip_scope))) {

      Console.println(F("Config: writing the corrected Trip Scope setting to the EEPROM FAILED"));

    }

    _apply_boosters();
    Console.println(ConfigMemHelper_trip_takes_layout() ? F("Config: a trip here switches off the whole layout (sends Emergency Off)")
                                                       : F("Config: a trip here switches off this district only"));

  }

  // Boosters (Phase 16): the tracker reloads the list on its next pass.
  if (address < CSCFG_ADDR_BOOSTERS + CSCFG_LEN_BOOSTERS && end > CSCFG_ADDR_BOOSTERS) {

    if (_sanitize_boosters(&ConfigMemHelper_config_data) && _storage_ok
        && !_storage_write(CSCFG_ADDR_BOOSTERS, &ConfigMemHelper_config_data.boosters, sizeof(ConfigMemHelper_config_data.boosters))) {

      Console.println(F("Config: writing the corrected Boosters settings to the EEPROM FAILED"));

    }

    _boosters_full_warned = false;
    _apply_boosters();
    Console.println(ConfigMemHelper_boosters_monitoring() ? F("Config: boosters followed; their list may have changed")
                                                         : F("Config: boosters ignored (Boosters, Monitoring)"));

  }

  // RailCom Detector (2026-11-27): read by callbacks_presence at boot, as the library reads event IDs.
  if (address < CSCFG_ADDR_DETECTOR + CSCFG_LEN_DETECTOR && end > CSCFG_ADDR_DETECTOR) {

    if (_sanitize_detector(&ConfigMemHelper_config_data) && _storage_ok
        && !_storage_write(CSCFG_ADDR_DETECTOR, &ConfigMemHelper_config_data.detector, sizeof(ConfigMemHelper_config_data.detector))) {

      Console.println(F("Config: writing the corrected Detector Event ID to the EEPROM FAILED"));

    }

    Console.println(F("Config: the Detector Event ID was written; it takes effect at the next reboot"));

  }

  if (address < CSCFG_ADDR_WIFI + CSCFG_LEN_WIFI && end > CSCFG_ADDR_WIFI) {

    if (_sanitize_wifi(&ConfigMemHelper_config_data) && _storage_ok
        && !_storage_write(CSCFG_ADDR_WIFI, &ConfigMemHelper_config_data.wifi, sizeof(ConfigMemHelper_config_data.wifi))) {

      Console.println(F("Config: writing the corrected WiFi settings to the EEPROM FAILED"));

    }

    CallbacksHub_wifi_settings_changed(false);   // once JMRI's save has finished (callbacks_hub.h)
  }

  if (address < CSCFG_ADDR_HUB + CSCFG_LEN_HUB && end > CSCFG_ADDR_HUB) {

    if (ConfigMemHelper_config_data.hub.usb != CSCFG_USB_CONSOLE && ConfigMemHelper_config_data.hub.usb != CSCFG_USB_HUB) {

      ConfigMemHelper_config_data.hub.usb = CSCFG_USB_CONSOLE;

      if (_storage_ok) {
        _storage_write(CSCFG_ADDR_HUB, &ConfigMemHelper_config_data.hub, sizeof(ConfigMemHelper_config_data.hub));
      }
    }

    CallbacksHub_set_usb(ConfigMemHelper_config_data.hub.usb == CSCFG_USB_HUB);
  }

  if (address < CSCFG_ADDR_THROTTLE + CSCFG_LEN_THROTTLE && end > CSCFG_ADDR_THROTTLE) {

    if (_sanitize_throttle(&ConfigMemHelper_config_data) && _storage_ok
        && !_storage_write(CSCFG_ADDR_THROTTLE, ConfigMemHelper_config_data.throttle_function, sizeof(ConfigMemHelper_config_data.throttle_function))) {

      Console.println(F("Config: writing the corrected throttle screen settings to the EEPROM FAILED"));

    }

    // Nothing to apply: the throttle page reads the setting on every tap.
  }

  if (address < CSCFG_ADDR_GATEWAY + CSCFG_LEN_GATEWAY && end > CSCFG_ADDR_GATEWAY) {

    if (_sanitize_gateway(&ConfigMemHelper_config_data) && _storage_ok
        && !_storage_write(CSCFG_ADDR_GATEWAY, &ConfigMemHelper_config_data.gateway, sizeof(ConfigMemHelper_config_data.gateway))) {

      Console.println(F("Config: writing the corrected DCC gateway settings to the EEPROM FAILED"));

    }

    _apply_gateway();
    Console.println(F("Config: DCC gateway:"));
    CallbacksAccessory_print_status();

  }

  // Accessory Map (19b): repair only the lines the write reached, then the map forgets their
  // states, which may no longer mean the same thing.
  if (address < CSCFG_ADDR_MAP + CSCFG_LEN_MAP && end > CSCFG_ADDR_MAP) {

    uint8_t first = 0;
    uint8_t last = CSCFG_MAP_LINES - 1;

    if (address >= CSCFG_ADDR_MAP_LINES) {

      first = (uint8_t) ((address - CSCFG_ADDR_MAP_LINES) / CSCFG_LEN_MAP_LINE);

    }

    if (end <= CSCFG_ADDR_MAP_LINES) {

      last = 0;   // only the head: no line to look at beyond the first

    } else if (end - CSCFG_ADDR_MAP_LINES <= (uint32_t) CSCFG_MAP_LINES * CSCFG_LEN_MAP_LINE) {

      last = (uint8_t) ((end - 1 - CSCFG_ADDR_MAP_LINES) / CSCFG_LEN_MAP_LINE);

    }

    // The head and the lines looked at, not the whole 2.4 KB: the tool is waiting on this write.
    if (_sanitize_map(&ConfigMemHelper_config_data, first, last) && _storage_ok
        && !(_storage_write(CSCFG_ADDR_MAP, &ConfigMemHelper_config_data.map, CSCFG_LEN_MAP_HEAD)
             && _storage_write(CSCFG_ADDR_MAP_LINES + (uint32_t) first * CSCFG_LEN_MAP_LINE, &ConfigMemHelper_config_data.map.line[first],
                               (size_t) (last - first + 1) * CSCFG_LEN_MAP_LINE))) {

      Console.println(F("Config: writing the corrected Accessory Map to the EEPROM FAILED"));

    }

    if (end > CSCFG_ADDR_MAP_LINES) {

      CallbacksAccyMap_config_changed(first, last);

    }

  }
}

uint16_t ConfigMemHelper_config_mem_write(openlcb_node_t *openlcb_node, uint32_t address, uint16_t count, configuration_memory_buffer_t *buffer) {

  if (openlcb_node == NULL || openlcb_node != _cs_node) {

    return 0;   // a train node has no configuration memory to write

  }

  // Only the bytes the image covers can be written. Anything else is refused outright
  // rather than clamped: a short "success" would look like the tool's data was kept.
  if (count == 0 || count > sizeof(*buffer) || address >= sizeof(ConfigMemHelper_config_data) || (address + count) > sizeof(ConfigMemHelper_config_data)) {

    return 0;

  }

  // EEPROM first, RAM image second, so the two cannot disagree after a failed write. With
  // no usable EEPROM (announced at boot) the write is accepted into RAM for this run only.
  if (_storage_ok && RPiPicoDrivers_config_mem_write(openlcb_node, address, count, buffer) != count) {

    return 0;

  }

  memcpy((uint8_t *) &ConfigMemHelper_config_data + address, (const uint8_t *) buffer, count);

  _on_config_written(address, count);

  return count;
}

// ---- Settings ---------------------------------------------------------------------------

bool ConfigMemHelper_resume_after_emergency(void) {

  return ConfigMemHelper_config_data.options.resume_after_emergency == CSCFG_RESUME_AT_SET_SPEED;
}

uint8_t ConfigMemHelper_max_active_locomotives(void) {

  return ConfigMemHelper_config_data.options.max_active_locomotives;
}

// ---- Accessory Map ----------------------------------------------------------------------

const config_map_line_t *ConfigMemHelper_map_line(uint8_t line) {

  return (line < CSCFG_MAP_LINES) ? &ConfigMemHelper_config_data.map.line[line] : NULL;
}

bool ConfigMemHelper_map_numbering_jmri(void) {

  return ConfigMemHelper_config_data.map.numbering == CSCFG_MAP_NUMBERING_JMRI;
}

bool ConfigMemHelper_map_refresh_at_power_on(void) {

  return ConfigMemHelper_config_data.map.refresh == CSCFG_MAP_REFRESH_ON;
}

bool ConfigMemHelper_write_map_line(uint8_t line, const config_map_line_t *data) {

  if (line >= CSCFG_MAP_LINES || !data) {

    return false;

  }

  configuration_memory_buffer_t buffer;
  memcpy(buffer, data, sizeof(*data));

  return ConfigMemHelper_config_mem_write(_cs_node, CSCFG_ADDR_MAP_LINES + (uint32_t) line * CSCFG_LEN_MAP_LINE,
                                          (uint16_t) sizeof(*data), &buffer) == sizeof(*data);
}

// ---- Remembered locomotives -------------------------------------------------------------

static void _trains_changed(void) {

  _trains_dirty = true;
  _trains_flush_ticks = TRAINS_FLUSH_QUIET_TICKS;   // every change restarts the quiet second
}

static void _flush_trains(void) {

  _trains_dirty = false;

  if (!_storage_ok) {

    return;

  }

  if (!_storage_write(CSCFG_ADDR_TRAINS, ConfigMemHelper_config_data.trains, sizeof(ConfigMemHelper_config_data.trains))) {

    Console.println(F("Config: writing the locomotive list to the EEPROM FAILED"));

  }
}

bool ConfigMemHelper_wifi_on(void) {

  return ConfigMemHelper_config_data.wifi.mode != CSCFG_WIFI_OFF;
}

uint8_t ConfigMemHelper_wifi_mode(void) {

  return ConfigMemHelper_config_data.wifi.mode;
}

const char *ConfigMemHelper_wifi_mode_name(uint8_t mode) {

  switch (mode) {
    case CSCFG_WIFI_OFF: return "off";
    case CSCFG_WIFI_ON:  return "on";
    case CSCFG_WIFI_AP:  return "access point";
    default:             return "?";
  }
}

const char *ConfigMemHelper_wifi_ssid(void) {

  return ConfigMemHelper_config_data.wifi.ssid;
}

const char *ConfigMemHelper_wifi_password(void) {

  return ConfigMemHelper_config_data.wifi.password;
}

bool ConfigMemHelper_usb_hub(void) {

  return ConfigMemHelper_config_data.hub.usb == CSCFG_USB_HUB;
}

void ConfigMemHelper_set_usb_hub(bool hub) {

  ConfigMemHelper_config_data.hub.usb = hub ? CSCFG_USB_HUB : CSCFG_USB_CONSOLE;

  if (_storage_ok && !_storage_write(CSCFG_ADDR_HUB, &ConfigMemHelper_config_data.hub, sizeof(ConfigMemHelper_config_data.hub))) {
    Console.println(F("Config: writing the USB port setting to the EEPROM FAILED"));
  }

  CallbacksHub_set_usb(hub);
}

// A choice made on the Settings page's cycling [WiFi] button, waiting out its 3 s
// (ConfigMemHelper_choose_wifi_mode()).
#define WIFI_CHOICE_DELAY_MS  3000
static int8_t   _wifi_choice = -1;               // -1: none waiting
static uint32_t _wifi_choice_ms = 0;             // when it was last changed

static void _set_wifi_mode(uint8_t mode, const __FlashStringHelper *by) {

  _wifi_choice = -1;                             // a choice still waiting is overtaken

  if (mode == ConfigMemHelper_config_data.wifi.mode) {
    Console.print(F("WiFi: already "));          // no change: nothing to store, and the link stays
    Console.println(ConfigMemHelper_wifi_mode_name(mode));
    return;
  }

  ConfigMemHelper_config_data.wifi.mode = mode;

  if (_storage_ok && !_storage_write(CSCFG_ADDR_WIFI, &ConfigMemHelper_config_data.wifi.mode, sizeof(ConfigMemHelper_config_data.wifi.mode))) {
    Console.println(F("Config: writing the WiFi setting to the EEPROM FAILED"));
  }

  Console.print(F("WiFi: set to "));
  Console.print(ConfigMemHelper_wifi_mode_name(mode));
  Console.print(F(" ("));
  Console.print(by);
  Console.println(F(")"));

  if (mode == CSCFG_WIFI_ON && ConfigMemHelper_config_data.wifi.ssid[0] == '\0') {
    Console.println(F("WiFi: no network name set, so the station opens its own access point"));
  }

  CallbacksHub_wifi_settings_changed(true);
}

void ConfigMemHelper_set_wifi_on(bool on) {

  _set_wifi_mode(on ? CSCFG_WIFI_ON : CSCFG_WIFI_OFF, F("the display"));
}

void ConfigMemHelper_choose_wifi_mode(uint8_t mode) {

  if (mode != CSCFG_WIFI_OFF && mode != CSCFG_WIFI_ON && mode != CSCFG_WIFI_AP) {
    return;
  }

  _wifi_choice = (int8_t)mode;
  _wifi_choice_ms = millis();
}

bool ConfigMemHelper_wifi_mode_chosen(uint8_t *mode) {

  if (_wifi_choice < 0) {
    return false;
  }

  *mode = (uint8_t)_wifi_choice;
  return true;
}

#if defined(PICO_CYW43_SUPPORTED)   // Phase 17a

// 0-terminated within max_len characters, every one printable ASCII: what _sanitize_string() keeps.
static bool _printable_within(const char *s, size_t max_len) {

  size_t len = strnlen(s, max_len + 1);

  if (len > max_len) {
    return false;
  }

  for (size_t i = 0; i < len; i++) {
    if ((uint8_t) s[i] < 32 || (uint8_t) s[i] > 126) {
      return false;
    }
  }

  return true;
}

bool ConfigMemHelper_wifi_ssid_valid(const char *ssid) {

  return ssid != NULL && _printable_within(ssid, CSCFG_LEN_WIFI_SSID - 1);
}

bool ConfigMemHelper_wifi_password_valid(const char *password) {

  if (password == NULL || !_printable_within(password, CSCFG_LEN_WIFI_PASSWORD - 1)) {
    return false;
  }

  size_t len = strlen(password);

  return len == 0 || len >= CS_WIFI_PASSWORD_MIN_LEN;
}

// A WiFi string, stored as a CDI write is: through ConfigMemHelper_config_mem_write(), whose
// _on_config_written() hands the change to the hub (applied once the WiFi writes have stopped for
// 3 s, callbacks_hub.h). The whole field is written, zero-padded.
static_assert(CSCFG_LEN_WIFI_SSID <= sizeof(configuration_memory_buffer_t)
              && CSCFG_LEN_WIFI_PASSWORD <= sizeof(configuration_memory_buffer_t), "a WiFi string is one config memory write");

static bool _store_wifi_string(uint32_t address, uint16_t size, const char *value) {

  configuration_memory_buffer_t buffer;

  memset(buffer, 0, sizeof(buffer));
  memcpy(buffer, value, strnlen(value, size - 1));

  return _cs_node != NULL && ConfigMemHelper_config_mem_write(_cs_node, address, size, &buffer) == size;
}

bool ConfigMemHelper_set_wifi_ssid(const char *ssid) {

  if (!ConfigMemHelper_wifi_ssid_valid(ssid)) {

    Console.println(F("WiFi: network name not stored -- 32 printable characters at most"));
    return false;

  }

  if (!_store_wifi_string(offsetof(config_mem_t, wifi.ssid), CSCFG_LEN_WIFI_SSID, ssid)) {

    Console.println(F("WiFi: storing the network name FAILED"));
    return false;

  }

  if (ssid[0] == '\0') {

    Console.println(F("WiFi: network name cleared -- no network to join"));

  } else {

    Console.print(F("WiFi: network name set to \""));
    Console.print(ssid);
    Console.println(F("\" -- applied 3 s after the last WiFi change"));

  }

  return true;
}

bool ConfigMemHelper_set_wifi_password(const char *password) {

  if (!ConfigMemHelper_wifi_password_valid(password)) {

    Console.println(F("WiFi: password not stored -- 8 to 63 printable characters, or none for an open network"));
    return false;

  }

  if (!_store_wifi_string(offsetof(config_mem_t, wifi.password), CSCFG_LEN_WIFI_PASSWORD, password)) {

    Console.println(F("WiFi: storing the password FAILED"));
    return false;

  }

  Console.println(password[0] == '\0' ? F("WiFi: password cleared (an open network) -- applied 3 s after the last WiFi change")
                                      : F("WiFi: password set -- applied 3 s after the last WiFi change"));

  return true;
}

bool ConfigMemHelper_set_wifi_credentials(const char *ssid, const char *password) {

  if (!ConfigMemHelper_wifi_ssid_valid(ssid) || !ConfigMemHelper_wifi_password_valid(password)) {

    Console.println(F("WiFi: network credentials not stored -- a name of 32 characters at most, a password of 8 to 63 or none"));
    return false;

  }

  if (!_store_wifi_string(offsetof(config_mem_t, wifi.ssid), CSCFG_LEN_WIFI_SSID, ssid)
      || !_store_wifi_string(offsetof(config_mem_t, wifi.password), CSCFG_LEN_WIFI_PASSWORD, password)) {

    Console.println(F("WiFi: storing the network credentials FAILED"));
    return false;

  }

  Console.print(F("WiFi: network credentials set: \""));
  Console.print(ssid);
  Console.println(password[0] ? F("\" with a password -- applied now") : F("\", an open network -- applied now"));

  // Both are stored: no need to wait out the 3 s that lets two separate CDI writes land together.
  CallbacksHub_wifi_settings_changed(true);

  return true;
}

void ConfigMemHelper_print_wifi(void) {

  const config_mem_t *config = &ConfigMemHelper_config_data;
  char link[80];   // the access point's line is ~72 (17c; 48 cut it short, found 2026-10-14)

  Console.print(F("WiFi: "));
  Console.print(ConfigMemHelper_wifi_mode_name(config->wifi.mode));
  if (config->wifi.mode == CSCFG_WIFI_ON && config->wifi.ssid[0] == '\0') {
    Console.print(F(" (no network name: the access point)"));
  }
  Console.print(F(", network "));

  if (config->wifi.ssid[0] == '\0') {

    Console.print(F("none"));

  } else {

    Console.print(F("\""));
    Console.print(config->wifi.ssid);
    Console.print(F("\""));

  }

  Console.print(F(", password: "));

  if (config->wifi.password[0] == '\0') {

    Console.println(F("none (an open network)"));

  } else {

    Console.print(strlen(config->wifi.password));
    Console.println(F(" characters"));

  }

  CallbacksHub_wifi_status(link, sizeof(link));
  Console.print(F("WiFi: link: "));
  Console.println(link);
}

#endif /* PICO_CYW43_SUPPORTED */

bool ConfigMemHelper_clock_24h(void) {

  return ConfigMemHelper_config_data.display.clock_format == CSCFG_CLOCK_24H;
}

void ConfigMemHelper_set_clock_24h(bool on) {

  ConfigMemHelper_config_data.display.clock_format = on ? CSCFG_CLOCK_24H : CSCFG_CLOCK_12H;

  if (_storage_ok && !_storage_write(CSCFG_ADDR_DISPLAY, &ConfigMemHelper_config_data.display, sizeof(ConfigMemHelper_config_data.display))) {
    Console.println(F("Config: writing the clock format to the EEPROM FAILED"));
  }
}

bool ConfigMemHelper_console_traffic(void) {

  return ConfigMemHelper_config_data.display.console_traffic == CSCFG_TRAFFIC_SHOW;
}

void ConfigMemHelper_set_console_traffic(bool shown) {

  ConfigMemHelper_config_data.display.console_traffic = shown ? CSCFG_TRAFFIC_SHOW : CSCFG_TRAFFIC_HIDE;

  if (_storage_ok && !_storage_write(CSCFG_ADDR_DISPLAY, &ConfigMemHelper_config_data.display, sizeof(ConfigMemHelper_config_data.display))) {
    Console.println(F("Config: writing the console traffic setting to the EEPROM FAILED"));
  }

  _apply_display();
  Console.println(shown ? F("Console: debug messages (the Rx/Tx line for every CAN frame) shown") : F("Console: debug messages hidden"));
}

uint8_t ConfigMemHelper_web_mode(void) {

  return ConfigMemHelper_config_data.web.mode;
}

const char *ConfigMemHelper_web_mode_name(uint8_t mode) {

  switch (mode) {
    case CSCFG_WEB_OPEN:     return "open";
    case CSCFG_WEB_SETTINGS: return "settings only";
    case CSCFG_WEB_CLOSED:   return "closed";
    default:                 return "?";
  }
}

// A choice made on the Settings page's cycling [Web Page] button, waiting out its 3 s
// (ConfigMemHelper_choose_web_mode()); WIFI_CHOICE_DELAY_MS, the same 3 s.
static int8_t   _web_choice = -1;                // -1: none waiting
static uint32_t _web_choice_ms = 0;              // when it was last changed

static void _set_web_mode(uint8_t mode, const __FlashStringHelper *by) {

  _web_choice = -1;                              // a choice still waiting is overtaken

  if (mode == ConfigMemHelper_config_data.web.mode) {
    Console.print(F("Web page: already "));
    Console.println(ConfigMemHelper_web_mode_name(mode));
    return;
  }

  ConfigMemHelper_config_data.web.mode = mode;

  if (_storage_ok && !_storage_write(CSCFG_ADDR_WEB, &ConfigMemHelper_config_data.web, sizeof(ConfigMemHelper_config_data.web))) {
    Console.println(F("Config: writing the Web Page setting to the EEPROM FAILED"));
  }

  Console.print(F("Web page: set to "));
  Console.print(ConfigMemHelper_web_mode_name(mode));
  Console.print(F(" ("));
  Console.print(by);
  Console.println(F(")"));
}

void ConfigMemHelper_choose_web_mode(uint8_t mode) {

  if (mode != CSCFG_WEB_OPEN && mode != CSCFG_WEB_SETTINGS && mode != CSCFG_WEB_CLOSED) {
    return;
  }

  _web_choice = (int8_t)mode;
  _web_choice_ms = millis();
}

bool ConfigMemHelper_web_mode_chosen(uint8_t *mode) {

  if (_web_choice < 0) {
    return false;
  }

  *mode = (uint8_t)_web_choice;
  return true;
}

uint8_t ConfigMemHelper_web_screen(void) {

  return ConfigMemHelper_config_data.web_screen.mode;
}

const char *ConfigMemHelper_web_screen_name(uint8_t mode) {

  switch (mode) {
    case CSCFG_SCREEN_VIEW:  return "view only";
    case CSCFG_SCREEN_TOUCH: return "view and touch";
    case CSCFG_SCREEN_OFF:   return "off";
    default:                 return "?";
  }
}

// The console's `web screen view | touch | off` (Phase 20b): stored, and followed from the next request.
static void _set_web_screen(uint8_t mode) {

  if (mode == ConfigMemHelper_config_data.web_screen.mode) {
    Console.print(F("Web screen: already "));
    Console.println(ConfigMemHelper_web_screen_name(mode));
    return;
  }

  ConfigMemHelper_config_data.web_screen.mode = mode;

  if (_storage_ok && !_storage_write(CSCFG_ADDR_WEB_SCREEN, &ConfigMemHelper_config_data.web_screen, sizeof(ConfigMemHelper_config_data.web_screen))) {
    Console.println(F("Config: writing the Web Screen setting to the EEPROM FAILED"));
  }

  Console.print(F("Web screen: set to "));
  Console.print(ConfigMemHelper_web_screen_name(mode));
  Console.println(F(" (the console)"));
}

bool ConfigMemHelper_function_momentary(uint8_t fn) {

  return fn < CSCFG_THROTTLE_FUNCTIONS && ConfigMemHelper_config_data.throttle_function[fn] == CSCFG_FN_MOMENTARY;
}

bool ConfigMemHelper_get_train_slot(uint8_t index, uint16_t *dcc_address, bool *is_long) {

  if (index >= CSCFG_TRAIN_SLOTS) {

    return false;

  }

  const config_train_slot_t *slot = &ConfigMemHelper_config_data.trains[index];
  uint16_t address = _get_be16(slot->address_be);

  if (!_train_slot_valid(address, slot->type)) {

    return false;

  }

  *dcc_address = address;
  *is_long = (slot->type == CSCFG_TRAIN_TYPE_LONG);

  return true;
}

bool ConfigMemHelper_train_remember(uint16_t dcc_address, bool is_long) {

  uint8_t type = is_long ? CSCFG_TRAIN_TYPE_LONG : CSCFG_TRAIN_TYPE_SHORT;

  if (!_train_slot_valid(dcc_address, type)) {

    return false;   // not something a slot could hold (address 0, or out of range)

  }

  int first_empty = -1;

  for (int i = 0; i < CSCFG_TRAIN_SLOTS; i++) {

    const config_train_slot_t *slot = &ConfigMemHelper_config_data.trains[i];
    uint16_t address = _get_be16(slot->address_be);

    if (address == dcc_address && slot->type == type) {

      return true;   // already listed

    }

    if (address == 0 && first_empty < 0) {

      first_empty = i;

    }

  }

  if (first_empty < 0) {

    Console.print(F("Config: locomotive list is full -- locomotive "));
    _print_train_address(dcc_address, type);
    Console.println(F(" will not be re-created after a reboot (clear an entry in the CDI's Active Locomotives)"));
    return false;

  }

  config_train_slot_t *slot = &ConfigMemHelper_config_data.trains[first_empty];
  _put_be16(slot->address_be, dcc_address);
  slot->type = type;
  _trains_changed();

  return true;
}

void ConfigMemHelper_train_forget(uint16_t dcc_address, bool is_long) {

  uint8_t type = is_long ? CSCFG_TRAIN_TYPE_LONG : CSCFG_TRAIN_TYPE_SHORT;

  for (int i = 0; i < CSCFG_TRAIN_SLOTS; i++) {

    config_train_slot_t *slot = &ConfigMemHelper_config_data.trains[i];

    if (_get_be16(slot->address_be) == dcc_address && slot->type == type) {

      memset(slot, 0, sizeof(*slot));
      _trains_changed();

    }

  }
}

// ---- Resets -----------------------------------------------------------------------------

bool ConfigMemHelper_reset_and_write_default(void) {

  if (!_storage_ok) {

    // Nothing to write to; the RAM image still goes back to the defaults.
    _load_defaults(&ConfigMemHelper_config_data);
    _trains_dirty = false;
    _apply_all();
    return false;

  }

  bool ok = _write_defaults_to_storage();

  if (!ok) {

    _storage_ok = false;   // it took a write that did not stick, or stopped answering
    _load_defaults(&ConfigMemHelper_config_data);

  }

  _apply_all();

  return ok;
}

bool ConfigMemHelper_reset_settings_to_default(void) {

  static config_mem_t keep;   // not on the stack: it is the size of the whole image

  keep = ConfigMemHelper_config_data;
  _load_defaults(&ConfigMemHelper_config_data);

  ConfigMemHelper_config_data.nodeid = keep.nodeid;
  memcpy(ConfigMemHelper_config_data.trains, keep.trains, sizeof(keep.trains));
  ConfigMemHelper_config_data.wifi = keep.wifi;
  ConfigMemHelper_config_data.hub = keep.hub;
  ConfigMemHelper_config_data.web = keep.web;    // how the station is reached, as WiFi (17d)
  ConfigMemHelper_config_data.web_screen = keep.web_screen;   // with Web Page (20b)
  memcpy(ConfigMemHelper_config_data.map.line, keep.map.line, sizeof(keep.map.line));   // layout data (19b)
  memcpy(ConfigMemHelper_config_data.boosters.slot, keep.boosters.slot, sizeof(keep.boosters.slot));   // layout data (16)
  ConfigMemHelper_config_data.detector = keep.detector;   // layout data: the Reporter JMRI knows (2026-11-27)

  bool ok = true;

  if (_storage_ok) {

    // The whole image, so a locomotive or booster list waiting for its quiet second goes with it.
    ok = _storage_write(0, &ConfigMemHelper_config_data, sizeof(ConfigMemHelper_config_data));
    _trains_dirty = false;
    _boosters_dirty = false;

  }

  _apply_all();

  return ok;
}

// ---- Periodic and cross-core ------------------------------------------------------------

static void _flush_boosters(void);

void ConfigMemHelper_on_100ms_timer(void) {

  // The remembered boosters (Phase 16), after their own quiet second.
  if (_boosters_dirty) {

    if (_boosters_flush_ticks > 0) {
      _boosters_flush_ticks--;
    }

    if (_boosters_flush_ticks == 0) {
      _flush_boosters();
    }
  }

  if (!_trains_dirty) {

    return;

  }

  if (_trains_flush_ticks > 0) {

    _trains_flush_ticks--;

  }

  if (_trains_flush_ticks == 0) {

    _flush_trains();

  }
}

void ConfigMemHelper_request_defaults(void) {

  _request_defaults = true;
}

void ConfigMemHelper_request_factory_reset(void) {

  _request_factory_reset = true;
}

void ConfigMemHelper_request_reboot(void) {

  _request_reboot = true;
}

void ConfigMemHelper_request_web_mode(uint8_t mode) {

  _request_web_mode = (int8_t)mode;
}

void ConfigMemHelper_request_web_screen(uint8_t mode) {

  _request_web_screen = (int8_t)mode;
}

void ConfigMemHelper_request_eeprom_stress(uint16_t seconds) {

  _request_eestress_s = seconds;
}

// ---- EEPROM stress (the console's `eestress`, bench, 2026-10-14) -----------------------------
// Does an EEPROM write disturb the programming track's ACK measurement, as the display's bus
// traffic did (callbacks_cv_activity.h)? EEPROM writes do not keep to that rule: a CDI write from
// JMRI, the remembered-locomotive list, the console's settings commands. While this runs, Core 0
// writes one 64-byte page (a page write, then the library's polling through the chip's write
// cycle of up to 5 ms) on every pass, far more than any real use, ignoring the rule on purpose.
// Its pages are outside configuration memory and beyond what LCC can address, and below the
// protected region; they are written with alternating patterns, spread over four pages.
#define EESTRESS_ADDR    32000               // 4 pages: 32000-32255
#define EESTRESS_PAGES   4
#define EESTRESS_PAGE    64
#define EESTRESS_MAX_S   300

static_assert(EESTRESS_ADDR % EESTRESS_PAGE == 0, "eestress pages are page aligned");
static_assert(EESTRESS_ADDR > CSCFG_SPACE_HIGHEST_ADDRESS, "eestress stays out of LCC's reach");
static_assert(EESTRESS_ADDR + EESTRESS_PAGES * EESTRESS_PAGE <= CONFIG_MEM_SIZE, "eestress stays below the protected region");
static_assert(EESTRESS_PAGE <= sizeof(configuration_memory_buffer_t), "one page per write");

static bool     _eestress_on = false;
static uint32_t _eestress_start_ms = 0;
static uint32_t _eestress_end_ms = 0;
static uint32_t _eestress_writes = 0;
static uint32_t _eestress_overlap = 0;       // writes made while a programming-track operation ran
static uint32_t _eestress_failed = 0;
static uint8_t  _eestress_next = 0;          // counts writes, for the page and the pattern

static void _eestress_report(const __FlashStringHelper *how) {

  Console.print(F("EEPROM stress "));
  Console.print(how);
  Console.print(F(": "));
  Console.print(_eestress_writes);
  Console.print(F(" page writes in "));
  Console.print((millis() - _eestress_start_ms) / 1000);
  Console.print(F(" s, "));
  Console.print(_eestress_overlap);
  Console.print(F(" of them during a programming-track operation"));
  if (_eestress_failed) {
    Console.print(F(", "));
    Console.print(_eestress_failed);
    Console.print(F(" FAILED"));
  }
  Console.println();
  _eestress_on = false;
}

static void _run_eestress(void) {

  int32_t request = _request_eestress_s;

  if (request >= 0) {

    _request_eestress_s = -1;

    if (request == 0) {

      if (_eestress_on) {
        _eestress_report(F("stopped"));
      } else {
        Console.println(F("EEPROM stress: not running"));
      }

    } else if (!_storage_ok) {

      Console.println(F("EEPROM stress: the EEPROM is not working (see `cfg`), nothing written"));

    } else {

      if (request > EESTRESS_MAX_S) {
        request = EESTRESS_MAX_S;
      }
      _eestress_on = true;
      _eestress_start_ms = millis();
      _eestress_end_ms = _eestress_start_ms + (uint32_t)request * 1000UL;
      _eestress_writes = _eestress_overlap = _eestress_failed = 0;
      Console.print(F("EEPROM stress: a 64-byte page write on every pass for "));
      Console.print(request);
      Console.println(F(" s, at 32000-32255 (outside configuration memory). Run `read1x 1 20` now."));

    }
  }

  if (!_eestress_on) {
    return;
  }

  if ((int32_t)(millis() - _eestress_end_ms) >= 0) {
    _eestress_report(F("done"));
    return;
  }

  configuration_memory_buffer_t page;
  memset(page, (_eestress_next & EESTRESS_PAGES) ? 0x55 : 0xAA, EESTRESS_PAGE);

  bool overlap = CallbacksCvActivity_operation_running();
  bool ok = RPiPicoDrivers_config_mem_write(NULL, EESTRESS_ADDR + (_eestress_next % EESTRESS_PAGES) * EESTRESS_PAGE,
                                            EESTRESS_PAGE, &page) == EESTRESS_PAGE;
  overlap = overlap || CallbacksCvActivity_operation_running();

  _eestress_next++;
  if (ok) {
    _eestress_writes++;
    if (overlap) {
      _eestress_overlap++;
    }
  } else {
    _eestress_failed++;
  }
}

void ConfigMemHelper_request_trains_clear(void) {

  _request_trains_clear = true;
}

void ConfigMemHelper_request_provision_confirm(void) {

  _request_provision_confirm = true;
}

void ConfigMemHelper_request_main_current_cal(uint16_t per10k) {

  _request_main_cal = per10k;
}

#if defined(PICO_CYW43_SUPPORTED)   // Phase 17a

void ConfigMemHelper_request_wifi_mode(uint8_t mode) {

  _request_wifi_mode = (int8_t)mode;
}

void ConfigMemHelper_request_wifi_print(void) {

  _request_wifi_print = true;
}

void ConfigMemHelper_request_wifi_ssid(const char *ssid) {

  critical_section_enter_blocking(&_wifi_requests.lock);
  strncpy(_wifi_requests.ssid, ssid, sizeof(_wifi_requests.ssid) - 1);
  _wifi_requests.ssid[sizeof(_wifi_requests.ssid) - 1] = '\0';
  _wifi_requests.ssid_pending = true;
  critical_section_exit(&_wifi_requests.lock);
}

void ConfigMemHelper_request_wifi_password(const char *password) {

  critical_section_enter_blocking(&_wifi_requests.lock);
  strncpy(_wifi_requests.password, password, sizeof(_wifi_requests.password) - 1);
  _wifi_requests.password[sizeof(_wifi_requests.password) - 1] = '\0';
  _wifi_requests.password_pending = true;
  critical_section_exit(&_wifi_requests.lock);
}

// Core 0: the console's `wifi` requests, in the order a user types them (name, password, on).
static void _run_wifi_requests(void) {

  char ssid[CSCFG_LEN_WIFI_SSID];
  char password[CSCFG_LEN_WIFI_PASSWORD];
  bool have_ssid = false;
  bool have_password = false;

  critical_section_enter_blocking(&_wifi_requests.lock);

  if (_wifi_requests.ssid_pending) {
    memcpy(ssid, _wifi_requests.ssid, sizeof(ssid));
    _wifi_requests.ssid_pending = false;
    have_ssid = true;
  }

  if (_wifi_requests.password_pending) {
    memcpy(password, _wifi_requests.password, sizeof(password));
    _wifi_requests.password_pending = false;
    have_password = true;
  }

  critical_section_exit(&_wifi_requests.lock);

  if (have_ssid) {
    ConfigMemHelper_set_wifi_ssid(ssid);
  }

  if (have_password) {
    ConfigMemHelper_set_wifi_password(password);
  }

  if (_request_wifi_mode >= 0) {

    uint8_t mode = (uint8_t)_request_wifi_mode;
    _request_wifi_mode = -1;
    _set_wifi_mode(mode, F("the console"));

  }

  if (_request_wifi_print) {

    _request_wifi_print = false;
    ConfigMemHelper_print_wifi();

  }
}

#endif /* PICO_CYW43_SUPPORTED */

// Before a planned reboot, the layout off (CallbacksPower_layout_off_for_reboot(); the user, 2026-11-26),
// then a quarter of a second of loop(), so the Emergency Off leaves: on CAN, and through the hub to a JMRI
// connected there. Retried each pass while the library cannot take it, for a second at most; then the
// reboot goes ahead without it, as an unplanned one would. True when the reboot may go ahead.
#define REBOOT_SEND_WAIT_MS   1000UL
#define REBOOT_DRAIN_MS        250UL

static bool _reboot_may_go(void) {

  static uint32_t first_ms = 0;
  static uint32_t sent_ms = 0;
  uint32_t now = millis();

  if (first_ms == 0) {
    first_ms = now ? now : 1;
  }

  if (sent_ms == 0) {
    if (CallbacksPower_layout_off_for_reboot()) {
      sent_ms = now ? now : 1;
    } else if (now - first_ms >= REBOOT_SEND_WAIT_MS) {
      Console.println(F("*** Emergency Off not taken in 1 s (the bus busy?): rebooting without it"));
      return true;
    } else {
      return false;
    }
  }

  return now - sent_ms >= REBOOT_DRAIN_MS;
}

void ConfigMemHelper_run(void) {

#if defined(PICO_CYW43_SUPPORTED)
  _run_wifi_requests();
#endif

  _run_eestress();

  // The Settings page's [WiFi] choice, once it has stood WIFI_CHOICE_DELAY_MS (17c, decision 14).
  if (_wifi_choice >= 0 && millis() - _wifi_choice_ms >= WIFI_CHOICE_DELAY_MS) {
    _set_wifi_mode((uint8_t)_wifi_choice, F("the display"));
  }

  // The Web Page setting (17d): the Settings page's choice after the same 3 s, the console's at once.
  if (_web_choice >= 0 && millis() - _web_choice_ms >= WIFI_CHOICE_DELAY_MS) {
    _set_web_mode((uint8_t)_web_choice, F("the display"));
  }

  if (_request_web_mode >= 0) {

    uint8_t mode = (uint8_t)_request_web_mode;
    _request_web_mode = -1;
    _set_web_mode(mode, F("the console"));

  }

  if (_request_web_screen >= 0) {

    uint8_t mode = (uint8_t)_request_web_screen;
    _request_web_screen = -1;
    _set_web_screen(mode);

  }

  if (_request_boosters_forget) {

    _request_boosters_forget = false;
    memset(ConfigMemHelper_config_data.boosters.slot, 0, sizeof(ConfigMemHelper_config_data.boosters.slot));
    _boosters_full_warned = false;
    _flush_boosters();
    CallbacksBoosters_config_changed();
    Console.println(F("Boosters: the remembered list is empty; those still reporting are listed again at their next record"));

  }

  if (_request_defaults) {

    _request_defaults = false;
    Console.println(ConfigMemHelper_reset_settings_to_default()
                    ? F("Settings reset to defaults (kept: the node name, the remembered locomotives and boosters, WiFi, the USB port, the web page settings, the Accessory Map's lines and the Detector Event ID; the node ID and the main track's current calibration are not settings)")
                    : F("*** Reset FAILED -- the EEPROM did not take the write; the settings are the defaults for this run only"));

  }

  if (_request_factory_reset) {

    _request_factory_reset = false;
    Console.println(F("Factory reset: everything back to defaults (the node ID and the main track's current calibration are kept)..."));

    if (!ConfigMemHelper_reset_and_write_default()) {

      Console.println(F("*** Factory reset FAILED -- the EEPROM did not take the write; not rebooting"));

    } else {

      _request_reboot = true;

    }

  }

  if (_request_reboot && _reboot_may_go()) {

    _request_reboot = false;

    if (_trains_dirty) {
      _flush_trains();   // the locomotive list's quiet second would not come
    }

    if (_boosters_dirty) {
      _flush_boosters();   // nor the booster list's
    }

    Console.println(F("Rebooting..."));
    Console.flush();
    delay(100);
    rp2040.reboot();

  }

  if (_request_trains_clear) {

    _request_trains_clear = false;
    memset(ConfigMemHelper_config_data.trains, 0, sizeof(ConfigMemHelper_config_data.trains));
    _flush_trains();
    Console.println(F("Remembered locomotive list cleared (train nodes that already exist stay until the next reboot)"));

  }

  if (_request_main_cal >= 0) {

    uint16_t per10k = (uint16_t)_request_main_cal;
    _request_main_cal = -1;

    if (!NodeIdentity_write_main_current_cal(per10k)) {

      Console.println(F("*** Main track current calibration NOT stored (is the EEPROM answering?) -- in use until the next reboot only"));

    } else if (per10k == 0) {

      Console.println(F("Main track current calibration erased from the EEPROM"));

    } else {

      Console.println(F("Main track current calibration stored in the EEPROM's protected region"));

    }

  }

  if (_request_provision_confirm) {

    _request_provision_confirm = false;

    if (!NodeIdentity_provision_pending()) {

      Console.println(F("No pending provisioning request -- send N<12 hex digits> first"));

    } else if (NodeIdentity_confirm_provision()) {

      // Nothing in configuration memory is derived from the node ID (this node's events are
      // all well-known or derived from the ID at boot), so unlike the siblings there is no
      // config wipe to do here -- just come back up under the new ID. Through the reboot above, so the
      // layout goes off first (2026-11-26).
      Console.println(F("Node identity written."));
      _request_reboot = true;

    } else {

      Console.println(F("*** Failed to write the node identity (is the EEPROM answering?)"));

    }

  }
}

// ---- Status -----------------------------------------------------------------------------

void ConfigMemHelper_print_status(void) {

  Console.println(F("Node identity and configuration memory:"));
  NodeIdentity_print_status();

  if (_storage_ok) {

    Console.print(F("  storage: I2C EEPROM at 0x"));
    Console.print(STORAGE_ADDR, HEX);
    Console.print(F(", layout marker 0x"));
    Console.print(EEPROM_VERSION, HEX);
    Console.println(_boot_wrote_defaults ? F(" (defaults were written at this boot)") : F(" (loaded at this boot)"));

  } else {

    Console.println(F("  storage: NONE -- running on compiled-in defaults, changes are not kept"));

  }

  const config_mem_t *config = &ConfigMemHelper_config_data;

  // A full-length name has no terminating NUL inside its 63 bytes; print at most that many
  // rather than running on into the description that follows it.
  Console.print(F("  name: \""));
  Console.write((const uint8_t *) config->nodeid.node_name, strnlen(config->nodeid.node_name, sizeof(config->nodeid.node_name)));
  Console.println(F("\""));

  Console.print(F("  reset control (acts at the next reset): "));
  Console.println(_reset_flag_label(config->reset_control.flag));

  if (_boot_reset_flag != CSCFG_RESET_NORMAL) {

    Console.print(F("  (this boot carried out: "));
    Console.print(_reset_flag_label(_boot_reset_flag));
    Console.println(F(")"));

  }

  Console.print(F("  behavior after power returns: "));
  Console.println(config->options.resume_after_emergency == CSCFG_RESUME_AT_SET_SPEED ? F("resume at Set Speed") : F("stay stopped until the throttle sends a new speed"));

  Console.print(F("  RailCom presence timeout: "));
  Console.print(_get_be16(config->options.presence_timeout_ms_be));
  Console.println(F(" ms"));

  Console.print(F("  max active locomotives: "));
  Console.print(config->options.max_active_locomotives);
  Console.print(F(" (this firmware's built-in ceiling: "));
  Console.print((uint32_t) USER_DEFINED_TRAIN_NODE_COUNT);
  Console.println(F(")"));

  _print_short_settings(F("  short circuit protection: "));
  Console.println(config->trip_scope.scope == CSCFG_TRIP_SCOPE_LAYOUT
                  ? F("    a trip switches off the whole layout (sends Emergency Off; Trip Scope)")
                  : F("    a trip switches off this district only (Trip Scope)"));

  Console.print(F("  boosters: "));
  Console.print(config->boosters.monitoring == CSCFG_BOOSTERS_ON ? F("followed") : F("ignored"));
  Console.print(F("; remembered:"));

  bool any_booster = false;

  for (uint8_t i = 0; i < CSCFG_BOOSTER_SLOTS; i++) {

    if (config->boosters.slot[i].node_id[0]) {
      Console.print(F(" "));
      Console.print(config->boosters.slot[i].node_id);
      Console.print(F(" \""));
      Console.print(config->boosters.slot[i].name);
      Console.print(F("\""));
      any_booster = true;
    }
  }

  Console.println(any_booster ? (_boosters_dirty ? F(" (not yet written to the EEPROM)") : F("")) : F(" none"));

  Console.print(F("  JMRI track meters: "));

  if (config->meters.reports == CSCFG_METERS_ON) {

    Console.print(F("on, every "));
    Console.print(config->meters.interval_s);
    Console.print(F(" s, supply "));
    Console.print(_get_be16(config->meters.supply_dv_be) / 10);
    Console.print('.');
    Console.print(_get_be16(config->meters.supply_dv_be) % 10);
    Console.println(F(" V"));

  } else {

    Console.println(F("off"));

  }

  Console.print(F("  DCC gateway: "));

  if (config->gateway.mode == CSCFG_GATEWAY_OFF) {

    Console.println(F("off"));

  } else {

    if (config->gateway.mode == CSCFG_GATEWAY_ON_PULSE) {

      Console.print(F("on, off packet after "));
      Console.print(_get_be16(config->gateway.pulse_ms_be));
      Console.print(F(" ms"));

    } else {

      Console.print(F("on, no off packet"));

    }

    Console.print(F("; while the track is off "));

    if (config->gateway.queue_limit_s == 0) {

      Console.println(F("commands are dropped"));

    } else {

      Console.print(F("commands wait up to "));
      Console.print(config->gateway.queue_limit_s);
      Console.println(F(" s"));

    }

  }

  Console.println(config->hub.usb == CSCFG_USB_HUB ? F("  USB port: LCC hub for JMRI (GridConnect); the console is on the display")
                                                   : F("  USB port: serial console"));

  Console.print(F("  WiFi: "));
  Console.print(ConfigMemHelper_wifi_mode_name(config->wifi.mode));
  Console.print(F(", network \""));
  Console.print(config->wifi.ssid);
  Console.print(F("\""));
  Console.println(CallbacksHub_wifi_supported() ? F("") : F(" (this build has no WiFi: build for the Pico 2 W)"));

  Console.print(F("  web page: "));
  Console.print(ConfigMemHelper_web_mode_name(config->web.mode));
  Console.print(F("; its screen: "));
  Console.println(ConfigMemHelper_web_screen_name(config->web_screen.mode));

  _print_display_settings(F("  display: "));

  Console.print(F("  throttle screen, momentary functions:"));

  bool any_momentary = false;

  for (uint8_t fn = 0; fn < CSCFG_THROTTLE_FUNCTIONS; fn++) {

    if (config->throttle_function[fn] == CSCFG_FN_MOMENTARY) {
      Console.print(F(" F"));
      Console.print(fn);
      any_momentary = true;
    }
  }

  Console.println(any_momentary ? F("") : F(" none"));

  Console.println(F("  remembered locomotives (re-created at every boot):"));

  bool any = false;

  for (int i = 0; i < CSCFG_TRAIN_SLOTS; i++) {

    uint16_t address = _get_be16(config->trains[i].address_be);

    if (address == 0) {

      continue;

    }

    any = true;
    Console.print(F("    "));
    _print_train_address(address, config->trains[i].type);

    if (!_train_slot_valid(address, config->trains[i].type)) {

      Console.print(F("  -- not a valid address, ignored"));

    }

    Console.println();

  }

  if (!any) {

    Console.println(F("    (none)"));

  }

  if (_trains_dirty) {

    Console.println(F("  (locomotive list change not yet written to the EEPROM)"));

  }
}

// ---- Boosters (Phase 16) -----------------------------------------------------------------

bool ConfigMemHelper_trip_takes_layout(void) {

  return ConfigMemHelper_config_data.trip_scope.scope == CSCFG_TRIP_SCOPE_LAYOUT;
}

bool ConfigMemHelper_boosters_monitoring(void) {

  return ConfigMemHelper_config_data.boosters.monitoring == CSCFG_BOOSTERS_ON;
}

uint64_t ConfigMemHelper_detector_id(void) {

  return _get_be64(ConfigMemHelper_config_data.detector.event_id_be) >> 16;
}

void ConfigMemHelper_format_node_id(uint64_t node_id, char *buf, size_t len) {

  snprintf(buf, len, "%02X.%02X.%02X.%02X.%02X.%02X",
           (unsigned)(uint8_t)(node_id >> 40), (unsigned)(uint8_t)(node_id >> 32), (unsigned)(uint8_t)(node_id >> 24),
           (unsigned)(uint8_t)(node_id >> 16), (unsigned)(uint8_t)(node_id >> 8), (unsigned)(uint8_t)node_id);
}

bool ConfigMemHelper_parse_node_id(const char *text, uint64_t *node_id) {

  uint64_t id = 0;
  int digits = 0;

  for (const char *p = text; *p; p++) {

    char c = *p;
    int v;

    if (c >= '0' && c <= '9') {
      v = c - '0';
    } else if (c >= 'A' && c <= 'F') {
      v = c - 'A' + 10;
    } else if (c >= 'a' && c <= 'f') {
      v = c - 'a' + 10;
    } else if (c == '.' && digits > 0 && (digits % 2) == 0) {
      continue;                         // between two bytes only
    } else {
      return false;
    }

    if (++digits > 12) {
      return false;
    }

    id = (id << 4) | (uint64_t)v;
  }

  if (digits != 12 || id == 0) {
    return false;
  }

  *node_id = id;
  return true;
}

bool ConfigMemHelper_booster_slot(uint8_t index, uint64_t *node_id, char *name, size_t name_len) {

  if (index >= CSCFG_BOOSTER_SLOTS) {
    return false;
  }

  const config_booster_slot_t *slot = &ConfigMemHelper_config_data.boosters.slot[index];

  if (!slot->node_id[0] || !ConfigMemHelper_parse_node_id(slot->node_id, node_id)) {
    return false;
  }

  if (name && name_len) {
    strncpy(name, slot->name, name_len - 1);
    name[name_len - 1] = '\0';
  }

  return true;
}

static void _boosters_changed(void) {

  _boosters_dirty = true;
  _boosters_flush_ticks = TRAINS_FLUSH_QUIET_TICKS;   // a quiet second, as the locomotive list
}

static void _flush_boosters(void) {

  _boosters_dirty = false;

  if (_storage_ok && !_storage_write(CSCFG_ADDR_BOOSTERS, &ConfigMemHelper_config_data.boosters, sizeof(ConfigMemHelper_config_data.boosters))) {

    Console.println(F("Config: writing the remembered boosters to the EEPROM FAILED"));

  }
}

bool ConfigMemHelper_booster_remember(uint64_t node_id, const char *name) {

  int first_empty = -1;
  char clean[CSCFG_LEN_BOOSTER_NAME];
  size_t n = 0;

  // The record's name: printable characters only, as the sanitizer wants them.
  for (size_t i = 0; name && name[i] && n < sizeof(clean) - 1; i++) {
    clean[n++] = (name[i] >= 32 && name[i] <= 126) ? name[i] : '?';
  }
  clean[n] = '\0';

  for (uint8_t i = 0; i < CSCFG_BOOSTER_SLOTS; i++) {

    config_booster_slot_t *slot = &ConfigMemHelper_config_data.boosters.slot[i];
    uint64_t id;

    if (slot->node_id[0] && ConfigMemHelper_parse_node_id(slot->node_id, &id)) {

      if (id == node_id) {

        if (strncmp(slot->name, clean, sizeof(slot->name)) != 0) {
          memset(slot->name, 0, sizeof(slot->name));
          strncpy(slot->name, clean, sizeof(slot->name) - 1);
          _boosters_changed();
        }
        return true;
      }

    } else if (first_empty < 0) {

      first_empty = i;

    }
  }

  if (first_empty < 0) {

    if (!_boosters_full_warned) {
      char id_text[CSCFG_LEN_BOOSTER_ID];
      ConfigMemHelper_format_node_id(node_id, id_text, sizeof(id_text));
      Console.print(F("Config: the booster list is full -- booster "));
      Console.print(id_text);
      Console.println(F(" is followed but not remembered (clear a line in the CDI's Boosters, or `boosters forget`)"));
      _boosters_full_warned = true;
    }
    return false;

  }

  config_booster_slot_t *slot = &ConfigMemHelper_config_data.boosters.slot[first_empty];
  memset(slot, 0, sizeof(*slot));
  ConfigMemHelper_format_node_id(node_id, slot->node_id, sizeof(slot->node_id));
  strncpy(slot->name, clean, sizeof(slot->name) - 1);
  _boosters_changed();

  return true;
}

void ConfigMemHelper_request_boosters_forget(void) {

  _request_boosters_forget = true;
}
