
/** \copyright
 * Copyright (c) 2025, Jim Kueneman
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 *  - Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 *
 *  - Redistributions in binary form must reproduce the above copyright notice,
 *    this list of conditions and the following disclaimer in the documentation
 *    and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 *
 * \file rpi_pico_drivers.h
 *
 * @author Jim Kueneman
 * @date 30 Dec 2025
 *
 * Phase 4 step 2 (2026-09-19): interface copied from LCC_RPiPico_Turntable's own copy (same v3.0
 * Node board). Phase 4 step 5 (2026-09-20): the storage half is backed by the real I2C EEPROM
 * now -- see the .cpp's header comment. All of it is Core 0 only. Not vendored/protected -- see
 * upstream_fixes/README_openlcb.md -- edit freely, same as rp2350_dcc_driver.h.
 */

// This is a guard condition so that contents of this file are not included
// more than once.
#ifndef __RPI_PICO_DRIVERS__
#define __RPI_PICO_DRIVERS__

#include "../openlcb/openlcb_types.h"

#include "../../BoardSettings.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

  // Starts the 100ms timer and brings up Wire1 + the EEPROM. Call once from setup(), on Core 0.
  extern void RPiPicoDriver_initialize(void);

  // True if the EEPROM answered at boot. False means there is nothing to read or write: every
  // storage function below returns 0, and the node runs on compiled-in defaults.
  extern bool RPiPicoDrivers_storage_ok(void);

  extern void RPiPicoDrivers_reboot(openlcb_statemachine_info_t *statemachine_info, config_mem_operations_request_info_t *config_mem_operations_request_info);

  // Configuration memory, bounded to [0, CONFIG_MEM_SIZE). count <= 64 (one datagram's worth).
  // Both return the byte count on success and 0 on any failure -- out of range, or the chip did not answer.
  extern uint16_t RPiPicoDrivers_config_mem_read(openlcb_node_t *openlcb_node, uint32_t address, uint16_t count, configuration_memory_buffer_t *buffer);

  extern uint16_t RPiPicoDrivers_config_mem_write(openlcb_node_t *openlcb_node, uint32_t address, uint16_t count, configuration_memory_buffer_t *buffer);

  // Unbounded NVM read/write for the protected identity region above
  // CONFIG_MEM_SIZE — see LCC_NODE_STANDARD.md §7.1 and src/config/node_identity.*.
  // Do not use for CDI configuration memory.
  extern uint16_t RPiPicoDrivers_nvm_raw_read(uint32_t address, uint8_t *buffer, uint16_t count);
  extern uint16_t RPiPicoDrivers_nvm_raw_write(uint32_t address, uint8_t *buffer, uint16_t count);

  extern void RPiPicoDrivers_lock_shared_resources(void);

  extern void RPiPicoDrivers_unlock_shared_resources(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __RPI_PICO_DRIVERS__ */
