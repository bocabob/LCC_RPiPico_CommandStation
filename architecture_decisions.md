# Architecture Decisions

Captured from the planning session that scoped this command station. Written as
a record of *why*, not just *what*, so later sessions don't re-litigate settled
questions without new information.

## DCC software base: OpenDccCLib + OpenLcbCLib hybrid

**Decision**: Build on [OpenDccCLib](https://github.com/JimKueneman/OpenDccCLib)
for the DCC protocol engine, paired with [OpenLcbCLib](https://github.com/JimKueneman/OpenLcbCLib)
for LCC. Do not port or adapt [rp2da2](https://github.com/redhead-p/rp2da2)'s
application code.

### Why not rp2da2 (or pico_dcc / pico-cs)

These were the RP2040-community projects surveyed first, since they're the only
ones with working, tested PIO-based DCC/RailCom generation on this exact chip:

- [pico_dcc](https://github.com/redhead-p/pico_dcc) — MicroPython, GPL-3.0, DCC generation only, no RailCom.
- [pico-cs](https://github.com/pico-cs/firmware) — C/C++, GPL-3.0, full command station, no RailCom, no service mode.
- [rp2da2](https://github.com/redhead-p/rp2da2) — MicroPython, GPL-3.0, DCC generation **and** RailCom (both channels, block occupancy), the most complete of the three.

rp2da2 is a genuinely good reference for hardware and PIO technique (see
`command_station_design.md`), but as a software base it has three problems for
this project:

1. **Wrong language.** MicroPython, not C/C++ — doesn't fit the Arduino/C
   toolchain the rest of the node family (and OpenLcbCLib itself) uses.
2. **No service-mode/programming-track support.** None of the three RP2040
   community projects implement direct/paged/register programming-track modes
   — the fiddliest part of the DCC spec, and one this command station needs.
3. **Monolithic, not composable.** rp2da2's PIO-does-everything design bundles
   DCC gen, RailCom, MQTT, and block monitoring together; there's no clean
   seam to pull out just "DCC protocol engine" and drop in OpenLCB instead of
   MQTT. OpenDccCLib is built exactly as a seam — dependency-injection driver
   interface, no networking/transport opinion at all.

License was evaluated too: rp2da2/pico_dcc/pico-cs are GPL-3.0, which would
have forced the whole combined firmware GPL if code were lifted directly (see
git history / prior discussion on BSD vs. GPL implications). Moot now since
OpenDccCLib is BSD-2-Clause, matching OpenLcbCLib exactly — no license tension
either way.

### Why OpenDccCLib fits

- **BSD-2-Clause**, same as OpenLcbCLib. Same author (Jim Kueneman), explicitly
  built as a sister library.
- **Full service-mode support**: direct, paged, and register programming-track
  modes, address detection on the service track. Nothing else surveyed has this.
- **RailCom cutout state machine with exact NMRA timing already implemented**
  — see `dcc_railcom_cutout.h`: DELAY→26µs (tristate H-bridge), SETTLING→80µs
  (enable Rx), CH1→177µs (disable Rx), GAP→193µs (re-enable Rx), CH2→454µs
  (disable Rx, restore bridge).
- Packet scheduler (priority + auto-refresh), CV storage abstraction, fail-safe
  handling, all pure portable C, no dynamic memory, no OS dependency.
- **Every module has a matching `_Test.cxx` unit test.** No other option
  surveyed has test coverage at all.
- Compile-time feature gating (`DCC_COMPILE_RAILCOM`, `DCC_COMPILE_COMMAND_STATION`,
  etc.) — lets Phase 1 (bring-up) build with RailCom/service-mode compiled out.

### The gap: no RP2040/RP2350 driver exists yet

OpenDccCLib has **zero RP2040/Pico example or driver** — the only existing
example targets a TI MSPM0 Launchpad. Its architecture isn't PIO-native either:
the interface structs expect a plain **repeating timer** for bit generation
(`timer_start(half_bit_period_usec)` + GPIO toggle) and, for RailCom, a **real
UART peripheral** enabled/disabled around the cutout window
(`uart_rx_enable`/`uart_rx_disable`) — not a PIO deserializer.

This is workable, not a blocker: a dedicated command station only needs **one
global RailCom channel** (matching rp2da2's own design choice — see
`rp2040_pio_budget_notes.md` for why rp2da2 itself doesn't push past that on a
single chip), and RP2040/RP2350 has 2 real hardware UARTs, so no multiplexing
problem the way MTB-RC's STM32 build had to solve with 8 channels down to 2
UARTs. **Writing the RP2350 driver layer (timer + GPIO + UART callbacks) is
the actual new engineering work this project requires** — see `work_plan.md`
Phase 0–1.

### Hybrid boundary, precisely

- **OpenDccCLib supplies**: packet construction/scheduling, service-mode
  programming logic, RailCom decode + cutout timing state machine, CV storage
  abstraction, fail-safe.
- **This repo supplies**: the RP2350 driver layer implementing OpenDccCLib's
  interface structs (timer, GPIO, UART callbacks), and the analog RailCom
  detector front-end hardware.
- **rp2da2 / RWVro / MTB-RC contribute**: circuit design and PIO-technique
  reference only (see `command_station_design.md`) — no code imported.
- **OpenLcbCLib supplies**: the LCC/CAN stack, reusing the same MCP2517FD/SPI
  driver pattern already proven in the other four nodes' `BasicNode` example.
