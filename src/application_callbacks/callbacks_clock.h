/*
 * callbacks_clock.h -- the layout's fast clock on the Status page (2026-10-02, the user).
 *
 * The command station node is a Broadcast Time consumer of the default fast clock (clock ID
 * 01.01.00.00.01.00, BROADCAST_TIME_ID_DEFAULT_FAST_CLOCK -- JMRI's LCC clock generator uses it).
 * The library (OPENLCB_COMPILE_BROADCAST_TIME) keeps the clock's time, rate and running state
 * from the generator's reports and advances the time between them; this module only:
 *   - sets the consumer up before the node logs in (OpenLcbApplicationBroadcastTime_setup_consumer
 *     registers the clock's two consumer and two producer event ranges -- hence
 *     USER_DEFINED_*_RANGE_COUNT 4 in openlcb_user_config.h);
 *   - sends one Query after login, so a generator that is already running reports its state;
 *   - turns a tap on the Status page's clock into a Start or Stop command to the generator.
 *
 * "Active": a generator has reported the time since boot. Until then the Status page shows no
 * clock row. A clock stays shown once seen (a stopped generator sends nothing, so silence does not
 * tell a stopped clock from a vanished one).
 *
 * Core 0 only. Not vendored; CommandStation's own application code.
 */

#ifndef __CALLBACKS_CLOCK__
#define __CALLBACKS_CLOCK__

#include <stdbool.h>
#include <stdint.h>

#include "../openlcb/openlcb_types.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

    // Core 0, setup(), before the node's first login pass.
    extern void CallbacksClock_initialize(openlcb_node_t *command_station_node);

    // Core 0, every loop() iteration: the startup Query, and a queued Start/Stop.
    extern void CallbacksClock_run(void);

    // A generator has reported the time since boot; then the time (0-23, 0-59), whether it runs,
    // and its rate (the library's fixed point: quarters, 4 = real time). False: no clock seen.
    extern bool CallbacksClock_get(uint8_t *hour, uint8_t *minute, bool *running, int16_t *rate);

    // The Status page's clock tapped: Stop a running clock, Start a stopped one (a command to the
    // generator; the display follows its report).
    extern void CallbacksClock_toggle(void);

    // Serial console `clock`.
    extern void CallbacksClock_print_status(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_CLOCK__ */
