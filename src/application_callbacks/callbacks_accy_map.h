/*
 * callbacks_accy_map.h -- the Accessory Map (Phase 19b/19c, 2026-10-22): any LCC event to a DCC
 * accessory, the idea of RR-CirKits' LCC-LocoNet Gateway's lines, and the map's side of the screen.
 *
 * The lines live in configuration memory (CDI segment "Accessory Map", config_mem_layout.h): a name,
 * turnout (basic) or signal (extended), the accessory's number in LCC numbering, two events and, for
 * a signal, the aspect each one sends. For a turnout, event A closes it and event B throws it.
 *
 * Matching: the library hands the application every PC Event Report, registered or not
 * (on_pc_event_report); the command station node's copy is compared against every line in use, in
 * config memory's RAM image. The events are NOT registered as consumed -- each would cost 16 bytes
 * in every one of the pool's nodes (work_plan.md Phase 19b) -- so the station does not answer
 * Identify Consumers for them. A match goes to the DCC gateway's ring as an LCC event's command:
 * the gateway's mode (Off ignores it) and its queue time limit (CallbacksAccessory_map_lcc()).
 *
 * The station's own commands for a line (the Turnouts page, the console's `accy map`): the
 * keypad's rule, whatever the mode and refused with the main track off
 * (CallbacksAccessory_map_screen()); then the line's event goes out as a PC Event Report from the
 * command station node, so JMRI and panels follow.
 *
 * The station never hears its own reports, so whatever it sends is also handed to its own
 * consumers (CallbacksAccyMap_own_report()): the gateway's well-known events, the Turnouts page's
 * JMRI turnouts and the map's other lines. A JMRI turnout tapped on the Turnouts page now moves a
 * DCC decoder through this station, as it would through any other command station on the bus.
 *
 * State: each line's last value, A or B, in RAM and unknown after a boot (DCC has no feedback). Set
 * by every command the gateway hears or takes for the same accessory (CallbacksAccyMap_note()): the
 * line's own events, a well-known event, the keypad, the station's own commands.
 *
 * Refresh: every line whose state is known is sent again, one command every ACCY_MAP_REFRESH_MS,
 * from the Turnouts page's [Refresh] or, with the segment's setting, whenever the main track comes
 * on. Commands go as the station's own; no events are sent.
 *
 * Learn: the next PC Event Report heard is kept for the line editor (CallbacksAccyMap_learn_*()),
 * skipping the fast clock's events, which arrive every fast minute.
 *
 * Core 0 only, except CallbacksAccyMap_print_lines() and CallbacksAccyMap_request_command() (the
 * console, Core 1). Not vendored; CommandStation's own application code.
 */

#ifndef __CALLBACKS_ACCY_MAP__
#define __CALLBACKS_ACCY_MAP__

#include <stdbool.h>
#include <stdint.h>

#include "../openlcb/openlcb_types.h"
#include "../config/config_mem_helper.h"   // config_map_line_t
#include "callbacks_accessory.h"           // accy_screen_result_t

#define ACCY_MAP_UNKNOWN       0
#define ACCY_MAP_A             1    // closed, or aspect A
#define ACCY_MAP_B             2    // thrown, or aspect B

#define ACCY_MAP_REFRESH_MS    250  // the user, 2026-10-22
#define ACCY_MAP_EVENT_QUEUE   8    // the station's own reports waiting for the bus

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

    // Core 0, setup(): the node that sends the station's reports and whose copy of received ones counts.
    extern void CallbacksAccyMap_initialize(openlcb_node_t *command_station_node);

    // The openlcb_config_t hook: every PC Event Report, on each of this station's nodes.
    extern void CallbacksAccyMap_on_pc_event_report(openlcb_node_t *openlcb_node, event_id_t *event_id);

    // Core 0, every loop() iteration: the station's own reports, the refresh, the console's requests.
    extern void CallbacksAccyMap_run(void);

    // Core 0. A command for an accessory the gateway heard or took: wire is a basic output or an
    // extended packet address. The lines for that accessory take its state.
    extern void CallbacksAccyMap_note(uint16_t wire, bool extended, bool closed, uint8_t aspect);

    // Core 0. From config_mem_helper after anything that can change lines first..last (0 and
    // CSCFG_MAP_LINES - 1 after a boot or a reset): their states are forgotten and a refresh stops.
    extern void CallbacksAccyMap_config_changed(uint8_t first, uint8_t last);

    // Core 0. A report this station sent, for its own consumers (the header comment). except_line
    // is the line that sent it, -1 for none.
    extern void CallbacksAccyMap_own_report(event_id_t event_id, int16_t except_line);

    // ---- The screen (Core 0) ----

    // In use: its kind is not Unused. Usable: in use, and its number is in range for its kind.
    extern bool CallbacksAccyMap_in_use(uint8_t line);
    extern bool CallbacksAccyMap_usable(uint8_t line);

    // The wire's address of a usable line: a basic output 0..2047 (number - 1), or the packet address.
    extern uint16_t CallbacksAccyMap_wire(const config_map_line_t *line);

    // ACCY_MAP_UNKNOWN / _A / _B.
    extern uint8_t CallbacksAccyMap_state(uint8_t line);

    // Changes whenever a line, a state, the refresh or the learning does: a page redraws on it.
    extern uint32_t CallbacksAccyMap_generation(void);

    // The station's own command: value B (thrown, aspect B) or A.
    extern accy_screen_result_t CallbacksAccyMap_command(uint8_t line, bool b);

    // Starts sending every known state again; false (nothing started) with the main track off.
    extern bool CallbacksAccyMap_refresh(void);
    extern bool CallbacksAccyMap_refreshing(void);

    // Learn: start waiting for the next report, stop waiting, whether it is waiting, and the event
    // taken (true once, then it is handed over).
    extern void CallbacksAccyMap_learn_start(void);
    extern void CallbacksAccyMap_learn_stop(void);
    extern bool CallbacksAccyMap_learning(void);
    extern bool CallbacksAccyMap_learned(event_id_t *event_id);

    // An event ID as config memory holds it: 8 bytes, big-endian; all zeros = none.
    extern event_id_t CallbacksAccyMap_event(const uint8_t be[8]);
    extern void CallbacksAccyMap_put_event(uint8_t be[8], event_id_t event_id);

    // ---- The console (Core 1) ----

    // `accy map`: the lines in use, their events and states (reads RAM only).
    extern void CallbacksAccyMap_print_lines(void);

    // `accy map <line> a|b` (line 0..63): carried out by CallbacksAccyMap_run() on Core 0.
    extern void CallbacksAccyMap_request_command(uint8_t line, bool b);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_ACCY_MAP__ */
