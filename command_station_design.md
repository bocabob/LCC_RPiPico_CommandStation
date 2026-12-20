# Command Station Circuit Design

Final circuit designs from the planning session, with sources. Software
architecture is covered separately in `architecture_decisions.md`; this doc is
hardware only.

## Booster: DRV8874 in PH/EN mode

Reference: `rp2da2`'s command station schematic
([docs/cs_hw.png](https://github.com/redhead-p/rp2da2/blob/main/docs/cs_hw.png)),
`docs/Hardware.md`.

DRV8874 on a Pololu breakout, driven in **PH/EN mode** (not IN1/IN2) — this is
the key design choice, since it lets the RailCom cutout be a single-pin
operation:

| Pin | Function |
|---|---|
| VIN / GND | Motor +ve / -ve, from track-bus power |
| `PHASE` | DCC bit signal — PIO/timer toggles this at DCC bit rate |
| `ENABLE` | RailCom cutout — pulling low puts the bridge in **brake** (both low-side MOSFETs on, both outputs driven to GND) without touching PHASE. **Corrected 2026-09-13**: this is NOT high-Z — DRV8874 datasheet (SLVSF66A) Table 3, PH/EN mode: `EN=0 → OUT1=L, OUT2=L, "Brake (Low-Side Slow Decay)"`. High-Z only happens via `nSLEEP`=0, or via IN1=IN2=0 in PWM mode. Brake is exactly what RCN-217 §2.1 requires of a cutout device (disconnect the rails from the supply *and short-circuit them*); the 2×~100mΩ low-side path gives ≈7mV at RailCom's 34mA, inside the spec's 10mV limit |
| `nSLEEP` | Overall track power on/off |
| `nFAULT` | Fault input |
| `CS` | Current sense (ADC) — overcurrent/short detection (Phase 5, `callbacks_protect.h`; scaling per hardware variant in `board_configs/CommandStationTrackHw.h`), also used for service-track ack-pulse detection (Phase 2, built) |
| `IMODE` / `PMODE` | Tied to fixed levels at wiring time (current-sense gain, PWM scheme) — not GPIO-driven |
| `OUT1` | → one rail leg, direct |
| `OUT2` | → other rail leg (routes through the RailCom detector's DCC In/Out in series, see below) — **moved here from OUT1, 2026-09-06, for PCB routing (both are power lines, no electrical difference either way)** |

Rated 2.1A continuous / 2.9A instantaneous on the Pololu carrier; the bare IC
is datasheet-rated up to 6A with adequate copper/thermal design.

**Future PCB-layout consideration (2026-08-21), not for the breadboard
prototype**: when this moves from breadboard (Pololu carriers, THT) to a real
PCB (bare DRV8874 SMD), reconsider two things together, not separately:
1. **Copper/thermal design** — pull TI's actual recommended copper area and
   thermal-via pattern from the datasheet before laying out, rather than just
   "more copper than the carrier board." There's a real target to hit, and
   diminishing returns past it.
2. **Reverse-voltage protection** — the Pololu carrier's `Q1`/`D1`/`R1`
   (N-channel MOSFET + zener gate clamp + pull-up, sitting between `VIN` and
   `VM`) is a carrier-board addition, not a feature of the bare IC — the IC
   itself has only a `VM` pin, no separate `VIN`. Worth including on a direct-
   IC design given hand-wired external DC input is a real reverse-polarity
   risk; one **shared** stage at the board's own DC input (not one per
   DRV8874) covers all three tracks. `STP36NF06L` (already used in Booster,
   already in stock) is a reasonable Q1 candidate — but if Main Track's
   thermal design ends up targeting 6A instead of 2.1A, size Q1 for the new
   combined worst-case current (~6.8A, not ~2.9A), not the original figure.
3. **`PH`/`EN`/`nSLEEP` pull-downs — required, not optional (found
   2026-08-30, real hardware damage on the breadboard prototype)**: `VIN`
   (external track-bus power) stays live across every Pico reset — reflash,
   brownout, watchdog, USB replug, doesn't matter which — but the Pico's
   GPIOs driving these three pins are floating (high-Z, no pull) for the
   whole boot window before firmware configures them. A floating `PH`/`EN`
   on a live H-bridge risks momentary shoot-through; repeated resets with
   `VIN` hot measurably degraded two Pololu carriers in a single day of
   normal firmware-iteration reflashing on the breadboard (one carrier
   fully dead, output-stage-only; a second partially degraded — clean
   switching but couldn't sustain enough current for a real service-track
   ACK response). Fix: a 10kΩ resistor from each of `PH`, `EN`, `nSLEEP` to
   GND, right at each DRV8874 (bare IC or carrier), for **all three**
   instances (main, service, repeater) — cheap insurance a Pico GPIO in
   push-pull mode drives straight through with no effect on normal
   operation. This isn't breadboard-specific: any reset of the logic MCU
   while the power stage stays energized is the same risk on the final
   board, so include these on the real PCB from the start rather than
   treating them as a prototype-only patch.

## Service track booster: DRV8874, actively current-limited

Same IC and breakout as main track (Pololu DRV8874), same PH/EN topology —
but configured differently, since programming track has fundamentally
different requirements than main track: protect the single decoder under
test, and reliably resolve the 60mA ACK-pulse threshold
(`USER_DEFINED_DCC_ACK_THRESHOLD_MA` in `dcc_user_config.h`) rather than just
detecting a dead short. Confirmed directly from the vendored
`src/dcc/dcc_service_mode_common.c` that this needs a genuinely scaled
current reading, not a threshold flag — it does real pulse-width
discrimination (5–7ms ACK window, sampled every 58µs tick) against
`sense_value >= USER_DEFINED_DCC_ACK_THRESHOLD_MA`, so
`current_sense_read()` has to return a value on a consistent,
roughly-mA-proportional scale, unlike OpenDccCLib's own TI reference driver
which gets away with a simplified digital threshold flag.

### Current sense + limit — from the DRV8874 datasheet's own IPROPI formula

TI's DRV8874 datasheet ties the current-sense output and the trip-current
limit together through the *same* resistor:
`ITRIP (A) × A_IPROPI (450 µA/A) = V_VREF / R_IPROPI`.

- **R_IPROPI**: **2.49kΩ — the Pololu DRV8874 carrier's own on-board
  resistor from CS/IPROPI to GND, not a separately-added part.** Corrected
  2026-08-25: the design originally called for a 7.5kΩ resistor added
  externally, on the assumption CS/IPROPI had no other connection to GND —
  it wasn't checked against the carrier's own schematic, which already has
  one there. Confirmed on the bench: with the external 7.5kΩ still
  installed, the pin measured ~1871Ω, matching 7.5k ∥ 2.49k almost exactly.
  Adding any resistor in parallel with the carrier's own 2.49kΩ only lowers
  the effective value (and raises the trip current) — it can't be used to
  raise it further, since 2.49kΩ is the highest effective value this
  carrier can give. **The external resistor has been removed from the
  design entirely.** At the 60mA ACK threshold this now gives ≈67mV on the
  ADC (was incorrectly stated as ≈202mV) — still comfortably resolvable
  against RP2350's ≈0.8mV/count.
- **V_VREF**: **≈0.336V** (corrected from the original ≈1.0V target, to
  account for the much lower effective R_IPROPI above) — sets the
  trip/current-limit point to **≈300mA** with the 2.49kΩ on-board resistor —
  enough for one decoder's normal draw plus the ACK pulse, low enough to
  protect the decoder under test. At the old ≈1.0V VREF with the carrier's
  real 2.49kΩ resistor, the actual trip point would have been ≈1.02A — over
  3x the intended protection threshold, not caught until real hardware
  bring-up.
  **Second correction, 2026-08-25 — the divider itself isn't simple
  either**: the carrier also ties `VREF` to `nSLEEP` through its own
  on-board 10kΩ resistor. Since `nSLEEP` is driven to 3.3V (the same rail
  our own divider comes from) whenever the driver is awake, that 10kΩ is
  electrically just another resistor from `VREF` to 3.3V, in parallel with
  whatever external top resistor is chosen. Found on the bench the same
  way as the `IPROPI` resistor: a divider built from resistors that
  measured correctly still produced a voltage the simple two-resistor
  divider math couldn't explain (573mV measured against 9kΩ/1kΩ, versus
  ≈330mV predicted) — traced to this on-board path (`9kΩ ∥ 10kΩ ≈ 4.74kΩ`
  effective top resistance → ≈575mV, matching the measurement almost
  exactly). This resistor sets a floor: with no external top resistor at
  all, the effective top resistance maxes out at 10kΩ, giving a minimum
  possible VREF of ≈300mV at a 1.00kΩ bottom resistor — everything above
  that needs a *large* external resistor in parallel to pull the effective
  value down, not the modest values calculated before this was found.
  **Corrected top resistor: 75.0kΩ/1.00kΩ** (was 8.87kΩ/1.00kΩ, which
  itself was 2.3kΩ/1kΩ originally) — `75kΩ ∥ 10kΩ ≈ 8.82kΩ` effective →
  VREF ≈336mV, landing back on the ≈300mA target.
- **This is the piece main track deliberately skips** (`VREF` left
  unconnected there, defaulting to max current). Without an active limit,
  the carrier's own 2.49kΩ sense resistor at DRV8874's full rated 2.1A would
  put **≈2.36V** on the ADC pin (recalculated with the corrected resistor
  value) — still worth an active limit for decoder protection even though
  it's no longer past the RP2350's GPIO rating the way the original
  (wrong-resistor) 7V figure suggested.
- IMODE/PMODE tied the same way as main track for now — worth verifying/
  tuning on the bench rather than assumed correct without measurement.
- **Interim vs. real-PCB VREF strategy (decided 2026-08-30)**: DCC-EX's own
  EX-MotorShield8874 (`EX-MotorShield8874/motor-shield.kicad_sch`) ties
  `VRef` straight to a clean 3.3V/5V rail with *no divider at all*, and
  instead picks the external `IPROPI`-to-GND resistor value directly to hit
  their target trip current (`ITRIP = VRef / (A_IPROPI × R_IPROPI)`) — e.g.
  ~2.16kΩ for their ~5A target. That sidesteps the whole divider-vs-carrier-
  parasitic problem above entirely, since there's only one resistor and
  nothing else tied to that node to interact with it. **This is the right
  plan for `RPiPico_CommandStation_daugher_v1`'s real PCB**, where `IPROPI`
  is a freely-chosen external resistor (no carrier default) — landing
  service track's existing ≈300mA target there means `VREF` tied straight
  to 3.3V with `R_IPROPI ≈ 24.4kΩ` (`3.3V / (0.00045 × 0.3A)`), no divider.
  **Does NOT apply while still on Pololu carriers**: their on-board 2.49kΩ
  `IPROPI` resistor is fixed, so VREF-straight-to-rail with that value would
  land ITRIP ≈2.94A — no longer meaningful protection for a decoder under
  test. The current 75.0kΩ/1.00kΩ divider above is already the correct,
  bench-validated interim answer for the carrier and stays as-is until the
  real PCB.
- **Bench-tested against a real decoder, 2026-08-27 through 2026-08-30**:
  the 60mA threshold above was a datasheet-formula estimate, not a measured
  one, and turned out to be far too high for what this decoder/circuit
  actually produces — the real ACK signal is only ~10mA above baseline
  (confirmed by direct scope capture on the filtered `SVC_CS_PIN` node: a
  genuine sustained ~5-5.6ms plateau, not the assumed ~60mA delta). Bench-
  confirmed working values: `USER_DEFINED_DCC_ACK_THRESHOLD_MA` = 25 (was
  60), `USER_DEFINED_DCC_ACK_DROPOUT_TOLERANCE_US` = 232 (was 116), plus a
  0.68µF RC filter cap at `SVC_CS_PIN` (none originally) — none of this
  worked reliably enough on a single-shot basis, so the `.ino`'s
  `read1x`/`write1x` commands add application-level majority-vote/retry
  redundancy on top. Full story: `work_plan.md`'s Phase 2 "ACK regression"
  entry and `svc_track_wiring.md` checklist item 5. Whether these exact
  values transfer to the real PCB (different `IPROPI` resistor, no carrier
  parasitics, possibly a different decoder) is unknown — re-validate on
  real hardware there rather than assuming.
- **Re-validated on the v1C PCB, 2026-09-16 — and the 25mA figure did NOT
  transfer, for a reason that had nothing to do with the PCB.** With a fresh
  carrier, every CV read returned 0 with 20/20 votes and every write failed
  VERIFY: zero ACKs seen. DCC on the service rails was fine, VREF measured
  331.5mV, same known-good decoder. The CS pin idled at 6.2mV ≈ 5.5mA. The
  library's compare is absolute (`sense_value >= USER_DEFINED_DCC_ACK_THRESHOLD_MA`),
  and the DRV8874 datasheet specs IPROPI's low-current accuracy as a fixed
  per-chip offset of ±30mA below 0.4A — so "25mA" only ever worked because
  the August carrier happened to read high; 5.5 + the real ~10mA ACK never
  reaches 25 on this one. **Fix, firmware only (`rp2350_dcc_driver.cpp`,
  library untouched)**: `RP2350DccDriver_svc_current_sense_read()` now
  returns mA *above a tracked idle baseline* (slow track while within +4mA,
  freeze on excursion so an ACK can't lift it, fast relearn after 12ms so it
  can't deadlock), and `USER_DEFINED_DCC_ACK_THRESHOLD_MA` = **6** is now a
  margin above baseline — which is how S-9.2.3 defines an ACK anyway.
  Result on v1C, no hardware change: `read1x 1 20` → 100 with 20/20 votes,
  `write1x` succeeds first attempt. Carrier-independent now.
  **2026-11-24:** the threshold and the +4 mA band are per board since
  (`SVC_ACK_THRESHOLD_MA`, `SVC_ACK_FREEZE_MA` in
  `board_configs/CommandStationTrackHw.h`). v1C keeps 6 and 4. The boards
  with R112's 24.3k (ten times the signal) use 3 and 2: with int_v1's main
  track at 8 A, the bench decoder's ACK was only 5.1-6.0 mA over the idle,
  and 6 mA lost every read (`int_v1_bringup.md` C3-5d).
  **Also found**: the v1C schematic carries only **100nF at `SVC_CS`
  (C7)**, not the 0.68µF above — the fix reached the docs but never the
  schematic. Not the cause here (noise scatters votes, it doesn't produce
  unanimous zeros) but it costs margin; fix C7 → 0.68µF on the next
  revision, and piggyback 0.47–1µF on the built board if reads ever get
  flaky. The alt board (`RPiPico_CS_alt`) already has the equivalent
  (C113 = 68nF against its 24.3kΩ IPROPI resistor, same τ).
  **Corrected 2026-10-28 (alt v2 bench):** the 1.65 ms that 0.68 µF and C113 give is too long.
  - The library accepts an ACK only if the reading stays over the threshold for 4.93-6.96 ms.
    With 1.65 ms, the bench decoder's 10 mA ACK lasted 4.93 ms, the very edge, and reads came
    back NO_ACK.
  - A 60 mA ACK would last about 10 ms and be rejected as over-current.
  - What worked is v1C's as built, 100 nF on 2.49 kΩ = 0.25 ms. So C113 becomes 10 nF (0.24 ms),
    and C7 on v1C stays 100 nF (`work_plan.md`, "To-do and findings, 2026-10-28").

### Pins

Reuses the `SVC_*` pins already reserved in Phase 0 (`BoardSettings.h`):
`SVC_PHASE`/`SVC_ENABLE`/`SVC_nSLEEP`/`SVC_nFAULT` on IO2, `SVC_CS_PIN`
(gp27, ADC1) on IO3. Physical hookup list: `svc_track_wiring.md`.

## RailCom detector front end (opto-isolated)

See [railcom_detector_front_end.svg](railcom_detector_front_end.svg) for the
full diagram. One instance — this command station implements **one global
Channel 2 detector** (POM/command-station-response reads), not per-block local
detection (see `architecture_decisions.md` and `rp2040_pio_budget_notes.md` for
why local detection stays on separate nodes).

### Sense + comparator stage — from MTB-RC

Source: [MTB-RC](https://github.com/kmzbrnoI/mtb-rc) (Horáček & Rybička, Mendel
University, 2024) — built and tested, KiCad schematic/PCB in
[`pcb/dcc.kicad_sch`](https://github.com/kmzbrnoI/mtb-rc/blob/main/pcb/dcc.kicad_sch).
Also cross-referenced against their published paper, "Smart Occupancy Detector
for Model Railroad" (26th International Scientific Conference Economic
Competitiveness and Sustainability, 2024).

- **R1**: 1.5–1.8Ω sense resistor in series with one rail (KIN/KOUT). MTB-RC's
  actual built PCB uses `1R5` (1.5Ω); RWVro's independent design uses 1.8Ω/1W —
  either is fine, size for continuous track current + cooling.
- **D1/D2**: Schottky diode pair, antiparallel across R1, clamps
  |V(KIN−KOUT)| to ≈0.5V. R1 carries full rail current continuously (not
  just RailCom-window current), so this needs a genuinely 3A-continuous
  part, not just a 3A surge rating: **`1N5822`** (3A, 40V, THT DO-201AD) —
  **corrected from an earlier `1N5819` mislabel**, which is actually a
  1A-continuous part (the whole 1N5817/18/19 family is 1A; not available as
  "3A" on Mouser for exactly that reason). MTB-RC's own board and RWVro's
  design cite `1N5819`/`SS34` and `SB120` respectively — the first and third
  are also 1A-continuous parts, so those designs likely lean on Schottky
  diodes' typically-high non-repetitive surge rating (~25A for 8.3ms is
  typical for this diode class) to survive a brief fault until the
  booster's own protection trips, rather than genuine continuous 3A
  handling. `SS34` (3A, 40V, SMC/DO-214AB) is the correct SMD equivalent of
  `1N5822` if going SMD instead.
- **R2**: 1kΩ tap from KOUT into the comparator.
- **Window comparator**: dual comparator (LM339), one section referenced to
  +18.5mV, one to −18.5mV (NMRA S-9.3.2 threshold — MTB-RC's actual built PCB
  uses a tighter ±10.0mV in practice, per its schematic annotation; either
  works, both sit cleanly between the spec's logical-0 current of 30+4/−6mA
  and logical-1 current of ≤±0.1mA). **Correction, 2026-08-17**: confirmed
  directly from MTB-RC's real schematic (`dcc.kicad_sch`, cross-checked via
  its own exported netlist, not guessed) that the LM339 runs off a genuine
  **split +5V/−5V supply** — an `L79L05` negative linear regulator generates
  the −5V rail, not a single +5V/GND supply as this section previously
  implied. The two reference voltages come from **two separate 2-resistor
  dividers**, not one 3-resistor chain: `+5V─100kΩ─REF+─200Ω─GND` and
  `GND─200Ω─REF−─100kΩ─−5V`. The "100kΩ+200Ω+4.7kΩ" figure in the previous
  revision of this note was wrong — the 4.7kΩ is MTB-RC's per-channel
  status-LED resistor, unrelated to the reference network entirely. Not a
  dedicated reference IC either way.
- Output: open-collector, wired-OR of both comparator sections, in UART format
  at 250kbit/s.
- **No pull-up or clamp exists on MTB-RC's board** — verified directly from
  the KiCad schematic and its own annotation ("No pull-ups required. Current
  output."). Their comparator swings toward −5V and relies on the STM32's
  internal ESD clamp + firmware-enabled internal pull-up. **This does not
  transfer to RP2040/RP2350** — see `rp2040_pio_budget_notes.md`'s GPIO
  absolute-max section for why, and the opto-isolation section below for the
  resolution actually used here.

### Isolation stage — from RWVro/DCC_RailCom_Detector

Source: [RWVro/DCC_RailCom_Detector](https://github.com/RWVro/DCC_RailCom_Detector),
specifically `DCC Railcom Detector with Optocouplers.pdf` in that repo.

Rather than clamp the comparator's −5V-referenced output down to something
RP2350-safe, cross the isolation boundary with an optocoupler instead — this
was the deciding factor over a diode-clamp approach:

- Comparator output → 470Ω series resistor → **6N137** high-speed optocoupler
  LED (track-referenced side).
- Optocoupler output side lives entirely on the **Pico's own isolated 3.3V/GND
  domain** — 330Ω pull-up to 3.3V, output feeds a UART RX pin directly. Zero
  shared conductor between the track-referenced comparator domain and the
  RP2350's supply domain.
- Track-side 5V rail is self-generated by rectifying the booster line directly
  (1N4007 pair + linear regulator, per RWVro's design) — no separate supply
  needed for the analog front end, only the isolated/RP2350 side needs 3.3V.

RWVro's own design uses two channels combined through 74HC02N NOR gates before
and after the optocoupler, feeding an ESP32; this project simplifies to the
single global channel needed here and feeds a UART RX pin directly rather than
a PIO deserializer (see `architecture_decisions.md` — OpenDccCLib's RailCom
cutout module expects a real UART, and RP2350 has two to spare for just one
channel).

**Gate stage as actually built (v1C and `RPiPico_CS_alt`, 2026-09):** the
wired-OR was replaced by an active single-gate combine before the opto (each
LM393 section gets its own 10kΩ pull-up, then one SOT-23-5 gate), plus a
second single gate after the opto wired as an inverter, following RCN-217's
Figure 3 and RWVro. **The pre-opto gate must be a NAND (74LVC1G00), not the
NOR first specified** — corrected 2026-09-16 after the built v1C showed
`COMP_OUT` never toggling. Reason: on this board both comparator sections idle
with their open-collector outputs HIGH (section 2: `+`=REF_PLUS, `−`=SENSE;
section 1: `+`=SENSE, `−`=REF_MINUS) and a current excursion pulls *one* of
them LOW; a NOR only changes state when both are low, which cannot happen.
RCN-217/RWVro get away with a NOR because their comparator inputs are wired
the other way round. Polarity through the whole chain with a NAND: idle
(1,1)→0 → opto LED on → VO low → post-opto inverter → RX high (UART mark);
excursion (0,1)→1 → LED off → VO high → RX low. Note the LED is therefore ON
at idle (~7mA continuous from `5V_ANALOG` through 470Ω), which is why the
pre-opto gate is an LVC part (24mA+ sink) rather than HC.

**`RPiPico_CS_alt_v2` (2026-09-30): a digital isolator instead of the opto.**
Suggested on the OpenLCB list by a developer who uses TI's ISO67xx for local
RailCom detectors. U7 is now a **TI ISO6720BDR**: a dual-channel capacitive
isolator, 3 kVrms basic, SOIC-8, with logic levels on both sides. Side 1 runs from
`5V_ANALOG`/`GND_ANALOG`, side 2 from +3V3/GND, and each side has a 100 nF bypass
capacitor (C19, C20).

It does not invert, so the chain changes as follows:
- the combine gate IC1 becomes an **AND (74LVC1G08GV)**, with the same footprint
  and pinout as before;
- R11 (470 Ω), R12 (330 Ω pull-up) and the post-opto inverter IC2 are removed.

Polarity: idle (1,1)→1 → RX high (mark); excursion (0,1)→0 → RX low. This is the
same as before, so the firmware does not change.

Other effects:
- `5V_ANALOG` load drops from ~7 mA (the LED) to 2–3 mA.
- With the track side unpowered, ISO6720 (no "F" suffix) outputs HIGH, so RX sits
  at mark. The opto chain held it low.
- The unused channel's input INB is tied high: TI's supply-current table shows
  less current with the input high than low. OUTB is left open.

The v1C board keeps the 6N137 chain above, and it stays the bench-proven
reference. The ISO6720 stage is unproven until alt v2 is built.

### Next spin: read R4 at ground level in the cutout (planned 2026-11-12)

This comes from comparing Mike Dunston's MRC station (CS v0.81, page 7).
- **What his circuit does:** in the cutout his H-bridge floats its outputs,
  and a FET bridge connects the rails to a sense network at ground. The
  comparators run on 3.3 V with no isolation. Nothing is lost outside the
  cutout, and the receive line stays idle there.
- **Why we can't copy it:** it needs a driver that can float its outputs in
  the cutout. The DRV8701E (PH/EN) can only brake there; its only floating
  state is sleep, about 1.5 ms to wake. We keep the DRV8701E (the user,
  2026-11-12).
- **What our brake gives anyway:** both low-side FETs are on in the cutout,
  so KIN (the bridge's second output) sits at ground, and R4 carries the
  RailCom current at ground level. The floating supply and the isolator are
  only needed because the comparators also sit across R4 outside the cutout.

So, for the next spin, on the CS and the Booster alike:
- **Comparators on board ground and 3.3 V**, reading KOUT − KIN:
  - Read differentially, because KIN differs from the comparators' ground
    by the low-side FET's drop and by the commons' currents (the Booster's
    Common is wired to every other district's).
  - The threshold goes somewhere between today's ±6 mV (3.3 mA) and MRC's
    19 mV (about 11 mA in 1.8 Ω), settled on the bench. S-9.3.2's '0' is
    24–34 mA and its '1' at most 0.1 mA.
- **As drawn in `RPiPico_CS_int_v2` (2026-11-13; that README has the parts
  and checks):**
  - The comparator is an LM393B, the part the board already uses, on 3.3 V.
  - R601/R604 (22k) take KOUT and KIN to it.
  - R603/R606 (680k to 3.3 V) bias both inputs about 103 mV up, so neither
    goes below ground and no rail-to-rail part is needed.
  - The same bias current through R602/R605 (2.2k) sets the threshold:
    ±10.6 mV across R4, 5.9 mA, about 2.7 mA per kΩ.
  - The only clamps are BAT54WS diodes to GND, holding the inputs above
    −0.3 V. The LM393B's inputs may go to 36 V whatever its supply, so there
    is no clamp to 3.3 V. A reverse-biased Schottky there leaks up to about
    a microamp when warm, which through 22k would shift the threshold by
    millivolts.
- **Removed:**
  - the floating supply: D7–D10, C13–C16, U4 and U5;
  - the ISO6720 and the AND gate.
  The LM393 driving IC1's inputs to about −4.6 V goes with them. Today it
  survives only on IC1's input clamp, and with a loco drawing current it
  does so whenever the track is driven.
- **Two outputs.**
  - DATA goes low on current either way. The two open-drain outputs are
    wired as MRC's D12 does it.
  - DIR is one polarity alone. `_orientation_of_sighting()` in
    `callbacks_presence.cpp` is the hook for it, and the LCC DCC Detection
    event carries it.
  - The CS needs a GPIO for DIR. On int_v1's Pico 2 W none is spare
    (gp23–25 and gp29 are the radio's), so gp15 after the boot-time Gold
    check is the candidate, if the backlight jumper JP334 does not take it.
    gp15 also carries the Gold LED (R318/D301 to GND), which would hold a
    4.7k pull-up near 2 V. **Decided 2026-11-13 (the user): gp15.** On
    int_v2 the Blue and Gold LEDs (D312, D301) are removed and R608 is
    10k, so a pressed Gold button still reads low at boot. JP334 2-3 and
    JP335 must stay open. The firmware reads gp15 as RC_DIR after the boot
    check: written 2026-11-13 (`CS_BOARD_INT_V2` in `BoardSettings.h`), not
    yet tried on hardware.
    - PWM slice 7 counts RC_DIR's falling edges, and each RailCom drain takes
      the count behind the bytes it collected (`rp2350_dcc_driver.cpp`, the
      comment above `_dir_open()`). RC_DIR is not gated as RX is, so only
      edges inside the windows count.
    - A window with bytes reads KIN→KOUT if it had at least one edge per byte
      (every byte has a start bit), KOUT→KIN if it had none, and unknown in
      between.
    - The presence events carry it: the orientation read before the entry,
      then any change read twice in a row (a reversing section, or a loco
      turned round). Which direction is West is a define in
      `callbacks_presence.cpp`, to be set on the bench. `rcstats` shows the
      counts, and `presence` shows each loco's orientation.
    The Booster has spares (gp8–11, gp16–18), and its int_v2 has DIR on
    gp17 (2026-11-13; gp16 at first, moved so a PWM slice can count it there
    too).
- **RX masked outside the cutout:** RX = DATA OR MAIN_ENABLE, one
  74LVC1G32. Today RX toggles with the DCC whenever a loco draws current,
  and the firmware drains it.
- **Kept: R4 and D5/D6.** The loss stays about 0.45 V × the track current,
  3.6 W at 8 A.
  - On alt v2 at 8 A, D5/D6 reached 51–54 °C after 38 minutes, so cutting
    the loss would save energy, not fix heat.
  - The way to cut it is an N-FET across R4, on except in the cutout, with
    its source at KIN. Its gate drive would be bootstrapped: KIN is at
    ground every other half-bit and through the cutout, which recharges it.
    At 8 A that is about 0.2 W, with D5/D6 kept for the moments it is off.
  - It needs a gate-source clamp, because the gate is pulled down at the
    cutout's start while KIN may still be falling from VM.
  - It is optional, and not planned.
- **Cost:**
  - About $3.10 of today's parts go, at our Mouser prices: D7–D10 $1.01,
    the ISO6720 $1.19, U4/U5 $0.45, the LM393 $0.14, IC1 $0.07, and the
    capacitors.
  - About $0.80 comes in: the comparator, three small Schottkys, the OR
    gate, resistors and capacitors.
  - So the detector drops from about $5 to under $3 a board, about MRC's.
  - The floating supply's area and the isolator's creepage gap go too.
- **First, the bench:** `int_v1_bringup.md` B6 has the check, and alt v2 can
  answer it now with the same detector. It shows KOUT and KIN against ground
  in the cutout.

### Why nothing is switched onto the rails in the cutout

- R4 never leaves the rail, and D5/D6 clamp it near 0.7 V. So there is no
  sense network to connect in the cutout, and nothing to protect if the
  rails are still driven.
- The brake drains the rails: both low-side FETs short them from the
  cutout's first microsecond, through D5/D6, not through the comparators.
  What it leaves is a false start at the brake, which the firmware empties
  at Channel 1's opening.
- The programming track has no cutouts, and the service track's code has no
  RailCom path.

### Not used: Cañada's RailComDisplay

[usuaris.tinet.cat/fmco/railcom_en.html](https://usuaris.tinet.cat/fmco/railcom_en.html)
was checked (referenced favorably in MTB-RC's own paper as "a source of useful
inspiration"). Its download page has no live schematic files as of this
session — likely a dead/stale hobby page. Not used as a source; noted here so
it isn't re-checked from scratch later.

## LCC-cable repeater: Full Scale Power Station Interface

Puts a low-power copy of the DCC signal onto the LCC cable's dedicated pair
(`ALT_L`/`ALT_H`, RJ45 pins 4/5, per NMRA S-9.7.1.1) so boosters
elsewhere on the layout (see the companion `LCC_RPiPico_Booster` repo) can
pick it up without their own command station wiring. Confirmed from primary
sources (NMRA S-9.7.1.1, S-9.1.2 standards, read directly) plus TCS's own
published documentation — not a guess.

### Interface type: Full Scale, not Driver/Receiver

S-9.1.2 defines two mutually-exclusive interface types (only one need be
implemented):

- **Full Scale**: ±8.5–24V bipolar (matches real S-9.1 track voltage), ≤1A
  output current limit, receiver tolerates ±7–27V, genuinely floating —
  no ground reference required. Checked against the 2021 text (S-9.1.2 and
  TN-9.1.2) on 2026-10-10:
  - **Output (§2.2.1):** at least ±8.5 V **into a 100 Ω load** ("so that
    multiple Power Stations may be connected"), current limited to ≤1 A,
    protected against shorts.
  - **Each booster input (§2.2.2):** valid from ±7 V, survives ±27 V,
    rejects under ±1.5 V, draws **≤25 mA at ±10 V**. 100 Ω is therefore
    about four worst-case boosters, the guaranteed minimum; TN-9.1.2's
    labelling examples (an output "up to 500mA", an input of "15mA")
    assume far more.
  - **Unpowered or disabled (§2.1.1):** the two lines must not float with
    respect to each other.
  - **Labelling (§5):** the station states the interface type, its output
    current capacity, and which terminal is A (positive) and B.
- **Driver/Receiver**: real RS-422 (±2–10V, ≥4kΩ receiver input) or RS-485
  (±1.5–5V, ≥12kΩ) chips — carries a reference ground, which the LCC physical
  layer doc assigns to `CAN_GND`/`CAN_SHIELD` when this mode is used.

**Chose Full Scale**, confirmed directly from TCS's own docs
([docs.tcsdcc.com/wiki/Booster_Interface](https://docs.tcsdcc.com/wiki/Booster_Interface)):
*"TCS utilizes the ALT_L/ALT_H signals on pins 4 & 5 (labeled DCC B & DCC A)
for the Full Scale Power Station Interface."* The CS-105 spec sheet's "up to
400mA available for driving boosters on pin 4/5" is consistent with that (well
under the 1A Full Scale ceiling). Matching TCS's own choice gives real
interoperability with the TCS Block-8 already on hand, not just spec
compliance. (TCS's separate "Auxiliary Bus" is RS-485 — but that's a
different physical connector, a 6-pin RJ-12 for Cab Bus/XpressNet, unrelated
to the LCC RJ45's `ALT_L`/`ALT_H` pins. Don't conflate the two.)

### Driver: a third DRV8874, not a new part

Full Scale's voltage range is defined to match real track voltage, and this
project already has a current-limited bipolar H-bridge driver proven at
exactly this scale — the service track's DRV8874. Reusing that IC avoids
introducing a new part family:

- **VM**: same track-bus supply rail as the main track driver — already
  within 8.5–24V by definition (real DCC track voltage), no separate supply.
- **PH/EN**: fanned directly off the same `MAIN_PHASE`/`MAIN_ENABLE` GPIOs
  already driving the main track DRV8874 (RP2350 GPIO drives two CMOS-level
  inputs without a buffer) — guarantees the repeater output is bit-for-bit
  identical to the real track signal, including RailCom cutout timing, with
  zero possibility of software skew between two independently-toggled pin
  pairs. No new GPIOs consumed.
- **Current limit**: same `VREF`/`IPROPI` mechanism as the service track
  (`ITRIP (A) × 450µA/A = V_VREF / R_IPROPI`). **Corrected 2026-08-25** (same
  fix as service track, worked through once that board's bench testing
  found the root cause): **R_IPROPI is the Pololu carrier's own on-board
  2.49kΩ resistor, not a separately-added part** — the original 4.7kΩ
  external resistor is removed from the design entirely, since adding one
  in parallel with the carrier's 2.49kΩ only lowers the effective value
  (and raises the trip current) rather than lowering it as originally
  assumed. To still land **ITRIP ≈ 473mA** with the fixed 2.49kΩ, `VREF`
  is retargeted to **≈0.530V**. **These two VREF dividers can no
  longer be consolidated into one shared divider** the way they previously
  were: that consolidation relied on differentiating the two channels'
  trip points via different `R_IPROPI` values (4.7kΩ vs 7.5kΩ) with one
  shared `VREF`, but both channels' real, effective `R_IPROPI` turns out to
  be the identical on-board 2.49kΩ — so `VREF` itself is now the only knob
  available to set each channel's own trip point, and each needs its own
  independent divider.
  **Second correction, 2026-08-25**: the carrier also ties `VREF` to
  `nSLEEP` (driven to 3.3V, the same rail the divider comes from) through
  its own on-board 10kΩ resistor — electrically just another top resistor
  in parallel with whatever external one is chosen. Found and confirmed the
  same way as service track's identical issue (see that section above) —
  it sets a floor of ≈300mA-equivalent (≈300mV VREF at a 1.00kΩ bottom
  resistor) with no external top resistor at all, so reaching ≈530mV needs
  a large external resistor pulling the effective value down from 10kΩ, not
  the modest value calculated before this was found. **Corrected top
  resistor: 11.0kΩ/1.00kΩ** (was 5.23kΩ/1.00kΩ, which itself was 2.32kΩ
  originally) — `11kΩ ∥ 10kΩ ≈ 5.24kΩ` effective → VREF ≈529mV, landing
  back on the ≈473mA target. This booster's own `IPROPI` is protection-only
  (no ADC readback), so unlike service track neither correction needed a
  firmware change, only the component values above. ≈473mA is comfortably
  under Full Scale's 1A ceiling while leaving margin to drive multiple
  parallel
  boosters' high-impedance receiver inputs.
  **Confirmed on real hardware, 2026-08-26** — both the corrected VREF and
  the actual trip behavior, not just the calculation: `VREF` measured 540mV
  against the ≈529mV prediction (within normal 1% resistor tolerance
  stacking). For the trip test, the whole v3.0 node was powered from a 9V
  bench supply instead of the usual ~15V `VExt` (avoids a second ground
  reference from mixing supplies), loaded with the same 10.5Ω resistive
  test load used for service track's trip test (≈857mA unlimited at 9V,
  comfortably above the ≈473mA target, though with less margin than service
  track's ≈300mA test had). Scope on the output showed the same
  fixed-off-time chopping signature as service track — brief pulses,
  mostly-low baseline — confirming active current regulation, not an
  unlimited current or a full shutdown. The capture also showed a periodic
  gap in the chopping, lining up with the RailCom cutout window on the
  shared `MAIN_ENABLE` signal (the bridge brakes during cutout, so there's
  nothing to chop; this said "tri-states" until 2026-10-10, see the next
  item) — expected given this booster's `PH`/`EN`
  are fanned off main track's own signals, not an anomaly. `nFAULT` (with
  a pull-up) read a clean 3.3V throughout — correctly inactive, since
  chopping regulation is a normal operating mode (`IMODE`=GND selects fixed
  off-time regulation), not a fault condition.
- **Brake = cutout release (corrected 2026-09-13, was wrongly "tri-state")**:
  disabling `EN` in PH/EN mode puts the DRV8874 in *brake* — both outputs
  actively driven to GND through the low-side MOSFETs, i.e. the cable pair is
  shorted together at ~0V, not floated (datasheet Table 3; see the pin table
  at the top of this doc). Still falls out for free from PH/EN mode with no
  extra logic. A detector looking for "line goes floating" will not see
  this; one looking for "differential collapses to 0V" will.
  **Answered 2026-10-10** (this was an open item against the booster's old
  high-Z cutout-sensing front end): the booster no longer uses that front
  end. Its input stage (`LCC_RPiPico_Booster`'s `booster_node_design.md`
  §5) is two 6N137s with their LEDs anti-parallel across `ALT_L`/`ALT_H`:
  one lit gives the polarity, neither lit is the cutout. A braked pair reads
  as the cutout, as does a floating one. (The booster also moved to this
  station's alt v2 power stage the same day.)

### Output protection

Not full opto-isolation (that's for the RailCom detector's *sensing input*,
picking up an unknown external source — this is a locally-generated
*output*). Basic robustness only, given the tap point has no other
protection:

- **2.2 Ω series resistor** per line (`ALT_L`, `ALT_H`), between DRV8874
  `OUT1`/`OUT2` and the tap point: R7/R8, 2512. **Decided 2026-10-10, and
  in `RPiPico_CS_int_v1` the same day.** Alt v2 keeps 100 Ω (47 Ω before
  2026-09-13): its bare board is in transit and int_v1 supersedes it, so
  its design stays as the record of what was built (the user, 2026-10-10).
  If its repeater is used on the bench, 2.2 Ω fits the same 2512 pads.
  - **Why:** S-9.1.2 §2.2.1 wants ±8.5 V into 100 Ω. With R per line the
    load sees VM × 100 / (100 + 2R). At 100 Ω that is VM/3, 5 V from a
    15 V supply, and no legal supply (≤24 V) reaches 8.5 V; at 47 Ω it
    needs VM ≥ 16.5 V. At 2.2 Ω it needs only VM ≥ 8.9 V.
  - **Short protection** comes from the DRV8874's own current limit
    (≈475 mA, chopping, confirmed on the bench 2026-08-26), which is the
    spec's ≤1 A limit. The resistors no longer limit anything. (At 100 Ω
    they set the current themselves and dissipated V²/400 each: 1.44 W at
    24 V.)
  - **A sustained dead short at the tap overheats R7/R8.** Found
    2026-11-12. Until then this said 0.475² × 2.2 ≈ 0.5 W each, which holds only for a steady current,
    as a motor's inductance gives. A short at the jack has almost no
    inductance:
    - U1 chops with a fixed off-time (IMODE to GND, tOFF 25 µs). C114's
      10 nF across R113's 15k4 (τ ≈ 150 µs) averages IPROPI over several
      cycles, so the limit holds U1's *average* current near 0.5 A.
    - With no inductance the current stops in each brake. It comes in
      pulses of VM / 4.6 Ω (R7 + R8 + U1): 2.6 A at 12 V, 5.2 A at 24 V.
      That is under the DRV8874's 6 A minimum overcurrent trip, so that
      never steps in.
    - So the supply puts VM × about 0.5 A into the loop, and R7/R8 take
      nearly all of it: about a quarter of VM, in watts, each. That is
      about 3 W at 12 V, 3.5 W at 15 V and 5.5 W at 24 V, against 1 W
      2512s.
    - Without C114 it is not much better. The comparator's blanking and
      deglitch (1.1 + 0.6 µs) are a minimum on-time in every 26.7 µs
      cycle, so at least 6 % duty: about 4 W each at 24 V.
    - Bigger resistors do not help either: whatever dominates the loop
      takes most of VM × the limit.
    - The firmware cannot see it. U1's nFAULT is unconnected (in this
      IMODE it would report only overcurrent), and ALT_CS goes only to
      R113 and C114.
    - It is likely enough: many Ethernet devices tie pins 4 and 5
      together, so a network cable in an LCC jack is one way.
    - **Open, the user's choice** (`work_plan.md` Phase 8):
      - a PTC in series;
      - on int_v1 as built, perhaps a 2920 PTC on R7's 2512 pads (part
        and fit not checked);
      - for the next spin, U1's nFAULT or IPROPI to the Pico as well.
    - **Chosen for int_v2 (2026-11-13; `RPiPico_CS_int_v2`'s CHANGELOG has the
      numbers):**
      - R7 → F1 → ALT_L and R8 → F2 → ALT_H, with Bel 0ZCG0020AF2C (1812,
        200 mA hold, 400 mA trip, 60 V).
      - R7/R8 stay at 2.2 Ω, so a short's peak stays under U1's 6 A
        overcurrent minimum.
      - In a short the PTCs see 0.85–1.4 A RMS, 2–3.5 times their trip, so
        they should trip within seconds. A 300 or 350 mA part would leave
        R7/R8 at 2.5–5 W for tens of seconds.
      - The cost: about 200 mA of capacity instead of 476 mA, and ±8.5 V
        needs VM ≥ 9.0 V (9.7 V after a trip).
      - No GPIO is spare for U1's nFAULT.
      - int_v1 as built has no PTC: hold no short there.
  - **Fan-out:** limited by the DRV8874's current, not the resistors. The
    booster's input (`LCC_RPiPico_Booster`, `booster_node_design.md` §5) is
    TN-9.1.2's reference circuit, a 6N137 behind 1 kΩ: ~8.6 mA at ±10 V,
    ~13.6 mA at 15 V. That is about 34 of them at 15 V, or a dozen
    worst-case 25 mA boosters, with a sag of tens of mV per booster. (At
    100 Ω the series resistors limited it to about four.)
- **Bleed resistor across the pair** (S-9.1.2 §2.1.1): about **10 kΩ from
  `ALT_L` to `ALT_H`**, so the lines don't float with respect to each other
  when the station is unpowered or the repeater's output is off. 1.5 mA and
  22 mW at 15 V. **Decided 2026-10-10, and in `RPiPico_CS_int_v1` the same
  day** (R11, 10 kΩ 0805). Not on alt v2, which stays as built; if its
  repeater is used, a 10 kΩ across the RJ45's pins 4/5 does the same.
- **Bidirectional TVS** (e.g. SMBJ33CA, 33V standoff — above Full Scale's 24V
  max with margin, doesn't clip legitimate signal) per line, referenced to
  local board ground. TVS leakage current is µA-scale below breakdown, so
  this doesn't violate the ≥4kΩ DC-impedance-to-ground rule the LCC physical
  layer spec requires of anything touching `ALT_L`/`ALT_H`.

### Tap point

Existing v3.0 board's through-hole RJ45 jacks (MTJ-880X1) — solder pads
accessible on the underside for every pin, including pins 4/5. No board
modification needed for a first prototype: the board's `ALT_L`/`ALT_H` lines
already pass through, pure and unmodified, between the two RJ45 jacks (user
confirmed directly from the schematic). A dedicated board spin (in-line
injector) stays in reserve if this tap proves inelegant after the system is
working, not needed to start.

### Cutout behavior: mirror the input, don't compute independently

TCS's own booster has a *"Persistent Settings → Options → RailCom Cutout"*
setting, disabled specifically "when using TCS boosters with non-RailCom
command stations" — meaning self-generated cutout is the *fallback*, and the
normal/default case is the booster mirroring a cutout already present in the
command station's interface signal. That confirms the repeater's job is
simply to mirror `MAIN_ENABLE`'s cutout (a brake) faithfully (which the
shared-GPIO approach above already does) — no need for the booster side to
independently decode the DCC bitstream and compute its own cutout timing.

## Open hardware items (not yet designed)

- Service-track booster circuit above is calculated, not bench-verified —
  confirm the ADC readings actually track current the way the datasheet
  formula predicts before trusting CV programming results.
- Everything else in this list (service-track ack detection approach,
  dedicated-vs-relay topology, final pin assignment) is resolved — see
  `pin_map_and_interfaces.md` and this doc's service track section above.
