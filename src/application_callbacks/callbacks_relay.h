/*
 * callbacks_relay.h -- the booster -> station POM relay, the station's side (work_plan.md 4e; the design is
 * railcom_lcc_reporting.md, section E, "The POM relay"; written 2026-11-13, compiled, not run on hardware).
 *
 * A booster's RailCom detector sees its own district only, so a POM reply from a loco there never reaches
 * this station's detector. The booster (LCC_RPiPico_Booster, booster_railcom.cpp) pairs each of its
 * cutouts with the packet it followed and, after a configuration-variable access packet, sends that
 * cutout's Channel 2 as a PC Event Report with payload:
 *
 *   event <booster node ID>.B0.10, payload:
 *     0          format version, 1
 *     1          flags, 0
 *     2          P, the packet's length without its check byte (2-8)
 *     3..2+P     the packet's bytes
 *     3+P        R, Channel 2's byte count (1-6)
 *     4+P..      Channel 2's raw 4/8 codewords
 *
 * Core 0 (on_pc_event_report_with_payload, which the library calls for every such report, consumed or not,
 * once per node of the pool: only the station node's copy is taken) checks the version and the lengths and
 * queues it. Core 1 (loop1) decodes the codewords with the library's own Channel 2 decoder, as it decodes
 * this station's detector, and hands a POM datagram (ID 0) to CallbacksDccCv_on_relayed_pom() with the
 * packet: the strict rule judges it by that packet as it judges a local reply by the cutout's packet.
 *
 * Not counted as presence here: each booster reports its own district. Console: `relay`.
 *
 * Not vendored/protected; this is CommandStation's own application code.
 */

#ifndef __CALLBACKS_RELAY__
#define __CALLBACKS_RELAY__

#include <stdbool.h>
#include <stdint.h>

#include "../openlcb/openlcb_types.h"

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    // Core 0, in setup(), once the station node exists: only its copy of each report is taken.
    extern void CallbacksRelay_initialize(openlcb_node_t *station_node);

    // Core 0: openlcb_config_t's on_pc_event_report_with_payload (every PCER with payload, every node).
    extern void CallbacksRelay_on_pc_event_report_with_payload(openlcb_node_t *openlcb_node, event_id_t *event_id, uint16_t count, event_payload_t *payload);

    // Core 1, every loop1(): decodes what Core 0 queued and hands POM replies to callbacks_dcc_cv.
    extern void CallbacksRelay_run(void);

    // Core 1 (serial console `relay`).
    extern void CallbacksRelay_print_status(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_RELAY__ */
