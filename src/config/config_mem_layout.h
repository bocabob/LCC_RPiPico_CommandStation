/*
 * config_mem_layout.h -- where things live in this node's configuration memory
 * (LCC memory space 0xFD), for LCC_RPiPico_CommandStation (Phase 4 step 5).
 *
 * Plain #defines, no types, so openlcb_user_config.c (C) can use them as well as
 * the C++ code. The struct that overlays these bytes is config_mem_t in
 * config_mem_helper.h, which static_asserts that it matches everything below.
 *
 * THE SOURCE OF TRUTH FOR THE BYTE LAYOUT IS CDI.xml (repo root): each
 * <segment origin="..."> there is one of the CSCFG_ADDR_* values below, and
 * the ints/strings inside are laid out back to back, big-endian, exactly as
 * config_mem_t declares them. Change the CDI and this file together, regenerate
 * _cdi_data[] in openlcb_user_config.c with `py tools/check_cdi.py --fix-array`
 * (which then checks everything against everything), and bump EEPROM_VERSION in
 * BoardSettings.h if any byte moved, so a stored image with the old layout is
 * rewritten with defaults instead of being misread.
 *
 * Byte 127 sits between the Node segment and the Command Station segment: Reset
 * Control, one byte, same origin as in the sibling nodes' CDIs. Before it was added
 * that byte was reserved padding (always 0) and no EEPROM_VERSION bump was needed,
 * because no byte moved: a stored image from that time reads 0 there, which is not one
 * of the three defined values, and config_mem_helper.cpp repairs it to Normal.
 *
 * The Short Circuit Protection segment (origin 144, Phase 5) was likewise added in reserved
 * space: no byte moved, no EEPROM_VERSION bump. A stored image from before it reads all
 * zeros there, which is out of range for the numeric settings, and config_mem_helper.cpp
 * repairs those to their defaults (the action byte's 0 is "stay off", also the default).
 *
 * Phase 6 (2026-09-22), two more additions, same treatment, still no EEPROM_VERSION bump:
 *   - "Max Active Locomotives" (byte 131) fills one byte of what was reserved space between
 *     the Command Station segment (128-130) and Short Circuit Protection (144) -- nothing
 *     after it moves. A stored image from before it existed reads 0 there, out of range
 *     (1-32), repaired to the default (32) the same way the other Command Station fields are.
 *   - CSCFG_TRAIN_SLOTS grew 4 -> 8. Active Locomotives is the LAST segment, so its four new
 *     slots (bytes 204-215) are appended past the old CSCFG_LEN_USED (204), not inserted --
 *     nothing else moves either. Those bytes were never written by any older firmware (the
 *     EEPROM read/write always transfers exactly sizeof(config_mem_t), i.e. CSCFG_LEN_USED,
 *     starting at 0 -- config_mem_helper.cpp), so on the first boot after this update they
 *     hold whatever the chip's real, untouched content is there, not necessarily zero. That
 *     is safe ONLY because config_mem_helper.cpp's _sanitize() already validates every train
 *     slot on every boot (not just newly-added ones) and clears any that is not (0,0) and not
 *     a genuinely valid DCC address -- confirmed by reading that loop before relying on it,
 *     not assumed by analogy with the two additions above.
 *
 * Phase 11 (2026-09-24): the Track Meters segment (origin 136, 4 bytes) went into reserved
 * space between Command Station (128-131) and Short Circuit Protection (144) -- no byte moved,
 * no EEPROM_VERSION bump. An image from before it reads all zeros there. The on/off byte's 0
 * is "on", the default, on purpose; the two numbers' 0 is out of range, and
 * config_mem_helper.cpp writes the segment's defaults when it finds it all zero.
 *
 * Phase 10 (2026-09-24): the DCC Gateway segment (origin 140, 4 bytes) fills the last reserved
 * bytes before Short Circuit Protection -- again no byte moved, no EEPROM_VERSION bump. Its pulse
 * time can never be 0 (the CDI's minimum is 10 ms), so a pulse time of 0 marks an image from
 * before the segment existed, and config_mem_helper.cpp writes the segment's defaults.
 *
 * Momentary functions (2026-09-26): the Throttle Screen segment (origin 152, 29 bytes) went into
 * the reserved space between Short Circuit Protection and Active Locomotives -- no byte moved, no
 * EEPROM_VERSION bump. Each byte is CSCFG_FN_LATCHING or CSCFG_FN_MOMENTARY; an image from before
 * the segment reads 0, which is neither, and config_mem_helper.cpp repairs every byte that is not
 * one of the two to that function's default.
 *
 * Phase 14 (2026-09-26): the LCC Hub segment (origin 184, 1 byte) went into reserved space behind
 * Throttle Screen -- no byte moved, no EEPROM_VERSION bump. Its 0 is "USB is the console", the
 * default and what an image from before the segment holds.
 *
 * Phase 14, WiFi (2026-09-26): the WiFi segment (origin 216, 98 bytes) is APPENDED after Active
 * Locomotives, which is no longer the last segment -- no byte moved, no EEPROM_VERSION bump. Like
 * the train slots added in Phase 6, those bytes were never written by an older firmware and hold
 * whatever the chip holds there (0xFF on a new chip), so config_mem_helper.cpp validates them on
 * every boot: a mode that is neither value means off, and a string with no terminator in its field
 * or a character outside 32-126 is cleared. CSCFG_SPACE_HIGHEST_ADDRESS went 255 -> 511.
 *
 * Track Meter Sensitivity (2026-09-27): a 3-byte segment APPENDED after WiFi (origin 314) -- no byte
 * moved, no EEPROM_VERSION bump. Track Meters itself could not grow: DCC Gateway follows it
 * directly. Its bytes hold whatever the chip holds on the first boot after the update; both
 * minimums are 1, so 0 as well as 0xFF is out of range and repairs to the default.
 *
 * Display and Console (2026-10-05): a 2-byte segment APPENDED after Track Meter Sensitivity
 * (origin 317) -- no byte moved, no EEPROM_VERSION bump. Each byte is one of two values; anything
 * else (0xFF on a new chip) repairs to the default, 0.
 *
 * Web Page (Phase 17d, 2026-10-13): a 1-byte segment APPENDED after Display and Console (origin
 * 319) -- no byte moved, no EEPROM_VERSION bump. Anything but its three values (whatever an older
 * image left there) repairs to the default, Open.
 *
 * Web Screen (Phase 20b, 2026-11-05): a 1-byte segment APPENDED after the Accessory Map (origin
 * 2760) -- no byte moved, no EEPROM_VERSION bump. Anything but its three values (0xFF on a chip that
 * never held it) repairs to the default, View Only.
 *
 * Trip Scope and Boosters (Phase 16, 2026-11-13): a 1-byte segment (origin 2761) and a 249-byte one
 * (origin 2762) APPENDED after Web Screen -- no byte moved, no EEPROM_VERSION bump. The sanitizer
 * repairs what a chip that never held them has there (the segments' own comments below).
 *
 * RailCom Detector (2026-11-27): an 8-byte segment (origin 3011) APPENDED after Boosters, the same way.
 *
 * Memory map of the EEPROM (24LC256, 32768 bytes):
 *
 *      0 ..   3018   config memory this file describes (CSCFG_LEN_USED bytes; the
 *                    Accessory Map, 320 on, since Phase 19b; Web Screen, 2760, since 20b;
 *                    Trip Scope, 2761, and Boosters, 2762, since Phase 16; RailCom
 *                    Detector, 3011, since 2026-11-27)
 *   3019 .. 32703    unused -- CDI-addressable up to 4095 but unmapped, reads as zero
 *  32704 .. 32767    protected region (CONFIG_MEM_SIZE and up): node identity
 *                    block at +0, EEPROM_VERSION marker at +12; never touched
 *                    by anything that works on config memory
 *                    (LCC_NODE_STANDARD.md §7.1, node_identity.h)
 *
 * Not vendored/protected; this is CommandStation's own application code.
 */

#ifndef __CS_CONFIG_MEM_LAYOUT__
#define __CS_CONFIG_MEM_LAYOUT__

// ---- Segment "Node" (origin 0) ----------------------------------------------
// The user-visible name and description of the node. The library reads them for
// SNIP and for ACDI user space (0xFB) from these fixed offsets, so this segment
// must stay first and exactly this shape: 63-byte name, then 64-byte description.
#define CSCFG_ADDR_NODE              0
#define CSCFG_LEN_NODE_NAME          63
#define CSCFG_LEN_NODE_DESCRIPTION   64

// ---- Segment "Reset Control" (origin 127) -----------------------------------
// One byte that says what this node does at its NEXT reset or reboot -- read at boot,
// acted on, then put back to CSCFG_RESET_NORMAL so it happens once. The values, and
// the labels in CDI.xml, are the same as in every sibling node's CDI; they come from
// the older OpenLCB_Single_Thread library's reset control (OpenLcbCore.h:
// RESET_NORMAL_VAL 0xEE, RESET_NEW_EVENTS_VAL 0x33, RESET_FACTORY_DEFAULTS_VAL 0xFF).
//
// This node keeps no event IDs in configuration memory (its events are well-known ones
// or derived from the node ID), so there are none to regenerate and the two clearing
// values do the same thing here: settings and the remembered-locomotive list go back to
// their defaults. The node ID is never touched by a reset -- it is not in this image.
#define CSCFG_ADDR_RESET_CONTROL     127
#define CSCFG_LEN_RESET_CONTROL      1

#define CSCFG_RESET_NORMAL           238   // 0xEE  "Normal Operation"
#define CSCFG_RESET_NEW_EVENT_IDS    51    // 0x33  "Clear Everything but Create New Unused EventIDs"
#define CSCFG_RESET_FACTORY_DEFAULTS 255   // 0xFF  "Clear Everything back to Factory Defaults"

// ---- Segment "Command Station" (origin 128) ---------------------------------
//   +0  1 byte   behavior after power returns (CSCFG_RESUME_*)
//   +1  2 bytes  RailCom presence timeout in ms, big-endian
//   +3  1 byte   max active locomotives (Phase 6, 2026-09-22)
#define CSCFG_ADDR_OPTIONS           128
#define CSCFG_LEN_OPTIONS            4

// What locomotives do when the layout leaves Emergency Stop / Emergency Off.
#define CSCFG_RESUME_STAY_STOPPED    0    // stay stopped until the throttle sends a new speed (default)
#define CSCFG_RESUME_AT_SET_SPEED    1    // carry on at the speed the throttle last set

// RailCom presence timeout: how long a locomotive's address may go unheard
// before its exit event. These are the CDI element's <min>/<max>/<default>;
// callbacks_presence.h has the same three numbers (config_mem_helper.cpp
// static_asserts they agree).
#define CSCFG_PRESENCE_TIMEOUT_MIN_MS      200
#define CSCFG_PRESENCE_TIMEOUT_MAX_MS      60000
#define CSCFG_PRESENCE_TIMEOUT_DEFAULT_MS  5000

// Max Active Locomotives: a runtime ceiling BELOW USER_DEFINED_TRAIN_NODE_COUNT
// (openlcb_user_config.h) on how many distinct locomotives this boot session will ever
// create a train node for -- see callbacks_train.h. The compiled pool (32) is the most this
// firmware can ever do without a rebuild; this setting only turns that down, e.g. if 32 turns
// out to be far more than this layout ever uses and the operator would rather a runaway
// throttle-search loop stop early than quietly fill the pool. <max> here must equal
// USER_DEFINED_TRAIN_NODE_COUNT -- config_mem_helper.cpp static_asserts it, so raising the
// compiled pool without raising this one back up would silently make the CDI's own stated
// max wrong instead of just capping lower than intended.
#define CSCFG_MAX_ACTIVE_LOCOMOTIVES_MIN      1
#define CSCFG_MAX_ACTIVE_LOCOMOTIVES_MAX      32
#define CSCFG_MAX_ACTIVE_LOCOMOTIVES_DEFAULT  32

// ---- Segment "Track Meters" (origin 136) ------------------------------------
// Track current and voltage reported to JMRI's meter window (Phase 11, callbacks_meters.h).
//   +0  1 byte   reports (CSCFG_METERS_*)
//   +1  2 bytes  supply voltage in tenths of a volt, big-endian: what "Track Voltage" shows
//                while the main track is on (there is no voltage sensing); 0 V while it is off
//   +3  1 byte   report interval in seconds
#define CSCFG_ADDR_METERS            136
#define CSCFG_LEN_METERS             4

#define CSCFG_METERS_ON              0    // send reports (default -- also what an old image's 0 means)
#define CSCFG_METERS_OFF             1

#define CSCFG_METERS_SUPPLY_MIN_DV       10     // 1.0 V
#define CSCFG_METERS_SUPPLY_MAX_DV       300    // 30.0 V
#define CSCFG_METERS_SUPPLY_DEFAULT_DV   150    // 15.0 V

#define CSCFG_METERS_INTERVAL_MIN_S      1
#define CSCFG_METERS_INTERVAL_MAX_S      60
#define CSCFG_METERS_INTERVAL_DEFAULT_S  1

// ---- Segment "DCC Gateway" (origin 140) ------------------------------------
// Well-known LCC DCC accessory events -> DCC accessory packets (Phase 10, callbacks_accessory.h).
//   +0  1 byte   mode (CSCFG_GATEWAY_*)
//   +1  2 bytes  pulse time in ms, big-endian: how long after a switch command its off packet goes
//   +3  1 byte   queue time limit in seconds: how long a command waits while the main track is
//                off; 0 = drop it at once
#define CSCFG_ADDR_GATEWAY           140
#define CSCFG_LEN_GATEWAY            4

#define CSCFG_GATEWAY_ON_PULSE       0    // on, off packet after the pulse time (default)
#define CSCFG_GATEWAY_ON_NO_OFF      1    // on, no off packet (decoders that time their own outputs)
#define CSCFG_GATEWAY_OFF            2    // the accessory events are ignored

#define CSCFG_GATEWAY_PULSE_MIN_MS       10
#define CSCFG_GATEWAY_PULSE_MAX_MS       5000
#define CSCFG_GATEWAY_PULSE_DEFAULT_MS   200

#define CSCFG_GATEWAY_QUEUE_MIN_S        0
#define CSCFG_GATEWAY_QUEUE_MAX_S        60
#define CSCFG_GATEWAY_QUEUE_DEFAULT_S    10

// ---- Segment "Short Circuit Protection" (origin 144) ------------------------
// What the command station does when the main track draws too much current (Phase 5,
// callbacks_protect.h). All five are settings of the same rule: "if the current stays above
// the trip current for the trip time, cut the main track power, say so on the LCC bus, and
// then do what the action says".
//   +0  1 byte   after a trip (CSCFG_SHORT_*)
//   +1  2 bytes  trip current in mA, big-endian
//   +3  2 bytes  trip time in ms, big-endian
//   +5  1 byte   retry count
//   +6  2 bytes  retry delay in seconds, big-endian
// The retry count and delay only matter when the action is CSCFG_SHORT_RETRY.
#define CSCFG_ADDR_SHORT             144
#define CSCFG_LEN_SHORT              8

#define CSCFG_SHORT_STAY_OFF         0    // stay off until power is switched on again (default)
#define CSCFG_SHORT_RETRY            1    // switch it on again after the retry delay, up to the retry count

// The trip current has the tightest limits: it is set by the track driver hardware. The
// CDI offers the range this board's drivers allow, and the default is where the station
// trips out of the box. Those two are MAIN_TRIP_MAX_MA and MAIN_TRIP_DEFAULT_MA of
// board_configs/CommandStationTrackHw.h -- config_mem_helper.cpp static_asserts these agree
// with the hardware selected in BoardSettings.h, so selecting other hardware (the 5 A alt
// board) stops the build here until CDI.xml and these numbers say what that board can do.
// (Values for CS_TRACK_HW_V1C: driver limit 2945 mA, 90 % of it, and 82 % rounded to 50 mA.
// For CS_TRACK_HW_ALT_V2: the DRV8701E's chopping point reads 10760 mA, so 9684 and 8800.)
#define CSCFG_TRIP_CURRENT_MIN_MA        100
#define CSCFG_TRIP_CURRENT_MAX_MA        9684
#define CSCFG_TRIP_CURRENT_DEFAULT_MA    8800

// How long the current has to stay above the trip current. Short enough that a real short
// is cut quickly (the driver holds the current at its own limit meanwhile), long enough
// that the inrush of locomotives' capacitors when power comes on does not count as one.
#define CSCFG_TRIP_TIME_MIN_MS           10
#define CSCFG_TRIP_TIME_MAX_MS           1000
#define CSCFG_TRIP_TIME_DEFAULT_MS       30

// Retry: how many times in a row, and how long to wait before each. The count starts over
// once the track has stayed powered for CALLBACKS_PROTECT_STABLE_MS (callbacks_protect.h).
#define CSCFG_RETRY_COUNT_MIN            1
#define CSCFG_RETRY_COUNT_MAX            10
#define CSCFG_RETRY_COUNT_DEFAULT        3
#define CSCFG_RETRY_DELAY_MIN_S          1
#define CSCFG_RETRY_DELAY_MAX_S          600
#define CSCFG_RETRY_DELAY_DEFAULT_S      5

// ---- Segment "Throttle Screen" (origin 152) ---------------------------------
// How the status display's throttle page treats each function button (2026-09-26, the user's
// choice): latching (a tap turns it on, the next tap off) or momentary (on only while the button
// is held -- horn, bell). One byte per function, F0 first. Applies to every locomotive.
#define CSCFG_ADDR_THROTTLE          152
#define CSCFG_THROTTLE_FUNCTIONS     29       // F0-F28, as the throttle page shows them
#define CSCFG_LEN_THROTTLE           CSCFG_THROTTLE_FUNCTIONS

#define CSCFG_FN_LATCHING            1
#define CSCFG_FN_MOMENTARY           2

// Momentary by default: F1 (bell) and F2 (horn), as most sound decoders map them.
#define CSCFG_FN_MOMENTARY_DEFAULT_MASK  ((1UL << 1) | (1UL << 2))

// ---- Segment "LCC Hub" (origin 184) -----------------------------------------
// Phase 14: what the USB port carries (callbacks_hub.h). Bytes 185-191 are left for the WiFi link.
//   +0  1 byte   USB port (CSCFG_USB_*)
#define CSCFG_ADDR_HUB               184
#define CSCFG_LEN_HUB                1

#define CSCFG_USB_CONSOLE            0    // the serial console (default -- also what an old image's 0 means)
#define CSCFG_USB_HUB                1    // an LCC hub for JMRI: GridConnect, the console on the display

// ---- Segment "Active Locomotives" (origin 192) ------------------------------
// The locomotive nodes re-created at every boot (see callbacks_train.cpp).
// One replicated group, CSCFG_TRAIN_SLOTS instances back to back, each:
//   +0  2 bytes  DCC address, big-endian; 0 = the slot is empty
//   +2  1 byte   address type (CSCFG_TRAIN_TYPE_*)
// CSCFG_TRAIN_SLOTS must be <= USER_DEFINED_TRAIN_NODE_COUNT (openlcb_user_config.h) --
// config_mem_helper.cpp static_asserts it -- but does NOT have to equal it: this is how many
// locomotives are remembered ACROSS A REBOOT (so an open JMRI throttle keeps working), not
// how many can be created live in one session. 8 was the user's own call (2026-09-22, in a
// live pool of 32): most locomotives a throttle picks up and puts down within a session never
// need remembering at all -- Verify Node ID Global / Train Search re-creates their node on
// demand the moment something addresses them again, remembered or not. Only a locomotive
// with a throttle still assigned at the moment of an unplanned reboot benefits from being on
// this list, which is a much smaller number than "how many can ever run at once".
#define CSCFG_ADDR_TRAINS            192
#define CSCFG_TRAIN_SLOTS            8
#define CSCFG_LEN_TRAIN_SLOT         3

#define CSCFG_TRAIN_TYPE_SHORT       0    // short address, 1-127
#define CSCFG_TRAIN_TYPE_LONG        1    // long address, 1-10239

#define CSCFG_TRAIN_ADDRESS_SHORT_MAX  127
#define CSCFG_TRAIN_ADDRESS_LONG_MAX   10239

// ---- Segment "WiFi" (origin 216) --------------------------------------------
// Phase 14: the LCC hub's WiFi link, on a Raspberry Pi Pico 2 W build (callbacks_hub.h). A build
// for the plain Pico 2 keeps the settings but has no WiFi.
//   +0   1 byte    WiFi (CSCFG_WIFI_*)
//   +1   33 bytes  network name (SSID), NUL-terminated
//   +34  64 bytes  password, NUL-terminated (readable over LCC like every CDI string: the user's
//                  decision, 2026-09-26)
#define CSCFG_ADDR_WIFI              216
#define CSCFG_LEN_WIFI_SSID          33
#define CSCFG_LEN_WIFI_PASSWORD      64
#define CSCFG_LEN_WIFI               (1 + CSCFG_LEN_WIFI_SSID + CSCFG_LEN_WIFI_PASSWORD)

#define CSCFG_WIFI_OFF               0    // the default until Phase 17c
#define CSCFG_WIFI_ON                1    // join the network named; with none named, the access point
#define CSCFG_WIFI_AP                2    // the station's own access point (Phase 17c, 2026-10-13)
// The default (Phase 17c, decision 6): On, so a new or factory-reset station, which has no network
// name, comes up as its own access point. Stored values are kept: a station that was Off stays
// Off. The same byte: no EEPROM_VERSION bump.
#define CSCFG_WIFI_DEFAULT           CSCFG_WIFI_ON

// ---- Segment "Track Meter Sensitivity" (origin 314) --------------------------
// When a meter report may be skipped (callbacks_meters.h; the user, 2026-09-27). At each report
// interval the reading is not sent if neither value has moved from the last report SENT by more
// than these, unless that report is more than a minute old.
//   +0  2 bytes  current sensitivity in mA, big-endian
//   +2  1 byte   voltage sensitivity in tenths of a volt
#define CSCFG_ADDR_METER_SENS        (CSCFG_ADDR_WIFI + CSCFG_LEN_WIFI)
#define CSCFG_LEN_METER_SENS         3

#define CSCFG_METER_SENS_CURRENT_MIN_MA      1
#define CSCFG_METER_SENS_CURRENT_MAX_MA      1000
#define CSCFG_METER_SENS_CURRENT_DEFAULT_MA  10

#define CSCFG_METER_SENS_VOLTAGE_MIN_DV      1      // 0.1 V
#define CSCFG_METER_SENS_VOLTAGE_MAX_DV      50     // 5.0 V
#define CSCFG_METER_SENS_VOLTAGE_DEFAULT_DV  1      // 0.1 V

// ---- Segment "Display and Console" (origin 317) ------------------------------
// The user, 2026-10-05; both are also switched from the display's Settings page.
//   +0  1 byte   how the Status page shows the fast clock (CSCFG_CLOCK_*)
//   +1  1 byte   whether the console shows every CAN frame, the Rx/Tx trace (CSCFG_TRAFFIC_*)
#define CSCFG_ADDR_DISPLAY           (CSCFG_ADDR_METER_SENS + CSCFG_LEN_METER_SENS)
#define CSCFG_LEN_DISPLAY            2

#define CSCFG_CLOCK_12H              0    // 3:05 PM (default)
#define CSCFG_CLOCK_24H              1    // 15:05

#define CSCFG_TRAFFIC_SHOW           0    // the Rx/Tx trace (the default until 2026-10-13)
#define CSCFG_TRAFFIC_HIDE           1
// The default (the user, 2026-10-13): hidden. A trace of every frame floods the console; it is for
// looking into a problem ("Debug Messages" on the Settings page). Shown was the default until
// then, so `cfgdefaults` switched it on. Stored values are kept: only a new or reset station
// changes. The same byte: no EEPROM_VERSION bump.
#define CSCFG_TRAFFIC_DEFAULT        CSCFG_TRAFFIC_HIDE

// ---- Segment "Web Page" (origin 319) -----------------------------------------
// The station's own web page (callbacks_web.h; Phase 17d, the user, 2026-10-13). Also set from the
// console (`web open | settings | closed`) and the Settings page's [Web Page] button.
//   +0  1 byte   what the page offers (CSCFG_WEB_*)
#define CSCFG_ADDR_WEB               (CSCFG_ADDR_DISPLAY + CSCFG_LEN_DISPLAY)
#define CSCFG_LEN_WEB                1

#define CSCFG_WEB_OPEN               0    // the page, settings changes and firmware update (default)
#define CSCFG_WEB_SETTINGS           1    // the page and settings changes; no firmware update
#define CSCFG_WEB_CLOSED             2    // no page: the server does not listen, nothing announced
#define CSCFG_WEB_DEFAULT            CSCFG_WEB_OPEN

// ---- Segment "Accessory Map" (origin 320) ------------------------------------
// Any LCC event to a DCC accessory (callbacks_accy_map.h; Phase 19b, 2026-10-22): the idea of
// RR-CirKits' LCC-LocoNet Gateway's lines. APPENDED after Web Page: no byte moved, no
// EEPROM_VERSION bump. On the first boot after the update its bytes are whatever the chip held
// there (0xFF on a new chip), so the sanitizer clears every line whose kind is none of the three
// values. Phase 18 moves it (work_plan.md). All zeros is the default: LCC numbering, no refresh,
// every line unused.
//   +0  1 byte   the keypad's numbering at boot (CSCFG_MAP_NUMBERING_*)
//   +1  1 byte   send every known state again when the main track comes on (CSCFG_MAP_REFRESH_*)
//   +2  6 bytes  spare (0)
//   +8  CSCFG_MAP_LINES lines of CSCFG_LEN_MAP_LINE bytes:
//         +0   16 bytes  name, NUL-terminated
//         +16  1 byte    kind (CSCFG_MAP_KIND_*)
//         +17  2 bytes   number, big-endian, in LCC numbering: a basic accessory 1-2048 (output
//                        n - 1), an extended accessory's packet address 0-2047
//         +19  8 bytes   event A: closes a basic accessory, sends aspect A; all zeros = none
//         +27  8 bytes   event B: throws a basic accessory, sends aspect B; all zeros = none
//         +35  1 byte    aspect A (extended only)
//         +36  1 byte    aspect B (extended only)
//         +37  1 byte    the off packet (CSCFG_MAP_OFF_*)
#define CSCFG_ADDR_MAP               (CSCFG_ADDR_WEB + CSCFG_LEN_WEB)
#define CSCFG_LEN_MAP_HEAD           8
#define CSCFG_MAP_LINES              64
#define CSCFG_LEN_MAP_NAME           16
#define CSCFG_LEN_MAP_LINE           38
#define CSCFG_ADDR_MAP_LINES         (CSCFG_ADDR_MAP + CSCFG_LEN_MAP_HEAD)
#define CSCFG_LEN_MAP                (CSCFG_LEN_MAP_HEAD + CSCFG_MAP_LINES * CSCFG_LEN_MAP_LINE)

#define CSCFG_MAP_NUMBERING_LCC      0    // as the events and the console's `accy` (default)
#define CSCFG_MAP_NUMBERING_JMRI     1    // as JMRI's DCC turnouts: the wire's address minus 3

#define CSCFG_MAP_REFRESH_OFF        0    // default
#define CSCFG_MAP_REFRESH_ON         1

#define CSCFG_MAP_KIND_UNUSED        0    // default
#define CSCFG_MAP_KIND_BASIC         1    // a turnout: A closes, B throws
#define CSCFG_MAP_KIND_EXTENDED      2    // a signal: A and B send their aspects

#define CSCFG_MAP_OFF_AS_MODE        0    // the gateway's mode decides (default)
#define CSCFG_MAP_OFF_ALWAYS         1    // an off packet after the pulse time
#define CSCFG_MAP_OFF_NEVER          2

#define CSCFG_MAP_BASIC_MIN          1
#define CSCFG_MAP_BASIC_MAX          2048
#define CSCFG_MAP_EXTENDED_MAX       2047
#define CSCFG_MAP_NUMBER_MAX         2048 // the CDI's <max>, both kinds together

// ---- Segment "Web Screen" (origin 2760) --------------------------------------
// The display on the station's web page (Phase 20b, 2026-11-05; callbacks_web.h, screen_mirror.h):
// whether a browser may only watch, may also touch, or gets no screen at all. Also set from the
// console (`web screen view | touch | off`). APPENDED after the Accessory Map: no byte moved, no
// EEPROM_VERSION bump. On the first boot after the update its byte is whatever the chip held there
// (0xFF on a new chip), which the sanitizer repairs to the default, View Only. Phase 18 moves it into
// the Web Page group (work_plan.md).
//   +0  1 byte   what a browser may do with the screen (CSCFG_SCREEN_*)
#define CSCFG_ADDR_WEB_SCREEN        (CSCFG_ADDR_MAP + CSCFG_LEN_MAP)
#define CSCFG_LEN_WEB_SCREEN         1

#define CSCFG_SCREEN_VIEW            0    // watch only: taps in the browser do nothing (default)
#define CSCFG_SCREEN_TOUCH           1    // watch and touch, as at the panel
#define CSCFG_SCREEN_OFF             2    // no screen on the web page
#define CSCFG_SCREEN_DEFAULT         CSCFG_SCREEN_VIEW

// ---- Segment "Trip Scope" (origin 2761) ---------------------------------------
// Phase 16 (2026-11-13; the user's rule of 2026-10-10, work_plan.md "The station's own trip"): what a
// short circuit on this station's main track switches off. This district only (the default): the
// track is cut and nothing is said on LCC, so the boosters' districts run on. The whole layout: the
// trip also sends Emergency Off, as every trip did before Phase 16. The boosters have the same choice
// (LCC_RPiPico_Common's BOOSTER_STATION_PROTOCOL.md §3). The CDI shows it right after Short Circuit
// Protection, which has no byte to spare. APPENDED after Web Screen: no byte moved, no EEPROM_VERSION
// bump; anything but its two values (0xFF on a chip that never held it) repairs to the default.
//   +0  1 byte   CSCFG_TRIP_SCOPE_*
#define CSCFG_ADDR_TRIP_SCOPE        (CSCFG_ADDR_WEB_SCREEN + CSCFG_LEN_WEB_SCREEN)
#define CSCFG_LEN_TRIP_SCOPE         1

#define CSCFG_TRIP_SCOPE_DISTRICT    0    // this station's main track only (default)
#define CSCFG_TRIP_SCOPE_LAYOUT      1    // the whole layout: the trip sends Emergency Off
#define CSCFG_TRIP_SCOPE_DEFAULT     CSCFG_TRIP_SCOPE_DISTRICT

// ---- Segment "Boosters" (origin 2762) ------------------------------------------
// Phase 16 (2026-11-13, callbacks_boosters.h): whether the station follows the boosters' status records
// at all, and the boosters it has seen, so one that does not report after a boot is shown as missing.
// The station fills the list itself: a booster's node ID and the first 12 characters of its name, as
// text ("05.01.01.01.9F.60"), in the first empty line the first time it reports. Clearing a line in a
// configuration tool forgets that booster; one still reporting is listed again at its next record.
// APPENDED after Trip Scope: no byte moved, no EEPROM_VERSION bump. The sanitizer clears a line whose
// node ID does not read as one (0xFF on a chip that never held it) and a name that is not printable.
//   +0  1 byte   monitoring (CSCFG_BOOSTERS_*)
//   +1  8 x 31   a remembered booster: its node ID (18-byte string), its name (13-byte string)
#define CSCFG_ADDR_BOOSTERS          (CSCFG_ADDR_TRIP_SCOPE + CSCFG_LEN_TRIP_SCOPE)
#define CSCFG_BOOSTER_SLOTS          8
#define CSCFG_LEN_BOOSTER_ID         18       // "05.01.01.01.9F.60" and its terminator
#define CSCFG_LEN_BOOSTER_NAME       13       // the status record's 12 bytes and a terminator
#define CSCFG_LEN_BOOSTER_SLOT       (CSCFG_LEN_BOOSTER_ID + CSCFG_LEN_BOOSTER_NAME)
#define CSCFG_LEN_BOOSTERS           (1 + CSCFG_BOOSTER_SLOTS * CSCFG_LEN_BOOSTER_SLOT)

#define CSCFG_BOOSTERS_ON            0    // show and control the boosters (default)
#define CSCFG_BOOSTERS_OFF           1    // ignore their status records
#define CSCFG_BOOSTERS_DEFAULT       CSCFG_BOOSTERS_ON

// ---- Segment "RailCom Detector" (origin 3011) -----------------------------------
// 2026-11-27 (the user, LCC_RPiPico_Booster's int_v1_bringup.md C7): the DCC Detection events' ID. Its
// upper six bytes name the detector (callbacks_presence.cpp); the lower two are not used. An ID of its
// own, apart from the node ID, because JMRI's Reporter reads every event under its six bytes as a
// locomotive: on the boosters it read their status record as locomotive 0. The default (the user,
// 2026-11-28) is the node ID with 0x0A for its first byte, .00.00 after it
// (ConfigMemHelper_detector_default_id()): OpenLCB's range for IDs a layout allocates itself. The same
// on the station and the boosters. Until then it was the node ID's .00.00. Set to the node ID, the boot
// and `presence` warn. In the next free slot for now. APPENDED after Boosters: no byte moved, no
// EEPROM_VERSION bump. The sanitizer gives a value
// that cannot be an ID (all 0xFF on a chip that never held it, or all zero) the default.
//   +0  8 bytes  event ID, big-endian
#define CSCFG_ADDR_DETECTOR          (CSCFG_ADDR_BOOSTERS + CSCFG_LEN_BOOSTERS)
#define CSCFG_LEN_DETECTOR           8

// ---- Totals -----------------------------------------------------------------

// Bytes of config memory that hold anything. Everything above this is unmapped.
#define CSCFG_LEN_USED               (CSCFG_ADDR_DETECTOR + CSCFG_LEN_DETECTOR)

// highest_address advertised for space 0xFD. Deliberately NOT CSCFG_LEN_USED - 1:
// the vendored library's read/write overrun clamp is off by one when a transfer
// ends exactly one byte short of highest_address (upstream_fixes/README_openlcb.md,
// "Observed, not fixed" item 3), which would turn a 2-byte write of the last
// locomotive's DCC address into a 3-byte write over its type byte. A round number
// well past the last CDI byte leaves every CDI-addressed transfer clear of it (511
// until the Accessory Map, Phase 19b).
#define CSCFG_SPACE_HIGHEST_ADDRESS  4095

#endif /* __CS_CONFIG_MEM_LAYOUT__ */
