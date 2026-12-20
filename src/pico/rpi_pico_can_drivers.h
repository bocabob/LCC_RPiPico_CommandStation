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
 * \file rpi_pico_can_drivers.h
 *
 * This file in the interface between the OpenLcbCLib and the specific MCU/PC implementation
 * to read/write on the CAN bus.  A new supported MCU/PC will create a file that handles the
 * specifics then hook them into this file through #ifdefs
 *
 * @author Jim Kueneman
 * @date 30 Dec 2025
 *
 * Phase 4 (2026-09-19): copied from LCC_RPiPico_Turntable's own adapted copy of this file, not
 * fresh from OpenLcbCLib's BasicNode example -- same v3.0 Node board, same MCP2517FD/SPI0 wiring
 * (gp0-4, board_configs/BoardPins_Node_v30.h), and Turntable's copy carries real hardware fixes
 * BasicNode's doesn't (see rpi_pico_can_drivers.cpp). Not vendored/protected -- see
 * upstream_fixes/README_openlcb.md -- edit freely, same as rp2350_dcc_driver.h.
 */

// This is a guard condition so that contents of this file are not included
// more than once.
#ifndef __RPI_PICO_CAN_DRIVERS__
#define __RPI_PICO_CAN_DRIVERS__

#define ARDUINO_COMPATIBLE

#include <stdbool.h>
#include <stdint.h>
#include "../../BoardSettings.h"

#include "../drivers/canbus/can_types.h"

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

  extern void RPiPicoCanDriver_initialize(void);

  extern bool RPiPicoCanDriver_is_can_tx_buffer_clear(void);

  extern void RPiPicoCanDriver_pause_can_rx(void);

  extern void RPiPicoCanDriver_resume_can_rx(void);

  extern bool RPiPicoCanDriver_transmit_raw_can_frame(can_msg_t *msg);

  extern void RPiPicoCanDriver_process_receive(void);

  // Bench diagnostic, added 2026-09-19 chasing a node that transmitted a
  // clean login sequence but didn't appear in JMRI (root cause turned out to
  // be JMRI pointed at the wrong COM port -- not a firmware or bus problem;
  // TEC/REC read 0 throughout, confirming the bus itself was always fine).
  // No longer auto-called from loop() now that a real network round-trip is
  // confirmed, but kept available: reads the MCP2517FD's own C1TREC register
  // (transmit/receive error counters + bus state) and prints it decoded.
  // errorCode==0 from RPiPicoCanDriver_initialize() only means the chip
  // configured itself without an internal inconsistency -- it says nothing
  // about whether transmitted frames are actually being ACKed by anything
  // else on the physical bus, which is a real, separate CAN-bus-level
  // requirement this checks directly. A climbing TEC (Transmit Error Count)
  // means frames are going out but nothing is acknowledging them; TXBO (bus
  // off) means the chip gave up transmitting entirely after too many such
  // failures. Call this by hand from anywhere if a similar mystery recurs.
  extern void RPiPicoCanDriver_print_error_counters(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __RPI_PICO_CAN_DRIVERS__ */
