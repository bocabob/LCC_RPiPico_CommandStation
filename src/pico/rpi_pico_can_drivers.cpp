#include <stdbool.h>
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)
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
 * \file rpi_pico_can_drivers.cpp
 *
 * This file in the interface between the OpenLcbCLib and the specific MCU/PC implementation
 * to read/write on the CAN bus.  A new supported MCU/PC will create a file that handles the
 * specifics then hook them into this file through #ifdefs
 *
 * @author Jim Kueneman
 * @date 31 Dec 2025
 *
 * Phase 4 (2026-09-19): copied from LCC_RPiPico_Turntable's adapted copy, not fresh from
 * OpenLcbCLib's own BasicNode example -- same v3.0 Node board and CAN wiring. Turntable's version
 * fixes two real things BasicNode's plain SPI.begin(true) doesn't handle: the alternate-pin SPI0
 * remap (gp0-4 isn't RP2040/2350's default SPI0 pinout) and a chip-reset race (a USB re-flash
 * without a full power cycle can leave the MCP2517 in Normal Mode, so can.begin() times out
 * polling for Configuration Mode -- the explicit SPI reset command below guarantees it first).
 * Renamed RPiPicoCanDriver_setup -> _initialize to match OpenLcbCLib's current naming convention
 * (its own Node Wizard TODO.md flags the old "_setup" name as due for this exact rename) and this
 * repo's own RP2350DccDriver_initialize precedent. Not vendored/protected -- see
 * upstream_fixes/README_openlcb.md -- edit freely.
 */

#include "rpi_pico_can_drivers.h"

#include "../drivers/canbus/can_rx_statemachine.h"
#include "../drivers/canbus/can_types.h"
#include "../openlcb/openlcb_gridconnect.h"
#include "../utilities/mustangpeak_string_helper.h"

#ifdef ARDUINO_COMPATIBLE
// include any header files the Raspberry Pi Pico need to compile under Arduino/PlatformIO
#include "Arduino.h"
#include <ACAN2517.h>
#include <SPI.h>
#endif

// Uncomment to enable logging
//#define LOG_SETUP
//#define LOG_SUCCESSFUL_SETUP_PARAMETERS

// Create a ACAN2517 Object
static ACAN2517 can(MCP2517_CS, MCP2517_SPI, MCP2517_INT);

void RPiPicoCanDriver_initialize(void) {

  // Initialize Raspberry Pi Pico CAN features

//--- Define alternate pins for SPI
  MCP2517_SPI.setMOSI (MCP2517_SDI) ;
  MCP2517_SPI.setMISO (MCP2517_SDO) ;
  MCP2517_SPI.setSCK (MCP2517_SCK) ;
//--- Begin SPI — use false (manual CS) so gp1 stays plain GPIO until ACAN2517 takes it
  MCP2517_SPI.begin(false);

//--- Pre-reset: send MCP2517 SPI reset (0x0000) so the chip is guaranteed in
//    Configuration Mode before can.begin() polls for it.  Without this, a USB
//    re-flash without a full power cycle can leave the chip in Normal Mode and
//    cause a kRequestedConfigurationModeTimeOut (error 0x1).
  pinMode(MCP2517_CS, OUTPUT);
  digitalWrite(MCP2517_CS, HIGH);
  MCP2517_SPI.beginTransaction(SPISettings(800000, MSBFIRST, SPI_MODE0));
  digitalWrite(MCP2517_CS, LOW);
  MCP2517_SPI.transfer16(0x0000);          // MCP2517FD SPI reset instruction
  digitalWrite(MCP2517_CS, HIGH);
  MCP2517_SPI.endTransaction();
  delay(10);                               // post-reset stabilisation (generous margin)

  // Setup for 125kHz
  ACAN2517Settings settings(ACAN2517Settings::OSC_40MHz, 125UL * 1000UL);
  settings.mDriverTransmitFIFOSize = 10;

#ifdef LOG_SETUP  // Uncomment the define above to enable

//--- Two-stage SPI diagnostic:
//
//  Test 1 — MISO only (no write needed):
//    Read C1CON register (addr 0x000). After SPI reset the chip is in Configuration
//    Mode so byte[2] = 0x80 (WAKFIL=1) and byte[3] = 0x24 (OPMODE=100, REQOP=100).
//    All-zeros means MISO is stuck at GND — hardware fault on the MCP2517_SDO pin or MCP2517 SDO.
//
//  Test 2 — MOSI + MISO:
//    Write 0xDEADBEEF to message RAM at 0x400, then read it back.
//    Match = full SPI working.  All-zeros (with Test 1 non-zero) = MOSI not reaching chip.
  {
    MCP2517_SPI.beginTransaction(SPISettings(800000, MSBFIRST, SPI_MODE0));

    // Test 1: read C1CON (0x000) — READ cmd = (0b0011<<12)|0x000 = 0x3000
    uint8_t c1con[6] = {0x30, 0x00, 0xFF, 0xFF, 0xFF, 0xFF};
    digitalWrite(MCP2517_CS, LOW);
    MCP2517_SPI.transfer(c1con, 6);
    digitalWrite(MCP2517_CS, HIGH);
    Console.printf("C1CON (MISO test):   %02X %02X %02X %02X\n",
                  c1con[2], c1con[3], c1con[4], c1con[5]);
    Console.println("  byte[2]=0x80 byte[3]=0x24 => chip OK; 00 00 00 00 => MISO stuck low");

    // Test 2: write DE AD BE EF to RAM[0x400], read back
    // WRITE cmd = (0b0010<<12)|0x400 = 0x2400
    uint8_t wbuf[6] = {0x24, 0x00, 0xDE, 0xAD, 0xBE, 0xEF};
    digitalWrite(MCP2517_CS, LOW);
    MCP2517_SPI.transfer(wbuf, 6);
    digitalWrite(MCP2517_CS, HIGH);
    // READ cmd = (0b0011<<12)|0x400 = 0x3400
    uint8_t rbuf[6] = {0x34, 0x00, 0x00, 0x00, 0x00, 0x00};
    digitalWrite(MCP2517_CS, LOW);
    MCP2517_SPI.transfer(rbuf, 6);
    digitalWrite(MCP2517_CS, HIGH);

    MCP2517_SPI.endTransaction();
    Console.printf("RAM[0x400] (MOSI+MISO): wrote DE AD BE EF, read %02X %02X %02X %02X\n",
                  rbuf[2], rbuf[3], rbuf[4], rbuf[5]);
    Console.println("  DE AD BE EF => full SPI OK; 00 00 00 00 w/ C1CON OK => MOSI not reaching chip");
  }
#endif  // LOG_SETUP

  // errorCode is checked unconditionally now, not just under LOG_SETUP -- a
  // 2026-09-19 bench test (node transmitted a clean, complete login sequence
  // per its own debug log, but never appeared in JMRI on two different
  // physical boards) exposed that this was previously silent either way:
  // ACAN2517::begin() returns uint32_t, but this used to be captured into a
  // uint16_t, which would have silently truncated any error bit at 1<<16 or
  // above even if the check *had* run. Both bugs are now fixed: full width,
  // always checked, every set bit named.
  const uint32_t errorCode = can.begin(settings, [] {
    can.isr();
  });
  Console.print("CAN begin() errorCode=0x");
  Console.println(errorCode, HEX);
  if (errorCode != 0) {
    Console.println("ACAN2517 configuration error -- bit(s) set:");
    if (errorCode & ACAN2517::kRequestedConfigurationModeTimeOut)      Console.println("  kRequestedConfigurationModeTimeOut -- chip never reached Configuration Mode (see the pre-reset above; check CS/SPI wiring)");
    if (errorCode & ACAN2517::kReadBackErrorWith1MHzSPIClock)          Console.println("  kReadBackErrorWith1MHzSPIClock -- SPI read-back mismatch even at reduced clock (wiring/chip fault)");
    if (errorCode & ACAN2517::kTooFarFromDesiredBitRate)               Console.println("  kTooFarFromDesiredBitRate -- can't hit 125kbit/s from the assumed OSC_40MHz crystal -- check the MCP2517's actual oscillator frequency on this board");
    if (errorCode & ACAN2517::kInconsistentBitRateSettings)            Console.println("  kInconsistentBitRateSettings -- same territory as kTooFarFromDesiredBitRate, check the crystal assumption");
    if (errorCode & ACAN2517::kINTPinIsNotAnInterrupt)                 Console.println("  kINTPinIsNotAnInterrupt -- MCP2517_INT pin can't be used as an interrupt on this core/pin");
    if (errorCode & ACAN2517::kISRIsNull)                              Console.println("  kISRIsNull -- no ISR lambda reached the library (shouldn't happen, one is passed below)");
    if (errorCode & ACAN2517::kFilterDefinitionError)                  Console.println("  kFilterDefinitionError");
    if (errorCode & ACAN2517::kMoreThan32Filters)                      Console.println("  kMoreThan32Filters");
    if (errorCode & ACAN2517::kControllerReceiveFIFOSizeIsZero)        Console.println("  kControllerReceiveFIFOSizeIsZero");
    if (errorCode & ACAN2517::kControllerReceiveFIFOSizeGreaterThan32) Console.println("  kControllerReceiveFIFOSizeGreaterThan32");
    if (errorCode & ACAN2517::kControllerTransmitFIFOSizeIsZero)       Console.println("  kControllerTransmitFIFOSizeIsZero");
    if (errorCode & ACAN2517::kControllerTransmitFIFOSizeGreaterThan32) Console.println("  kControllerTransmitFIFOSizeGreaterThan32");
    if (errorCode & ACAN2517::kControllerRamUsageGreaterThan2048)      Console.println("  kControllerRamUsageGreaterThan2048");
    if (errorCode & ACAN2517::kControllerTXQPriorityGreaterThan31)     Console.println("  kControllerTXQPriorityGreaterThan31");
    if (errorCode & ACAN2517::kControllerTransmitFIFOPriorityGreaterThan31) Console.println("  kControllerTransmitFIFOPriorityGreaterThan31");
    if (errorCode & ACAN2517::kControllerTXQSizeGreaterThan32)         Console.println("  kControllerTXQSizeGreaterThan32");
    if (errorCode & ACAN2517::kRequestedModeTimeOut)                   Console.println("  kRequestedModeTimeOut -- chip never reached the requested operating mode after configuration");
    if (errorCode & ACAN2517::kX10PLLNotReadyWithin1MS)                Console.println("  kX10PLLNotReadyWithin1MS -- oscillator/PLL didn't lock -- check the crystal on this board");
    if (errorCode & ACAN2517::kReadBackErrorWithFullSpeedSPIClock)     Console.println("  kReadBackErrorWithFullSpeedSPIClock -- SPI read-back mismatch at full speed only (try reducing SPI clock, or check signal integrity)");
    if (errorCode & ACAN2517::kISRNotNullAndNoIntPin)                  Console.println("  kISRNotNullAndNoIntPin");
  }

#ifdef LOG_SUCCESSFUL_SETUP_PARAMETERS  // Uncomment the define above to enable
  if (errorCode == 0) {
    Console.print("\nBit Rate prescaler: ");
    Console.println(settings.mBitRatePrescaler);
    Console.print("Phase segment 1: ");
    Console.println(settings.mPhaseSegment1);
    Console.print("Phase segment 2: ");
    Console.println(settings.mPhaseSegment2);
    Console.print("SJW: ");
    Console.println(settings.mSJW);
    Console.print("Actual bit rate: ");
    Console.print(settings.actualBitRate());
    Console.println(" bit/s");
    Console.print("Exact bit rate ? ");
    Console.println(settings.exactBitRate() ? "yes" : "no");
    Console.print("Sample point: ");
    Console.print(settings.samplePointFromBitStart());
    Console.println("%");
  }
#endif
}

// Frames taken from the driver per loop pass. It was one: a loop pass slowed by something else
// (bench, 2026-09-26: the display's Console page while the LCC hub was busy) then fell behind the
// bus. Phase 14.
#define CAN_RX_FRAMES_PER_PASS  4

void RPiPicoCanDriver_process_receive(void) {

  can_msg_t can_msg;
  CANMessage frame;

  for (int n = 0; n < CAN_RX_FRAMES_PER_PASS && can.available(); n++) {

    if (can.receive(frame)) {

      if (frame.ext) {  // Only Extended messages

        can_msg.state.allocated = true;
        can_msg.payload_count = frame.len;
        can_msg.identifier = frame.id;

        for (int i = 0; i < frame.len; i++) {

          can_msg.payload[i] = frame.data[i];
        }

        CanRxStatemachine_incoming_can_driver_callback(&can_msg);

      }
    }
  }
}

bool RPiPicoCanDriver_is_can_tx_buffer_clear(void) {

  // ACAN Library does not have a method to know if the buffer is full, I believe OpenLcbCLib will
  // function correctly if the Transmit fails as well.  This was just for a short cut if available.

  return true;
}

// A frame leaves only when another node acknowledges it. With none on the bus (no cable, or every
// other node off or rebooting), nothing leaves, the MCP2518's FIFO and the driver's buffer fill, and
// tryToSend() fails from then on. OpenLcbCLib (CanTxStatemachine_send_openlcb_message()) waits, without
// a limit, for the rest of a message whose first frame went out, so loop() stops and the hardware
// watchdog (callbacks_watchdog.*) resets the station. Found on the booster's int_v1 (its
// int_v1_bringup.md, C0, 2026-11-17: with no LCC cable it reset every 3 s); this is the same fix. So
// the frames are dropped (reported as sent) until one is taken again, once nothing has gone for
// CAN_TX_STALL_MS and the MCP2518 says no node acknowledges (CiTREC: TXBP, error-passive, or TXBO,
// bus-off); or once nothing has gone for CAN_TX_GIVE_UP_MS whatever it says (a controller that never
// started). A busy bus drains in a few ms and keeps its error counter low, so it only waits. Nobody
// on CAN is there to hear the dropped frames. A frame reported as sent still reaches JMRI on the hub
// (CallbacksCan_on_tx() runs on success), and the hub's own queue drains the same way.
#define CAN_TX_STALL_MS     100
#define CAN_TX_GIVE_UP_MS  1000   // well inside the watchdog's 3 s
#define CAN_TREC_TXBP      (1UL << 20)
#define CAN_TREC_TXBO      (1UL << 21)

static bool     _tx_dropping   = false;
static uint32_t _tx_fail_since = 0;     // millis() of the first failure in a run; 0: none
static uint32_t _tx_fail_last  = 0;     // millis() of the latest failure: a long gap starts a new run
static uint32_t _tx_dropped    = 0;

bool RPiPicoCanDriver_transmit_raw_can_frame(can_msg_t *msg) {

  CANMessage frame;

  frame.ext = true;
  frame.id = msg->identifier;
  frame.len = msg->payload_count;
  for (int i = 0; i < frame.len; i++) {

    frame.data[i] = msg->payload[i];
  }

  if (can.tryToSend(frame)) {

    if (_tx_dropping) {
      Console.print("CAN: frames leaving again (");
      Console.print(_tx_dropped);
      Console.println(" dropped while no node took them)");
    }
    _tx_dropping = false;
    _tx_fail_since = 0;
    _tx_dropped = 0;
    return true;
  }

  if (!_tx_dropping) {

    uint32_t now = millis();
    if (_tx_fail_since == 0 || now - _tx_fail_last > CAN_TX_STALL_MS) {
      _tx_fail_since = now ? now : 1;   // a new run: the last try was long ago, so it says nothing
    }
    _tx_fail_last = now;
    uint32_t stalled = now - _tx_fail_since;
    if (stalled < CAN_TX_STALL_MS) {
      return false;   // the library tries again
    }
    if (stalled < CAN_TX_GIVE_UP_MS && (can.errorCounters() & (CAN_TREC_TXBP | CAN_TREC_TXBO)) == 0) {
      return false;   // stalled, but frames are acknowledged: a busy bus
    }
    _tx_dropping = true;
    Console.print("CAN: nothing has left for ");
    Console.print(stalled);
    Console.println(" ms (no other node on the bus?): frames are dropped until one is taken");
  }

  _tx_dropped++;
  return true;
}

// Bench diagnostic -- see the header comment. Bit layout is the standard
// MCP2517FD/MCP2518FD C1TREC register (Microchip datasheet, not something
// this vendored codebase documents anywhere itself, so cross-check the raw
// hex against the datasheet directly if a decoded field here looks
// inconsistent with observed behavior): bits[7:0]=REC, [15:8]=TEC,
// [16]=EWARN, [17]=RXWARN, [18]=TXWARN, [19]=RXBP, [20]=TXBP, [21]=TXBO.
void RPiPicoCanDriver_print_error_counters(void) {

    uint32_t raw = can.errorCounters();
    uint8_t rec = (uint8_t)(raw & 0xFF);
    uint8_t tec = (uint8_t)((raw >> 8) & 0xFF);

    Console.print("CAN error counters: raw=0x");
    Console.print(raw, HEX);
    Console.print("  TEC=");
    Console.print(tec);
    Console.print("  REC=");
    Console.print(rec);
    if (raw & (1UL << 21)) Console.print("  TXBO(bus-off!)");
    if (raw & (1UL << 20)) Console.print("  TXBP(tx error-passive)");
    if (raw & (1UL << 19)) Console.print("  RXBP(rx error-passive)");
    if (raw & (1UL << 18)) Console.print("  TXWARN");
    if (raw & (1UL << 17)) Console.print("  RXWARN");
    if (raw & (1UL << 16)) Console.print("  EWARN");
    Console.println();
}

void RPiPicoCanDriver_pause_can_rx(void) {

  // Not required as the ACAN2517 library uses and interrupt to get the next message in the background and we access it from the mainloop
}

void RPiPicoCanDriver_resume_can_rx(void) {

  // Not required as the ACAN2517 library uses and interrupt to get the next message in the background and we access it from the mainloop
}
