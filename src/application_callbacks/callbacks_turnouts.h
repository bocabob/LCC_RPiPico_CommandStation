/*
 * callbacks_turnouts.h -- the LCC side of the display's Turnouts page (Phase 15c).
 *
 * Throwing: a tap sends the turnout's THROWN or CLOSED event as a PC Event Report from the command
 * station node, exactly what JMRI sends for the same turnout. The event is not registered as one
 * this node produces -- a turnout list of any size would not fit the library's small, per-node
 * event lists (work_plan.md Phase 15, open point 2) -- and nothing needs it to be: a PCER is heard
 * by every consumer whether or not its sender announced itself as a producer.
 *
 * Following: the library hands the application EVERY PC Event Report it receives, registered or
 * not (on_pc_event_report, protocol_event_transport.c). One for a turnout's event sets its state,
 * whoever sent it: JMRI, a panel, a turnout controller's feedback. The report reaches each of this
 * station's nodes; only the command station node's copy is used. The station never hears its own
 * reports, so a sent one is handed to its own consumers (CallbacksAccyMap_own_report(), Phase 19b):
 * this list takes the state, and the DCC gateway and the Accessory Map act on it -- a JMRI turnout
 * on the standard DCC accessory events moves the decoder through this station.
 *
 * Turnouts are named by their event IDs, never by table position, so a command queued before a
 * roster/turnout reload still goes to the right turnout.
 *
 * Core 0 only. Not vendored; CommandStation's own application code.
 */

#ifndef __CALLBACKS_TURNOUTS__
#define __CALLBACKS_TURNOUTS__

#include <stdbool.h>
#include <stdint.h>

#include "../openlcb/openlcb_types.h"

#define TURNOUT_QUEUE  8

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

    // Core 0, setup(): the node that sends the events and whose copy of received reports counts.
    extern void CallbacksTurnouts_initialize(openlcb_node_t *command_station_node);

    // The openlcb_config_t hook: every PC Event Report, on each of this station's nodes.
    extern void CallbacksTurnouts_on_pc_event_report(openlcb_node_t *openlcb_node, event_id_t *event_id);

    // Core 0 (the Turnouts page): throw (true) or close (false) the turnout at this table index.
    // False if there is no such turnout or the queue is full.
    extern bool CallbacksTurnouts_command(uint16_t index, bool thrown);

    // Core 0, every loop() iteration: sends what is queued.
    extern void CallbacksTurnouts_run(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_TURNOUTS__ */
