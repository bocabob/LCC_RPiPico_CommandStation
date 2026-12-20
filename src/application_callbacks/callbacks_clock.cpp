/*
 * callbacks_clock.cpp -- the layout's fast clock on the Status page. See callbacks_clock.h.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "callbacks_clock.h"
#include "../console_out.h"

#include "Arduino.h"

#include "../openlcb/openlcb_defines.h"     // RUNSTATE_RUN, BROADCAST_TIME_ID_DEFAULT_FAST_CLOCK
#include "../openlcb/openlcb_application_broadcast_time.h"

#define CLOCK_ID  BROADCAST_TIME_ID_DEFAULT_FAST_CLOCK

#define COMMAND_NONE   0
#define COMMAND_START  1
#define COMMAND_STOP   2

static openlcb_node_t *_node = NULL;
static bool _ready = false;              // the consumer is set up
static bool _query_sent = false;
static uint8_t _command = COMMAND_NONE;  // waiting to be sent

void CallbacksClock_initialize(openlcb_node_t *command_station_node) {

    _node = command_station_node;

    if (!_node) {
        return;
    }

    _ready = (OpenLcbApplicationBroadcastTime_setup_consumer(_node, CLOCK_ID) != NULL);

    if (!_ready) {
        Console.println(F("CallbacksClock_initialize: no clock slot -- the fast clock is NOT shown"));
    }
}

void CallbacksClock_run(void) {

    // PCERs need the node's alias: not before it has logged in.
    if (!_ready || _node->state.run_state != RUNSTATE_RUN) {
        return;
    }

    // Once after login: a generator that is already running answers with its whole state.
    if (!_query_sent) {
        _query_sent = OpenLcbApplicationBroadcastTime_send_query(_node, CLOCK_ID);
        return;
    }

    if (_command == COMMAND_START && OpenLcbApplicationBroadcastTime_send_command_start(_node, CLOCK_ID)) {
        _command = COMMAND_NONE;
    } else if (_command == COMMAND_STOP && OpenLcbApplicationBroadcastTime_send_command_stop(_node, CLOCK_ID)) {
        _command = COMMAND_NONE;
    }
}

bool CallbacksClock_get(uint8_t *hour, uint8_t *minute, bool *running, int16_t *rate) {

    if (!_ready) {
        return false;
    }

    broadcast_clock_state_t *clock = OpenLcbApplicationBroadcastTime_get_clock(CLOCK_ID);

    if (!clock || !clock->time.valid) {
        return false;
    }

    *hour = clock->time.hour;
    *minute = clock->time.minute;
    *running = clock->is_running;
    *rate = clock->rate.valid ? clock->rate.rate : 4;

    return true;
}

void CallbacksClock_toggle(void) {

    uint8_t hour, minute;
    bool running;
    int16_t rate;

    if (!CallbacksClock_get(&hour, &minute, &running, &rate)) {
        return;
    }

    _command = running ? COMMAND_STOP : COMMAND_START;
}

void CallbacksClock_print_status(void) {

    uint8_t hour, minute;
    bool running;
    int16_t rate;

    if (!_ready) {
        Console.println(F("  fast clock: not set up"));
        return;
    }

    if (!CallbacksClock_get(&hour, &minute, &running, &rate)) {
        Console.print(F("  fast clock: none reported since boot (query "));
        Console.print(_query_sent ? F("sent") : F("not sent yet"));
        Console.println(F(")"));
        return;
    }

    Console.print(F("  fast clock: "));
    if (hour < 10) Console.print('0');
    Console.print(hour);
    Console.print(':');
    if (minute < 10) Console.print('0');
    Console.print(minute);
    Console.print(running ? F(", running") : F(", stopped"));
    Console.print(F(", rate "));
    Console.print(rate / 4);
    Console.print('.');
    Console.println((rate < 0 ? -rate : rate) % 4 * 25);
}
