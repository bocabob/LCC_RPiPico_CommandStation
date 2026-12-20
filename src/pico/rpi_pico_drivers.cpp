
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
 * \rpi_pico_drivers.c
 *
 * @author Jim Kueneman
 * @date 7 Nov 2025
 *
 * Phase 4 step 5 (2026-09-20): the config-memory storage is REAL now. Step 2 had left it stubbed
 * (every read/write returned 0) because the CDI/config layout didn't exist yet; step 5 designed it
 * (src/config/config_mem_layout.h, CDI.xml) and this file backs it, ported from the sibling
 * nodes' rpi_pico_drivers.cpp (Turntable, Booster -- same v3.0 board, same chip):
 *
 *   - RPiPicoDriver_initialize() brings up Wire1 (gp6/gp7) and the 24LC256 (Rob Tillaart's
 *     I2C_eeprom), and records whether the chip answered (RPiPicoDrivers_storage_ok()).
 *   - RPiPicoDrivers_config_mem_read/write: bounded to CONFIG_MEM_SIZE, so nothing that works
 *     on config memory can reach the protected region above it.
 *   - RPiPicoDrivers_nvm_raw_read/write: UNbounded, for that protected region only (node
 *     identity block, EEPROM_VERSION marker -- src/config/node_identity.*). Never use them for
 *     CDI-addressed configuration.
 *
 * What is deliberately NOT ported from the siblings: internal-flash emulation (USE_INTERNAL_
 * FLASH_STORAGE) and the FRAM / Adafruit-library variants. Flash is refused at compile time --
 * an RP2350 flash erase stalls both cores, and with them the 58us DCC bit-timing ISR -- and the
 * other two have no user here. A different chip means editing the #if block below.
 *
 * ALL of this runs on Core 0. Wire1 has exactly one user (Core 0's config-memory code);
 * Core 1 must never touch it -- it must not block on EEPROM I/O, and two cores sharing an I2C
 * master would corrupt each other's transactions. Anything Core 1 wants stored (the serial
 * console's node-ID provisioning, say) is handed to Core 0 -- see config_mem_helper.h.
 *
 * The 100ms timer and lock/unlock are the same as in step 2: CAN/protocol housekeeping that
 * OpenLcbConfig_run() needs for basic login. add_repeating_timer_ms() here uses the SDK's default
 * alarm pool deliberately, unlike rp2350_dcc_driver.cpp's DCC tick: this timer is meant to run on
 * Core 0 (LCC/CAN stack, per pin_map_and_interfaces.md's dual-core split), and the default pool's
 * IRQ binds to Core 0 by construction (see rp2350_dcc_driver.h's header comment for the full
 * trace) -- so for this one, the default pool is the *right* answer, not the bug it was for the
 * DCC tick.
 */

#include "rpi_pico_drivers.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)
#include "rpi_pico_can_drivers.h"
#include "../config/config_mem_helper.h"   // ConfigMemHelper_request_reboot()

#include "../../BoardSettings.h"

#ifdef ARDUINO_COMPATIBLE
  #include "Arduino.h"
  #include "pico/stdlib.h"
  #include "pico/time.h"
  #include <stdio.h>
#endif  // ARDUINO_COMPATIBLE

#include "../openlcb/openlcb_config.h"
#include "../openlcb/openlcb_types.h"
#include "../openlcb/openlcb_defines.h"

#if defined(USE_INTERNAL_FLASH_STORAGE)
#error "This node must not store configuration in internal flash: a flash erase stalls both cores, including the DCC bit-timing ISR. Use the I2C EEPROM (BoardSettings.h)."
#endif

#if !(defined(USE_I2C_STORAGE) && defined(EXTERNAL_EEPROM) && defined(USE_TILLAART))
#error "rpi_pico_drivers.cpp only supports the Tillaart I2C EEPROM (USE_I2C_STORAGE + EXTERNAL_EEPROM + USE_TILLAART in BoardSettings.h)."
#endif

#include "Wire.h"
#include "I2C_eeprom.h"

// The v3.0 Node board's 24LC256. STOR_WIRE / I2C_SDA / I2C_SCL come from
// board_configs/BoardPins_Node_v30.h, the rest from BoardSettings.h.
static I2C_eeprom i2c_eeprom(STORAGE_ADDR, I2C_DEVICESIZE, &STOR_WIRE);
static bool _storage_ok = false;

// Create a Timer interrupt or task and call the following
struct repeating_timer timer;
static bool timer_enabled = false;
static bool timer_unhandled_tick = false;

void _handle_timer_tick(void) {

  OpenLcbConfig_100ms_timer_tick();
}

bool timer_task_or_interrupt(__unused struct repeating_timer *timer) {

  // a Timer interrupt or task (if using RTOS) and call the following every 100ms or so (not critical)
  if (timer_enabled) {

    _handle_timer_tick();

  } else {

    timer_unhandled_tick = true;
  }

  return true;  // Keep the timer running
}

void RPiPicoDriver_initialize(void) {
  // Initialize the 100ms housekeeping timer -- see the file header comment for why this uses
  // the default alarm pool (correct here, unlike the DCC tick) and why it's real, not stubbed.

  timer_enabled = add_repeating_timer_ms(-100, timer_task_or_interrupt, NULL, &timer);

  // Configuration storage: the I2C EEPROM on Wire1. begin() just probes for an ACK at
  // STORAGE_ADDR -- an unpopulated or dead chip is reported through RPiPicoDrivers_storage_ok()
  // and the node carries on with compiled-in defaults, it does not hang the boot.
  STOR_WIRE.setSDA(I2C_SDA);
  STOR_WIRE.setSCL(I2C_SCL);
  STOR_WIRE.begin();

  _storage_ok = i2c_eeprom.begin();
}

bool RPiPicoDrivers_storage_ok(void) {

  return _storage_ok;
}

void RPiPicoDrivers_reboot(openlcb_statemachine_info_t *statemachine_info, config_mem_operations_request_info_t *config_mem_operations_request_info) {

  (void) statemachine_info;
  (void) config_mem_operations_request_info;

  // JMRI's reboot request: through config_mem_helper's reboot, as the console's `reboot` is, so the
  // layout goes off first and a pending locomotive or booster list is written (2026-11-26). It takes a
  // quarter of a second; the reply the standard allows is the Initialization Complete after the reboot.
  ConfigMemHelper_request_reboot();
}

uint16_t RPiPicoDrivers_config_mem_read(openlcb_node_t *openlcb_node, uint32_t address, uint16_t count, configuration_memory_buffer_t *buffer) {

  (void) openlcb_node;   // one shared EEPROM; which node it is is the caller's business (config_mem_helper.cpp)

  // Never past CONFIG_MEM_SIZE: the protected region starts there. Refuse rather than clamp --
  // a caller that asked for more than exists has a bug, and a short read looks like success.
  if (!_storage_ok || count == 0 || count > sizeof(*buffer) || address >= CONFIG_MEM_SIZE || (address + count) > CONFIG_MEM_SIZE) {

    return 0;

  }

  if (i2c_eeprom.readBlock((uint16_t) address, (uint8_t *) buffer, count) != count) {

    Console.println(F("ConfigMemory read failed (I2C EEPROM did not answer)"));
    return 0;

  }

  return count;
}

uint16_t RPiPicoDrivers_config_mem_write(openlcb_node_t *openlcb_node, uint32_t address, uint16_t count, configuration_memory_buffer_t *buffer) {

  (void) openlcb_node;

  if (!_storage_ok || count == 0 || count > sizeof(*buffer) || address >= CONFIG_MEM_SIZE || (address + count) > CONFIG_MEM_SIZE) {

    return 0;

  }

  // Tillaart's writeBlock() splits at page boundaries and waits out each page's write cycle,
  // so this blocks Core 0 for a few ms per page. Callers keep it off hot paths (see the
  // deferred-write note in config_mem_helper.h). Returns 0 on success.
  if (i2c_eeprom.writeBlock((uint16_t) address, (const uint8_t *) buffer, count) != 0) {

    Console.println(F("ConfigMemory write failed (I2C EEPROM did not answer)"));
    return 0;

  }

  return count;
}

//-----------------------------------------------
// Unbounded NVM read/write for the protected identity region above
// CONFIG_MEM_SIZE (see LCC_NODE_STANDARD.md §7.1). Deliberately skips the
// CONFIG_MEM_SIZE bounds check that RPiPicoDrivers_config_mem_read/write
// enforce -- that check is what keeps anything that works on config memory
// from reaching this region, so do NOT add one here, and do NOT use these
// functions for CDI-driven configuration memory.
//-----------------------------------------------
uint16_t RPiPicoDrivers_nvm_raw_read(uint32_t address, uint8_t *buffer, uint16_t count) {

  if (!_storage_ok || count == 0 || address >= I2C_DEVICESIZE || (address + count) > I2C_DEVICESIZE) {

    return 0;

  }

  if (i2c_eeprom.readBlock((uint16_t) address, buffer, count) != count) {

    Console.println(F("NVM protected-region read failed"));
    return 0;

  }

  return count;
}

uint16_t RPiPicoDrivers_nvm_raw_write(uint32_t address, uint8_t *buffer, uint16_t count) {

  if (!_storage_ok || count == 0 || address >= I2C_DEVICESIZE || (address + count) > I2C_DEVICESIZE) {

    return 0;

  }

  if (i2c_eeprom.writeBlock((uint16_t) address, buffer, count) != 0) {

    Console.println(F("NVM protected-region write failed"));
    return 0;

  }

  return count;
}

void RPiPicoDrivers_lock_shared_resources(void) {

  // Pause the CAN Rx thread
  RPiPicoCanDriver_pause_can_rx();

  // Pause the 100ms Timer here
  timer_enabled = false;
}

void RPiPicoDrivers_unlock_shared_resources(void) {
  // Resume the CAN Rx thread
  RPiPicoCanDriver_resume_can_rx();

  // Always re-enable the timer -- OpenLcbConfig_100ms_timer_tick() only
  // increments a counter in the ISR (no protocol work), so lock_shared_resources
  // disables it only to prevent a partial-count race.  It must be unconditionally
  // restored here; without this the fast lock/unlock cycles in OpenLcbConfig_run()
  // keep timer_enabled false indefinitely, starving the 100ms tick counter and
  // preventing on_100ms_timer callbacks from ever firing.
  timer_enabled = true;

  if (timer_unhandled_tick) {

    timer_unhandled_tick = false;
    _handle_timer_tick();
  }
}
