# DRV8874 Wiring — Main Track (Phase 1)

Concrete wiring for *this* board, using the actual pin assignments from
`BoardSettings.h`. Circuit topology/rationale (PH/EN mode, why) is covered in
`command_station_design.md` — this doc is the physical hookup list for Phase
1's bring-up. Service track booster wiring is the same shape, deferred to
Phase 2.

**Pin map revised** since Phase 1 was first written — main track moved off
IO1 onto IO2 to keep IO1 free for a future display. See
`pin_map_and_interfaces.md` for why. Nothing physically wired yet (per
work_plan.md's Phase 1 status), so this is a documentation update, not a
rework.

## DRV8874 (Pololu breakout) → v3.0 Node board, IO2 connector

| DRV8874 pin | Node board pin | IO2 IDC position |
|---|---|---|
| `PHASE` | gp20 (`MAIN_PHASE`) | Pin 7 |
| `ENABLE` | gp21 (`MAIN_ENABLE`) | Pin 8 |
| `nSLEEP` | gp22 (`MAIN_nSLEEP`) | Pin 9 |
| `nFAULT` | gp5 (`MAIN_nFAULT`) | Pin 10 (shared w/ Blue Button — no button function on this node) |

IO2:Pin1-4 (gp16-19) carry the service track's equivalent signals (Phase 2) —
IO2 is fully used by the two boosters together, 8 of 8 signal pins.

`CS` (current sense) is on **IO3** (gp26, `MAIN_CS_PIN`), since gp26/27 are
the RP2040/RP2350's true ADC-capable pins. Not read by firmware yet
(Phase 2/5); wire it now while the board's on the bench so it doesn't need
re-opening later. RailCom RX also lands on IO3 (gp27, corrected 2026-08-23 — was gp28, see
pin_map_and_interfaces.md) — not a DRV8874 connection, that's the opto
detector's output (Phase 3).

**IO1 (gp8-15) carries nothing for this booster** — it's reserved entirely
for a future status/touch display. Don't route DRV8874 or RailCom wiring
through it.

## DRV8874 pins not on any connector (wire directly)

| DRV8874 pin | Connects to | Note |
|---|---|---|
| `VIN` | Track-bus power (+) | Motor supply, not board 3.3V/5V |
| `GND` | Track-bus power (−) | Common with board GND |
| `VM` | Not connected | Per `command_station_design.md` |
| `VREF` | Not connected | Per `command_station_design.md` |
| `IMODE` | Tie to a fixed level (GND or 3.3V per the current-sense gain you want — see DRV8874 datasheet Table 2) | Not GPIO-driven |
| `PMODE` | Tie to a fixed level — **GND**, confirmed working (selects PWM scheme) | Not GPIO-driven — easy to miss, see pitfall below |
| `OUT1` | Track rail, via the RailCom detector's DCC In/Out in series (see `command_station_design.md` / `railcom_detector_front_end.svg`) | Not populated until Phase 3 — direct-wire to the rail for Phase 1 bring-up, re-route through the detector when it's built |
| `OUT2` | Other track rail, direct | |

**Phase 1 bring-up note**: since the RailCom detector isn't built yet, wire
`OUT1` straight to the rail for now rather than waiting on Phase 3's board —
just remember to re-route it through the detector's DCC In/Out later rather
than leaving it direct-wired permanently.

## Real Pololu #4035 physical pinout — confirmed 2026-08-19

The schematic symbol models this part as one flat 1–13 pin run; the real
board is **two separate 7-pin headers**, checked directly against a photo of
the actual board's back silkscreen plus Pololu's own published schematic
(not the earlier unverified assumption):

| Header A (VM row) | Header B (VIN row) |
|---|---|
| 1 = `VM` | 1 = `VIN` |
| 2 = `EN`/`IN1` | 2 = `OUT1` |
| 3 = `PH`/`IN2` | 3 = `OUT2` |
| 4 = `PMODE` | 4 = `IMODE` |
| 5 = `nSLEEP` | 5 = `nFAULT` |
| 6 = `VREF` | 6 = `CS` |
| 7 = `GND` | 7 = `GND` |

The pin *names* used throughout this doc and the schematic already match the
real board's own silkscreen text, so none of the hookups above change — this
only matters once a real footprint gets assigned for PCB layout (the
schematic's internal pin numbers still need correcting then). One real
consequence for hand-wiring now, though: **the real board has two separate
GND pads** (one per header), not the single `GND` this doc/schematic models
— connect both when wiring by hand, even though they're almost certainly
tied together internally on the Pololu board.

## No indicator LEDs on this board

The original Phase 1 plan had 3 dedicated indicator LEDs (power/short/
RailCom-activity). Those were dropped when IO1 was reserved for a display —
see `pin_map_and_interfaces.md`'s "Future: status display" section. Status
shows on the display instead, once it exists; nothing to wire for it now.

## Validation checklist (work_plan.md Phase 1)

1. Power the DRV8874's `VIN`/`GND` from a bench supply (not full track
   voltage yet — a few volts is enough to see the waveform).
2. Flash `LCC_RPiPico_CommandStation.ino`. It calls
   `DccApplicationCommandStationMainTrack_power_on()` on boot, which asserts
   `nSLEEP` and starts the scheduler transmitting continuous idle packets
   (0xFF 0x00 0xFF) — confirmed from `dcc_application_command_station_packet.h`
   that this happens automatically with no traffic queued, so there's a signal
   to check without writing any test-packet code.
3. Scope `OUT1`/`OUT2` (or `PHASE` directly on the logic side): confirm
   58µs high / 58µs low for a '1' bit, **116µs high/low for a '0' bit** (not
   100µs — see below for why), and that the idle packet's byte pattern (0xFF
   preamble, 0x00, 0xFF, XOR checksum) is recognizable in the bit stream.
   **Confirmed on real hardware** (2026-08): '1' bits measured exactly 58/58µs.
   **Confirmed again through the actual DRV8874** (2026-08-20), not just the
   bare GPIO pin — see the pitfall below before repeating this on Service
   Track or the Repeater's DRV8874.

   **Pitfall hit during bring-up, worth avoiding next time**: `OUT1`/`OUT2`
   read as flat noise even with `nSLEEP`/`EN` both correctly at 3.3V — caused
   by `VIN` accidentally being fed from the board's own 3.3V logic rail
   instead of a real motor supply. The DRV8874's operating range is
   **4.5–37V**; 3.3V is below that and likely parks the chip in undervoltage
   lockout, which can leave a fault latched even after `VIN` is corrected —
   if this happens, toggle `nSLEEP` low-then-high (or fully power-cycle
   `VIN`) to clear it. `nFAULT` is open-drain with no onboard pull-up on this
   carrier, so a floating multimeter reading on it (e.g. ~2V, neither rail)
   isn't a reliable fault indicator — don't trust it without a pull-up.

   **Second pitfall hit during full-board bring-up (2026-08-25), worth
   checking on Repeater's DRV8874 before wiring it up**: `OUT2` showed a
   clean square wave but `OUT1` sat flat high, on **two different physical
   DRV8874 chips** in the identical breadboard wiring — a chip swap
   producing the same symptom pointed away from a damaged part from the
   start. Ruled out in order before finding it: `MAIN_PHASE`/`MAIN_ENABLE`
   both clean at the chip's own pins (not just at the Pico); `nFAULT` reads
   a floating ~2.2V with no pull-up (see above, not reliable) but a clean
   3.3V (no fault) once a pull-up is added *and* `MAIN_nFAULT`/gp5 is
   disconnected (gp5 was itself loading the line while connected — a
   separate, still-open firmware issue: that pin should be a pure input
   when reading `nFAULT`, not something that loads the line); no short
   found from `OUT1` to any other driver pin or to any power rail; carrier
   orientation confirmed correct against Pololu's own silkscreen. **Actual
   cause**: `PMODE` was left floating — it's not GPIO-driven and has no
   checklist item tying it to the Pico, so it's easy to skip entirely while
   wiring the pins that *do* connect to the Pico. A floating `PMODE` leaves
   the chip's PH/EN-vs-PWM interpretation undefined, which produces a
   symptom that looks exactly like a hardware fault (consistent, reproducible,
   survives a chip swap) without ever showing up as a short. **Fix: tie
   `PMODE` to GND.** Confirmed on hardware — both `OUT1` and `OUT2` show
   correct square waves once `PMODE` is grounded. Service Track's `PMODE`
   was apparently wired correctly already (its outputs were fine from the
   start); worth explicitly checking Repeater's `PMODE` connection before
   assuming it's fine there too.

   The 116µs zero-bit half-period is intentional, not a bug — confirmed
   directly from `src/dcc/dcc_bit_encoder.c`'s tick-counting logic: the
   shared timer ticks every 58µs regardless of bit value; a '1' toggles every
   tick (1×58=58µs half-period), a '0' toggles every second tick
   (2×58=116µs half-period). NMRA S-9.1 only requires a '0' half-period
   ≥95µs with a generous legal range above that — 116µs is comfortably
   spec-legal, just not equal to the "100µs nominal" figure quoted by habit.
4. Timer implementation is `add_repeating_timer_us()` in
   `src/rp2350_dcc_driver.cpp` — see that file's `_dcc_shared_timer_callback`
   for why (the original raw `hardware_alarm_set_target` re-arm pattern
   claimed a valid alarm and ran without crashing, but the IRQ silently never
   fired on real hardware — root cause not pinned down, this was the
   documented fallback and it worked).
