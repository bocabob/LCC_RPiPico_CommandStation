/*
 * callbacks_presence.h -- RailCom locomotive presence -> LCC DCC Detection
 * Protocol events, for LCC_RPiPico_CommandStation (Phase 4 step 4a, 2026-09-20).
 * The decision, the protocol and the reasoning are in railcom_lcc_reporting.md.
 *
 * What it does: when the RailCom decoder reconstructs a decoder's address from
 * a Channel 1 ADR1+ADR2 pair, this module remembers "that address is on the
 * track". The first time it is confirmed it produces an ENTRY event; when it has
 * not been heard for a while it produces an EXIT event. Both are PCERs whose
 * Event ID is
 *
 *   <this node's 6-byte ID> . <2-bit status | 14-bit DCC address>
 *
 * (OpenLCB DCC Detector Working Note: status 00 exit, 01 facing West, 10 facing
 * East, 11 orientation unknown; address 0x38xx short, 0x39xx consist, otherwise
 * long). JMRI consumes them with an ordinary Reporter whose system name is the
 * base event `<node ID>.00.00` -- for this node MR05.01.01.01.94.01.00.00 with
 * JMRI's default LCC prefix. (Since 2026-11-27 the six bytes are the CDI's
 * Detector Event ID's, by default the node ID with 0A for its first byte.)
 *
 * Identify Producers and Identify Events (2026-12-07): this module answers for the
 * whole 16-bit tail itself, by the rules openlcb/documents PR 196 adds to the
 * Working Note (the .cpp has them): Valid or Invalid by what the PCERs sent say is
 * in the block, and for <detector>.00.00 a Producer Identified Valid for every loco
 * in it, then the 64k range. So a JMRI that starts after the station can learn
 * what is present by asking. The range is announced at login and to every Identify
 * Events; the library is not given it (it would answer Unknown alongside).
 *
 * Orientation: only int_v2 can tell West from East (2026-11-13, not tried yet: no
 * int_v2 exists). Its detector brings out RC_DIR, which says which way a reply's
 * current ran through R4 (RP2350DccDriver_railcom_last_cutout_dir()). An entry
 * event carries the orientation last read before it; a different one read twice
 * in a row while present is announced in its turn (a reversing section, or a loco
 * turned round). Which current direction is West is PRESENCE_ORIENTATION_* in the
 * .cpp, to be set on the bench. Every other board's detector combines the two
 * polarities before the firmware, so there it is always "unknown".
 *
 * What it can and cannot see -- read before trusting it:
 *  - Only RailCom-equipped decoders, and only ones that answer. A loco without
 *    RailCom is invisible, and "no event" never proves "no loco".
 *  - It is one global detector on the main track output, so it says "on the
 *    track this board drives", not "in block N".
 *  - A decoder DOES answer packets addressed to OTHER locos (settled on the
 *    bench 2026-09-20 with loco 3 on the track and only address 5 commanded), so
 *    an un-commanded loco is seen too; the `presence` console command still
 *    counts sightings heard after a packet for a different address. One decoder
 *    type has been tried. The decoder pairs its two address halves per COMMANDED
 *    address, which has only been tried with one address commanded: with several
 *    commanded at once the halves may land under different addresses and never
 *    pair (railcom_lcc_reporting.md, "Bench results").
 *  - Several RailCom locos answering in the same cutout corrupt each other: every
 *    decoder sends its address in Channel 1 after a packet for any loco, and with
 *    two on the track neither decodes (bench 2026-11-02; S-9.3.2 says as much). So
 *    a reply in Channel 2 also counts as a sighting (2026-11-02): only the
 *    addressed decoder may answer there, so the packet it followed names the loco,
 *    however many others are on the track. That sees only locos the station is
 *    sending packets for, the remembered locomotives from boot and any a throttle
 *    has commanded, and only decoders with Channel 2 enabled (CV28). Any other loco
 *    still needs to be alone on the track to show.
 *  - JMRI only learns about a loco on the NEXT change: nothing is re-announced
 *    when JMRI (re)starts -- unless the Status page's [RailCom] button is tapped
 *    (2026-10-05): it sends an entry event again for every address present. Or
 *    unless a consumer asks Identify Producers for <detector>.00.00 (2026-12-07,
 *    above); whether JMRI's Reporter does is not known.
 *  - There is no RailCom "who is there?" query a command station can send: the
 *    decoders answer by themselves in the cutout after every packet, so the
 *    station already hears every RailCom loco all the time (one at a time; see
 *    above). RCN-218 (DCC-A) adds a logon, but OpenDccCLib does not have it and
 *    few decoders do.
 *
 * Cross-core design: RailCom decode runs on Core 1, the LCC stack on Core 0, and
 * the LCC library must not be called from Core 1. Core 1 pushes events into a
 * single-producer/single-consumer ring; Core 0 drains it from loop() and sends
 * the PCERs. Same discipline as callbacks_power.*, in the other direction.
 *
 * Not vendored/protected; this is CommandStation's own application code.
 */

#ifndef __CALLBACKS_PRESENCE__
#define __CALLBACKS_PRESENCE__

#include <stdbool.h>
#include <stdint.h>

#include "../railcom_datagram_decoder.h"   // defines DCC_COMPILE_RAILCOM and railcom_address_kind_t
#include "../openlcb/openlcb_types.h"
#include "../drivers/canbus/can_types.h"   // can_msg_t

#if defined(DCC_COMPILE_RAILCOM)

// How long an address may go unheard before its exit event: default, and the range the
// setter below clamps to. Public because the CDI's "RailCom Presence Timeout" element
// has the same three numbers (config_mem_layout.h) and config_mem_helper.cpp
// static_asserts they agree.
// 5 s since 2026-11-01: the library refreshes a stopped loco's slot only every 0.4-0.8 s and a
// sighting takes two packets (ADR1, then ADR2), so 2 s dropped and found a stopped loco over and over.
#define PRESENCE_EXIT_TIMEOUT_DEFAULT_MS  5000
#define PRESENCE_EXIT_TIMEOUT_MIN_MS      200
#define PRESENCE_EXIT_TIMEOUT_MAX_MS      60000

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    // Core 0. Call once after OpenLcbConfig_create_node() for the command
    // station's own node and before the first OpenLcbConfig_run(), so the event
    // range is announced with the rest of the node's identity at login.
    extern void CallbacksPresence_initialize(openlcb_node_t *command_station_node);

    // Core 0. Call every loop() iteration; sends any queued entry/exit events, and the
    // answers to what CallbacksPresence_on_can_rx() took.
    extern void CallbacksPresence_run(void);

    // Core 0 (callbacks_can.cpp's on_rx: every frame from the bus and from the hub's links).
    // Takes Identify Producers for the detector's range and Identify Events (global, or
    // addressed to the station node) to answer from CallbacksPresence_run() (2026-12-07).
    extern void CallbacksPresence_on_can_rx(const can_msg_t *can_msg);

    // Core 1. Register with RailcomDatagramDecoder_set_address_callback().
    extern void CallbacksPresence_on_address_confirmed(uint16_t address, railcom_address_kind_t kind, uint16_t commanded_address);

    // Core 1. A decoder answered in Channel 2; packet and count are the packet that cutout followed
    // (RP2350DccDriver_railcom_last_cutout_packet()). The loco it was for counts as sighted.
    extern void CallbacksPresence_on_channel2_reply(const uint8_t *packet, uint8_t count);

    // Core 1. Call every loop1() iteration; ages out addresses not heard lately.
    extern void CallbacksPresence_tick(void);

    // Core 1 (serial console). Prints what is tracked and the counters.
    extern void CallbacksPresence_print_status(void);

    // Sets how long an address may go unheard before an exit event is produced.
    // Clamped to 200 ms - 60 s. Returns the value used. Called from Core 1's serial
    // console (`pexit`, a temporary override) and from Core 0 by config_mem_helper.cpp
    // (the CDI setting, at boot and whenever it is written): the value is one aligned
    // 32-bit word that Core 1's tracker only reads, so either core may store it.
    extern uint32_t CallbacksPresence_set_exit_timeout_ms(uint32_t timeout_ms);

    // Core 0 (read-only, no locking -- Core 1 only ever replaces a whole table slot with a
    // newer one of its own, never leaves one half-written, so a torn read here is at worst one
    // tick stale). For the status display (StatusDisplay.h, Phase 7): the most recently seen
    // still-present address, if any. Returns false (raw14_out untouched) if nothing is present.
    extern bool CallbacksPresence_most_recent(uint16_t *raw14_out);

    // ---- For the Status page (2026-10-05) ---------------------------------------------------------
    // What the tracker has decided, the same as the entry and exit events it queues for LCC: the
    // view a JMRI Reporter has, like JMRI's "Current Report" and "Last Report". Read from Core 0
    // without locking, as CallbacksPresence_most_recent(): at worst one tick stale.

    typedef struct {

        uint16_t raw14;          // the DCC Detection address field (callbacks_presence.cpp's _raw14_for())
        bool present;            // no exit event since its entry event
        uint32_t entered_ms;     // millis() at its entry event
        uint32_t left_ms;        // millis() at its exit event, when !present

    } presence_event_view_t;

    // The addresses present now, newest entry first: up to max of them into out; returns how many
    // are present.
    extern uint8_t CallbacksPresence_present(presence_event_view_t *out, uint8_t max);

    // The address of the last entry or exit event. False if there has been none since boot.
    extern bool CallbacksPresence_last(presence_event_view_t *out);

    // Either core (the Status page's [RailCom] button): Core 1's tracker sends an entry event again
    // for every address present now, so a JMRI that started after the station learns them, and
    // prints the `presence` report. Returns at once; the tracker does it on its next tick.
    extern void CallbacksPresence_request_reannounce(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* DCC_COMPILE_RAILCOM */

#endif /* __CALLBACKS_PRESENCE__ */
