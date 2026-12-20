/*
 * callbacks_meters.h -- track current and voltage in JMRI's meter window, for
 * LCC_RPiPico_CommandStation (Phase 11, 2026-09-24).
 *
 * How JMRI learns about meters on LCC (read from JMRI 5.17.1's own jars, 2026-09-24):
 * jmri.jmrix.openlcb.OlcbMeterManager listens for Producer/Consumer Event Reports WITH
 * PAYLOAD in the OpenLCB Location Services format (org.openlcb.implementations.
 * LocationServiceUtils, a draft standard) and creates a voltage or current meter for each
 * "analog block" in one. Nothing has to be set up in JMRI; the meters appear once the first
 * report arrives, and JMRI's meter window can then show them.
 *
 *   Event ID   01.02 . <the reporting node's 6-byte ID>     (here: the command station)
 *   Payload    +0  2 bytes  flags, 0
 *              +2  6 bytes  node ID of the thing measured   (the command station again)
 *              +8  blocks, each [len][type][content...] -- len counts the bytes after itself
 *   Analog block: type 11, then the value as a float16 (2 bytes, big-endian: the same
 *   encoding as a Traction speed), then a unit byte (1 volts, 2 amperes), then UTF-8 text
 *   naming the meter. JMRI names a meter from the measured node's SNIP user name and that text.
 *
 * Every report carries two blocks:
 *   - "Track Current": the main track's average over the last complete one-second window,
 *     the same number the status display shows (CallbacksProtect_main_current_ma()).
 *   - "Track Voltage": there is no voltage sensing, so it is the supply voltage set in the
 *     CDI while the main track is on, and 0 while it is off.
 *
 * Sending a PCER with payload over CAN needs the vendored library's local addition L2
 * (upstream_fixes/README_openlcb.md): OpenLcbApplication_send_event_pc_report_with_payload()
 * and the FIRST/MIDDLE/LAST framing in can_tx_message_handler.c. Without it the library hit
 * assert(false) on any such message.
 *
 * The CDI segment "Track Meters" (config_mem_layout.h) turns the reports on or off and sets
 * the supply voltage and the report interval; config_mem_helper.cpp pushes them here.
 * Unchanged readings are not re-sent (the user, 2026-09-27): at each report interval the report
 * is skipped when the current has moved no more than the current sensitivity and the voltage no
 * more than the voltage sensitivity (CDI segment "Track Meter Sensitivity") from the last report
 * SENT -- unless that report is more than METERS_MAX_QUIET_MS old, so a JMRI started later still
 * finds the meters within a minute. The first report after boot, and the first after the reports
 * are switched on, always goes.
 *
 * Core 0 only (the LCC stack). Not vendored/protected; this is CommandStation's own code.
 */

#ifndef __CALLBACKS_METERS__
#define __CALLBACKS_METERS__

#include <stdbool.h>
#include <stdint.h>

#include "../openlcb/openlcb_types.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

    // Core 0, setup(), before the node's first login pass: registers the report event as
    // one this node produces, so it answers Identify Producers / Identify Events for it.
    extern void CallbacksMeters_initialize(openlcb_node_t *command_station_node);

    // Core 0. From config_mem_helper.cpp at boot, after a reset, and after a configuration
    // tool writes the Track Meters segment. The values are already range-checked.
    extern void CallbacksMeters_apply_settings(bool enabled, uint16_t supply_decivolts, uint8_t interval_s,
                                               uint16_t current_sensitivity_ma, uint8_t voltage_sensitivity_dv);

    // Core 0, every loop() iteration: sends a report when one is due.
    extern void CallbacksMeters_run(void);

    // Serial console (`meters`): the settings, the last report, how many were sent and skipped.
    extern void CallbacksMeters_print_status(void);

    // Serial console (`meters trace on|off`): whether callbacks_can.cpp's Tx trace prints the
    // report's CAN frames. Off by default -- one report is several frames, every interval.
    extern void CallbacksMeters_set_trace(bool on);
    extern bool CallbacksMeters_trace_on(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_METERS__ */
