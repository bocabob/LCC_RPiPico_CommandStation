/*
 * callbacks_throttle.h -- the status display's throttle: the command station's own node acting
 * as an LCC Traction controller for one of its own train nodes (work_plan.md Phase 12).
 *
 * Why through LCC and not straight into OpenDccCLib: JMRI then sees a real controller, the train
 * node's state stays the one truth for every throttle, and the screen follows JMRI's changes by
 * reading that state -- the same principle the display's power button follows.
 *
 * How:
 *   - Commands (assign, release, set speed, set function, emergency stop) are Traction Protocol
 *     messages from the command station node to the train node. They go out through the
 *     library's dispatch between local nodes (OpenLcbCLib #22), which delivers them to the local
 *     train node as well as to the wire. A send can return false (buffer pool empty); each
 *     command is then retried on the next pass.
 *   - What the screen shows is read straight from the train node's state (train_state_t): the
 *     train is local, so no query or listener round trip is needed, and a change JMRI makes
 *     shows on the next redraw.
 *   - A locomotive another throttle already controls: the screen user chooses (the user,
 *     2026-09-24). Take control assigns this node as the controller; Share sends speed and
 *     functions without taking the controller (a train accepts them from anyone); Cancel
 *     drops the selection. The library does not tell a displaced controller that it lost the
 *     train (no Controller Changed Notify), so JMRI is not told when the screen takes a
 *     locomotive, and the screen notices being displaced by reading the train's controller.
 *
 * Core 0 only: the page calls the commands, CallbacksThrottle_run() sends them from loop().
 * A command the library cannot take right now (transmit buffer or sibling queue full) stays
 * pending and is retried on the next pass; a speed that changes again before it is sent is
 * simply replaced by the newer one.
 */

#ifndef __CALLBACKS_THROTTLE__
#define __CALLBACKS_THROTTLE__

#include <stdbool.h>
#include <stdint.h>

#include "../openlcb/openlcb_types.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

    typedef enum {

        THROTTLE_IDLE = 0,          // no locomotive selected
        THROTTLE_STARTING,          // the train node is logging in (a new node), or the station node is
        THROTTLE_CONFLICT,          // another throttle controls it: waiting for Take / Share / Cancel
        THROTTLE_ASSIGNING,         // Assign Controller sent, waiting to see it take effect
        THROTTLE_CONTROLLING,       // this node is the train's controller
        THROTTLE_SHARING,           // driving without being the controller (the user chose Share)
        THROTTLE_DISPLACED,         // was controlling, another throttle has taken it since
        THROTTLE_FAILED             // no train node could be made, or the assign did not take

    } throttle_mode_enum;

    // Core 0, setup(), after the command station node exists.
    extern void CallbacksThrottle_initialize(openlcb_node_t *command_station_node);

    // Core 0, every loop() iteration: advances the selection and sends pending commands.
    extern void CallbacksThrottle_run(void);

    // ---- Commands (Core 0, from the throttle page) ---------------------------------------------

    // Selects a locomotive, releasing the one selected before if this node controlled it.
    // False for an invalid address (short 1-127, long 1-10239).
    extern bool CallbacksThrottle_select(uint16_t dcc_address, bool is_long);

    extern void CallbacksThrottle_take_control(void);   // from CONFLICT or DISPLACED
    extern void CallbacksThrottle_share(void);          // from CONFLICT or DISPLACED

    // Releases the controller (if this node holds it) and drops the selection.
    extern void CallbacksThrottle_release(void);

    // Speed in DCC steps, 0-126 (one step = one scale mph, as JMRI sends it), and direction.
    extern void CallbacksThrottle_set_speed(uint8_t step, bool reverse);

    extern void CallbacksThrottle_emergency_stop(void);

    extern void CallbacksThrottle_set_function(uint8_t fn, bool on);

    // ---- What to show (Core 0) ------------------------------------------------------------------

    extern throttle_mode_enum CallbacksThrottle_mode(void);

    // The selected locomotive; false if none.
    extern bool CallbacksThrottle_selected(uint16_t *dcc_address, bool *is_long);

    // The controller the train has now (0 = none). In CONFLICT and DISPLACED, the other one.
    extern node_id_t CallbacksThrottle_train_controller(void);

    // The train's speed as it is now (whoever set it last), in DCC steps 0-126, and its
    // direction and emergency stop. False if no train node is selected.
    extern bool CallbacksThrottle_train_speed(uint8_t *step, bool *reverse, bool *estop);

    // A function's state on the train now. Functions 0-28.
    extern bool CallbacksThrottle_train_function(uint8_t fn);

    #define THROTTLE_FUNCTION_COUNT 29

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_THROTTLE__ */
