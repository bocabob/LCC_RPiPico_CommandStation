# Phase 0: Pin Map & Interface Mapping

Output of Phase 0 (`work_plan.md`). Pin assignments live in `BoardSettings.h`
(source of truth for the firmware); this doc is the rationale and the
OpenDccCLib interface-struct-to-peripheral mapping that doesn't belong in a
header file.

## Board decision

Built on the **v3.0 generic Node board** — the same physical board as the
other four `LCC_RPiPico_*` nodes — with the DCC boosters and RailCom detector
as its breakout. `board_configs/BoardPins_Node_v30.h` is copied verbatim from
the sibling repos (their own established per-repo-copy convention, not a
shared import).

## Pin map summary (revised — IO1 reserved for a future display)

The original Phase 0 layout put the main track booster + RailCom RX + 3
indicator LEDs on IO1, using all 8 of its signal pins. Once a status/touch
display entered the plan, that became a hard conflict: IO1 (gp8-15) is the
**only SPI1-capable connector** on this board family — every sibling node
with a display (`LCC_RPiPico_Clock_Lights`) uses exactly that pin range for
`DISPLAY_SDI/CS/SCK/SDO` + `TOUCH_MISO/CS` + `DISPLAY_RST`. IO2's and IO3's
spare pins aren't SPI1-capable, so there was no way to keep IO1's original
assignment and add a display later — something had to move, not grow.

Reallocated so IO1 is entirely free:

| Connector | Signals | Notes |
|---|---|---|
| Fixed (gp0-4) | CAN (MCP2517FD/SPI0) | Unchanged from every other node |
| Fixed (gp6-7) | I2C1 EEPROM (config memory) | Unchanged — see "Storage" below |
| **IO1 (gp8-15)** | **Reserved, unassigned** | For a future status/touch display — see "Future: status display" below |
| IO2 | Main track PHASE/ENABLE/nSLEEP/nFAULT (gp20/21/22/5), Service track PHASE/ENABLE/nSLEEP/nFAULT (gp16-19) | Full connector used — both tracks fit exactly (4+4=8) |
| IO3 | Main CS (gp26/ADC0), RailCom RX (gp27), Service CS (gp28/ADC2) | Full connector used |

The 3 dedicated indicator LEDs from the original layout are gone entirely,
not relocated — see "Future: status display" for why.

Full definitions in `BoardSettings.h`.

## Why two independent DCC channels, not one relay-switched output

`dcc_application_command_station_main_track.h` and
`dcc_application_command_station_service_track.h` each carry their **own**
`timer_start`/`timer_stop`/`encoder_start`/`encoder_stop` in their interface
structs — OpenDccCLib's architecture assumes main and service track are two
independent DCC-generation instances, not one physical output multiplexed
behind a relay. Fighting that (faking two logical channels sharing one H-
bridge) would mean working against the library's own model. Two independent
booster outputs is the design that matches the interface as given.

This resolves the "dedicated vs. relay-switched" open item from
`work_plan.md` Phase 2 in favor of **dedicated**. The specific IC for the
service-track booster (same DRV8874 as main, or a smaller current-limited
part more typical of programming tracks) is still open — pin roles above are
fixed regardless of which IC lands there.

## Why RailCom RX is a remapped UART pin, not a fixed peripheral pin

Arduino-Pico lets any UART's RX/TX be remapped to an alternate GPIO via
`setRX()` — the same technique already used in this node family for
SPI1 remapping (`LCC_RPiPico_Turntable/UserInterface.cpp`:
`SPI1.setTX(DISPLAY_SDO)`, `SPI1.setSCK(DISPLAY_SCK)`). RailCom RX uses
`Serial2` (UART1) remapped to gp27 (IO3:Pin2) via
`RAILCOM_UART.setRX(RAILCOM_RX_PIN)` at init. `Serial` (USB CDC) is
unrelated to either physical UART and needs no pin budget at all, so
there's no conflict with the debug/CLI console the other nodes already use
over `Serial`.

**Corrected 2026-08-23 — was gp28/`Serial1`(UART0), moved to gp27/`Serial2`
(UART1).** The original assignment was never actually pin-valid: gp28 is
not a UART0 RX pin on the installed arduino-pico core (6.0.0). Checked
directly against `SerialUART.cpp`'s own `setRX()`/`setTX()` pin tables
(RP2350A branch):

- UART0 RX valid set: `{1, 3, 13, 15, 17, 19, 29}`
- UART1 RX valid set: `{5, 7, 9, 11, 21, 23, 25, 27}`

gp28 is in UART0's *TX* set, not RX — `RAILCOM_UART.setRX(RAILCOM_RX_PIN)`
would have panicked the first time it actually ran (`"FATAL: Attempting to
set Serial1.RX to illegal pin 28"`). Caught before that call was ever
written — RailCom Detector is still schematic-only, so nothing broke in
practice. Every other pin in both valid-RX sets was already claimed
elsewhere on this board (gp1/3 → CAN, gp5 → `MAIN_nFAULT`, gp13/17/19 →
touch/service track) except gp27 itself, which was `SVC_CS_PIN` — so the
fix swaps the two: RailCom RX takes gp27 (now on UART1, since gp27 isn't a
UART0 RX candidate), and service track current sense moves to gp28
(ADC2, confirmed a true ADC pin — `rp2350_dcc_driver.cpp`'s
`SVC_CS_ADC_CHANNEL` is already computed as `SVC_CS_PIN - 26`, so it
needed no code change, just the `#define`). gp15 (IO1) was considered and
rejected — also UART0-RX-valid, but IO1 is reserved for a separate display
breakout board and using it here would mean routing a spaghetti connection
across boards for no real benefit once the gp27/gp28 swap covered it
cleanly within IO2/IO3.

## Future: status display (not yet a numbered phase — no display chosen)

**Display/touch chosen**: a 7" capacitive-touch panel from BuyDisplay.com,
electrically compatible with the 10.1" panel from the same family — both are
already on hand. This is the same interface as `LCC_RPiPico_Turntable`'s
**Combo A** (`TURNTABLE_BREAKOUT_SPI_TMC2209` in that repo's `NodeConfig.h` —
currently commented out there since Turntable's active build uses the
unrelated parallel Combo B, but Combo A is proven-working hardware, run
successfully with a 10.1" panel; just too small on-screen for that node's
detailed pages, which is why a 7" is going to this node instead where the
screens will be simpler). Pin roles, taken directly from that combo rather
than guessed:

| IO1 pin | Role | Source |
|---|---|---|
| gp8 | `DISPLAY_SDI` (SPI1 RX) | Turntable `NodeConfig.h` Combo A |
| gp9 | `DISPLAY_CS` | " |
| gp10 | `DISPLAY_SCK` | " |
| gp11 | `DISPLAY_SDO` (SPI1 TX) | " |
| gp12 | `TOUCH_SDA` | " |
| gp13 | `TOUCH_SCL` | " |
| gp14 | `DISPLAY_RST` / `TOUCH_RST` (shared); also the **Blue** button on the integrated board | " |
| gp15 | spare; the **Gold** button on the integrated board | — |

On the integrated board (KiCad `RPiPico_CS_int_v1`, not built) Blue and Gold
moved here from gp5/gp28 so the reset gesture can run at boot: Blue (SW302,
LED D312) reaches gp14 through solder jumper JP310, Gold (SW303, LED D301)
reaches gp15 through JP305; both jumpers ship bridged. gp15's other options,
the display backlight (JP334) and touch interrupt (JP335), ship open.

Driver is RA8876/LT7381-native over SPI1 for the display, and
**`BBCapTouch`** (Larry Bank/BitBank Software, Apache-2.0 — vendored already
in `LCC_RPiPico_Turntable/src/application_drivers/my_bb_captouch.*`) for
touch — a real I2C library (`Wire`, i.e. I2C0, remapped to gp12/13), not a
resistive SPI1-alternate-pin controller the way `LCC_RPiPico_Clock_Lights`'s
XPT2046 is wired. That's a correction from this doc's first draft, which
assumed the Clock_Lights (resistive) pattern before the actual touch
technology was decided — capacitive touch doesn't share the SPI1 bus at all,
it just happens to fit in the same gp12/13 slot. `Wire`/I2C0 isn't used for
anything else on this board (the EEPROM is on `Wire1`/I2C1, gp6/7), so no
bus-sharing question to resolve either.

Dropping the 3 dedicated indicator LEDs (power/short/RailCom-activity) from
the original Phase 0 layout was deliberate, not an oversight — once there's a
status display, three discrete LEDs for exactly the kind of state a screen
shows natively are largely redundant. If the display plan changes (e.g. no
display after all), those 3 LEDs would need new pins found elsewhere; they
weren't preserved anywhere else on the assumption a display is coming.

Still open for whenever this becomes a real phase: the actual screen designs
and periodic-input scope (see `work_plan.md` Phase 7), and which core drives
it. On core placement: Clock_Lights' own convention is "Core 0 runs LCC/CAN
stack and display" — Core 1 is timing-critical for DCC bit generation and
shouldn't run anything that might hold interrupts disabled for an SPI
transfer, so Core 0 (alongside LCC/CAN) is the right home here too, not
Core 1.

## Storage — resolved, no partition plan needed

Earlier planning (see `architecture_decisions.md` history / prior session)
raised a concern about OpenDccCLib's CV storage colliding with OpenLcbCLib's
config memory. Checked directly against source and it doesn't apply here:

- `dcc_cv_storage.h` is gated behind `#ifdef DCC_COMPILE_DECODER` — it's for a
  **decoder** persisting its own CVs. This node is command-station-only and
  never compiles that module in.
- OpenLcbCLib's config memory already lives on the external I2C EEPROM
  (`Wire1`, gp6/7, `RPiPicoDrivers_config_mem_read`/`write`) on every existing
  node — nothing OpenDccCLib does touches that same storage.

No partition plan needed. Reuse the EEPROM config-memory pattern exactly as
the other four nodes already have it.

## Dual-core split

`LCC_NODE_STANDARD.md`'s dual-core contract is already enforced in the
existing driver layer (`RPiPicoDrivers_lock_shared_resources`/
`unlock_shared_resources`) and followed by every sibling node (e.g.
Clock_Lights: "Core 0 runs LCC/CAN stack and display; Core 1 runs NeoPixel
pixel processing"). Following that same shape:

- **Core 0**: LCC/CAN stack (OpenLcbCLib), config memory access, serial CLI.
- **Core 1**: DCC bit-generation timers (main + service track), RailCom
  cutout state machine, RailCom UART receive. All the timing-critical
  OpenDccCLib work stays off the core that's also servicing CAN interrupts
  and config-memory I/O, so LCC traffic can't jitter DCC bit timing.

LCC Traction Protocol commands arriving on Core 0 hand off to Core 1 via the
same shared-resource lock pattern already established, ending at
`DccApplicationCommandStationMainTrack_send_packet`/`add_to_auto_refresh`.

## Not yet decided (carried into later phases)

- Service-track booster IC choice (Phase 2).
- Display/touch controller choice and its own phase number (see "Future:
  status display" above).
- MAIN_nFAULT (gp5) and SVC_CS_PIN (gp28) each share a pin with a v3.0
  board button (Blue, Gold respectively) — no button function is planned on
  this node, but flagging it since it means those physical buttons, if
  populated on the board, aren't available for anything else here.
  **Their LEDs load the pins (found 2026-10-28):** D1 through R18 on gp28
  and D12 through R19 on gp5, to GND. Not seen with v1C, whose gp28 stays
  under 0.4 V. With alt v2, D1 clamps gp28 near 1.8 V (the supply reading
  and the programming track's current), so the bench Node board has R18 and
  R19 removed (2026-10-28, `alt_v2_bringup.md` B3).
  **On the integrated board** (`RPiPico_CS_int_v1`) the buttons are on
  gp14/gp15 instead (see the IO1 table), so the §7.2 reset gesture works
  there. **Done in firmware 2026-10-10:** `CS_BOARD_INT_V1` in
  `BoardSettings.h` sets `BLUE_BUTTON_PIN` 14 and `GOLD_BUTTON_PIN` 15 and
  defines `CS_HAS_RESET_BUTTONS`, which compiles in
  `_check_factory_reset_gesture()` (the `.ino`, first thing in `setup()`).
  On the v3.0 board the gesture is compiled out, because gp5/gp28 are
  MAIN_nFAULT and SVC_CS, which can both read low at boot, and the gesture
  wipes NVM when both stay low for 2 s.
