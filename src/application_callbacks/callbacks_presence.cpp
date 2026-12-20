/*
 * callbacks_presence.cpp -- RailCom presence -> LCC DCC Detection Protocol
 * events. See callbacks_presence.h for what it does, what it cannot see, and the
 * cross-core design.
 */

#include "callbacks_presence.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#if defined(DCC_COMPILE_RAILCOM)

#include "Arduino.h"
#include <string.h>                                    // memset

#include "../../openlcb_user_config.h"                 // OPENLCB_COMPILE_DCC_DETECTOR -- before the library headers
#include "../openlcb/openlcb_application.h"
#include "../openlcb/openlcb_application_dcc_detector.h"
#include "../openlcb/openlcb_defines.h"                // RUNSTATE_RUN
#include "callbacks_power.h"                           // CallbacksPower_main_track_is_on(): the report
#include "../rp2350_dcc_driver.h"                      // RP2350DccDriver_railcom_last_cutout_dir(): int_v2's RC_DIR
#include "../config/config_mem_helper.h"               // ConfigMemHelper_detector_id(): the CDI's RailCom Detector
#include "../../BoardSettings.h"                       // RAILCOM_DIR_PIN: whether this board can tell West from East

#if !defined(OPENLCB_COMPILE_DCC_DETECTOR)
#error "callbacks_presence needs OPENLCB_COMPILE_DCC_DETECTOR turned on in openlcb_user_config.h"
#endif

#define PRESENCE_MAX_TRACKED              8       // addresses tracked at once
#define PRESENCE_RING_SIZE                16      // queued events, Core 1 -> Core 0
#define PRESENCE_CONFIRMATIONS            2       // sightings needed before an entry event...
#define PRESENCE_CONFIRM_WINDOW_MS        1000    // ...and how close together they must be
#define PRESENCE_STALE_ENTRY_MS           5000    // a never-confirmed or long-gone address is forgotten
#define PRESENCE_TICK_MS                  50

// int_v2's RC_DIR (2026-11-13): which DCC Detection orientation each current direction through R4
// reports. Which way a loco faces for a given direction depends on which rail the layout wires to
// J1 pin 2 (KOUT). The rule for now (the user, 2026-12-19): KOUT on the rail to your right as you look
// West. Set to it on int_v2's bench, 2026-12-19 (`int_v2_bringup.md` B6 check 7): a loco facing West
// sends its reply's current from KOUT to KIN, so the two were swapped from their first guess. A CDI
// selection is planned in their place (`work_plan.md`, "RailCom Detector: which way is West").
#define PRESENCE_ORIENTATION_KIN_TO_KOUT  dcc_detector_occupied_reverse    // 10, facing East
#define PRESENCE_ORIENTATION_KOUT_TO_KIN  dcc_detector_occupied_forward    // 01, facing West
// PRESENCE_EXIT_TIMEOUT_{DEFAULT,MIN,MAX}_MS are in callbacks_presence.h.

typedef struct {

    uint16_t raw14;          // DCC Detection address field (short 0x38xx, consist 0x39xx, else long); 0 = free slot
    uint8_t  sightings;      // consecutive sightings inside the confirmation window (before it is present)
    bool     present;
    uint32_t entered_ms;     // when it became present (its entry event)
    uint32_t last_seen_ms;
    uint32_t seen_total;     // times its address was reconstructed, or it answered in Channel 2
    uint32_t seen_other;     // ...of which the reply followed a packet addressed to a DIFFERENT address
    uint8_t  orientation;    // dcc_detector_direction_enum: the last known (unknown until RC_DIR reads one)
    uint8_t  turn_votes;     // sightings in a row, once present, that read the other orientation

} presence_entry_t;

typedef struct {

    uint16_t raw14;
    uint8_t  status;         // dcc_detector_direction_enum: 0 = exit, otherwise the orientation

} presence_event_t;

// ---- Core 1 state (tracker) ------------------------------------------------
static presence_entry_t _table[PRESENCE_MAX_TRACKED] = {};
static uint32_t _exit_timeout_ms = PRESENCE_EXIT_TIMEOUT_DEFAULT_MS;
static uint32_t _rejected = 0;       // confirmed address outside the valid range for its kind
static uint32_t _table_full = 0;     // address ignored because all slots were in use
static presence_event_view_t _last = {};   // the last entry or exit (CallbacksPresence_last())

// ---- Core 1 -> Core 0 ring (single producer, single consumer) ---------------
static presence_event_t _ring[PRESENCE_RING_SIZE];
static volatile uint8_t  _ring_head = 0;       // written by Core 1 only
static volatile uint8_t  _ring_tail = 0;       // written by Core 0 only
static volatile uint32_t _ring_dropped = 0;    // Core 1: ring full, event lost
static volatile uint32_t _events_sent = 0;     // Core 0

// ---- Core 0 state ----------------------------------------------------------
static openlcb_node_t *_node = NULL;
static uint64_t _detector_id = 0;      // the events' upper six bytes: the CDI's Detector Event ID, read at boot (2026-11-27)

// ---- Core 0: the detector's answers (2026-12-07) ----------------------------
// The DCC Detector Working Note as openlcb/documents PR 196 adds to it (Balazs Racz; approved by Bob
// Jacobsen 2026-09-29, not merged yet). An Identify Producers for an event in the detector's range is
// answered from what the detector has announced:
//   - entry, orientation unknown (11): Valid if and only if the loco is in the block;
//   - exit (00): Valid if and only if it is not;
//   - entry West (01) / East (10): Valid if and only if it is in the block facing that way, and
//     Unknown from a detector that cannot tell West from East (every board here but int_v2);
//   - the event ending .00.00 (exit, long address 0): first a Producer Identified Valid for the entry
//     event of every loco in the block, then the answer for .00.00 itself (Valid: address 0 is never
//     in it), then a Producer Range Identified for the whole 64k range.
// The track-is-empty events (address 0x3800) are not produced here: Unknown. "In the block" means what
// the PCERs this node has sent say (_announced), so the answers agree with the events a consumer saw.
// The library is not given the range (until 2026-12-07 it was, as two ranges of 32768): it answers
// every Identify Producers in a registered range with Unknown, and it would answer next to these. So
// this module also announces the range itself, once per login and to every Identify Events.
#if defined(RAILCOM_DIR_PIN)
#define PRESENCE_DETECTS_ORIENTATION  1
#else
#define PRESENCE_DETECTS_ORIENTATION  0
#endif
#define PRESENCE_REQUEST_RING_SIZE    8

typedef struct {

    uint16_t raw14;          // 0 = free slot
    uint8_t  status;         // the orientation its last entry event carried

} presence_announced_t;

typedef struct {

    bool     identify_events;   // Identify Events, global or addressed to this node: the range alone
    uint16_t suffix;            // Identify Producers: the queried event's last two bytes

} presence_request_t;

// CallbacksPresence_on_can_rx() and CallbacksPresence_run() are both called from Core 0's loop()
// (the CAN driver is polled there, and the hub feeds its links' frames through the same path), so
// none of this needs a lock.
static presence_announced_t _announced[PRESENCE_MAX_TRACKED] = {};
static presence_request_t _requests[PRESENCE_REQUEST_RING_SIZE];
static uint8_t _request_head = 0;
static uint8_t _request_tail = 0;
static bool _range_announced = false;       // since this login
static uint8_t _listing_step = 0;           // .00.00's answer: 0 the locos, 1 .00.00 itself, 2 the range
static uint8_t _listing_index = 0;          // the next _announced slot to list
static uint32_t _identify_answered = 0;     // Identify Producers answered...
static uint32_t _identify_listings = 0;     // ...of which for .00.00, the locos listed
static uint32_t _identify_events_answered = 0;
static uint32_t _requests_lost = 0;         // the request queue was full

// Either core -> Core 1.
static volatile bool _reannounce_requested = false;

// -----------------------------------------------------------------------------
// Helpers
// -----------------------------------------------------------------------------

static void _print_dotted_hex(uint64_t value, int byte_count) {

    for (int i = byte_count - 1; i >= 0; i--) {
        uint8_t b = (uint8_t)(value >> (i * 8));
        if (b < 0x10) {
            Console.print('0');
        }
        Console.print(b, HEX);
        if (i > 0) {
            Console.print('.');
        }
    }
}

// While the detector's events share the node's own range (set so in the CDI): what to set (2026-11-27).
static void _print_shared_range_warning(void) {

    Console.println(F("  *** the detector's events share this node's own event range, where JMRI's Reporter reads every"));
    Console.println(F("  *** event as a locomotive. Set the CDI's RailCom Detector > Detector Event ID to an ID of its own"));
    Console.println(F("  *** with .00.00 after it (the default: the node ID with 0A for its first byte), then reboot"));
    Console.println(F("  *** (the boosters' int_v1_bringup.md C7)"));
}

// Where the detector's ID came from, for the boot's line and `presence` (2026-11-28). _node is set.
static const __FlashStringHelper *_detector_id_source(void) {

    if (_detector_id == (uint64_t)_node->id) {
        return F(" (this node's ID)");
    }
    if (_detector_id == ConfigMemHelper_detector_default_id(_node->id)) {
        return F(" (the CDI's Detector Event ID: its default, the node ID with 0A for its first byte)");
    }
    return F(" (the CDI's Detector Event ID)");
}

static void _print_address(uint16_t raw14) {

    uint8_t high = (uint8_t)(raw14 >> 8);

    if (high == DCC_DETECTOR_SHORT_ADDRESS_PREFIX) {
        Console.print(raw14 & 0xFF);
        Console.print('S');
    } else if (high == DCC_DETECTOR_CONSIST_ADDRESS_PREFIX) {
        Console.print(raw14 & 0xFF);
        Console.print('C');
    } else {
        Console.print(raw14);
        Console.print('L');
    }
}

// The DCC Detection address field for a decoder address the RailCom decoder
// reported, or 0 if the address is not valid for its kind. Short/consist 1-127;
// long 1-10239 (0x27FF -- a long address's first byte is 0xC0-0xE7). Address 0
// is refused in every kind: as a short address it IS the "track is empty"
// value.
static uint16_t _raw14_for(uint16_t address, railcom_address_kind_t kind) {

    switch (kind) {

        case RAILCOM_ADDRESS_SHORT:
            if (address >= 1 && address <= 127) {
                return OpenLcbApplicationDccDetector_make_short_address((uint8_t)address);
            }
            break;

        case RAILCOM_ADDRESS_CONSIST:
            if (address >= 1 && address <= 127) {
                return OpenLcbApplicationDccDetector_make_consist_address((uint8_t)address);
            }
            break;

        case RAILCOM_ADDRESS_LONG:
            if (address >= 1 && address <= 10239) {
                return address;
            }
            break;
    }

    return 0;
}

// Orientation of the decoder behind a sighting, as the 2-bit status field, from the window it was heard
// in. Only int_v2 can tell (2026-11-13): its detector brings out RC_DIR, which says which way the reply's
// current ran through R4 (RP2350DccDriver_railcom_last_cutout_dir()). Every other board's detector
// combines the two polarities before the firmware sees them (int_v1 and alt v2 through the ISO6720,
// v1C through its opto), so there it is always unknown, which the Working Note allows for a detector
// that cannot tell. A window that read mixed (two decoders, or a stray edge) is unknown too.
static uint8_t _orientation_of_sighting(dcc_railcom_channel_enum channel) {

    switch (RP2350DccDriver_railcom_last_cutout_dir(channel)) {

        case RC_DIR_KIN_TO_KOUT:
            return (uint8_t)PRESENCE_ORIENTATION_KIN_TO_KOUT;

        case RC_DIR_KOUT_TO_KIN:
            return (uint8_t)PRESENCE_ORIENTATION_KOUT_TO_KIN;

        default:
            return (uint8_t)dcc_detector_occupied_unknown;
    }
}

static const __FlashStringHelper *_orientation_text(uint8_t orientation) {

    switch (orientation) {

        case dcc_detector_occupied_forward:
            return F("facing West");

        case dcc_detector_occupied_reverse:
            return F("facing East");

        default:
            return F("orientation unknown");
    }
}

static presence_entry_t *_find_or_allocate(uint16_t raw14) {

    presence_entry_t *free_slot = NULL;

    for (uint8_t i = 0; i < PRESENCE_MAX_TRACKED; i++) {
        if (_table[i].raw14 == raw14) {
            return &_table[i];
        }
        if (_table[i].raw14 == 0 && free_slot == NULL) {
            free_slot = &_table[i];
        }
    }

    if (free_slot) {
        memset(free_slot, 0, sizeof(*free_slot));
        free_slot->raw14 = raw14;
        free_slot->orientation = (uint8_t)dcc_detector_occupied_unknown;
    }

    return free_slot;   // NULL when the table is full
}

// Core 1. If the ring is full the event is dropped and counted -- that only
// happens if Core 0 has not been draining it (node not logged in for a long
// time), by which point the events would be stale anyway.
static void _push_event(uint16_t raw14, uint8_t status) {

    uint8_t head = _ring_head;
    uint8_t next = (uint8_t)((head + 1) % PRESENCE_RING_SIZE);

    if (next == _ring_tail) {
        _ring_dropped++;
        return;
    }

    _ring[head].raw14 = raw14;
    _ring[head].status = status;

    __sync_synchronize();   // the slot's contents must be visible before the index that publishes it
    _ring_head = next;
}

// Core 0.
static bool _ring_peek(presence_event_t *out) {

    uint8_t tail = _ring_tail;

    if (tail == _ring_head) {
        return false;
    }

    __sync_synchronize();   // do not read the slot before having seen the index that published it
    *out = _ring[tail];

    return true;
}

// Core 0.
static void _ring_pop(void) {

    __sync_synchronize();   // finish reading the slot before handing it back to the producer
    _ring_tail = (uint8_t)((_ring_tail + 1) % PRESENCE_RING_SIZE);
}

// -----------------------------------------------------------------------------
// Core 1 -- tracker
// -----------------------------------------------------------------------------

// One sighting of a decoder, with the orientation its window read (unknown if it could not tell).
static void _sighting(uint16_t address, railcom_address_kind_t kind, uint16_t commanded_address, uint8_t orientation) {

    uint16_t raw14 = _raw14_for(address, kind);

    if (raw14 == 0) {
        _rejected++;
        return;
    }

    presence_entry_t *entry = _find_or_allocate(raw14);

    if (!entry) {
        _table_full++;
        return;
    }

    uint32_t now = millis();

    entry->seen_total++;
    if (commanded_address != address) {
        entry->seen_other++;
    }

    if (!entry->present) {

        // A single reconstructed address could be a corrupted read; require it
        // twice, close together, before announcing anything.
        if (entry->sightings == 0 || (now - entry->last_seen_ms) > PRESENCE_CONFIRM_WINDOW_MS) {
            entry->sightings = 1;
        } else if (entry->sightings < 255) {
            entry->sightings++;
        }

        // The orientation it enters with is the latest one read before then.
        if (orientation != dcc_detector_occupied_unknown) {
            entry->orientation = orientation;
        }

        if (entry->sightings >= PRESENCE_CONFIRMATIONS) {
            entry->present = true;
            entry->entered_ms = now;
            entry->turn_votes = 0;
            _push_event(raw14, entry->orientation);

            _last.raw14 = raw14;
            _last.present = true;
            _last.entered_ms = now;
            _last.left_ms = 0;
        }

    } else if (orientation != dcc_detector_occupied_unknown) {

        // Present: a known orientation that differs from the one announced is announced in its turn, once
        // it has been read PRESENCE_CONFIRMATIONS times in a row. That is the first reading after an entry
        // announced as unknown, or a loco through a reversing section (whose polarity the reverser flips
        // against this one detector), or one lifted and put back the other way round.
        if (orientation == entry->orientation) {
            entry->turn_votes = 0;
        } else if (++entry->turn_votes >= PRESENCE_CONFIRMATIONS || entry->orientation == dcc_detector_occupied_unknown) {
            entry->orientation = orientation;
            entry->turn_votes = 0;
            _push_event(raw14, orientation);
        }
    }

    entry->last_seen_ms = now;
}

void CallbacksPresence_on_address_confirmed(uint16_t address, railcom_address_kind_t kind, uint16_t commanded_address) {

    // The RailCom decoder paired the address halves of Channel 1: that window's reading.
    _sighting(address, kind, commanded_address, _orientation_of_sighting(DCC_RAILCOM_CH1));
}

void CallbacksPresence_on_channel2_reply(const uint8_t *packet, uint8_t count) {

    uint8_t orientation = _orientation_of_sighting(DCC_RAILCOM_CH2);

    if (count >= 1 && packet[0] >= 1 && packet[0] <= 127) {

        _sighting(packet[0], RAILCOM_ADDRESS_SHORT, packet[0], orientation);

    } else if (count >= 2 && packet[0] >= 0xC0 && packet[0] <= 0xE7) {

        uint16_t address = (uint16_t)(((packet[0] & 0x3F) << 8) | packet[1]);

        _sighting(address, RAILCOM_ADDRESS_LONG, address, orientation);
    }
}

void CallbacksPresence_request_reannounce(void) {

    _reannounce_requested = true;
}

void CallbacksPresence_tick(void) {

    static uint32_t last_tick_ms = 0;

    uint32_t now = millis();

    if ((now - last_tick_ms) < PRESENCE_TICK_MS) {
        return;
    }

    last_tick_ms = now;

    if (_reannounce_requested) {

        _reannounce_requested = false;
        uint8_t sent = 0;

        for (uint8_t i = 0; i < PRESENCE_MAX_TRACKED; i++) {
            if (_table[i].raw14 != 0 && _table[i].present) {
                _push_event(_table[i].raw14, _table[i].orientation);
                sent++;
            }
        }

        Console.print(F("RailCom: "));
        Console.print(sent);
        Console.println(F(" present address(es) announced to LCC again"));
        CallbacksPresence_print_status();
    }

    for (uint8_t i = 0; i < PRESENCE_MAX_TRACKED; i++) {

        presence_entry_t *entry = &_table[i];

        if (entry->raw14 == 0) {
            continue;
        }

        uint32_t quiet_ms = now - entry->last_seen_ms;

        if (entry->present) {

            if (quiet_ms > _exit_timeout_ms) {
                entry->present = false;
                entry->sightings = 0;
                _push_event(entry->raw14, DCC_DETECTOR_UNOCCUPIED);

                _last.raw14 = entry->raw14;
                _last.present = false;
                _last.entered_ms = entry->entered_ms;
                _last.left_ms = now;
            }

        } else if (quiet_ms > PRESENCE_STALE_ENTRY_MS) {

            entry->raw14 = 0;   // never confirmed, or long gone: free the slot

        }
    }
}

uint32_t CallbacksPresence_set_exit_timeout_ms(uint32_t timeout_ms) {

    if (timeout_ms < PRESENCE_EXIT_TIMEOUT_MIN_MS) {
        timeout_ms = PRESENCE_EXIT_TIMEOUT_MIN_MS;
    } else if (timeout_ms > PRESENCE_EXIT_TIMEOUT_MAX_MS) {
        timeout_ms = PRESENCE_EXIT_TIMEOUT_MAX_MS;
    }

    _exit_timeout_ms = timeout_ms;

    return timeout_ms;
}

void CallbacksPresence_print_status(void) {

    uint32_t now = millis();
    bool any = false;

    Console.print(F("Presence: detector "));
    if (_node) {
        _print_dotted_hex(_detector_id, 6);
        Console.print(_detector_id_source());
    } else {
        Console.print(F("(LCC node not set up)"));
    }
    Console.print(F(", exit after "));
    Console.print(_exit_timeout_ms);
    Console.print(F(" ms, "));
    Console.print(PRESENCE_CONFIRMATIONS);
    Console.println(F(" sightings to enter"));
    if (_node && _detector_id == (uint64_t)_node->id) {
        _print_shared_range_warning();
    }

    // With the main track off no decoder answers, so "nothing tracked" would mislead (2026-10-29).
    bool track_on = CallbacksPower_main_track_is_on();
    if (!track_on) {
        Console.println(F("  main track OFF: RailCom cannot hear decoders on an unpowered track"));
    }

    for (uint8_t i = 0; i < PRESENCE_MAX_TRACKED; i++) {

        const presence_entry_t *entry = &_table[i];

        if (entry->raw14 == 0) {
            continue;
        }

        any = true;
        Console.print(F("  "));
        _print_address(entry->raw14);
        Console.print(entry->present ? F("  PRESENT") : F("  not present"));
        Console.print(F(", "));
        Console.print(_orientation_text(entry->orientation));
        Console.print(F(", last heard "));
        Console.print(now - entry->last_seen_ms);
        Console.print(F(" ms ago, heard "));
        Console.print(entry->seen_total);
        Console.print(F("x, "));
        Console.print(entry->seen_other);
        Console.println(F(" of them after a packet for a different address"));
    }

    if (!any) {
        Console.println(track_on ? F("  nothing tracked (no RailCom address confirmed lately)")
                                 : F("  nothing tracked (the main track is off)"));
    }

    uint8_t head = _ring_head;
    uint8_t tail = _ring_tail;

    Console.print(F("  events sent "));
    Console.print(_events_sent);
    Console.print(F(", waiting for LCC "));
    Console.print((uint8_t)((head + PRESENCE_RING_SIZE - tail) % PRESENCE_RING_SIZE));
    Console.print(F(", lost (queue full) "));
    Console.print(_ring_dropped);
    Console.print(F(", addresses rejected as invalid "));
    Console.print(_rejected);
    Console.print(F(", ignored (table full) "));
    Console.println(_table_full);

    // The PR 196 answers (2026-12-07). Core 0's counters, read here without a lock: only printed.
    Console.print(F("  LCC asked: Identify Producers answered "));
    Console.print(_identify_answered);
    Console.print(F(" (.00.00 lists the locos: "));
    Console.print(_identify_listings);
    Console.print(F("x), Identify Events answered "));
    Console.print(_identify_events_answered);
    Console.print(F(", lost (queue full) "));
    Console.println(_requests_lost);
#if !PRESENCE_DETECTS_ORIENTATION
    Console.println(F("  (this board cannot tell West from East: those events are answered Unknown)"));
#endif
}

// -----------------------------------------------------------------------------
// Core 0 -- LCC side
// -----------------------------------------------------------------------------

void CallbacksPresence_initialize(openlcb_node_t *command_station_node) {

    _node = command_station_node;

    if (!_node) {
        Console.println(F("CallbacksPresence_initialize: no node -- LCC presence events NOT active"));
        return;
    }

    // The detector's ID: the upper six bytes of the CDI's Detector Event ID (2026-11-27; ConfigMemHelper
    // has repaired a value that cannot be one to the default, the node ID with 0x0A for its first byte,
    // since 2026-11-28). Read once, as the library reads the other event IDs: a change takes effect at
    // the next reboot.
    _detector_id = ConfigMemHelper_detector_id();
    if (_detector_id == 0 || _detector_id == 0xFFFFFFFFFFFFULL) {
        _detector_id = ConfigMemHelper_detector_default_id(_node->id);
    }
    Console.print(F("RailCom detector: events under "));
    _print_dotted_hex(_detector_id, 6);
    Console.println(_detector_id_source());
    if (_detector_id == (uint64_t)_node->id) {
        _print_shared_range_warning();
    }

    // The detector's whole 16-bit event tail is ours to produce. Since 2026-12-07 the library is not
    // given it as a range: this module answers for it (CallbacksPresence_run()), as PR 196 asks.
}

// The Producer Range Identified event for the detector's 64k range: the event ID whose low 16 bits
// all differ from bit 16 (the Event Transport standard's range encoding), as the library's
// OpenLcbUtilities_generate_event_range_id() makes one.
static event_id_t _range_event_id(void) {

    event_id_t base = ((event_id_t)_detector_id) << 16;

    return (base & 0x10000ULL) ? base : (base | 0xFFFFULL);
}

static presence_announced_t *_announced_find(uint16_t raw14) {

    for (uint8_t i = 0; i < PRESENCE_MAX_TRACKED; i++) {
        if (_announced[i].raw14 == raw14) {
            return &_announced[i];
        }
    }

    return NULL;
}

// A PCER went out: what the block holds, as a consumer now sees it.
static void _announced_update(uint16_t raw14, uint8_t status) {

    presence_announced_t *slot = _announced_find(raw14);

    if (status == DCC_DETECTOR_UNOCCUPIED) {
        if (slot) {
            slot->raw14 = 0;
        }
        return;
    }

    if (!slot) {
        slot = _announced_find(0);   // a free one; the tracker holds at most as many as there are slots
    }
    if (slot) {
        slot->raw14 = raw14;
        slot->status = status;
    }
}

// The answer to an Identify Producers for <detector>.<suffix>, by PR 196's rules (above).
static uint16_t _identify_mti(uint16_t suffix) {

    uint8_t status = (uint8_t)(suffix >> DCC_DETECTOR_DIRECTION_SHIFT);
    uint16_t raw14 = suffix & DCC_DETECTOR_ADDRESS_MASK;

    if (raw14 == DCC_DETECTOR_TRACK_EMPTY) {
        return MTI_PRODUCER_IDENTIFIED_UNKNOWN;   // the track-is-empty events: not produced here
    }

#if !PRESENCE_DETECTS_ORIENTATION
    if (status == DCC_DETECTOR_OCCUPIED_FORWARD || status == DCC_DETECTOR_OCCUPIED_REVERSE) {
        return MTI_PRODUCER_IDENTIFIED_UNKNOWN;
    }
#endif

    // Address field 0 (long address 0) is never in the block; looking it up would find a free slot.
    const presence_announced_t *slot = raw14 ? _announced_find(raw14) : NULL;
    bool valid;

    switch (status) {

        case DCC_DETECTOR_UNOCCUPIED:
            valid = (slot == NULL);
            break;

        case DCC_DETECTOR_OCCUPIED_UNKNOWN:
            valid = (slot != NULL);
            break;

        default:   // West or East
            valid = (slot != NULL) && (slot->status == status);
            break;
    }

    return valid ? MTI_PRODUCER_IDENTIFIED_SET : MTI_PRODUCER_IDENTIFIED_CLEAR;
}

// Core 0. The request at the head of the queue, as far as the transmit buffer allows. True when it
// has been answered in full.
static bool _answer(const presence_request_t *request) {

    event_id_t base = ((event_id_t)_detector_id) << 16;

    if (request->identify_events) {

        if (!OpenLcbApplication_send_event_with_mti(_node, _range_event_id(), MTI_PRODUCER_RANGE_IDENTIFIED)) {
            return false;
        }
        _identify_events_answered++;
        return true;
    }

    if (request->suffix != 0x0000) {

        if (!OpenLcbApplication_send_event_with_mti(_node, base | request->suffix, _identify_mti(request->suffix))) {
            return false;
        }
        _identify_answered++;
        return true;
    }

    // .00.00: the locos in the block, .00.00's own answer, then the range. The table is read slot by
    // slot as the answers go, not copied first: a PCER sent between two of them (the transmit buffer
    // was full) is then never followed by an answer that contradicts it.
    while (_listing_step == 0) {

        if (_listing_index >= PRESENCE_MAX_TRACKED) {
            _listing_step = 1;
            break;
        }

        const presence_announced_t *slot = &_announced[_listing_index];

        if (slot->raw14 != 0) {
            event_id_t entry = OpenLcbApplicationDccDetector_encode_event_id(_detector_id, (dcc_detector_direction_enum)slot->status, slot->raw14);
            if (!OpenLcbApplication_send_event_with_mti(_node, entry, MTI_PRODUCER_IDENTIFIED_SET)) {
                return false;
            }
        }

        _listing_index++;
    }

    if (_listing_step == 1) {

        if (!OpenLcbApplication_send_event_with_mti(_node, base, _identify_mti(0x0000))) {
            return false;
        }
        _listing_step = 2;
    }

    if (!OpenLcbApplication_send_event_with_mti(_node, _range_event_id(), MTI_PRODUCER_RANGE_IDENTIFIED)) {
        return false;
    }

    _listing_step = 0;
    _listing_index = 0;
    _identify_answered++;
    _identify_listings++;
    return true;
}

void CallbacksPresence_on_can_rx(const can_msg_t *can_msg) {

    if (!_node || _node->state.run_state != RUNSTATE_RUN) {
        return;
    }

    // An OpenLCB message frame (bit 27 set, frame type 1 in bits 24-26): bits 12-23 are its MTI.
    if ((can_msg->identifier & 0x0F000000UL) != 0x09000000UL) {
        return;
    }

    uint16_t mti = (uint16_t)((can_msg->identifier >> 12) & 0x0FFF);
    presence_request_t request = {};

    if (mti == MTI_PRODUCER_IDENTIFY && can_msg->payload_count == 8) {

        uint64_t event_id = 0;
        for (uint8_t b = 0; b < 8; b++) {
            event_id = (event_id << 8) | can_msg->payload[b];
        }
        if ((event_id >> 16) != _detector_id) {
            return;
        }
        request.suffix = (uint16_t)(event_id & 0xFFFF);

    } else if (mti == MTI_EVENTS_IDENTIFY) {

        request.identify_events = true;

    } else if (mti == MTI_EVENTS_IDENTIFY_DEST && can_msg->payload_count >= 2) {

        uint16_t destination = (uint16_t)(((can_msg->payload[0] & 0x0F) << 8) | can_msg->payload[1]);
        if (destination != _node->alias) {
            return;
        }
        request.identify_events = true;

    } else {

        return;
    }

    uint8_t next = (uint8_t)((_request_head + 1) % PRESENCE_REQUEST_RING_SIZE);

    if (next == _request_tail) {
        _requests_lost++;
        return;
    }

    _requests[_request_head] = request;
    _request_head = next;
}

void CallbacksPresence_run(void) {

    // Not before the node has finished logging in: a PCER needs the node's alias,
    // and the Event Transport standard wants the range announced first. A new login
    // (an alias conflict) announces it again; requests from before it are dropped.
    if (!_node || _node->state.run_state != RUNSTATE_RUN) {
        _range_announced = false;
        _request_tail = _request_head;
        _listing_step = 0;
        _listing_index = 0;
        return;
    }

    if (!_range_announced) {
        if (!OpenLcbApplication_send_event_with_mti(_node, _range_event_id(), MTI_PRODUCER_RANGE_IDENTIFIED)) {
            return;
        }
        _range_announced = true;
    }

    presence_event_t event;

    while (_ring_peek(&event)) {

        event_id_t event_id = OpenLcbApplicationDccDetector_encode_event_id(_detector_id, (dcc_detector_direction_enum)event.status, event.raw14);

        if (!OpenLcbApplication_send_event_pc_report(_node, event_id)) {
            return;   // transmit buffer full: leave it queued (order kept) and try again next loop
        }

        _ring_pop();
        _events_sent++;
        _announced_update(event.raw14, event.status);

        Console.print(F("LCC presence: "));
        _print_address(event.raw14);
        Console.print(event.status ? F(" entered  ") : F(" left  "));
        _print_dotted_hex(event_id, 8);
        Console.println();
    }

    while (_request_tail != _request_head) {

        if (!_answer(&_requests[_request_tail])) {
            return;   // transmit buffer full: the rest of this answer next loop
        }
        _request_tail = (uint8_t)((_request_tail + 1) % PRESENCE_REQUEST_RING_SIZE);
    }
}

uint8_t CallbacksPresence_present(presence_event_view_t *out, uint8_t max) {

    presence_event_view_t found[PRESENCE_MAX_TRACKED];
    uint8_t count = 0;

    for (uint8_t i = 0; i < PRESENCE_MAX_TRACKED; i++) {

        presence_entry_t entry = _table[i];   // one copy, then use only it

        if (entry.raw14 == 0 || !entry.present) {
            continue;
        }

        // Insert newest entry first.
        uint8_t at = count;
        while (at > 0 && (int32_t)(entry.entered_ms - found[at - 1].entered_ms) > 0) {
            found[at] = found[at - 1];
            at--;
        }

        found[at].raw14 = entry.raw14;
        found[at].present = true;
        found[at].entered_ms = entry.entered_ms;
        found[at].left_ms = 0;
        count++;
    }

    for (uint8_t n = 0; n < count && n < max; n++) {
        out[n] = found[n];
    }

    return count;
}

bool CallbacksPresence_last(presence_event_view_t *out) {

    presence_event_view_t last = _last;

    if (last.raw14 == 0) {
        return false;
    }

    *out = last;
    return true;
}

bool CallbacksPresence_most_recent(uint16_t *raw14_out) {

    const presence_entry_t *best = NULL;

    for (uint16_t i = 0; i < PRESENCE_MAX_TRACKED; i++) {

        if (!_table[i].present) {
            continue;
        }

        if (!best || _table[i].last_seen_ms - best->last_seen_ms < 0x80000000UL) {
            best = &_table[i];
        }
    }

    if (!best) {
        return false;
    }

    if (raw14_out) {
        *raw14_out = best->raw14;
    }

    return true;
}

#endif /* DCC_COMPILE_RAILCOM */
