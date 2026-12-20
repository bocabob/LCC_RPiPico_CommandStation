/*
 * callbacks_can.h -- CAN bus callback declarations for LCC_RPiPico_CommandStation.
 *
 * Phase 4 step 2 (2026-09-19): adapted from OpenLcbCLib's own BasicNode example
 * (include paths only -- this repo's vendored layout is flat, src/openlcb and
 * src/drivers/canbus directly, not BasicNode's nested src/openlcb_c_lib/...).
 * Not vendored/protected; this is CommandStation's own application code.
 */

#ifndef __CALLBACKS_CAN__
#define __CALLBACKS_CAN__

#include <stdbool.h>
#include <stdint.h>

#include "../drivers/canbus/can_types.h"
#include "../openlcb/openlcb_types.h"

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    extern void CallbacksCan_on_rx(can_msg_t *can_msg);

    extern void CallbacksCan_on_tx(can_msg_t *can_msg);

    extern void CallbacksCan_on_alias_change(uint16_t new_alias, node_id_t node_id);

    // The console's Rx/Tx trace of every CAN frame, on or off (2026-10-05). Set by
    // config_mem_helper.cpp from the CDI's "Console LCC Traffic"; off until then.
    extern void CallbacksCan_set_trace(bool on);
    extern bool CallbacksCan_trace_on(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_CAN__ */
