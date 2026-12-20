# DRV8874 Wiring — Service (Programming) Track (Phase 2)

Concrete wiring for *this* board, using the actual pin assignments from
`BoardSettings.h`. Circuit design/rationale (why active current limiting,
the IPROPI/VREF formula) is covered in `command_station_design.md` — this
doc is the physical hookup list. Mirrors `drv8874_wiring.md`'s structure for
main track; read that first if this is your first time wiring one of these.

**Different from main track in one important way**: this booster needs
`VREF` actively driven to set a current limit, and a specific `IPROPI`
(labeled `CS` on the Pololu breakout) sense-resistor value — main track
leaves both at defaults. Don't copy the main-track BOM directly.

## Second DRV8874 (Pololu breakout) → v3.0 Node board, IO2 connector

| DRV8874 pin | Node board pin | IO2 IDC position |
|---|---|---|
| `PHASE` | gp16 (`SVC_PHASE`) | Pin 1 |
| `ENABLE` | gp17 (`SVC_ENABLE`) | Pin 2 |
| `nSLEEP` | gp18 (`SVC_nSLEEP`) | Pin 3 |
| `nFAULT` | gp19 (`SVC_nFAULT`) | Pin 4 |

IO2:Pin7-10 (gp20/21/22/5) carry main track's equivalent signals — IO2 is
fully used by the two boosters together, 8 of 8 signal pins.

`CS`/`IPROPI` (current sense) is on **IO3** (gp28, `SVC_CS_PIN`, ADC2 —
moved from gp27 on 2026-08-25 when `RAILCOM_RX_PIN` needed that pin instead,
see `pin_map_and_interfaces.md`) — gp26/28 are RP2040/RP2350 true ADC-capable
pins. This one *is* read by firmware (Phase 2's ack-pulse detection,
`current_sense_read` in `src/rp2350_dcc_driver.cpp`).

**IO1 (gp8-15) carries nothing for this booster** — reserved entirely for
the future status/touch display. Don't route anything here for it.

## DRV8874 pins not on any connector (wire directly)

| DRV8874 pin | Connects to | Note |
|---|---|---|
| `VIN` | Track-bus power (+) | Motor supply, not board 3.3V/5V — can share the same supply as main track's booster |
| `GND` | Track-bus power (−) | Common with board GND |
| `VM` | Not connected | Same as main track |
| **`VREF`** | **Resistor divider from 3.3V → ≈0.336V** (**75.0kΩ top / 1.00kΩ bottom** — corrected 2026-08-25 twice: first to 8.87kΩ/1kΩ, then to 75.0kΩ/1kΩ once a second on-board resistor was found; was 2.3kΩ/1kΩ → ≈1.0V originally) | **Different from main track**, which leaves this open. Sets the current-limit trip point to ≈300mA — see `command_station_design.md` for the full formula. Two things changed the target this much: the effective `IPROPI` resistance turned out to be the carrier's own on-board 2.49kΩ, not the 7.5kΩ originally assumed; and the carrier *also* ties `VREF` to `nSLEEP` (≈3.3V when awake) through its own on-board 10kΩ resistor, which acts as a second top resistor in parallel with whatever's added externally — confirmed on the bench when a divider built from correctly-measured resistors still produced a voltage the simple two-resistor math couldn't explain. Bench-verified 2026-08-25 at the old ≈1.0V setting; re-verify the new ≈0.336V target once the divider is updated to 75.0kΩ. |
| **`IPROPI`/`CS`** | **No external resistor — leave this pad unpopulated.** Tap point → `SVC_CS_PIN` (gp28) | **Corrected 2026-08-25**: originally called for an external 7.5kΩ resistor, sized without checking the Pololu carrier's own schematic — it already has a 2.49kΩ resistor from `CS`/`IPROPI` to GND on-board. Adding any resistor in parallel only lowers the effective value further (raising the trip current, never lowering it), so the correct fix is no external resistor at all, relying on the carrier's own 2.49kΩ. Confirmed on the bench: with the (now-removed) external 7.5kΩ still in place, the pin measured ~1871Ω — matching 7.5k ∥ 2.49k almost exactly. |
| `IMODE` | Tie the same way as main track for now | Not yet independently verified for the service-track use case — flagged in `command_station_design.md` as worth tuning on the bench |
| `PMODE` | Tie the same way as main track | Selects PWM scheme, not current-sense-related |
| `OUT1` | Programming track rail | Physically separate from the main track rails — a decoder sits on one or the other, never both at once |
| `OUT2` | Other programming track rail, direct | |

## Validation checklist (work_plan.md Phase 2)

1. **Done 2026-08-25, at the old ≈1.0V VREF setting**: measured `VREF`
   directly at 1.14V against a 1.0V nominal target — close enough to be
   ordinary resistor-tolerance stacking, not a wiring problem.
   **Re-tested 2026-08-25 with a 9kΩ (1.5kΩ+7.5kΩ series) approximation of
   the first-corrected 8.87kΩ target**: measured 573mV against a ≈336mV
   prediction — resistors confirmed correct in isolation, so the mismatch
   wasn't a parts error. Traced to the carrier's own on-board 10kΩ
   resistor tying `VREF` to `nSLEEP` (≈3.3V when awake), acting as an
   unaccounted-for second top resistor — see `command_station_design.md`.
   **Re-measured 2026-08-26 with the actual 75.5kΩ installed** (75.0kΩ
   target, substituted from on-hand parts — 75.5k ∥ 10k ≈8.83kΩ effective,
   a negligible difference from the 75.0kΩ case): measured 336mV against a
   ≈335.7mV prediction — essentially exact. VREF divider fully confirmed
   correct.
2. **Done 2026-08-25**: built a known 540Ω test load (two parallel branches
   of four series 270Ω resistors, verified with a meter), ran it with DCC
   actively generating bits, and read the `IPROPI`/`SVC_CS_PIN` node. Real
   readings (22mV multimeter, 26.8mV mean on scope) didn't match the
   original 94.9mV prediction — traced through several false leads (chip
   swap, orientation, a genuine scope calibration fault on the bench scope's
   5V/div range that also needed catching) before finding the real cause:
   the Pololu carrier's own on-board 2.49kΩ `IPROPI` resistor, not accounted
   for in the original design math. See `command_station_design.md` for the
   corrected formula — with that resistor, 22–27mV is the *correct* reading
   for this test load, not a fault. Circuit and ADC-scaling are confirmed
   good; re-run this check after removing the external `IPROPI` resistor to
   confirm the reading still matches with just the on-board 2.49kΩ.
3. **Done 2026-08-26**: confirmed the current limit actually trips, not
   just calculated. Powered the whole v3.0 node from a 9V bench supply
   instead of the usual ~15V `VExt` (avoids a second ground reference from
   mixing supplies), and loaded `OUT1`/`OUT2` with a 10.5Ω resistive test
   load (a foam-cutter heating element, built to handle dissipation safely)
   — unlimited current at 9V/10.5Ω would be ≈857mA, well above the ≈300mA
   target. Scope on the output showed the expected fixed-off-time chopping
   signature (brief pulses, mostly-low baseline) rather than an unlimited
   current or a full shutdown — the driver is actively regulating, not
   just theoretically supposed to. `nFAULT` (with a pull-up) read a clean
   3.22V throughout — correctly inactive, since chopping regulation is a
   normal operating mode on this chip (`IMODE`=GND selects fixed off-time
   regulation), not a fault condition.
4. **Done 2026-08-26**: connected a real decoder and validated CV read
   (direct mode) and mode detection against it, via the serial debug
   command interface (`enter`/`exit`/`detect`/`read <cv>`/`write <cv>
   <value>`/`readp`/`writep`/`readr`/`writer`, type `help` for the full
   list) — a deliberate stand-in until Phase 4 wires real commands in from
   JMRI/DecoderPro, since there's no LCC/display UI yet to trigger these
   through. `detect` correctly reports `direct, paged, register` supported
   (no `address`, since that mode isn't compiled in). `read 1` returned
   `3` and `read 3` returned `4` — distinct, plausible real CV values
   (short address and acceleration rate), not the suspicious all-zero
   readings from an earlier test run that turned out to be masking a real
   firmware bug (see below).

   Getting here surfaced and fixed three real bugs in the vendored
   OpenDccCLib service-mode task/primitive layer, all in
   `src/dcc/dcc_service_mode_task_detect.c`,
   `dcc_service_mode_paged.c`, `dcc_service_mode_register.c`, and
   `dcc_service_mode_address.c` (BSD-licensed, this project's copy):
   - Several task-start and mid-sequence primitive calls ignored their own
     `begin_operation()` return value. If the shared service-mode common
     context wasn't instantaneously idle when one of these calls fired, the
     calling task's state got wedged forever with no packet ever sent and
     no completion callback ever arriving — silent, permanent, unrecoverable
     without a reboot. First caught via `detect` hanging for 10-20 minutes
     with zero serial output on the very first live test.
   - Paged and register modes are two-phase (page-select/preset, then the
     real data access) — the second phase's `begin_operation()` call had
     the same unchecked-return gap, one level below the task layer.
   - `detect_mode()`'s address-only probing stage called through a `NULL`
     function pointer once paged/register probing finished, because
     `address_verify` is left unwired whenever `DCC_COMPILE_SERVICE_MODE_
     ADDRESS` is off (this project's config) — a real crash, not a hang,
     that looked like a second hang on the next live test (~7 minutes of
     real scope activity during direct/paged/register probing, then total
     silence with the DCC line stuck repeating whatever packet was last
     loaded). Fixed by having each detect stage skip cleanly to the next
     one when its primitive isn't compiled in, matching the behavior
     `dcc_config.c`'s own comment already described as intended.

   **Direct-mode write also confirmed 2026-08-26**: `write 1 100` reported
   `SUCCESS, value=100`, and a follow-up `read 1` read back `100` —  a full
   round-trip.

   **Paged and register read/write confirmed 2026-08-26, cross-checked
   against direct mode**: `readp 1` and `readr 1` both correctly read back
   `100` (the value from the direct-mode write above); `writep 3 50`
   followed by a direct-mode `read 3` confirmed `50`; `writer 3 75`
   followed by a paged-mode `readp 3` confirmed `75`. Using a different
   mode to read back what another mode wrote is a real test that the write
   actually landed on the decoder, not just that the writing mode's own
   accounting is self-consistent. All three service modes (direct, paged,
   register) are now confirmed working read and write against a real
   decoder.

   Cosmetic-only quirk noticed along the way: `readp`/`readr` progress
   lines print as `read step N/0` instead of a real total. Paged/register
   `read_cv()` has no bit-level readback like direct mode does — it works
   by scanning CV values from 0 upward until one verifies, so there's no
   fixed step count to report, and `dcc_service_mode_task_paged.c`/
   `_register.c` both hardcode `estimated_steps=0` for that reason (matches
   `readp 1` taking 101 steps to scan up to the actual value of 100). Not a
   bug, just an unpolished progress display for a mode that's inherently
   scan-based; low priority.
5. **ACK regression (2026-08-27 through 2026-08-30), found and resolved —
   four separate real issues, not one.** Sometime after item 4's validation
   above, `read`/`readp`/`readr` all started returning zero/garbage against
   the same decoder and circuit. Short version (full elimination trail in
   `work_plan.md`'s Phase 2 section and this session's project memory):
   1. **DRV8874 carriers were being damaged by the normal reflash cycle
      itself** — `VIN` stays powered across every reflash, leaving `PH`/
      `EN`/`nSLEEP` floating on a live bridge during the Pico's boot window,
      every single time. Degraded two carriers over the investigation.
      **Fix**: 10kΩ pull-downs on `PH`/`EN`/`nSLEEP` at all three DRV8874
      instances, right at each chip (see `command_station_design.md`'s
      DRV8874 section, item 3 — not yet on the PCB, tracked in that repo's
      README).
   2. **`SVC_CS_PIN` had zero analog filtering** — the real ACK signal
      turned out to be only ~10mA above baseline (much smaller than the
      ~60mA everyone assumed), so it was getting lost in per-tick switching
      noise of similar magnitude. **Fix**: 0.68µF filter cap at that ADC
      pin (τ≈1.69ms with the fixed 2.49kΩ source resistance — enough to
      smooth noise without meaningfully attenuating the real ~5-6ms pulse).
   3. **`USER_DEFINED_DCC_ACK_THRESHOLD_MA`/`_DROPOUT_TOLERANCE_US` were
      tuned for a far larger, cleaner signal than this decoder/circuit
      actually produces.** A live scope capture on the filtered CS node
      caught the real event directly — a genuine ~5-5.6ms sustained
      plateau, only ~10mA above baseline. Threshold lowered 60→25mA,
      dropout tolerance raised 116→232µs (both in `dcc_user_config.h`),
      to let the duration-based detection logic engage with and tolerate
      the real signal's small amplitude and inherent jitter.
   4. **No retry/redundancy anywhere in the read or write task logic** —
      each bit-verify (read) or the single verify step (write) is a lone,
      un-repeated ACK check, so occasional marginal noise still flips a bit
      here and there even with 1-3 fixed. Rather than chase the analog
      signal further (diminishing returns by this point), added
      application-level redundancy in the `.ino`: `read1x <cv> <N>`
      (majority-vote across N repeats) and `write1x <cv> <value> <N>`
      (retry-until-success). `read1x 1 20` reliably lands ~19/20 votes on
      the known-correct value — use `read1x`/`write1x`, not `read`/`write`
      directly, for any CV operation that actually matters.
   5. **(Found 2026-09-16 on the v1C PCB) The ACK threshold was absolute mA,
      which made it a property of one carrier's IPROPI offset, not of the
      decoder.** DRV8874 IPROPI carries a fixed per-chip offset of up to
      ±30mA at low current (datasheet AERR, IOUT < 0.4A). A fresh carrier
      idled at 6.2mV on CS ≈ 5.5mA, so idle + the ~10mA ACK never reached
      the 25mA compare: reads returned 0 with 20/20 votes, writes failed
      VERIFY, `detect` hung. **Fix**: `RP2350DccDriver_svc_current_sense_read()`
      now returns mA above a tracked idle baseline (freezes during an
      excursion, relearns after 12ms), and `USER_DEFINED_DCC_ACK_THRESHOLD_MA`
      is a margin above baseline, 25 → 6. Verified on v1C: `read1x 1 20`
      20/20 correct, `write1x` first-try. Library untouched.
      Side finding: the v1C schematic has 100nF at `SVC_CS` (C7), not the
      0.68µF from item 2 — fix in the next revision.
