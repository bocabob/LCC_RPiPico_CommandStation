/*
 * Physical pin topology for LCC RPi Pico Node board v3.0
 *
 * Do not include this file directly — it is selected automatically
 * by BoardSettings.h based on the LCC_BOARD_NODE_V30 define in ProjectConfig.h.
 *
 * This file describes PHYSICAL connector layout only.
 * Functional assignments (DCC main/service track, RailCom, indicator LEDs)
 * depend on which breakout is attached — see BoardSettings.h (this project) and
 * LCC_NODE_STANDARD.md §3 / §6.1 in LCC_RPiPico_Common.
 *
 * Copied verbatim from the other LCC_RPiPico_* node repos (each repo carries
 * its own copy per established convention — see LCC_RPiPico_Clock_Lights,
 * LCC_RPiPico_Turntable, etc.). Keep in sync by hand if the physical board
 * topology ever changes; there is no shared/imported copy.
 *
 * Connector layout — 10-pin IDC (IO1, IO2):
 *   Pins 1-4  signal | Pin 5 GND | Pin 6 Vselect (jumper-selectable 3.3V/5V) | Pins 7-10 signal
 *
 * IO3 is a 5-pin analog header:
 *   Pin 1-2 signal | Pin 3 AGND | Pin 4 VREF | Pin 5 signal
 */

#ifndef BOARDPINS_NODE_V30_H
#define BOARDPINS_NODE_V30_H

// --------------------------------------------
//  IO1 — 10-pin IDC connector
// --------------------------------------------
#define IO1_PIN1    8
#define IO1_PIN2    9
#define IO1_PIN3   10
#define IO1_PIN4   11
#define IO1_PIN5   PWR_GND
#define IO1_PIN6   PWR_VCC   // Vselect — jumper-selectable 3.3V/5V, not fixed VCC
#define IO1_PIN7   12
#define IO1_PIN8   13
#define IO1_PIN9   14
#define IO1_PIN10  15

// --------------------------------------------
//  IO2 — 10-pin IDC connector
//  gp5 = Pin10 (also Blue Button)
// --------------------------------------------
#define IO2_PIN1   16
#define IO2_PIN2   17
#define IO2_PIN3   18
#define IO2_PIN4   19
#define IO2_PIN5   PWR_GND
#define IO2_PIN6   PWR_VCC   // Vselect — jumper-selectable 3.3V/5V, not fixed VCC
#define IO2_PIN7   20
#define IO2_PIN8   21
#define IO2_PIN9   22
#define IO2_PIN10   5

// --------------------------------------------
//  IO3 — 5-pin analog header
//  Pin 3 = AGND, Pin 4 = VREF (not assignable GPIOs)
//  gp28 = Pin5 (also Gold Button)
//  gp26/gp27 are RP2040/RP2350 true ADC-capable pins (ADC0/ADC1) — this
//  connector is the natural home for any current-sense/analog signal.
// --------------------------------------------
#define IO3_PIN1   26
#define IO3_PIN2   27
#define IO3_PIN3   PWR_AGND
#define IO3_PIN4   PWR_VREF
#define IO3_PIN5   28

// --------------------------------------------
//  Buttons
// --------------------------------------------
#define BLUE_BUTTON_PIN   5   // shared with IO2_PIN10
#define GOLD_BUTTON_PIN  28   // shared with IO3_PIN5

// --------------------------------------------
//  I2C1 — EEPROM storage (Wire1, gp6/gp7)
//  Fixed-function traces — not on any connector.
// --------------------------------------------
#define I2C_SDA      6
#define I2C_SCL      7
#define STOR_WIRE    Wire1

// --------------------------------------------
//  CAN transceiver — MCP2517/18 via SPI0 (gp0-gp4)
//  Fixed-function traces — not on any connector.
// --------------------------------------------
#define MCP2517_SPI  SPI
#define MCP2517_SDO   0   // MISO (ACAN_RX_PIN)
#define MCP2517_CS    1
#define MCP2517_SCK   2
#define MCP2517_SDI   3   // MOSI (ACAN_TX_PIN)
#define MCP2517_INT   4

#endif  // BOARDPINS_NODE_V30_H
