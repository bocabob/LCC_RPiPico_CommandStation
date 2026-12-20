/*
 * callbacks_olcb.h -- OpenLCB lifecycle callback declarations for LCC_RPiPico_CommandStation.
 *
 * Phase 4 step 2 (2026-09-19): adapted from OpenLcbCLib's own BasicNode example.
 * Not vendored/protected; this is CommandStation's own application code.
 */

#ifndef __CALLBACKS_OLCB__
#define __CALLBACKS_OLCB__

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    extern void CallbacksOlcb_initialize(void);

    extern void CallbacksOlcb_on_100ms_timer(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_OLCB__ */
