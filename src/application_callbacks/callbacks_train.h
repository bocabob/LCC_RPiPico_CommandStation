/*
 * callbacks_train.h -- LCC Traction Protocol <-> OpenDccCLib scheduler bridge
 * for LCC_RPiPico_CommandStation (Phase 4 step 3, 2026-09-19).
 *
 * CommandStation is the TRAIN side of Traction Protocol (the thing a JMRI
 * throttle controls), not the throttle side -- so this implements the
 * RECEIVE-side callbacks in openlcb_config_t (on_train_speed_changed,
 * on_train_function_changed, etc.) and the Train Search "allocate" callback
 * (on_train_search_no_match_with_allocate) that dynamically creates a new OpenLCB train
 * node the first time a throttle searches for a DCC address that doesn't
 * have one yet. Most of openlcb_application_train.h's own functions
 * (OpenLcbApplicationTrain_send_set_speed and friends) are for the OTHER
 * direction -- a node acting as a throttle commanding some other train node
 * -- and aren't used here.
 *
 * Not vendored/protected; this is CommandStation's own application code.
 */

#ifndef __CALLBACKS_TRAIN__
#define __CALLBACKS_TRAIN__

#include <stdbool.h>
#include <stdint.h>

#include "../openlcb/openlcb_types.h"

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    // Train Search Protocol -- see protocol_train_search_handler.h. Since the 2026-09-25 re-vendor
    // the library hands over the whole search event (decoded here), and a node created for an
    // allocate search must send the Producer Identified reply itself -- which it can only do once it
    // has logged in, so CallbacksTrain_run() sends it then.
    extern void CallbacksTrain_on_search_matched(openlcb_node_t *openlcb_node, event_id_t search_event_id);
    extern openlcb_node_t *CallbacksTrain_on_search_no_match_with_allocate(event_id_t search_event_id);

    // Core 0, every loop() iteration: sends the Train Search reply of a node created for an
    // allocate search, once that node has finished logging in.
    extern void CallbacksTrain_run(void);

    // Called from CallbacksCan_on_rx (callbacks_can.cpp) when an incoming
    // raw CAN frame is MTI_VERIFY_NODE_ID_GLOBAL naming a specific target
    // node ID -- see callbacks_train.cpp's own comment on this function for
    // why it exists alongside Train Search's on_search_no_match, not
    // instead of it.
    extern void CallbacksTrain_ensure_node_for_verify_id(uint64_t target_node_id);

    // Core 0. The train node for a DCC address, created if there is none yet (subject to Max
    // Active Locomotives, like every other way a node gets made). NULL for an address that is
    // out of range (short 1-127, long 1-10239) or when no node can be created. A new node still
    // has to log in before it can be addressed: wait for RUNSTATE_RUN. The status display's
    // throttle (callbacks_throttle.*) uses this.
    extern openlcb_node_t *CallbacksTrain_find_or_create(uint16_t dcc_address, bool is_long);

    // Creates the train nodes for the locomotives in the remembered list (the CDI's
    // "Active Locomotives", src/config/), so they exist -- and JMRI's cached alias
    // for a throttle that is still open stays valid -- after every reboot. See
    // callbacks_train.cpp's "Boot-time train nodes" for the policy. Call once from
    // setup(), after ConfigMemHelper_initialize() and the command station's own node.
    extern void CallbacksTrain_create_boot_nodes(void);

    // Core 0 (config memory: at boot and after every CDI write to "Max Active
    // Locomotives"). How many DISTINCT locomotives this boot session may ever create a
    // train node for (1..USER_DEFINED_TRAIN_NODE_COUNT; config_mem_helper.cpp already
    // validated it against that range). Only ever turns future creation attempts away
    // (returns NULL/false the same way a full node pool already does) -- it can never
    // destroy a node that exists already, since the underlying library has no delete,
    // so lowering it below how many locomotives are already running does nothing to them.
    extern void CallbacksTrain_apply_max_active(uint8_t max_active);

    // Train Control Protocol receive side -- see protocol_train_handler.h /
    // openlcb_config.h's on_train_* fields.
    extern void CallbacksTrain_on_speed_changed(openlcb_node_t *openlcb_node, uint16_t speed_float16);
    extern void CallbacksTrain_on_function_changed(openlcb_node_t *openlcb_node, uint32_t fn_address, uint16_t fn_value);
    extern void CallbacksTrain_on_emergency_entered(openlcb_node_t *openlcb_node, train_emergency_type_enum emergency_type);
    extern void CallbacksTrain_on_emergency_exited(openlcb_node_t *openlcb_node, train_emergency_type_enum emergency_type);
    extern void CallbacksTrain_on_heartbeat_timeout(openlcb_node_t *openlcb_node);

    extern bool CallbacksTrain_on_controller_assign_request(openlcb_node_t *openlcb_node, node_id_t current_controller, node_id_t requesting_controller);
    extern bool CallbacksTrain_on_controller_changed_request(openlcb_node_t *openlcb_node, node_id_t new_controller);
    extern void CallbacksTrain_on_controller_assigned(openlcb_node_t *openlcb_node, node_id_t controller_node_id);
    extern void CallbacksTrain_on_controller_released(openlcb_node_t *openlcb_node);
    extern void CallbacksTrain_on_listener_changed(openlcb_node_t *openlcb_node);

    // Core 0 (read-only). For the status display (StatusDisplay.h, Phase 7): how many train
    // nodes exist right now, against this boot's ceiling (the CDI's Max Active Locomotives --
    // same number the console's 'cfg' reports as "max active locomotives").
    extern uint8_t CallbacksTrain_active_count(void);
    extern uint8_t CallbacksTrain_active_ceiling(void);

    // ---- The display's Locomotives page and the console's `trains` (2026-10-05) ----------------

    typedef struct {

        uint16_t dcc_address;
        bool is_long;
        uint8_t step;              // the train's Set Speed in DCC steps, 0-126 (one step = one scale mph)
        bool reverse;
        bool estop;                // any emergency stop or off holds it
        node_id_t controller;      // the throttle that holds it; 0 = none

    } train_info_t;

    // Core 0 (the console reads it from Core 1 for printing only; nodes are only ever added).
    // The n-th train node, in the order they were made: n = 0 .. CallbacksTrain_active_count()-1.
    extern bool CallbacksTrain_info(uint8_t n, train_info_t *out);

    // Core 1 (the console's `trains`): every train node, one line each.
    extern void CallbacksTrain_print_status(void);

    // Either core (the console's `trains release`, the Locomotives page): "release all", done by
    // CallbacksTrain_run() on Core 0. Every locomotive is stopped -- its Set Speed becomes 0, its
    // direction kept, and a speed 0 packet is sent -- and taken out of the track's refresh cycle;
    // the display's throttle lets go of its locomotive. The train nodes stay, and so do the throttles
    // that hold them: the next command a throttle sends brings its locomotive back (the user's choice,
    // 2026-10-05).
    extern void CallbacksTrain_request_release_all(void);

    // Core 1. Call every loop1() iteration, before DccConfig_run(): applies the speed,
    // function and e-stop refresh-slot updates the Core 0 callbacks above have queued. The
    // scheduler is only ever touched on Core 1, so no lock is needed. Cheap when idle.
    extern void CallbacksTrain_dcc_run(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_TRAIN__ */
