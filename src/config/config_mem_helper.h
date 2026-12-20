/*
 * config_mem_helper.h -- this node's configuration memory: the RAM image, the
 * EEPROM behind it, the LCC read/write hooks, and the settings and remembered
 * locomotives that live in it. LCC_RPiPico_CommandStation, Phase 4 step 5
 * (2026-09-20).
 *
 * WHAT IS STORED (layout: config_mem_layout.h; the CDI that describes it:
 * CDI.xml, compiled into openlcb_user_config.c):
 *   - the node's user name and description (also what SNIP and ACDI user space show)
 *   - Reset Control: what to do at the next reset -- normal, or clear the configuration
 *     (read at boot by ConfigMemHelper_initialize, then put back to normal)
 *   - "behavior after power returns": stay stopped, or resume at Set Speed
 *   - the RailCom presence timeout
 *   - short circuit protection: what to do after a trip, the trip current and time, the
 *     retry count and delay (Phase 5, callbacks_protect.h)
 *   - the locomotives whose train nodes are re-created at every boot
 *   - the Accessory Map: LCC events to DCC accessories (Phase 19b, callbacks_accy_map.h)
 * The node's ID and the EEPROM_VERSION marker are NOT here -- they live in the
 * protected region above CONFIG_MEM_SIZE (node_identity.h).
 *
 * HOW: same shape as the sibling nodes' config_mem_helper (Booster is the
 * reference). A RAM copy, ConfigMemHelper_config_data, is the working image:
 * everything reads it, so no hot path waits on I2C. A configuration tool's write
 * (JMRI's CDI editor, through the LCC hooks below) goes to the EEPROM first and
 * then into the RAM image. At boot the image is loaded from the EEPROM, or, if
 * the stored EEPROM_VERSION is not this firmware's, rewritten with defaults.
 *
 * DIFFERENCES FROM THE SIBLINGS, on purpose:
 *   - The hooks are node-aware. This process hosts the command station node AND
 *     a train node per locomotive, and only the command station has configuration
 *     memory. A train node's SNIP user name and description are made up from its
 *     DCC address (2026-09-27); the hooks never touch the RAM image or the EEPROM
 *     for anyone but the command
 *     station node. (Train nodes also use their own node_parameters_t, which has
 *     no CDI and no configuration space -- see openlcb_user_config.c.)
 *   - The hooks bounds-check against the image. The siblings' helpers index the
 *     struct with the raw LCC address, so a stray write to a high address would
 *     land in RAM beyond it.
 *   - config_mem_t's offsets are static_asserted against config_mem_layout.h (the
 *     Booster's hand-maintained struct once drifted from its CDI unnoticed).
 *   - The whole config space is never wiped: only the bytes that hold anything are
 *     written (CSCFG_LEN_USED, 2,761 since Web Screen), not the 32 KB chip.
 *
 * THREADING: Core 0 only, except where a function says otherwise. The state this
 * touches -- the LCC stack, the EEPROM on Wire1 -- is Core 0's. Core 1's serial
 * console never does storage I/O (Core 1 must not block on the EEPROM and must not
 * share Wire1): it calls the ConfigMemHelper_request_* functions, which set a flag,
 * and ConfigMemHelper_run() in Core 0's loop() carries the request out. The values
 * Core 1 code wants (the presence timeout, the short circuit protection settings) are
 * pushed to it by _apply_all() rather than read from here.
 *
 * DEFERRED WRITES (LCC_NODE_STANDARD.md §7): the remembered-locomotive list changes
 * from inside LCC callbacks (a throttle picks a locomotive up or puts it down), and
 * a synchronous EEPROM write there would stall Core 0 -- and with it CAN receive --
 * for the length of the write cycle. So it is written back from the 100 ms timer
 * after a quiet second (ConfigMemHelper_on_100ms_timer). Writes that come from a
 * configuration tool are synchronous: the tool is already waiting on the reply.
 *
 * If the EEPROM does not answer (not fitted, damaged, write-protected) the node
 * still runs, on the compiled-in defaults, and says so at boot; nothing it is asked
 * to store is kept.
 *
 * Not vendored/protected; this is CommandStation's own application code.
 */

#ifndef __CS_CONFIG_MEM_HELPER__
#define __CS_CONFIG_MEM_HELPER__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../openlcb/openlcb_types.h"
#include "config_mem_layout.h"

// ===== The RAM image =========================================================
// Byte-for-byte what the CDI describes, packed. Multi-byte ints are BIG-endian, as
// on the wire; the accessors below do the conversion, nothing should read the raw
// *_be bytes. The reserved array is real address space between CDI segments (a
// segment's origin is the only thing that fixes where it starts), kept so the
// offsets stay exact and the segments can grow without moving.

#pragma pack(push, 1)

typedef struct {

  uint8_t address_be[2];         // DCC address, big-endian; 0 = slot empty
  uint8_t type;                  // CSCFG_TRAIN_TYPE_SHORT / CSCFG_TRAIN_TYPE_LONG

} config_train_slot_t;

// One line of the Accessory Map (Phase 19b, config_mem_layout.h).
typedef struct {

  char name[CSCFG_LEN_MAP_NAME];  // NUL-terminated
  uint8_t kind;                  // CSCFG_MAP_KIND_*
  uint8_t number_be[2];          // LCC numbering, big-endian
  uint8_t event_a[8];            // event ID, big-endian; all zeros = none
  uint8_t event_b[8];
  uint8_t aspect_a;              // extended only
  uint8_t aspect_b;
  uint8_t off_packet;            // CSCFG_MAP_OFF_*

} config_map_line_t;

// One line of the "Boosters" segment's remembered list (Phase 16): two strings, each 0-terminated
// within its field. An empty node ID is an empty line.
typedef struct {

  char node_id[CSCFG_LEN_BOOSTER_ID];      // "05.01.01.01.9F.60"
  char name[CSCFG_LEN_BOOSTER_NAME];       // the first 12 characters of the booster's node name

} config_booster_slot_t;

typedef struct {

  // "Node" -- origin CSCFG_ADDR_NODE
  struct {

    char node_name[CSCFG_LEN_NODE_NAME];
    char node_description[CSCFG_LEN_NODE_DESCRIPTION];

  } nodeid;

  // "Reset Control" -- origin CSCFG_ADDR_RESET_CONTROL (right behind the Node segment)
  struct {

    uint8_t flag;                           // CSCFG_RESET_*

  } reset_control;

  // "Command Station" -- origin CSCFG_ADDR_OPTIONS
  struct {

    uint8_t resume_after_emergency;         // CSCFG_RESUME_*
    uint8_t presence_timeout_ms_be[2];      // milliseconds
    uint8_t max_active_locomotives;         // CSCFG_MAX_ACTIVE_LOCOMOTIVES_* (Phase 6)

  } options;

  uint8_t reserved_1[CSCFG_ADDR_METERS - (CSCFG_ADDR_OPTIONS + CSCFG_LEN_OPTIONS)];

  // "Track Meters" -- origin CSCFG_ADDR_METERS (Phase 11)
  struct {

    uint8_t reports;                        // CSCFG_METERS_ON / CSCFG_METERS_OFF
    uint8_t supply_dv_be[2];                // tenths of a volt
    uint8_t interval_s;                     // seconds

  } meters;

  // "DCC Gateway" -- origin CSCFG_ADDR_GATEWAY (Phase 10); directly after Track Meters, so no
  // reserved bytes between them
  struct {

    uint8_t mode;                           // CSCFG_GATEWAY_*
    uint8_t pulse_ms_be[2];                 // milliseconds
    uint8_t queue_limit_s;                  // seconds, 0 = do not queue

  } gateway;

  // "Short Circuit Protection" -- origin CSCFG_ADDR_SHORT
  struct {

    uint8_t action;                         // CSCFG_SHORT_*
    uint8_t trip_current_ma_be[2];          // milliamps
    uint8_t trip_time_ms_be[2];             // milliseconds
    uint8_t retry_count;
    uint8_t retry_delay_s_be[2];            // seconds

  } short_circuit;

  // "Throttle Screen" -- origin CSCFG_ADDR_THROTTLE; directly after Short Circuit Protection
  uint8_t throttle_function[CSCFG_THROTTLE_FUNCTIONS];     // CSCFG_FN_LATCHING / CSCFG_FN_MOMENTARY, F0 first

  uint8_t reserved_2[CSCFG_ADDR_HUB - (CSCFG_ADDR_THROTTLE + CSCFG_LEN_THROTTLE)];

  // "LCC Hub" -- origin CSCFG_ADDR_HUB (Phase 14)
  struct {

    uint8_t usb;                            // CSCFG_USB_*

  } hub;

  uint8_t reserved_3[CSCFG_ADDR_TRAINS - (CSCFG_ADDR_HUB + CSCFG_LEN_HUB)];

  // "Active Locomotives" -- origin CSCFG_ADDR_TRAINS
  config_train_slot_t trains[CSCFG_TRAIN_SLOTS];

  // "WiFi" -- origin CSCFG_ADDR_WIFI (Phase 14), directly after Active Locomotives
  struct {

    uint8_t mode;                                   // CSCFG_WIFI_*
    char ssid[CSCFG_LEN_WIFI_SSID];
    char password[CSCFG_LEN_WIFI_PASSWORD];

  } wifi;

  // "Track Meter Sensitivity" -- origin CSCFG_ADDR_METER_SENS (2026-09-27), directly after WiFi
  struct {

    uint8_t current_ma_be[2];                       // big-endian
    uint8_t voltage_dv;

  } meter_sens;

  // "Display and Console" -- origin CSCFG_ADDR_DISPLAY (2026-10-05), directly after Track Meter
  // Sensitivity
  struct {

    uint8_t clock_format;                           // CSCFG_CLOCK_*
    uint8_t console_traffic;                        // CSCFG_TRAFFIC_*

  } display;

  // "Web Page" -- origin CSCFG_ADDR_WEB (Phase 17d, 2026-10-13), directly after Display and Console
  struct {

    uint8_t mode;                                   // CSCFG_WEB_*

  } web;

  // "Accessory Map" -- origin CSCFG_ADDR_MAP (Phase 19b, 2026-10-22), directly after Web Page
  struct {

    uint8_t numbering;                              // CSCFG_MAP_NUMBERING_*
    uint8_t refresh;                                // CSCFG_MAP_REFRESH_*
    uint8_t spare[CSCFG_LEN_MAP_HEAD - 2];
    config_map_line_t line[CSCFG_MAP_LINES];

  } map;

  // "Web Screen" -- origin CSCFG_ADDR_WEB_SCREEN (Phase 20b, 2026-11-05), directly after the Accessory Map
  struct {

    uint8_t mode;                                   // CSCFG_SCREEN_*

  } web_screen;

  // "Trip Scope" -- origin CSCFG_ADDR_TRIP_SCOPE (Phase 16, 2026-11-13), directly after Web Screen
  struct {

    uint8_t scope;                                  // CSCFG_TRIP_SCOPE_*

  } trip_scope;

  // "Boosters" -- origin CSCFG_ADDR_BOOSTERS (Phase 16, 2026-11-13), directly after Trip Scope
  struct {

    uint8_t monitoring;                             // CSCFG_BOOSTERS_*
    config_booster_slot_t slot[CSCFG_BOOSTER_SLOTS];

  } boosters;

  // "RailCom Detector" -- origin CSCFG_ADDR_DETECTOR (2026-11-27), directly after Boosters
  struct {

    uint8_t event_id_be[CSCFG_LEN_DETECTOR];        // its upper six bytes name the detector

  } detector;

} config_mem_t;

#pragma pack(pop)

#ifdef __cplusplus

static_assert(sizeof(config_train_slot_t) == CSCFG_LEN_TRAIN_SLOT, "train slot size != CDI");
static_assert(offsetof(config_mem_t, nodeid) == CSCFG_ADDR_NODE, "Node segment moved");
static_assert(CSCFG_ADDR_NODE + CSCFG_LEN_NODE_NAME + CSCFG_LEN_NODE_DESCRIPTION == CSCFG_ADDR_RESET_CONTROL, "Reset Control must follow the Node segment");
static_assert(offsetof(config_mem_t, reset_control) == CSCFG_ADDR_RESET_CONTROL, "Reset Control segment moved");
static_assert(sizeof(((config_mem_t *) 0)->reset_control) == CSCFG_LEN_RESET_CONTROL, "Reset Control segment size != CDI");
static_assert(offsetof(config_mem_t, options) == CSCFG_ADDR_OPTIONS, "Command Station segment moved");
static_assert(sizeof(((config_mem_t *) 0)->options) == CSCFG_LEN_OPTIONS, "Command Station segment size != CDI");
static_assert(offsetof(config_mem_t, short_circuit) == CSCFG_ADDR_SHORT, "Short Circuit Protection segment moved");
static_assert(sizeof(((config_mem_t *) 0)->short_circuit) == CSCFG_LEN_SHORT, "Short Circuit Protection segment size != CDI");
static_assert(offsetof(config_mem_t, throttle_function) == CSCFG_ADDR_THROTTLE, "Throttle Screen segment moved");
static_assert(sizeof(((config_mem_t *) 0)->throttle_function) == CSCFG_LEN_THROTTLE, "Throttle Screen segment size != CDI");
static_assert(offsetof(config_mem_t, hub) == CSCFG_ADDR_HUB, "LCC Hub segment moved");
static_assert(offsetof(config_mem_t, wifi) == CSCFG_ADDR_WIFI, "WiFi segment moved");
static_assert(sizeof(((config_mem_t *) 0)->wifi) == CSCFG_LEN_WIFI, "WiFi segment size != CDI");
static_assert(offsetof(config_mem_t, meter_sens) == CSCFG_ADDR_METER_SENS, "Track Meter Sensitivity segment moved");
static_assert(sizeof(((config_mem_t *) 0)->meter_sens) == CSCFG_LEN_METER_SENS, "Track Meter Sensitivity segment size != CDI");
static_assert(offsetof(config_mem_t, display) == CSCFG_ADDR_DISPLAY, "Display and Console segment moved");
static_assert(sizeof(((config_mem_t *) 0)->display) == CSCFG_LEN_DISPLAY, "Display and Console segment size != CDI");
static_assert(offsetof(config_mem_t, web) == CSCFG_ADDR_WEB, "Web Page segment moved");
static_assert(sizeof(((config_mem_t *) 0)->web) == CSCFG_LEN_WEB, "Web Page segment size != CDI");
static_assert(sizeof(config_map_line_t) == CSCFG_LEN_MAP_LINE, "Accessory Map line size != CDI");
static_assert(offsetof(config_mem_t, map) == CSCFG_ADDR_MAP, "Accessory Map segment moved");
static_assert(offsetof(config_mem_t, map.line) == CSCFG_ADDR_MAP_LINES, "Accessory Map lines moved");
static_assert(sizeof(((config_mem_t *) 0)->map) == CSCFG_LEN_MAP, "Accessory Map segment size != CDI");
static_assert(offsetof(config_mem_t, web_screen) == CSCFG_ADDR_WEB_SCREEN, "Web Screen segment moved");
static_assert(sizeof(((config_mem_t *) 0)->web_screen) == CSCFG_LEN_WEB_SCREEN, "Web Screen segment size != CDI");
static_assert(CSCFG_LEN_MAP_LINE <= sizeof(configuration_memory_buffer_t), "a map line is saved in one config memory write");
static_assert(offsetof(config_mem_t, trip_scope) == CSCFG_ADDR_TRIP_SCOPE, "Trip Scope segment moved");
static_assert(sizeof(((config_mem_t *) 0)->trip_scope) == CSCFG_LEN_TRIP_SCOPE, "Trip Scope segment size != CDI");
static_assert(sizeof(config_booster_slot_t) == CSCFG_LEN_BOOSTER_SLOT, "booster line size != CDI");
static_assert(offsetof(config_mem_t, boosters) == CSCFG_ADDR_BOOSTERS, "Boosters segment moved");
static_assert(sizeof(((config_mem_t *) 0)->boosters) == CSCFG_LEN_BOOSTERS, "Boosters segment size != CDI");
static_assert(offsetof(config_mem_t, detector) == CSCFG_ADDR_DETECTOR, "RailCom Detector segment moved");
static_assert(sizeof(((config_mem_t *) 0)->detector) == CSCFG_LEN_DETECTOR, "RailCom Detector segment size != CDI");
static_assert(sizeof(((config_mem_t *) 0)->hub) == CSCFG_LEN_HUB, "LCC Hub segment size != CDI");
static_assert(offsetof(config_mem_t, meters) == CSCFG_ADDR_METERS, "Track Meters segment moved");
static_assert(sizeof(((config_mem_t *) 0)->meters) == CSCFG_LEN_METERS, "Track Meters segment size != CDI");
static_assert(CSCFG_ADDR_OPTIONS + CSCFG_LEN_OPTIONS <= CSCFG_ADDR_METERS, "Command Station segment runs into Track Meters");
static_assert(CSCFG_ADDR_METERS + CSCFG_LEN_METERS == CSCFG_ADDR_GATEWAY, "DCC Gateway must directly follow Track Meters (config_mem_t has no reserved bytes between them)");
static_assert(offsetof(config_mem_t, gateway) == CSCFG_ADDR_GATEWAY, "DCC Gateway segment moved");
static_assert(sizeof(((config_mem_t *) 0)->gateway) == CSCFG_LEN_GATEWAY, "DCC Gateway segment size != CDI");
static_assert(CSCFG_ADDR_GATEWAY + CSCFG_LEN_GATEWAY == CSCFG_ADDR_SHORT, "DCC Gateway must directly precede Short Circuit Protection (config_mem_t has no reserved bytes between them)");
static_assert(CSCFG_ADDR_SHORT + CSCFG_LEN_SHORT <= CSCFG_ADDR_TRAINS, "Short Circuit Protection segment runs into Active Locomotives");
static_assert(offsetof(config_mem_t, trains) == CSCFG_ADDR_TRAINS, "Active Locomotives segment moved");
static_assert(sizeof(config_mem_t) == CSCFG_LEN_USED, "config_mem_t size != CSCFG_LEN_USED");
// Room for the library's off-by-one overrun clamp -- see config_mem_layout.h.
static_assert(CSCFG_LEN_USED + 2 <= CSCFG_SPACE_HIGHEST_ADDRESS, "highest_address too close to the last CDI byte");

// Phase 6 (2026-09-22): the remembered-locomotive list only needs to be <= the live train
// pool (config_mem_layout.h explains why it need not be equal); the CDI's own stated ceiling
// on "Max Active Locomotives" DOES have to equal the live pool exactly, since that setting's
// whole point is to cap it AT OR BELOW what is actually built, never above.
static_assert(CSCFG_TRAIN_SLOTS <= USER_DEFINED_TRAIN_NODE_COUNT, "the remembered-locomotive list must not be longer than the train node pool (openlcb_user_config.h)");
static_assert(CSCFG_MAX_ACTIVE_LOCOMOTIVES_MAX == USER_DEFINED_TRAIN_NODE_COUNT, "Max Active Locomotives' CDI ceiling must equal the compiled train node pool (openlcb_user_config.h)");
static_assert(CSCFG_MAX_ACTIVE_LOCOMOTIVES_MAX <= 255, "max_active_locomotives is stored as one byte");

#endif

#ifdef __cplusplus
extern "C" {
#endif

// The working image. Read it through the accessors below; it is exported for the
// console's `cfg` print and for the LCC hooks.
extern config_mem_t ConfigMemHelper_config_data;

// ===== Boot ==================================================================

// Core 0, once, in setup(): after RPiPicoDriver_initialize() and after the command
// station node is created, before the first OpenLcbConfig_run(). Loads the image
// from the EEPROM (or writes defaults if its layout version is not this firmware's, or
// if Reset Control asks for the configuration to be cleared), then applies the settings
// that other modules hold copies of.
extern void ConfigMemHelper_initialize(openlcb_node_t *command_station_node);

// True if the EEPROM is fitted and answering, i.e. settings will persist.
extern bool ConfigMemHelper_storage_ok(void);

// True for the command station node -- the one node that has configuration memory.
// False for a train node, and for anything before ConfigMemHelper_initialize().
extern bool ConfigMemHelper_is_command_station_node(openlcb_node_t *openlcb_node);

// ===== LCC hooks =============================================================
// Wire to openlcb_config_t's config_mem_read / config_mem_write. Return the byte
// count on success, 0 on failure (the library then sends the fail reply).

extern uint16_t ConfigMemHelper_config_mem_read(openlcb_node_t *openlcb_node, uint32_t address, uint16_t count, configuration_memory_buffer_t *buffer);
extern uint16_t ConfigMemHelper_config_mem_write(openlcb_node_t *openlcb_node, uint32_t address, uint16_t count, configuration_memory_buffer_t *buffer);

// ===== Settings ==============================================================

// The user's "behavior after power returns" choice. True = resume at the train's Set
// Speed; false (the default) = stay stopped until the throttle sends a new speed.
extern bool ConfigMemHelper_resume_after_emergency(void);

// "Max Active Locomotives" (Phase 6): how many distinct locomotives this boot session may
// create a train node for, 1..USER_DEFINED_TRAIN_NODE_COUNT. Pushed to callbacks_train.cpp
// by _apply_all() (boot, a reset, a configuration-tool write); this accessor is for
// ConfigMemHelper_print_status() and anything else that just wants to read it.
extern uint8_t ConfigMemHelper_max_active_locomotives(void);

// ===== Remembered locomotives ================================================
// The list behind the CDI's "Active Locomotives" segment: locomotives whose train
// nodes are re-created at every boot, so a throttle that is still open in JMRI keeps
// working across a command station reboot (see callbacks_train.cpp). Core 0.

// Reads slot `index` (0 .. CSCFG_TRAIN_SLOTS-1). Returns false for an empty slot or
// one holding an address that is not valid for its type.
extern bool ConfigMemHelper_get_train_slot(uint8_t index, uint16_t *dcc_address, bool *is_long);

// Core 0 (the throttle page). Whether function fn (0-28) is momentary on the throttle page (the
// CDI's "Throttle Screen" segment). False for a function number out of range.
extern bool ConfigMemHelper_function_momentary(uint8_t fn);

// Core 0. Whether the USB port is the LCC hub (true) or the serial console (false), and setting it
// (the Console page's button): stored in the EEPROM and applied at once (callbacks_hub.h).
extern bool ConfigMemHelper_usb_hub(void);

// Core 0. The WiFi settings (CDI "WiFi"): the mode, network name and password (0-terminated).
// ConfigMemHelper_wifi_on(): anything but Off. The mode (CSCFG_WIFI_*, Phase 17c): Off; On, which
// joins the network named, or opens the access point when none is named; Access Point.
extern bool ConfigMemHelper_wifi_on(void);
extern uint8_t ConfigMemHelper_wifi_mode(void);
extern const char *ConfigMemHelper_wifi_mode_name(uint8_t mode);   // "off", "on", "access point"
extern const char *ConfigMemHelper_wifi_ssid(void);
extern const char *ConfigMemHelper_wifi_password(void);
extern void ConfigMemHelper_set_usb_hub(bool hub);

// Core 0 (the Status page's [WiFi] button, 2026-10-03): WiFi On or Off, stored and applied at once
// (the hub reconnects or disconnects, as after a CDI write). An unchanged mode changes nothing.
extern void ConfigMemHelper_set_wifi_on(bool on);

// Core 0 (the Settings page's cycling [WiFi] button, Phase 17c, decision 14): choose a mode, applied
// once no other choice has followed for 3 s (by ConfigMemHelper_run(), whatever page shows by then).
// Stepping through the modes therefore never applies the ones passed on the way. _chosen(): the
// choice still waiting, for the button to show; false if none.
extern void ConfigMemHelper_choose_wifi_mode(uint8_t mode);
extern bool ConfigMemHelper_wifi_mode_chosen(uint8_t *mode);

#if defined(PICO_CYW43_SUPPORTED)   // Phase 17 is for the Pico 2 W build only (work_plan.md, decision 8)

// Core 0 (the Settings page's keyboard, Phase 17a; the console's `wifi ssid` / `wifi pass` through
// ConfigMemHelper_run()). The CDI's WiFi network name and password, stored the way a CDI write is
// (ConfigMemHelper_config_mem_write()), so they are applied by the same rule: the link moves 3 s
// after the last WiFi change. Each says on the console what it did; false if the value is not valid
// (below) or the EEPROM did not take it.
extern bool ConfigMemHelper_set_wifi_ssid(const char *ssid);
extern bool ConfigMemHelper_set_wifi_password(const char *password);

// Core 0 (the Settings page's [Network Credentials], Phase 17c): both together, checked first (both
// valid or neither is stored), then applied at once: the link moves once, to a name and password
// that belong together.
extern bool ConfigMemHelper_set_wifi_credentials(const char *ssid, const char *password);

// Either core. What the CDI's strings take (CDI.xml's descriptions): a network name of 0-32
// printable ASCII characters (none: WiFi has no network to join), a password of 8-63 (WPA2), or
// none for an open network. Anything else the EEPROM's sanitizer would clear at the next boot.
#define CS_WIFI_PASSWORD_MIN_LEN  8
extern bool ConfigMemHelper_wifi_ssid_valid(const char *ssid);
extern bool ConfigMemHelper_wifi_password_valid(const char *password);

// Core 0 (the console's `wifi`). The WiFi settings and the link's state, on the console. The
// password is not printed, only whether there is one.
extern void ConfigMemHelper_print_wifi(void);

#endif /* PICO_CYW43_SUPPORTED */

// Core 0 (the Status page, the Settings page; 2026-10-05). The CDI's "Display and Console": the fast
// clock in 24-hour form (true) or 12-hour with AM/PM, and whether the console shows the Rx/Tx trace
// of every CAN frame. The setters store the choice and apply it at once.
extern bool ConfigMemHelper_clock_24h(void);
extern void ConfigMemHelper_set_clock_24h(bool on);
extern bool ConfigMemHelper_console_traffic(void);
extern void ConfigMemHelper_set_console_traffic(bool shown);

// Core 0. The CDI's "Web Page" (Phase 17d): what the station's web page offers (CSCFG_WEB_*: Open,
// Settings Only, Closed). callbacks_web.cpp follows it on its own. _name(): "open", "settings
// only", "closed".
extern uint8_t ConfigMemHelper_web_mode(void);
extern const char *ConfigMemHelper_web_mode_name(uint8_t mode);

// Core 0 (the Settings page's cycling [Web Page] button, Phase 17d): choose a mode, applied once no
// other choice has followed for 3 s, as ConfigMemHelper_choose_wifi_mode(). _chosen(): the choice
// still waiting, for the button to show; false if none.
extern void ConfigMemHelper_choose_web_mode(uint8_t mode);
extern bool ConfigMemHelper_web_mode_chosen(uint8_t *mode);

// Core 1 (the console's `web open | settings | closed`) -> Core 0, which stores and applies it.
extern void ConfigMemHelper_request_web_mode(uint8_t mode);

// Core 0. The CDI's "Web Screen" (Phase 20b): what a browser may do with the display on the web page
// (CSCFG_SCREEN_*: View Only, View and Touch, Off). callbacks_web.cpp follows it on its own, request by
// request. _name(): "view only", "view and touch", "off".
extern uint8_t ConfigMemHelper_web_screen(void);
extern const char *ConfigMemHelper_web_screen_name(uint8_t mode);

// Core 1 (the console's `web screen view | touch | off`) -> Core 0, which stores and applies it.
extern void ConfigMemHelper_request_web_screen(uint8_t mode);

// ===== The Accessory Map (Phase 19b, callbacks_accy_map.h) ==================

// Either core (reads RAM only). A line of the map, or NULL past the last one.
extern const config_map_line_t *ConfigMemHelper_map_line(uint8_t line);

// The keypad's numbering at boot (true: JMRI's), and whether every known state is sent again
// when the main track comes on.
extern bool ConfigMemHelper_map_numbering_jmri(void);
extern bool ConfigMemHelper_map_refresh_at_power_on(void);

// Core 0 (the screen's line editor). Stores a line as a configuration tool's write would: EEPROM
// first, then the RAM image, then the same repairs and notice to callbacks_accy_map. False if the
// EEPROM did not take it.
extern bool ConfigMemHelper_write_map_line(uint8_t line, const config_map_line_t *data);

// Adds the locomotive if it is not listed yet. True if it is in the list afterwards;
// false if the list is full (a warning is printed). Written back after a quiet second.
extern bool ConfigMemHelper_train_remember(uint16_t dcc_address, bool is_long);

// Removes the locomotive if it is listed. Written back after a quiet second.
extern void ConfigMemHelper_train_forget(uint16_t dcc_address, bool is_long);

// ===== Boosters (Phase 16, callbacks_boosters.h) =============================

// Core 0 or 1 (reads RAM only). The CDI's "Trip Scope": true when a trip on this station's main track
// switches off the whole layout (sends Emergency Off), false for this district only (the default).
extern bool ConfigMemHelper_trip_takes_layout(void);

// Core 0. The "Boosters" segment's monitoring: false when the station ignores the boosters' records.
extern bool ConfigMemHelper_boosters_monitoring(void);

// Core 0 (callbacks_presence, at boot). The "RailCom Detector" segment: the upper six bytes of its
// Detector Event ID, which name the detector in every DCC Detection event (2026-11-27).
extern uint64_t ConfigMemHelper_detector_id(void);
// Any core. The detector's default 6-byte ID: node_id with 0x0A for its first byte (2026-11-28).
extern uint64_t ConfigMemHelper_detector_default_id(uint64_t node_id);

// Core 0. Remembered booster `index` (0 .. CSCFG_BOOSTER_SLOTS-1): its node ID and name (0-terminated,
// name_len bytes at most). False for an empty line.
extern bool ConfigMemHelper_booster_slot(uint8_t index, uint64_t *node_id, char *name, size_t name_len);

// Core 0 (callbacks_boosters, at each status record). Adds the booster to the list if it is not on it,
// or brings its name up to date. False if the list is full (a warning is printed, once until the list
// changes). Written back after a quiet second, as the locomotive list is.
extern bool ConfigMemHelper_booster_remember(uint64_t node_id, const char *name);

// Core 1 (the console's `boosters forget`) -> Core 0: every line of the list emptied and written.
extern void ConfigMemHelper_request_boosters_forget(void);

// Either core. A node ID as the list holds it, "05.01.01.01.9F.60" (buf: 18 bytes at least), and the
// other way: dotted or 12 hex digits; false for anything else, or for 0.
extern void ConfigMemHelper_format_node_id(uint64_t node_id, char *buf, size_t len);
extern bool ConfigMemHelper_parse_node_id(const char *text, uint64_t *node_id);

// ===== Resets ================================================================

// Rewrites the whole image, EEPROM and RAM, with the defaults, applies them, and
// re-stamps the EEPROM_VERSION marker. Does not touch the node identity block.
// Returns false if the EEPROM did not take the write. Core 0: called by the LCC
// factory-reset operation, and by the console's `factoryreset` before it reboots.
extern bool ConfigMemHelper_reset_and_write_default(void);

// Core 0 (the console's `cfgdefaults`, 2026-10-05). Every setting back to its default, except
// what says who the station is and how it is reached: the node name and description, the
// remembered locomotives, the WiFi settings, the USB port's role and (Phase 17d) the Web Page
// setting are kept, and (Phase 19b) the Accessory Map's lines, which are layout data, and (Phase 20b)
// the Web Screen setting, with Web Page. Applied at once; false if the EEPROM did not take the write.
extern bool ConfigMemHelper_reset_settings_to_default(void);

// ===== Periodic and cross-core ===============================================

// Core 0. From the 100 ms timer callback: writes back a changed locomotive list once
// it has been quiet for a second.
extern void ConfigMemHelper_on_100ms_timer(void);

// Core 0. Call every loop() iteration: carries out what the console asked for.
extern void ConfigMemHelper_run(void);

// Core 1 (serial console) -> Core 0. Each just sets a flag; the work happens in
// ConfigMemHelper_run(). They are safe to call again before it has run.
extern void ConfigMemHelper_request_defaults(void);             // `cfgdefaults`: ConfigMemHelper_reset_settings_to_default()
extern void ConfigMemHelper_request_factory_reset(void);        // `factoryreset`: everything to defaults, then reboot
extern void ConfigMemHelper_request_reboot(void);               // `reboot`: writes a pending locomotive list first
extern void ConfigMemHelper_request_trains_clear(void);         // empty the remembered-locomotive list

// `eestress <seconds>` / `eestress off` (bench, 2026-10-14): Core 0 writes a 64-byte EEPROM page on
// every pass for that long (1-300 s; 0 stops it), outside configuration memory, then says how
// many writes it made and how many of them overlapped a programming-track operation. For checking
// whether EEPROM traffic disturbs the ACK measurement: run `read1x 1 20` meanwhile.
extern void ConfigMemHelper_request_eeprom_stress(uint16_t seconds);
extern void ConfigMemHelper_request_provision_confirm(void);    // the 'Y' of the N/Y node-ID provisioning; reboots on success
extern void ConfigMemHelper_request_main_current_cal(uint16_t per10k);   // `mcal`: store it in the protected region (0 erases)

#if defined(PICO_CYW43_SUPPORTED)

// Core 1 (the console's `wifi` commands, Phase 17a) -> Core 0, which stores and applies them as
// ConfigMemHelper_set_wifi_on() / _ssid() / _password() above. The strings are copied: a newer
// request replaces one ConfigMemHelper_run() has not taken yet. The console checks them first with
// ConfigMemHelper_wifi_ssid_valid() / _password_valid().
extern void ConfigMemHelper_request_wifi_mode(uint8_t mode);    // `wifi off | on | ap` (CSCFG_WIFI_*)
extern void ConfigMemHelper_request_wifi_ssid(const char *ssid);
extern void ConfigMemHelper_request_wifi_password(const char *password);
extern void ConfigMemHelper_request_wifi_print(void);           // `wifi`: ConfigMemHelper_print_wifi()

#endif /* PICO_CYW43_SUPPORTED */

// Either core (reads RAM only). Prints the settings, the remembered locomotives, and
// the state of the storage -- the console's `cfg`, and the boot banner.
extern void ConfigMemHelper_print_status(void);

#ifdef __cplusplus
}
#endif

#endif /* __CS_CONFIG_MEM_HELPER__ */
