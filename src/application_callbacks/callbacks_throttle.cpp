/*
 * callbacks_throttle.cpp -- the status display's throttle. See callbacks_throttle.h for the
 * design; this file is the bookkeeping.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "callbacks_throttle.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#include "Arduino.h"

#include "callbacks_train.h"
#include "../openlcb/openlcb_defines.h"
#include "../openlcb/openlcb_application_train.h"
#include "../openlcb/openlcb_float16.h"

// One scale mph in metres per second, the unit of the OpenLCB speed; one DCC step is one scale
// mph and 126 is full speed, as JMRI and OpenMRN send it (callbacks_train.cpp's header comment).
#define THROTTLE_MPS_PER_STEP     0.44704f
#define THROTTLE_MAX_STEP         126

// How long an Assign Controller may take to show in the train's state before the selection
// is given up as failed. A local train answers within a few loop passes.
#define THROTTLE_ASSIGN_TIMEOUT_MS  3000

static openlcb_node_t *_station = NULL;

static throttle_mode_enum _mode = THROTTLE_IDLE;
static openlcb_node_t *_train = NULL;          // the selected train node
static uint32_t _assign_sent_ms = 0;

// ---- Commands waiting to be sent (see the header: retried until the library takes them) ----

static bool _pending_assign = false;
static openlcb_node_t *_pending_release = NULL;   // the train to release (may no longer be the selected one)

static bool _pending_estop = false;

static bool _pending_speed = false;
static uint16_t _speed_value = 0;                  // float16, with direction

static uint32_t _pending_functions = 0;            // bit n: function n has to be sent
static uint32_t _function_values = 0;              // bit n: the value to send for function n

void CallbacksThrottle_initialize(openlcb_node_t *command_station_node) {

    _station = command_station_node;
}

static bool _node_ready(openlcb_node_t *node) {

    return node && node->state.run_state == RUNSTATE_RUN && node->alias != 0;
}

static train_state_t *_train_state(void) {

    return _train ? OpenLcbApplicationTrain_get_state(_train) : NULL;
}

static void _clear_pending_driving(void) {

    _pending_assign = false;
    _pending_estop = false;
    _pending_speed = false;
    _pending_functions = 0;
}

// ---- Sending: one command per loop pass, in order of importance ----------------------------

static void _send_one(void) {

    if (!_node_ready(_station)) {
        return;
    }

    if (_pending_release) {

        if (!_node_ready(_pending_release) ||
                OpenLcbApplicationTrain_send_release_controller(_station, _pending_release->alias, _pending_release->id)) {
            _pending_release = NULL;
        }

        return;
    }

    if (!_node_ready(_train)) {
        return;
    }

    if (_pending_estop) {

        if (OpenLcbApplicationTrain_send_emergency_stop(_station, _train->alias, _train->id)) {
            _pending_estop = false;
        }

        return;
    }

    if (_pending_assign) {

        if (OpenLcbApplicationTrain_send_assign_controller(_station, _train->alias, _train->id)) {
            _pending_assign = false;
            _assign_sent_ms = millis();
        }

        return;
    }

    if (_pending_speed) {

        if (OpenLcbApplicationTrain_send_set_speed(_station, _train->alias, _train->id, _speed_value)) {
            _pending_speed = false;
        }

        return;
    }

    if (_pending_functions) {

        uint8_t fn = 0;

        while (!(_pending_functions & (1UL << fn))) {
            fn++;
        }

        uint16_t value = (_function_values & (1UL << fn)) ? 1 : 0;

        if (OpenLcbApplicationTrain_send_set_function(_station, _train->alias, _train->id, fn, value)) {
            _pending_functions &= ~(1UL << fn);
        }
    }
}

// ---- The selection's progress --------------------------------------------------------------

void CallbacksThrottle_run(void) {

    train_state_t *state = _train_state();

    switch (_mode) {

        case THROTTLE_STARTING:

            if (_node_ready(_train) && _node_ready(_station) && state) {

                if (state->controller_node_id == 0 || state->controller_node_id == _station->id) {

                    _pending_assign = true;
                    _assign_sent_ms = millis();   // restarted when the assign actually goes out
                    _mode = THROTTLE_ASSIGNING;

                } else {

                    Console.print(F("Throttle screen: DCC address "));
                    Console.print(OpenLcbApplicationTrain_get_dcc_address(_train));
                    Console.print(F(" is controlled by node "));
                    Console.print((uint32_t)(state->controller_node_id >> 32), HEX);
                    Console.print(F("."));
                    Console.println((uint32_t)(state->controller_node_id & 0xFFFFFFFFUL), HEX);
                    _mode = THROTTLE_CONFLICT;
                }
            }
            break;

        case THROTTLE_ASSIGNING:

            if (state && state->controller_node_id == _station->id) {

                _mode = THROTTLE_CONTROLLING;

            } else if (!_pending_assign && (millis() - _assign_sent_ms) > THROTTLE_ASSIGN_TIMEOUT_MS) {

                Console.println(F("Throttle screen: Assign Controller did not take effect"));
                _mode = THROTTLE_FAILED;
            }
            break;

        case THROTTLE_CONTROLLING:

            if (state && state->controller_node_id != _station->id) {

                // Another throttle took it (the library does not notify us; see the header).
                _clear_pending_driving();
                _mode = THROTTLE_DISPLACED;
            }
            break;

        case THROTTLE_CONFLICT:
        case THROTTLE_DISPLACED:
        case THROTTLE_SHARING:

            // The other throttle has let go (JMRI releases when its throttle is closed or released
            // and nothing else in JMRI still uses it): take the controller, as a free locomotive
            // is taken on select. Bench, 2026-09-26: without this the screen stayed on "another
            // throttle controls it" after JMRI had released.
            if (state && (state->controller_node_id == 0 || state->controller_node_id == _station->id)) {

                _pending_assign = true;
                _assign_sent_ms = millis();
                _mode = THROTTLE_ASSIGNING;
            }
            break;

        default:
            break;
    }

    _send_one();
}

// ---- Commands ------------------------------------------------------------------------------

static bool _can_drive(void) {

    return _mode == THROTTLE_CONTROLLING || _mode == THROTTLE_SHARING;
}

// Drops the selection; releases the controller if this node holds it.
static void _drop_selection(void) {

    train_state_t *state = _train_state();

    if (state && _station && state->controller_node_id == _station->id) {
        _pending_release = _train;
    }

    _clear_pending_driving();
    _train = NULL;
    _mode = THROTTLE_IDLE;
}

bool CallbacksThrottle_select(uint16_t dcc_address, bool is_long) {

    if (dcc_address == 0 || dcc_address > (is_long ? 10239 : 127)) {
        return false;
    }

    _drop_selection();

    _train = CallbacksTrain_find_or_create(dcc_address, is_long);

    if (!_train || !_train_state()) {

        _train = NULL;
        _mode = THROTTLE_FAILED;
        return true;
    }

    // A release still waiting for this same train would undo the assign that follows.
    if (_pending_release == _train) {
        _pending_release = NULL;
    }

    _mode = THROTTLE_STARTING;
    return true;
}

void CallbacksThrottle_take_control(void) {

    if (_mode == THROTTLE_CONFLICT || _mode == THROTTLE_DISPLACED || _mode == THROTTLE_SHARING) {

        _pending_assign = true;
        _assign_sent_ms = millis();
        _mode = THROTTLE_ASSIGNING;
    }
}

void CallbacksThrottle_share(void) {

    if (_mode == THROTTLE_CONFLICT || _mode == THROTTLE_DISPLACED) {
        _mode = THROTTLE_SHARING;
    }
}

void CallbacksThrottle_release(void) {

    _drop_selection();
}

void CallbacksThrottle_set_speed(uint8_t step, bool reverse) {

    if (!_can_drive()) {
        return;
    }

    if (step > THROTTLE_MAX_STEP) {
        step = THROTTLE_MAX_STEP;
    }

    _speed_value = OpenLcbFloat16_speed_with_direction((float)step * THROTTLE_MPS_PER_STEP, reverse);
    _pending_speed = true;
}

void CallbacksThrottle_emergency_stop(void) {

    if (!_can_drive()) {
        return;
    }

    _pending_speed = false;   // a speed still waiting would undo the stop
    _pending_estop = true;
}

void CallbacksThrottle_set_function(uint8_t fn, bool on) {

    if (!_can_drive() || fn >= THROTTLE_FUNCTION_COUNT || fn >= USER_DEFINED_MAX_TRAIN_FUNCTIONS) {
        return;
    }

    if (on) {
        _function_values |= (1UL << fn);
    } else {
        _function_values &= ~(1UL << fn);
    }

    _pending_functions |= (1UL << fn);
}

// ---- What to show --------------------------------------------------------------------------

throttle_mode_enum CallbacksThrottle_mode(void) {

    return _mode;
}

bool CallbacksThrottle_selected(uint16_t *dcc_address, bool *is_long) {

    if (!_train) {
        return false;
    }

    *dcc_address = OpenLcbApplicationTrain_get_dcc_address(_train);
    *is_long = OpenLcbApplicationTrain_is_long_address(_train);

    return true;
}

node_id_t CallbacksThrottle_train_controller(void) {

    train_state_t *state = _train_state();

    return state ? state->controller_node_id : 0;
}

bool CallbacksThrottle_train_speed(uint8_t *step, bool *reverse, bool *estop) {

    train_state_t *state = _train_state();

    if (!state) {
        return false;
    }

    float mps = OpenLcbFloat16_is_nan(state->set_speed) ? 0.0f : OpenLcbFloat16_get_speed(state->set_speed);
    float steps = mps / THROTTLE_MPS_PER_STEP + 0.5f;

    *step = steps >= (float)THROTTLE_MAX_STEP ? THROTTLE_MAX_STEP : (steps <= 0.0f ? 0 : (uint8_t)steps);
    *reverse = OpenLcbFloat16_get_direction(state->set_speed);
    *estop = state->estop_active || state->global_estop_active || state->global_eoff_active;

    return true;
}

bool CallbacksThrottle_train_function(uint8_t fn) {

    train_state_t *state = _train_state();

    if (!state || fn >= USER_DEFINED_MAX_TRAIN_FUNCTIONS) {
        return false;
    }

    return state->functions[fn] != 0;
}
