/*
 * callbacks_power.cpp -- LCC track power <-> OpenDccCLib main track power
 * bridge. See callbacks_power.h for the overall shape and, in particular, for
 * why the DCC side of this runs on Core 1 rather than being called from the
 * LCC callback, and for how a short circuit trip goes through the same path.
 */

#include "callbacks_power.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#include "Arduino.h"

#include "../openlcb/openlcb_application.h"
#include "../openlcb/openlcb_defines.h"    // EVENT_ID_EMERGENCY_OFF / _CLEAR_EMERGENCY_OFF, RUNSTATE_RUN

#include "../rp2350_dcc_driver.h"
#include "callbacks_watchdog.h"
#include "callbacks_boosters.h"            // CallbacksBoosters_any_on() (Phase 16)

#define EVENT_INDEX_NOT_REGISTERED  0xFFFF   // OpenLcbApplication_register_*_eventid's "array full" return

// Both start false: the main track is OFF at boot (the user, 2026-10-02) until JMRI's power
// button, the display's [Layout Power] or [Track Power], or any node's Clear Emergency Off switches
// it on. setup1() (the .ino) no longer powers it; Core 0 announces Emergency Off once the node
// has logged in, so JMRI's power indicator shows OFF (_boot_announce). After a watchdog reset setup1() also calls
// CallbacksPower_hold_off_after_watchdog(), which adds its hold and its own announcement. If
// boot behavior is ever changed again, change these two together with setup1(), not separately
// -- _applied_on is Core 1's belief about what the hardware is doing, and the apply step only
// acts on a difference.
static volatile bool _requested_on = false;  // written by Core 0 (LCC callbacks) only
static volatile bool _applied_on   = false;  // written by Core 1 (apply step) only

// Short circuit path (Phase 5).
//   _power_on_events   Core 0 counts every Clear Emergency Off it consumes (JMRI's power button
//                      switched on). Core 1 compares it with what it has seen: a change while
//                      the latch is set is "the layout asks for power again".
//   _fault_off         Core 1's latch: the protection cut the main track and it stays cut. While
//                      it is set the requested state is not applied -- see callbacks_power.h.
//   _announce_ring     what Core 1 wants Core 0 to send: ANNOUNCE_OFF (a trip: Emergency Off) or
//                      ANNOUNCE_ON (a retry restored power: Clear Emergency Off). Core 1 writes
//                      the head, Core 0 the tail, as in callbacks_presence's ring.
static volatile uint8_t _power_on_events = 0;
static uint8_t _power_on_events_seen = 0;
static volatile bool _fault_off = false;

// Why the hold is set: a short circuit trip, a watchdog reset (the station booted with the track
// off), or a firmware upgrade in progress (Phase 9). Only the messages and the console's status
// depend on it; the rule for lifting it is the same.
#define HOLD_BY_SHORT_CIRCUIT     0
#define HOLD_BY_WATCHDOG          1
#define HOLD_BY_FIRMWARE_UPGRADE  2
static volatile uint8_t _hold_reason = HOLD_BY_SHORT_CIRCUIT;

// Firmware upgrade (Phase 9) request/seen pairs -- same shape as _power_on_events above, one
// counter per direction since a request here is Core 0 asking Core 1 to do something, not a
// state value Core 0 can just write (see callbacks_power.h's cross-core design note).
static volatile uint8_t _fw_upgrade_off_requests = 0;
static uint8_t _fw_upgrade_off_requests_seen = 0;
static volatile uint8_t _fw_upgrade_restore_requests = 0;
static uint8_t _fw_upgrade_restore_requests_seen = 0;

// Phase 16. The trip's scope (Core 0 writes, Core 1 reads at a trip); whether the hold in effect was
// announced on LCC (Core 1's); [Reset] on the Boosters page, request/seen as above; when the track was
// last switched on (Core 1 writes).
static volatile bool _trip_takes_layout = false;
static bool _trip_announced = false;
static volatile uint8_t _district_reset_requests = 0;
static uint8_t _district_reset_requests_seen = 0;
static volatile uint32_t _applied_on_ms = 0;

#define ANNOUNCE_OFF        1
#define ANNOUNCE_ON         2
#define ANNOUNCE_RING_SIZE  8      // a power of two; a trip and a retry are seconds apart at the very least

static volatile uint8_t _announce_ring[ANNOUNCE_RING_SIZE];

// The touch button's announcement (Core 0 only, so not in the ring above, whose writer is Core 1):
// -1 none, 0 Emergency Off, 1 Clear Emergency Off. Sent by CallbacksPower_run(), retried until the
// library takes it; a second press before then replaces it, so the latest state is what goes out.
static int8_t _touch_announce = -1;

// The Emergency Off that says "off" at boot (Core 0 only): set by CallbacksPower_initialize() on a
// normal boot, sent by CallbacksPower_run() once the node has logged in.
static bool _boot_announce = false;

// The layout's power as JMRI sees it, and who set it last (2026-11-25, callbacks_power.h): Core 0 only,
// written with the four events' published status (_publish_state()). Off at boot, which the login's
// Emergency Off (or a watchdog hold's) then says on the bus.
static bool _layout_on = false;
static layout_power_why_t _layout_why = LAYOUT_POWER_AT_START;

// This track was requested off by this district's own Off, not by the layout (the Status page's reason
// line, the console's `prot`). Core 0 writes, anyone reads.
static volatile bool _off_by_district = false;

// A planned reboot is under way (CallbacksPower_layout_off_for_reboot(); Core 0 only): from its
// Emergency Off on, nothing more is sent or taken on the four events.
static bool _rebooting = false;

// The layout's state said to a client that joined the hub (CallbacksPower_hub_client_connected(); Core 0
// only): when it connected (0: none waiting), and how many of the two reports have gone.
#define CLIENT_REPORT_FIRST_MS   3000UL
#define CLIENT_REPORT_SECOND_MS 15000UL
static uint32_t _client_at_ms = 0;
static uint8_t _client_reports = 0;
static volatile uint8_t _announce_head = 0;
static volatile uint8_t _announce_tail = 0;
static volatile uint32_t _announce_dropped = 0;

// Core 0 only from here down.
static openlcb_node_t *_node = NULL;
static uint16_t _consumer_index_off = EVENT_INDEX_NOT_REGISTERED;
static uint16_t _consumer_index_on  = EVENT_INDEX_NOT_REGISTERED;
static uint16_t _producer_index_off = EVENT_INDEX_NOT_REGISTERED;
static uint16_t _producer_index_on  = EVENT_INDEX_NOT_REGISTERED;

// Status convention for the pair: each event is SET while the state it
// announces is the current one. EMERGENCY_OFF therefore reads SET while power
// is off; CLEAR_EMERGENCY_OFF reads SET while power is on. Identify Consumers/
// Producers replies are built from these fields by the library, so this is
// what a node such as JMRI sees when it asks what state the layout is in --
// and so the layout's state the Status page shows (_layout_on) is set here too,
// by every caller: a consumed event, an announcement sent, [Layout Power].
static event_status_enum _status_of_off_event(bool power_on) {

    return power_on ? EVENT_STATUS_CLEAR : EVENT_STATUS_SET;
}

static event_status_enum _status_of_on_event(bool power_on) {

    return power_on ? EVENT_STATUS_SET : EVENT_STATUS_CLEAR;
}

static void _publish_state(bool power_on, layout_power_why_t why) {

    _layout_on = power_on;
    _layout_why = why;

    if (!_node) {
        return;
    }

    if (_consumer_index_off != EVENT_INDEX_NOT_REGISTERED) {
        _node->consumers.list[_consumer_index_off].status = _status_of_off_event(power_on);
    }
    if (_consumer_index_on != EVENT_INDEX_NOT_REGISTERED) {
        _node->consumers.list[_consumer_index_on].status = _status_of_on_event(power_on);
    }
    if (_producer_index_off != EVENT_INDEX_NOT_REGISTERED) {
        _node->producers.list[_producer_index_off].status = _status_of_off_event(power_on);
    }
    if (_producer_index_on != EVENT_INDEX_NOT_REGISTERED) {
        _node->producers.list[_producer_index_on].status = _status_of_on_event(power_on);
    }
}

// =============================================================================
// Core 0 -- LCC side
// =============================================================================

void CallbacksPower_initialize(openlcb_node_t *command_station_node) {

    _node = command_station_node;

    if (!_node) {
        Console.println(F("CallbacksPower_initialize: no node -- LCC track power control NOT active"));
        return;
    }

    // The track is off at boot (see _applied_on above), so the initial status is "power off".
    // After a watchdog reset the hold announces it (CallbacksPower_hold_off_after_watchdog());
    // otherwise say so here, once the node has logged in.
    bool power_on = false;
    _boot_announce = !CallbacksWatchdog_boot_hold_off();

    _producer_index_off = OpenLcbApplication_register_producer_eventid(_node, EVENT_ID_EMERGENCY_OFF,       _status_of_off_event(power_on));
    _producer_index_on  = OpenLcbApplication_register_producer_eventid(_node, EVENT_ID_CLEAR_EMERGENCY_OFF, _status_of_on_event(power_on));
    _consumer_index_off = OpenLcbApplication_register_consumer_eventid(_node, EVENT_ID_EMERGENCY_OFF,       _status_of_off_event(power_on));
    _consumer_index_on  = OpenLcbApplication_register_consumer_eventid(_node, EVENT_ID_CLEAR_EMERGENCY_OFF, _status_of_on_event(power_on));

    if (_producer_index_off == EVENT_INDEX_NOT_REGISTERED || _producer_index_on == EVENT_INDEX_NOT_REGISTERED
            || _consumer_index_off == EVENT_INDEX_NOT_REGISTERED || _consumer_index_on == EVENT_INDEX_NOT_REGISTERED) {
        Console.println(F("CallbacksPower_initialize: event registration FAILED (list full?) -- LCC track power control incomplete"));
    }
}

// Shared by the real consumed-PCER handler below and CallbacksPower_layout_toggle() (Phase 7, then
// [Layout Power]): updates the requested state and its published status, the layout's. Only the ON
// case bumps _power_on_events -- see CallbacksPower_apply_requested_state() for why that count (not
// the state itself) is what tells Core 1 "this is a NEW request", not just a repeat.
static void _set_requested_state(bool on, layout_power_why_t why) {

    _requested_on = on;
    _off_by_district = false;
    _publish_state(on, why);

    if (on) {

        // After the requested state, so that a Core 1 that sees the count change also sees
        // the state it goes with (see CallbacksPower_apply_requested_state).
        __sync_synchronize();
        _power_on_events = (uint8_t)(_power_on_events + 1u);
    }
}

void CallbacksPower_on_consumed_event_pcer(openlcb_node_t *openlcb_node, uint16_t index, event_id_t *event_id, event_payload_t *payload) {

    (void)index;
    (void)payload;

    // Only the command station's own node registered these events for
    // itself. Train nodes' copies of the same events are intercepted by the
    // library before they reach this callback (openlcb_main_statemachine.c,
    // "Global Emergency event intercept") and end up in
    // CallbacksTrain_on_emergency_entered/_exited instead -- this check is
    // belt and braces against that ever changing, so a future library change
    // can't make this fire once per train node.
    if (openlcb_node != _node || !event_id) {
        return;
    }

    if (_rebooting) {
        return;   // the layout is off for this station's reboot: a Clear Emergency Off now would not last
    }

    if (*event_id == EVENT_ID_EMERGENCY_OFF) {

        Console.println(F("LCC Emergency Off received -> requesting main track power OFF"));
        _set_requested_state(false, LAYOUT_POWER_FROM_LCC);

    } else if (*event_id == EVENT_ID_CLEAR_EMERGENCY_OFF) {

        Console.println(F("LCC Clear Emergency Off received -> requesting main track power ON"));
        _set_requested_state(true, LAYOUT_POWER_FROM_LCC);

    }
}

void CallbacksPower_run(void) {

    // Not before the node has finished logging in: a PCER needs the node's alias.
    if (!_node || _node->state.run_state != RUNSTATE_RUN) {
        return;
    }

    if (_rebooting) {
        return;   // the reboot's Emergency Off is the last word: a queued Clear Emergency Off must not follow it
    }

    while (_announce_tail != _announce_head) {

        __sync_synchronize();   // do not read the slot before having seen the head that published it

        bool power_on = (_announce_ring[_announce_tail] == ANNOUNCE_ON);

        if (!OpenLcbApplication_send_event_pc_report(_node, power_on ? EVENT_ID_CLEAR_EMERGENCY_OFF : EVENT_ID_EMERGENCY_OFF)) {
            return;   // transmit buffer full: leave it queued (order kept) and try again next loop
        }

        // The status the node now reports for the four events, the way a received one sets it, and
        // the layout's state the Status page shows. The requested state (_requested_on) is
        // deliberately left alone -- see callbacks_power.h.
        _publish_state(power_on, _hold_reason == HOLD_BY_WATCHDOG ? LAYOUT_POWER_BY_WATCHDOG
                               : _hold_reason == HOLD_BY_FIRMWARE_UPGRADE ? LAYOUT_POWER_BY_FIRMWARE_UPGRADE
                                                                          : LAYOUT_POWER_BY_SHORT_CIRCUIT);
        _announce_tail = (uint8_t)((_announce_tail + 1u) & (ANNOUNCE_RING_SIZE - 1u));

        // A plain if/else, not the nested ternary this used to be: that shape is exactly how the
        // firmware-upgrade case got missed the first time (both branches silently fell through to
        // the short-circuit wording) -- three reasons is one too many to keep threading through a
        // ternary correctly by eye.
        if (power_on) {

            if (_hold_reason == HOLD_BY_FIRMWARE_UPGRADE) {
                Console.println(F("LCC: Clear Emergency Off sent (power restored after an abandoned firmware upgrade)"));
            } else {
                Console.println(F("LCC: Clear Emergency Off sent (power restored by a retry after a short circuit)"));
            }

        } else {

            if (_hold_reason == HOLD_BY_WATCHDOG) {
                Console.println(F("LCC: Emergency Off sent (main track held off after a watchdog reset)"));
            } else if (_hold_reason == HOLD_BY_FIRMWARE_UPGRADE) {
                Console.println(F("LCC: Emergency Off sent (main track held off for a firmware upgrade)"));
            } else {
                Console.println(F("LCC: Emergency Off sent (main track cut by a short circuit)"));
            }
        }

    }

    // Off at boot: say so once (JMRI's power indicator then shows OFF).
    if (_boot_announce) {

        if (!OpenLcbApplication_send_event_pc_report(_node, EVENT_ID_EMERGENCY_OFF)) {
            return;
        }

        _boot_announce = false;
        _publish_state(false, LAYOUT_POWER_AT_START);   // already so, unless a Clear Emergency Off came first
        Console.println(F("LCC: Emergency Off sent (the layout starts off; JMRI's power button or the display's [Layout Power] turns it on)"));
    }

    // [Layout Power]'s announcement, once the ring is empty (the loop above returns while it is not).
    if (_touch_announce >= 0) {

        if (OpenLcbApplication_send_event_pc_report(_node, _touch_announce ? EVENT_ID_CLEAR_EMERGENCY_OFF : EVENT_ID_EMERGENCY_OFF)) {
            // Published at the press already; again here in case an event from the bus came in between,
            // so the state shown is the one the bus heard last.
            _publish_state(_touch_announce != 0, LAYOUT_POWER_FROM_BUTTON);
            _touch_announce = -1;
        }
    }

    // The layout's state, to a client that joined the hub (callbacks_power.h). After the announcements
    // above, so that it says the state they set.
    if (_client_at_ms && _client_reports < 2) {

        uint32_t due_ms = _client_reports == 0 ? CLIENT_REPORT_FIRST_MS : CLIENT_REPORT_SECOND_MS;

        if (millis() - _client_at_ms >= due_ms
                && OpenLcbApplication_send_event_with_mti(_node, _layout_on ? EVENT_ID_CLEAR_EMERGENCY_OFF : EVENT_ID_EMERGENCY_OFF,
                                                          MTI_PRODUCER_IDENTIFIED_SET)) {

            if (_client_reports == 0) {
                Console.println(_layout_on ? F("LCC: the layout's power said to the hub's new client: on (Producer Identified, Clear Emergency Off)")
                                           : F("LCC: the layout's power said to the hub's new client: off (Producer Identified, Emergency Off)"));
            }
            _client_reports++;
        }
    }
}

void CallbacksPower_hub_client_connected(void) {

    _client_at_ms = millis();
    if (_client_at_ms == 0) {
        _client_at_ms = 1;
    }
    _client_reports = 0;
}

// =============================================================================
// Core 1 -- DCC side
// =============================================================================

// Powers the main track on or off, on this core with its interrupts off for the few
// instructions involved (see callbacks_power.h). MAIN_nSLEEP alone: the DCC stream runs on for the
// LCC cable's repeater, from setup1() for as long as the station runs. Core 1 only.
static void _apply_power(bool on) {

    RP2350DccDriver_lock_shared_resources();

    RP2350DccDriver_main_track_power_set(on);

    RP2350DccDriver_unlock_shared_resources();

    if (on && !_applied_on) {
        _applied_on_ms = millis();
    }

    _applied_on = on;
}

static void _announce_push(uint8_t what) {

    uint8_t head = _announce_head;
    uint8_t next = (uint8_t)((head + 1u) & (ANNOUNCE_RING_SIZE - 1u));

    if (next == _announce_tail) {
        _announce_dropped++;   // Core 0 is not sending (the bus is down?); the state itself is still right
        return;
    }

    _announce_ring[head] = what;
    __sync_synchronize();       // the slot must be visible before the head that publishes it
    _announce_head = next;
}

void CallbacksPower_apply_requested_state(void) {

    // Firmware upgrade (Phase 9) requests, checked first: a fresh OFF request cuts power and
    // holds it regardless of what _requested_on/_fault_off currently are, same as a short circuit
    // trip would. See callbacks_power.h's block comment on why this is a request/apply pair
    // instead of a direct call like CallbacksPower_short_circuit_trip().
    uint8_t fw_off = _fw_upgrade_off_requests;
    if (fw_off != _fw_upgrade_off_requests_seen) {

        _fw_upgrade_off_requests_seen = fw_off;
        _hold_reason = HOLD_BY_FIRMWARE_UPGRADE;
        _fault_off = true;

        if (_applied_on) {
            _apply_power(false);
            Console.println(F("Main track power OFF (firmware upgrade)"));
        }

        _announce_push(ANNOUNCE_OFF);
    }

    uint8_t fw_restore = _fw_upgrade_restore_requests;
    if (fw_restore != _fw_upgrade_restore_requests_seen) {

        _fw_upgrade_restore_requests_seen = fw_restore;

        // Only lifts a hold this same mechanism set -- an aborted upgrade must not clear a
        // short-circuit or watchdog hold that happens to also be in effect.
        if (_fault_off && _hold_reason == HOLD_BY_FIRMWARE_UPGRADE) {

            _fault_off = false;

            if (_requested_on) {
                _apply_power(true);
                Console.println(F("Main track power ON (firmware upgrade aborted)"));
                _announce_push(ANNOUNCE_ON);
            }
        }
    }

    // [Reset] on the Boosters page (Phase 16): lifts a short circuit hold only. The track comes back if it
    // is requested on, and the layout with it if the trip had switched the layout off.
    uint8_t resets = _district_reset_requests;
    if (resets != _district_reset_requests_seen) {

        _district_reset_requests_seen = resets;

        if (_fault_off && _hold_reason == HOLD_BY_SHORT_CIRCUIT) {

            _fault_off = false;
            Console.println(F("Short circuit hold lifted: [Reset] for this district"));

            if (_requested_on && !_applied_on) {
                _apply_power(true);
                Console.println(F("Main track power ON (reset after a short circuit)"));

                if (_trip_announced) {
                    _announce_push(ANNOUNCE_ON);
                }
            }

            _trip_announced = false;

        } else {

            Console.println(F("Reset: this district has no short circuit trip to clear"));

        }
    }

    bool want_on = _requested_on;   // one read; if Core 0 changes it right after, the next call catches it

    uint8_t on_events = _power_on_events;
    bool new_on_request = (on_events != _power_on_events_seen);
    _power_on_events_seen = on_events;

    if (_fault_off) {

        // A firmware-upgrade hold only ever lifts through
        // CallbacksPower_request_restore_after_firmware_upgrade() (above), never through an
        // ordinary Clear Emergency Off -- otherwise JMRI's power button, pressed while an upgrade
        // is in flight, could re-energize the track mid-write.
        if (_hold_reason == HOLD_BY_FIRMWARE_UPGRADE) {

            // A power-on request refused here: say Emergency Off again, so JMRI's power indicator
            // (which shows what JMRI itself sent) goes back to OFF. Bench, 2026-09-26: it stayed
            // ON for the rest of the upgrade.
            if (new_on_request && want_on) {
                _announce_push(ANNOUNCE_OFF);
            }
            return;
        }

        // Cut by the short circuit protection (or the watchdog). "The layout wants power" was true
        // before the trip and stays true, so acting on it now would put the short straight back
        // on. Only a NEW request to switch on -- a Clear Emergency Off consumed since -- lifts
        // the hold.
        if (!(new_on_request && want_on)) {
            return;
        }

        _fault_off = false;
        _trip_announced = false;
        Console.println(_hold_reason == HOLD_BY_WATCHDOG ? F("Watchdog hold lifted: power was asked for again")
                                                        : F("Short circuit hold lifted: power was asked for again"));

    }

    if (want_on == _applied_on) {
        return;
    }

    // Core 1's own interrupts off, so the 58us DCC tick can't interleave with
    // the driver's power state changes below. Taken on THIS core -- see
    // callbacks_power.h for why taking it from Core 0 instead would not protect
    // against that ISR.
    _apply_power(want_on);

    Console.println(want_on ? F("Main track power ON (applied)") : F("Main track power OFF (applied)"));
}

bool CallbacksPower_main_track_is_on(void) {

    return _applied_on;
}

void CallbacksPower_hold_off_after_watchdog(void) {

    // setup1() did not power the main track. Everything a trip does except cutting the power: hold it
    // off until the layout asks for it, and announce the Emergency Off (Core 0 sends it once the node
    // has logged in).
    _applied_on = false;
    _hold_reason = HOLD_BY_WATCHDOG;
    _fault_off = true;

    _announce_push(ANNOUNCE_OFF);
}

bool CallbacksPower_held_by_watchdog(void) {

    return _fault_off && _hold_reason == HOLD_BY_WATCHDOG;
}

void CallbacksPower_short_circuit_trip(void) {

    _hold_reason = HOLD_BY_SHORT_CIRCUIT;
    _fault_off = true;

    if (!_applied_on) {
        _trip_announced = false;
        return;   // already off (the layout switched it off): nothing to cut or to announce
    }

    _apply_power(false);

    // Phase 16: the whole layout only when the CDI's Trip Scope says so (callbacks_power.h).
    _trip_announced = _trip_takes_layout;

    if (_trip_announced) {
        Console.println(F("Main track power OFF (short circuit; the whole layout: Emergency Off)"));
        _announce_push(ANNOUNCE_OFF);
    } else {
        Console.println(F("Main track power OFF (short circuit; this district only, nothing sent on LCC)"));
    }
}

bool CallbacksPower_short_circuit_restore(void) {

    if (!_fault_off) {
        return false;   // the hold was already lifted: the layout asked for power itself
    }

    if (!_requested_on) {
        return false;   // the layout switched power off meanwhile: it stays off, and stays held until asked to come on
    }

    _fault_off = false;
    _apply_power(true);

    Console.println(F("Main track power ON (retry after a short circuit)"));

    if (_trip_announced) {
        _announce_push(ANNOUNCE_ON);   // the trip switched the layout off: switch it on again
    }

    _trip_announced = false;

    return true;
}

bool CallbacksPower_short_circuit_latched(void) {

    return _fault_off;
}

bool CallbacksPower_requested_on(void) {

    return _requested_on;
}

uint32_t CallbacksPower_announcements_dropped(void) {

    return _announce_dropped;
}

// ---- Firmware upgrade (Phase 9) -- Core 0, posts a request only; see the block comment above ---

void CallbacksPower_request_off_for_firmware_upgrade(void) {

    _fw_upgrade_off_requests++;
}

void CallbacksPower_request_restore_after_firmware_upgrade(void) {

    _fw_upgrade_restore_requests++;
}

bool CallbacksPower_held_for_firmware_upgrade(void) {

    return _fault_off && _hold_reason == HOLD_BY_FIRMWARE_UPGRADE;
}

// ---- The layout's power (2026-11-25) -- Core 0 ----------------------------------------------

bool CallbacksPower_layout_is_on(void) {

    return _layout_on;
}

layout_power_why_t CallbacksPower_layout_why(void) {

    return _layout_why;
}

void CallbacksPower_layout_toggle(void) {

    if (!_node || _rebooting) {
        return;
    }

    // The main track is held off for a firmware upgrade: the button cannot switch it on, so do
    // not tell the layout it did (2026-09-26).
    if (CallbacksPower_held_for_firmware_upgrade()) {
        Console.println(F("Touchscreen: main track held off for a firmware upgrade -- [Layout Power] ignored"));
        return;
    }

    // By the layout's state, as JMRI's button toggles by its indicator. A trip that took the layout
    // off published it off, so one touch asks for power ON (the user, 2026-10-30, when this toggled by
    // this track's request and needed two); a trip here for this district alone leaves the layout on.
    bool new_on = !_layout_on;

    Console.println(new_on ? F("Touchscreen: [Layout Power] -> Clear Emergency Off (the whole layout ON)")
                          : F("Touchscreen: [Layout Power] -> Emergency Off (the whole layout OFF)"));

    _set_requested_state(new_on, LAYOUT_POWER_FROM_BUTTON);

    // Tell the layout. Core 1 applies _requested_on whether or not this has gone out; the send is
    // retried by CallbacksPower_run() until the library takes it (2026-09-26: it used to be one try,
    // and a refused send left JMRI's power indicator wrong).
    _touch_announce = new_on ? 1 : 0;
}

// ---- A planned reboot (2026-11-26) -- Core 0; see callbacks_power.h -------------------------

bool CallbacksPower_layout_off_for_reboot(void) {

    if (!_node) {
        return true;
    }

    if (!_rebooting) {
        _rebooting = true;
        _set_requested_state(false, LAYOUT_POWER_FOR_REBOOT);   // this track off too: Core 1 applies it
        _touch_announce = -1;                                    // a [Layout Power] press not yet sent: this replaces it
    }

    if (_node->state.run_state != RUNSTATE_RUN) {
        return true;   // not logged in: no one on LCC to tell
    }

    if (!OpenLcbApplication_send_event_pc_report(_node, EVENT_ID_EMERGENCY_OFF)) {
        return false;  // the library cannot take it now: the next pass tries again
    }

    Console.println(F("LCC: Emergency Off sent (this station reboots: the layout goes off first)"));
    return true;
}

void CallbacksPower_district_toggle(void) {

    // By what [Track Power] shows: the track as Core 1 has applied it.
    if (_applied_on) {
        CallbacksPower_district_off();
    } else {
        CallbacksPower_district_on();
    }
}

bool CallbacksPower_off_by_district(void) {

    return _off_by_district && !_requested_on;
}

// ---- Phase 16: the trip's scope, this district's own controls ------------------------------

void CallbacksPower_set_trip_takes_layout(bool layout) {

    _trip_takes_layout = layout;
}

// Core 0. As a consumed Clear Emergency Off, without publishing or announcing anything: the request
// counts as new, so Core 1 lifts a short circuit or watchdog hold. A firmware-upgrade hold stays, and
// the request is refused then (2026-11-25): Core 1 answers a new power-on request during an upgrade
// with an Emergency Off to the layout, meant for JMRI's button, which this is not.
void CallbacksPower_district_on(void) {

    if (CallbacksPower_held_for_firmware_upgrade()) {
        Console.println(F("This district: main track held off for a firmware upgrade -- On ignored"));
        return;
    }

    Console.println(F("This district: requesting main track power ON (nothing sent on LCC)"));
    _requested_on = true;
    _off_by_district = false;
    __sync_synchronize();   // the state before the count, as _set_requested_state()
    _power_on_events = (uint8_t)(_power_on_events + 1u);
}

void CallbacksPower_district_off(void) {

    Console.println(F("This district: requesting main track power OFF (nothing sent on LCC)"));
    _off_by_district = true;
    _requested_on = false;
}

void CallbacksPower_district_reset(void) {

    _district_reset_requests = (uint8_t)(_district_reset_requests + 1u);
}

bool CallbacksPower_any_district_on(void) {

    return _applied_on || CallbacksBoosters_any_on();
}

bool CallbacksPower_main_on_since(uint32_t *since_ms) {

    if (!_applied_on) {
        return false;
    }

    *since_ms = _applied_on_ms;
    return true;
}
