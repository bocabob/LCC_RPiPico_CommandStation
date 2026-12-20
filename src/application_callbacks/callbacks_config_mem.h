/*
 * callbacks_config_mem.h -- configuration memory callback declarations for
 * LCC_RPiPico_CommandStation.
 *
 * Phase 4 step 2 (2026-09-19): adapted from OpenLcbCLib's own BasicNode example
 * (include paths only). Not vendored/protected; this is CommandStation's own
 * application code.
 */

#ifndef __CALLBACKS_CONFIG_MEM__
#define __CALLBACKS_CONFIG_MEM__

#include <stdbool.h>
#include <stdint.h>

#include "../openlcb/openlcb_types.h"

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    extern void CallbacksConfigMem_factory_reset(openlcb_statemachine_info_t *statemachine_info, config_mem_operations_request_info_t *config_mem_operations_request_info);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_CONFIG_MEM__ */
