/*
 * callbacks_power.h -- LCC track power <-> OpenDccCLib main track power bridge
 * for LCC_RPiPico_CommandStation (Phase 4, 2026-09-20).
 *
 * A JMRI "Power On/Off" button, and any other LCC node acting as a layout
 * power controller, does not address the command station directly -- it
 * produces one of two well-known events (openlcb_defines.h, matches the LCC
 * Event Identifiers standard):
 *
 *   EVENT_ID_EMERGENCY_OFF        01.00.00.00.00.00.FF.FF   power OFF
 *   EVENT_ID_CLEAR_EMERGENCY_OFF  01.00.00.00.00.00.FF.FE   power ON
 *
 * (Seen in real JMRI traffic 2026-09-19: PCERs with exactly these two IDs,
 * alternating, while the power button was toggled. Which ID means which comes
 * from openlcb_defines.h and the LCC standard, not from the traffic -- the log
 * shows the IDs, not which press sent which.)
 *
 * Until this module existed nothing in the firmware acted on them for the
 * track itself. Train nodes already consume both (the library registers that
 * for every train node, see openlcb_application_train.c) and turn them into
 * per-loco e-stops via CallbacksTrain_on_emergency_entered -- so a locomotive
 * would be told to stop -- but the main track stayed energized, which is
 * exactly what "power on/off does not seem to work" was.
 *
 * What this module does, for the command station's own (non-train) node:
 *   - registers it as BOTH a consumer and a producer of the two events, so it
 *     answers Identify Consumers/Producers (JMRI sends both at startup, seen in
 *     the same log) with the real current state instead of not answering;
 *   - on a consumed PCER, records the requested state for Core 1 to apply;
 *   - keeps the four registered events' status in step with that state
 *     (event pair convention: EMERGENCY_OFF is SET while power is off, CLEAR
 *     while on; CLEAR_EMERGENCY_OFF is the mirror image).
 *
 * Main track only. The service (programming) track is deliberately left alone:
 * it is not part of layout operation and is powered/idled by the serial
 * service-mode console, not by layout-wide power events.
 *
 * On and off switch MAIN_nSLEEP alone (2026-11-02). The DCC stream runs from
 * setup1() for as long as the station runs, whatever this track is doing,
 * because the LCC cable's repeater follows the same two pins: if the stream
 * stopped with this track, a booster's edge watchdog would cut the booster
 * (work_plan.md Phase 16). So the library's main-track power_off(), which stops
 * the bit encoder and the shared timer, is never called.
 *
 * Cross-core design (why this is a mailbox and not a direct call): the LCC
 * callback runs on Core 0, but RP2350DccDriver_main_track_power_set() changes
 * state the 58us DCC ISR on Core 1 reads every tick without taking any lock.
 * RP2350DccDriver_lock_shared_resources() called from Core 0 disables Core 0's
 * interrupts and takes a spinlock the ISR never takes, so it gives no
 * protection against that ISR. Running the transition on Core 1 itself, from
 * loop1(), with Core 1's own interrupts off for the few instructions involved
 * (the same lock, taken on the right core), does.
 * Core 0 therefore only ever writes _requested_on; Core 1 only ever writes
 * _applied_on and calls into the DCC library. A single volatile bool needs no
 * further synchronization: it is the only datum handed across, latest request
 * wins.
 *
 * A LOCAL power change (Phase 5, 2026-09-21): the command station cutting its own power
 * on a short circuit (callbacks_protect.h). It goes through the same Core 1 apply step,
 * with two additions:
 *   - A HOLD (a latch, Core 1's). While it is set, the requested state ("the layout wants
 *     power on") is not applied. Without it apply_requested_state() would see "wanted on,
 *     applied off" on its very next call and switch the short straight back on. The hold
 *     lifts when the layout asks for power again -- a Clear Emergency Off consumed after the
 *     trip, i.e. JMRI's power button switched back on -- or when the protection's retry
 *     restores power itself. Core 0 counts the Clear Emergency Off events for exactly this.
 *   - An ANNOUNCEMENT. Core 1 cannot send LCC messages, so a trip and a restore are queued
 *     in a small ring (Core 1 writes, Core 0 reads, as in callbacks_presence) and
 *     CallbacksPower_run() on Core 0 sends Emergency Off / Clear Emergency Off from this
 *     node. The library's send path delivers a node's own PCER to its train nodes (they
 *     enter and leave emergency stop, exactly as for JMRI's power button) and skips the
 *     sender itself -- so this node's REQUESTED state is untouched by its own announcement,
 *     which is what lets a retry tell "the layout still wants power" from "the layout
 *     switched power off while we waited".
 *
 * A WATCHDOG RESET (Phase 5c, callbacks_watchdog.h) goes through the same hold: the chip reset already
 * dropped the drivers to sleep, so at the next boot setup1() does not power the main track and calls
 * CallbacksPower_hold_off_after_watchdog(), which sets the hold and queues the Emergency Off announcement
 * like a trip does (Core 0 also registers the four events with the "power off" status in that case, so
 * the node does not announce "on" at login). The hold lifts when the layout asks for power again.
 *
 * A FIRMWARE UPGRADE (Phase 9, callbacks_firmware.h) also goes through the same hold, but the
 * trigger is an LCC Freeze/Unfreeze datagram, handled on Core 0 like the ordinary Emergency Off
 * path -- unlike the short circuit and watchdog cases above, which are already running on Core 1
 * when they act. CallbacksPower_request_off_for_firmware_upgrade() therefore only posts a
 * request, the same shape _requested_on already uses, for CallbacksPower_apply_requested_state()
 * to pick up on Core 1; there is no direct call in either direction. A successful upgrade ends in
 * a reboot, so nothing needs to lift the hold; an ABORTED one calls
 * CallbacksPower_request_restore_after_firmware_upgrade() to do what a short-circuit retry does.
 *
 * THE TRIP'S SCOPE (Phase 16, 2026-11-13; the user's rule of 2026-10-10). Boosters follow the layout's
 * Emergency Off (LCC_RPiPico_Common's BOOSTER_STATION_PROTOCOL.md §3), so a trip here that announced
 * one would switch every district off for a short in this one. The CDI's Trip Scope decides
 * (CallbacksPower_set_trip_takes_layout()): this district only, the default, cuts the track and
 * announces nothing (JMRI's power indicator stays ON, and train nodes are not put in emergency stop);
 * the whole layout announces Emergency Off as every trip did before, and a retry, or [Reset] on the
 * Boosters page, announces Clear Emergency Off again.
 *
 * THIS DISTRICT'S OWN CONTROLS (Phase 16): the Boosters page lists this station's main track first,
 * with [On], [Off] and [Reset] as each booster has. They act on this track alone and announce nothing:
 *   - On sets the requested state on and counts as a new request, so it lifts a short circuit or
 *     watchdog hold, as a booster's `.B0.01` clears its trip (not a firmware-upgrade hold: refused);
 *   - Off sets it off;
 *   - Reset lifts a short circuit hold only; the track comes back if it is requested on.
 * The Status page's [Track Power] is this district's too since 2026-11-25 (CallbacksPower_district_toggle());
 * before, it was the layout's. The Throttle page's power circle stays the layout's, as [Layout Power].
 *
 * THE LAYOUT'S STATE (2026-11-25, the user: a [Layout Power] button on the Status page, in step with
 * JMRI's power button both ways). The layout is on or off as JMRI sees it: the last Emergency Off or
 * Clear Emergency Off on the bus. Core 0 keeps it (CallbacksPower_layout_is_on()) from
 *   - every one this node consumes: JMRI's button, a booster whose trip takes the whole layout;
 *   - every one this node sends, since it never hears its own: the Emergency Off at login, after a
 *     watchdog reset, for a firmware upgrade and on a trip with Trip Scope the whole layout, the Clear
 *     Emergency Off of a retry or [Reset] after such a trip, and [Layout Power] itself.
 * It is the same state the four registered events publish, so an Identify Producer for Clear Emergency
 * Off (a booster asking at its login, BOOSTER_STATION_PROTOCOL.md §3, or JMRI at its start) is answered
 * with it. This track follows the layout as a booster does: an Emergency Off or Clear Emergency Off, from
 * anywhere, sets its requested state; this district's own controls change the track alone, and the layout
 * stays as it is.
 *
 * Not vendored/protected; this is CommandStation's own application code.
 */

#ifndef __CALLBACKS_POWER__
#define __CALLBACKS_POWER__

#include <stdbool.h>
#include <stdint.h>

#include "../openlcb/openlcb_types.h"

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    // Core 0. Call once, right after OpenLcbConfig_create_node() for the
    // command station's own node and before the first OpenLcbConfig_run(), so
    // the events are in place before the node's login sequence announces them.
    extern void CallbacksPower_initialize(openlcb_node_t *command_station_node);

    // Core 0. Wire to openlcb_config_t's on_consumed_event_pcer.
    extern void CallbacksPower_on_consumed_event_pcer(openlcb_node_t *openlcb_node, uint16_t index, event_id_t *event_id, event_payload_t *payload);

    // Core 1. Call every loop1() iteration; cheap when nothing changed.
    extern void CallbacksPower_apply_requested_state(void);

    // Core 1. True while the main track is powered, as far as Core 1 has applied
    // it. LCC CV access to a train (POM) needs the main track: with it off no
    // packet reaches this track and no decoder can answer (added 2026-09-20, see
    // callbacks_dcc_cv.h).
    extern bool CallbacksPower_main_track_is_on(void);

    // ---- Short circuit (Phase 5) -- see the block comment above -------------------------------

    // Core 0. Call every loop() iteration: sends the Emergency Off / Clear Emergency Off events
    // Core 1 queued for a trip or a retry. Cheap when nothing is queued.
    extern void CallbacksPower_run(void);

    // Core 1, from the protection. Cuts the main track NOW (interrupts off on this core for the
    // change, like any apply), sets the hold, and queues an Emergency Off announcement.
    extern void CallbacksPower_short_circuit_trip(void);

    // Core 1, from the protection's retry. Lifts the hold and powers the main track on, queueing a
    // Clear Emergency Off announcement -- unless the layout has asked for power OFF in the meantime
    // (an Emergency Off consumed since), in which case nothing is done and it returns false.
    // Also false if the hold was already lifted (the layout asked for power itself).
    extern bool CallbacksPower_short_circuit_restore(void);

    // Core 1. True from a trip (or from a boot after a watchdog reset) until the hold is lifted.
    extern bool CallbacksPower_short_circuit_latched(void);

    // Core 1, in setup1() INSTEAD of powering the main track, when the previous reset was the
    // watchdog (callbacks_watchdog.h): records that the track is off, sets the hold and queues the
    // Emergency Off announcement, as a trip does.
    extern void CallbacksPower_hold_off_after_watchdog(void);

    // Core 1 (console status). True while the hold that is set is the watchdog's, not a trip's.
    extern bool CallbacksPower_held_by_watchdog(void);

    // Core 1 (console status). What the layout is asking for, whether or not it is applied.
    extern bool CallbacksPower_requested_on(void);

    // Announcements that did not fit the ring (Core 0 not sending for a long time). Status only.
    extern uint32_t CallbacksPower_announcements_dropped(void);

    // ---- Firmware upgrade (Phase 9) -- see the block comment above ----------------------------

    // Core 0, from the firmware-upgrade Freeze handler (callbacks_firmware.h). Requests the main
    // track be cut and held off for the duration of the upgrade -- posts a request only; Core 1's
    // CallbacksPower_apply_requested_state() applies it (see the cross-core design note above).
    extern void CallbacksPower_request_off_for_firmware_upgrade(void);

    // Core 0, from the firmware-upgrade Unfreeze handler, ABORTED upgrades only (a successful one
    // reboots instead of resuming). Lifts the hold requested above -- posts a request only, same
    // as the line above.
    extern void CallbacksPower_request_restore_after_firmware_upgrade(void);

    // Core 1 (console status). True while the hold in effect is the firmware-upgrade one.
    extern bool CallbacksPower_held_for_firmware_upgrade(void);

    // ---- The layout's power (2026-11-25) -- see THE LAYOUT'S STATE above ---------------------

    // Why the layout's power is what it is: who sent the last Emergency Off / Clear Emergency Off.
    typedef enum {

        LAYOUT_POWER_FROM_LCC = 0,          // another node: JMRI's power button, a booster's trip
        LAYOUT_POWER_FROM_BUTTON,           // [Layout Power] on this station's screen (or a browser's)
        LAYOUT_POWER_AT_START,              // the Emergency Off this station sends at login
        LAYOUT_POWER_BY_SHORT_CIRCUIT,      // this station's trip (Trip Scope the whole layout), its retry or [Reset]
        LAYOUT_POWER_BY_WATCHDOG,           // this station booted after a watchdog reset
        LAYOUT_POWER_BY_FIRMWARE_UPGRADE,   // this station's firmware upgrade, or its abandonment
        LAYOUT_POWER_FOR_REBOOT             // this station's planned reboot (CallbacksPower_layout_off_for_reboot())

    } layout_power_why_t;

    // Core 0. The layout's power as JMRI sees it, and who set it last.
    extern bool CallbacksPower_layout_is_on(void);
    extern layout_power_why_t CallbacksPower_layout_why(void);

    // Core 0, from [Layout Power] (the Status page) and the Throttle page's power circle. Exactly a JMRI
    // power-button press: toggles the
    // layout's state, sends the matching Emergency Off / Clear Emergency Off (retried by
    // CallbacksPower_run() until the library takes it), and sets this track's request through the same
    // path a consumed one takes, since the station never hears its own. Refused while a firmware upgrade
    // holds the track off. Was CallbacksPower_touch_toggle() (Phase 7), which toggled by this track's
    // request rather than by the layout's state.
    extern void CallbacksPower_layout_toggle(void);

    // Core 0, from config_mem_helper's reboot (the console's and the web page's `reboot`, JMRI's reboot
    // request, a factory reset, a new node ID): the layout off before a reboot this station has planned
    // (the user, 2026-11-26). It works as [Layout Power] off does: this track requested off (the station
    // never hears its own event), and Emergency Off sent. So every booster that follows the layout goes
    // off at once, and JMRI's power indicator shows it. Until then the boosters learned of a reboot only
    // when the stream stopped (their edge watchdogs), and JMRI only at the next login. An unplanned reboot
    // (the watchdog, the reset button, the power) still works that way. A firmware upgrade has already
    // sent its own at Freeze. From the first call on, nothing more is sent or taken on the four events,
    // so nothing puts the layout on again before the reboot. True once the Emergency Off is taken by the
    // library, or when there is no one to tell (not logged in); false: call again on the next pass.
    extern bool CallbacksPower_layout_off_for_reboot(void);

    // Core 0, from the hub (callbacks_hub.cpp) when a WiFi client connects: most often JMRI again, after this
    // station's reboot dropped it (2026-11-26). JMRI's power button keeps the state it last saw and asks
    // nothing when it reconnects (JMRI's OlcbPowerManager, read 2026-11-26). Its indicator stayed green with
    // the layout off, and a press made before its LCC link was back went nowhere but turned it green. So the
    // layout's state is said: Producer Identified Valid for the current state's event (Emergency Off while
    // off, Clear Emergency Off while on), 3 s after the connection and again at 15 s. JMRI reads it as the
    // state, and switches nothing. It goes on CAN too, where it is only information.
    extern void CallbacksPower_hub_client_connected(void);

    // Core 0, from [Track Power] (the Status page): this district alone, nothing sent on LCC. On when the track shows off (CallbacksPower_district_on(), which lifts a
    // short circuit or watchdog hold), off when it shows on.
    extern void CallbacksPower_district_toggle(void);

    // Any core. True while this track is requested off by this district's own Off, not by the layout.
    extern bool CallbacksPower_off_by_district(void);

    // ---- Phase 16: the trip's scope, this district's own controls -------------------------

    // Core 0 (config_mem_helper, at boot and after a CDI write): true when a trip here switches off the
    // whole layout (sends Emergency Off), false for this district only. Read by Core 1 at a trip.
    extern void CallbacksPower_set_trip_takes_layout(bool layout);

    // Core 0 (the Boosters page, the console's `booster 0 on|off|reset`, [Track Power]): this district
    // alone, nothing announced. Applied by Core 1, as everything here is. On is refused while a firmware
    // upgrade holds the track off.
    extern void CallbacksPower_district_on(void);
    extern void CallbacksPower_district_off(void);
    extern void CallbacksPower_district_reset(void);

    // Any core. True while this main track is on or a booster that is reporting is on: DCC reaches some
    // track, so accessory commands and POM are worth sending (callbacks_boosters.h).
    extern bool CallbacksPower_any_district_on(void);

    // Any core. While the main track is on: true, and when it was last switched on (millis()).
    extern bool CallbacksPower_main_on_since(uint32_t *since_ms);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_POWER__ */
