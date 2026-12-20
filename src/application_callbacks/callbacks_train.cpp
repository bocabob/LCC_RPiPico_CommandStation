/*
 * callbacks_train.cpp -- LCC Traction Protocol <-> OpenDccCLib scheduler bridge.
 * See callbacks_train.h for the overall shape.
 *
 * Cross-core note: every callback here runs on Core 0 (called from
 * OpenLcbConfig_run() in loop()), but the DCC scheduler belongs to Core 1:
 * DccConfig_run() -> DccScheduler_run() reads and updates its slots with no
 * lock. So nothing here calls the scheduler. Each refresh-slot update is posted
 * to a queue (_queue_refresh) that CallbacksTrain_dcc_run() applies from
 * loop1(), between scheduler runs (2026-09-23; before that the calls were made
 * from Core 0 under RP2350DccDriver_lock_shared_resources(), which Core 1's
 * scheduler run never took -- work_plan.md's "Known gap" item). Creating or
 * configuring an OpenLCB train node (OpenLcbConfig_create_node,
 * OpenLcbApplicationTrain_*) is Core-0-local library state and needs neither.
 *
 * Speed scaling (VERIFIED 2026-09-20; an earlier version of this bridge had it
 * wrong): the OpenLCB Train Control float16 speed is METRES PER SECOND, and the
 * ecosystem's DCC convention is 1 scale mph = 0.44704 m/s = one DCC speed step,
 * so 126 mph = 56.33 m/s = full 128-step throttle. JMRI's OlcbThrottle sends
 * slider * 126 * 0.44704 (OpenLCB_Java's TractionControlRequestMessage.MPH) and
 * OpenMRN's DCC train uses the same. The bench log confirms it: JMRI's Set
 * Speed values 0x4642, 0x4878 and 0x4924 decode to 6.26, 8.94 and 10.28 m/s,
 * exactly 14, 20 and 23 mph. This file first treated the magnitude as directly
 * in speed steps, which ran every loco at 0.447x the speed the throttle asked
 * for (a full slider gave about step 57 of 126). See _dcc_speed_code().
 *
 * Train node ID scheme (VERIFIED 2026-09-20): 06.01.00.00.xx.xx is the block
 * the OpenLCB Unique Identifiers standard reserves for DCC locomotives (JMRI's
 * OlcbThrottle.guessDCCNodeID cites it; OpenMRN calls it
 * TractionDefs::NODE_ID_DCC). A short address goes in the low 16 bits as-is; a
 * long address is ORed with 0xC000 (the top two bits of a DCC long address's
 * first byte). JMRI and OpenMRN agree on both. This file first used 0x8000 for
 * long addresses and decoded with a 0x7FFF mask, which only ever matched for
 * short addresses -- all the bench testing so far: JMRI's ID for long address
 * 1234 is ...C4D2, which that code decoded as address 0x44D2.
 */

#include "callbacks_train.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#include "Arduino.h"

#include "../openlcb/openlcb_application_train.h"
#include "../openlcb/openlcb_config.h"
#include "../openlcb/openlcb_defines.h"    // TRAIN_SEARCH_FLAG_LONG_ADDR -- not
                                            // reachable via openlcb_types.h/
                                            // openlcb_config.h, checked directly
#include "../openlcb/openlcb_float16.h"
#include "../../openlcb_user_config.h"

#include "../dcc/dcc_application_command_station_packet.h"
#include "../dcc/dcc_application_command_station_main_track.h"
#include "../openlcb/openlcb_node.h"   // OpenLcbNode_find_by_node_id -- dup check, see _ensure_node_exists
#include "../openlcb/protocol_train_search_handler.h"   // decoding a search event's address and flags
#include "../config/config_mem_helper.h"   // remembered-locomotive list, "behavior after power returns"
#include "callbacks_throttle.h"              // release-all lets go of the display throttle's locomotive

// =============================================================================
// Core 0 -> Core 1: the refresh-slot queue
// =============================================================================
//
// Every scheduler call must happen on Core 1, where DccConfig_run() -> DccScheduler_run()
// reads and updates the same slots without any lock. So the train callbacks (Core 0) post
// each "set this refresh slot" here, and CallbacksTrain_dcc_run() applies them from loop1(),
// between scheduler runs. One producer (Core 0) and one consumer (Core 1): each side writes
// only its own index, and a barrier orders an entry's fields before the index that publishes
// it -- the same hand-off as callbacks_dcc_cv's request/result slots. FIFO, so a later command
// for the same (address, tag) still wins.
//
// Depth: a global Emergency Stop posts one e-stop per train node at once (32 at most), plus
// whatever function and speed traffic is already queued; loop1() drains it within a pass. A
// release-all also posts one entry per train node.

#define TRAIN_DCC_QUEUE_DEPTH  64   // a power of two

typedef enum {

    TRAIN_DCC_REFRESH,             // put the packet in the refresh cycle (every train callback)
    TRAIN_DCC_STOP_AND_DROP        // release-all: remove every slot of the address, then send the packet once

} train_dcc_action_enum;

typedef struct {

    dcc_packet_t packet;
    uint16_t address;
    dcc_tag_enum tag;
    dcc_priority_enum priority;
    train_dcc_action_enum action;

} train_dcc_command_t;

static train_dcc_command_t _dcc_queue[TRAIN_DCC_QUEUE_DEPTH];
static volatile uint32_t _dcc_queue_head = 0;   // next entry to write: Core 0 only
static volatile uint32_t _dcc_queue_tail = 0;   // next entry to apply: Core 1 only

// Core 0. False if the queue is full (Core 1 has not run for a long time).
static bool _queue_command(const dcc_packet_t *packet, uint16_t address, dcc_tag_enum tag, dcc_priority_enum priority, train_dcc_action_enum action) {

    uint32_t head = _dcc_queue_head;

    if (head - _dcc_queue_tail >= TRAIN_DCC_QUEUE_DEPTH) {

        return false;

    }

    train_dcc_command_t *entry = &_dcc_queue[head % TRAIN_DCC_QUEUE_DEPTH];
    entry->packet = *packet;
    entry->address = address;
    entry->tag = tag;
    entry->priority = priority;
    entry->action = action;

    __sync_synchronize();   // the entry's fields must be visible before the index that publishes it
    _dcc_queue_head = head + 1;

    return true;
}

static bool _queue_refresh(const dcc_packet_t *packet, uint16_t address, dcc_tag_enum tag, dcc_priority_enum priority) {

    return _queue_command(packet, address, tag, priority, TRAIN_DCC_REFRESH);
}

void CallbacksTrain_dcc_run(void) {

    uint32_t tail = _dcc_queue_tail;
    uint32_t head = _dcc_queue_head;

    __sync_synchronize();   // do not read an entry before having seen the index that published it

    while (tail != head) {

        train_dcc_command_t *entry = &_dcc_queue[tail % TRAIN_DCC_QUEUE_DEPTH];
        bool ok;

        if (entry->action == TRAIN_DCC_STOP_AND_DROP) {

            DccApplicationCommandStationMainTrack_remove_from_auto_refresh(entry->address);
            ok = DccApplicationCommandStationMainTrack_send_packet(&entry->packet, entry->address, entry->tag, entry->priority);

        } else {

            ok = DccApplicationCommandStationMainTrack_add_to_auto_refresh(&entry->packet, entry->address, entry->tag, entry->priority);

        }

        if (!ok) {

            Console.print(F("Train DCC command FAILED (no free scheduler slot) for DCC address "));
            Console.println(entry->address);

        }

        tail++;

    }

    __sync_synchronize();   // done with the entries before handing their space back
    _dcc_queue_tail = tail;
}

// See the file header comment for the sources. Also seen in real traffic
// (2026-09-19): JMRI sent MTI_VERIFY_NODE_ID_GLOBAL (CAN ID 0x19490xxx) with
// payload 06:01:00:00:00:03 the moment the user set a throttle to DCC address 3
// -- JMRI does not use Train Search for initial acquisition, it goes straight
// to "does the well-known ID for this DCC address already exist" (see
// CallbacksTrain_ensure_node_for_verify_id below).
#define TRAIN_NODE_ID_PREFIX          0x060100000000ULL
#define TRAIN_NODE_ID_LONG_SELECTOR   0xC000ULL     // ORed into a long address's node ID
#define TRAIN_NODE_ID_ADDRESS_MASK    0x3FFFULL

// Valid DCC addresses (NMRA S-9.2.1): short 1-127; long up to 10239 (0x27FF,
// since a long address's first byte is 0xC0-0xE7).
#define DCC_SHORT_ADDRESS_MAX  127
#define DCC_LONG_ADDRESS_MAX   10239

static dcc_address_type_enum _address_type(openlcb_node_t *openlcb_node) {

    return OpenLcbApplicationTrain_is_long_address(openlcb_node) ? DCC_ADDRESS_LONG : DCC_ADDRESS_SHORT;
}

// The one place the DCC address -> train node ID formula lives, shared by
// Train Search's allocate path and the boot-time nodes below.
// CallbacksTrain_ensure_node_for_verify_id goes the other way (decodes an ID
// back into an address) and has to stay in step with this by hand.
static uint64_t _train_node_id(uint16_t dcc_address, bool is_long) {

    return TRAIN_NODE_ID_PREFIX
         | (is_long ? TRAIN_NODE_ID_LONG_SELECTOR : 0ULL)
         | ((uint64_t)dcc_address & TRAIN_NODE_ID_ADDRESS_MASK);
}

// ---- Max Active Locomotives (Phase 6, 2026-09-22) ------------------------------------------
// A runtime ceiling BELOW the compiled train node pool (USER_DEFINED_TRAIN_NODE_COUNT), set
// from the CDI. Starts at the compiled max so a Core 1 boot lookup before Core 0 has loaded
// the EEPROM (there isn't one today, but callbacks_protect.h shows the same pattern
// elsewhere) sees the most permissive value, not the most restrictive.
//
// _trains_created only ever counts UP: the underlying library has no way to free a train
// node once made (see the file header comment and openlcb_node.c), so "how many nodes exist"
// and "how many have ever been created this boot" are the same number, and there is no count
// to decrement when a throttle releases a locomotive -- its node stays, ready to be reused
// the next time something addresses that DCC address again (_create_train_node's callers
// already check OpenLcbNode_find_by_node_id first for exactly that reuse).
static uint8_t _max_active_locomotives = USER_DEFINED_TRAIN_NODE_COUNT;
static uint8_t _trains_created = 0;

void CallbacksTrain_apply_max_active(uint8_t max_active) {

    _max_active_locomotives = max_active;
}

// Shared by CallbacksTrain_on_search_no_match (Train Search's allocate path)
// and CallbacksTrain_ensure_node_for_verify_id (Verify Node ID Global's
// implicit allocate path, see below) -- one place that knows how to build a
// train node, however the request to create one arrived.
static openlcb_node_t *_create_train_node(uint16_t dcc_address, bool is_long, uint64_t node_id) {

    if (_trains_created >= _max_active_locomotives) {

        Console.print(F("Train node NOT allocated (Max Active Locomotives, "));
        Console.print(_max_active_locomotives);
        Console.print(F(", already reached) for DCC address "));
        Console.println(dcc_address);
        return NULL;

    }

    // Every train node shares ONE parameter set, and it is not the command
    // station node's: that one carries the CDI and the configuration-memory
    // spaces, which a locomotive must not expose (openlcb_user_config.c has the
    // reasons). A per-train SNIP name (e.g. "DCC Loco 3") is a nice-to-have, not
    // a functional gap -- the SNIP user name of a train node reads as empty.
    openlcb_node_t *new_node = OpenLcbConfig_create_node(node_id, &OpenLcbUserConfig_train_node_parameters);

    if (!new_node) {
        Console.print(F("Train node allocate FAILED (node pool full?) for DCC address "));
        Console.println(dcc_address);
        return NULL;
    }

    train_state_t *state = OpenLcbApplicationTrain_setup(new_node);
    if (!state) {
        Console.print(F("Train node allocate FAILED (train pool full) for DCC address "));
        Console.println(dcc_address);
        return NULL;
    }

    _trains_created++;   // counted here, the one point every successful allocation passes through

    OpenLcbApplicationTrain_set_dcc_address(new_node, dcc_address, is_long);
    OpenLcbApplicationTrain_set_speed_steps(new_node, 128);

    Console.print(F("Allocated a new train node for DCC address "));
    Console.print(dcc_address);
    Console.println(is_long ? F(" (long)") : F(" (short)"));

    // Every locomotive that gets a node is remembered, so its node is back after
    // a reboot -- see "Boot-time train nodes" below. (A no-op when the boot code
    // is what is creating it, because it is already listed.)
    ConfigMemHelper_train_remember(dcc_address, is_long);

    return new_node;
}

// =============================================================================
// Train Search Protocol
// =============================================================================

// The DCC address a Train Search event asks for (its digit nibbles) and its flags.
static uint16_t _search_address(event_id_t search_event_id, uint8_t *flags_out) {

    uint8_t digits[6];

    ProtocolTrainSearchHandler_extract_digits(search_event_id, digits);
    *flags_out = ProtocolTrainSearchHandler_extract_flags(search_event_id);

    return ProtocolTrainSearchHandler_digits_to_address(digits);
}

void CallbacksTrain_on_search_matched(openlcb_node_t *openlcb_node, event_id_t search_event_id) {

    (void)openlcb_node;
    uint8_t flags;
    uint16_t search_address = _search_address(search_event_id, &flags);

    Console.print(F("Train search matched existing node for DCC address "));
    Console.println(search_address);
}

// A node created for an allocate search owes the searcher a Producer Identified reply
// (OpenLcbApplicationTrain_send_search_match), but it has no alias until its login completes.
// CallbacksTrain_run() sends each pending reply once its node is running.
#define TRAIN_SEARCH_PENDING_REPLIES  4

typedef struct {

    openlcb_node_t *node;
    event_id_t search_event_id;

} train_search_reply_t;

static train_search_reply_t _search_replies[TRAIN_SEARCH_PENDING_REPLIES];

openlcb_node_t *CallbacksTrain_on_search_no_match_with_allocate(event_id_t search_event_id) {

    uint8_t flags;
    uint16_t search_address = _search_address(search_event_id, &flags);

    // An address over 127 is long whether or not the search forces it: a TCS UWT-100 searching
    // for 143 does not set the flag (bench, 2026-09-27), and a node for "short 143" -- no such DCC
    // address -- drove nothing, while the display's throttle then made a second, long node. Same
    // rule as the library's search matching and the display's keypad.
    bool is_long = ((flags & TRAIN_SEARCH_FLAG_LONG_ADDR) != 0) || (search_address > DCC_SHORT_ADDRESS_MAX);

    if (search_address == 0 || search_address > DCC_LONG_ADDRESS_MAX) {

        Console.print(F("Train search for DCC address "));
        Console.print(search_address);
        Console.println(F(": not a DCC locomotive address -- no node created"));
        return NULL;

    }

    openlcb_node_t *node = _create_train_node(search_address, is_long, _train_node_id(search_address, is_long));

    if (!node) {

        return NULL;

    }

    for (int i = 0; i < TRAIN_SEARCH_PENDING_REPLIES; i++) {

        if (!_search_replies[i].node) {

            _search_replies[i].node = node;
            _search_replies[i].search_event_id = search_event_id;
            return node;

        }

    }

    Console.println(F("Train search: reply queue full -- the new node will not answer this search (the throttle can search again)"));

    return node;
}

static volatile bool _release_all_requested = false;   // CallbacksTrain_request_release_all()
static void _release_all(void);

void CallbacksTrain_run(void) {

    if (_release_all_requested) {
        _release_all_requested = false;
        _release_all();
    }

    for (int i = 0; i < TRAIN_SEARCH_PENDING_REPLIES; i++) {

        train_search_reply_t *reply = &_search_replies[i];

        if (!reply->node || reply->node->state.run_state != RUNSTATE_RUN) {

            continue;

        }

        if (OpenLcbApplicationTrain_send_search_match(reply->node, reply->search_event_id)) {

            reply->node = NULL;   // sent; otherwise the transmit buffer was busy -- try next loop

        }

    }
}

// =============================================================================
// Verify Node ID Global -- see CallbacksCan_on_rx (callbacks_can.cpp), which
// spots an incoming MTI_VERIFY_NODE_ID_GLOBAL frame naming a specific target
// node ID and calls this. Real JMRI traffic (2026-09-19 bench test) showed
// this is how a throttle actually asks "does DCC address 3 have a train
// node yet" in practice -- NOT via a Train Search producer event, which is
// why on_search_no_match alone wasn't enough. If the target ID falls in our
// reserved range and nothing answers for it yet, create it here too, so a
// second Verify Node ID Global (JMRI's own retry, or the user trying again)
// finds a real node with, by then, a logged-in alias -- the existing
// library dispatch for this message already replies correctly once a
// matching node exists (confirmed in the same log: node 0x549 answered a
// broadcast-form Verify Node ID Global correctly on its own).
// =============================================================================

void CallbacksTrain_ensure_node_for_verify_id(uint64_t target_node_id) {

    if ((target_node_id & 0xFFFFFFFF0000ULL) != TRAIN_NODE_ID_PREFIX) {
        return;  // not one of ours
    }

    if (OpenLcbNode_find_by_node_id(target_node_id)) {
        return;  // already exists (created earlier, or a repeat of this same query) -- don't duplicate
    }

    // Same decode rule as OpenMRN's TractionDefs::legacy_address_from_train_node_id:
    // long if the 0xC000 selector is set, or if the address is above 127.
    uint16_t dcc_address = (uint16_t)(target_node_id & TRAIN_NODE_ID_ADDRESS_MASK);
    bool is_long = ((target_node_id & TRAIN_NODE_ID_LONG_SELECTOR) == TRAIN_NODE_ID_LONG_SELECTOR)
                   || dcc_address > DCC_SHORT_ADDRESS_MAX;

    // Only create a node for the CANONICAL ID of a valid address. An ID that
    // decodes to a real address but is not what _train_node_id() would build
    // for it (say 0x8003, or 128 without the long selector) would otherwise
    // give one loco two node IDs; a client that guessed it will find the real
    // node through Train Search instead. This also rejects address 0 and
    // anything out of range.
    if (dcc_address == 0
            || dcc_address > (is_long ? DCC_LONG_ADDRESS_MAX : DCC_SHORT_ADDRESS_MAX)
            || _train_node_id(dcc_address, is_long) != target_node_id) {
        return;
    }

    Console.print(F("Verify Node ID Global named an unassigned train ID -- "));
    _create_train_node(dcc_address, is_long, target_node_id);
}

openlcb_node_t *CallbacksTrain_find_or_create(uint16_t dcc_address, bool is_long) {

    if (dcc_address == 0 || dcc_address > (is_long ? DCC_LONG_ADDRESS_MAX : DCC_SHORT_ADDRESS_MAX)) {
        return NULL;
    }

    uint64_t node_id = _train_node_id(dcc_address, is_long);
    openlcb_node_t *node = OpenLcbNode_find_by_node_id(node_id);

    if (node) {
        return node;
    }

    Console.print(F("Throttle screen asked for it -- "));
    return _create_train_node(dcc_address, is_long, node_id);
}

// =============================================================================
// Boot-time train nodes -- the remembered-locomotive list (step 5, 2026-09-20)
//
// Train nodes exist only in RAM, so a reboot (a reflash, a power loss) deletes
// them -- but JMRI keeps its cached alias -> node mapping for every throttle it
// has open. Such a throttle sends Assign Controller and friends straight to the
// old alias, never a Verify Node ID Global, so nothing re-creates the node and
// control fails silently until the throttle is closed and reopened (or JMRI is
// restarted). Seen 2026-09-20: JMRI addressing loco 3's alias 0x163 on a boot
// that had allocated only 0x549.
//
// Creating the node at boot makes it log in again with the same alias (the
// alias is derived from the node ID), so the open throttle's cached mapping is
// valid again. That needs to know WHICH locomotives to create, and that is the
// list in configuration memory -- the CDI's "Active Locomotives" segment, in the
// I2C EEPROM (not flash: a flash erase stalls both cores, and with them the DCC
// ISR). It replaces the hard-coded interim list (just loco 3) this used to be.
//
// The policy, kept deliberately simple:
//   - A locomotive goes IN THE LIST when its train node is created (whatever
//     asked for it: Train Search, a Verify Node ID Global) and again when a
//     controller is assigned to it.
//   - It comes OUT when the controller that holds it releases it -- the
//     throttle was closed, so nothing can be holding a stale alias for it. A
//     new throttle for that address goes through Verify Node ID Global and
//     creates the node afresh.
//   - Every boot re-creates whatever is listed. Nodes cannot be deleted from
//     the node pool (USER_DEFINED_TRAIN_NODE_COUNT, 4), so the list is also how
//     a stale entry is cleared: a reboot brings back only what is listed.
//   - The CDI shows the list and can edit it: clear an entry, or add a
//     locomotive to have its node made at every boot. Edits take effect at the
//     next boot; nodes that already exist stay until then.
//
// Known limit: a controller that was assigned BEFORE a reboot is not known
// after it (the assignment lives in RAM), so when that throttle finally
// releases, the library sees a release from a node that is not the controller
// and does not call on_controller_released. That entry therefore stays in the
// list until it is cleared in the CDI (or by the `trainsclear` console
// command). Seen on the bench with JMRI, 2026-09-21: it does not re-assign after
// the reboot, and the entry was retained. Harmless -- it costs one of the four
// node slots.
//
// Core 0, from setup(): CallbacksTrain_create_boot_nodes().
// =============================================================================

void CallbacksTrain_create_boot_nodes(void) {

    for (uint8_t i = 0; i < CSCFG_TRAIN_SLOTS; i++) {

        uint16_t dcc_address;
        bool is_long;

        if (!ConfigMemHelper_get_train_slot(i, &dcc_address, &is_long)) {
            continue;   // empty slot, or not a valid address
        }

        uint64_t node_id = _train_node_id(dcc_address, is_long);

        if (OpenLcbNode_find_by_node_id(node_id)) {
            continue;   // listed twice
        }

        _create_train_node(dcc_address, is_long, node_id);
    }
}

// =============================================================================
// Train Control Protocol -- speed
// =============================================================================

// One scale mph in metres per second -- the unit of the OpenLCB float16 speed.
// JMRI (OpenLCB_Java's TractionControlRequestMessage.MPH) and OpenMRN both use
// this and both treat one DCC speed step as one scale mph, so 126 mph is full
// 128-step throttle. See the file header comment.
#define TRAIN_METRES_PER_SECOND_PER_MPH  0.44704f
#define TRAIN_FULL_SCALE_MPH             126.0f

// Converts an OpenLCB speed (metres per second, magnitude only) into the raw
// speed code the DccApplicationCommandStationPacket_load_speed_* functions take:
// 0 = stop, 1 = emergency stop, then speed step N -> code N + 1 (2..127 in
// 128-step mode, where max_steps is 126; 2..29 for 28-step; 2..15 for 14-step).
// Full scale is 126 mph whatever the step mode -- 28- and 14-step modes just
// spread fewer, coarser steps over the same range.
static uint8_t _dcc_speed_code(float speed_mps, bool is_nan, uint8_t max_steps) {

    if (is_nan) {
        // A NaN speed is not a target speed. Stop hard: JMRI itself reads a NaN
        // speed as an emergency stop (OlcbThrottle.updateSpeedAndDirFromNetwork).
        return 1;
    }

    float mph = speed_mps / TRAIN_METRES_PER_SECOND_PER_MPH;

    if (mph <= 0.0f) {
        return 0;
    }

    float steps = mph * ((float)max_steps / TRAIN_FULL_SCALE_MPH);
    uint8_t step = (steps >= (float)max_steps) ? max_steps : (uint8_t)(steps + 0.5f);

    if (step < 1) {
        step = 1;   // a small but nonzero speed must not round down to stop
    }

    return (uint8_t)(step + 1);
}

// True while either event-based emergency state -- global Emergency Stop or
// global Emergency Off -- is active for this train. The library only manages
// these flags; protocol_train_handler.c says checking them when driving the
// hardware is the application layer's job.
static bool _global_emergency_active(openlcb_node_t *openlcb_node) {

    train_state_t *state = openlcb_node->train_state;

    return state && (state->global_estop_active || state->global_eoff_active);
}

void CallbacksTrain_on_speed_changed(openlcb_node_t *openlcb_node, uint16_t speed_float16) {

    uint16_t dcc_address = OpenLcbApplicationTrain_get_dcc_address(openlcb_node);
    if (dcc_address == 0) {
        return;
    }

    // Train Control standard: the train stays stopped while ANY emergency
    // state is active. A Set Speed that arrives during a global Emergency Stop
    // or Emergency Off therefore must not reach the track -- it would replace
    // the e-stop packet in this loco's speed slot (see _send_estop) and the
    // loco would move. The library has already stored the new set_speed in
    // train_state, so nothing is lost; whether it is applied once the emergency
    // clears is on_emergency_exited's call (default: no, wait for a fresh one).
    // A point-to-point e-stop is different and needs no check here: the library
    // clears estop_active itself before calling us, because a new Set Speed is
    // exactly how that one ends.
    if (_global_emergency_active(openlcb_node)) {
        Console.print(F("Train "));
        Console.print(dcc_address);
        Console.print(F(": Set Speed held, global "));
        Console.print(openlcb_node->train_state->global_eoff_active ? F("Emergency Off") : F("Emergency Stop"));
        Console.println(F(" active"));
        return;
    }

    dcc_address_type_enum addr_type = _address_type(openlcb_node);
    bool reverse = OpenLcbFloat16_get_direction(speed_float16);
    bool is_nan = OpenLcbFloat16_is_nan(speed_float16);
    float speed_mps = OpenLcbFloat16_get_speed(speed_float16);  // metres per second, see file header comment on scaling

    uint8_t speed_steps = OpenLcbApplicationTrain_get_speed_steps(openlcb_node);

    dcc_packet_t packet;
    bool ok;

    if (speed_steps == 28) {

        ok = DccApplicationCommandStationPacket_load_speed_28(&packet, dcc_address, addr_type, _dcc_speed_code(speed_mps, is_nan, 28), !reverse);

    } else if (speed_steps == 14) {

        ok = DccApplicationCommandStationPacket_load_speed_14(&packet, dcc_address, addr_type, _dcc_speed_code(speed_mps, is_nan, 14), !reverse, openlcb_node->train_state->functions[0] != 0);

    } else {  // 128-step (default, and the fallback for an unrecognized value)

        ok = DccApplicationCommandStationPacket_load_speed_128(&packet, dcc_address, addr_type, _dcc_speed_code(speed_mps, is_nan, 126), !reverse);
    }

    // OpenLCB direction bit: 0 = forward. DccApplicationCommandStationPacket_load_speed_*'s
    // direction parameter: true = forward. So "!reverse" above is correct, not a mismatch.

    if (ok) {
        ok = _queue_refresh(&packet, dcc_address, DCC_TAG_SPEED, DCC_PRIORITY_SPEED);
    }

    if (!ok) {
        Console.print(F("Train speed change FAILED for DCC address "));
        Console.println(dcc_address);
    }
}

// =============================================================================
// Train Control Protocol -- functions
// =============================================================================

// Rebuilds and re-sends the whole function group containing fn_address, from
// the already-updated node->train_state->functions[] array (the library
// updates that array before this callback fires -- see
// protocol_train_handler.c). Each DCC function-group packet is a combined
// bitmask covering several functions at once, not one bit alone, so a
// changed single function still requires resending its neighbors' current
// values in the same packet.
void CallbacksTrain_on_function_changed(openlcb_node_t *openlcb_node, uint32_t fn_address, uint16_t fn_value) {

    (void)fn_value;  // already written into train_state->functions[] by the library

    uint16_t dcc_address = OpenLcbApplicationTrain_get_dcc_address(openlcb_node);
    if (dcc_address == 0 || !openlcb_node->train_state) {
        return;
    }

    dcc_address_type_enum addr_type = _address_type(openlcb_node);
    uint16_t *fn = openlcb_node->train_state->functions;  // indices 0..USER_DEFINED_MAX_TRAIN_FUNCTIONS-1; 0 = FL

    dcc_packet_t packet;
    bool ok = false;
    dcc_tag_enum tag = DCC_TAG_SPEED;  // overwritten below in every real path

    if (fn_address <= 4) {

        uint8_t bits = (fn[0] ? 0x10 : 0) | (fn[1] ? 0x01 : 0) | (fn[2] ? 0x02 : 0) | (fn[3] ? 0x04 : 0) | (fn[4] ? 0x08 : 0);
        ok = DccApplicationCommandStationPacket_load_func_group_1(&packet, dcc_address, addr_type, bits);
        tag = DCC_TAG_FUNC_GROUP_1;

    } else if (fn_address <= 8) {

        uint8_t bits = (fn[5] ? 0x01 : 0) | (fn[6] ? 0x02 : 0) | (fn[7] ? 0x04 : 0) | (fn[8] ? 0x08 : 0);
        ok = DccApplicationCommandStationPacket_load_func_group_2a(&packet, dcc_address, addr_type, bits);
        tag = DCC_TAG_FUNC_GROUP_2A;

    } else if (fn_address <= 12) {

        uint8_t bits = (fn[9] ? 0x01 : 0) | (fn[10] ? 0x02 : 0) | (fn[11] ? 0x04 : 0) | (fn[12] ? 0x08 : 0);
        ok = DccApplicationCommandStationPacket_load_func_group_2b(&packet, dcc_address, addr_type, bits);
        tag = DCC_TAG_FUNC_GROUP_2B;

    } else if (fn_address <= 20) {

        uint8_t bits = 0;
        for (int i = 13; i <= 20; i++) {
            if (fn[i]) bits |= (uint8_t)(1u << (i - 13));
        }
        ok = DccApplicationCommandStationPacket_load_func_f13_f20(&packet, dcc_address, addr_type, bits);
        tag = DCC_TAG_FUNC_F13_F20;

    } else if (fn_address <= 28) {

        uint8_t bits = 0;
        for (int i = 21; i <= 28; i++) {
            if (fn[i]) bits |= (uint8_t)(1u << (i - 21));
        }
        ok = DccApplicationCommandStationPacket_load_func_f21_f28(&packet, dcc_address, addr_type, bits);
        tag = DCC_TAG_FUNC_F21_F28;

    } else {

        // Beyond F28 -- USER_DEFINED_MAX_TRAIN_FUNCTIONS (29) doesn't allow
        // fn_address this high anyway, so this shouldn't be reachable.
        return;
    }

    if (ok) {
        ok = _queue_refresh(&packet, dcc_address, tag, DCC_PRIORITY_FUNCTION);
    }

    if (!ok) {
        Console.print(F("Train function change FAILED for DCC address "));
        Console.println(dcc_address);
    }
}

// =============================================================================
// Train Control Protocol -- emergency stop / heartbeat
// =============================================================================

// Shared by on_emergency_entered and on_heartbeat_timeout: send an
// emergency-stop speed packet for this node's own DCC address. Fires once
// per train node regardless of whether the underlying event was per-train
// or one of the 4 well-known global events (protocol_train_handler.c
// dispatches those to every train node in turn) -- so a global stop becomes
// N per-address e-stops rather than one DCC broadcast-stop packet. Simpler
// and obviously correct; using the real broadcast (address 0) for the
// global case would be a bandwidth optimization worth revisiting later, not
// a correctness fix.
static void _send_estop(openlcb_node_t *openlcb_node) {

    uint16_t dcc_address = OpenLcbApplicationTrain_get_dcc_address(openlcb_node);
    if (dcc_address == 0 || !openlcb_node->train_state) {
        return;
    }

    dcc_address_type_enum addr_type = _address_type(openlcb_node);
    bool reverse = OpenLcbFloat16_get_direction(openlcb_node->train_state->set_speed);

    dcc_packet_t packet;
    bool ok = DccApplicationCommandStationPacket_load_speed_128(&packet, dcc_address, addr_type, 1 /* e-stop */, !reverse);

    if (ok) {
        ok = _queue_refresh(&packet, dcc_address, DCC_TAG_SPEED, DCC_PRIORITY_ESTOP);
    }

    if (!ok) {
        Console.print(F("Train e-stop FAILED for DCC address "));
        Console.println(dcc_address);
    }
}

void CallbacksTrain_on_emergency_entered(openlcb_node_t *openlcb_node, train_emergency_type_enum emergency_type) {

    (void)emergency_type;
    _send_estop(openlcb_node);
}

void CallbacksTrain_on_emergency_exited(openlcb_node_t *openlcb_node, train_emergency_type_enum emergency_type) {

    // What a locomotive does once a GLOBAL emergency ends is the CDI's "Behavior After
    // Power Returns" (user decision 2026-09-20; command-station-wide, because train nodes
    // are made on demand and have no configuration of their own).
    //
    // The library decides most of it (protocol_train_handler.c, since the 2026-09-25
    // re-vendor c4af137): on Clear Emergency Off or Clear Emergency Stop it calls this,
    // and then, if no emergency of the three is left, calls on_speed_changed with
    // train_state->set_speed (TrainControlS 6.2: "the locomotive shall accelerate to the
    // currently valid Set Speed"). It reads set_speed after this returns. So a loco resumes
    // unless this changes set_speed first. Until 2026-11-28 STAY STOPPED did nothing here,
    // and every loco resumed whatever the setting (found on int_v1, `int_v1_bringup.md` C7
    // step 3).
    //
    // A point-to-point e-stop ends with the Set Speed that ended it, which the library has
    // already applied before calling this with TRAIN_EMERGENCY_TYPE_ESTOP. Nothing to do.
    if (emergency_type == TRAIN_EMERGENCY_TYPE_ESTOP) {
        return;
    }

    train_state_t *state = openlcb_node->train_state;
    uint16_t dcc_address = OpenLcbApplicationTrain_get_dcc_address(openlcb_node);

    // Still held by the other global emergency or by a point-to-point e-stop: the library
    // sends nothing either, and the loco sits at its e-stop packet.
    if (!state || dcc_address == 0 || state->estop_active || state->global_estop_active || state->global_eoff_active) {
        return;
    }

    if (ConfigMemHelper_resume_after_emergency()) {

        // RESUME: the library's on_speed_changed right after this sends set_speed, which
        // includes a speed commanded during the emergency (held back from the track by
        // CallbacksTrain_on_speed_changed meanwhile).
        Console.print(F("Train "));
        Console.print(dcc_address);
        Console.println(F(": emergency cleared, resuming at Set Speed"));
        return;
    }

    // STAY STOPPED (the default): make the Set Speed a stop, in the same direction, so the
    // library's on_speed_changed sends speed 0 in place of the e-stop packet and the loco
    // stays where it is until its throttle sends a new speed. A safety default, not what the
    // standard asks. The train's state then says what the track does: a throttle that asks
    // (Query Speeds, the display's throttle) reads 0, not the speed it had before.
    state->set_speed = OpenLcbFloat16_get_direction(state->set_speed) ? FLOAT16_NEGATIVE_ZERO : FLOAT16_POSITIVE_ZERO;

    Console.print(F("Train "));
    Console.print(dcc_address);
    Console.println(F(": emergency cleared, stays stopped until its throttle sends a new speed"));
}

void CallbacksTrain_on_heartbeat_timeout(openlcb_node_t *openlcb_node) {

    Console.print(F("Train heartbeat timeout (controller lost) for DCC address "));
    Console.println(OpenLcbApplicationTrain_get_dcc_address(openlcb_node));
    _send_estop(openlcb_node);
}

// =============================================================================
// Controller assign / release -- permissive defaults (see file header comment)
// =============================================================================

bool CallbacksTrain_on_controller_assign_request(openlcb_node_t *openlcb_node, node_id_t current_controller, node_id_t requesting_controller) {

    (void)openlcb_node;
    (void)current_controller;
    (void)requesting_controller;
    // Always accept -- a new throttle can take over a train already
    // assigned to another controller ("steal"), matching how most simple
    // DCC command stations behave. No UI to prompt a human either way yet
    // (Phase 7's display doesn't exist). Revisit if unwanted throttle
    // stealing becomes a real problem on the layout.
    return true;
}

bool CallbacksTrain_on_controller_changed_request(openlcb_node_t *openlcb_node, node_id_t new_controller) {

    (void)openlcb_node;
    (void)new_controller;
    return true;
}

void CallbacksTrain_on_controller_assigned(openlcb_node_t *openlcb_node, node_id_t controller_node_id) {

    (void)controller_node_id;
    Console.print(F("Train controller assigned for DCC address "));
    Console.println(OpenLcbApplicationTrain_get_dcc_address(openlcb_node));

    // A throttle now holds this locomotive: keep its node across a reboot (see "Boot-time
    // train nodes"). Normally already listed from when the node was created.
    ConfigMemHelper_train_remember(OpenLcbApplicationTrain_get_dcc_address(openlcb_node), OpenLcbApplicationTrain_is_long_address(openlcb_node));
}

void CallbacksTrain_on_controller_released(openlcb_node_t *openlcb_node) {

    Console.print(F("Train controller released for DCC address "));
    Console.println(OpenLcbApplicationTrain_get_dcc_address(openlcb_node));

    // The throttle that held it let go, so nothing is left with a cached alias worth
    // keeping alive across a reboot. The library calls this only when the releasing node
    // really was the assigned controller -- see the known limit under "Boot-time train nodes".
    ConfigMemHelper_train_forget(OpenLcbApplicationTrain_get_dcc_address(openlcb_node), OpenLcbApplicationTrain_is_long_address(openlcb_node));
}

void CallbacksTrain_on_listener_changed(openlcb_node_t *openlcb_node) {

    (void)openlcb_node;
    // Consist/listener membership changed -- nothing to do yet. Would matter
    // once RailCom-decoded data or DCC-level consisting (DccApplicationCommandStationPacket_load_consist_set)
    // gets wired up.
}

uint8_t CallbacksTrain_active_count(void) {

    return _trains_created;
}

uint8_t CallbacksTrain_active_ceiling(void) {

    return _max_active_locomotives;
}

// =============================================================================
// The Locomotives page and the console (2026-10-05)
// =============================================================================

// The n-th train node in the node pool (the command station node is not one).
static openlcb_node_t *_train_node(uint8_t n) {

    uint16_t count = OpenLcbNode_get_count();

    for (uint16_t i = 0; i < count; i++) {

        openlcb_node_t *node = OpenLcbNode_get_by_index(i);

        if (node && node->train_state) {

            if (n == 0) {
                return node;
            }
            n--;
        }
    }

    return NULL;
}

bool CallbacksTrain_info(uint8_t n, train_info_t *out) {

    openlcb_node_t *node = _train_node(n);

    if (!node) {
        return false;
    }

    train_state_t *state = node->train_state;
    uint16_t speed = state->set_speed;
    float steps = (OpenLcbFloat16_is_nan(speed) ? 0.0f : OpenLcbFloat16_get_speed(speed)) / TRAIN_METRES_PER_SECOND_PER_MPH + 0.5f;

    out->dcc_address = OpenLcbApplicationTrain_get_dcc_address(node);
    out->is_long = OpenLcbApplicationTrain_is_long_address(node);
    out->step = steps >= 126.0f ? 126 : (steps <= 0.0f ? 0 : (uint8_t)steps);
    out->reverse = OpenLcbFloat16_get_direction(speed);
    out->estop = state->estop_active || state->global_estop_active || state->global_eoff_active;
    out->controller = state->controller_node_id;

    return true;
}

void CallbacksTrain_print_status(void) {

    Console.print(F("Train nodes: "));
    Console.print(_trains_created);
    Console.print(F(" (Max Active Locomotives "));
    Console.print(_max_active_locomotives);
    Console.println(F(")"));

    train_info_t info;

    for (uint8_t n = 0; CallbacksTrain_info(n, &info); n++) {

        Console.print(F("  "));
        Console.print(info.dcc_address);
        Console.print(info.is_long ? F(" (long)  ") : F(" (short) "));

        if (info.estop) {
            Console.print(F("emergency stop"));
        } else if (info.step == 0) {
            Console.print(F("stopped"));
        } else {
            Console.print(info.reverse ? F("reverse ") : F("forward "));
            Console.print(info.step);
        }

        if (info.controller == 0) {
            Console.println(F(", no throttle"));
        } else {
            char id[20];
            snprintf(id, sizeof(id), "%02X.%02X.%02X.%02X.%02X.%02X",
                     (unsigned)(uint8_t)(info.controller >> 40), (unsigned)(uint8_t)(info.controller >> 32),
                     (unsigned)(uint8_t)(info.controller >> 24), (unsigned)(uint8_t)(info.controller >> 16),
                     (unsigned)(uint8_t)(info.controller >> 8), (unsigned)(uint8_t)info.controller);
            Console.print(F(", throttle "));
            Console.println(id);
        }
    }
}

void CallbacksTrain_request_release_all(void) {

    _release_all_requested = true;
}

// Core 0, from CallbacksTrain_run().
static void _release_all(void) {

    uint8_t stopped = 0;
    uint8_t failed = 0;

    CallbacksThrottle_release();   // the display's throttle, if it holds one

    for (uint8_t n = 0; ; n++) {

        openlcb_node_t *node = _train_node(n);

        if (!node) {
            break;
        }

        uint16_t dcc_address = OpenLcbApplicationTrain_get_dcc_address(node);

        if (dcc_address == 0) {
            continue;
        }

        // Set Speed 0, the direction kept, so every throttle that reads the train sees it stopped.
        train_state_t *state = node->train_state;
        bool reverse = OpenLcbFloat16_get_direction(state->set_speed);
        state->set_speed = OpenLcbFloat16_speed_with_direction(0.0f, reverse);

        dcc_packet_t packet;
        uint8_t speed_steps = OpenLcbApplicationTrain_get_speed_steps(node);
        bool ok;

        if (speed_steps == 28) {
            ok = DccApplicationCommandStationPacket_load_speed_28(&packet, dcc_address, _address_type(node), 0, !reverse);
        } else if (speed_steps == 14) {
            ok = DccApplicationCommandStationPacket_load_speed_14(&packet, dcc_address, _address_type(node), 0, !reverse, state->functions[0] != 0);
        } else {
            ok = DccApplicationCommandStationPacket_load_speed_128(&packet, dcc_address, _address_type(node), 0, !reverse);
        }

        if (ok && _queue_command(&packet, dcc_address, DCC_TAG_SPEED, DCC_PRIORITY_SPEED, TRAIN_DCC_STOP_AND_DROP)) {
            stopped++;
        } else {
            failed++;
        }
    }

    Console.print(F("Release all: "));
    Console.print(stopped);
    Console.print(F(" locomotives stopped and no longer refreshed"));

    if (failed) {
        Console.print(F(", "));
        Console.print(failed);
        Console.print(F(" FAILED (queue full)"));
    }

    Console.println(F("; a throttle's next command brings its locomotive back"));
}
