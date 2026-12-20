# int_v3 pin map (draft): an RP2350B and an RM2 in place of the Pico 2 W

Draft, 2026-12-19 (the user asked for it). Nothing is in KiCad and nothing is decided. It answers one
question: if the board carries an RP2350B (QFN-80, 48 GPIOs, 8 ADC inputs) and Raspberry Pi's Radio
Module 2 instead of a Pico 2 W, where does each signal go?

Sources:
- int_v2's netlist, exported from `RPiPico_CS_int_v2` on 2026-12-19 (`kicad-cli sch export netlist`);
- `BoardSettings.h`;
- arduino-pico 6.5.0 as installed (UART pin tables, the PWM slice macro, `ADC_BASE_PIN`, the board
  definitions);
- the RM2 datasheet (RP-008943-DS-7, Tables 1 and 2);
- KiCad 10's `MCU_RaspberryPi:RP2350B` symbol for the QFN-80 pin numbers. Check them against Raspberry
  Pi's datasheet before routing.

## What it does

- **Every pin int_v2 shares gets a pin of its own:** gp14 (Blue, `DISPLAY_RST`, `TOUCH_RST`), gp15 (Gold,
  RC_DIR), gp28 (`SVC_CS` or `VM_SENSE` through U120), gp22 (`MAIN_nSLEEP` and the fan).
- **gp0-22 and gp27 keep their numbers**, so the DCC, CAN, EEPROM, display and RailCom code paths do not
  change.
- **New:** the repeater's nFAULT, IPROPI and its own sleep line, all three refused on int_v2 because "No
  GPIO is spare" (the Board repo's `CHANGELOG.md`, the repeater's PTCs). Also a bridge temperature, the
  LCC bus voltage, an Emergency Off input, the Blue/Gold LEDs again, the touch interrupt, the backlight,
  and a two-pin expansion header.

## The rules it follows

1. **The DCC pins stay in gp0-31.** The driver toggles and reads them with 32-bit mask calls
   (`gpio_xor_mask(1ul << SVC_PHASE)`, `sio_hw->gpio_out & (1ul << SVC_nSLEEP)`), which reach only the
   low bank. `MAIN_*` and `SVC_*` PHASE/ENABLE/nSLEEP stay where they are.
2. **An edge counter needs an odd pin** (a slice's B input) on a slice nothing else uses. Slice =
   `(n >> 1) & 7` below gp32 and `8 + ((n >> 1) & 3)` from gp32 (the SDK's `PWM_GPIO_SLICE_NUM`). The
   RP2350B has slices 8-11 only on gp32-47.
3. **The ADC is on gp40-47 only** (ADC0-7; the SDK's `ADC_BASE_PIN` is 40 on the B). gp26-29 are digital
   pins there. The ADC pins are not 5 V tolerant.
4. **The RM2 sits on the Pico 2 W's pins** (gp23, 24, 25, 29), and the PSRAM chip select on gp47. That is
   arduino-pico's "Pimoroni PicoPlus2W" board (an RP2350B with an RM2, 16 MB flash). Its build flags
   define `PICO_CYW43_SUPPORTED`, and its SDK header puts the radio on those pins and PSRAM on 47. So this
   board builds with no core variant of its own. Other radio pins work too, but then they need a
   `PICO_CYW43_PINOUT` board entry.
5. **A UART receive pin comes from the core's RP2350B tables.** UART0 RX: 1, 3, 13, 15, 17, 19, 29, 31,
   33, 35, 45, 47. UART1 RX: 5, 7, 9, 11, 21, 23, 25, 27, 37, 39, 41, 43.
6. **At reset every GPIO is an input with its pull-down on.** int_v1 measured about 50 kΩ (its
   bring-up). So every output whose idle state matters has its own resistor, and no input relies on the
   internal pull-down. RP2350-E9 made internal pull-downs unreliable on A2 silicon; the A4 stepping
   fixed it. Buy A4.

## The map

QFN = the package pin (KiCad's RP2350B symbol). "As int_v2" means the same pin and the same net.

| GPIO | QFN | Signal | Kind | On int_v2 | Notes |
|---|---|---|---|---|---|
| 0 | 77 | `MCP2517_SDO` (MISO) | SPI0 | as int_v2 | CAN |
| 1 | 78 | `MCP2517_CS` | SPI0 | as int_v2 | |
| 2 | 79 | `MCP2517_SCK` | SPI0 | as int_v2 | |
| 3 | 80 | `MCP2517_SDI` (MOSI) | SPI0 | as int_v2 | |
| 4 | 1 | `MCP2517_INT` | in | as int_v2 | |
| 5 | 2 | `MAIN_nFAULT` / SNSOUT | in, slice 2 counter | as int_v2 | R207 pull-up, D201 |
| 6 | 3 | EEPROM SDA | I2C1 (Wire1) | as int_v2 | |
| 7 | 4 | EEPROM SCL | I2C1 | as int_v2 | |
| 8 | 6 | `DISPLAY_SDI` | SPI1 RX | as int_v2 | J311 pin 6 |
| 9 | 7 | `DISPLAY_CS` | SPI1 | as int_v2 | J311 pin 5 |
| 10 | 8 | `DISPLAY_SCK` | SPI1 | as int_v2 | J311 pin 8 |
| 11 | 9 | `DISPLAY_SDO` | SPI1 TX | as int_v2 | J311 pin 7 |
| 12 | 11 | `TOUCH_SDA` | I2C0 (Wire) | as int_v2 | J311 pin 34, R316 |
| 13 | 12 | `TOUCH_SCL` | I2C0 | as int_v2 | J311 pin 35, R317 |
| 14 | 13 | `DISPLAY_RST` | out | was also `TOUCH_RST` and Blue | J311 pin 11 only. JP310 goes |
| 15 | 14 | RC_DIR | in, slice 7 counter | was also Gold, JP305/JP334/JP335 | R608 stays (the pull-up). The three jumpers go |
| 16 | 16 | `SVC_PHASE` | out | as int_v2 | |
| 17 | 17 | `SVC_ENABLE` | out | as int_v2 | |
| 18 | 18 | `SVC_nSLEEP` | out | also switched U120 | U120 goes |
| 19 | 19 | `SVC_nFAULT` | in | as int_v2 | R110 pull-up |
| 20 | 20 | `MAIN_PHASE` | out | as int_v2 | also U1 PH |
| 21 | 21 | `MAIN_ENABLE` | out | as int_v2 | also U1 EN, IC601's gate |
| 22 | 22 | `MAIN_nSLEEP` | out | also drove the fan (R406) | R15 pull-down stays |
| 23 | 23 | RM2 WL_ON | out | the Pico 2 W's radio | RM2 pins 12 and 13 |
| 24 | 25 | RM2 data / IRQ | PIO | the Pico 2 W's radio | RM2 pin 5 direct, pin 6 through 470 Ω, pin 10 through 10 kΩ |
| 25 | 26 | RM2 CS | PIO | the Pico 2 W's radio | RM2 pin 9 |
| 26 | 27 | **`ALT_nSLEEP`** | out | was `MAIN_CS` (ADC0) | U1 pin 3, off +3V3. 10k pull-down: the repeater sleeps until the firmware wakes it |
| 27 | 28 | `RAILCOM_RX_PIN` | UART1 RX | as int_v2 | IC601 pin 4 |
| 28 | 36 | **`BLUE_LED`** | out | was `SVC_CS`/`VM_SENSE` via U120 | D312 and its resistor back |
| 29 | 37 | RM2 CLK | PIO | the Pico 2 W's radio | RM2 pin 3 |
| 30 | 38 | **`GOLD_LED`** | out | new | D301 and its resistor back |
| 31 | 39 | **`SPARE_RX`** | UART0 RX | new | to the expansion header |
| 32 | 40 | **`BLUE_BUTTON_PIN`** | in, pull-up | new | SW302 through R312 (1k) |
| 33 | 42 | **`ALT_nFAULT`** | in, slice 8 counter | new | U1 pin 4 (unconnected on int_v2). 10k pull-up, as R110/R207 |
| 34 | 43 | **`FAN_PWM`** | out, slice 9 A | was gp22 | into R406; R407 holds Q401 off at reset |
| 35 | 44 | **`GOLD_BUTTON_PIN`** | in, pull-up | new | SW303 through R310 (1k) |
| 36 | 45 | **`DISPLAY_BL`** | out, slice 10 A | JP334 put it on +VIN or gp15 | J311 pin 14. Pull-down: the backlight stays off until the panel is set up. Check the panel's input first (below) |
| 37 | 46 | **`TOUCH_INT`** | in | JP335 put it on gp15 (shipped open) | J311 pin 33 |
| 38 | 47 | **`TOUCH_RST`** | out | was gp14 | J311 pin 36, split from pin 11 |
| 39 | 48 | **`ESTOP_IN`** | in | new | the front-panel Emergency Off (below) |
| 40 | 49 | **`MAIN_CS`** | ADC0 | was gp26 | R209/C211/D202 node, as now |
| 41 | 52 | **`SVC_CS`** | ADC1 | was gp28, through U120 | R112/C113 node, straight in |
| 42 | 53 | **`VM_SENSE`** | ADC2 | was gp28, through U120 | R120/R121/C120 node, 39.6 V full scale, read at any time |
| 43 | 54 | **`ALT_CS`** | ADC3 | not read on int_v2 | U1's IPROPI, R113 (15.4k)/C114: 7.0 V/A, 3.3 V at U1's 0.47 A limit |
| 44 | 55 | **`BRIDGE_TEMP`** | ADC4 | new | a 10k NTC by D5/D6 (83 °C without a fan in int_v2's B8) |
| 45 | 56 | **`LCC_PWR_SENSE`** | ADC5 | new | VLCC (J303 pin 2, the bus's pin 8) through 100k/9.1k and 100 nF, as R120/R121 |
| 46 | 57 | **`SPARE_ADC`** | ADC6 | new | to the expansion header |
| 47 | 58 | `PSRAM_CS` | QMI CS1 | new | footprint for an 8 MB PSRAM; it may stay empty |

The RM2's own GPIOs (its pins 8, 18 and 17: CYW43 GPIO0, 1 and 2) are free on this module. On the Pico 2 W
they are the LED, the regulator's mode and VBUS sense. GPIO0 could carry a WiFi LED that costs no RP2350
pin: the Pimoroni board's `LED_BUILTIN` (pin 64) is that GPIO. The chip answers only while it is powered,
and only from Core 0. Leave 1 and 2 unconnected.

No GPIO is left over. The two on the expansion header are the reserve.

### PWM slices and peripherals

| Slice | Pins | Use |
|---|---|---|
| 2 | gp5 (B) | `MAIN_nFAULT` chop count (as int_v2) |
| 7 | gp15 (B) | RC_DIR edge count (as int_v2) |
| 8 | gp33 (B) | `ALT_nFAULT` chop count (new) |
| 9 | gp34 (A) | the fan (new) |
| 10 | gp36 (A) | the backlight (new) |
| 0, 1, 3-6, 11 | none | free |

Other pins on the used slices (gp32, gp35, gp37, gp40-45) are plain GPIO or ADC inputs, which the slice
does not touch.

- SPI0: CAN. SPI1: the display. I2C0: touch. I2C1: EEPROM.
- UART1: RailCom. UART0: free, its RX on the expansion header.
- PIO: one state machine for the RM2 (the core's gSPI), 11 free.
- ADC: 7 of 8 inputs. The internal temperature sensor is channel 8.

## Parts by signal

- **The repeater (U1):**
  - nSLEEP (pin 3) moves off +3V3 to gp26, with a 10k pull-down.
  - nFAULT (pin 4) goes to gp33, with a 10k pull-up.
  - IPROPI's existing R113/C114 node goes to gp43.
  - The firmware can then count U1's chopping in 5 ms windows as gp5 does for the main track, and sleep U1
    on a held short at J3 within milliseconds. Today F1/F2 take seconds, with R7/R8 at 1.6-4.3 W each
    meanwhile.
  - **Keep F1/F2:** they still protect when the firmware is wrong or not running.
- **U120 and its decoupling go.** `SVC_CS` and `VM_SENSE` each go to their own ADC pin.
- **The fan:** R406's input moves from gp22 to gp34. Q401, R407, D402, FB402 and C418 stay. The firmware
  can follow `MAIN_nSLEEP` as now, then run the fan by `BRIDGE_TEMP` (with the track off too, while D5/D6
  cool).
- **The display:**
  - J311 pins 11 and 36 become two nets.
  - Pin 33 goes to gp37, pin 14 to gp36. JP310, JP334 and JP335 go.
  - `BRIDGE_TEMP`: a 10k NTC from gp44 to GND, with 10k from ADC_AVDD, so the reading is ratiometric to the
    ADC's reference.
- **The buttons:**
  - SW302/R312 go to gp32, SW303/R310 to gp35, each with the pin's own pull-up as today.
  - The gesture no longer has to run before anything else takes a shared pin.
  - JP305 and JP310 go.
  - D301 and D312 come back, on gp30 and gp28.
- **Emergency Off** (`ESTOP_IN`, gp39): a front-panel connector, 10k pull-up, 1k series and a clamp, since
  it leaves the board on a wire.
- **The expansion header:** gp31 (UART0 RX, for a second RailCom detector or another serial device), gp46
  (ADC6), +3V3, GND.

## What the Pico 2 W provided that the board now needs

Follow Raspberry Pi's "Hardware design with RP2350" minimal RP2350B design for the values and the layout.

- **The RP2350B** (A4 stepping): QFN-80, 10 × 10 mm, 0.4 mm pitch, exposed pad (pin 81, GND). JLC
  assembly; not a hot plate.
- **The core regulator:**
  - the inductor on VREG_LX (pin 63), with VREG_VIN, VREG_AVDD and VREG_PGND (pins 61-65) laid out as the
    guide says;
  - DVDD decoupling (pins 10, 32, 51);
  - IOVDD decoupling at each of pins 5, 15, 24, 29, 41, 50, 60, 76.
- **Flash:** 16 MB QSPI (pins 69-75), close to the chip. The PSRAM shares the QSPI lines, with its chip
  select on gp47 (pin 58, three pins from the corner where the QSPI side begins).
- **A 12 MHz crystal** on XIN/XOUT (pins 30/31).
- **USB** on pins 66/67: a connector, ESD protection and the guide's series resistors. Power is a decision
  (below).
- **BOOTSEL:** a button on QSPI_SS (pin 75), for recovery. Normal updates are over LCC or the web page.
- **RUN** (pin 35): SW301 and J324 as now.
- **SWD** (pins 33/34): a 3-pin header that fits the Raspberry Pi Debug Probe. Unconnected on int_v2.
- **ADC_AVDD** (pin 59): filtered from +3V3.
- **3.3 V:** IC301 (TPS54228, 2 A, from +5V) is now the only 3.3 V supply, since the Pico's own buck goes
  with it. The RM2 takes Vin 3.0-4.8 V and draws 271 mA transmitting (datasheet, 1.1).
- **The RM2:**
  - 14.5 × 16.5 mm, 21 castellated pads at 1.5 mm pitch, hand-solderable if JLC cannot source it.
  - Its antenna end (pins 1 and 21) goes at a board edge. Keep the datasheet's keep-out (its Figure 6) free
    of metal on every layer, with good ground at the pads.
  - In the 7-inch fascia case the board sits behind the display, so keep that edge clear of the panel's
    metal back.
- **Test points** for what was probed at the Pico's labelled pins: KIN, `MAIN_CS`, SNSOUT, RC_DIR
  (int_v2's planned TP601), RX, `VM_SENSE`, `ALT_CS`, `ALT_nFAULT`, and a GND for clips.
- **Mechanical:** no module underneath. The board lies flat (int_v2's B8 needed standoffs and foam for its
  Pico), and the covers lose the clearance under the board.

## Firmware changes this map needs

- **`BoardSettings.h`:**
  - a `CS_BOARD_INT_V3` block with the pins above;
  - an `#error` when `PICO_RP2350A` is set ("choose Tools > Board > Pimoroni PicoPlus2W");
  - `BOARD_HARDWARE_VERSION_STR` "int_v3", and `CDI.xml`'s `<hardwareVersion>` with it, then
    `py tools/check_cdi.py --fix-array`;
  - gp15 is not Gold here, so for this board the `#error` tying `RAILCOM_DIR_PIN` to `GOLD_BUTTON_PIN` and
    the start of RC_DIR after the gesture both go.
- **`src/rp2350_dcc_driver.cpp`:**
  - `SVC_CS_ADC_CHANNEL` and `MAIN_CS_ADC_CHANNEL` use `- 26`. Make them `- ADC_BASE_PIN` (26 on the A, 40
    on the B).
  - The switch-order logic in `RP2350DccDriver_svc_track_power_set()` is for U120 only.
- **The slow channels** (`VM_SENSE`, `ALT_CS`, `BRIDGE_TEMP`, `LCC_PWR_SENSE`) go into the 58 µs tick's
  rotation. The ADC is one peripheral, and the tick on Core 1 owns it.
- **"VM reads only with the programming track off"** in `callbacks_protect.*` and `callbacks_meters.*` goes
  for this board, for example under a `CS_VM_SENSE_SWITCHED` define.
- **`StatusDisplay.cpp`:**
  - The shared-reset recovery is under `#if TOUCH_RST == DISPLAY_RST`, so it drops out by itself.
  - `TOUCH_INT` 37: BBCapTouch reads INT for a CHSC6540 and uses it to sleep and wake a GT911.
  - A GT911 also picks its I2C address from INT's level as reset rises: check that the driver's init still
    finds it.
- **`src/firmware_identity.cpp`:**
  - `FIRMWARE_CHIP` is "pico2w" for any `PICO_CYW43_SUPPORTED` build. This board needs its own value, such
    as "rp2350b-rm2", and `FIRMWARE_BOARD` "cs-int-v3".
  - Then an int_v2 image is refused on it, and the reverse.
- **New code:**
  - the repeater's protection (slice 8's count → `ALT_nSLEEP`) and its meter;
  - the fan;
  - Emergency Off → `CallbacksPower_layout_toggle()`'s off path, through `_publish_state()`;
  - the Blue/Gold LEDs;
  - the LCC bus voltage, on the console and the meters;
  - the bridge temperature: "Temperature monitoring", below.
- **The IDE:** Tools > Board "Pimoroni PicoPlus2W", Flash "16MB (Sketch: 14MB, FS: 2MB)", the menu entry
  that keeps the 2 MB LittleFS the firmware upgrade needs. The core finds the PSRAM's size at boot
  (`psram_detect()`), so an empty footprint does no harm. Check that it reports none.

## Temperature monitoring (the user, 2026-12-20)

int_v2 has no sensor. Nothing watches D5/D6 or the FETs: the DRV8701E's thermal shutdown senses only its
own die. At 8 A without a fan, int_v2's D5 and D6 reached about 83 °C (`int_v2_bringup.md` B8). v3 reads
`BRIDGE_TEMP` and acts on it, as the Booster does with its sensor (the Booster's `work_plan.md`,
"Temperature cut-off").

- **The sensor:** RT801, a 10k NTC from gp44 to GND, with 10k from ADC_AVDD.
  - Its pads are GND and gp44, while D5 and D6 sit on KOUT and KIN, which swing with the bridge (v3's
    netlist). So it goes beside them on ground copper, not on their pads, and reads below them. The v3
    bench measures by how much.
  - B is 3380 K as drawn. LCSC C2889056, named in its description, is 3435 K. The firmware takes B as a
    define, set to the part fitted.
- **Reading it:**
  - In the 58 µs tick's slow rotation, with the other slow channels (above). Core 1 averages the raw
    counts to about one reading a second, and the B equation turns them into °C off the tick.
  - Judged where the short-circuit trip is judged (`callbacks_protect.*`), and cut through the same
    latch, so a thermal trip holds and is announced the way a short is.
  - A reading near either end of the ADC's range is a sensor fault (open or shorted), not a temperature:
    "no reading", `0x8000`, as a booster's status record carries it (`BOOSTER_STATION_PROTOCOL.md`).
- **Settings,** in the CDI, appended (an `EEPROM_VERSION` bump, then `py tools/check_cdi.py --fix-array`):
  - Temperature Warning and Temperature Cut-off, in °C, as the Booster's;
  - Fan On Temperature;
  - four producer events, Thermal Trip, Thermal Clear, Temperature Warning and Temperature Normal, as
    the Booster's CDI has them;
  - the reading itself, read-only, as the Booster's "Temperature (0.1 deg C)".
  - **Defaults come from v3's own 8 A run, not the Booster's 60 °C and 75 °C.** Its sensor reads about
    8 °C below its D5. RT801 sits next to D5/D6, which reached 83 °C on int_v2 at 8 A without a fan, so
    a 75 °C cut-off would trip such a board at full current. The SS10P4s are rated to 150 °C.
- **At or over the cut-off:**
  - the main track goes off, with reason "thermal" on the Status page and in this station's row on the
    Boosters page;
  - Thermal Trip is produced;
  - it stays off until the track is turned on again, which produces Thermal Clear. A reading still at or
    over the cut-off cuts it again. These are the Booster's rules (the user, 2026-11-13).
- **At or over the warning:** Temperature Warning is produced, and Temperature Normal once the reading is
  a few degrees below again.
- **The fan:** on while the main track is on, as on int_v2. Also on at or over the Fan On Temperature with
  the track off, until a few degrees below it, so D5/D6 cool after a trip.
- **Where it shows:**
  - the Status page, beside the track current;
  - this station's row on the Boosters page, where each booster shows its own;
  - the console, in `mcur` or a `temp` of its own;
  - JMRI: the CDI's reading. JMRI's meter manager makes voltage and current meters. Check in its jar
    whether it takes a temperature block before sending one.
- **Decided (the user, 2026-12-20):**
  1. A thermal trip follows the CDI's Trip Scope, as a short does: this district only by default, or the
     whole layout through Emergency Off.
  2. A sensor fault is a warning only, and the track runs on, as on the Booster: this station's main track
     is booster 0 on the Boosters page and in the console, so it behaves as the others do. The warning
     shows wherever the reading does, and the cut-off cannot act until the sensor reads again.
- **v3's bring-up checks it:**
  - an 8 A run with and without the fan: RT801's reading against a thermocouple pasted on D5's pad and
    one beside RT801;
  - the cut-off, set below the reading: the track goes off, Thermal Trip; on again, Thermal Clear;
  - the fan by temperature, with the track off;
  - a sensor fault, RT801 shorted with tweezers, the main track off: "no reading" and the warning, and
    the track still turns on.

## Open decisions (yours)

1. **USB power.** On int_v2, USB alone runs only the Pico. Here, USB could:
   - feed IC301's input alone, not the display, through an ideal diode, with +5V through another. The
     TPS54228 needs 4.5 V, so plain Schottkys are marginal;
   - or carry data only, so the board needs its own supply even to load firmware.

   USB to JMRI stays bench-only either way.
2. **Emergency Off's switch.**
   - Normally closed (a broken wire stops the layout) needs a CDI setting saying a button is fitted;
     otherwise an empty connector would hold the layout off.
   - Normally open needs no setting.
3. **The backlight on a pin** (dark until the panel is set up, dimmable), or wired to +VIN, one of
   JP334's options on int_v2. JP334 is a three-pad jumper drawn open, so check what int_v2 as built has on
   it. A pin needs the panel's pin 14 to take 3.3 V logic. int_v2 offered gp15 for it but never ran that.
4. **The PSRAM:** fitted (room for lwIP's buffers, a larger screen ring, perhaps a whole screen for the web
   page) or a footprint only.
   - PSRAM traffic from Core 0 shares the QMI with Core 1's flash fetches. Measure the DCC edges with it
     busy before relying on it.
5. **What `LCC_PWR_SENSE` reads:**
   - VLCC (the bus, whoever injects), as drawn;
   - or INJ_OUT (only U402's output: it shows U402 has failed even with J303's shunt off).
6. **Pin swaps for the layout.** Any signal marked "out" or "in" without a slice or a peripheral can trade
   places with another such signal, if rules 1-3 hold. The ADC signals can trade among gp40-46.
7. **Temperature monitoring:** decided 2026-12-20 ("Temperature monitoring", above).
