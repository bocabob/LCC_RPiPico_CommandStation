/*
 * Board settings for LCC_RPiPico_CommandStation
 *
 * Board family: LCC_BOARD_NODE_V30 (generic v3.0 Node board) — same physical
 * board as the other four LCC_RPiPico_* nodes. CS_BOARD_INT_V2 below selects
 * the integrated board's second spin instead (selected since 2026-12-17; see "Board").
 *
 * IO1 (gp8-15) is RESERVED for a status/touch display — a 7" capacitive-touch
 * panel from BuyDisplay.com (10.1" panel from the same family also on hand),
 * same interface as LCC_RPiPico_Turntable's Combo A (NodeConfig.h): RA8876/
 * LT7381 SPI1 display on gp8-11/14, BBCapTouch capacitive touch (I2C0/Wire,
 * NOT SPI1-shared — that was Clock_Lights' resistive XPT2046 pattern, doesn't
 * apply here) on gp12-13, RST shared with DISPLAY_RST on gp14. DCC main
 * track, RailCom RX, and current-sense all live on IO2/IO3 instead so IO1
 * stays free. See pin_map_and_interfaces.md for the full rationale (this
 * wasn't the original Phase 0 layout — it moved once a display entered the
 * plan).
 *
 * Do not add DCC_COMPILE_DECODER-only OpenDccCLib modules (e.g. CV storage) —
 * this node is command-station-only. See architecture_decisions.md.
 */

#ifndef BOARDSETTINGS_H
#define BOARDSETTINGS_H

#include "board_configs/BoardPins_Node_v30.h"

// --------------------------------------------
//  Board (2026-10-10). CS_BOARD_INT_V1 is the integrated board, KiCad RPiPico_CS_int_v1 (the v3.1
//  node and alt v2's track hardware on one board, a Pico 2 W): built 2026-11-22, and selected here
//  from then until 2026-12-17 (int_v1_bringup.md B0). Select CS_TRACK_HW_ALT_V2 below with it. What it changes here: Blue
//  and Gold are real buttons on gp14/gp15, so the factory reset gesture runs at boot (see "Blue/Gold
//  buttons" below). With both lines commented out, the build is for the v3.0 Node board with a track
//  daughter card, the development bench: then set CDI.xml's <hardwareVersion> back to "3.0" too (see
//  the next block). CS_BOARD_INT_V2 is the next spin, KiCad RPiPico_CS_int_v2 (built by JLCPCB,
//  arrived 2026-12-16; int_v2_bringup.md): int_v1 plus the RailCom detector read at ground level,
//  whose direction output RC_DIR is on gp15 (the Gold button's pin, its LED removed; see
//  RAILCOM_DIR_PIN below). All said here of int_v1 holds for it. Selected since 2026-12-17
//  (int_v2_bringup.md B0). Select one of the two at most, and CDI.xml's <hardwareVersion> with it.
// --------------------------------------------
// #define CS_BOARD_INT_V1
#define CS_BOARD_INT_V2

// --------------------------------------------
//  SNIP hardware_version (LCC_NODE_STANDARD.md §7.3) -- derived from the board selected above, not
//  hand-typed, so openlcb_user_config.c's .snip.hardware_version and the firmware's identity marker
//  (hw=) can never disagree with the board actually targeted. The integrated boards are named as their
//  KiCad projects are (the user, 2026-11-22: "int_v1"). CDI.xml's <hardwareVersion> mirrors it and
//  holds one value, so selecting another board means changing it there too, then
//  `py tools/check_cdi.py --fix-array`, which reads the selection above and checks the two agree.
// --------------------------------------------
#if defined(CS_BOARD_INT_V1)
  #define BOARD_HARDWARE_VERSION_STR "int_v1"
#elif defined(CS_BOARD_INT_V2)
  #define BOARD_HARDWARE_VERSION_STR "int_v2"
#else
  #define BOARD_HARDWARE_VERSION_STR "3.0"        // the v3.0 Node board
#endif

// --------------------------------------------
//  Track driver hardware variant (Phase 5, 2026-09-21) -- select ONE. It fixes the
//  current-sense scaling and the drivers' own current limits, which the short-circuit
//  protection (callbacks_protect.*) and the service-track ACK detection are built on.
//  board_configs/CommandStationTrackHw.h explains each variant and derives everything
//  from it; another board only needs its line uncommented here -- and then the build
//  stops until the CDI's trip-current range says what that board can do (the 5 A alt
//  board also needs its real R_IPROPI confirmed in that header).
// --------------------------------------------
// #define CS_TRACK_HW_V1C       // RPiPico_CommandStation_daugher_v1C (built): Pololu carriers, main ITRIP ~2.94 A
// #define CS_TRACK_HW_ALT_3A    // RPiPico_CS_alt as designed 2026-09-13: on-board drivers, main ITRIP 3.0 A
// #define CS_TRACK_HW_ALT_5A    // RPiPico_CS_alt with a 5 A main driver (R_IPROPI 1k43): not built yet
#define CS_TRACK_HW_ALT_V2       // RPiPico_CS_alt_v2 (2026-09-28): DRV8701E + external FETs, 8 A: built 2026-10-27 (alt_v2_bringup.md)
#include "board_configs/CommandStationTrackHw.h"

// --------------------------------------------
//  Diagnostics build (2026-09-21) -- leave commented out for normal use.
//  The bench tools added while chasing the bad ops-mode CV reads: the 58 us DCC tick's run time and
//  jitter (`timing`), per-cutout RailCom records with the raw bytes and the timer lateness (`rcraw`),
//  POM traces (`pomtrace`), and the switches that A/B the choices (`msample`, `pomstrict`,
//  `pomrepeat`, `rcframe`). They cost ISR time on every tick and every cutout and some RAM, and
//  `msample off` blinds the short circuit protection, so a normal build leaves them out. What they
//  were built to observe stays in every build: the RailCom frame check, the strict POM reply rule
//  and the exact packet tagging it needs. Uncomment to build the tools in (or pass
//  -DCS_COMPILE_DIAGNOSTICS to the compiler); the boot banner says when it is on.
// --------------------------------------------
// #define CS_COMPILE_DIAGNOSTICS

// --------------------------------------------
//  Hardware watchdog (Phase 5c, 2026-09-21) -- see src/application_callbacks/callbacks_watchdog.h.
//  Milliseconds a core may stay away from its loop before the chip is reset. It is fed only while
//  BOTH cores keep running, so a hang on either one resets the board: the track drivers drop to sleep
//  (the pull-downs on their inputs) and the station comes back up with the main track OFF and an
//  Emergency Off announced. 0 = no watchdog (a bench aid). Keep it well above the longest legitimate
//  stall: a USB serial write can block for up to a second when the host stops reading, an EEPROM
//  write takes about 10 ms.
// --------------------------------------------
#define CS_WATCHDOG_TIMEOUT_MS   3000

// --------------------------------------------
//  The station's own WiFi access point (Phase 17c, a Pico 2 W build): open when WiFi is On with
//  no network name stored (a new or factory-reset station), or when Access Point is chosen. Its
//  network is named after the station (lcc-cs- and the last six hex digits of the node ID, as its
//  mDNS name); this is its password (WPA2: 8 to 63 characters). It is printed in the README and
//  the CDI's WiFi description, so anyone in range who has read them can join (work_plan.md,
//  Phase 17c: the same as anyone on a joined network today, through the hub's port). The station is at
//  CS_WIFI_AP_ADDRESS on it, the core's own default for an access point alone, and gives the
//  devices that join addresses by DHCP. Changing either: say so in CDI.xml and the README too.
// --------------------------------------------
#define CS_WIFI_AP_PASSWORD      "lccstation"
#define CS_WIFI_AP_ADDRESS       192, 168, 42, 1

// --------------------------------------------
//  Non-volatile storage (Phase 4 step 5) -- the v3.0 Node board's I2C EEPROM
//  on Wire1 (gp6/gp7, see board_configs/BoardPins_Node_v30.h), same chip and
//  same block as the sibling nodes' BoardSettings.h (LCC_NODE_STANDARD.md §7).
//
//  I2C EEPROM only, never internal flash: an RP2350 flash erase stalls BOTH
//  cores (code runs from flash), including the 58us DCC bit-timing ISR, and
//  would put a glitch in the track signal. rpi_pico_drivers.cpp refuses to
//  build if USE_INTERNAL_FLASH_STORAGE is defined.
// --------------------------------------------
#define USE_I2C_STORAGE
#define EXTERNAL_EEPROM        // Rob Tillaart's I2C_EEPROM library (installed globally)
#define USE_TILLAART

#define I2C_DEVICESIZE      32768   // 24LC256 -- matches the rest of the fleet
#define STORAGE_ADDR         0x50   // EEPROM's I2C address (A0-A2 grounded)

// Configuration memory size: everything below the 64-byte protected region
// that holds the node identity block and the EEPROM_VERSION marker
// (LCC_NODE_STANDARD.md §7.1). Parenthesized on purpose -- see §7.1 for the
// operator-precedence bug an unparenthesized expression caused in Turntable.
#define CONFIG_MEM_SIZE      (I2C_DEVICESIZE-64)

// Layout version of what config memory holds (src/config/config_mem_layout.h).
// A chip whose stored marker differs from this gets its config rewritten with
// defaults at boot instead of being misread. Bump it whenever CDI.xml's byte
// layout changes.
//
// The high nibble is 0xC ("Command station"), the low nibble is the layout
// revision. The sibling nodes use small plain numbers, so a board that was
// last programmed with one of THEIR firmwares -- these are all the same
// physical board, and this fleet does get re-flashed across projects -- can
// never carry a marker equal to this one and be taken for already-initialized.
#define EEPROM_VERSION       0xC1

// --------------------------------------------
//  IO1 — status/touch display (Phase 7). RA8876/LT7381 SPI1 display +
//  BBCapTouch capacitive touch, matching LCC_RPiPico_Turntable's Combo A
//  wiring (NodeConfig.h) — the touch driver is vendored into
//  src/application_drivers/my_bb_captouch.*. Do not assign anything
//  else to gp8-15.
//
//  The display library is RPiPico-RA8876 (since 2026-10-08; it replaced
//  TFT_eSPI_RA8876 and the unused RA8876_RP2040 wrapper src/DisplayDriver.*).
//  It is an already-installed global Arduino library
//  (C:\GdriveBG\Arduino\libraries\RPiPico-RA8876), included the normal way,
//  not vendored here. Its pins and SPI port are constructor arguments
//  (StatusDisplay.cpp), taken from the defines below, so there is no
//  library-side setup file to keep in step with this sketch.
// --------------------------------------------

#define DISPLAY_SPI_PORT spi1 // pico-sdk SPI instance; the library sets it up itself
#define DISPLAY_SDI      8   // IO1:Pin1 — SPI1 RX  (MISO <- display)
#define DISPLAY_CS       9   // IO1:Pin2
#define DISPLAY_SCK     10   // IO1:Pin3
#define DISPLAY_SDO     11   // IO1:Pin4 — SPI1 TX  (MOSI -> display)
#define DISPLAY_RST     14   // IO1:Pin9 — shared with TOUCH_RST

#define TOUCH_SDA       12   // IO1:Pin7
#define TOUCH_SCL       13   // IO1:Pin8
#define TOUCH_RST       14   // IO1:Pin9 — shared with DISPLAY_RST; StatusDisplay_setup()
                              // re-inits the display right after tp.init() to recover
                              // from this (Turntable's own UserInterface.cpp guards it on
                              // the pin sharing -- see work_plan.md Phase 7).
#define TOUCH_INT       -1   // not connected — must be -1, not a real pin
                              // number: my_bb_captouch.cpp checks "_iINT != -1"
#define TOUCH_WIRE      Wire // I2C0 — separate from Wire1/I2C1 (EEPROM)

// Confirmed 2026-09-22 against LCC_RPiPico_Turntable's NodeConfig.h Combo A block
// (TURNTABLE_BREAKOUT_SPI_TMC2209 -- the RA8876/LT7381 SPI combo this node actually uses;
// Turntable's own *active* build uses the unrelated parallel SSD1963 Combo B instead, whose
// 800x480 geometry does NOT apply here -- see work_plan.md Phase 7 for the full mix-up trail).
#define HRES           1024
#define VRES            600
#define ROTATION          0
#define TOUCH_ROTATION  180

// Whether StatusDisplay_setup()/_run() are called at all (BoardSettings.h, not a runtime
// choice). Default ON. Since 2026-10-02 a board without a display does not need this OFF: the
// display library gives up after 3 s when no panel answers and the station runs headless
// (StatusDisplay.cpp). The history below is why that mattered.
//
// Why this needed its own switch, not just "let it fail gracefully": TFT_eSPI's tft.init() for
// this driver mode was void and HUNG (never returned) if the panel did not answer, and
// StatusDisplay_setup() has to run from setup() -- Core 0's straight-line init, before loop()
// starts and before OpenLcbConfig_run() ever gets called for the first time. A hang there
// therefore does not just lose the screen, it holds the WHOLE node off the LCC bus (no alias
// allocation, nothing) until Core 1's watchdog (CS_WATCHDOG_TIMEOUT_MS, callbacks_watchdog.h)
// notices Core 0's heartbeat stopped and resets the chip -- which then hangs again at the same
// place, forever, on a board with no display fitted. Not solved with a pre-probe here (would
// need to read the RA8876/LT7381 at a lower level than this library exposes); this flag is the
// blunt-but-effective way to keep a screenless board from being stuck in that reboot loop.
#define STATUS_DISPLAY_ENABLED

// --------------------------------------------
//  Blue/Gold buttons and the factory reset gesture (LCC_NODE_STANDARD.md §7.2; 2026-10-10)
//
//  v3.0 Node board (in use): its buttons are on gp5/gp28, which this node uses for MAIN_nFAULT and
//  SVC_CS -- both can read low at boot -- so the gesture is left out (no CS_HAS_RESET_BUTTONS).
//  BLUE/GOLD_BUTTON_PIN keep BoardPins_Node_v30.h's 5/28 there, but nothing reads them. The CDI's
//  Reset Control and the console's `factoryreset` do the job. gp15 (IO1:Pin10) is spare.
//
//  Integrated board (CS_BOARD_INT_V1, and _V2): the buttons moved to gp14/gp15 so the gesture can run.
//  Blue is SW302 through solder jumper JP310, on gp14 together with DISPLAY_RST; Gold is SW303
//  through JP305 on gp15. Both jumpers ship bridged. The gesture reads them first thing in setup(),
//  before StatusDisplay_setup() (last in setup()) takes gp14 for the display. gp15's other options,
//  the backlight (JP334) and the touch interrupt (JP335), ship open, so TOUCH_INT stays -1. On int_v2
//  they must stay open: gp15 is RC_DIR there once the gesture has been read.
// --------------------------------------------
#if defined(CS_BOARD_INT_V1) && defined(CS_BOARD_INT_V2)
  #error "Select one integrated board at most: CS_BOARD_INT_V1 or CS_BOARD_INT_V2"
#endif
#if defined(CS_BOARD_INT_V1) || defined(CS_BOARD_INT_V2)
  #if !defined(CS_TRACK_HW_ALT_V2)
    #error "The integrated board carries alt v2's track hardware: select CS_TRACK_HW_ALT_V2 as well"
  #endif
  // The integrated board is built only with a Pico 2 W (work_plan.md Phase 17, decision 8): a plain
  // Pico 2 image would leave it without WiFi, its hub and its web page. The core defines this for
  // the IDE's "Raspberry Pi Pico 2 W" board only.
  #if !defined(PICO_CYW43_SUPPORTED)
    #error "The integrated board is built with a Pico 2 W: choose Tools > Board > \"Raspberry Pi Pico 2 W\""
  #endif
  #undef  BLUE_BUTTON_PIN
  #undef  GOLD_BUTTON_PIN
  #define BLUE_BUTTON_PIN   14   // shared with DISPLAY_RST / TOUCH_RST
  #define GOLD_BUTTON_PIN   15
  #define CS_HAS_RESET_BUTTONS
#endif

// --------------------------------------------
//  Main track — DRV8874 (PH/EN mode) on IO2's first 4 pins.
// --------------------------------------------
#define MAIN_PHASE     20   // IO2:Pin7 — DCC bit signal (timer/encoder toggles)
#define MAIN_ENABLE    21   // IO2:Pin8 — RailCom cutout (EN low = brake: both outputs to GND, not high-Z)
#define MAIN_nSLEEP    22   // IO2:Pin9 — track power on/off
#define MAIN_nFAULT     5   // IO2:Pin10 — fault input (the v3.0 board's Blue button pin, unused as one here; see Blue/Gold above)

// --------------------------------------------
//  Service (programming) track — independent second DCC channel, per
//  dcc_application_command_station_service_track.h's own timer/encoder
//  interface. IC choice (DRV8874 again, or a smaller/current-limited part)
//  is a Phase 2 decision — pin roles are fixed regardless of which IC lands
//  here. IO2 is now fully used (main + service track, 8 of 8 signal pins).
// --------------------------------------------
#define SVC_PHASE      16   // IO2:Pin1
#define SVC_ENABLE     17   // IO2:Pin2
#define SVC_nSLEEP     18   // IO2:Pin3
#define SVC_nFAULT     19   // IO2:Pin4

// --------------------------------------------
//  RailCom detector — opto-isolated, one global Channel 2 detector.
//  UART RX remapped in software (Serial2.setRX()), same pattern already used
//  for SPI1 remapping in LCC_RPiPico_Turntable/UserInterface.cpp.
//
//  gp27, not gp28 — corrected 2026-08-23. gp28 is NOT a valid UART0 RX pin
//  on the installed arduino-pico core (6.0.0): SerialUART.cpp's own setRX()
//  validity table has gp28 in UART0's *TX* set, not RX (it would panic at
//  runtime the first time RAILCOM_UART.setRX(RAILCOM_RX_PIN) actually ran —
//  caught before that call was ever written, RailCom detector is still
//  schematic-only). gp27 IS a valid RX pin, but only for UART1
//  (Serial2), not UART0 — hence the UART change below too, not just the pin
//  number. See pin_map_and_interfaces.md for the full pin-table reasoning.
// --------------------------------------------
#define RAILCOM_RX_PIN  27  // IO3:Pin2 — Serial2 (UART1) RX, remapped here
#define RAILCOM_UART   Serial2
#define RAILCOM_UART_HW uart1   // the hardware instance behind RAILCOM_UART: the driver reads its FIFO directly (must match)

// int_v2 only (2026-11-13): the detector's direction output RC_DIR, low while a reply's current runs
// from KIN to KOUT through R4, never for current the other way (KiCad RPiPico_CS_int_v2, RailCom
// Detector sheet; command_station_design.md, "Next spin: read R4 at ground level in the cutout").
// It is the Gold button's pin at boot, so the driver takes it only after the Blue+Gold check
// (RP2350DccDriver_railcom_dir_initialize(), from setup()). A PWM slice counts its falling edges in
// each RailCom window, so it must be an odd pin (a slice's B input). Undefined: orientation unknown.
// The driver and presence code that read it were written 2026-11-13 (rp2350_dcc_driver.cpp,
// callbacks_presence.cpp) and compiled for int_v2 2026-12-16; not yet run on a board.
#if defined(CS_BOARD_INT_V2)
#define RAILCOM_DIR_PIN 15
  #if RAILCOM_DIR_PIN != GOLD_BUTTON_PIN
    #error "RAILCOM_DIR_PIN moved off the Gold button: check the order in setup() and the note above"
  #endif
#endif

// --------------------------------------------
//  Current sense — IO3 analog header (gp26/gp28 are true ADC pins; gp27
//  moved to RailCom RX above, service track current sense moved to gp28 to
//  make room — see note above)
// --------------------------------------------
#define MAIN_CS_PIN    26   // IO3:Pin1 (ADC0) — main track DRV8874 current sense
#define SVC_CS_PIN     28   // IO3:Pin5 (ADC2) — service track current sense (the v3.0 board's Gold button pin, unused as one here; see Blue/Gold above)

// IO3 is now fully used (CS x2 + RailCom RX = 3 of 3 usable signal pins;
// Pin3/4 are AGND/VREF, not GPIO).

// --------------------------------------------
//  No dedicated indicator LEDs. Power/short/RailCom-activity status shows on
//  the future IO1 display instead — see pin_map_and_interfaces.md. Revisit
//  only if the display plan changes.
// --------------------------------------------

#endif  // BOARDSETTINGS_H
