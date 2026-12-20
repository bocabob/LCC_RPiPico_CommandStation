# RP2040/RP2350 PIO Budget & GPIO Rating Notes

Sourced facts, not inference — cite the primary source (RP2040 datasheet,
`rp2da2`'s own hardware docs) rather than re-deriving these under time pressure.
Relevant any time a node in this family considers combining PIO-heavy
peripherals (NeoPixels, DCC generation, RailCom deserialization) on one chip.

## PIO state-machine budget

- RP2040: 2 PIO peripherals × 4 state machines = **8 SMs total**.
- RP2350 (Pico2): 3 PIO peripherals × 4 state machines = **12 SMs total**.
- Each RailCom detector channel needs **2 SMs** (one to time the Channel 1/2
  cutout window, one to deserialize the UART-format data) — per
  [rp2da2's Hardware.md](https://github.com/redhead-p/rp2da2/blob/main/docs/Hardware.md).

### The instruction-memory trap

SM *count* isn't the only constraint — PIO **instruction memory is shared
per-block** across all 4 SMs in that block (32 instruction slots). DCC signal
generation's PIO program uses "virtually all of PIO 0's memory" per rp2da2's
own docs — meaning it doesn't just occupy 1 of 4 SMs, it **blocks the other 3
SM slots in that block** from being loaded with a different program at all,
even though they're nominally "free."

This is why rp2da2's own reference command station design — on hardware with
SM slots to spare on paper — limits itself to DCC gen (1 SM, ~1 full block's
memory) + **one global RailCom channel only** (Channel 2, 2 SMs), not a full
multi-channel detector on the same chip:

```
Command Station State Machines (rp2da2 reference):
0     DCC generation
1-3   Not available — DCC generation uses virtually all PIO 0 memory
4     Radio (Pico W)
5     NeoPixel (Pico / Pico W)
6     RailCom Channel 2 timing
7     RailCom Channel 2 RX
8     Radio (Pico2 W)
9     NeoPixel (Pico2 / Pico2 W)
```

**Implication for this project — none of this PIO math actually applies to
this command station's implementation.** This section describes `rp2da2`'s
architecture, which was evaluated only as a circuit/technique reference (see
`architecture_decisions.md`) — not what got built. Once OpenDccCLib was
chosen and its actual interface read, both consumers this section warns about
turned out not to use PIO at all here:

- **DCC generation** (main + service track): a shared hardware-alarm timer
  tick (`src/rp2350_dcc_driver.cpp`), per OpenDccCLib's own interface
  (`timer_start(half_bit_period_usec)` + GPIO toggle) — no PIO program, so no
  instruction-memory footprint to block anything.
- **RailCom RX** (one global Channel 2 detector): a real hardware UART
  (`Serial2`/UART1, remapped to gp27 — corrected 2026-08-23, was gp28/
  `Serial1`/UART0, see `pin_map_and_interfaces.md`), per OpenDccCLib's
  `uart_rx_enable`/`uart_rx_disable` cutout-driver contract — no PIO
  deserializer, no SMs spent.

So this command station's actual PIO usage is **zero SMs**, not the 1 (DCC)
+ 2 (RailCom) this section's rp2da2-based reasoning would suggest. The
instruction-memory trap and the 2-SMs-per-channel math remain correct and
relevant for two other things, though: (1) they're what rules out ever
growing local block-occupancy detection on this same chip alongside DCC
generation — keep local detectors on separate nodes (see
`architecture_decisions.md`) — and (2) any future local-detector node would
need real PIO-based multi-channel RailCom reception (it can't get away with
a real UART per channel the way this single-global-channel command station
does), so this math is exactly what that future node's budget planning
should start from.

Also decided during planning: **this node carries no NeoPixel/animation PIO
load at all** (no accessory app code — see README.md), so there's no need to
even budget for it here, unlike the other four `LCC_RPiPico_*` nodes.

### Existing sibling-node PIO usage (for context, not this repo's budget)

Checked directly against the other four nodes' source, since it came up while
scoping this project — **relevant to those repos, not this one**, since this
node runs no NeoPixel/animation code:

| Node | NeoPixel library | PIO block |
|---|---|---|
| PixelLights | `NeoPixelBusLg` (`Rp2040x4Pio1Ws2811Method`) | PIO1, up to 4 strips within that one block |
| Clock_Lights | same as PixelLights | PIO1 |
| Turntable | `NeoPixelConnect` | PIO0 (`NeoPixel_PIO` in `BoardSettings.h`) |
| Roundhouse | `NeoPixelConnect` (current); `NeoPixelBusLg`/PIO1 in `prior/`, superseded | PIO0 |
| Common | none — shared library glue only | n/a |

None of these use PIO for CAN (OpenLcbCLib's CAN transport is SPI-based via
MCP2517FD, not PIO, on every node checked).

## RP2040 GPIO absolute-maximum ratings

Source: official RP2040 datasheet, §5.5.3.1, Table 622 ("Absolute Maximum
Ratings for Digital IO — Standard and Fault Tolerant").

| Parameter | Min | Max |
|---|---|---|
| IOVDD | −0.5V | 3.63V |
| Voltage at IO pin (VPIN) | **−0.5V** | IOVDD + 0.5V (≈3.8V at 3.3V) |

Key points, confirmed directly from the datasheet text:

- **No published clamp/injection current spec.** Unlike parts that explicitly
  rate a safe current into their internal ESD diodes (e.g. STM32), the RP2040
  datasheet gives voltage limits only. Do not assume RP2040 GPIOs can
  informally absorb a current-limited out-of-range excursion the way some
  other MCUs' datasheets explicitly allow — there is nothing in the RP2040
  datasheet sanctioning that.
- **"Fault Tolerant" pins are not negative-voltage tolerant.** FT on RP2040
  specifically means the pin survives up to 3.63V from an external source
  while IOVDD is powered off (backfeed protection) — not extended range during
  normal operation. Standard and FT pins share the same −0.5V floor.

**Why this mattered for this project**: an early RailCom detector front-end
draft (window comparator referenced to ±5V, open-collector output) would have
pulled a GPIO input toward −5V — roughly 4.5V past the absolute floor, with no
margin regardless of series resistance, and no datasheet-sanctioned clamp
current to lean on. See `command_station_design.md` for the resolution (opto-
isolation, not a clamp network) and why that approach was preferred over
patching the voltage-clamp version.
