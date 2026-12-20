# Work Plan

Phased build-out, captured from the planning session. Status: **design stage —
no firmware written yet.** Update this file's checkboxes as phases progress;
keep decisions and their rationale in `architecture_decisions.md` /
`command_station_design.md` rather than duplicating them here.

## Phase 0 — Interface mapping (paper design, no soldering) — DONE

Full writeup: `pin_map_and_interfaces.md`. Pin definitions: `BoardSettings.h` +
`board_configs/BoardPins_Node_v30.h`.

- [x] Board topology decided: v3.0 generic Node board + breakout (not a new
      dedicated board), same as the other four nodes.
- [x] Pin map written, **then revised** once a future display entered the
      plan: IO1 (gp8-15) is now reserved entirely for a display (it's the
      only SPI1-capable connector on this board family). Main track moved to
      IO2 alongside service track (8 of 8 pins used), RailCom RX and both
      current-sense lines are on IO3. The 3 dedicated indicator LEDs from the
      original layout were dropped — see Phase 5 and the new Phase 7 below.
      Full rationale: `pin_map_and_interfaces.md`.
- [x] Service-track topology resolved to **dedicated second channel**, not
      relay-switched — driven by OpenDccCLib's interface shape itself (main
      and service track each own independent timer/encoder callbacks).
- [x] RailCom UART decided: `Serial2` (UART1) remapped to gp27 via
      `setRX()`. No conflict with `Serial` (USB CDC) debug console —
      unrelated peripheral, no pin cost. **Corrected 2026-08-23**: originally
      gp28/`Serial1`(UART0) — gp28 turned out not to be a valid UART0 RX pin
      on the installed arduino-pico core (6.0.0), caught before the actual
      `setRX()` call was ever written (RailCom Detector is still
      schematic-only). Fixed by swapping RailCom RX onto gp27 (SVC_CS_PIN's
      old pin, valid for UART1 RX) and moving service-track current sense to
      gp28 (ADC2) instead. Full reasoning: `pin_map_and_interfaces.md`.
- [x] Flash/EEPROM partition concern turned out not to apply — OpenDccCLib's
      CV storage is decoder-only (`DCC_COMPILE_DECODER`), never compiled in
      here. OpenLcbCLib's existing I2C EEPROM config-memory pattern is reused
      unchanged, no collision to design around.
- [x] Dual-core split decided: Core 0 = LCC/CAN/config-memory (matches sibling
      nodes' convention), Core 1 = all OpenDccCLib timing-critical work (bit
      generation, RailCom cutout state machine, RailCom UART receive).

## Phase 1 — DCC generation only (no RailCom, no LCC)

- [x] OpenDccCLib source vendored into `src/dcc/` (command-station + service-
      track modules; decoder-only modules present but never compiled in).
- [x] `dcc_user_config.h` written: command station role on, RailCom and
      service-mode task flags off (Phase 3 / Phase 2 will enable them).
- [x] RP2350 driver written (`src/rp2350_dcc_driver.h/.cpp`): shared 58us
      timer, GPIO init, lock/unlock (single-core-safe for now — see Phase 4
      note below), `track_power_set` via nSLEEP. Pattern follows OpenDccCLib's
      own TI MSPM0 reference driver, not a from-scratch design.
- [x] `LCC_RPiPico_CommandStation.ino` written: `dcc_config_t` wiring, Core 1
      owns DCC init + `DccConfig_run()` loop, Core 0 left as a Phase 4
      placeholder.
- [x] DRV8874 wiring documented for this board's actual pins:
      `drv8874_wiring.md` (updated in place after the Phase 0 pin
      reallocation above — nothing was physically wired yet, so this was a
      docs-only change, not a rework).
- [x] **Real-hardware debugging, first pass**: flashed to a bare v3.0 board,
      no breakouts attached. `gp20` (`MAIN_PHASE`) showed no signal on a
      Hantek 6022BE/OpenHantek6022. Isolated with staged diagnostics rather
      than guessing:
      1. `gp21` (`MAIN_ENABLE`) read steady 3.3V — GPIO init and pin
         identification confirmed correct.
      2. A raw GPIO blink on `gp14` from `loop1()`, zero OpenDccCLib
         involvement — confirmed Core 1 reaches its main loop (rules out a
         hang in `setup1()`).
      3. A debug toggle on `gp15` inside the shared-timer ISR — silent, so
         the timer itself was never firing.
      4. Reported the claimed alarm number over serial — came back `0` (a
         valid claim), meaning the original low-level
         `hardware_alarm_claim_unused()`/`irq_set_exclusive_handler()`/
         `hardware_alarm_set_target()` re-arm pattern ran without crashing
         but the IRQ silently never fired. Root cause not pinned down.
      **Fix, confirmed on hardware**: switched `rp2350_dcc_driver.cpp` to the
      SDK's higher-level `add_repeating_timer_us()` (default alarm pool)
      instead of the raw low-level API — the originally-documented fallback
      for exactly this failure mode. Reflashed: `gp15` is now a clean square
      wave and `gp20` (`MAIN_PHASE`) came alive at the same time. Bit
      generation reaches the track pin end-to-end for the first time.
- [x] **Bit timing confirmed on hardware**: '1' bits measured exactly
      58µs/58µs. '0' bits measured "a bit longer than 100µs" — confirmed
      correct at **116µs**, not a bug: `dcc_bit_encoder.c`'s tick-counting
      ticks the shared 58µs timer once per '1' half-bit, twice per '0'
      half-bit (58×2=116), which is comfortably inside NMRA S-9.1's ≥95µs
      '0'-half-period floor, just not equal to the "100µs nominal" figure
      commonly quoted. Corrected the wrong expectation in
      `drv8874_wiring.md`'s checklist to match. **Phase 1's core validation
      goal is done.**
- [x] **Real DRV8874 bring-up, confirmed on hardware (2026-08-20)**: main
      track's Pololu DRV8874 wired to a v3.0 Node board per
      `drv8874_wiring.md`. Hit a real gotcha before getting a clean signal:
      `OUT1`/`OUT2` read as flat noise despite `nSLEEP`/`EN` both reading a
      correct 3.3V — traced to `VIN` being fed from the Node board's own
      3.3V logic rail instead of a genuine motor supply, well under the
      DRV8874's documented 4.5–37V operating range (confirmed from Pololu's
      own product page), almost certainly parking the chip in undervoltage
      lockout. Fixed by switching `VIN` to the Node board's `VExt` input
      (15V, common ground with the rest of the board — a deliberate bench-
      test shortcut, not the final design; production wiring still uses a
      dedicated `VTRACK` input per `command_station_design.md`). `PH` itself
      was independently confirmed still toggling correctly throughout (rules
      out a firmware regression), so the fix was purely on the power side.
      After the fix: `OUT1` shows a clean signal through the real driver,
      cursor-measured pulse widths match the already-confirmed 58µs/116µs
      bit timing exactly. This is the first time the DCC bitstream has been
      confirmed end-to-end through actual driver hardware, not just a bare
      GPIO pin.
- [x] **New open item from the above fix**: `add_repeating_timer_us()`'s
      default alarm pool may not honor calling-core affinity the way the
      original raw-`hardware_alarm` design intended (Core 1 was supposed to
      own the ISR). Not verified either way — see `rp2350_dcc_driver.h`'s
      header comment. Matters for Phase 4, not Phase 1. **Resolved in Phase 4
      step 1** (ticked 2026-09-23 after checking the code): the 58 µs timer and
      the RailCom one-shot both use a pool created on Core 1
      (`alarm_pool_create_with_unused_hardware_alarm()`, `rp2350_dcc_driver.cpp`),
      not the default pool.
- [x] Carried into Phase 4: `RP2350DccDriver_lock_shared_resources`/`unlock`
      is single-core-safe only (IRQ save/restore). Once Core 0's LCC traction
      handlers start touching scheduler state, this needs a real cross-core-
      safe primitive — don't carry the Phase 1 assumption forward silently.
      **Resolved in Phase 4 step 1** (ticked 2026-09-23): it is a hardware spinlock
      with per-core nesting. A lock only helps if both sides take it, though, and
      the scheduler's own run never did. Phase 4's "Known gap" item has that, closed
      2026-09-23 by keeping every scheduler call on Core 1.
- [x] All `TEMP DEBUG` instrumentation removed (gp14/gp15 toggles, serial
      alarm-status readback) — gp14/gp15 are genuinely free again for Phase 7.
      The permanent Core 0 startup banner/heartbeat added alongside it stays.

## Phase 2 — Service mode / programming track

- [x] IC choice resolved: same DRV8874 as main track, but actively
      current-limited via `VREF` and a specifically sized `IPROPI` sense
      resistor — worked out from TI's own datasheet formula, not a different
      part. Full design: `command_station_design.md`. Physical wiring list:
      `svc_track_wiring.md`.
      **Corrected 2026-08-25** (full-board bring-up on real hardware): the
      original design called for an external 7.5kΩ `IPROPI` resistor and
      `VREF`≈1.0V (≈300mA trip, ≈202mV at the 60mA ACK threshold) — this was
      never checked against the Pololu carrier's own schematic, which
      already has a 2.49kΩ resistor from `IPROPI`/`CS` to GND on-board.
      Adding an external resistor in parallel only lowers the effective
      value (raising the trip current, never lowering it), so the corrected
      design removes the external resistor entirely and relies on the
      carrier's own 2.49kΩ, with `VREF` retargeted to ≈0.336V to still land
      the trip point at ≈300mA.
      **Corrected again, same day, after physically building the first fix**:
      the carrier also ties `VREF` to `nSLEEP` (≈3.3V when awake) through
      its own on-board 10kΩ resistor, acting as a second, unaccounted-for
      top resistor in parallel with whatever's added externally. Found when
      a divider built from correctly-measured resistors (9kΩ/1kΩ,
      approximating the first-corrected 8.87kΩ target) still produced a
      voltage (573mV) the simple two-resistor math couldn't explain
      (≈336mV predicted). **Actual corrected top resistor: 75.0kΩ/1kΩ**
      (repeater: 11.0kΩ/1kΩ, ≈473mA target) — the 8.87kΩ/5.23kΩ values are
      superseded, not an alternate option. See `command_station_design.md`
      for the full corrected formula.
- [x] `RP2350DccDriver_svc_current_sense_read` written (`src/rp2350_dcc_driver.cpp`):
      reads `SVC_CS_PIN`/gp28 (ADC2), converts counts to approximate mA using
      this board's actual IPROPI circuit values (mV/mA = 1.1205, derived
      from the carrier's 2.49kΩ on-board sense resistor and DRV8874's
      450µA/A gain — corrected 2026-08-25, was 3.375 based on the wrong
      7.5kΩ assumption), wired into the `.ino`'s
      `dcc_config.service_track.current_sense_read`. Confirmed it's called
      from directly inside `DccConfig_58us_timer_isr()` (checked
      `dcc_config.c` directly, not assumed) — so it has to complete within
      the 58µs tick budget alongside both tracks' bit-encoder work. RP2350's
      ADC conversion is roughly 2µs, comfortably inside that, but **not yet
      measured for actual ISR overrun on real hardware**.
- [x] **`.ino` now calls `DccApplicationCommandStationServiceTrack_power_on()`
      at boot (2026-08-20)**, mirroring main track — was previously the one
      missing piece keeping service track electrically idle despite its
      driver callbacks already being wired. Not gated behind any
      `DCC_COMPILE_SERVICE_MODE_*` flag (those only guard the CV-programming
      task functions, confirmed by checking
      `dcc_application_command_station_service_track.h` directly — `power_on()`
      has no such guard). `enter_service_mode()` and the CV read/write
      functions are still never called — that's step 4 below, still open.
- [x] **Built and partially validated on real hardware (2026-08-25)**: full
      command station schematic breadboarded (all three DRV8874s + attached
      circuits) and brought up in stages. `svc_track_wiring.md`'s checklist
      items 1–2 (VREF measurement, ADC-scaling check with a known resistor
      load) done — see that doc's checklist section for the full trace,
      including the real bug this surfaced (`IPROPI` resistor value
      correction above) and two dead ends chased and ruled out along the
      way (a floating `PMODE` pin on main track's own DRV8874, unrelated to
      service track but found during the same bring-up session; and a real
      scope calibration fault on the bench scope's 5V/div range, caught by
      cross-checking against a multimeter on a known voltage before trusting
      it). Item 3 (current-limit trip test): **closed (the user, 2026-09-24)**,
      with the corrected `VREF`/`IPROPI` values in place; Phase 5's programming-track
      hard short also passed.
- [x] **`nSLEEP` not asserted during service track bring-up (2026-08-20) —
      diagnosed, initial fix attempt was wrong, corrected**: `SVC_PHASE`/gp16
      toggled correctly (confirmed on a bare pin) but `SVC_nSLEEP`/gp18
      stayed at 0V even after `power_on()` — isolated to the Pico side, not
      wiring, by checking gp18 directly.
      First hypothesis (wrong): assumed `dcc_application_command_station_service_track.c`'s
      `power_on()`/`power_off()` were missing `_interface->track_power_set()`
      calls that `main_track.c`'s versions have, and patched the vendored
      file to match — this failed to compile
      (`interface_dcc_application_command_station_service_track_t` genuinely
      has no `track_power_set` member; reverted immediately).
      Real root cause, confirmed by reading `dcc_config.c` directly:
      `config->service_track.track_power_set` (populated in the `.ino`'s
      `dcc_config`) is never actually read anywhere in `dcc_config.c` — only
      `.pin_toggle` gets wired through for service track's encoder interface.
      This is deliberate on OpenDccCLib's side (confirmed no bug): unlike
      main track, service track's power state is left for the application to
      manage directly, since it isn't meant to be powered continuously the
      way main track is. **Fix**: the `.ino` now calls
      `RP2350DccDriver_svc_track_power_set(true)` directly in `setup1()`,
      alongside (not instead of) `DccApplicationCommandStationServiceTrack_power_on()`.
      The `.track_power_set` field in `dcc_config.service_track` is dead/
      unused as far as OpenDccCLib is concerned — harmless to leave populated
      (keeps the struct shape consistent with main track) but worth knowing
      it's not what's actually driving the pin.
- [x] **Service track DRV8874 bring-up, confirmed on hardware (2026-08-20)**:
      bare DRV8874 wiring (`VREF` left open, same shape as main track's Phase
      1 bring-up). After the `RP2350DccDriver_svc_track_power_set(true)` fix
      above, `OUT1` shows a real square wave through the actual driver — not
      just the bare `gp16` pin. Current-limit behavior fully confirmed
      2026-08-26 — see the checklist entry above, item 3 done.
- [x] **`DCC_COMPILE_SERVICE_MODE_*`/`_TASK_*` flags turned on 2026-08-26**
      (direct, paged, register, task-detect — address mode left off, not
      needed yet) in `dcc_user_config.h`, and a serial debug command
      interface added to the `.ino` (`enter`/`exit`/`detect`/`read`/
      `write`/`readp`/`writep`/`readr`/`writer`) to actually call
      `enter_service_mode()` and the CV task functions — there was no
      LCC/display UI to trigger these through yet, and building that is
      Phase 4/7 work, not this. Runs on Core 1 (same core as `DccConfig_run()`
      — the established lock/unlock primitive is single-core-safe only, so
      calling into this from Core 0 would cross that boundary). Deliberately
      throwaway/debug, with an eye toward Phase 4 wiring real commands in
      from JMRI/DecoderPro over LCC instead.
- [x] **CV read/write (direct, paged, register) + mode detection fully
      validated against a real decoder, 2026-08-26**: `detect` reports
      `direct, paged, register` supported (`address` correctly absent — not
      compiled in). Direct mode: `read 1`/`read 3` returned `3`/`4`; `write
      1 100` then `read 1` round-tripped `100`. Paged and register modes
      then cross-checked against direct mode rather than just themselves:
      `readp 1`/`readr 1` both confirmed the `100` written via direct mode;
      `writep 3 50` was confirmed via a direct-mode `read 3`; `writer 3 75`
      was confirmed via a paged-mode `readp 3`. This is the Phase 2
      functional goal, done. Getting a trustworthy result along the way
      surfaced and fixed three real bugs in the vendored OpenDccCLib
      service-mode layer (unchecked `begin_operation()` return values
      wedging task/primitive state machines forever with no error, and a
      `NULL` function-pointer crash in `detect_mode()`'s address-probing
      stage when address mode isn't compiled in) — full write-up in
      `svc_track_wiring.md` checklist item 4.
- [x] **Service-track ACK regression (2026-08-27 through 2026-08-30) —
      found and resolved, four separate real issues, not one.** Sometime
      after the validation above, `read`/`readp`/`readr` all started
      returning zero/garbage against the same decoder and circuit. Full
      elimination trail was extensive (a dead output stage first blamed on
      a bad connection, RailCom A/B-tested twice, current-limit lifted
      entirely, decoder factory-reset, all three service modes checked,
      packet timing verified NMRA-compliant, signal integrity scoped clean
      right at the decoder) before the real causes were found, in order:
      1. **DRV8874 carriers were being actively damaged by the normal
         firmware iterate-compile-flash cycle itself** — `VIN` stays
         powered across every reflash, but `PH`/`EN`/`nSLEEP` are floating
         Pico GPIOs during the boot window before firmware configures
         them, so every single reflash re-creates an energized-bridge-with-
         undefined-control-inputs event (far more frequent than physical
         decoder hot-plugging). Confirmed with a clean control: the exact
         same commit and hardware that worked one morning failed
         identically by that afternoon, no other changes, after many
         reflashes. Degraded two separate carriers over the investigation
         (one to a fully dead output stage, one to a subtler state that
         still switched a clean square wave but couldn't sustain real ACK
         current). **Fix**: 10kΩ pull-down resistors on `PH`/`EN`/`nSLEEP`,
         right at each DRV8874, on all three instances (main, service,
         repeater) — see `command_station_design.md`'s DRV8874 section,
         item 3. Not yet carried onto the real PCB — open item in that
         KiCad project's own README.
      2. **`SVC_CS_PIN`'s current-sense signal had zero analog filtering.**
         The real ACK signal turned out to be only ~10mA above baseline —
         far smaller than the ~60mA NMRA-nominal figure everyone had
         assumed — so it was getting lost in per-58µs-tick switching noise
         of similar or larger magnitude. **Fix**: an RC low-pass filter cap
         at that ADC pin, settled at 0.68µF (τ≈1.69ms with the fixed
         2.49kΩ source resistance — smooths tick-level noise without
         meaningfully attenuating the real ~5-6ms-wide pulse; 1µF was
         tried and rejected for attenuating the real signal too much).
      3. **`USER_DEFINED_DCC_ACK_THRESHOLD_MA` (60) and
         `_DROPOUT_TOLERANCE_US` (116) in `dcc_user_config.h` were tuned
         for a much larger, cleaner ACK signal than this decoder/circuit
         actually produces.** A live scope capture on the now-filtered CS
         node finally caught the real event directly: a genuine sustained
         ~5-5.6ms plateau, only ~10mA above baseline — real, but far
         smaller and noisier than assumed. Lowered threshold to 25mA (low
         enough to engage the real signal, still above the idle noise
         floor) and raised dropout tolerance to 232µs (~4 samples, still
         well under the 5-7ms duration window) so the duration-based
         detection logic could tolerate the real signal's inherent jitter.
         Took the observed success rate from ~9% (1 real detection in 11
         attempts) to non-zero on every attempt, exact-correct roughly
         half the time.
      4. **Neither `DccServiceModeTaskDirect_read_cv()` nor `_write_cv()`
         has any internal retry** — each of the 8 per-bit ACK checks (read)
         or the single verify step (write) is a lone, un-repeated shot, so
         occasional marginal noise still flips a bit here and there even
         with 1-3 fixed. Rather than chase the analog signal further past
         the point of diminishing returns, added redundancy at the
         application layer instead (`.ino`, not the library):
         `read1x <cv> <N>` runs N repeated reads and reports a majority
         vote with the full tally; `write1x <cv> <value> <N>` retries the
         write+verify sequence up to N times, stopping at the first
         success. `read1x 1 20` reliably lands ~19/20 votes on the known-
         correct value. **Use `read1x`/`write1x`, not `read`/`write`
         directly, for any CV operation that needs to be trusted.**
      5. **(2026-09-16, first power-up of the v1C PCB) The ACK threshold
         was absolute milliamps, so it was really a property of one
         carrier's IPROPI offset.** Symptom: `read1x 1 20` → 0 with 20/20
         votes, `read` → SUCCESS value 0, `write1x` → VERIFY_FAIL every
         time, `detect` hung — i.e. zero ACKs ever seen, not noise. DCC on
         the service rails, VREF (331.5mV) and the decoder were all fine.
         CS pin idled at 6.2mV ≈ 5.5mA on the fresh carrier. The DRV8874
         datasheet specs IPROPI's low-current accuracy as a fixed per-chip
         offset of ±30mA (IOUT < 0.4A); the August carrier read high enough
         that idle + the ~10mA ACK cleared 25mA, this one doesn't. **Fix**
         (application glue only, library untouched):
         `RP2350DccDriver_svc_current_sense_read()` now returns mA above a
         tracked idle baseline — slow tracking (τ≈60ms) while within +4mA,
         frozen during an excursion so an ACK can't lift it, fast relearn
         after 12ms so a genuinely new operating point can't deadlock it —
         and `USER_DEFINED_DCC_ACK_THRESHOLD_MA` 25→6 is now a margin above
         baseline, which is how S-9.2.3 defines an ACK to begin with.
         Result on v1C with no hardware change: `read1x 1 20` → 100 with
         20/20 votes, `write1x` SUCCESS on attempt 1, better than the
         breadboard's best. Detection is now carrier-independent.
         Side finding: the v1C schematic has 100nF at `SVC_CS` (C7), not
         item 2's 0.68µF — the fix reached the docs but not the schematic.
         Tracked as open item 6 in the KiCad project README.
      Full step-by-step elimination trail (what was ruled out and why,
      not just the final causes) is in this session's project memory,
      not reproduced here — see `svc_track_wiring.md` checklist item 5
      for the shorter version alongside the rest of the wiring checklist.

## Phase 3 — RailCom (global Channel 2 detector)

- [x] **ROOT CAUSE of "no RailCom ever" found and fixed, 2026-09-16, on the
      v1C PCB: the cutout was armed one half-bit early and truncated every
      packet's end bit.** Proof: `loco 100` headlight OFF with
      `DCC_COMPILE_RAILCOM` on, ON with it compiled out; lamp verified on
      LokProgrammer; CV29 = 14, CV1 = 100; service-track reads 20/20. The
      decoder was rejecting every main-track packet, so it never had a packet
      to answer — the detector was never the problem. Mechanism in
      OpenDccCLib's `dcc_bit_encoder.c`: the state machine runs on the tick
      that *begins* a bit's second half (it has to, to choose the next bit
      type), and `_tick_handle_end_bit()` arms the cutout one-shot from that
      same tick, i.e. from the MIDDLE of the end bit. With the 26µs default
      the bridge braked 26µs into the end bit's second half → a 26µs
      half-bit where S-9.1 requires 52–64µs → malformed end bit every packet.
      **Fix, `.ino` config only**: `.railcom_cutout_start_delay_us =
      DCC_RAILCOM_CUTOUT_START_DELAY_US + DCC_ONE_BIT_HALF_PERIOD_US` (84µs),
      which lands T_CS 26µs after the end bit's real last edge; Ch1/Ch2/T_CE
      are all measured from the actual cutout start so they stay per RCN-217
      Table 1. Library untouched — **this is a library bug and belongs
      upstream** (the arming point should be the end of the end bit, or the
      default delay should include the half-bit). Result: headlight ON with
      the cutout active, and `SENSE_TAP` shows a real RailCom burst inside the
      cutout (Ch1 group ~80µs in, gap, Ch2 group) — the first genuine decoder
      transmission this project has captured.
      **Immediately behind it, a second blocker of my own making**: the
      pre-opto gate specified on 2026-09-05 was a NOR, but both LM393
      sections on this board idle HIGH and an excursion pulls one LOW, so a
      NOR never toggles (`COMP_OUT` scoped flat). Must be a **NAND**
      (74LVC1G00GV, same SOT-23-5 pinout as the 1G02 fitted). Schematics (v1C
      and `RPiPico_CS_alt`) corrected, `command_station_design.md` isolation
      section updated. End-to-end console decode still pending the part swap
      (or the no-parts bodge: lift IC1, bridge pads 1-2-4; lift IC2, bridge
      pads 1-4 — the v1B topology).

- [x] **2026-09-23: the library bug above got its real upstream fix.** Jim
      Kueneman's [PR #4](https://github.com/JimKueneman/OpenDccCLib/pull/4)
      defers the cutout arm one tick, to the tick whose pin toggle actually
      *is* the end bit's last edge (`dcc_bit_encoder.c`'s
      `railcom_cutout_arm_pending`), instead of arming from the middle of
      the end bit. Re-vendored into this project's `src/dcc/dcc_bit_encoder.c`/
      `.h` the same day, and the `.ino`'s `+DCC_ONE_BIT_HALF_PERIOD_US`
      workaround above removed (back to the plain
      `DCC_RAILCOM_CUTOUT_START_DELAY_US` default) — see
      [upstream_fixes/README.md](upstream_fixes/README.md) U8. Compiles
      clean: 255,092 bytes flash (12%), 52,180 bytes RAM (9%), no warnings.
      Jim is asking for exactly this bench test before he merges PR #4: does
      F0 still come on with the cutout compiled in, and do Channel 1 ADR
      replies and POM read-backs still come through, same as they did with
      the workaround. **PASSED (the user, 2026-09-23): all three** -- F0 comes
      on with the cutout compiled in, Channel 1 ADR replies come through, and
      POM read-backs work, with no workaround in the sketch.

- [x] **Opto-isolated front end built and validated stage-by-stage on real
      hardware, 2026-08-26**, closing a loop from `command_station_design.md`/
      `bom.md`/`railcom_detector_front_end.svg` through to a wired connection
      at the RP2350. Bring-up needed a real current loop first (a 540Ω test
      load bridging `OUT1`→`KIN`→`R1`→`KOUT`→load→`OUT2`, since there was no
      actual rail on the bench) — without it the whole front end sat on a
      dead branch with no current flowing at all, which was the root cause of
      the first several "nothing here reads right" symptoms, not a fault in
      the analog stages themselves.

      Three real bugs found and fixed along the way, none of them in the
      analog design itself:
      - The two 1N4007 rectifier diodes were tapped from `KOUT` (the sense
        resistor's own tiny ~60mV signal — far too small to ever forward-bias
        a silicon diode) instead of `OUT2` (the full ~42Vpp driver
        differential). Fixed in both `RPiPico_CommandStation_daugher_v1B` and
        `RailCommDetector_v1C` schematics — the 1N5822 Schottky clamp pair
        correctly stays on `KIN`/`KOUT`, only the rectifier needed to move.
      - A brief current-starvation red herring at very light test-load
        current (~25-30mA) made the negative rectifier path look broken; it
        wasn't — more loop current (a heavier test load) resolved it, and a
        real track load would never be this light.
      - The L79L05 negative regulator's TO-92 "(bottom view)" pinout diagram
        got mirrored against the front/flat-face reading, swapping GND and
        VOUT — the chip ran hot enough to burn a finger while its "output"
        read near-zero. A second, independently-fresh chip reproduced the
        identical symptom, which is what pointed at orientation rather than
        a bad part. Documented in `bom.md`'s L79L05 row.

      Full validation chain, each stage confirmed on the bench once the loop
      and the above bugs were sorted: `RECT_NODE`/`RECT_NODE_NEG` (+14.5V/
      −14.5V raw, +5V/−5V regulated), `REF+`/`REF-` (+9.8mV/−10mV, matching
      the corrected 100kΩ/200Ω divider math confirmed earlier against
      MTB-RC's real schematic), `Comp_Out` (clean swing between +4.1V
      unasserted and −4.3V asserted — LM393's open-collector output pulls to
      V− when asserted, not to GND, which is correct behavior for this
      split-±5V design, not a fault), and the opto's isolated-side output
      (3.25V idle / 257mV asserted — correctly UART-idle-high, pulled low on
      detection, exactly the polarity OpenDccCLib's RailCom UART needs).
      Physically wired to the RP2350's UART RX pin.

      This was all validated with a plain resistive test load, not real
      RailCom data — see the next checklist item for actual byte-level
      validation against a transmitting decoder.
- [x] Wire opto output to the UART chosen in Phase 0 — done as part of the
      bring-up above.
- [x] **Cutout-timing driver callbacks implemented and confirmed on real
      hardware, 2026-08-26**: `RP2350DccDriver_railcom_timer_start`/`_stop`
      (a genuine one-shot via the SDK's `add_alarm_in_us`/`cancel_alarm`,
      separate from the shared 58µs repeating timer, since the cutout
      state machine's DELAY/SETTLING/CH1/GAP/CH2 phases each need a
      different one-shot period), `railcom_begin_cutout`/`_end_cutout`
      (toggling `MAIN_ENABLE`), and `railcom_uart_rx_enable`/`_disable`/
      `_read` (against `RAILCOM_UART`/Serial2, initialized once at
      250kbaud, enable/disable flush the RX FIFO rather than re-init the
      peripheral each cutout — see `rp2350_dcc_driver.h` for why; SUPERSEDED
      2026-09-21: that flush ate the decoder's first byte, see Phase 5's
      "round 2" note -- the FIFO is now read directly and emptied once per
      cutout). Wired
      into `dcc_config.railcom_timer_start`/`_stop` and
      `dcc_config.main_track.railcom` in the `.ino`. `DCC_COMPILE_RAILCOM`
      turned on. Compiled clean.

      On the bench: `MAIN_ENABLE` correctly pulses low once per real DCC
      packet (not spuriously — an initial no-load test showed a rapid,
      narrow, ~50-100µs-repeat pattern that turned out to be a test-setup
      artifact, resolved once the loop current was reconnected), width
      measured at 454µs (matches T_CE almost exactly), `MAIN_PHASE` keeps
      clocking normally through the whole cutout window (encoder doesn't
      stall, matching the documented "continuous-clock RailCom" design),
      and `RAILCOM_RX`'s isolated output responds correctly and quickly
      (~3µs analog propagation lag) to `MAIN_ENABLE`'s own transitions —
      rising to idle-high the instant the bridge tristates (no current
      through R1 during cutout) and dropping back low the instant normal
      drive resumes.

      **Open, deferred rather than chased further by hand**: the measured
      454µs low-width matches `T_CE` (cumulative time from packet-end),
      not `T_CE - T_CS` (428µs) — suggesting the 26µs DELAY phase may be
      compressed by one-shot timer scheduling overhead rather than
      genuinely waited out. Confirming this precisely needs either a
      cleaner debug signal (a spare-GPIO toggle marking exactly when
      `DccRailcomCutout_begin()` arms DELAY, to compare against
      `MAIN_ENABLE` without needing to visually locate the packet's end
      bit in a `MAIN_PHASE` bit pattern) or empirical evidence from the
      next checklist item — if this compression is real and significant,
      it should show up as corrupted/missed reception once tested against
      a real transmitting decoder; if it's fine in practice, no fix
      needed.
- [x] Validate actual byte reception (address broadcast, POM ack) against a
      real RailCom-transmitting decoder — the practical judge of whether
      the DELAY-phase timing question above actually matters.

      **Done, 2026-09-19** (commit `0ec9fe1`), on the ESU test decoder at
      address 3, cross-checked against LokProgrammer: Channel 1 alternates
      ADR1 0x00 / ADR2 0x03 (address 3) on every cutout, idle Channel 2
      traffic is DYN, and `pom` verifies for CV9, CV5 and CV6 each got one
      reply carrying 40, 255 and 88 — matching LokProgrammer exactly. No
      INVALID datagrams, so by this item's own criterion the DELAY-phase
      question above needs no fix (not re-measured on a scope).

      The odd decodes seen after the 2026-09-16 cutout fix were not timing
      either: the 4/8 encode/decode tables in `dcc_railcom_utilities.c` were
      not the standard code words, so every datagram decoded wrong (CV1 = 3
      read back as 19; address datagrams showed up as "info1"). Replaced
      from NMRA S-9.3.2 Table 2 in that same commit, which also fixes two
      more bugs that were hiding POM replies: POM packets built with
      `repeat_count = 0` (never transmitted) and Channel 2 replies thrown
      away when followed by ACK filler.

      The two paths that first run didn't cover — `pom 3 1 x` (CV1
      readback) and `rcread 3` — were run afterwards, the same day, and
      also gave the proper results.

## Phase 4 — LCC integration

Branch: `phase4-lcc-integration`. Taking the items below in order.

- [x] Timer core-affinity question, resolved 2026-09-19 (source-traced against
      the vendored Pico SDK, not guessed): `add_repeating_timer_us()`'s
      "default" alarm pool binds its IRQ to whichever core runs the one-time
      C-runtime startup sweep — Core 0, always, before Core 1 launches —
      regardless of which core calls it. So the shared 58us tick has been on
      Core 0 since the Phase 1 fix (`7a0c5f1`), not Core 1 as the design
      assumed. Also root-caused the *original* abandoned raw-timer attempt
      while investigating: it enabled the IRQ at the NVIC but never at the
      timer peripheral itself (`timer_hw->inte`) — an unrelated, mundane bug
      that would have failed on either core, not a platform limitation.
      Fixed by creating an explicit alarm pool from Core 1's `setup1()`
      (`alarm_pool_create_with_unused_hardware_alarm()`, which goes through
      the SDK's own correct enable sequence) instead of using the default
      pool — both the shared 58us tick and the RailCom cutout one-shot timer
      (same underlying issue) now share this pool. See
      `src/rp2350_dcc_driver.h`/`.cpp` for the full trace and implementation.
      **Confirmed on real hardware 2026-09-19** — reflashed, RailCom works
      (both timers now firing from the Core-1-bound pool, cutout timing
      included).
- [x] Upgrade `RP2350DccDriver_lock_shared_resources`/`unlock` from the Phase 1
      single-core (IRQ save/restore) implementation to a real cross-core-safe
      primitive — required once Core 0's LCC traction handlers start touching
      scheduler state that Core 1's ISR also touches. Now a claimed hardware
      spinlock plus per-core IRQ disable and per-core nesting depth (indexed
      by `get_core_num()`). **Latent hazard flagged for the next two items**:
      Arduino-Pico's `main.cpp` launches Core 1 and then runs Core 0's
      `setup()` with no barrier between them, so Core 0's future `setup()`
      code must not call `lock()`/`unlock()` before Core 1's
      `RP2350DccDriver_initialize()` has claimed the spinlock — see the
      header comment right above the lock declarations for the two ways to
      sequence this correctly.
- [x] CAN driver, done 2026-09-19, **not yet confirmed on hardware**. Turned
      out to be a much bigger task than "one driver file": `rpi_pico_can_drivers.cpp`
      itself depends on the full OpenLcbCLib stack, not just the CAN layer, so
      this step ended up vendoring the whole library and standing up a
      minimal LCC node, not just a driver.
      - **Vendored** (mechanical copy, byte-identical to the local upstream
        OpenLcbCLib copy — verified — and to Turntable's own copy of the same
        three directories, so no undocumented local patch was lost by not
        copying from Turntable instead): `src/openlcb/` (56 files),
        `src/drivers/canbus/` (27 files), `src/utilities/` (4 files). Ledger:
        [upstream_fixes/README_openlcb.md](upstream_fixes/README_openlcb.md).
      - **Copied + adapted from Turntable** (own v3.0 Node board, real
        hardware fixes — not vendored/protected, edit freely, see
        `upstream_fixes/README_openlcb.md`'s note on this): `src/pico/
        rpi_pico_can_drivers.h/.cpp` (SPI0 remap for gp0-4, MCP2517 pre-reset
        race fix). CAN pins needed no new wiring — `board_configs/
        BoardPins_Node_v30.h` already had `MCP2517_*` on gp0-4 from Phase 0,
        unused until now.
      - **Deliberately NOT ported yet** (Phase 4 step 5's job, not step 2's —
        **all of it done in step 5, 2026-09-20: see the CDI item below**; this is
        the state step 2 left): real EEPROM-backed config-memory storage, `NodeIdentity.*`
        (protected-NVM node-ID persistence + `EEPROM_VERSION` marker per
        LCC_NODE_STANDARD.md §7.1), and a real CDI. `rpi_pico_drivers.cpp`'s
        `config_mem_read`/`write`/`nvm_raw_read`/`write` are stubs returning 0;
        `openlcb_user_config.c`'s `.cdi = NULL` and several `address_space_*.present`
        flags are `false` to match. The 100ms timer and cross-core lock in that
        same file ARE real (needed for basic alias/login, not config-memory).
      - **Node ID is a hardcoded placeholder**, `.ino`'s `NODE_ID_DEFAULT`
        `0x050101019401` — trailing byte `0x01`, distinct from the other four
        nodes' (Turntable `0x19`, Roundhouse `0x36`, Clock_Lights `0x00`,
        PixelLights `0xFF`, Booster `0x50`) but not yet confirmed as the
        permanent choice. Trivial to change; a `#define`, not baked into any
        persisted state yet. **Since step 5 it is only the fallback** for a
        board whose EEPROM has no provisioned ID (`N<12 hex>` then `Y` on the
        serial console provisions one, per Node Standard §7.1).
      - **Confirmed visible in JMRI 2026-09-19.** The bench test surfaced and
        fixed three real bugs along the way, none of which turned out to be
        the actual cause: a missing `can_user_config.h` (compile error --
        the library hard-requires the file to exist even though its own
        comment describes only the *values* inside as optional), a
        `can.begin()` errorCode silently unreachable (checked only under a
        disabled debug flag, and captured into a `uint16_t` that would have
        truncated the top 4 possible error bits even if the check had run),
        and a misleading Node ID debug print (a hi/lo 32-bit HEX-print split
        dropped each half's own leading zero). Chasing the actual "not
        visible" symptom further added `RPiPicoCanDriver_print_error_counters()`
        (reads the MCP2517FD's own TX/RX error counters directly off the
        chip) — TEC/REC read 0 throughout, which is what proved the CAN bus,
        bit-timing and wiring were fine all along. Root cause turned out to
        be **JMRI itself pointed at the wrong COM port** — nothing wrong with
        this node at all. Left in place as a reusable bench utility, no
        longer auto-called every 2s from `loop()`.
- [x] Wire LCC Traction Protocol handlers to OpenDccCLib's scheduler
      (throttle commands in → DCC packets out), done 2026-09-19,
      **hardware-confirmed with a real JMRI throttle 2026-09-20** (loco,
      speed, lights and functions all controllable). Turned on
      `OPENLCB_COMPILE_TRAIN`/`_TRAIN_SEARCH` in `openlcb_user_config.h`,
      raised `USER_DEFINED_NODE_BUFFER_DEPTH` 1→5 (command station + 4
      trains, matching `USER_DEFINED_TRAIN_NODE_COUNT`). New
      `src/application_callbacks/callbacks_train.h/.cpp` bridges the two
      libraries:
      - **Train Search → dynamic node creation.** When a throttle searches
        for a DCC address with no train node yet, `on_search_no_match`
        creates one (`OpenLcbConfig_create_node` + `OpenLcbApplicationTrain_setup`
        + `_set_dcc_address`/`_set_speed_steps(128)`) and returns it; the
        library builds the Producer Identified reply automatically. This is
        the mechanism a real command station needs (JMRI doesn't need to
        know in advance which DCC addresses exist) — confirmed against the
        vendored library's own historical design docs
        (`OpenLcbCLib/documentation/working_plans/archive/plan_item_4_train_search_allocate_COMPLETE.md`)
        and the actual shipped `protocol_train_search_handler.c`, which
        disagree slightly on the exact function name (the plan draft used a
        different name than what actually shipped) — went with the real
        source, not the plan doc.
      - **Speed/function/e-stop/heartbeat receive-side callbacks** translate
        into `DccApplicationCommandStationPacket_load_speed_128/_28/_14` /
        `load_func_group_*` / `load_func_f13_f20`/`_f21_f28` +
        `DccApplicationCommandStationMainTrack_add_to_auto_refresh`, using
        each train node's own configured DCC address
        (`OpenLcbApplicationTrain_get_dcc_address`/`_is_long_address`/
        `_get_speed_steps`). Every DCC scheduler call is wrapped in
        `RP2350DccDriver_lock_shared_resources()`/`unlock()` — this is
        exactly the Core-0-LCC-vs-Core-1-DCC-scheduler pairing that lock was
        upgraded for in step 1.
      - **Only the receive side is wired.** `openlcb_application_train.h`'s
        own send helpers (`OpenLcbApplicationTrain_send_set_speed` etc.) are
        for a node acting as a *throttle*, which CommandStation never is —
        left unused, not a gap.
      - **Two judgment calls**, both flagged in `callbacks_train.cpp`'s own
        header comment when written, **both checked against JMRI and OpenMRN
        source on 2026-09-20 while researching step 4 — and both were wrong in
        ways the bench testing (short address 3, "controls work") could not
        show. Both fixed.**
        1. **Speed scaling — was wrong.** The OpenLCB float16 speed is metres
           per second, and JMRI/OpenMRN treat one DCC speed step as one scale
           mph (0.44704 m/s; 126 mph = 56.33 m/s = full 128-step throttle;
           OpenLCB_Java `TractionControlRequestMessage.MPH`, JMRI
           `OlcbThrottle`). The bench log proves it: JMRI's Set Speed values
           `0x4642`, `0x4878`, `0x4924` are exactly 14, 20 and 23 mph. The bridge
           had treated the magnitude as directly in steps, so every loco ran at
           **0.447× the speed the throttle asked for** (a full slider gave about
           step 57 of 126). Now `_dcc_speed_code()` converts m/s → mph → step
           (same range in 28- and 14-step modes); a small nonzero speed never
           rounds down to stop or e-stop, and a NaN speed is an e-stop (JMRI reads
           it that way too). **Expect locos to run about 2.2× faster at the same
           slider position than before this fix — that is the intended speed.**
        2. **Train node IDs — wrong for long addresses.** `06.01.00.00.xx.xx` is
           the block the OpenLCB Unique Identifiers standard reserves for DCC
           locomotives (JMRI's `guessDCCNodeID` cites it; OpenMRN's
           `TractionDefs::NODE_ID_DCC`). Short address: as-is in the low 16 bits
           (matches the traffic seen on 2026-09-19). Long address: ORed with
           `0xC000`. The bridge used `0x8000` and a `0x7FFF` decode mask, so JMRI's
           ID for long address 1234 (`…C4D2`) decoded as address `0x44D2` — long
           addresses through JMRI's Verify Node ID path would have created a node
           for a nonexistent address. Now encoded/decoded the JMRI/OpenMRN way, and
           a node is only created for the *canonical* ID of a valid address, so an
           odd client-guessed ID cannot give one loco two node IDs. Short
           addresses are unchanged. **Long addresses confirmed on hardware (the user,
           2026-09-24): the locomotives in the OpenDccCLib refresh-pacing tests
           (issue #5 / PRs #9-#10) used long addresses: "that works fine."**
      - **JMRI does not use Train Search to acquire a train** (found the hard
        way, first bench test 2026-09-19: track power events arrived but no
        decoder control at all). It sends `MTI_VERIFY_NODE_ID_GLOBAL`
        (`0x0490`; CAN ID `0x19490xxx`) naming the well-known node ID for the
        DCC address, and only creates the throttle once something answers.
        `on_search_no_match` — the only place train nodes were created — never
        fires for that. Fixed by watching for that exact frame in
        `CallbacksCan_on_rx` (`callbacks_can.cpp`) and creating the node from
        `CallbacksTrain_ensure_node_for_verify_id()` (`callbacks_train.cpp`),
        which shares `_create_train_node()` with the Train Search path. CAN ID
        layout for a global message, derived and cross-checked against several
        frames in the same log: `0x19000000 | (MTI << 12) | source_alias`.
        The first query that triggers creation goes unanswered (a new node has
        no alias yet); JMRI's retry finds the logged-in node.
      - Per-train SNIP identity reuses the main node's own
        `node_parameters_t` (same name/model for every dynamically-created
        train) rather than a distinct one per DCC address — consistent with
        config-memory/CDI still being entirely step 5's job for every node,
        not a new gap specific to trains.
      - Global e-stop/e-off events fire once per train node (dispatched by
        the library to each in turn) and are handled as N per-address e-stops
        rather than one DCC broadcast-stop packet — simpler, obviously
        correct, and a documented bandwidth optimization opportunity for
        later, not a correctness gap.
      - **Controller assign/change requests always accept** ("steal"
        behavior, matching most simple command stations) — there's no
        display yet (Phase 7) to prompt a human either way.
      - **Bench-tested with a real JMRI throttle 2026-09-20**: train created,
        speed, direction, lights and functions all work. JMRI's e-stop button
        and heartbeat-timeout behavior were not exercised separately.
- [x] **LCC track power (JMRI's power button)**, implemented 2026-09-20,
      **hardware-confirmed 2026-09-20** (all functions and start/stop as
      designed after the JMRI restart). JMRI's power button does not talk to the
      command station directly; it produces the well-known events Emergency
      Off (`01.00.00.00.00.00.FF.FF`, power off) and Clear Emergency Off
      (`…FF.FE`, power on) — seen alternating as PCERs in the first bench
      test's log while the power button was toggled. Which ID means which
      comes from the vendored `openlcb_defines.h` (Emergency *Off* = FFFF,
      Clear Emergency Off = FFFE, Emergency *Stop* = FFFD, Clear Emergency
      Stop = FFFC), not from the traffic itself — the log shows the IDs, not
      which button press sent which. Nothing acted on them for the track itself
      before this: train nodes already turned them into per-loco e-stops, but
      the main track stayed energized, which is what "power on/off doesn't
      work" was. New `src/application_callbacks/callbacks_power.h/.cpp`:
      the command station's own node is registered as consumer AND producer of
      both events (so it answers the Identify Consumers/Producers JMRI sends at
      startup with the real state) and `on_consumed_event_pcer` records the
      requested state; `loop1()` applies it on **Core 1** via
      `DccApplicationCommandStationMainTrack_power_on()`/`_off()`.
      - **Why applied on Core 1 and not called from the LCC callback:**
        `power_on/_off` start/stop the bit encoder and adjust the shared
        timer's reference count — state the 58µs ISR on Core 1 reads and writes
        every tick with no lock. `RP2350DccDriver_lock_shared_resources()`
        taken from Core 0 does not exclude that ISR (see the known-gap item
        below), so a Core 0 call would race it.
      - **First bench test 2026-09-20: the switching works; the "lost
        control" was not caused by power.** Both log lines appeared on every
        press, and the temporary self-check (`[power check …]` lines from
        `callbacks_power.cpp`, `RP2350DccDriver_main_diag`) showed the DCC
        engine restarts cleanly: 500 ms after Power ON, 6978 PHASE edges and 74
        completed packets with nSLEEP=1/EN=1 (an idle-only stream works out to
        about 78 packets per 500 ms, so that is a normal stream); after Power
        OFF, 0 edges, 0 packets, nSLEEP=0. The boot log then showed the real
        cause of the lost control: JMRI was sending a multi-frame Assign
        Controller (`1163…`/`2163…`) to alias **0x163**, the loco's train-node
        alias from the earlier session, but that boot allocated only alias
        0x549 — the train node did not exist, and no Verify Node ID Global ever
        arrived to create it (see the train-node item below). It began with the
        reflash that installed the power build, not with the power cycle: the
        power test happened right after that reflash. An earlier version of
        this note said the cause was unknown; that rested on assuming the train
        node still existed in that session, which was never checked.
        **Confirmed the same day:** after restarting JMRI the retest passed —
        train node re-created, all functions and start/stop as designed, three
        Power Off/On cycles with 59–60 packets per 500 ms after each ON. The
        bench self-check has been removed (git history has it as `d27e74e` if
        it is ever wanted again).
      - **Main track only.** The service/programming track is not part of
        layout operation and is left to the serial service-mode console.
      - **Boot state unchanged: main track powers up ON** (`setup1()` calls
        `power_on()`). Many command stations boot with power off; if that is
        wanted, change `setup1()` and the two initial values in
        `callbacks_power.cpp` together.
      - **After Emergency Off → Clear Emergency Off, locos do NOT resume on
        their own** (current default). The per-train handler replaces each
        loco's speed slot with an e-stop packet on Emergency Off and
        `on_emergency_exited` deliberately does nothing (`callbacks_train.cpp`),
        so a loco waits at e-stop until the throttle sends a new speed —
        safer than lurching off at its old speed when power returns, but the
        vendored library's own comment (`protocol_train_handler.c`) reads the
        Train Control standard as *resuming* at Set Speed.
        **Decided 2026-09-20 (user): this becomes a CDI-selectable option, not
        a hard-coded choice** — logged under the CDI item below. Nothing to
        build until the CDI exists.
      - **Local power cuts are announced since 2026-09-21 (Phase 5, bench test
        pending):** a short-circuit trip goes through the same request/apply path and
        produces the Emergency Off event so JMRI's indicator follows (see Phase 5); a
        watchdog trip (5c) is not built.
      - Watch for: train nodes register themselves as consumers of both events
        with status `SET` regardless of real power state
        (`openlcb_application_train.c`), so once a train node exists the
        network sees two contradictory Consumer Identified replies (no problem
        was reported in the 2026-09-20 retest, where a train node existed). If JMRI's
        power indicator misbehaves after a throttle is acquired, that is the
        first suspect.
- [x] **Train nodes do not survive a reboot, and JMRI keeps the stale alias**
      — **fixed by step 5, 2026-09-20: option (1) below is built (the
      remembered-locomotive list in the EEPROM, see the CDI item); bench-confirmed
      2026-09-21 (user report: item 6 of the step-5 bench list passed as written — a
      throttle stayed usable across a command-station reboot with no JMRI restart).
      The remembered loco was RETAINED in the CDI (user report, 2026-09-21) — read as
      the documented "Known limit" in `callbacks_train.cpp` now seen on the bench with
      JMRI: after the reboot JMRI did not re-assign, so the throttle's release was not
      matched and the entry stayed. It is cleared in the CDI or with `trainsclear`.**
      Original
      analysis kept:
      (found 2026-09-20, from the boot log above). Train nodes are created on
      demand (Train Search / Verify Node ID Global) and exist only in RAM.
      After any command-station reboot — a reflash, a power loss — JMRI still
      holds its cached alias→node mapping for each loco it has used (the alias
      is deterministic from the node ID; DCC address 3 is always 0x163) and
      sends addressed Train Control messages straight to it without a Verify
      Node ID Global, so nothing re-creates the node and throttle control fails
      silently until JMRI itself is restarted. Expect this after every reflash
      during development. Options, in order of preference:
      (1) persist the list of active train addresses and re-create those nodes
      at boot — each logs in again with the same alias, so JMRI's cache is
      valid again, and announces Initialization Complete; needs step 5's
      storage, which should be the I2C EEPROM rather than flash, since a flash
      erase stalls both cores and with them the DCC ISR;
      (2) interim — **implemented 2026-09-20**: `CallbacksTrain_create_boot_nodes()`
      (called from `setup()`) creates the train nodes listed in
      `callbacks_train.cpp`'s `_boot_trains[]`, currently just loco 3, so the
      node re-appears at boot with the same alias and JMRI's cached mapping is
      valid again. A dev convenience that hard-codes the test loco;
      (3) workaround for any address not in that list: restart JMRI after a
      command-station reboot.
      Item stays open until (1) replaces the hard-coded list. **(1) has now
      replaced it**: `_boot_trains[]` is gone, `CallbacksTrain_create_boot_nodes()`
      reads the list from configuration memory. What is left of the problem is only
      what the policy cannot know: see "Known limit" in `callbacks_train.cpp`.
- [x] **Known gap — cross-core protection of the scheduler is weaker than the
      step 1/3 notes claim** (found 2026-09-20 while designing the power
      item). `RP2350DccDriver_lock_shared_resources()` is only taken by
      Core 0's train bridge and by the RailCom decoder; `DccConfig_run()` →
      `DccScheduler_run()` on Core 1 reads the same slot array *without* it, and
      the 58µs ISR takes no lock either. So the bridge's
      `add_to_auto_refresh` calls are not actually mutually exclusive with the
      scheduler's own reads. Practical impact judged low: a torn packet
      (half old, half new) fails its XOR error-detection byte and decoders
      discard it, the slot is refreshed again within milliseconds, and the
      bridge uses only auto-refresh slots (so `run`'s one-shot deactivation can
      not eat an insert). Not fixed here. Two clean options if it is wanted:
      (a) a small command queue Core 0 fills and `loop1()` drains, so every
      scheduler call happens on Core 1 (no lock needed at all), or (b) make
      `DccConfig_run()` take the config's own `lock_shared_resources` around
      `DccScheduler_run()` — a library change, which per the vendored-library
      rule would go into `upstream_fixes/` as a suggested patch.
      **Closed 2026-09-23 with option (a).** It mattered more once the refresh pacing
      (upstream #9/#10) gave each slot counters that both cores would touch.
      - `callbacks_train.cpp` no longer calls the scheduler. Speed, function and
        e-stop updates go into a 64-entry single-producer/single-consumer queue.
      - `CallbacksTrain_dcc_run()` applies the queue from `loop1()`, just before
        `DccConfig_run()`, so every scheduler call now happens on Core 1. The console's
        own calls were on Core 1 already.
      - The queue is FIFO, so the last command for a slot still wins.
      - The transmit ISR was never part of the race: `DccBitEncoder_load_packet()` copies
        the packet into the encoder's own buffer.
      - Builds clean in both configurations: 256,868 bytes flash, +904 bytes RAM for the queue.
      **Bench, the user, 2026-09-24: all pass** -- throttle speed, direction and functions
      (F13+ included), a JMRI global Emergency Stop with two locos moving (both stopped),
      clearing it per "behavior after power returns", power off/on from JMRI, and one
      throttle kept moving while another loco runs. That build also carried upstream #10's
      review fix (`upstream_fixes/README.md`, U9).
- [x] **Set Speed no longer reaches the track during a global emergency**,
      fixed 2026-09-20, **bench-tested 2026-09-20, works as designed.** Found while checking the
      library to log the CDI option below: `_handle_set_speed` in
      `protocol_train_handler.c` stores the new speed and calls
      `on_speed_changed` unconditionally, and `CallbacksTrain_on_speed_changed`
      never looked at `global_estop_active`/`global_eoff_active`. So while a
      global Emergency *Stop* was active (track power stays on), a throttle
      speed change replaced the e-stop packet in that loco's speed slot and the
      loco moved — contradicting the rule the library itself quotes from the
      Train Control standard ("the train remains stopped while ANY of the three
      states is active"). Emergency Off was less exposed, since the track is
      dead while it lasts, but a speed set during it took effect the instant
      power returned. Now `on_speed_changed` returns early, printing `Train N:
      Set Speed held, global Emergency Off|Stop active`, while either flag is
      set; the library has already stored `set_speed`, so nothing is lost.
      - A point-to-point e-stop needs no such check: the library clears its
        `estop_active` itself before calling `on_speed_changed`, since a new Set
        Speed is how that one ends.
      - **Consequence under the current default:** a speed commanded *during*
        the emergency is stored but never sent, and `on_emergency_exited` does
        not apply it at exit either, so the throttle has to send a fresh speed
        after the emergency clears (in JMRI, nudge the slider). The CDI resume
        option below would send the stored `set_speed` at exit, which includes
        such a speed.
      - **Bench test:** Power Off in JMRI, move the speed slider (serial shows
        the "held" lines), Power On — the loco must stay stopped until the
        slider is moved again. A global Emergency Stop (`…FF.FD`, clear `…FF.FC`)
        should behave the same with power left on and the lights still working.
      - **User's assessment after the bench test, and the decision:** no
        visible value in this setup. Under the stay-stopped default the slider
        has to be moved to get the loco going again, and that fresh speed
        overwrites the held one, so the held speed is never used. The hold only
        matters for a global Emergency Stop with power on (JMRI's power button
        sends only Emergency Off / Clear Emergency Off) or a slider move while
        power is off. **Decision: keep it as a dormant safety rule** (the
        alternatives offered were reverting it, or making resume the default);
        the CDI resume option above is what would make the saved speed matter.
- [x] **Step 4 decided 2026-09-20: yes — RailCom data surfaces on LCC, through
      mechanisms the ecosystem already consumes; nothing custom for the command
      station's own detector.** Reasoning, sources and the reporting design are in
      [railcom_lcc_reporting.md](railcom_lcc_reporting.md); nothing is implemented
      yet. In short:
      - **Presence (Channel 1 addresses) → DCC Detection Protocol events**: a PCER
        whose Event ID is detector node ID · 2-bit entry/exit/orientation · 14-bit
        address. JMRI's `OlcbReporter` (5.3.5+) consumes it today. Orientation is
        always "unknown": the detector's two polarity comparators are combined
        before the opto, which the working note allows. Needs no library change.
      - **CV results → Memory Configuration space `0xF8`** (address = CV − 1, one
        byte): POM on the *train node* (JMRI ops-mode programmer), service mode on
        the command station node found via producer event
        `09.00.99.FE.FF.FF.00.02`. **JMRI already sends that Identify Producers at
        startup (it is in the bench log) and nothing answers**, so DecoderPro's
        service-mode programmer finds no programming track. This is a de facto
        JMRI+OpenMRN convention, not in the adopted Train Control standard, and the
        vendored OpenLcbCLib cannot host it: no `0xF8` space and no way to defer a
        reply that completes ~2 s later on the other core. **A library extension
        (raise it with Jim first).**
      - Booster-district POM replies need a relay to the command station; deferred
        until Booster is activated. RailCom speed (DYN) → `actual_speed` is optional.
      - Sub-steps, in the recommended order (4a first because it needs no library
        work and builds the Core 1→Core 0 reporting channel that 4d also needs; if
        DecoderPro programming matters more than presence, 4b–4d can go first):
        - [x] **4a** Presence — **written 2026-09-20; bench test passed (user
          report, 2026-09-20; no logs kept).**
          `OPENLCB_COMPILE_DCC_DETECTOR` is on. `src/railcom_datagram_decoder.*` has
          a new address callback (fires when an ADR1+ADR2 pair reconstructs a full
          short/long/consist address, never for address 0).
          `src/application_callbacks/callbacks_presence.*` tracks up to 8 addresses
          on Core 1 (entry after 2 sightings within 1 s; exit after 2 s unheard,
          `pexit <ms>`), hands entry/exit events to Core 0 through a 16-slot SPSC
          ring, and Core 0's `loop()` sends the PCERs once the node is logged in.
          Detector ID = the node's ID `05.01.01.01.94.01`; orientation always
          "unknown"; the 16-bit tail is declared as two producer ranges of 2^15
          before login. No "track is empty" pair and no periodic refresh (JMRI
          learns a loco on the next change, not when JMRI restarts). Console:
          `presence`, `pexit`. JMRI Reporter: `MR05.01.01.01.94.01.00.00`
          (from JMRI's source). Details, the bench test and the
          orientation notes are in [railcom_lcc_reporting.md](railcom_lcc_reporting.md).
          - **Bench test, and it settles an open question:** loco 3 on the track,
            `loco 5` at the console, then `presence`. If loco 3 appears with its
            "after a packet for a different address" count growing, decoders answer
            other addresses' packets and un-commanded locos are visible. If it never
            appears, only locos the command station is addressing can be seen.
            **ANSWER (user report, 2026-09-20): YES.** Loco 3 on the track,
            only address 5 commanded, and `presence` tracked loco 3 with its "after a
            packet for a different address" count climbing — the bench decoder
            answers packets addressed to other locos, so un-commanded locos are
            visible. Not covered (untried): the ADR1/ADR2 pairing is keyed by the
            commanded address, so with several addresses commanded at once an
            un-commanded loco's halves could fail to pair — make the pairing global
            if presence ever misses a loco then; and two RailCom locos in one section
            still corrupt each other. Details in
            [railcom_lcc_reporting.md](railcom_lcc_reporting.md), "Bench results".**
          - Tune the exit timeout; watch for entry/exit flapping on dirty track.
          - Two library quirks noticed on the way are recorded, not fixed, in
            [upstream_fixes/README_openlcb.md](upstream_fixes/README_openlcb.md)
            (range-ID mask always 1-bits; range membership off by one).
        - [x] **4b** Library groundwork for `0xF8` — **written 2026-09-20; bench
          test passed (user report, 2026-09-20; no logs kept).** Local library addition, OpenLcbCLib ledger **L1**
          (commit `de16a1c`; `[local L1]` markers): Memory Configuration space
          `0xF8` (one CV per byte, address = CV − 1) in the vendored
          `src/openlcb/`, plus deferred replies — an application hook may answer
          `S_OK` / an error code / *pending*, and later call
          `OpenLcbApplicationDccCv_complete(handle, result, value)`; the library
          then sends the reply from `OpenLcbConfig_run()`, or answers `0x2011`
          after 8 s if nobody does. JMRI re-sends a request after 3 s (three sends
          in all, from OpenLCB_Java's source); an identical outstanding request is
          absorbed. New `openlcb_application_dcc_cv.{c,h}`, behind
          `OPENLCB_COMPILE_DCC_CV` (on). It was first answered by a **fake stub**,
          `callbacks_dcc_cv_stub.*` (made-up values, nothing reaches a decoder);
          since 4c/4d the real programming-track and POM code answers, and the
          stub is **off by default** (`DCC_CV_BENCH_STUB 0`; set it to 1 to run
          the table below, which diverts train nodes to the fake) — delete it now
          that this bench test is reported done, unless the table (needed for the
          timeout / retry-absorption / synchronous paths) was not part of it. Built clean in the full sketch. Proposal for Jim
          drafted, **not posted**: `upstream_fixes/PROPOSAL_dcc_cv_space.md`, with
          a `git am` patch that applies to his current HEAD. Design, JMRI
          behaviour and the test table: `railcom_lcc_reporting.md`.
          - **Bench test (set `DCC_CV_BENCH_STUB` to 1; JMRI, LCC connection,
            ops-mode programmer for address 3):** the stub answers by CV number — 1–999 after 300 ms, 1000 at
            once, 1001 fails at once (no loco), 1002 fails late (no RailCom;
            a write still reads OK), 1003 never completes (library answers after
            8 s), 1004 after 4 s (longer than JMRI's retry), 1005 completed
            from inside the hook. The full table is in
            `railcom_lcc_reporting.md`. Also confirm JMRI offers *reads* here.
          - The bench result is now in the proposal's "Testing" paragraph (worded
            generally — check it says what you ran, and add the JMRI version).
            Whether to post it is your call (the copyright line in the two new
            files says `Bob`, from the git author name).
          - Three more library defects noticed on the way (the overrun clamp
            adds a byte, the shared Path-B slot, `last_received_datagram` never
            set) join 4a's two (range-ID mask, range off-by-one) in the ledger
            under "Observed, not fixed"; none was fixed.
        - [x] **4c** Programming-track node — **written 2026-09-20; bench test
          passed (user report, 2026-09-20; no logs kept).** `src/application_callbacks/callbacks_dcc_cv.{h,cpp}`
          (application code only; no library change). The command station node
          produces `09.00.99.FE.FF.FF.00.02` ("node is a DCC programming track",
          Valid) before login, so JMRI's global programmer finds it, and serves
          `0xF8` on the service-mode engine: Core 0's hook posts the request and
          returns *pending*, Core 1 runs `direct_read_cv` / `direct_write_cv`
          (the console's `read` / `write`) and posts the result, Core 0's `loop()`
          calls `OpenLcbApplicationDccCv_complete()`. Direct byte mode, CV 1–1024,
          one operation at a time. Service mode is entered once and never exited
          (exit stops the encoder and leaves DC on the track). Errors:
          `0x2031` no locomotive, `0x2032` write did not verify, `0x2020` engine
          busy, `0x1080` bad CV. **Workaround worth knowing:** a direct-mode read
          always completes SUCCESS, so an empty track reads as `0`; a read that
          returns 0 is therefore followed by a read of CV 8 (manufacturer ID, non-zero on
          any real decoder) to tell a genuine 0 from silence, and a failed
          verify gets the same check. The clean fix is a trailing verify-byte in
          the library's direct read, suggested in `upstream_fixes/README.md`
          ("Observed, not fixed"), not applied. Train nodes' `0xF8` (ops mode) is
          4d, below. Console: `cvstatus`. Design,
          timings (computed, not measured, ~1–2.5 s per read, ~5 s to conclude
          "no locomotive") and limits: `railcom_lcc_reporting.md`.
          - **Bench test (JMRI service-mode programmer, LCC connection):**
            (1) no more "No programming track found"; (2) empty programming
            track: read CV 1 → "no locomotive detected" after ~5 s; (3) with the
            Phase-2 decoder on the programming track: read CV 1 / 3 / 8 match the
            console's `read`, and a CV that reads 0 comes back 0; (4) write a CV,
            read it back, restore it. Full list in `railcom_lcc_reporting.md`.
          - A programming-track short is answered `0x2035` since 2026-09-21 (Phase 5,
            bench test pending). Not detected: decoders that only support
            paged/register mode (they read as "no locomotive").
        - [x] **4d** POM on train nodes — **written 2026-09-20; bench test
          passed (user report, 2026-09-20; no logs kept).** Same `callbacks_dcc_cv.{h,cpp}`: a train node's `0xF8`
          (JMRI's ops-mode programmer) is a POM operation on the node's own DCC
          address, run on Core 1 through the same request/result hand-off as 4c.
          **Read:** a POM CV verify (value 0) sent twice; the decoder's Channel 2
          POM datagram carries the value (`RailcomDatagramDecoder_set_pom_callback`
          → `CallbacksDccCv_on_pom_datagram`); 350 ms per attempt, four attempts,
          then `0x2033` no RailCom reply. **Write:** sent four times, then read
          back after 120 ms: same value → OK, different → `0x2032` (after three
          tries), silence → `0x2033` (which JMRI counts as success for a POM
          write). Main track off (LCC Emergency Off) → `0x1021` at once. One
          operation at a time across both kinds. What the RailCom layer cannot
          show (bare ACK/NACK, BUSY, garbage all look like silence) is why `0x2034`
          is never produced. Console: `pomread <addr> <cv>` / `pomwrite <addr> <cv>
          <value>` run the same code without LCC. **The fake stub is now off by
          default.** Design, timings and the bench test: `railcom_lcc_reporting.md`.
          - **Bench test:** (1) `pomread 3 8` at the console prints the
            manufacturer ID in ~100 ms (no LCC involved); (2) `pomwrite 3 3 <n>` on
            a harmless CV, then restore it; (3) JMRI ops-mode programmer address 3:
            read CV 1/8/29, write CV 3 and read it back; (4) negatives: `pomread 9
            1` (no loco) → `0x2033` after ~1.4 s, JMRI power button off → `0x1021`
            at once. Long addresses: see the train node ID item above (throttle use
            reported working 2026-09-24).
          - The passing test (`pomread 3 8` → 151, `pomwrite` + read-back, JMRI
            read/write) implies the ESU answers a verify carrying 0 with the CV's
            real value and accepts four back-to-back write packets. The measured
            timings were never recorded; dismissed by the user 2026-09-24 as not needed.
        - [ ] **4e** (deferred) Booster → command station RailCom relay. Two ways
          (`railcom_lcc_reporting.md` section E): a relay over LCC messages, which
          needs no hardware, or, as in Mike Dunston's MRC station (seen 2026-11-12),
          RailCom read back over the LCC cable's DCC pair in the cutout. The second
          needs hardware on both boards that int_v1 does not have.
          **The LCC relay is designed (2026-11-13, not built; section E, "The POM
          relay"):**
          - the booster pairs each cutout with its packet exactly (half-bit positions
            by DMA);
          - it relays Channel 2 after CV-access packets as a PC Event Report with
            payload, `<booster ID>.B0.10`, with the packet and the raw codewords;
          - here, Core 0 hands it to Core 1, where `CallbacksDccCv_on_pom_datagram()`
            takes the packet as a parameter and applies the strict rule to it.
          **Both sides are written (2026-11-13, compiled, not run on hardware):**
          - the booster's, in `LCC_RPiPico_Booster`, simulated there;
          - this station's, in `callbacks_relay.*` and
            `CallbacksDccCv_on_relayed_pom()`, sharing `_packet_is_our_read()` with
            the local path. Console `relay`, `cvstatus`.
          The bench: a RailCom loco in a booster's district, read and written from
          JMRI's ops-mode programmer.
- [x] Implement the CDI/config-memory layout decided in Phase 0 — **step 5,
      written 2026-09-20, compiles clean (no warnings). Bench (user reports,
      no logs): 2026-09-20 the node ID was recovered from the EEPROM properly (so
      the Wire1/EEPROM bring-up and the protected-region read work on the real
      board); 2026-09-21 ALL NINE items of the list at the end of this item PASS —
      first boot and defaults, the second-boot load, JMRI opening and editing the
      CDI, behavior after power returns, the presence timeout, remembered
      locomotives (including a command-station reboot with a throttle open), node ID
      provisioning, the negatives (a train node shows no CDI/Configure in JMRI, and
      the EEPROM-absent case, run through the `STORAGE_ADDR 0x51` substitute because
      the chip is soldered down: "performed as described", user report, no log), and
      Reset Control. What no test covers: a chip that answers but drops writes
      (write-protect) -- dismissed by the user 2026-09-24 as untestable on this board.** Reset Control was added the same day at the user's request
      (its own bullet below). Phase 0 had only decided "reuse OpenLcbCLib's I2C EEPROM config-memory
      pattern unchanged"; the CDI *content* was designed here, kept modest.
      - **Storage** (`src/pico/rpi_pico_drivers.*`): the v3.0 board's 24LC256 on
        Wire1 (gp6/gp7) through Tillaart's `I2C_eeprom`, `I2C_DEVICESIZE` 32768,
        `CONFIG_MEM_SIZE (I2C_DEVICESIZE-64)`, same block as the sibling nodes'
        `BoardSettings.h`. **Internal flash is refused at compile time** (`#error`):
        a flash erase stalls both cores and the DCC ISR. The stubs are gone;
        an EEPROM that does not answer is reported at boot and the node runs on
        compiled-in defaults, saving nothing.
      - **Node identity** (`src/config/node_identity.*`, ported from Booster): the
        node ID lives in the protected region above `CONFIG_MEM_SIZE` (`+0`, 12
        bytes, magic/ID/CRC, write-then-verify) with the `EEPROM_VERSION` marker at
        `+12`; `NODE_ID_DEFAULT` is now only the loud fallback. Console:
        `N<12 hex digits>` (or `N <12 hex>`), then `Y`; anything else typed in
        between cancels it. The write and the reboot run on Core 0 (the console
        only sets a flag) — the EEPROM is Core 0's alone. The node ID and where it
        came from (EEPROM or the fallback) are part of `cfg`'s output.
      - **`EEPROM_VERSION` = `0xC1`** (high nibble `0xC` = command station, low
        nibble = layout revision): a chip whose marker differs (blank, another
        firmware's, an older layout) is rewritten with defaults at boot, verified by
        read-back before the marker is stamped. Siblings use small plain numbers, so
        a board re-flashed across projects can never look already-initialized.
      - **Layout** (`src/config/config_mem_layout.h`, `config_mem_t` in
        `config_mem_helper.h`, `CDI.xml`) — 204 bytes: `Node` @0 (name 63 +
        description 64, what SNIP and ACDI user space read), `Reset Control` @127
        (1 byte, same origin as the siblings' CDIs), `Command Station` @128
        (behavior-after-power 1 byte, RailCom presence timeout 2 bytes big-endian),
        `Active Locomotives` @192 (4 × {DCC address 2 bytes, type 1 byte}). Segments
        start on round origins with real padding between, so they can grow without
        moving; `static_assert`s tie the struct to the layout header, and
        `py tools/check_cdi.py` ties `_cdi_data[]`, the `<identification>` block and
        every element's address to the CDI (`--fix-array` regenerates the array first;
        its output was checked identical to `cdi_to_c_array.py`'s). **Run it after any
        CDI change.** Like Booster's, the struct and defaults are hand-maintained: the
        node-wizard artifacts Node Standard §7 lists (`config_mem_map.h`,
        `config_mem_reset.c/.h`, `openlcb-config-<date>.xml`) are NOT generated for
        this node — `check_cdi.py` and the `static_assert`s do the job of catching the
        drift they would otherwise have prevented.
      - **`highest_address` of space 0xFD is 255, not 203:** the vendored library's
        overrun clamp is off by one for a transfer that ends exactly one byte short of
        it (README_openlcb.md, "Observed, not fixed" item 3), which would turn a
        2-byte write of the last locomotive's address into a 3-byte one. Same
        workaround as the DCC CV space.
      - **RAM image, EEPROM behind it** (`src/config/config_mem_helper.*`): reads
        come from RAM; a configuration tool's write goes to the EEPROM first, then
        the image. The hooks are **node-aware** — the command station is the only
        node with configuration memory — and bounds-check against the image (the
        siblings index the struct with the raw LCC address). Train nodes read as
        an empty SNIP user name and reject writes.
      - **Train nodes got their own `node_parameters_t`**
        (`OpenLcbUserConfig_train_node_parameters`): the one they shared with the
        command station would now have handed every locomotive a copy of its CDI
        and config space. The train set is exactly what step 4b left (same PSI
        flags, 0xFC/0xFE/0xF8 present); only the model string differs ("DCC
        Locomotive"). `PSI_TRAIN_CONTROL` is still not advertised — unchanged,
        and a separate question (JMRI's throttle works without it).
      - **Reset Control** (added at the user's request after the first bench
        report: "it sets a value in the CDI that determines action on reset"): the
        segment every sibling's CDI has, at the same origin (127), with the same
        one-byte `Flag` and the same three choices and labels — **238 Normal
        Operation, 51 Clear Everything but Create New Unused EventIDs, 255 Clear
        Everything back to Factory Defaults** (values from the older
        OpenLCB_Single_Thread library's `OpenLcbCore`, which is where the fleet's CDI
        text came from; no sibling ever acted on the flag, this is the first node that
        does). `ConfigMemHelper_initialize()` reads it from the stored image at boot,
        **before** anything is repaired: on 51 or 255 it writes the defaults (which
        put the flag back at 238, so the clear happens once), verified by read-back,
        prints what it did, and `cfg` shows it. Writing the flag from JMRI does
        nothing until the next reset or reboot (JMRI's node "Reboot", or a power
        cycle); the console prints the new value when it is written, with a
        `*** the configuration will be CLEARED at the next reset ***` line for 51/255
        so a stray write is noticed. The node ID is never touched (it is not in this
        image). **This node keeps no event IDs in configuration memory** — its events
        are well-known or derived from the node ID — so there is nothing to
        regenerate, and 51 and 255 do the same clear here (the CDI segment's
        description says so); the labels stay the fleet's so a tool that sets the flag
        network-wide works on every node. **One deliberate difference from the old
        library:** there, ANY value other than 238/51 meant factory reset; here an
        undefined value is treated as Normal Operation (and repaired to 238 in the
        EEPROM) rather than as a reason to wipe someone's settings — a genuinely blank
        or corrupt image is already caught by the `EEPROM_VERSION` marker. **No
        `EEPROM_VERSION` bump was needed:** byte 127 was reserved padding before, so no
        byte moved; a stored image from the first step-5 build reads 0 there, which
        that repair turns into 238 on its first boot (the same repair pass also writes
        back any other out-of-range value it fixes, so the EEPROM and the RAM copy agree
        after every load). Not immediate on purpose: the segment description says
        "at the next reset", as in every sibling; `cfgdefaults` and the LCC factory
        reset are the immediate ones.
      - **Behavior after power returns** (the option decided 2026-09-20): CDI
        "Command Station / Behavior After Power Returns", default *stay stopped
        until the throttle sends a new speed* (what the firmware always did),
        alternative *resume at the speed the throttle last set*. One
        command-station-wide setting. `CallbacksTrain_on_emergency_exited` now
        re-sends `train_state->set_speed` through the normal Set Speed path when the
        option is on **and** `estop_active`, `global_estop_active` and
        `global_eoff_active` are all clear (clearing one emergency must not resume a
        train another still holds). Prints `Train N: emergency cleared, resuming at
        Set Speed`.
      - **RailCom presence timeout**: CDI int (ms, 200–60000, default 2000) applied
        through `CallbacksPresence_set_exit_timeout_ms()` at boot and on every write;
        the constants moved into `callbacks_presence.h` so the CDI's min/max/default
        are `static_assert`ed against them. `pexit` on the console is now a
        temporary override; the CDI value is what boot applies.
      - **Remembered locomotives** (`Active Locomotives`, the user's decision:
        persist active train addresses in the I2C EEPROM, not flash): a locomotive
        goes into the 4-slot list when its train node is created or a controller is
        assigned, comes out when the controller that holds it releases it, and every
        boot re-creates whatever is listed. Written back from the 100 ms timer after
        a quiet second (Node Standard §7 "deferred writes"), never inside the LCC
        callback. Editable in the CDI (clear an entry, or add a locomotive to have
        its node made at every boot; takes effect at the next boot). Why this
        policy: nodes cannot be deleted from the pool (4 trains), so "remember
        everything ever created" would fill it permanently; an open JMRI throttle is
        the only thing that holds a stale alias, and it holds the controller
        assignment, so assignment → release brackets exactly that. **Known limit**
        (written up in `callbacks_train.cpp`): after a reboot the assignment is gone,
        so that throttle's later release is not matched by the library and the entry
        stays until cleared (CDI, or `trainsclear`). The factory default list is
        empty — **the first boot of this firmware does NOT pre-create loco 3** the way
        the interim list did; open the throttle once and it is remembered from then.
      - **Console** (Core 1; storage work is handed to Core 0): `cfg` (node ID and
        where it came from, EEPROM state, settings, list), `cfgdefaults` (reset the
        configuration, not the ID), `trainsclear`, `N…`/`Y`.
      - **LCC factory reset** (`CallbacksConfigMem_factory_reset`) now writes the
        defaults back; the node ID is untouched.
      - **Deliberately not done:** a boot-time power-state option (Core 1's
        `setup1()` powers the track on before Core 0 has loaded any config — it
        would need a start-up handshake); the siblings' 32 KB `c`/`r` wipes (only the
        204 mapped bytes matter); a per-train SNIP name.
      - **Bench test.** Results (user reports, no logs kept): **all nine items
        PASS (2026-09-21)**; the node ID was recovered from the EEPROM properly
        (2026-09-20). Item 8's EEPROM-absent half could not be run as written (chip
        soldered down) and was run through the substitute in the item; the user
        reported it "performed as you said it would", which is recorded as matching
        the item's expectations (boot message, `NODE_ID_DEFAULT` fallback, JMRI still
        sees the node and opens the CDI) — the individual observations were not
        itemised. The list, for the record:
        1. **[PASS]** **First boot.** Watch the banner. Expect either "Node identity not
           provisioned … NODE_ID_DEFAULT" or an ID (**if this board's EEPROM was last
           programmed by another node's firmware it carries THAT node's ID and this
           firmware adopts it — check before it goes on a live bus**), then "EEPROM
           has no configuration layout marker … writing defaults" (or "layout marker
           is 0x.., this firmware's is 0xC1"), "Default configuration written", and
           the `cfg` block. **Note it overwrites the first 204 bytes of the chip's
           config space** — fine on a board dedicated to this node.
        2. **[PASS]** **Second boot:** "Configuration memory loaded from the EEPROM", no
           rewrite. `cfg` agrees.
        3. **[PASS]** **JMRI:** the command station node now offers Configure (CDI). Open it:
           Node (name/description), Command Station, Active Locomotives. Change the
           node name, write, refresh, and watch it come back after a reboot — and in
           the LCC node list / SNIP.
        4. **[PASS]** **Behavior after power returns:** set it to *resume*, write (the console
           prints the new value). Throttle open, loco running, JMRI power off, power
           on: the loco must carry on at its speed. Set it back to *stay stopped*
           and repeat: it must stay stopped until the slider moves. Then the
           interesting one: slider moved WHILE power is off — with *resume* the loco
           should take that speed on power-on.
           (This passed before the 2026-09-25 re-vendor, which broke *stay stopped*
           until 2026-11-28: "Layout Power on the Status page", its finding.)
        5. **[PASS]** **Presence timeout:** change it in the CDI (e.g. 5000), write; `presence`
           shows it. Reboot and check it persisted.
        6. **[PASS]** **Remembered locomotives:** open a throttle on loco 3 → `cfg` (after ~1 s)
           lists `3 (short)`. **Reflash or power-cycle the command station with the
           throttle still open:** it must keep working with no JMRI restart (the
           point of all this). Release the throttle → the entry goes; open Active
           Locomotives in the CDI after a refresh and confirm.
        7. **[PASS]** **Identity:** `N050101019402` (pick an unused ID), `Y` → "Node identity
           written. Rebooting…", comes back under the new ID; `cfgdefaults` and a
           reflash do NOT change it. Type something else between `N…` and `Y` and
           confirm `Y` then does nothing.
        8. **[PASS: (a) via the substitute, (b) as expected]** **Negatives:** (a) pull the EEPROM (or its I2C
           wires) → boot says "EEPROM did not answer … NOTHING WILL BE SAVED", the node
           still works and JMRI still sees it. **The chip is soldered down, so
           simulate it:** temporarily set `STORAGE_ADDR` in `BoardSettings.h` to `0x51`
           (nothing ACKs there, so the boot-time probe fails exactly as for a missing
           chip), flash, expect the boot message above with the node ID falling back to
           `NODE_ID_DEFAULT`, JMRI still seeing the node, and the CDI still opening
           (edits then live in RAM only, until reboot); put it back to `0x50` and reflash.
           This does not cover a chip that ACKs but drops writes (write-protect), which
           has no substitute (dismissed as untestable, the user, 2026-09-24). (b) **[PASS 2026-09-21, as expected]** open a train node
           in JMRI's node list (one exists once a throttle is open, e.g. during item 6):
           it must show no CDI/Configure option.
        9. **[PASS]** **Reset Control.** (a) The first boot of this build on a board that already
           ran the first step-5 build: "values that were out of range were repaired, in
           the EEPROM too", and JMRI shows the flag as Normal Operation. (b) Change the
           node name and the presence timeout, then set Reset Control to *Clear
           Everything back to Factory Defaults* and write: the console prints the
           `*** … CLEARED at the next reset ***` line and nothing else changes yet.
           Reboot the node from JMRI: the boot log says "Reset Control asks for: Clear
           Everything back to Factory Defaults … done, Reset Control is back at Normal
           Operation"; name and timeout are the defaults, the flag reads Normal
           Operation after a refresh, the node ID is unchanged, and a second reboot does
           not clear again. (c) Repeat with *Clear Everything but Create New Unused
           EventIDs* — same result. (d) Leave a locomotive in Active Locomotives before
           (b) and confirm the list is empty after it, and that loco's node is not
           re-created at that boot.
      - Not part of this step: the shared `LCC_NODE_STANDARD.md`'s "Current node
        projects" entry for this repo (Rev 15) still says not compliant with §7–§7.3;
        update it after the bench test.

## Phase 5 — Safety and polish

**2026-09-21: the overcurrent / short-circuit work (5a + 5b + 5d + the 5 A provision) is
WRITTEN, builds clean with no warnings, and has PASSED its hard-short bench on both tracks after
one fix. Bench (user, 2026-09-21): items 1-2 fine; the FIRST MAIN-TRACK SHORT (item 3) DID NOT
TRIP -- in a hard short the driver shuts itself down and retries, and the firmware's current rule
never saw it -- fixed the same day by making nFAULT a trip source; the re-test of items 3-7 then
passed on two builds ("Bench result of item 3" and "Re-test" at the end of the bench list), and
item 8 (boot with only USB: the undervoltage false-trip risk) came out clean. The optional
chopping-load calibration was dismissed by the user (2026-09-24). The programming track stays on its fixed limits (user's call,
2026-09-21). The watchdog (5c) is WRITTEN and its bench PASSED (user, 2026-09-21: "all the
elements of the bench test completed correctly") -- the six-item list is in its item below.
Phase 5 is complete.**

- [x] **Watchdog — RE-SCOPED 2026-09-21 (was "Wire `dcc_failsafe.c` (watchdog /
      lost-heartbeat power cut)").** `src/dcc/dcc_failsafe.*` is the DECODER-side
      packet-timeout fail-safe (S-9.2.4 §4, CV11): wholly inside
      `#ifdef DCC_COMPILE_DECODER`, which `dcc_user_config.h` leaves undefined on
      purpose for this command-station-only node, and it watches packets *addressed to
      a decoder*. It cannot be wired here. The real hazard behind the item: if
      Core 1's mainline hangs, the 58 µs ISR keeps repeating whatever packet the
      encoder last loaded (possibly a speed packet), so a locomotive keeps running.
      That needs its own design — see 5c. "Lost heartbeat" needs nothing new: a train
      node already e-stops its own locomotive on heartbeat loss
      (`CallbacksTrain_on_heartbeat_timeout`); the standard stops the train, not the
      track.
      - **WRITTEN 2026-09-21 (user: "go ahead with the watchdog"); builds clean with no warnings; BENCH PASSED 2026-09-21
        (user: "all the elements of the bench test completed correctly" -- all six items below, no specifics given beyond that).**
        The design and its reasons are in the header comment of `src/application_callbacks/callbacks_watchdog.h`. The plan under
        "5c" below is what was built, plus the additions marked *(added)*.
        - **Feeding.** Each core counts the turns of its own loop (`CallbacksWatchdog_core0_tick()` first in `loop()`,
          `_core1_tick()` first in `loop1()`). Core 1 arms the RP2350 watchdog once Core 0's loop has started (`setup()` alone takes
          over two seconds) and feeds it, at most every 100 ms, only when Core 0's heartbeat has moved since the last feed; that
          Core 1 is running the code is its own proof. `CS_WATCHDOG_TIMEOUT_MS` in `BoardSettings.h`: 3000, 0 = no watchdog, the
          build refuses anything else outside 1500-8000. A core can be away from its loop for up to ~2.9 s without a reset
          (simulated, below). The longest legitimate absence found is a USB serial write, which blocks for up to 1 s when the host
          stops reading (`SerialUSB::write`, read in the core's source); an EEPROM write is ~10 ms and nothing else in the sketch
          waits (the CAN driver runs the ACAN2517 in interrupt mode, so the loop only touches its software buffers).
        - **A reset is not always the watchdog** *(added)*. `rp2040.reboot()` (Reset Control, the LCC reboot request, the node ID
          provisioning) also goes through the watchdog hardware, so the boot code asks `watchdog_caused_reboot() &&
          watchdog_enable_caused_reboot()`: the SDK stamps scratch register 4 in `watchdog_enable`, and `watchdog_reboot` (and a UF2
          upload) clear it. A hardware reset leaves the reason register at zero (RP2040 datasheet; not yet seen on this RP2350 --
          bench item 5).
        - **Which core** *(added)*. Each core also watches the other's heartbeat and, when it has not moved for a third of the
          timeout, writes "core N stalled" into watchdog scratch register 0 (registers 0-3 survive the reset), taking it back if
          the core moves on again; the boot report prints it. No note = the feeder (Core 1) stopped itself, or both did.
        - **After a watchdog reset the main track stays OFF** *(added; the plan only said "should also cut through the trip path")*.
          The reset has already put the drivers to sleep (the pull-downs, `command_station_design.md`). `setup1()` then does not
          power the main track and calls `CallbacksPower_hold_off_after_watchdog()` (the trip's hold and Emergency Off
          announcement, minus the power cut); Core 0 registers the four power events with the "off" status so the login does not
          announce "on"; the boot banner prints *"THE PREVIOUS RESET WAS THE WATCHDOG ... Core N had stopped"*. JMRI's power
          button lifts the hold (*"Watchdog hold lifted"*). No CDI setting: a hung station is a fault to look at, and coming
          straight back would turn a repeating hang into a track that flashes on and off. The programming track powers up as usual.
        - **Console**: `wdt` (armed?, time left, both heartbeats, what the previous reset was), `wdt hang1` / `wdt hang0` (stop a
          core's loop on purpose: the bench test of the whole feature, present in every build; `hang1` leaves the DCC tick running,
          which is the hazard itself).
        - **Checked without hardware.** A throwaway Python model of the tick logic against the watchdog (not kept in the repo) gave:
          healthy loops never reset (also with a 150-200 ms loop on either core, and with Core 0's `setup()` longer than the timeout). A hang on
          either core resets 2.9-3.0 s later with the right note; both hung: reset, no note. Any stall up to ~2.9 s is survived at
          every phase of the feed cycle and leaves no note behind. The SDK starts the watchdog's tick generator in
          `start_all_ticks()` at runtime init. Sizes: normal 191.5 KB flash / 27.1 KB RAM (+4.1 KB / +44 B), diagnostics 202.3 KB /
          29.6 KB.
        - **Bench test (user, 2026-09-21): ALL SIX ITEMS PASSED** ("all the elements of the bench test completed
          correctly" -- no per-item detail given). Run in this order, expected results in brackets:
          1. Flash, boot. [About two seconds after the banner: *"Watchdog armed: ..."*. `wdt`: armed, 3000 ms, *"2900-3000 ms left"*
             -- run it a few times, the number must move (a constant 3000 would mean the counter is not ticking); both heartbeats
             rise; *"previous reset: not the watchdog"*.]
          2. Normal use for a while with everything going (JMRI connected, a loco running, `mcur on`, a programming read, a POM
             read, console commands). [No reset. If the board resets by itself the banner says THE PREVIOUS RESET WAS THE WATCHDOG
             and which core: say what was running.]
          3. **The hazard.** A loco running from JMRI, then `wdt hang1`. [The loco keeps moving for ~3 s, then the board resets (the
             track dies, the USB port drops and comes back). Banner: *"THE PREVIOUS RESET WAS THE WATCHDOG ... Core 1 ... had
             stopped"*; the main track stays off; *"LCC: Emergency Off sent (main track held off after a watchdog reset)"*; JMRI's
             power indicator goes off; `prot`: *"OFF, held off after a watchdog reset"*.] Then JMRI's power button on [*"Watchdog
             hold lifted: the layout asked for power again"*, *"Main track power ON (applied)"*; the loco waits for a new speed].
          4. `wdt hang0`. [Reset ~3 s later; the banner says Core 0 had stopped; the console (Core 1) keeps working until then.]
          5. **Not the watchdog:** a power cycle, an upload from the IDE (it must still work with the watchdog running) and a
             deliberate reboot (Reset Control in JMRI, or `Y` after `N...`). [A normal boot: main track ON, no watchdog message.]
          6. Boot with only USB connected (no track supply, the CAN chip unpowered) and leave it a minute. [No watchdog resets: the
             loops keep turning without the CAN chip.]
- [x] **CAN with no other node: no hang -- WRITTEN 2026-11-17; RUN 2026-11-18 on alt v2 (Node board v3.0): no
      more resets with no other node on CAN.** Found on the booster's int_v1
      (`LCC_RPiPico_Booster/int_v1_bringup.md`, C0): with no LCC cable it reset every 3 s. A frame leaves only when another
      node acknowledges it; with none, the MCP2518's FIFO and the driver's buffer fill and `tryToSend()` fails from then on,
      and OpenLcbCLib's `CanTxStatemachine_send_openlcb_message()` waits without a limit for the rest of a multi-frame
      message whose first frame went out. So Core 0's loop stops and the watchdog resets the station: the station alone on
      CAN (cable out, every other node off or rebooting, JMRI on the hub only) with a multi-frame message going out (the
      meters' reports, an event with payload, SNIP, a datagram). Item 6 above did not catch it: with the CAN chip unpowered
      no first frame goes out either.
      - The fix is in our driver, `src/pico/rpi_pico_can_drivers.cpp` (not vendored): once nothing has left for 100 ms and
        the MCP2518 says no node acknowledges (CiTREC TXBP or TXBO), or for 1 s whatever it says, frames are reported as
        sent and dropped until one is taken again, with a console line each way. A busy bus keeps its error counter low and
        only waits. A frame reported as sent still reaches JMRI on the hub (`CallbacksCan_on_tx()` runs on success), so the
        hub's view of the station keeps working with no CAN peer; the hub's queue to CAN drains the same way.
      - Bench: the station with no other node on CAN and JMRI on the hub (USB or WiFi), meters on, for a few minutes.
        [*"CAN: nothing has left for ... ms (no other node on the bus?)"* once; no watchdog reset; JMRI keeps the station
        and its meters. Then a node plugged in: *"CAN: frames leaving again"*, and it sees the station.]
      - **2026-11-18, seen on this station** (alt v2 on the v3.0 Node board, the image of Nov 5, without the fix), on the
        booster's bench at its C2 (CAN to the booster alone, JMRI on WiFi): a watchdog reset every few seconds, "Core 0
        (LCC, CAN and the EEPROM) had stopped", each boot ending at "LCC: Emergency Off sent (main track held off after
        a watchdog reset)". Each reset also announces an Emergency Off, which a booster that follows it acts on.
        **Confirmed as this hang** (the user, same day): the booster, the only other node on CAN, was unpowered. The
        image with the fix (core 6.4.0, `rpipico2w`, node-v3.0, alt v2, marker 0xC1 as before, so its config memory
        stays) was loaded the same day and **fixes it**: no more resets with the booster unpowered. The console lines and
        JMRI's meters through a dead bus were not reported separately.
- [x] **Overcurrent/short handling off the current sense, with a defined response
      (power off + LCC notification) — WRITTEN 2026-09-21, BENCH PASSED (all items; see below).** (Surfacing
      it on the Phase 7 display waits for that display — no dedicated indicator LEDs on
      this node, see Phase 7.) The "LCC notification" is the Emergency Off event (PCER
      `01.00.00.00.00.00.FF.FF`) so JMRI's power indicator follows; the power cut itself goes
      through `callbacks_power.*`'s request/apply path.
      User's brief (2026-09-21): *after-trip action determined by a CDI choice, default stay
      off; trip current, trip time, retry count and retry delay are CDI settings; deal with
      the service-track short now; provide for future alt hardware with a 5 A capability.*
      - **What was built** (design and reasons are in the header comments of
        `callbacks_protect.h`, `callbacks_power.h`, `board_configs/CommandStationTrackHw.h`
        and `rp2350_dcc_driver.cpp`'s "Current monitor" block):
        - **Measuring (5a).** `RP2350DccDriver_svc_current_sense_read()` (the 58 µs ISR's
          existing hook, the only race-free place: one shared ADC) now also samples
          `MAIN_CS` (gp26, ADC0; `adc_gpio_init` added): every 4th tick (232 µs), only
          while the main bridge is powered, `MAIN_ENABLE` is high and **no RailCom cutout is
          pending** (`DccConfig_railcom_cutout_is_active()` -- the cutout is armed a tick
          before it starts and its microsecond timing shares the ISR's alarm, so no extra
          conversions may run then). One conversion is discarded after switching the mux to
          main and one after switching back, so the service ACK reading (only ~11 mV above
          idle) never sees main's level: +3 conversions (~6 µs) on one tick in four, nothing
          while the main track is off. Per-window peak / sum / count and nFAULT-low counts for
          both tracks (the service channel's every-tick reading feeds the same statistics);
          `RP2350DccDriver_current_take_window()` (Core 1, interrupts off a few µs) hands a
          window to `callbacks_protect.cpp` every ≥5 ms. Console: **`mcur`** (peak / average of
          the last second, both tracks, highest since boot), **`mcur on|off`** (one line a second).
        - **Responding (5b).** Rule: the window's PEAK at or above the trip current for the
          trip time. A leaky counter: a window over the limit adds its length, one under it
          takes half its length off, so the chopping's gaps do not reset a real short and a
          fading surge (capacitors charging at power-on) does not add up. Then Core 1
          `CallbacksPower_short_circuit_trip()`: main track off (encoder stop under Core 1's
          lock), a HOLD latched so `apply_requested_state()` cannot put it straight back
          (research finding 8), Emergency Off queued; Core 0 `CallbacksPower_run()` sends it
          from the command station node (looped to the train nodes: locomotives e-stop and
          "behavior after power returns" applies, as for JMRI's own power button).
          **CDI segment "Short Circuit Protection"** (origin 144, 8 bytes in the reserved gap
          after "Command Station": no `EEPROM_VERSION` bump; an older image reads zeros there
          and is repaired to the defaults with one message): *Action After a Trip* (0 **stay
          off, the default** / 1 retry), *Trip Current (mA)* 100–2650 default 2400, *Trip Time
          (ms)* 10–1000 default 30, *Retry Count* 1–10 default 3, *Retry Delay (s)* 1–600
          default 5. Out-of-range values (a tool ignoring min/max, a corrupt write) go back to
          the default, not the nearest limit -- it is a safety setting. **Stay off:** the hold
          lifts when the layout asks for power again (a Clear Emergency Off consumed after the
          trip, i.e. JMRI's power button). **Retry:** after the delay the power is restored and
          Clear Emergency Off announced; a trip again is the next retry, up to the count, then
          stay off; the count starts over after 30 s powered (`CALLBACKS_PROTECT_STABLE_MS`) or
          when the layout powers on itself; a retry never overrides an Emergency Off that
          arrived while waiting. Console: **`prot`** (rule, state, trips), **`prot off|on`**
          (main track: monitor only -- a bench aid for calibrating with `mcur`, not kept
          across a reboot), **`prot svc on|off`**.
        - **Programming track (5d).** Fixed rule (`SVC_TRIP_MA` = 70 % of that driver's own
          limit, 209 mA of 299 mA on v1C, for `SVC_TRIP_TIME_MS` 150): the reading of a short
          there is smoothed by C7 and chopped, so it lands between half the limit and all of
          it, hence not 90 %. A trip cuts `SVC_nSLEEP` and tells `callbacks_dcc_cv`: the
          service-mode operation that was running ends as **`0x2035`** (JMRI shows a short
          circuit) instead of whatever the ACK detection made of a shorted track; the CV-8
          probe is skipped. The engine has no abort, so JMRI hears after the operation's own
          few seconds. The track is restored by the next LCC programming request (which then
          waits 1 s for the decoder to come alive) or by `prot svc on`. The console's own
          `read`/`write` are not translated: the trip message prints above their result.
        - **5 A provision.** `board_configs/CommandStationTrackHw.h`: pick
          `CS_TRACK_HW_V1C` / `_ALT_3A` / `_ALT_5A` in `BoardSettings.h`. R_IPROPI and VREF per
          driver give the mV-per-mA scaling (replaces the driver's hard-coded 1.1205), the
          driver's own limit ITRIP, the highest allowed trip current (90 % of ITRIP) and the
          default (~82 %, 50 mA steps): v1C 2945 → 2650 / 2400 mA; alt 3 A 3017 → 2715 / 2450;
          5 A board 5128 → 4615 / 4200. With VREF = 3.3 V the ADC saturates exactly at ITRIP
          (1.25 mA per count at 5 A). The CDI cannot compute, so its `<max>`/`<default>` are
          plain numbers (`CSCFG_TRIP_CURRENT_*` in `config_mem_layout.h`, checked against the
          CDI by `tools/check_cdi.py`), and `config_mem_helper.cpp` `static_assert`s them
          against the selected hardware: **selecting other hardware stops the build until the
          CDI says what that board can do** (edit those numbers, `py tools/check_cdi.py
          --fix-array`). The 5 A alt value (R_IPROPI 1k43) is DCC-EX's EX-MotorShield8874's,
          **to be confirmed against the real schematic**. **Checked 2026-09-21 on a scratch copy
          of the commit:** with `CS_TRACK_HW_ALT_5A` selected the build stops with exactly two
          errors ("the comparison reduces to (2650 == 4615)" and "(2400 == 4200)"); after
          changing those two numbers in `config_mem_layout.h` and the Trip Current `<max>`/
          `<default>` in `CDI.xml` and running `--fix-array`, `check_cdi.py` passes and the sketch
          builds clean. (Not checked on hardware, obviously: no such board exists yet.)
        - **Alt v2 provision, 2026-09-28: `CS_TRACK_HW_ALT_V2`** for the KiCad project
          `RPiPico_CS_alt_v2`. The main track is a DRV8701E gate driver with four external FETs
          (8 A); the programming track and repeater stay DRV8874. Not built yet.
          - **Current sense:** the DRV8701E shunt amplifier, SO = VOFF + 20 V/V × 10 mΩ × I, so
            0.2 mV/mA. `rp2350_dcc_driver.cpp` measures VOFF (up to 250 mV = 1.25 A) once per
            RailCom cutout: 290–390 µs after the brake, when the braking current bypasses the
            sense resistor. That stretch of Channel 2's window has no callback due; it is the one
            exception to "no conversions in a cutout". Core 1 averages the readings, and
            `RP2350DccDriver_main_current_ma()` subtracts the result. `mcur` shows it.
          - **Trip range:** VREF comes from IOREF, like the ADC's reference, so the chopping point
            reads (VREF − VOFF_max) / 0.2 = 10760 mA whatever the amplifier's gain.
            That gives max 9684 mA and default 8800 mA.
          - **Hardware change made for the firmware's sake:** SNSOUT (low while chopping) is wired
            onto MAIN_nFAULT. Each 25 µs chopping brake takes the current off the sense resistor,
            so a short the driver holds at its limit would otherwise read as a small current.
            Sustained chopping now trips through the existing nFAULT rule
            (`callbacks_protect.h` (3)).
          - **Checked on scratch copies:**
            - V1C builds clean, Pico 2 and Pico 2 W; unchanged in behavior.
            - `CS_TRACK_HW_ALT_V2` stops with exactly "(2650 == 9684)" and "(2400 == 8800)".
              With those numbers in `config_mem_layout.h` / `CDI.xml` and `--fix-array`,
              `check_cdi.py` passes and it builds clean.
            - The interrupt path stays in RAM, checked by disassembly. The v2 build had emitted
              `adc_select_input()` into flash behind a veneer; it is now forced inline as
              `_adc_select()`.
          - **Built 2026-10-27** (the user). Bring-up checklist: `alt_v2_bringup.md` (the card
            alone on a bench supply, then on the Node board). Checked the same day on a scratch
            copy of `bf51ed7` switched to alt v2 (the three steps above): `check_cdi.py` passes;
            Pico 2 W 692,624 bytes and Pico 2 348,428 bytes, both clean; no function in RAM
            calls into flash (disassembly of the Pico 2 W image), and the tick's callbacks
            (`RP2350DccDriver_svc_current_sense_read`, the cutout's begin and end, the pin
            toggles) are at `0x2000…`. Found while writing the checklist, both in its "Known
            before the bench": the supply reading (11b) runs only while the programming track is
            off, which the firmware seldom does; and J3 carries DC while the main track is off.
            **Part A passed 2026-10-27** (the user), and the repo was switched to alt v2 the same
            day for Part B: `check_cdi.py` passes, Pico 2 W 692,496 and Pico 2 348,300 bytes
            clean, markers `track=altv2`, no RAM-to-flash call.
            **B2 found, 2026-10-28:** the main track was read from the moment MAIN_nSLEEP went
            high, while the DRV8701E takes up to 1 ms (tWAKE) to bring up the supplies its
            amplifier runs on, holding nFAULT low meanwhile. `mcur on` with power toggled from the
            display: every power-on second counted nFAULT low 3-4 times, peaks up to 629 mA (one
            "highest second" of 3608 mA) with no load. Too short to trip, but in `mcur` and JMRI's
            meter. Fixed: `MAIN_WAKE_US` (1.5 ms) in `rp2350_dcc_driver.cpp`, no main track
            reading (current, nFAULT, the offset) until then, on every board. Bench-confirmed the
            same day (`alt_v2_bringup.md` B2): no nFAULT low and normal peaks at power-on.
            **B3 failed, 2026-10-28:** the supply read 11.91 / 14.9 / 21.3 V at 12 / 15 / 24 V.
            The Node board (v3.0 and v3.1 alike) has the Gold button's LED on GP28 (D1 through
            R18 to GND; 560 Ω in the schematic, higher on the bench board), which conducts from
            about 1.6 V. It pulls the divider down above about 18 V. While the programming track is
            on, it holds SVC_CS under about 1.9 V (≈170 mA), so neither the 210 mA trip nor U105's
            301 mA chopping can act. v1C's SVC_CS stays under 0.4 V, so it never showed. Remedy
            (the user, 2026-10-28): R18 and R19 off the bench Node board. R19 is the Blue LED's,
            on GP5 = MAIN_nFAULT, against R207's 47 kΩ. Done the same day: 24 V then read 23.9-24.0 V
            (the Status page's 23.5 V track estimate, at no load), and TP204 idles at 3.3 V. Still
            to confirm: the programming track in B5 (`alt_v2_bringup.md`). Daughter cards are for development only; int_v1, the board to be published, has
            neither LED.
      - **Decisions taken without asking -- say if any is wrong:** (1) ~~nFAULT is displayed,
        not a trip source~~ -- **WRONG, reversed 2026-09-21 after the first hard-short test:** it
        is now half of the rule (see "Bench result of item 3"). It was left out for fear of an
        undervoltage trip at every USB-only bench boot, and that fear stays as item 8. (2) The leaky counter instead of "N consecutive windows" (a chopping
        short shows in only some windows). (3) No separate power-on grace: the trip time is
        the grace (a big layout whose inrush trips on power-up needs a longer trip time).
        (4) Core 1 runs on the compiled-in defaults until Core 0 has loaded the EEPROM (about
        2 s after boot, behind the USB CDC delay). (5) `prot off` is not persistent.
      - **Not settled until measured:** whether the PEAK of ~20 readings per window reaches
        the trip current during a real short (the chopping shape is inferred, not measured --
        finding 4). The first short-circuit test is therefore also the calibration:
        `mcur on` shows the numbers, and the trip current is a CDI setting.
      - **Hardware note for the alt board (not a v1C change):** `MAIN_CS` has no series
        resistor or filter. IPROPI is a current source (450 µA per amp), so at an overshoot
        beyond ITRIP its output would try to exceed the 3.3 V rail and the excess flows through
        the pad's protection diode; the datasheet gives no clamp figure. A 1 kΩ series
        resistor and an RC like the service channel's C7 (100 nF) would protect the pin and
        smooth the chopping into a steady reading. Worth checking with a scope during the
        deliberate-short test (peak voltage at the pin).
      - **Research findings (2026-09-21):**
        1. **The library gives nothing for the main track.** `main_track.
           current_sense_read` is `NULL` in the sketch, and `dcc_config.c` only ever
           calls the SERVICE track's, from the 58 µs ISR every tick. Detection is
           firmware's job entirely. Nothing reads `MAIN_nFAULT` (gp5, input +
           pull-up in `rp2350_dcc_driver.cpp`) or `MAIN_CS_PIN` (gp26, ADC0) today, so
           a short is invisible to the firmware and JMRI's power indicator stays "on".
        2. **`nFAULT` cannot see a short the chip is chopping** (DRV8874 datasheet
           SLVSF66A, Tables 6–7). With `IMODE` = GND the chip is in fixed off-time
           regulation with automatic retry and "overcurrent only": chopping at ITRIP
           does NOT assert nFAULT. It asserts for OCP (IOCP 6–10 A for longer than
           tOCP 3 µs: outputs off, nFAULT low for tRETRY 2 ms, then retry), for VM
           undervoltage (UVLO, 4.3–4.6 V) and for thermal shutdown (160–190 °C,
           auto-recovers 20 °C lower). So the current sense is the primary detector;
           nFAULT is the backup for OCP/UVLO/thermal. **The first bench short (2026-09-21)
           showed the OCP case is what a coin-hard short IS, not a corner case: see "Bench
           result of item 3" -- nFAULT is a trip source now.**
        3. **Main-track ITRIP is about 2.94 A.** The daughter board leaves VREF
           unconnected, so the carrier's own 10 kΩ ties it to nSLEEP (≈3.3 V when
           awake); the carrier's R_IPROPI is 2.49 kΩ; ITRIP = VREF / (R × 450 µA/A) =
           2.94 A, against the carrier's 2.1 A continuous / 2.9 A instantaneous rating.
           IPROPI = 1.1205 mV per mA, so the 12-bit ADC gives 0.72 mA per count and
           full scale (4095) is ≈2.95 A: a short chopping at ITRIP reads full scale.
           Accuracy: ±30 mA below 0.4 A, ±7.5 % to 1 A, ±6 % to 2 A, ±5.5 % to 4 A.
        4. **IPROPI is the LOW-SIDE FET current only** (drain to source; zero in coast
           or high-Z), sensed in drive and in brake/slow decay. During the RailCom
           cutout the bridge is in brake, so the reading means nothing then — gate on
           `MAIN_ENABLE`. At a short the current is probably a spiky sawtooth (25 µs
           off-time, and a tiny track inductance would make it decay in a few µs — an
           inference from L/R, not yet measured), so a single sample could miss it: a
           peak-hold over several ms, not an average, is the safe design.
        5. **v1C PCB, read from the PCB file's nets:** 10 kΩ pull-downs on
           `MAIN_PHASE` (R3), `MAIN_ENABLE` (R6) and `MAIN_nSLEEP` (R15), and on the
           three service-track equivalents; 10 kΩ pull-up on `MAIN_nFAULT` (R19);
           `MAIN_CS` has NO filter cap or series resistor (`SVC_CS` has C7, 100 nF). A
           watchdog reset floats the GPIOs and the pull-downs put nSLEEP low, so the
           track goes dead — the safe direction. **The RailCom sense resistor R4
           (1.8 Ω, 3 W) is in series with a rail, but antiparallel 1N5400S diodes
           (D3/D4) sit across it and clamp its drop to about 1 V:** at a short they
           carry the current (≈1 V × 2.9 A ≈ 3 W in the conducting diode, at its 3 A
           rating) and R4 itself sees under 1 W. So a sustained short does not cook R4
           (checked against `command_station_design.md`'s note that the diode pair must
           be a genuine 3 A part); the limit becomes the driver's thermal shutdown,
           which nFAULT reports. The response time is therefore about decoders and
           layout, not part survival, and does not need to be an ISR-level cut.
        6. **One ADC, already used by the ISR.** The 58 µs ISR reads the service-track
           channel every tick through `RP2350DccDriver_svc_current_sense_read()`, so
           the only race-free place to read a second channel is inside that same
           function (about 2.5 µs more per tick). The service-track ACK detection is
           only ~11 mV above idle, so it must be re-checked (`read1x`) after the main
           channel is added.
        7. **LCC side is already there.** Application sends go through
           `OpenLcbMainStatemachine_send_with_sibling_dispatch`, so a PCER Emergency
           Off originated by the command station node is looped back to the train
           nodes: they e-stop their locomotives and honor "behavior after power
           returns" exactly as for an Emergency Off from JMRI. It must be sent from
           Core 0, hence a Core 1 → Core 0 hand-off like the presence ring.
        8. **A race to design out:** if Core 1 only cut power and left Core 0 to
           update `_requested_on`, `CallbacksPower_apply_requested_state()` would see
           "want on, applied off" and switch power straight back on. Core 1 must latch
           the fault itself, and a new power-on request must be what clears it.
        9. **The LCC-cable repeater is not switched by the main track's nSLEEP.** On
           v1C the repeater's DRV8874 (U3) has `nSLEEP` tied to +3V3 and shares
           `MAIN_PHASE`/`MAIN_ENABLE` with the main track, so cutting the main track
           leaves the ALT-pair output to the boosters running; a booster stops only by
           consuming the LCC Emergency Off itself (the Booster node's Power Off event)
           or through its own protection. Phase 5 does not change that. (Corrected 2026-11-02:
           awake, but not running. The bit encoder stopped with the main track, so the pair held
           DC and a booster's edge watchdog would have cut it. It runs on since: see Phase 16.)
      - **Plan as approved (the 2026-09-21 proposal, with the user's policy choices) and its
        state:**
        - **5a — measure first.** BUILT (above). Not "no trip" as proposed: it ships together
          with 5b, and `prot off` gives the measure-only mode when wanted.
        - **5b — respond.** BUILT (above), with the user's choices: after-trip action from the
          CDI, default stay off; trip current, trip time, retry count and retry delay in the CDI.
          Changed from the proposal: no separate power-on grace (nFAULT was left out of the rule
          here too, and is in it since 2026-09-21),
          retries are 1–10 with the action choosing whether any are made (not "0 = never").
        - **5c — watchdog. BUILT 2026-09-21 (the user asked for it) -- see the watchdog item above for what was added to this plan.** RP2350 hardware watchdog started after
          `setup()`, fed by one core only when BOTH cores' heartbeat counters have advanced
          (each core increments its own in its loop), about a 3 s timeout, well above the known
          blocking calls (EEPROM writes ~10 ms, the `delay(20)`s, USB serial). Boot log says
          when the previous reset was the watchdog. The pull-downs above (finding 5) make the
          reset itself safe. Should also cut through `callbacks_power`'s trip path (announce).
        - **5d — service-track short.** BUILT (above).
      - **Bench test (user), in this order** -- expected results in brackets:
        0. Flash. Boot log: *"Config: no short circuit protection settings stored yet --
           defaults written"* (the old EEPROM image has zeros there; once). `cfg` and `prot`
           show *trip above 2400 mA for 30 ms, then stay off until power is switched on again*,
           drivers "v1C (Pololu DRV8874 carriers)", driver limit 2945 mA, highest setting 2650.
           JMRI's CDI editor shows the new segment "Short Circuit Protection" with those values.
        1. **REGRESSION FIRST -- the shared ADC.** With the Phase-2 decoder on the programming
           track: console `read 1`, `read 3`, `read 8`, `read1x 3 20` and a JMRI service-mode read
           must give what they gave before (20/20 votes); repeat with the main track powered and a
           loco addressed (`loco 3`) so the main channel is being sampled. Also RailCom on the main
           track as before (`rcstats` kept count rising, `pomread`, presence events). *If ACK or
           RailCom regressed, say which: the sampler is the only change to those paths.*
        2. `mcur on`: idle track [a few mA to tens of mA], a loco standing with its headlight
           [tens to a few hundred mA], running [more]. **Report the peak and average numbers**;
           `mcur off`.
        3. **The short (also the calibration).** Protection on. Touch the main rails together with
           a coin or wire for about a second. [Within ~30–60 ms: *"*** MAIN TRACK SHORT CIRCUIT:
           … mA peak (average … mA), the driver's fault output low in NN% of the readings, for
           30 ms -- power cut"* (a coin; a chopping short says "over the 2400 mA limit" instead),
           *"Main track power OFF (short circuit)"*, *"LCC: Emergency Off sent (main track cut by
           a short circuit)"*; JMRI's power indicator goes off; the loco's throttle shows stopped;
           the power does NOT come back when the coin is removed.] **Report the peak / average
           printed.** If nothing trips within ~1 s, remove
           the short (the driver limits the current itself, but do not leave it) and read `mcur on`
           during a second touch: the peak it shows is what the trip current has to sit under --
           set it lower in the CDI. Scope the voltage at gp26 (MAIN_CS) during the touch if you
           can (hardware note above).
        4. After the trip: `prot` says *tripped, staying off*. JMRI's power button on [*"Short
           circuit hold lifted"*, *"Main track power ON (applied)"*, locos wait for a new speed
           unless "behavior after power returns" says resume]. Power on with the short still
           there [trips again once after ~30 ms; no loop].
        5. **Retry.** CDI: Action = Retry, Retry Count 2, Retry Delay 3. Hold a short ~10 s
           [trip, *"retry 1 of 2 in 3 s"*, power back, trip, retry 2 of 2, trip, *"gave up after
           2 retries"*, stays off]. Remove the short; JMRI's power button restores it. Then a
           1 s touch only [power returns by itself after 3 s, JMRI shows on (Clear Emergency Off
           sent), 30 s later *"the retry count starts over"*]. During a retry wait press JMRI's
           power off [*"not retrying -- the layout has power switched off"*].
        6. **CDI persistence.** Change trip current to 1500 and trip time to 100, write [console
           prints the new rule; `prot` and `cfg` agree]; reboot [kept]. The old defaults come
           back with `cfgdefaults`.
        7. **Programming track short.** Bridge the programming rails while JMRI reads CV 1
           [~150 ms in: *"*** PROGRAMMING TRACK SHORT CIRCUIT: …"*; JMRI reports a short circuit
           when the read ends, a few seconds on; `cvstatus` shows prog-track-short=1]. Remove it
           and read again [*"Programming track power ON again"*, the read works after the extra
           second]. Then a short with no operation running [trip message; `prot` shows the track
           cut; `prot svc on` restores it].
        8. **PASSED (user, 2026-09-21: "looks good").** Boot with only USB connected (no track supply)
           [no trips]. The undervoltage false-trip fear did not come true: with the track supply absent
           (VM at 0 V) the DRV8874 does not pull nFAULT low, so nothing trips at boot. Not tried: a
           supply that is present but too low (a brown-out). The boot log of that run also shows
           `CAN begin() errorCode=0x1` / *"kRequestedConfigurationModeTimeOut -- chip never reached
           Configuration Mode"*: the CAN controller is not powered from USB alone (presumably its
           supply comes from the bus side), so the node's LCC login never completes -- expected in this
           state, not a protection or wiring fault. The settings loaded from the EEPROM as before
           (1500 mA, 30 ms, retry 3 x 5 s) and the remembered locomotives 3 and 1 were re-created.

      - **Bench result of item 3 (user, 2026-09-21): THE MAIN-TRACK SHORT DID NOT TRIP -- found and fixed the same day, RE-TEST PENDING.**
        Report: a short across the main rails did cut the loco's power ("the short protection works"), but the firmware printed no trip
        line and sent no Emergency Off (JMRI's power button did not change; the only LCC traffic was loco 3's presence going away and
        coming back as its decoder lost power), and the power returned the instant the short was removed, however long it had lasted.
        **Cause**, from the `mcur on` lines of that dump: `2944 pk / 17-73 avg mA`, `over limit 0 of 30 ms`, and **`nFAULT low: main
        1544 / 4065 / 3789` of ~4300 readings a second.** In a hard short the DRV8874 does not chop at ITRIP: the current passes its own
        6-10 A overcurrent limit before the chopper can act, so it shuts its outputs off, holds nFAULT low and retries every ~2 ms (research
        finding 2 had this, and I still left nFAULT out of the rule). The bridge conducts for microseconds per retry, so the average
        current is tiny; a reading every 232 us on the unfiltered MAIN_CS lands on a retry only ~25-40 times a second (inferred from the
        averages -- those are the full-scale 2944 mA peaks the one-second display shows), so most 5 ms windows are "under" and the leaky
        counter (+5 ms over, -2.5 ms under) never climbed. The power that came back was the driver's own retry; the firmware had not
        tripped, so no hold existed. Replay of the dump's counts through the rule (scratchpad `hiccup_rule_check.py`, 200 seeded 3 s
        runs per case, a model fitted to the counts, not the raw readings): old rule 2/200 and 26/200 runs tripped, after ~1.5 s; new
        rule 200/200, in ~30 ms; a healthy track, a lone glitch reading and a 10 % blip 0/200.
        **The programming track behaved the other way and tripped as designed** (same dump: *"239 mA peak, over the 209 mA limit for
        150 ms"*): its IPROPI has C7 (100 nF), which averages the retry pulses into a steady reading; the main channel has no filter.
        **Fix:** a window in which nFAULT was low for at least half of the readings counts as OVER the limit (`PROTECT_FAULT_PERCENT` in
        `callbacks_protect.cpp`, both tracks, one leaky counter, so the Trip Time applies to it as to the current). The trip message says
        which it was (*"the driver's fault output low in N% of the readings, for 30 ms"* instead of *"over the 2400 mA limit"*), `prot`
        shows the rule and the last trip's fault share. CDI descriptions updated (segment, Trip Current, Trip Time; `softwareVersion`
        left at 20.1, so JMRI may show its cached wording until it re-reads the CDI).
        **Known risk, which item 8 decides:** if the DRV8874 pulls nFAULT low in undervoltage (the datasheet reading says it does), a
        board with no track supply trips at every boot; the message names the causes (overcurrent shutdown, overheating, a track supply
        that is too low) so it is not mistaken for a short. If item 8 shows it, the options are a start-up grace, or requiring an
        over-current reading as well before a 100 %-low window counts.
        **Still unmeasured:** a CHOPPING short -- the peak rule on the unfiltered main channel; a coin never gets there. Load the
        track with something that wants a little more than the driver's 2.9 A limit -- a few ohms rated for 50 W or more (45 W at
        3 A and 15 V), or a couple of car bulbs in parallel -- for a few seconds only, `prot off` so the firmware leaves it alone,
        `mcur on`, and see that the peak reaches the trip current. That is what item 3's calibration was for; it is still open.

      - **Re-test of items 3-7 (user, 2026-09-21): PASSED on two builds.** An earlier attempt the same day ran an OLD build and tested
        nothing: the paste was JMRI's LCC monitor, and the CDI the node served in it was the old 5727 bytes with the old Trip Current
        text (the fixed image is 5931). After that, two flashes, both the new code (CDI 5931 bytes; `prot` printing the new rule line):
        the IDE build, then the UF2 built with arduino-cli from commit 7a5f4e1's source. After any flash, check `prot`'s rule line --
        *"over N mA, or the driver's fault output low for half the readings, for M ms"* -- before trusting a test. Same result on both,
        CDI set to Action = Retry, 1500 mA, 30 ms, Retry Count 3, Retry Delay 5 s (the values survived the reflash: boot log *"trip above
        1500 mA for 30 ms, then retry 3 time(s), 5 s apart"*):
        - **Main track short: trips on the driver's fault output.** *"the driver's fault output low in 94-100% of the readings, for 30
          ms"*, peaks only 9-36 mA (once 311 mA), averages 8-22 mA: the current alone would never have seen them. `Main track power OFF
          (short circuit)`, `LCC: Emergency Off sent`, then retry 1 of 3, 2 of 3, 3 of 3 (each `Main track power ON (retry after a short
          circuit)` + `LCC: Clear Emergency Off sent`), *"gave up after 3 retries"*, *"power stays OFF until it is switched on again"*;
          `prot`: *tripped, staying off*, trips since boot 4. The PCERs are on the wire (`X195B4550N010000000000FFFF` / `...FFFE`). Loco 3's
          presence follows the power (*3S entered* after a retry restored it, *3S left* after the next cut).
        - **Programming track short: trips on nFAULT alone.** *"104 / 118 mA peak, the driver's fault output low in 100% ... for 150
          ms"* -- BELOW its 209 mA limit, so the nFAULT half of the rule was needed there too (the earlier programming-track trip, at 239 mA
          peak, was a softer short that chopped). It stays cut (`prot`: *power OFF, cut by a short circuit*) until the next programming
          request or `prot svc on`.
        - The user judged items 3-7 OK. Not visible in the paste, so not recorded as seen: JMRI's indicator following, the hold lifted by
          JMRI's power button (item 4), the 1 s touch with the 30 s count reset and power-off during a retry wait (item 5), a programming
          read during a short (item 7).
        - The console output is interleaved between the cores (Core 0's CAN `Tx:`/`Rx:` trace lands in the middle of Core 1's multi-part
          trip lines): cosmetic, nothing is lost.
        - **Dismissed (the user, 2026-09-24):** the optional chopping-load calibration (item 8 has since passed, see the bench list). The CDI was left at the
          test values (1500 mA, retry): set it back to the defaults (stay off, 2400 mA, 30 ms) for normal running, or a locomotive's
          power-on surge can trip 1500 mA.
      - **Question from the user (2026-09-21): should the protection CDI parameters (action, trip current, trip time, retry) also govern
        the programming track?** Recommendation given, nothing changed: (1) action and retry do not fit -- the programming track is
        powered per request, the next LCC programming request re-powers it (1 s settle), so a timed retry would only re-apply a short
        nobody asked for, and there is no layout power to announce; (2) the trip current cannot be shared -- the programming driver is
        held to ~300 mA on every hardware variant on purpose (decoder protection; main: 2.9 A), so 1500 mA would never trip it, and the
        fixed 209 mA (70 % of that limit) already sits close under it, leaving little room for a setting to matter; (3) the trip time (150 ms,
        chosen to ride through decoder capacitors charging) could become a setting, but nothing asks for it yet -- both programming-track
        trips in the re-test came from nFAULT at 104 / 118 mA peak, not from the current threshold. If a real decoder ever trips it
        falsely: add two programming-only CDI fields (trip current up to ~90 % of 299 mA, trip time), still no retry. (The console's
        `read`/`write` do not re-power a cut programming track; LCC requests and `prot svc on` do.) **Decided (user, 2026-09-21): leave
        the programming track fixed.**

- [x] **FIXED, bench-confirmed 2026-09-21 (round 2 below). Found on the bench 2026-09-21
      (first flash of the Phase 5 build): ops-mode (POM) CV reads through
      JMRI come back wrong -- mostly bogus zeros.** Console service-mode reads were unchanged (`read 1/3/8` = 100/4/151,
      `read1x 3 20` = 20 of 20). Whether Phase 5 caused it is NOT known: the only Phase 5 change on that path is the ISR's
      main track ADC sampling (kept out of the RailCom cutout, see the driver's comment) and no mechanism has been found,
      but the ISR's timing did change, and the 4d bench test (2026-09-20, no logs kept) had passed. Evidence in the dump:
      - `pomread 100 1` with NOTHING at address 100 returned `0` (357 ms, then 9 ms) -- the 4d negative test expects `0x2033
        no RailCom reply` after ~1.4 s.
      - Zeros in the JMRI sheet come back in 5-25 ms, faster than a real reply can (two verify packets are ~16 ms of packet
        time by themselves); real-looking values (CV 8 = 151, CV 29 = 14, CV 53-56, CV 73/76/84/87/90-94 ...) took 26 ms or
        more, and several only after one to three 350 ms timeouts (CV 8 = 151 after 1105 ms). The speed table CV 67-94 shows
        nine plausible rising entries with zeros between them -- a real table has none.
      - CV 5, 6 and 9 read 0; on 2026-09-19 the same decoder read 255, 88 and 40 and matched LokProgrammer.
      - Write read-back failures (`0x2032` on CV 32 = 255, three read-backs in 358 ms) are the same thing: the read-back was
        a bogus 0 each time. (A write of 0, e.g. CV 31 = 0, "verifies" against a bogus 0.)
      - JMRI's service-mode reads over LCC, made while `loco 3`/`loco 100` were running, gave CV 8 = 147 (0x93) and CV 7 = 247
        where the console had 151: a missed ACK bit. Console reads before any main track traffic were clean. Same question:
        does main track traffic (or the sampler) disturb the service ACK?
      - **Weaknesses found in the reply path (code read, nothing measured):** (1) the library tags a cutout's datagrams with the
        address of the last packet the scheduler DISPATCHED (`_main_railcom_pending_address`, set by `on_packet_sent`), which
        by the time the cutout completes is normally the NEXT packet, and is stale after an idle packet (the scheduler's
        `_load_idle` does not call `on_packet_sent`); (2) `CallbacksDccCv_on_pom_datagram` takes the FIRST ID 0 datagram carrying
        the right tag while a read is waiting, whichever cutout it came from; (3) RCN-217 5.1.1 says the decoder may answer
        LATER, only "in response to the corresponding new read command", and the command station may keep resending it for
        0.5 s -- this code sends two packets per 350 ms attempt; (4) the library's Channel 1 / Channel 2 split is positional
        (first two bytes = Channel 1): one lost or extra byte at the front turns a stationary ESU's "speed 0" DYN datagram
        (bytes 5A AC AC) into `id 0, data 0` = a POM value of 0, which is exactly the phantom seen.
      - **Tools added for the next bench (2026-09-21, behavior otherwise unchanged; the ISR RAM placement I first tried was
        taken out again so this stays a clean A/B):** `timing [clear]` (tick interrupt run time and jitter, what the main
        reading costs, loop1 pace, RailCom read lag and timer step lateness), `msample on|off` (main track ADC readings; off
        also blinds the short protection), `rcraw arm` + `rcraw` (the last 40 cutouts: when each timer step ran and how late,
        what each UART drain moved, the raw bytes with their 4/8 decode, and the packet each cutout followed -- exact, from the
        dispatch hook plus idle detection), `pomtrace on|off` (each verify queued/sent with its bytes, each POM datagram seen with
        the cutout number and whether its cutout followed OUR read packet), `pomstrict on|off` (a reply counts only from a cutout
        that followed our own read packet, judged from the packet bytes -- the original rule stays the default).
      - **Bench protocol (loco 3 = the ESU, on the powered main track):** (1) `timing clear`, `loco 3`, wait 10 s, `timing`.
        (2) `pomtrace on`, `rcraw arm`, ONE `pomread 3 5` (real value 255), `rcraw`; repeat with `pomread 3 1` (real value 3).
        (3) Read CV 5, 6, 9 (255, 88, 40) three times each, then again after `msample off`, then after `msample on` +
        `pomstrict on`. (4) `read1x 8 20` with `loco 3` running, sampling on and off. The raw table says which of the causes
        above it is; the A/B says whether Phase 5 matters.

      - **Round 1 of the diagnostics (user, 2026-09-21, `loco 3` running, no POM read in progress):**
        - **The bogus zeros are there with NO read waiting.** With `pomtrace on`, "POM datagram ... value 0" lines kept
          arriving on their own, about 250 in ~10,700 cutouts (~2.3 % of all cutouts), all tagged address 3, and **every
          one in an odd-numbered cutout** -- alone or in runs on every second cutout (e.g. #12419, 12421 ... 12427). So
          they are not answers to our read packets, and something about every second cutout is different (the decoder
          alternates ADR1 / ADR2 in Channel 1; the packets to loco 3 also alternate speed / function).
        - **`msample off` did not remove them.** The rate was about 4.2 % of cutouts in the ~6 s before it (31 in 738) and
          about 2.3 % after (17 and 18 in the next two runs of 738). Suggestive that sampling adds to it, but not proof
          (it may simply decay with time after `loco 3`); `timing clear` + `timing` now report the rate, so
          on/off can be compared properly.
        - **`timing`:** the tick interrupt runs 10-40 us (median ~25 us; 3.8 % of ticks 40-58 us; two took 58 us or more;
          longest 61 us). Start-to-start jitter against the 58 us grid: 35 % of ticks within 1 us, 33 % within 3, 22 % within
          6, 5 % within 12, 5 % beyond, worst 44 us early / 123 us late (NMRA allows 3 us on a '1' half-bit). The main track
          reading costs **14 us** on average (I had estimated 6), on 1 tick in 4. loop1's longest iteration 5.2 ms (two over
          2 ms). RailCom: 2741 cutouts, none overwritten before the library read them, worst read lag 3.1 ms. The cutout's timer
          chain runs late every time: step 3 (the 16 us GAP that re-enables the UART) was more than 10 us late in 2739 of 2741
          cutouts, step 4 (CH2 end) in 1177, step 2 (CH1 end) in 234, worst 85 us. Each step is armed relative to the previous
          step's callback, so the lateness accumulates. None of this changes which bytes arrive; whether it matters for the
          window edges is what `rcraw` is for.
        - The `read1x 8 20` in that run failed to start only because `enter` had not been typed first.
        - **Round 2 build adds:** every `pomtrace` datagram line is followed by the cutout it came in (raw bytes with 4/8
          decode, the packet it followed, drains, timer lateness); the first POM datagram nobody asked for freezes an armed
          `rcraw` recording (so `rcraw` shows the 40 cutouts leading up to it); `timing` now ends with the count of unasked
          POM datagrams against cutouts (and how many were in odd cutouts); `pomrepeat n` sends the verify packet n times per
          attempt (RCN-217 5.1.1 has the command station keep repeating the read until the decoder answers).

      - **Round 2 of the diagnostics (user, 2026-09-21, `loco 3` on the main track, `#100` on the service track, nothing at
        address 1): ROOT CAUSE.**
        - **Phase 5 is not the cause.** Unasked POM datagrams: 965 in 6665 cutouts (14.5 %) with `msample on`, 690 in 4581
          (15.1 %) with `msample off` -- the same. (Round 1's 2.3-4.2 % came from the round 1 build: the instrumentation itself
          moved the rate, which says the phenomenon is a race measured in microseconds.) "All in odd cutouts" was the packet
          stream: loco 3 is sent `03 3F 80 BC` (speed) and `03 90 93` (F0-F4) alternately, one cutout each, and every phantom
          follows the speed packet.
        - **What a decoder sends, from `rcraw`:** always exactly EIGHT bytes: Channel 1 two bytes (its address: `99 A5` = adr_low 3
          after the speed packet, `A3 AC` = adr_high 0 after the function packet, alternating), Channel 2 six bytes padded with
          ACK filler (`5A AC AC` = DYN speed 0 then `0F 0F 0F` after the speed packet; `0F` x6 after the function packet; a POM
          answer is `A5 33` = 255 then `0F` x4).
        - **In about half the cutouts the FRONT of that was missing, and the `noise` count said how many bytes:** noise 1 ->
          `A5 5A | AC AC 0F 0F 0F`, which the library's positional split reads as Channel 1 = id 0 / 0xDC and Channel 2 = `AC AC`
          = **id 0, data 0 = a POM value of 0** (the phantom); noise 2 -> `5A AC | AC 0F 0F 0F`; after function packets noise 1 ->
          `AC 0F | ...`. A real POM answer with its front eaten (`A5 A5 33 0F...`) decodes as nothing or as a wrong value. That is
          JMRI's sheet: zeros, and reads that only succeeded after timeouts.
        - **Why the front was eaten (two things, both in the driver):** (1) `rx_enable()` -- the Channel 1 window opening -- threw
          away every byte the UART had so far. It runs 26 us + the tick interrupt's latency after the packet's last edge, plus the
          54 us settling step, plus 5-15 us of lateness: within a few microseconds of the moment a decoder's first byte is complete
          (80 + 40 us). Before that moment the byte survives, after it the byte is thrown away. (2) `SerialUART.available()/read()`
          each take a mutex and pump the FIFO under a second one: the timestamps show ~25 us per byte. A four-byte drain ran 130 us
          inside the timer interrupt (`dis1` at +300 us instead of +151, `dis2` at +700 instead of +428), the flush kept eating bytes
          that arrived while it was still running, and the 58 us DCC tick waited behind all of it (same alarm pool) -- this is very
          likely most of the "worst 175 us late" DCC edge jitter in `timing`, and it held the bridge in brake past T_CE.
        - **`pomstrict`:** `pomread 3 5` attempt 3 took a phantom as the answer even in strict mode, because that cutout DID follow
          our verify -- it carried the decoder's ordinary traffic (`[99] A5 5A AC AC`) with its first byte eaten. Aligned reads
          (noise 0) came back right in 45-103 ms: CV 5 = 255, CV 1 = 3. The decoder also repeats its POM answer in the cutouts
          after the repeated verify, and once after the next speed packet.
        - **The fix (built 2026-09-21, bench-untested):** `RAILCOM_UART.setPollingMode(true)` and the UART's hardware FIFO read
          directly (`RAILCOM_UART_HW` in BoardSettings.h; a register read per byte, no mutex); the FIFO is emptied ONCE per cutout in
          `begin_cutout()`, right after the brake, well before any decoder can have finished a byte; nothing is discarded at either
          window edge (`rx_enable` only timestamps); and the assembled frame goes to the library only if its first two bytes decode
          to a valid Channel 1 datagram (ID 1, 2, 3, 14 or 15 -- Table 5), otherwise it is REJECTED (counted, shown by `rcraw`) rather
          than guessed at. Checked against the raw table in the dump: every misaligned pattern is rejected, every aligned one accepted.
          `pomstrict` is now ON by default (its packet-byte test is exact; the library tag is the NEXT packet's address, so the old
          rule fails whenever another loco's packet comes between).
        - **Not changed:** the vendored library (its positional split is fragile, but with the driver handing it only aligned frames
          that no longer matters -- an upstream note for Jim if he wants one: `_decode_channel_2` should check the datagram ID's length).
        - **Bench to confirm:** (1) flash, `rcstats`: no `!!` line (that line means RAILCOM_UART_HW is not the UART RAILCOM_UART
          configured), frames given / rejected / nothing heard. (2) `loco 3`, `timing clear`, wait 30 s, `timing`: unasked POM
          datagrams should be ~0, rejected frames ~0, the timer steps' "late" counts and the DCC edge jitter should be much better
          than before (5 % beyond 12 us, worst 175 us). (3) `pomread 3 5` (255), `3 1` (3), `3 6` (88), `3 9` (40), several times each:
          the same answer every time, quickly. (4) `pomread 100 1` with nothing at 100 on the main track: `0x2033 no RailCom reply` after
          ~1.4 s (the 4d negative test). (5) JMRI's ops-mode CV sheet. (6) If frames are still rejected in numbers: `rcraw arm`,
          `pomread 3 5`, `rcraw` shows which and why; `rcframe off` hands the library every frame as received to compare.

      - **Bench result of the fix (user, 2026-09-21, commit a2c1ef2): clean.**
        - `rcstats` on the empty track: no `!!` line (the UART instance is right); 60,103 cutouts, 60,080 nothing heard, 23 rejected
          (junk that looked like a byte, 0.04 %); 63,608 UART entries dropped for break/framing errors (about one per cutout: the DCC
          signal returning after the cutout -- the error filter earns its keep).
        - `loco 3`, `timing` over 4,437 cutouts: **unasked POM datagrams 0 (was 14.5 % / 15.1 %)**; frames given about 5,460, rejected 1
          (0.02 %). Tick interrupt longest 43 us (was 77), ticks more than 12 us off the 58 us grid 1.8 % (was 6.2 %), worst late 70 us
          (was 175), within 3 us 76 % (was 65 %). Timer steps more than 10 us late: DELAY 47 / SETTLING 122 / CH1 101 of 4,437 (was 122 /
          852 / 2,236 of 6,665); GAP still 4,234 and CH2 2,348 (worst 35 / 34 us, was 88 / 49) -- harmless now that the window hooks only
          timestamp and collect. The UART interrupt is gone too (polling mode), which probably accounts for part of the tick improvement.
        - Console: `pomread 3 5` / `3 1` / `3 6` / `3 9`, three or four times each: 255 / 3 / 88 / 40 every time, 25-29 ms. `pomread 5 1` (nothing
          at 5): `0x2033 no RailCom reply` after 1,401 ms.
        - **JMRI's ops-mode sheet over LCC, well over a hundred reads: every one 26-36 ms, no failures.** The speed table CV 67-94 is a clean
          rising curve (1 2 4 7 10 14 18 23 28 34 40 47 54 62 70 79 88 98 108 120 133 147 162 178 195 213 233 255) with no zeros between
          entries; CV 8 = 151, CV 29 = 14, CV 5 = 255, CV 6 = 88, CV 9 = 40. The ESU index setup (CV 31 = 0 then CV 32 = 255, each written x4 and
          read back) verifies in 145-154 ms and the indexed CVs (261-288 ...) read back.
        - Not re-run in that session: `read1x 8 20` with `loco 3` running (the service-mode ACK check), and the short-circuit trip items 3-8 above.

      - **The diagnostics are now behind `CS_COMPILE_DIAGNOSTICS` (2026-09-21, off by default; `BoardSettings.h`).** With it undefined
        the build has none of: the `timing`, `msample`, `rcraw`, `rcframe`, `pomtrace`, `pomstrict`, `pomrepeat` console commands, the
        58 us tick's timing, the per-cutout RailCom records and trace ring, the timer lateness and read lag counters, the loop1 pace
        statistics, the POM trace and unasked-datagram counters, and the `msample` switch (`msample off` blinds the main track short
        circuit protection, which is a reason to leave it out of a normal build). What they found stays in every build: the direct FIFO
        read, the once-per-cutout flush, the frame check (always on), the strict POM reply rule (always on) and the dispatch hook +
        arming-time packet tagging it needs; `rcstats` keeps the frame counters, the UART error count and the `!!` UART-instance warning.
        Uncomment the define, or build with `-DCS_COMPILE_DIAGNOSTICS`, to get the tools back (the boot banner says so): the commands
        in the bench protocols above need it. Code that only observes goes through the `_rcd_*` (RailCom) and `_diag_*` (sampler)
        hooks in `rp2350_dcc_driver.cpp`, empty in a normal build. Sizes: normal 186.6 KB flash / 27.0 KB RAM, diagnostics 197.4 KB /
        29.5 KB. Both configurations build with no warnings in these files; the normal one has none of the diagnostic symbols.
      - **Service-mode ACK check with two locos running (user, 2026-09-21): clean.** `enter`, `loco 100`, `loco 3`, `read1x 8 20`:
        151 with 20 of 20 votes, so the earlier CV 8 = 147 (a missed ACK bit while locos ran) has not come back after the RailCom fix.

## Phase 6 — Integration test on the layout — DONE

- [x] Real throttle-to-decoder loop via JMRI WiThrottle -- **PASSED (user, 2026-09-22, "test
      6"): controlled a locomotive from JMRI WiThrottle on the real layout.** RailCom readback
      and CV programming specifically were not called out as separately exercised in this
      report -- they were confirmed earlier (Phases 4/5) on the bench. **Closed (the user,
      2026-09-24):** the length of track driven with two locomotives for the OpenDccCLib
      refresh-pacing tests counts as the layout.
- [x] Confirm coexistence on the same CAN segment as the four existing `LCC_RPiPico_*` nodes --
      **PASSED (user, 2026-09-22): "works fine with four other nodes on the network."**
- [x] The Phase 6 prep CDI changes (Max Active Locomotives, the 8-slot remembered list) --
      **PASSED (user, 2026-09-22): "the CDI changes function."**
- [x] **Running more than one locomotive at once -- DONE (the user, 2026-09-24).** Deferred on
      2026-09-22 ("not set up to test multiple locos yet"); then two locomotives were driven
      together on a length of track for the OpenDccCLib refresh-pacing work (issue #5, PRs #9/#10,
      merged upstream), which is exactly what exercises the idle-backoff scheduler.

**New item added 2026-09-22 (user): enable firmware upgrade through LCC.** Investigated 2026-09-22
-- see Phase 9 below for what the vendored library already supports, what was checked against
JMRI and the RP2350, and the open decisions before any code gets written.

**Prep work before the items above, 2026-09-22 (the user's own call, before any bench-testing on
the real layout): the station only supported 4 simultaneous locomotives, sized for the bench.
WRITTEN, both configurations build clean; items 1-3 above are bench-confirmed, and item 4
(multiple locomotives, and with it the idle-backoff scheduler) was covered by the two-locomotive
refresh-pacing tests of 2026-09-23/24.**
- **Why this came up here.** Discussing what "coexistence" and "real throttle-to-decoder
  loop" actually need to cover led to a live-pool-size question: was 4 concurrent locomotives
  enough for a real layout? Comparing against the TCS CS-105 this project targets found its
  headline "260 locomotives" figure is a roster/stack size, not 260 under continuous
  round-robin refresh at once (that would be ~1.5 s between updates on this scheduler's flat
  round-robin -- a DCC bus bandwidth limit that has nothing to do with RP2350 vs. TCS's ESP32).
  The user's decision: 32 live, 8 remembered across a reboot, plus fix the scheduler so a
  large pool doesn't cost the few locomotives actually being driven.
- **32 live, 8 remembered (`ff79f96`).** `USER_DEFINED_TRAIN_NODE_COUNT` 4->32,
  `USER_DEFINED_NODE_BUFFER_DEPTH` 5->33 (openlcb_user_config.h) -- measured from the built
  ELF first (one `openlcb_node_t` ~432 B, one `train_state_t` ~216 B; 32 trains cost ~21 KB of
  512 KB SRAM, RAM was never the limit). `CSCFG_TRAIN_SLOTS` (the CDI's remembered list) 4->8,
  and DECOUPLED from the live pool -- the `static_assert` that used to force them equal now
  only requires remembered <= live (config_mem_helper.h): most locomotives a throttle picks up
  and puts down within a session never need remembering at all, since Verify Node ID Global /
  Train Search recreates a node on demand regardless of whether it was on the list; only one
  with a throttle still assigned at an unplanned reboot benefits from it. New CDI setting **Max
  Active Locomotives** (Command Station segment, 1-32, default 32): a runtime ceiling the live
  pool can be turned down to without a rebuild, enforced in `callbacks_train.cpp`'s
  `_create_train_node()` (the one point every allocation path already went through). No
  `EEPROM_VERSION` bump -- both additions land in already-reserved space and
  `config_mem_helper.cpp`'s existing validation repairs an old image's bytes there, checked by
  reading that code, not assumed from the two earlier additions that used the same trick.
  `USER_DEFINED_DCC_SCHEDULER_SLOT_COUNT` 16->200 (dcc_user_config.h): a locomotive can hold up
  to six auto-refresh slots at once (speed + five function groups), so 32 trains is a worst
  case of 192, not 32 -- missed on the first pass through the numbers, caught before building
  anything by re-reading `callbacks_train.cpp`'s own tag usage.
- **Idle-backoff auto-refresh (`e037bd4`, OpenDccCLib feature U9, ledgered in
  `upstream_fixes/`).** Raising the pool exposed that `DccScheduler_run()`'s round-robin gives
  every active slot an equal turn regardless of whether its locomotive is moving or has sat at
  one speed for ten minutes -- so a bigger pool directly costs refresh responsiveness for
  whichever few are actually being driven. Fix: a slot refreshes at full rate for
  `REFRESH_PROMPT_SENDS` (3) sends right after a real command, then drops to one send every
  `REFRESH_COLD_INTERVAL` (170, ~1 s at this scheduler's pace) round-robin turns until the next
  real change. **Found and fixed a real bug in the first draft before it reached hardware, by
  simulation, not inspection:** a single eligibility check (`due` if hot or cold-countdown
  hit 0) let several locomotives commanded around the same real time drift into a
  synchronized "due" batch later on, which could queue a genuinely fresh command behind up to
  199 merely-due keep-alives. Fixed by making `_select_refresh()` two full passes -- any
  hot slot always wins the cycle over every due-but-cold one -- confirmed with a Python model
  of the exact state machine (single-slot burst-then-settle, a continuous stream staying hot,
  many cold slots not queuing behind each other, one active slot among many idle ones, and the
  synchronized-batch case re-run over many periods after the fix). See
  `upstream_fixes/PROPOSAL_idle_backoff_refresh.md` for the full writeup.
  **Superseded 2026-09-23** by the upstream design Jim proposed on OpenDccCLib #5, written by us as
  PRs #9/#10 and vendored ahead of merge in the 2026-09-23 re-vendor (`upstream_fixes/README.md`, U9).
  The changes: a ~0.4 s keep-alive with a ~0.8 s ceiling (was ~1.1 s, no ceiling), an overdue slot
  sent first so changes can't starve idle locomotives, and, found while vendoring it, overdue and
  changed slots taking turns once more than ~120 refresh slots are active (32 locomotives x 6 slots
  = 192 here), so changes can't starve either. The constants are now `DCC_REFRESH_*` in `dcc_defines.h`.
  **Re-vendor bench, the user, 2026-09-23: all pass.** That covered two locos from JMRI with one throttle
  moving a lot, `pom 3 9 40` read-back, `detect` (direct/paged/register), `read1x 1 20` 20/20, and JMRI
  programming-track reads and writes (CV 7, 8, 9, 31, 32, 261-264) with the display on.
  Bench test item 4 above ("two locomotives, one repeatedly adjusted") is covered by that.
- **Bench test (user), before or alongside the two items above -- expected results in
  brackets:**
  1. Flash, boot. `cfg`: *"max active locomotives: 32 (this firmware's built-in ceiling: 32)"*;
     JMRI's CDI editor shows the new "Max Active Locomotives" field (default 32) and "Active
     Locomotives" now has 8 slots, not 4.
  2. Set Max Active Locomotives to something small, e.g. 2, write, reboot. Address more than 2
     locomotives from JMRI. [The first 2 get train nodes as usual; the 3rd+: console prints
     *"Train node NOT allocated (Max Active Locomotives, 2, already reached)..."*, and that
     throttle does not gain control (JMRI likely shows it as unresponsive -- note exactly what
     it shows). Put it back to 32 afterwards.]
  3. With it back at 32, address more than 4 locomotives at once (as many real decoders as are
     on hand) -- the thing 4 could never do before. [All get train nodes and respond normally;
     `cfg`'s remembered list still only fills its 8 slots even if more than 8 have controllers
     assigned, oldest-style behavior unaffected by this change.]
  4. Run at least 2 locomotives together, one of them repeatedly adjusted (throttle moved a
     lot) while the other is left alone at a nonzero speed. [Both stay responsive; no
     perceptible lag on the one being adjusted. This is the idle-backoff scheduler's effect,
     but with only a couple of locomotives on the bench there is nothing forcing the old flat
     round-robin to have struggled either -- it is not really exercised until Phase 6's real
     multi-locomotive session.]
  5. Reboot with several locomotives' throttles left open in JMRI (up to 8). [Confirms the
     remembered list still works at its new size -- JMRI's throttles keep working through the
     reboot, same as the original 4-slot bench test already confirmed.]

## Phase 7 — Status display — DONE

Built 2026-09-22 (`src/StatusDisplay.*`) and bench-passed, all seven items (the last one after the
2026-09-23 fix that keeps the display off its buses during programming-track operations) -- see
"Implemented" and "Bench results" below. Hardware and pin layout: `pin_map_and_interfaces.md`'s
"Display/touch chosen" section.

- [x] Display + touch chosen: 7" capacitive-touch panel from BuyDisplay.com
      (10.1" panel from the same family also on hand and usable), same
      interface as `LCC_RPiPico_Turntable`'s Combo A — RA8876/LT7381 SPI1
      display, `BBCapTouch` I2C capacitive touch (not resistive/SPI1-shared).
- [x] Pin roles fixed: DISPLAY_SDI/CS/SCK/SDO on gp8-11, TOUCH_SDA/SCL on
      gp12-13, DISPLAY_RST/TOUCH_RST shared on gp14, gp15 spare. All inside
      the already-reserved IO1 — confirmed no conflict with the IO2/IO3 DCC
      pin map.
- [x] Vendored verbatim from `LCC_RPiPico_Turntable` (own code, not a
      third-party library — copied via `cp`, not retyped, given how much
      chip-specific hang-workaround detail is in it):
      `src/DisplayDriver.h`/`.cpp`, `src/application_drivers/my_bb_captouch.h`/`.cpp`.
      `BoardSettings.h` now has the real `DISPLAY_*`/`TOUCH_*` pin defines,
      plus an explicit selector between `DISPLAY_DRIVER_RA8876_TFTESPI`
      (active) and `DISPLAY_DRIVER_RA8876_NATIVE` — kept as a real choice on
      purpose, not collapsed to one, since they trade off simplicity/
      battle-testedness (TFTESPI) against RA8876-specific capability like
      layer compositing at the cost of more first-party-maintained hang-
      workaround code (NATIVE). `DisplayDriver.cpp`'s ~500 lines of
      `RA8876_NATIVE`-mode workarounds are vendored either way but compile
      out entirely while TFTESPI is selected.
- [x] **Not vendored, deliberately**: `TFT_eSPI_RA8876` and `RA8876_RP2040`
      themselves — confirmed these are already-installed global Arduino
      libraries (`C:\GdriveBG\Arduino\libraries\`), not per-project code.
      Duplicating them into this repo risks the exact silent-wrong-config bug
      `DisplayDriver.h`'s own header comment documents already happening once
      (the library's `.cpp` translation unit not seeing this sketch's macros).
      This sketch `#include`s `<TFT_eSPI_RA8876.h>` the normal Arduino
      way, same as Turntable does.
- [x] **Resolved 2026-09-22**: the touch-probe re-init workaround is needed
      regardless of display-driver mode. Found the actual code, not
      previously located during vendoring: Turntable's `setupDisplay()` does
      not live in `DisplayDriver.cpp` at all (that file is `#ifdef
      DISPLAY_DRIVER_RA8876_NATIVE` for its *entire* contents -- confirmed by
      reading it -- so it compiles to nothing in TFTESPI mode, in both
      projects) but in a separate file, `UserInterface.cpp` (1666 lines) /
      `.h` (107 lines), at Turntable's repo root -- not part of what was
      vendored into `src/` here. Its `setupDisplay()` guards the re-init on
      `#if defined(TOUCH_RST) && defined(DISPLAY_RST) && (TOUCH_RST ==
      DISPLAY_RST)` -- a pin-topology condition, not a `RA8876_NATIVE`
      condition -- so it applies in TFTESPI mode exactly the same as NATIVE.
      This node's `BoardSettings.h` has the identical `TOUCH_RST == DISPLAY_RST
      == gp14` sharing, so the workaround is needed here too. The comment in
      Turntable's code is worth keeping close to verbatim: without the
      re-init, `tp.init()`'s chip-auto-detection toggles the shared RST pin
      with real reset pulses while probing for GT911/CHSC6540/AXS15231,
      which also resets the RA8876/LT7381 back to power-on defaults -- every
      subsequent draw call then succeeds with no error and no hang, it is
      just invisible.
- [x] **Resolved 2026-09-22: actual panel resolution, taken from the matching hardware
      combo, not guessed.** `UserInterface.cpp`'s `setupDisplay()` is shared source, compiled
      differently per `#if defined(...)` combo block in `NodeConfig.h` -- and Turntable's
      currently-active build uses **Combo B** (`TURNTABLE_BREAKOUT_PARALLEL_TMC2209`, SSD1963
      parallel, `HRES 800`), a different display family entirely from this project's RA8876/
      LT7381 SPI one. This node's actual match is **Combo A**
      (`TURNTABLE_BREAKOUT_SPI_TMC2209`) -- present in the same file, real and previously
      working ("run successfully with a 10.1" panel" per `pin_map_and_interfaces.md`), but
      *commented out* in Turntable's own active config, so less continuously exercised than
      Combo B day to day. Its pin roles match this project's `BoardSettings.h` exactly (cross-
      checked, not assumed), and its geometry block is the one to use here:
      **`HRES 1024, VRES 600, ROTATION 0, TOUCH_ROTATION 180`** -- not the 800x480 numbers
      that belong to the unrelated SSD1963 combo. Worth remembering this file mixes two
      different pieces of hardware before trusting any other constant out of it.
- [x] **`UserInterface.cpp`/`.h` is the real reference for this phase, not
      `DisplayDriver.cpp`/`my_bb_captouch.cpp`** (those are just the
      low-level chip wrappers; this is where Turntable's actual screens,
      touch handling and the display-refresh architecture live). Worth
      pulling over as a pattern, not copied wholesale (it is turntable-
      specific content -- `drawBridge`/`drawTurnTable`/`drawTrack`/door
      buttons -- none of which applies here):
      - **Dirty-flag redraw, draining once per `loop()`** -- callers never
        draw directly inside a callback; they set a bit
        (`markTrackDirty()`/`markBridgeDirty()`/etc.) and `updateDisplay()`
        drains all pending flags once per `loop()` iteration, coalescing
        bursts into one draw pass. This is the same shape this project
        already uses everywhere else for cross-core/event-driven updates
        (`callbacks_power.cpp`'s announce ring, `callbacks_dcc_cv.cpp`'s
        request/result hand-off) -- a natural fit, not a new idiom to learn.
      - **Hotspot touch model**: `setHotSpot(box, x1,y1,x2,y2)` registers a
        rectangular region per logical button; `touchIO()` reads the
        controller and `HotSpotBox(x,y)` resolves a touch to a box ID.
      - `_displayOK` (true only if `tft.init()` succeeded) gates all display
        code so a missing/disconnected panel degrades gracefully instead of
        hanging or crashing -- worth keeping. **Real risk found while reading
        this**: TFTESPI mode's `tft.init()` is `void` and *hangs* if the
        chip does not respond (only `RA8876_NATIVE`'s `init()` returns a
        checkable `bool`) -- `_displayOK` can't actually protect against
        that hang in TFTESPI mode, only against what happens *after* a
        successful init. Not solved in Turntable either; worth deciding
        whether this node should live with that risk (screen is optional,
        DCC/LCC/RailCom keep working without it) or wants something sturdier
        (e.g. Core 0 stays responsive to LCC regardless, so a hung display
        init would only cost the screen, not the layout -- needs confirming
        display bring-up truly can't block anything CAN/DCC-critical).
      - **Discrepancy worth resolving before writing code, not silently
        inheriting**: Turntable's `setupDisplay()` runs from **Core 1**'s
        `setup1()`, and at least one update path (`updateBridgeAnimation()`)
        runs from **Core 0**'s `loop()`, guarded by a `_display_page_drawing`
        flag against the two racing on SPI1. This node's own Phase 7 plan
        (below) already calls for Core 0 only, "matches Clock_Lights' own
        convention and keeps SPI transfers off the core that's timing-
        critical for DCC bit generation" -- i.e. deliberately NOT
        Turntable's split-core pattern. That earlier decision stands; noting
        the conflict explicitly so it doesn't get silently overwritten by
        just copying Turntable's structure along with its drawing code.
- [x] Design the status screen(s): power state, short/fault, RailCom
      activity/last-read address — the state that would otherwise have gone
      to the 3 dropped indicator LEDs, plus whatever else is useful (loco
      being programmed, active auto-refresh slot count, etc.). Done: one screen,
      see "Implemented" below.
- [x] **Scope decided 2026-09-22 (the user): "Status + a simple control or
      two."** Read-only status (power state, short/fault, RailCom activity/
      last address, loco being programmed, auto-refresh slot count) plus a
      modest first step into input -- a track-power on/off touch control,
      not the full CV-entry scope. **How it should reach the DCC engine**:
      through LCC, the same way JMRI's power button already does, not a
      direct OpenDccCLib call from the display code -- the touch handler
      should just be another producer of Emergency Off/Clear Emergency Off,
      landing in the exact same `callbacks_power.cpp` request/apply path
      everything else already goes through. Keeps one source of truth for
      track power and means other nodes on the bus see the change too,
      instead of the display silently diverging from what LCC reports.
- [x] Wire display/touch driver on **Core 0** -- done, see below; not Core 1.

**Implemented 2026-09-22, same session.** New `src/StatusDisplay.h`/`.cpp`. One screen, no page
navigation (matches the "simpler screens" intent already noted above), the agreed scope:
- **Track power**: ON/GREEN or OFF/RED, with the reason if off (short circuit / watchdog /
  firmware upgrade / "switched off from the layout") folded into the same line rather than a
  separate fault indicator -- both come from the same underlying `HOLD_BY_*` state
  (`callbacks_power.h`) already, so this is one fact, not two.
- **Track power control**: a touch button on the same line, wired to a new
  `CallbacksPower_touch_toggle()` (`callbacks_power.cpp`) -- makes a tap behave exactly like a
  JMRI power-button press (same `_set_requested_state()` path `CallbacksPower_on_consumed_event_pcer`
  uses, refactored out of that function so both share it, plus this function also broadcasts the
  node's own PCER, which the real consumed-event path never needs to since something else already
  sent it). Runs entirely on Core 0 -- no cross-core hand-off needed, since Core 0 already owns
  sending LCC messages either way. Inherits the existing hold rules for free: cannot override a
  firmware-upgrade hold, same as a JMRI power-button press cannot (Phase 9's own fix).
- **RailCom**: last detected address (new `CallbacksPresence_most_recent()`, a wraparound-safe
  scan of the existing presence table for the newest `present` entry -- no new tracking, this
  data already existed, it just was not exposed).
- **Programming**: whether a service-mode/POM CV operation is running and for which address (new
  `CallbacksDccCv_operation_active()`/`_operation_address()` -- again, the underlying `_active`/
  `_active_address` fields already existed for the console's `cvstatus`; this just exposes them).
- **Locomotives**: live count vs. the CDI ceiling (new `CallbacksTrain_active_count()`/
  `_active_ceiling()`, exposing the already-tracked `_trains_created`/`_max_active_locomotives`).

Redraw strategy: each field caches its own last-drawn value; `StatusDisplay_run()` (Core 0,
every `loop()`) re-reads live values and only erases+redraws a field that actually changed --
the same "never draw inside a callback, let a once-per-loop pass decide" idea Turntable's
dirty-flag system uses, scaled down to four polled fields instead of a bitmask queue (this
screen has nothing like Turntable's animated bridge to justify that machinery).

**A more serious risk than first flagged, found while actually sequencing the init call, fixed
with a new build flag**: `StatusDisplay_setup()` has to run from `setup()`, before `loop()` --
and therefore before `OpenLcbConfig_run()` -- ever runs for the first time. Since TFTESPI's
`tft.init()` blocks forever if the panel does not answer, a missing/dead display would not just
lose the screen, it would hold the **entire node off the LCC bus**, not just the display, until
Core 1's hardware watchdog (Phase 5c) notices Core 0's heartbeat stopped and resets the chip --
which then hangs at the same place again, forever, on a board with no display fitted. Earlier
notes in this file calling this "only costs the screen, not the layout" were wrong; corrected
here. Not solved with a real fix (would need a lower-level chip-presence probe than this library
exposes); contained instead with a new `STATUS_DISPLAY_ENABLED` flag (`BoardSettings.h`,
default ON) that gates the calls to `StatusDisplay_setup()`/`_run()` entirely, so a board built
without a display populated never risks the hang at all. A board that DOES have the display but
hits a wiring fault still has this failure mode -- accepted for this first cut, same as
Turntable's own code appears to.

Compiles clean (`arduino-cli`, same FQBN as Phase 9's checks): 254,924 bytes (12%) flash, 52,168
bytes (9%) RAM -- up from 195,768/9% before this phase, entirely the new display code and the
TFT_eSPI_RA8876 library it pulls in. **Not bench-tested at all** -- no real hardware access this
session, and unlike Phase 9 this is new code without a closely-matching working reference to
lean on (Turntable's Combo A is real but dormant in their own active build, and none of its
actual screen content was reusable here, only its init sequence and general architecture).

**Bench results (2026-09-22, the user, real hardware):**
1. [x] **PASSED**: display lights up, orientation correct (ROTATION 0, confirmed right first
      try), boot completes normally -- `tft.init()` did not hang.
   - **FOUND (the user): the power button's actual touch point was in the corner diagonally
     opposite the button drawn on screen.** Root cause: `TOUCH_ROTATION 180` was defined
     (correctly, from Turntable's matching Combo A) but never actually applied anywhere --
     `StatusDisplay_setup()` called `tp.init()` and then just used `ti.x[0]`/`ti.y[0]` raw,
     with no rotation step. `my_bb_captouch.cpp` has a public `setOrientation(orientation,
     width, height)` that `getSamples()` checks on every call (`fixSamples()`, applying exactly
     `x = width-1-x; y = height-1-y` for 180 -- matching the "diagonally opposite corner"
     symptom precisely) -- it was simply never called. **Fixed**: one line,
     `tp.setOrientation(TOUCH_ROTATION, HRES, VRES)`, right after `tp.init()`. Recompiled clean
     (254,972 bytes, +48 from the one call). Not yet re-tested on hardware.
2. [x] **PASSED (the user): retested the power button after the touch-orientation fix -- works
      fine**, both directions.
      - **Changes requested from this round of bench testing, all implemented same session:**
        - **Bigger debounce.** The original cut only edge-triggered on touch-down, with no
          actual time-based debounce at all -- capacitive touch contact/release chatter right at
          the edge of detection could present as more than one touch-down within a single
          intended tap. Added `TOUCH_DEBOUNCE_MS` (500 ms) in `StatusDisplay.cpp`: an accepted
          toggle is ignored for that long afterward, on top of the existing edge trigger.
        - **Button merged into the status value, not a separate element.** The button used to
          sit off to the right (`BUTTON_X 760`) while "Track Power: ON/OFF" was drawn separately
          at the value position -- redundant. The button now IS the value, at the same position
          the plain text used to occupy (`BUTTON_X = VALUE_X`), with "ON"/"OFF" as its own label.
        - **Coloring reversed to the status convention.** Was colored by the ACTION a tap would
          take (red background while power is ON, meaning "tap to turn off"); now colored by the
          STATUS itself (green while ON, red while OFF), matching how the plain-text version was
          already colored before this merge.
      - **New: a "Track Current" row** (the user: "add a display of track current if you can").
        Reused existing state rather than adding new sampling -- `callbacks_protect.cpp` already
        computes a peak/average main-track current over each complete one-second window for the
        `mcur` console command (`_last_main_peak_ma`/`_last_main_avg_ma`/`_last_valid`), just
        never exposed it. New `CallbacksProtect_main_current_ma(peak_out, avg_out)` accessor
        (`callbacks_protect.h`/`.cpp`) exposes exactly that, and `StatusDisplay.cpp` shows it as
        "N mA avg (M mA peak)" or "no reading yet" before the first complete window.
      - Recompiled clean, 255,100 bytes. Not yet retested on hardware -- next boot will cover it.
      - **PASSED (the user) with one follow-up**: "the peak current is not useful, it does not
        scale with the average when I run up the loco speed. The average seems to scale properly
        with speed setting." Consistent with peak being the single highest instantaneous sample
        in the window -- on a DCC track that is plausibly dominated by switching-edge transients
        (PH toggling, RailCom cutout edges), not the loco's actual draw, so it would not be
        expected to track speed the way an average does. The Phase 5 current-sampling code
        itself was not touched or investigated further -- out of scope for a display-only
        request, and peak is presumably exactly what the short-circuit trip threshold should be
        watching regardless of whether it is a useful number to show here. **Fixed**: dropped
        peak from the display entirely, "Track Current:" now shows just "N mA" (average).
        `CallbacksProtect_main_current_ma()` still returns both (unused peak left for a future
        caller, not worth trimming the accessor over one unused display field). Recompiled
        clean, 255,060 bytes.
3. [x] **PASSED (the user): "why off reasons display correctly."** Short circuit, watchdog
      reset and firmware upgrade all show their correct distinct reason text.
4. [x] **PASSED (the user): "railcom shows the loco address."** `CallbacksPresence_most_recent()`
      correctly surfaces what the presence table already tracked.
5. [x] **PASSED (the user): "programming shows active cv tasks in progress."**
      `CallbacksDccCv_operation_active()`/`_operation_address()` correctly surface the CV
      engine's own `_active`/`_active_address` state. **Superseded 2026-09-23** by the
      last-result row (item 7's fix below); both accessors are gone.
6. [x] **PASSED (the user): "locomotive count works."** `CallbacksTrain_active_count()`/
      `_active_ceiling()` track correctly against the live pool.
7. [x] Deliberately disconnect the display (or set `// #define STATUS_DISPLAY_ENABLED` off) and
      confirm the rest of the node -- LCC, DCC, RailCom -- is completely unaffected either way.
      **FAILED, then fixed, 2026-09-23: the display was breaking the programming track.**
      Found while bench-testing the PR #6/#4 work: JMRI and console programming-track reads
      came back as noise (`read1x 1 20` spread over seven or eight values, 5/20 majority), with
      the pre-session build too, so not from that work. Bisected by build, each on the bench,
      main track on throughout:
      - display running: bad (twice, plus the diagnostics build once looked good -- a fluke,
        or its extra ISR work shifting things; `msample` on/off made no difference there);
      - one extra settling ADC conversion after the main-channel sample: still bad (reverted);
      - `STATUS_DISPLAY_ENABLED` off: 20/20, JMRI CV 1-5 clean;
      - display initialized but `StatusDisplay_run()` doing nothing: 20/20.
      So the display's live bus traffic on Core 0 (touch over I2C every `loop()`, SPI redraws
      on every change -- the current row changes almost every window) corrupts the service
      track's ACK detection (~10 mA, ~11 mV at the ADC); the panel merely being powered does
      not. Touch vs. redraw was not split out. **Fix** (`src/application_callbacks/callbacks_cv_activity.*`):
      every service-track operation (JMRI and console) now starts through thin wrappers there;
      the display stays off its buses while one runs and for 250 ms after, and an operation
      that starts mid-redraw waits for it (at most 100 ms; both sides raise their own flag,
      then check the other's). Touch polled every 50 ms instead of every pass. The Programming
      row can no longer show "in progress", so it shows the **last result** instead --
      `read CV 1 = 100`, `write CV 3 = 50 OK`, `read CV 1: no locomotive` (yellow),
      `POM 3: read CV 8 = 151` -- back to `idle` after 30 s. LCC results are recorded where
      `callbacks_dcc_cv.cpp` decides the final answer (so its CV 8 probe never shows);
      `read1x`/`write1x` record their vote/outcome. Vendored library untouched (it has no
      public "busy" query). 256,452 bytes flash. **Bench, the user, 2026-09-23: all pass** --
      `read1x 1 20` 20/20 with the display on, JMRI programming-track reads/writes correct
      and shown on the row, the row returns to `idle` after 30 s, the power button still
      toggles, a JMRI POM read shows as `POM <addr>: …`.

## Phase 8 — LCC-cable DCC repeater (Full Scale Interface)

Design decided (`command_station_design.md`'s new section) — not yet built.
Distributes DCC to boosters over the LCC cable's `ALT_L`/`ALT_H` pair,
per NMRA S-9.1.2's Full Scale Power Station Interface, confirmed against
TCS's own published implementation for interoperability.

- [x] Interface type decided: Full Scale (±8.5–24V, ≤1A), not Driver/Receiver
      — matches TCS's own CS-105/B-106, confirmed from their docs.
- [x] Driver decided: third DRV8874, PH/EN fanned off the same
      `MAIN_PHASE`/`MAIN_ENABLE` GPIOs as the main track (bit-for-bit
      identical output, cutout included, no new GPIOs). Current-limited via
      `VREF`/`IPROPI` same mechanism as service track — **corrected
      2026-08-25 (twice)**: `R_IPROPI` is the carrier's own on-board 2.49kΩ
      resistor, not the originally-specified 4.7kΩ external one (removed
      entirely); `VREF` divider is 11.0kΩ/1.00kΩ (not the first-corrected
      5.23kΩ/1kΩ, once the carrier's own 10kΩ `VREF`-to-`nSLEEP` resistor
      was also found) → ITRIP≈473mA. See Phase 2 entry above and
      `command_station_design.md` for the full story. Output protection:
      series resistor + bidirectional TVS (SMBJ33CA) per line. The resistor
      was 47Ω here, then 100Ω 2512 on the schematics from 2026-09-13; on
      2026-10-10 it was set to 2.2Ω (see the S-9.1.2 items below).
- [x] Tap point decided: through-hole solder pads on the existing v3.0
      board's RJ45 jacks (pins 4/5) — no board modification needed for a
      first prototype.
- [x] **`VREF`/`ITRIP` confirmed on real hardware, 2026-08-26**: `VREF`
      measured 540mV against the corrected ≈529mV prediction. Current-limit
      trip behavior confirmed with a 9V supply (avoids a second ground
      reference vs. mixing supplies) and a 10.5Ω resistive test load
      (≈857mA unlimited, well above the ≈473mA target) — scope showed the
      expected fixed-off-time chopping, with a periodic gap matching the
      RailCom cutout window on the shared `MAIN_ENABLE` (expected, not an
      anomaly). `nFAULT` stayed correctly inactive throughout. See
      `command_station_design.md` for the full writeup.
- [x] Confirmation the cutout (a brake: the pair shorted to
      ~0V, not floated) appears cleanly on the *tapped RJ45 pins*
      specifically (past the series resistors/TVS network) — the trip test
      above was done directly at the DRV8874's own `OUT1`/`OUT2`, not
      through that output path. **2026-11-02, on alt v2's J3 with 100Ω as
      built** (`alt_v2_bringup.md`): a brake, each pin within 0.03V of GND,
      26.6-26.7 to 454.8-455.3µs after the end bit, no load and into 94Ω.
- [x] Validate against `LCC_RPiPico_Booster`'s input stage once both exist
      (`booster_node_design.md` §5: two 6N137s, LEDs anti-parallel). It must
      read this repeater's braked cutout as a cutout, with the real timing,
      not just the calculated values. (This item used to name the booster's
      window comparator and a tri-state cutout; the booster has neither
      since 2026-10-10.) **2026-11-26, both int_v1 boards on the layout**
      (the Booster's `int_v1_bringup.md` C6): over one LCC cable from this
      station's jack, the Booster counted its packets with none bad and its
      cutouts paired with them. The two districts were in phase across the
      gap (0.1 V), cut out together, and a locomotive crossed with no trip.
      Alt v2's J3 had fed the same input stage since 2026-11-17.
- [x] **Checked against S-9.1.2 (2021) and TN-9.1.2, 2026-10-10**
      (`command_station_design.md`, "Interface type" and "Output
      protection"). Two gaps found, both decided the same day:
  - R7/R8 at 100Ω cannot meet §2.2.1's ±8.5V into 100Ω at any legal supply
    voltage (the load sees VM/3), and limited fan-out to about four
    boosters. **Set to 2.2Ω**; the DRV8874's ≈475mA limit protects
    against shorts. Fan-out becomes about 34 of our boosters at 15V.
  - Nothing ties `ALT_L` to `ALT_H` when the station is off (§2.1.1).
    **Add a ~10kΩ bleed resistor across the pair.**
- [x] `RPiPico_CS_int_v1` (the user, 2026-10-10, schematic and PCB; not
      ordered): R7/R8 2.2Ω 2512, bleed resistor R11 10kΩ 0805 across
      `ALT_L`/`ALT_H`.
- Alt v2 is **not** changed (the user, 2026-10-10): its bare board is in
  transit and int_v1 supersedes it, so its design stays as the record of
  what was built (100Ω, no bleed). If its repeater is used on the bench,
  2.2Ω fits R7/R8's 2512 pads and a 10kΩ can go across the RJ45's pins 4/5.
  No 2.2Ω parts are on hand (the user, 2026-11-02), so that card's J3 ran
  as built, the same day: the level (VM/3), the cutout, a short limited by
  the 100Ω (no effect on the main track or the station) and the DC with the
  main track off, in `alt_v2_bringup.md`, "The repeater (J3)". The ±8.5V and
  chopping item below needs 2.2Ω, so it waits for int_v1.
- [x] Bench: ±8.5V or more into 100Ω at the RJ45 at the lowest track
      voltage used; a short at the RJ45 for a second or two at 12V (the
      DRV8874 chops). Not held, and not at 24V: see the next item.
      **2026-11-24, int_v1's C1:** ±11.2-11.6V into 100Ω at 12V, about
      9V on the 8.5V line; U1 chops a short at 2.25-2.5A, about 2.7W in
      each of R7/R8.
- [ ] **A sustained short at the RJ45 overheats R7/R8** (found 2026-11-12).
  - A short has almost no inductance, so U1's chopping holds the *average*
    current near 475mA but delivers it in pulses of VM/4.6Ω.
  - R7/R8 then take about a quarter of VM, in watts, each: ≈3W at 12V,
    5.5W at 24V, against 1W 2512s. The 0.5W written before held only for a
    steady current.
  - The firmware cannot see it: U1's nFAULT is unconnected, and ALT_CS does
    not reach the Pico.
  - Details: `command_station_design.md`, "Output protection".
  - To decide:
    - a PTC in series;
    - on int_v1, perhaps a 2920 PTC on R7's 2512 pads (part and fit not
      checked);
    - for the next spin, U1's nFAULT or IPROPI to the Pico.
  - **int_v2 (2026-11-13, schematic):** F1/F2, Bel 0ZCG0020AF2C (200mA
    hold, 60V), after R7/R8. A short should trip them within seconds; the
    capacity becomes about 200mA. No GPIO for nFAULT. int_v1 as built
    keeps no PTC. `RPiPico_CS_int_v2`'s CHANGELOG has the numbers and the
    bench check.
- [x] Label (§5): Full Scale, output current capacity (≈475mA on int_v1,
      about 200mA on int_v2 with its PTCs), which terminal is A (positive)
      and B. **Moved to int_v2** (the user, 2026-11-28): on the silkscreen
      by J301/J302, in `RPiPico_CS_int_v2`'s CHANGELOG, "Planned for v2"
      (listed there since 2026-11-24). int_v1 as built gets none.

## Phase 9 — Firmware upgrade through LCC

**DONE.** Built 2026-09-22: JMRI's Download Firmware completes, both a same-image round trip and
a real version change. All bench checks passed (items 2, 4, 5 and 6 on 2026-09-26); see "Bench plan
and results" below. The one cosmetic gap item 6 found (JMRI's power indicator) is fixed.

**Writes placed by their address (2026-11-26; passed on int_v1 the same day, `int_v1_bringup.md` C6).** Until
then `Callbacks_write_firmware()` appended each write's bytes in the order they came and never read
`config_mem_write_request_info->address`. Two ways that garbles an image:
- a write JMRI sends twice (its reply lost on a busy bus) goes in twice;
- a datagram short a CAN frame goes in short (datagram frames carry no length, so the library cannot
  tell).

Either shifts everything after it. Inside the identity marker, the image is refused. Anywhere else, a
garbled image with its marker intact passes the check and is flashed. The Booster found it on the
layout: its image H was refused as "missing its firmware identity" with the marker intact in the
file. The Booster's `booster_firmware.cpp` came from this file. It was fixed first, and this is the
same fix:
- `CallbacksFirmware_session_append(address, data, len)`: the first write's address is the image's
  byte 0.
- A write at the next byte is appended.
- A write wholly within the bytes already taken is answered OK, skipped and counted.
- Anything else (a hole or an overlap) fails at once. The console says where it was and where the
  next byte was, and every later write fails too, so the image is refused.
- The web page's `/fw` passes its own offset into the file: the piece's offset plus what of it was
  read before. It repeats a lost piece itself, so its writes are always the next byte.
- The commit also refuses a file that starts with `UF2\n` (a `.uf2`) or 0x7F `ELF` (an `.elf`).
  Either can hold the marker (the Booster's H `.uf2` did), and PicoOTA's loader writes the file to
  flash as it is. The web page's commit answers 422 with the reason
  (`CallbacksFirmware_session_format_problem()`).
- Every ending prints the bytes taken in order, their CRC-32 and the writes skipped as resends: the
  commit, a refusal, an abort, the 30 s timeout and a session started again.

The original scoping pass follows. Research and scope recorded 2026-09-22 (new session, picking this up from the item
above), per the user's new item -- following the same "record the research and a proposed plan
first" pattern Phase 5 started with (`48298da`). Nothing implemented yet; this is the scoping
pass the item above asked for.

- **The vendored OpenLcbCLib already has most of the protocol layer built -- checked directly,
  not assumed.** `CONFIG_MEM_SPACE_FIRMWARE` (0xEF) is a real case in both
  `protocol_datagram_handler.c`'s space dispatch and `protocol_config_mem_operations_handler.c`'s
  `_decode_to_space_definition`; Freeze (0xA1)/Unfreeze (0xA0)/Update Complete (0xA8)/Reset-Reboot
  (0xA9) are all real dispatched sub-commands (`openlcb_defines.h`, `protocol_datagram_handler.c`
  ~L1261-1289); both the Datagram write path
  (`ProtocolConfigMemWriteHandler_write_space_firmware`) and the Stream write path
  (`ProtocolConfigMemStreamHandler`'s write-stream-firmware handler) exist -- read (not written)
  for firmware is deliberately not wired, per `openlcb_config.c`'s own comment ("firmware space is
  write-only for upgrades"). It's off: `OPENLCB_COMPILE_FIRMWARE` is commented out in
  `openlcb_user_config.h` ("no firmware-upgrade driver wired up yet"), which zero-initializes
  `address_space_firmware.present` to false (`openlcb_user_config.c`, item 13) and compiles all of
  the above out.
- **Four driver hooks are what's actually missing** (`openlcb_config.h` L328-365, all required once
  `OPENLCB_COMPILE_FIRMWARE` is on): `freeze`/`unfreeze` (called on the Freeze/Unfreeze datagram),
  `firmware_write` (called per write, async completion via a `write_result_t` callback -- the
  library builds the Write Reply OK/Fail datagram itself), and `cleanup_before_handoff` ("Tear down
  all peripherals and core state before handing off to the other binary" -- the library's own
  wording, called right after Freeze's phase-2 ACK and again from Reset/Reboot). None written yet.
  This node's `openlcb_config_t` (wired in the `.ino`) has no entries for any of the four.
- **"The other binary" is not a turn of phrase -- both the library's own comment and JMRI's actual
  client confirm a two-binary model, not self-overwrite-in-place.** JMRI already ships a working
  client for this (OpenLCB menu -> Download Firmware; `LoaderFrame`/`OpenLCBlibrary` help pages on
  jmri.org, checked via web search): *"Firmware updates are done through a freeze operation to the
  memory space containing the program, which clues the node to retreat to its downloader, followed
  by a sequence of memory write operations via datagram or stream until complete."* So the client
  side is not a gap -- only this node's side is missing. `openlcb_config.h` also has an
  `OPENLCB_COMPILE_BOOTLOADER` preset (auto-enables DATAGRAMS + MEMORY_CONFIGURATION + FIRMWARE) that
  excludes the normal non-firmware write-space dispatchers when defined
  (`protocol_config_mem_write_handler.c` L273-279) -- i.e. the library expects a second, minimal
  build: a small downloader binary with no DCC/Traction/display code in it at all, separate from
  this project's normal application image.
- **Why the two-binary model matters here specifically: it's the only way this doesn't collide with
  the internal-flash rule.** `BoardSettings.h`/`rpi_pico_drivers.cpp`'s `#error` and this file's own
  step-5 notes: "an RP2350 flash erase stalls both cores, including the 58us DCC bit-timing ISR."
  Config memory dodges this by living in the I2C EEPROM; firmware can't -- there's nowhere else on
  this board to execute from. A downloader binary with no DCC code compiled in isn't ticking that
  ISR while it's the one running, so the stall has nothing live to glitch -- **provided** the
  application's `cleanup_before_handoff` actually stops Core 1's DCC engine and cuts main track
  power before handing off, the same way Emergency Off and the Phase 5 short-circuit trip already do
  (`callbacks_power.cpp`, `callbacks_protect.cpp`). Not designed yet, just identified as the
  requirement the handoff must satisfy.
- **RP2350 (not RP2040) also has its own real bootrom-level support aimed at the same problem** (web
  search, not cross-checked against the datasheet directly): a flash partition table with two
  application slots ("A"/"B") so a new image can be written to the inactive slot while the current
  one keeps running, and a boot-slot switch on reboot -- RP2350 datasheet Section 5, `pico-sdk`'s
  `pico/bootrom.h`. **Not the recommended path here** -- see next.
- **Recommendation: use arduino-pico's own built-in OTA mechanism, not the raw RP2350 partition
  table -- checked against the installed toolchain directly, not just its web docs.** This project
  already builds with arduino-pico core **6.1.0** (confirmed installed at
  `%LOCALAPPDATA%\Arduino15\packages\rp2040\hardware\rp2040\6.1.0`), and that install already has
  `ota\memmap_ota_rp2350.ld` and `lib\rp2350\ota.o` -- the OTA bootloader is already built for this
  exact chip, not just RP2040/Pico W. Read the installed `docs\ota.rst` directly (more authoritative
  than the web copy for what this toolchain version actually does):
  - **This already is a two-stage model, and the second stage already exists** -- the ROM layout is
    `[boot2.S] [OTA Bootloader] [0-pad] [OTA partition table] [Main sketch] [LittleFS filesystem]
    [EEPROM]`. The running sketch (this project's normal application -- DCC, LCC, everything) never
    writes application flash itself: it stores the new image as a file on LittleFS plus a small "OTA
    command" file, then reboots. **The separate OTA Bootloader stage runs before `setup()`/`setup1()`
    even exist** -- it checks for the command file, verifies the image, does the actual flash
    erase/program, and reboots into the result (or jumps straight to the existing sketch if no
    command file is present). This is OpenLcbCLib's "hand off to the other binary" for free -- no DCC
    code is compiled into or running in that stage, so the flash erase that stalls both cores never
    has a live 58us ISR to glitch, without this project having to design or build that binary itself.
  - **Transport-agnostic, confirmed**: "The Stream Interface is the base for all other update modes"
    -- `Update.begin(len); Update.writeStream(streamVar); Update.end();` -- and the docs explicitly
    call out "ZModem receive over a UART port, etc." as a supported custom transport alongside
    WiFi/HTTP. Feeding it bytes arriving from LCC datagrams/stream instead is the same shape of
    problem the API is already meant to handle -- not fighting the library's design.
  - **Power-fail safety already engineered**: an interrupted update just leaves the OTA Bootloader to
    retry from scratch on the next boot ("except if the OTA bootloader itself is being changed" --
    so this project should only ever push new *application* images over LCC, never try to update the
    OTA Bootloader stage that way).
  - Also gets GZIP decompression (smaller transfers over a CAN-speed link) and optional RSA-2048/
    SHA256 signed-update support "for free" if wanted later -- not needed for a first cut.
  - `PicoOTA`'s own API surface (`libraries\PicoOTA\src\PicoOTA.h`/`.cpp`, `begin()`/`addFile()`/
    `commit()` from the example) and the lower-level `Updater` class are on disk in this same
    install -- not yet read in enough detail to design the exact `freeze`/`firmware_write`/
    `unfreeze`/`cleanup_before_handoff` -> `Update`/`picoOTA` call mapping; that's implementation
    work, not scoping.
- **No existing same-author reference to copy from here**, unlike the CAN driver (Turntable's copy)
  or the RP2350 DCC driver (OpenDccCLib's own MSPM0 reference) -- searched, found no OpenLcbCLib
  example wiring these four callbacks to any target. This would be new design, not adaptation.

**Not investigated yet / open before any code gets written:**
- [x] Whether this changes the `OPENLCB_COMPILE_BOOTLOADER` question -- resolved: no second
      LCC-speaking binary needed. Confirmed from Turntable's actual working code (below), which
      does not define `OPENLCB_COMPILE_BOOTLOADER` at all -- the normal application owns the whole
      Freeze/write/Unfreeze conversation itself (staging into LittleFS) and just reboots at the
      end; arduino-pico's own OTA Bootloader stage is the "other binary" the library's comment
      means, and it is not LCC-aware at all.
- [x] Flash-size/LittleFS partition selection -- resolved: Arduino IDE Tools > Flash Size >
      **"4MB (Sketch: 2MB, FS: 2MB)"** for the Pico 2 board entry (`rp2040.menu.flash.
      4194304_2097152` in the installed core's `boards.txt`, read directly, not guessed) -- same
      split Turntable's `sketch.yaml` uses (`flash=4194304_2097152`). 2MB for a ~200KB sketch and
      a staged ~200KB image is generous headroom either way.
- [x] Exact call mapping from the OpenLcbCLib callbacks to `Update`/`PicoOTA` -- resolved by
      reading Turntable's real, working implementation instead of the library headers alone (see
      "Implemented", below): `freeze` -> `LittleFS.begin()` + open a staging file; `firmware_write`
      -> append the chunk to that file (transport-agnostic -- see next item); `unfreeze` (success)
      -> `picoOTA.begin()`/`addFile()`/`commit()` + `rp2040.reboot()`. No `Update`-class streaming
      call turned out to be needed -- Turntable's version writes straight to a `LittleFS::File`.
- [x] Datagram vs. Stream transport -- turned out to be moot for this code: `Callbacks_write_firmware`
      just appends whatever bytes arrive in `config_mem_write_request_info->write_buffer`/`bytes`
      per call, regardless of which transport the library used to get them there. Which transport
      JMRI's Download Firmware tool actually chooses is still unconfirmed, but it does not change
      anything on this side. (Since 2026-11-26 each write is placed by its `address`, not
      appended as it comes: see the top of this phase.)
- BOOTSEL/USB UF2 recovery as the hard fallback -- the OTA docs' own power-fail-safety story
      only covers a power cycle mid-update, not a genuinely bad/corrupt image being accepted.
      Tracked as item 2 of the bench plan below (not repeated here).
- [x] How the `.bin` gets produced -- Arduino IDE "Export Compiled Binary" for this board target;
      not yet run for this project, first bench-plan item below covers it. GZIP-compressing it
      first is still a real option (supported per the research above) but not needed to get a
      first working upgrade, so left for later.

**Implemented 2026-09-22, same session, on the user's direction ("this is already implemented in
the four other node projects, just use what was done in Turntable") -- ported from
`LCC_RPiPico_Turntable`'s `callbacks.cpp`, not designed from scratch.** Compiles clean
(`arduino-cli`, `rp2040:rp2040:rpipico2` with `flash=4194304_2097152`, same FQBN as Turntable's
`sketch.yaml`): 195,256 bytes (9%) of the 2MB sketch partition, 51,752 bytes (9%) RAM, no
warnings. **Not bench-tested -- no real hardware access this session.** See the bench plan below
before trusting this on the layout.

- `openlcb_user_config.h`: `OPENLCB_COMPILE_FIRMWARE` on.
- `openlcb_user_config.c`: `address_space_firmware` populated on the command station's own
  `node_parameters_t` only (`present = true`, `address_space = CONFIG_MEM_SPACE_FIRMWARE`,
  `highest_address = 0xFFFFFFFF` -- a byte stream, not addressed CV-style, matching Turntable's
  own bounds). Train nodes' `node_parameters_t` was not touched, so it zero-initializes to
  `present = false` as before -- only the real flashable binary offers the firmware space, not a
  virtual per-locomotive node.
- New `src/application_callbacks/callbacks_firmware.h`/`.cpp`: `Callbacks_freeze`/`_unfreeze`/
  `_write_firmware`, staging the incoming image as a file on a LittleFS partition and handing it
  to `PicoOTA` (`picoOTA.begin()`/`addFile()`/`commit()`) on a successful Unfreeze, then
  `rp2040.reboot()` -- the same three functions, same LittleFS/PicoOTA calls, as Turntable's
  `Callbacks_freeze`/`Callbacks_unfreeze`/`Callbacks_write_firmware`. `cleanup_before_handoff`
  (present in this project's vendored `openlcb_config.h` but not in Turntable's older copy of the
  same file -- same `04 Apr 2026` header date on both, so evidently a behavior difference the
  comment date does not track) was deliberately left unset: it is NULL-guarded by the library,
  and the real "hand off to the other binary" already happens automatically, on reboot, inside
  arduino-pico's own OTA Bootloader stage -- nothing here needs to trigger a handoff explicitly.
- **The one real deviation from Turntable, required because this node (unlike Turntable) has a
  live 58us DCC ISR on Core 1 that a flash write must not stall**: `Callbacks_freeze` requests the
  main track OFF, and an aborted upgrade's `Callbacks_unfreeze` requests it back ON, through two
  new functions in `callbacks_power.h`/`.cpp` (`CallbacksPower_request_off_for_firmware_upgrade`/
  `_request_restore_after_firmware_upgrade`) rather than calling the DCC library directly --
  `callbacks_firmware.cpp` runs on Core 0, and per `callbacks_power.h`'s own existing design note,
  only Core 1 may touch DCC scheduler/timer state safely. This reuses that file's existing
  request/apply mailbox (the same shape `_requested_on` and the short-circuit hold already use)
  rather than adding a new cross-core primitive: a new `HOLD_BY_FIRMWARE_UPGRADE` reason alongside
  the existing short-circuit/watchdog ones, applied from `CallbacksPower_apply_requested_state()`
  (Core 1, already called every `loop1()`). **Found and closed one real gap while wiring this in,
  before it reached hardware**: the existing `_fault_off` block let an ordinary Clear Emergency Off
  (JMRI's power button) lift *any* hold, including this new one -- meaning toggling the power
  button mid-upload could have re-energized the track while a flash write was still in flight. Now
  a `HOLD_BY_FIRMWARE_UPGRADE` hold only lifts through the dedicated restore request.
- Confirmed the shared 58us timer genuinely stops (not just track output) when this fires, by
  reading the actual call chain, not assumed: `DccApplicationCommandStationMainTrack_power_off()`
  -> `_interface->timer_stop()`, which routes to `dcc_config.c`'s `_shared_timer_release()` --
  reference-counted, decrementing `_shared_timer_ref_count`; only at 0 does it call
  `RP2350DccDriver_shared_timer_stop()`, which unconditionally `cancel_repeating_timer()`s the
  real hardware timer. **This means the service track must also not be holding the shared timer
  (i.e. not mid-programming-session) for a firmware upgrade to actually silence the ISR** -- true
  in the ordinary case (service track is only powered during an explicit CV session, Phase 2), but
  not yet defended in code (no check/refusal here if service mode happens to be active when a
  Freeze arrives). Worth deciding whether that needs an explicit guard or is an acceptable
  "don't do that" -- open item, not yet resolved.
- `.ino`: `.freeze`/`.unfreeze`/`.firmware_write` wired into the command station's
  `openlcb_config_t`, in declared order (between `.dcc_cv_write` and `.on_100ms_timer`, matching
  `openlcb_config.h`).
- **Found 2026-09-22 (the user): JMRI did not list Firmware Update as a supported protocol for
  this node at all**, despite everything above. Root cause: `openlcb_user_config.c`'s
  `.protocol_support` for the command station node was never given the `PSI_FIRMWARE_UPGRADE`
  bit (`openlcb_defines.h`) -- present in Turntable's own `protocol_support`, missed when this
  was ported. JMRI decides whether to offer its Download Firmware tool from the node's Protocol
  Support Inquiry reply, so without that bit the node was, as far as JMRI could tell, honestly
  reporting it does not support firmware upgrade -- everything else built would have gone unused.
  **Fixed**: `PSI_FIRMWARE_UPGRADE` added to `.protocol_support`. Confirmed
  `PSI_FIRMWARE_UPGRADE_ACTIVE` (the "an upgrade is in progress right now" variant) is swapped in
  automatically by the library itself (`protocol_message_network.c`,
  `ProtocolMessageNetwork_handle_protocol_support_inquiry`, keyed off
  `openlcb_node->state.firmware_upgrade_active`, which `callbacks_firmware.cpp` already sets/
  clears) -- not something to OR into `protocol_support` directly. Recompiled clean after the fix
  (same 195,336 bytes -- a protocol_support bit is a data value, not new code).
- **Not done**: the Arduino IDE flash-size/partition change itself. This needs Tools > Flash Size
  > **"4MB (Sketch: 2MB, FS: 2MB)"** for the Pico 2 board entry (confirmed the exact menu label by
  reading `boards.txt` in the installed core, not guessed) -- without it there is no LittleFS
  partition and `Callbacks_freeze`'s `LittleFS.begin()` fails harmlessly (logged, upgrade
  refused, main track power request never even fires). **`sketch.yaml` added 2026-09-22 (the
  user, copied verbatim from Turntable's)** -- the user builds through the Arduino IDE menu, not
  arduino-cli, so this is presumably dormant unless the IDE's own profile selector is switched on
  for this sketch; the Flash Size Tools-menu setting above is still the thing that actually needs
  doing in that case.
  **Caveat found while re-verifying the compile with this file in place, not yet resolved:**
  `arduino-cli` (both `--fqbn ... --libraries ...` and `--profile pico2_defaults`) stops finding
  the four already-installed global libraries (`TFT_eSPI_RA8876`, `RA8876_RP2040`, `ACAN2517`,
  `I2C_eeprom`) as soon as `sketch.yaml` exists in the folder at all -- profile-aware builds
  resolve libraries only from what a `libraries:` section declares (this file, copied from
  Turntable, has none) plus the platform's own bundled ones, not the sketchbook `libraries/`
  folder. **Turntable's own `sketch.yaml` has the identical gap** -- this is not something this
  session introduced. Whether it actually bites in the Arduino IDE itself depends on whether the
  IDE's profile-mode build behaves the same way arduino-cli's `--profile` does, or falls back to
  the sketchbook path the way a plain Tools-menu build does -- not verified here (no way to drive
  the actual IDE from this session); worth a quick check next time the IDE is open on either
  project, since a project-mode toggle flipped by habit could silently break the display driver.

  **Resolved 2026-10-13.** The Flash Size setting was lost again (the user, while setting up the
  firmware upload over WiFi of Phase 17b's bench list). Arduino IDE 2 does not read `sketch.yaml`
  at all: profiles and `default_fqbn` are arduino-cli features, and the IDE keeps each sketch's
  board settings itself. So:
  - the build now stops when the flash split has no 2 MB filesystem: `callbacks_firmware.cpp`
    `#error`s on the core's own `FS_START` / `FS_END` defines (exactly 2 MB apart with
    "4MB (Sketch: 2MB, FS: 2MB)", 0 with "no FS");
  - `sketch.yaml` is now for arduino-cli only, and says so: a `default_fqbn` for the Pico 2 W with
    `flash=4194304_2097152` and the options used for every build here, and no profile (a profile
    build sees only the libraries it lists, the gap described above);
  - the README's build notes say to check Tools > Flash Size;
  - **and at run time (the user's idea):** at boot, before the station node is created,
    `CallbacksFirmware_node_parameters()` mounts LittleFS and measures its free space (a staged
    `firmware.bin` from an earlier upgrade counts as free: the next upgrade removes it first). If
    it does not mount, or has less than this image's size plus a quarter, the node is created
    from a RAM copy of its parameters without `PSI_FIRMWARE_UPGRADE` in its Protocol Support reply
    and without address space 0xEF, so JMRI is not offered an upgrade that would fail partway.
    The console says which at boot ("Firmware upgrade through LCC: offered (N KB free in LittleFS;
    this image is M KB)", or "NOT offered" and why). A blank filesystem is formatted by that first
    mount; the main track is off at boot. RAM +864 bytes (the copy).
  - Checked by compiling: arduino-cli with the new `sketch.yaml` and no `--fqbn` builds the Pico 2 W
    with the 2 MB filesystem (647,360 bytes, the same as `--fqbn`); with "4MB (no FS)" the build
    stops at the `#error`. With the run-time guard: Pico 2 W 647,952 bytes, 306,396 RAM, no
    warnings; the DCC interrupt path still all in RAM.
  - [x] Bench (the user, 2026-10-13, with the guards in): JMRI's Download Firmware over WiFi
        works (Phase 17b's list).

**Bench plan and results (2026-09-22, the user, real hardware):**
1. [x] Flash Size Tools-menu option set, reflashed over USB. **Turned up a real gotcha along the
      way, not a code bug**: the Arduino IDE "somehow reverted to not having the flash space
      reserved for the LittleFS" before the first upload attempt -- the Flash Size selection is
      evidently not reliably sticky for this sketch. Worth a visual double-check of Tools > Flash
      Size before every upgrade attempt until the cause is understood; not yet investigated
      further (IDE-specific, not something this session can debug without the GUI).
   - **Unplanned, but exercised a real failure path, first attempt, with the reverted flash
     size**: `LittleFS.begin()` failed inside `Callbacks_freeze` exactly as designed --
     `_firmware_image_valid` false, the subsequent `Callbacks_write_firmware` call correctly saw
     an invalid `_image_file` and replied fail. **Confirmed by the user: main track power was
     requested off even on this failed attempt** (matches the code: the power-off request fires
     before `LittleFS.begin()` is even checked in `Callbacks_freeze`), **and the Write Reply Fail
     reached JMRI correctly.** Genuinely useful first bench result -- the failure path was
     exercised before the success path was, by accident, and both worked.
   - **Answered (the user): it stayed off, had to reboot to recover.** JMRI did not send Unfreeze
     after the Write Reply Fail -- confirming the gap was real, not hypothetical. **Fixed same
     session**: `callbacks_firmware.cpp` now tracks `_upgrade_in_progress`/`_last_activity_ms`,
     set the moment `Callbacks_freeze` requests power off (not only once LittleFS succeeds --
     has to cover this exact failure case too) and refreshed by every `Callbacks_write_firmware`
     call regardless of success. New `CallbacksFirmware_run()` (Core 0, wired into `loop()`
     alongside the other `..._run()` calls) restores main track power itself, the same way
     `Callbacks_unfreeze`'s own abort path does, if 30s pass with no Freeze/Write activity --
     `FIRMWARE_UPGRADE_INACTIVITY_TIMEOUT_MS`. A real Unfreeze (success or fail) clears
     `_upgrade_in_progress` itself, so the timeout only ever fires when the protocol conversation
     genuinely went quiet. Recompiled clean (195,592 bytes, up from 195,336 -- the new tracking
     code).
   - **PASSED (the user, 2026-09-22): reverted the Flash Size setting again and retested --
     the timeout recovered power on its own.** Full console log captured. Sequence confirmed
     exactly as designed: Freeze -> power-off request -> `LittleFS.begin()` FAILED -> "Main track
     power OFF (firmware upgrade)" -> Emergency Off PCER sent once -> 30s -> "no activity for 30s
     -- treating as abandoned" -> "Main track power ON (firmware upgrade aborted)" -> Clear
     Emergency Off PCER sent once. **Bonus finding, not planned for but a good sign**: a real
     Unfreeze datagram (`:X1A550746N20A0EF;` -- `0x20 0xA0 0xEF`, Unfreeze/space 0xEF) arrived
     from JMRI *after* the timeout had already fired and restored power -- presumably JMRI's own
     dialog finally giving up and cleaning up late. Handled correctly with no code changes needed:
     `Callbacks_unfreeze`'s failure branch ran normally and called
     `CallbacksPower_request_restore_after_firmware_upgrade()` a second time, which was a
     harmless no-op on Core 1 (`_fault_off` was already false by then, so the inner guard in
     `CallbacksPower_apply_requested_state()` skipped it) -- no duplicate announcement, no double
     power toggle. The request/apply mailbox shape turned out to be idempotent against this for
     free, not by any special-casing.
   - **Found from the same log, unrelated to the timeout itself**: the Emergency Off / Clear
     Emergency Off announcement messages in `CallbacksPower_run()` (`callbacks_power.cpp`) had the
     exact same missed-case bug the `prot` status printer had before it was fixed above -- a
     nested ternary that only distinguished watchdog from "everything else, call it a short
     circuit," so the actual log read *"LCC: Emergency Off sent (main track cut by a short
     circuit)"* for what was really a firmware upgrade. **Fixed**: rewritten as a plain three-way
     if/else (both the OFF and the restore/ON message), not another ternary -- the ternary shape
     is exactly what let the firmware-upgrade case get missed twice now. Recompiled clean, 195,768
     bytes.
2. [x] Confirm BOOTSEL/USB recovery still works on this board. **PASSED (the user, 2026-09-26):**
      BOOTSEL + USB brings up the drive, a UF2 copied to it boots.
3. [x] From JMRI: OpenLCB menu -> Download Firmware, a same-image round trip. **PASSED (the
      user): "firmware update succeeded."** JMRI listed Firmware Update as supported (after the
      `PSI_FIRMWARE_UPGRADE` fix above) and the upload completed.
4. [x] Main track power OFF for the whole of a *successful* upload. **PASSED (the user,
      2026-09-26):** loco stopped, power OFF / "firmware upgrade" on the Status page and in JMRI,
      back on at the reboot.
5. [x] A genuinely aborted upload. **PASSED (the user, 2026-09-26):** the CAN cable pulled
      mid-transfer (the 30 s inactivity timeout restores power, no reboot) and a power cut
      mid-transfer (boots the old firmware; a following upload succeeds). The partial image is
      never handed to the bootloader: `picoOTA.commit()` runs only at a complete Unfreeze.
6. [x] JMRI's power button mid-upload. **PASSED (the user, 2026-09-26):** the track and the
      station's screen stay off and the upload completes. One cosmetic gap: JMRI's own power
      indicator then shows ON, because JMRI shows what it sent (Clear Emergency Off) and the
      station, refusing it during the upgrade hold, does not announce Emergency Off again to
      correct it. It corrected itself when the upgrade ended. **Fixed and bench-passed
      2026-09-26:** Core 1 now pushes an Emergency Off announcement when it refuses a power-on
      request during the firmware hold, and the station's own touch power button is ignored
      during the hold (it would otherwise announce ON).
7. [x] **PASSED (the user, 2026-09-22): "tried a real version change and it works."** The first
      test where old and new images actually differ -- confirms the OTA Bootloader's own
      erase/verify/flash step, not just the LCC transfer plumbing a same-image round trip already
      exercised. This is the core promise of the feature (new code, not just a no-op overwrite)
      and it holds.

## Future features (Phases 10–14) — planned 2026-09-24; Phases 10 (basic accessories) and 11 built and bench-passed

The user's list, 2026-09-24:
- track current (and voltage) to JMRI;
- a throttle screen;
- a CV programming screen;
- an LCC hub;
- a DCC gateway for well-known events.

The research behind each phase is recorded under it; everything was checked against JMRI 5.17.1's
own jars, the vendored libraries, or OpenMRN source.

**Suggested order:**
1. **Phase 10, DCC gateway.** Application code only, no hardware.
2. **Phase 11, the meters.** Needs one library addition: transmitting an event with a payload.
3. **Phase 12, screen navigation**, then **Phase 13, the CV screen**, then **Phase 12's throttle
   screen.** The CV screen reuses the programming path that is already bench-proven. The throttle
   screen needs the Traction controller handshake, which is the one new protocol role.
4. **Phase 14, the hub.** It needs the hardware swap to a Pico 2 W for WiFi.

### Phase 10 — DCC gateway: well-known LCC events → DCC accessory packets — BUILT (basic accessories; extended 2026-10-10, checked at the station's output)

**Extended accessories (signal aspects), built 2026-10-10.** Both blockers are gone:
- OpenDccCLib #19 (Jim, 2026-10-10, closing our #18) makes the extended builders take the 11-bit
  packet address A10..A0 and encode S-9.2.1 2.4.2; re-vendored to `ff30035` the same day (which also
  brought our #17 in, so U11 is no longer a local change).
- The vendored OpenLcbCLib (`54cb7a87`) already declares ranges by exponent, up to 2^32: the note
  below that it stops at 32768 was about an older copy. One consumer range of 2^19 covers the space;
  `USER_DEFINED_CONSUMER_RANGE_COUNT` 4 -> 5.

What was built (`callbacks_accessory.*`):
- **Event:** `01.01.02.00.01.00.00.00 + (address << 8) + aspect`, address 0-2047, aspect 0-255.
  OpenMRN's `DccExtAccyConsumer` (checked 2026-10-10): `(event >> 8) & 2047` goes straight into
  `add_dcc_accy_address()`, so the address is the packet address -- 4 is the NMRA's user address 1.
  Jim's encoding check: address 1 -> `80 73`, address 4 -> `81 71`.
- **Behavior:** one extended packet per event (the library's repeat default); no off packet, since
  a signal holds its aspect. The Mode setting (off ignores them) and the Queue Time Limit apply as
  for basic accessories. Scheduler key `0xC800 | address`, apart from the basic outputs' `0xC000 |
  output` and every locomotive address.
- **Console:** `accy x <address> <aspect>` prints the event ID and sends the packet directly;
  `accy` counts extended commands separately.

**Bench checks (extended).** The bench has no signal decoder, only the Switch-It (basic accessories),
so the gateway prints each extended packet's bytes, checksum included, as it builds them
(`[DCC 81 71 05 F5]`). Expected, worked out by hand from S-9.2.1 2.4.2:

| Command | Bytes |
|---|---|
| `accy x 0 0` | `80 71 00 F1` |
| `accy x 1 0` | `80 73 00 F3` (Jim's "address 1 → 80 73") |
| `accy x 4 0` | `81 71 00 F0` (Jim's "address 4 → 81 71"; NMRA user address 1) |
| `accy x 4 5` | `81 71 05 F5` |
| `accy x 2047 255` | `BF 07 FF 47` |

1. Each command above prints those bytes and "sent" (main track on).
2. The same events from JMRI's "Send CAN frame" tool (the event `accy x` printed): the console logs
   "LCC DCC gateway: extended accessory ..." with the same bytes.
3. The re-vendor did not disturb basic accessories: `accy 5 c|t` and JMRI's events still throw the
   Switch-It.
4. With the main track off: queued and sent when power returns, or dropped after the limit, as
   for turnouts.
5. The node answers Identify Consumers for an extended event (JMRI's Event table shows the range).

**Bench, the user, 2026-10-10: checks 1 and 3 pass.** Every `accy x` command in the table printed
exactly the expected bytes and "sent", with the main track on; the Switch-It still follows
`accy 5 c|t` after the re-vendor. Checks 2, 4 and 5 were not in the log. No signal decoder is on the
bench, so no decoder has yet shown an aspect: the encoding is checked at the station, against the
standard and against Jim's two examples.

**Built 2026-09-24 (`src/application_callbacks/callbacks_accessory.*`, CDI segment "DCC Gateway" at
origin 140). Bench, the user, 2026-09-25, with a Switch-It rev B driven from JMRI's "Send CAN frame"
tool: tests 1-5 pass:**
1. boot writes the gateway defaults once;
2. the decoder learns and follows `accy 5 c|t`;
3. JMRI events throw and close it;
4. queued while the track is off, sent when power returns; stale after the limit; dropped at once
   with a limit of 0;
5. the Mode settings behave as described.

Test 6, a JMRI route throwing several outputs at once, is deferred: it needs more equipment than is
on the bench. Test 7 found a throttle acquisition failure. It is not in the gateway: the vendored
OpenLcbCLib drops messages addressed to a node that has sent Initialization Complete but not yet
finished announcing its events, and JMRI's Traction controller-assign request for a newly created
train node arrives in exactly that window. The meter "problem" in the same test was the CDI being
set to off.

What was built, and what was decided on the way:
- **Numbering:** OpenMRN's (also TCS's CS-105): accessory n is output n-1 on the wire, board 0 port 0
  for accessory 1. That is 4 below the NMRA/JMRI-DCC convention (JMRI DCC turnout N = our accessory
  N+4). Chosen so event IDs are interchangeable with other LCC command stations.
- **Consumer ranges:** 4096 events each at `…FF.00.00` and `…FE.00.00`, one per direction for 2048
  outputs. These fit the vendored library's range limits and are not affected by the range-ID mask
  bug.
- **Extended accessories (signal aspects) are not handled:**
  - the vendored OpenLcbCLib cannot declare their 2^19-event range;
  - OpenDccCLib's extended accessory builders place the address bits differently from NMRA S-9.2.1
    (`upstream_fixes/README.md`, "Observed, not fixed" 3; raised as OpenDccCLib issue #18, 2026-09-26).
  Revisit after the re-vendor.
- **Settings:** Mode (on with an off packet after the pulse time / on with none / off), Pulse Time,
  and Queue Time Limit (0 = drop commands while the track is off). The user's call, 2026-09-24:
  queue with a time limit, with 0 meaning don't queue.

**Open after the 2026-09-25 re-vendors (found in the bench runs that followed):**
- **RailCom window timing regression.**
  - The diagnostics build (`timing`, `rcraw`, `rcstats`) shows the 58 µs tick interrupt running
    longer than before: longest 107 µs, where it was 43 µs after the 2026-09-21 fix (Phase 5).
    Each cutout timer step waits behind it: SETTLING was more than 10 µs late in 66 % of cutouts
    (3 % then), DELAY in 9 % (1 %).
  - As a result, Channel 1's window closes 40-80 µs late, Channel 1's drain collects Channel 2's
    first byte, and POM reads came back 0.
  - Mitigated in `rp2350_dcc_driver.cpp`: Channel 1 is capped at 2 bytes (S-9.3.2), with a
    "Channel 1 drain ran late" counter in `rcstats`. POM is correct again.
  - **Found and fixed the same day.** Bisect with diagnostics builds:
    - A, `499b130`, before either re-vendor: just as late. So the re-vendors were not the cause.
    - B, `0ae3df5`, OpenDccCLib only: the same.
    - C, current master with the display compiled out: the tick's slow tail almost gone (ticks
      of 40-58 µs: 76, down from 10,240), but Channel 1 still closed 30-50 µs late.
    - Two causes, then:
      - the status display (Phase 7) slows the tick through contention for the shared flash
        cache;
      - the driver armed each cutout step "from now" in the previous step's callback, so every
        step inherited the lateness of all the steps before it.
  - **The fix** (`rp2350_dcc_driver.cpp`, `RP2350DccDriver_railcom_timer_start`): each chain step
    is due at the previous step's deadline plus its duration (`alarm_pool_add_alarm_at`); only the
    arming counts from now.
  - **Bench, build D (display on), 32,958 cutouts:** Channel 1 closes at +123 to +167 µs
    (nominal +151; was +190 to +229); POM cutouts split 2+6; "Channel 1 drain ran late" 0;
    `pomread 3 1` = 3. The 2-byte cap stays as a safety net.
  - **Still open, smaller:**
    - the cutout start (the DELAY step) is more than 10 µs late in about 8 % of cutouts (1 % on
      2026-09-21), so S-9.3.2's 32 µs is sometimes exceeded;
    - the display still slows the tick.

    **Built and bench-passed 2026-09-26: the whole interrupt path runs from RAM.**
    - The SDK alarm pool is replaced by two hardware alarms with their own handlers in RAM. The
      pool's handler is precompiled in `libpico.a` and ran from flash on every tick.
    - Every driver function either interrupt reaches is `__not_in_flash_func()`.
    - The library's interrupt functions (bit encoder, cutout state machine, ACK sampler and the
      hooks between them) are placed in RAM through `DCC_ISR_FUNC`, a local OpenDccCLib hook (U11,
      `upstream_fixes/README.md`) defined in `dcc_user_config.h`.
    - Checked in the linker output of both builds (normal and diagnostics): every function
      reachable from the two handlers is at a `0x2000…` address, and none loads a flash address.
      RAM use +2 KB.
    - **Bench, the user, 2026-09-26** (diagnostics build, display on, 371,396 ticks, 6,911 cutouts):
      - tick run time: longest **16 µs** (43 µs on 2026-09-21, 107 µs in the 2026-09-25 bisect);
      - ticks within 3 µs of the 58 µs grid: **99.7 %** (76 %); more than 12 µs off: 12 ticks,
        0.003 % (1.8 %); worst 24 µs early / 24 µs late (70 µs late);
      - cutout timer steps more than 10 µs late: DELAY, SETTLING, CH1 and GAP **0** (worst 3, 2, 6,
        6 µs), CH2 1 (15 µs). The DELAY step was late in about 8 % of cutouts before, so S-9.3.2's
        32 µs cutout start is no longer exceeded;
      - `rcraw`: every window edge within about 2 µs of nominal (Channel 1 closes at +151 to
        +153 µs; it was +123 to +167);
      - regression: `pomread 3 1` = 3; JMRI takes loco 3 on the first try, presence reported; the
        programming track reads CV 1 = 100.
    - **Left, small:** 12 ticks started 13-24 µs off the grid, while the tick itself never ran over
      16 µs, so something else holds the interrupt off for a moment: probably a stretch with
      interrupts off on Core 1 (the shared-resource lock waiting on Core 0, or a save/restore
      section in the loop). Not chased.
- **Two OpenLcbCLib defects** (`upstream_fixes/README_openlcb.md`, "Open defects"), both fixed
  locally and bench-tested 2026-09-25 (test 6 now passes: JMRI takes a new locomotive on the first
  try); submitted upstream 2026-09-26 as OpenLcbCLib PRs #14 (L3) and #15 (L4):
  - L3: messages to a node still logging in were dropped (the first throttle on a new locomotive
    hung);
  - L4: a train echoed a throttle's own commands back to it.

The plan as written before the build follows.

- **What.** Consume the OpenLCB well-known DCC accessory event spaces and send the matching DCC
  accessory packets on the main track. JMRI turnouts, Logix, or any LCC node (a TCS panel button,
  say) can then throw DCC-decoded turnouts and signals through this station. The event spaces are
  already in `openlcb_defines.h`:
  - `01.01.02.00.00.FF.xx.xx`: basic accessory, activate;
  - `…FE.xx.xx`: basic accessory, deactivate;
  - `01.01.02.00.01.xx.xx.xx`: extended accessory (signal aspect).
- **Encoding**, from OpenMRN's reference `DccAccyConsumer.hxx`:
  - **Basic accessory.** Take `event − base`. Its low bit is the output (1 = normal/closed,
    0 = reversed/thrown), and `>> 1` is the 11-bit output address, 0–2047.
  - **Extended accessory.** `event & 0xFF` is the aspect; `(event >> 8) & 2047` is the address.
  - **Before coding:** check the user-facing address offset (JMRI "address 1" vs. wire address 0)
    against OpenMRN's `TractionDefs` / `DccAccyProducer` and one real decoder.
- **Packets.** OpenDccCLib already has `DccApplicationCommandStationPacket_load_accessory_basic` /
  `_extended` / `_nop`, with spec repeat defaults.
  - Build and queue on Core 1, the same way train commands are applied: a Core 0 → Core 1 queue
    like `callbacks_train.*`'s.
  - Decide from the bench whether an activate should be followed by a deactivate after a pulse
    time, as JMRI's own DCC turnouts do. Make the pulse time a CDI setting.
- **CDI (new segment "DCC Gateway"):**
  - gateway on/off;
  - pulse/deactivate time;
  - optionally, echo the commanded state as turnout feedback events (`…FD`/`…FC`), so JMRI's
    "monitoring" feedback works without real feedback hardware.
  - `EEPROM_VERSION` bump, and `tools/check_cdi.py --fix-array`.
- **Consumer ranges.** Register two 2^16 consumer ranges (FF and FE) plus the extended space.
  - Our vendored `OpenLcbUtilities_generate_event_range_id()` announces the FF range wrong: bit 16
    of `…FF0000` is 1, so the mask fill runs on and the FF range is announced as 2^17, which also
    covers FE. Harmless: it is a superset, and receivers tolerate it.
  - The fix is our OpenLcbCLib PR #12. Re-vendor after it merges.
  - Also check that the vendored range check (off-by-one, fixed upstream) doesn't accept one event
    past the FE range.
- **Bench:**
  - A JMRI turnout set to those event IDs throws a real DCC accessory decoder, both directions.
  - An extended-accessory aspect reaches a signal decoder.
  - A burst of events (a JMRI route) all arrive.
  - Nothing is sent while the main track is off; decide whether commands are queued or dropped then.

### Phase 11 — Track current and voltage in JMRI's meter window — DONE

**11b, a measured voltage — hardware drawn on alt v2 2026-09-30; firmware written 2026-09-30, not
bench-tested (the board is not built).** Balazs Racz (TCS) asked for track or input voltage on the
display.

**Firmware as written** (`CS_HAS_VM_SENSE`, set only by `CS_TRACK_HW_ALT_V2` in
`CommandStationTrackHw.h`):
- **The 58 µs tick** (`RP2350DccDriver_svc_current_sense_read()`, in RAM): when `SVC_nSLEEP`'s
  output latch is low, the GP28 reading goes into new `vm_*` window counters instead of the service
  statistics. The ACK baseline is held at 0 mA meanwhile, which is what a sleeping driver reads on
  the other boards. The latch is read as a register (`sio_hw->gpio_out`), with no call.
- **`RP2350DccDriver_svc_track_power_set()`** clears `_svc_powered` *before* dropping
  `SVC_nSLEEP`, and sets it *after* raising it. So service statistics are never taken while
  GP28 is on the divider.
- **`callbacks_protect`:**
  - It averages VM per one-second period and holds the last value while the programming track is
    powered.
  - `CallbacksProtect_voltages_mv()` gives the supply and the track estimate (VM − I × 15 mΩ −
    0.45 V; 0 while the main track is off), for any core.
  - `mcur` prints a supply / track line, and the live line shows both.
- **`callbacks_meters`:**
  - "Track Voltage" is the estimate, and a third block, "Supply Voltage", is added.
  - The CDI Supply Voltage is used only until the first reading.
  - `meters` says which source is in use.
- **Status page:** the Track Current row adds the track voltage (or "V supply" while the main
  track is off). The WiFi build's rows are all in use, so it has no row of its own.
- **Other boards:** `CS_HAS_VM_SENSE` is 0 on them, and no behaviour changes except the reordered
  power-off, which is harmless there.

**Hardware (alt v2).** No pin is free on IO2/IO3, so GP28 is shared:
- U120, a TS5A63157 analog switch driven by `SVC_nSLEEP`, connects GP28 to `SVC_CS` while the
  programming track is powered.
- Otherwise it connects GP28 to `VM_SENSE`, which is VM × 9.1/109.1 (R120 100 k, R121 9.1 k,
  C120 100 nF). Full scale is 39.6 V.
- See `KiCad/RPiPico_CS_alt_v2/README.md`.
- The dedicated command station board gets an **INA226 on I2C** instead: supply voltage and total
  current, no shared pin.

**Today's firmware is safe on that hardware, checked 2026-09-30:**
- `_evaluate_service()` ignores the service channel while `svc_track_powered()` is false, and
  resets its timer then.
- VM_SENSE read as service current is 114 mA at 15 V and 206 mA at 27 V, below `SVC_TRIP_MA`
  (~211 mA).
- A window that straddles power-on adds one window at most, far short of the 150 ms trip time.
- The only visible effect is `mcur`'s service maximum picking up that number.

**Firmware to write, `CS_TRACK_HW_ALT_V2` only (a `CS_HAS_VM_SENSE` flag in
`CommandStationTrackHw.h`):**
1. **Read VM.** While `svc_track_powered()` is false, the Core 1 window's service samples are
   VM: `VM_mV = raw × ADC_REF_MV / 4095 × 109.1 / 9.1`.
   - Average them per window; Core 0 reads the result, like the main current.
   - Hold the last value while the programming track is on.
   - Drop the first window after any service-power change.
2. **Keep VM out of the service-current statistics** (the `_disp_svc_*` / `_max_svc_ma`
   accumulators) while the programming track is off.
3. **Estimate track voltage** = VM − I_main × R_bridge − V_Schottky.
   - R_bridge is about 5 mΩ (2 × 2.5 mΩ FETs); V_Schottky is about 0.45 V at load (D5/D6
     SS10P4). Both are per-variant constants.
   - Track voltage is 0 while the main track is off.
4. **Use it everywhere:**
   - `callbacks_meters`: the measured track voltage replaces the CDI Supply Voltage, which stays
     as the fallback for boards without sensing.
   - The Status page: a voltage line; VM sagging during a short helps diagnosis.
   - `mcur` and `meters`: show both values.
5. **Bench:**
   - VM against a meter at 12, 15 and 24 V (within 1 %, after trimming the divider constant if
     needed).
   - Programming ACKs still read, with the switch now in the path.
   - VM holds during programming and resumes afterwards.

**Added 2026-09-27 (the user): unchanged readings are not re-sent. Built and bench-passed 2026-09-27.**
The report interval stays; at each interval the report is skipped when the current has moved no
more than the Current Sensitivity (default 10 mA) and the voltage no more than the Voltage
Sensitivity (default 0.1 V) from the last report sent, unless that report is over a minute old
(so a JMRI started later still finds the meters). The first report after boot, and after the
reports are switched back on, always goes. Settings: a new CDI segment "Track Meter Sensitivity",
appended at origin 314 (Track Meters cannot grow: DCC Gateway follows it); no byte moved, no
`EEPROM_VERSION` bump. Both minimums are 1, so whatever the chip held there (0xFF, or 0) repairs to
the defaults on the first boot. Console `meters` shows the sensitivities and a skipped count.
Bench checks:
1. first boot after the update: `meters` shows 10 mA / 0.1 V (defaults written);
2. idle track: reports go out about once a minute (`meters`: the skipped count climbs);
3. a moving locomotive, or a current change over 10 mA: reported at the next interval;
4. track power off and on: the voltage change is reported at the next interval;
5. JMRI's meter window follows; changing a sensitivity in JMRI takes effect at once.

**Built 2026-09-24; bench, the user, 2026-09-24: all seven checks pass.** The checks:
1. boot writes the meter defaults once, with no assert;
2. `meters` counts reports;
3. `meters trace on` shows the frames `0F16`, `0F15` ×5, `0F14`;
4. JMRI's meter window creates both meters by itself: current follows a loco, voltage follows the
   power button;
5. CDI edits of supply voltage and interval take effect;
6. Reports Off stops them;
7. throttle, programming track and power button unaffected.

What was built:
- **L2, a local library change** (`upstream_fixes/README_openlcb.md`):
  - FIRST/MIDDLE/LAST transmit framing in `can_tx_message_handler.c`;
  - a new `OpenLcbApplication_send_event_pc_report_with_payload()`.
- **`src/application_callbacks/callbacks_meters.*`:** one 52-byte report, 7 CAN frames, every
  interval. The format was checked against a Python model of JMRI's parser before the bench.
- **The CDI segment "Track Meters"** (origin 136, in reserved space, so no `EEPROM_VERSION` bump):
  Reports (0 = on, the default), Supply Voltage (0.1 V, 10–300, default 150), Report Interval
  (1–60 s, default 1).
- **Console:** `meters`, `meters trace on|off`. The report frames are kept out of the Tx trace
  unless traced.

The research and design as planned follow.

- **How JMRI does it**, from `jmri.jar` / `openlcb.jar` 5.17.1:
  - `jmri.jmrix.openlcb.OlcbMeterManager` listens for **Producer/Consumer Event Reports with
    payload** in the OpenLCB **Location Services** format (`org.openlcb.implementations.
    LocationServiceUtils`, a draft standard).
  - It creates a voltage or current meter for each "analog block" and shows it in JMRI's meter
    window. Nothing is configured in JMRI.
- **Wire format** (read from the parser's bytecode):
  - **Event ID:** `01.02` + the reporting node's 6-byte node ID, i.e. the command station's own.
  - **Payload:**

    | Bytes | Content |
    |---|---|
    | 0–1 | flags, 0 |
    | 2–7 | the node ID of the thing measured: again the command station |
    | 8 onward | blocks |

  - **A block:** `[len][type][content]`, where `len` counts everything after itself.
  - **Analog block:** type `11`, then a float16 value (2 bytes, the same encoding as Traction
    speed; `OpenLcbFloat16_from_float()` is already in the library), then a unit byte
    (1 = volts, 2 = amperes), then UTF-8 text naming the meter.
  - JMRI names the meter from the measured node's SNIP user name plus that text. Two blocks in one
    report give two meters.
- **Voltage.** No sensing hardware, as agreed: a static CDI value (the booster supply, e.g.
  "15.0 V") while the main track is on, 0 V while it is off.
- **Current.** The main track's one-second average, which `CallbacksProtect_main_current_ma()`
  already computes (and the status display shows). Report once per window, or only on change.
  Consider a programming-track current block too.
- **The blocker: the vendored OpenLcbCLib cannot transmit an event with a payload over CAN.**
  - Receive works (`can_rx_statemachine.c` handles CAN MTIs `0x0F16`/`0x0F15`/`0x0F14`
    first/middle/last).
  - Transmit doesn't: `CanTxMessageHandler_unaddressed_msg_frame()` does `assert(false)` for any
    global message over 8 bytes, and the event ID alone is 8.
  - Upstream `master` is the same, as of 2026-09-24.
  - Plan: add first/middle/last framing there as a local library feature (**L2**, same treatment as
    L1: ledger entry, `[local L2]` markers, proposal and PR to Jim).
  - Size: a report with two short-named blocks is ~30–40 bytes, about 5 CAN frames, once a second.
- **Side finding for `LCC_RPiPico_Booster`:** its Telemetry Warning/Normal events carry a word
  payload through `OpenLcbMainStatemachine_send_with_sibling_dispatch()` (the Node Standard,
  Rev 19). That is exactly this path, so they either assert or are dropped and never reach the
  bus. Worth a CAN trace there.
- **CDI:** report on/off, supply voltage, report interval.
- **Bench:**
  - JMRI's meter window shows "… Current" and "… Voltage" for the station.
  - Current tracks a loco's speed, as the display's current row does.
  - Voltage drops to 0 on JMRI's power off.
  - Check the frames against JMRI's CAN monitor.

### Phase 12 — Screen navigation and the throttle screen

- **Navigation first. BUILT and bench-passed 2026-09-26 (the user: "pages work on the bench").**
  - A page bar along the bottom (64 px): Status / Throttle / Program. Tapping a tab shows that
    page; the one showing is highlighted.
  - `src/StatusDisplay.cpp` is now the shell: display and touch setup, touch polling, the page
    bar, and running the page that is showing. Each page is a `ui_page_t` (`enter`, `run`,
    `touch`) in `src/display/`: `page_status.cpp` (the Phase 7 screen, moved unchanged),
    `page_throttle.cpp` and `page_program.cpp` (placeholders for now).
  - The shell reports one touch-down edge per tap. The Status page's power button keeps its
    own 500 ms debounce; a repeated tap on a tab is harmless.
  - **Bench checks (passed):** the Status page looks and works as before (power button included), the tabs
    switch pages, and the Status page's values are current again after coming back to it.
    Also: a programming-track read from JMRI while another page is showing.
- The original plan: a page bar: Status / Throttle / Program, plus Console once Phase 14's USB
  hub exists (see there).
  - Everything stays on Core 0, with dirty-flag redraws.
  - Keep `callbacks_cv_activity.*`'s rule: no display bus traffic while a programming-track
    operation measures an ACK, or for 250 ms after.
  - The page bar is where 1024×600 gets split up. The Status page stays as it is.
- **Throttle screen: BUILT and bench-passed 2026-09-26** (third run, with L5 and L6).
  - **Layout** (the user's choice): the selected loco, [Select], [Release] and the throttle's status
    across the top; a vertical speed slider (0-126) on the left with the speed below it; Forward,
    Reverse, Stop and E-STOP next to it; the function grid on the right, F0-F12 then F13-F28.
    [Select] opens a keypad (address, short/long; over 127 is always long) with the 8 remembered
    locomotives as quick picks. `src/display/page_throttle.cpp`.
  - **Control layer:** `callbacks_throttle.*` (Core 0). The command station node sends Traction
    commands (assign, release, set speed, set function, E-stop) to the local train node through
    sibling dispatch; anything the library cannot take yet is retried the next pass. What the
    screen shows (speed, direction, E-stop, functions, the train's controller) is read straight
    from the train node's state, so JMRI's changes show too.
  - **Found on the way:**
    - sibling dispatch could lose a command sent while the previous one was still being delivered
      (OpenLcbCLib "Observed, not fixed" 4): fixed locally as **L5**;
    - a train accepts Set Speed and Set Function from any node, so Share needs nothing special;
    - the library's train side does not send Controller Changed Notify to a displaced controller:
      when the screen takes a loco JMRI is not told, and the screen notices being displaced by
      reading the train's controller (it then offers Take back / Share / Release);
    - our train nodes have no heartbeat, so the screen does not need to answer one.
  - Functions are toggles (no momentary horn) for now.
  - **First bench run (the user, 2026-09-26):** Share and all the driving worked, but selecting a
    loco JMRI had released or closed still said "another throttle controls it". The screen decided
    that once, on select, and never looked again. Fixed: while another throttle has the loco
    (conflict, displaced or sharing) the screen watches the train's controller and assigns itself
    as soon as it is free. The console now prints the holder's node ID on a conflict.
    - JMRI's side, read from its 5.17.1 jars: closing or releasing a throttle calls
      `OlcbThrottle.throttleDispose()` -> `TractionThrottle.release()`, which sends a listener
      detach and Release Controller -- but only once nothing else in JMRI still uses that
      throttle, and only if it believes it is assigned. If the conflict persists after this fix,
      the console line shows who still holds the loco.
  - **JMRI roster on the screen: not now (the user, 2026-09-26).** JMRI does not serve its roster
    over LCC (nothing in `jmri.jar` or `openlcb.jar`). The proper solution is for JMRI to serve it
    and the station to keep it in RAM, volatile, since freshness matters; the user is raising it
    with a JMRI contact. No CDI roster table or import script.
  - **Second bench run (the user, 2026-09-26):** still "another throttle controls it", even after
    restarting JMRI without opening a throttle; after JMRI released, the screen's own assign
    "did not take effect" and the next select showed an unknown controller. Cause, in the
    library: `send_assign_controller()` and `send_release_controller()` put the Node ID at payload
    byte 2 instead of 3 (no flags byte), so the train stored a shifted, made-up controller ID and
    never matched a release. Fixed locally as **L6** (`upstream_fixes/README_openlcb.md`). The
    bogus controller lives only in RAM, so the reflash clears it. The failure message now says
    whether no node could be made or the assign was refused.
  - **Third bench run (the user, 2026-09-26): the throttle works.** One behavior left, not ours:
    when the screen takes a loco from JMRI, JMRI's throttle does not react and acts as if it still
    had control, effectively sharing. JMRI 5.17.1's `TractionThrottle.handleTractionControlRequest`
    acts only on speed, function and E-stop from the train (the listener copies, which is how its
    slider follows the screen) and only logs anything else, so even a Controller Changed Notify
    would not change that. The library's train side does not send that notify either (TrainControlS
    says the old controller is told); worth an issue to Jim, not a local change, since JMRI would
    ignore it. **Raised as OpenLcbCLib issue #21 (2026-09-26).**
  - **Fourth bench run (the user, 2026-09-26): the throttle froze.** Tapping the slider sent speed
    64; after that no control did anything, a release and re-acquire came back frozen, and only
    switching track power off on the Status page stopped the motor. The whole LCC stack had
    stopped, not the screen: a library bug in sibling dispatch (**L7**,
    `upstream_fixes/README_openlcb.md`). The train forwards each command to its listeners (JMRI
    attaches as one when it opens a throttle) with an enumeration; the sibling loop had already
    moved to the next node, whose re-enumerate pass never finished. Fixed locally; the dispatch
    now stays on a node until its enumeration ends. **Bench-passed** (the user, 2026-09-26).
  - **Track power button on the throttle page** (the user's request, 2026-09-26, bench-passed
    2026-09-26): top right corner, the power symbol in white on a green (on) or red (off)
    circle, drawn with the library's anti-aliased circle/arc/line. A tap does what the Status
    page's button does (`CallbacksPower_touch_toggle()`, 500 ms debounce). The header's status
    texts got shorter to make room ("Held by another", "Taken by another").
  - **Momentary functions (the user's request, 2026-09-26, bench-passed):** a new CDI
    segment "Throttle Screen" (origin 152, in reserved space, no byte moved, no `EEPROM_VERSION`
    bump) with one setting per function, F0-F28: Latching or Momentary. Default: F1 (bell) and F2
    (horn) momentary. A momentary button is on only while held and shows a small "hold"; the
    page reads the setting on every tap, so a change in JMRI's Configure dialog takes effect at
    once. An image from before the segment reads 0, which is neither value: repaired to the
    defaults at boot. The shell gained a `release()` hook and counts a finger as lifted only
    after two polls without a touch (100 ms), so a flicker in the sensor does not end a hold.
    The CDI grew to about 16 KB, so JMRI takes a little longer to load it.
  - **Bench:** select by keypad and by quick pick; a new address (node created and logged in
    first); speed, direction, Stop, E-STOP, functions on both pages; JMRI's throttle for the same
    loco follows the screen and the screen follows JMRI; JMRI already holding the loco: Take
    control, Share, Cancel; JMRI taking it from the screen: Take back; Release; the Status page
    and a programming-track read unaffected.
- The original plan, **throttle screen, like JMRI's throttle:**
  - loco address entry (keypad, short/long);
  - quick picks from the remembered-locomotives list in config memory;
  - a speed slider with a numeric readout;
  - direction, stop, and emergency stop;
  - a function grid (F0–F12 on the first page, more on a second);
  - a release button.
- **How it drives the loco: through LCC, not straight into OpenDccCLib.** The same principle the
  display's power button follows.
  - The station's own node acts as a Traction controller for the local train node, using sibling
    dispatch.
  - JMRI then sees a real controller, and the throttle screen follows JMRI's changes by reading
    the train node's state on each redraw.
  - The library already has the throttle-side hooks (`on_train_controller_assign_reply`,
    `_query_reply`, `_changed_request`).
- **A loco another throttle already controls — the user's decision (2026-09-24): give the screen
  user the choice.** On select, query the controller. If one is assigned, offer:
  - **Take control:** assign, and the old controller gets Controller Changed Notify, like JMRI's
    "steal".
  - **Share:** send speed and functions without taking the controller, so whoever moved last wins.
  - **Cancel.**

  How JMRI reacts to both has to be checked on the bench.
- **Input.** A capacitive touch slider is workable. A rotary encoder would be nicer, but only gp15
  is free. An I2C encoder on the touch bus (Wire) is an option later.
- **Bench:**
  - Drive a loco from the screen.
  - JMRI's throttle follows the screen, and the screen follows JMRI.
  - Take-control, share and cancel each behave as offered.
  - Emergency stop.
  - The screen keeps working while JMRI programs on the programming track.

### Phase 13 — CV programming screen, like JMRI's CVs tab

**BUILT and bench-passed 2026-09-26** (the user: "program page works on the bench"; `src/display/page_program.cpp`).
- **Two views, a toggle in the header (the user, 2026-09-26):**
  - **Prog track**, like the CVs tab of JMRI's programmer: CV, name, value, state (Unknown /
    Read / Edited / Stored / Failed) and Read / Write on every row, for CVs 1-8, 17, 18, 19, 29
    and one "other CV" row whose number is set by tapping it; Read all and Write changes on the
    right (Stop ends a batch after the CV in progress), and the last result. Direct mode.
  - **POM**, a single CV: loco (the throttle page's selected loco by default), CV, value, Read,
    Write, result.
  - Tapping a value opens an editor: keypad, the eight bits as toggles, and the hex value; for
    the loco, short/long.
- **Path:** `CallbacksDccCv_screen_start()` / `_screen_result()` (new): the same request slot,
  engine and one-at-a-time rule as JMRI's LCC requests; the result goes to the page instead of
  the library. While JMRI is programming, the page shows "Busy: JMRI is programming" and waits.
- **The display freeze:** the page draws "Reading CV n..." and only then starts the operation;
  the result shows when the display resumes. POM does not freeze.
- **Bench:** read and write single CVs, Read all, Write changes (edit two values first), the
  other-CV row, CV 29's bits in the editor; no loco on the programming track ("no locomotive",
  and a batch stops); POM read and write on a running loco, and with track power off; start
  a read from JMRI and tap Read on the screen at the same time; the Status page's Programming
  row shows the screen's results too.
- **Stop, 2026-12-18** (`int_v2_bringup.md` B5): Stop did not answer a tap during Read all, since the
  touch panel was not read during a CV either and so was read once per CV. The shell now reads it during
  a CV (no drawing) and hands a kept tap to the page when the display resumes (`_poll_touch_held()`).
  Bench-passed the same day: Stop answers a tap, and `read1x 1 20` stays 20/20 with a finger on the glass.

The plan as written before the build:

- **Mode:** programming track (service mode), or ops mode (POM over RailCom) for an address.
- **Entry:** a CV number keypad; a value entered in decimal or hex, or as bit checkboxes for
  bitfield CVs like CV 29 (as JMRI shows it).
- **Buttons:** Read, Write, and a "common CVs" list (1, 2, 3, 4, 5, 6, 17, 18, 19, 29) with Read
  All.
- **Path:** the same one JMRI uses, so the rules stay in one place.
  - Service mode goes through `callbacks_cv_activity.*`'s wrappers, which the display rule
    requires anyway. POM goes through `callbacks_dcc_cv.*`'s engine.
  - The library allows one operation at a time. While JMRI is programming, the screen shows
    "busy (JMRI)" instead of starting.
- **The display freezes during a programming-track read.** That is the existing noise fix, and it
  stays. Draw "Reading CV n…" *before* starting; the result appears when the hold-off ends. POM is
  not affected.
- **OpenDccCLib PR #12**, once merged and re-vendored, makes "no locomotive" a clean `NO_ACK` here
  too.
- **Bench:**
  - Read and write on the programming track, including CV 29's bits.
  - Read All.
  - Ops-mode read and write on a running loco.
  - A read with no loco shows "no locomotive".
  - Starting from the screen while JMRI is programming is refused cleanly.

### Phase 14 — LCC hub over USB and WiFi — DONE (2026-10-03)

**Done 2026-10-03: every check passed** -- USB; WiFi join, JMRI over TCP, USB and WiFi at once, a
firmware upload over WiFi (about 6 minutes, after the immediate-ACK fix), losing the access point
(a phone hotspot), and two WiFi clients. The fixes found on the way (the non-blocking join, the
immediate ACK, the WPA2/WPA3 join, CDI WiFi writes applied once they stop) are described below.

**USB: BUILT and bench-passed 2026-09-26** (the user: "usb hub works on the bench").

**WiFi: BUILT 2026-09-26; bench-passed 2026-09-27 after one fix** (the user: "WiFi hub test
passes on the bench"). The first run reset the station in a loop while "joining": see the join
below. The run was on the OpenLcbCLib #22 test image (the library swap for Jim's PR); the fix is in
`callbacks_hub.cpp` only and does not depend on the library.
- **One codebase, two builds (the user, 2026-09-26):** the Pico 2 W replaces the station's Pico 2,
  nothing else changes. The Arduino-Pico core cannot tell the two apart at run time on the RP2350
  (`rp2040.isPicoW()` works only on the RP2040), and a Pico 2 W build starts the WiFi chip before
  `setup()`, so the IDE's board setting decides: "Raspberry Pi Pico 2 W" (`rpipico2w`, same flash
  layout) compiles the WiFi code in (`PICO_CYW43_SUPPORTED`). **A Pico 2 W image must not be put on
  a plain Pico 2** (it would most likely hang at boot, before the watchdog; BOOTSEL recovers it).
  The pin map does not use GP23/24/25/29, which the WiFi chip takes.
- **Settings in the CDI (the user's decision):** a "WiFi" segment appended at origin 216 (98 bytes:
  on/off, network name, password; readable over LCC). No byte moved, no `EEPROM_VERSION` bump;
  bytes past the old image are validated at every boot (0xFF on a new chip: WiFi off, strings
  cleared). `CSCFG_SPACE_HIGHEST_ADDRESS` 255 -> 511. The plain Pico 2 build keeps the settings but
  has no WiFi (the boot print and the CDI description say so).
- **The hub became a set of links** (`callbacks_hub.*`): USB plus up to 3 TCP clients, each with its
  own ring (USB 16 KB, TCP 8 KB) and its own GridConnect parser -- the library's parser keeps its
  state in statics, so it can serve only one stream (its own header says so; not a defect:
  `upstream_fixes/README_openlcb.md`). A frame from a link goes onto the CAN bus, into the station's
  own nodes and to every OTHER link; bus frames and the station's own go to every link.
- **WiFi:** joins without blocking, retries every 10 s after a 30 s attempt or a lost connection,
  reconnects when the CDI's WiFi settings are written.
  - **The join (fixed 2026-09-27).** `WiFi.beginNoBlock()` blocks despite its name: in
    Arduino-Pico 6.1.1 both it and `WiFi.begin()` wait inside `CYW43::begin()` (CYW43shim.cpp)
    until the network accepts the join or 15 s pass, so the watchdog (3 s) reset the station at
    every attempt. The station now builds its own interface from the core's parts:
    `LwipIntfDev<HubCyw43>`, where `HubCyw43` is the core's `CYW43` with a `begin()` that starts
    the join (`cyw43_wifi_join()`) and returns. lwIP's DHCP takes over when the link comes up; the
    interface is set up once and kept, so leaving and joining again only talk to the chip. Nothing
    uses the core's `WiFi` object for the connection any more (`WiFiServer`/`WiFiClient` and mDNS
    are plain lwIP; mDNS reads `WiFi.localIP()` only for a legacy unicast query, which JMRI does
    not send). GridConnect server on TCP port 12021 (`setSync(false)`,
  no delay), mDNS `_openlcb-can._tcp` as `lcc-cs-<last 3 bytes of the node ID>.local`. The Status
  page shows the address and the number of clients.
- **Sizes:** the Pico 2 W build is 604 KB of flash and leaves 230 KB of RAM (the WiFi stack takes
  about 88 KB). The DCC interrupt path is still all in RAM in both builds.
- **Bench (Pico 2 W):** set the WiFi segment in JMRI (over USB or CAN), then JMRI "LCC via TCP
  (GridConnect)" to the station's address, port 12021: nodes, throttle, power, configuration, a CV
  read; USB and WiFi at once, and two WiFi clients seeing each other; pull the access point and
  plug it back; firmware upload over WiFi. **Regression (plain Pico 2 build):** the USB hub as
  before -- **passed** (the user, 2026-09-26).
  - **Passed 2026-09-27:** the join at boot; JMRI over TCP: throttle, a CV read, the power
    button, no frames dropped; on the same build, JMRI over the USB hub with Configure Nodes;
    USB and WiFi at once (the user, 2026-09-27).
  - **Passed 2026-10-03:** a firmware upload over WiFi (JMRI's Download Firmware over TCP, the W
    image from `master` `15efe40`, 660 KB) -- but it took nearly an hour, about 340 ms per 64-byte
    write. The station replies to each write at once (`Callbacks_write_firmware()`), so the time
    is in the round trips. Suspected: Nagle's algorithm on JMRI's side (Java's default) holding
    each datagram's later frames until the station's TCP ACK, which lwIP delays up to 250 ms for a
    lone small segment. Confirmed as the link (the user, 2026-10-03): the same upload over USB or a
    CAN adapter takes a little under 4 minutes, so WiFi is about 15 times slower.
    **Fixed 2026-10-03, bench-passed: the same upload over WiFi now takes a little over 6 minutes
    (was nearly an hour).** Whenever the hub has read from a WiFi client, it
    sends any ACK lwIP is holding back on a hub connection at once (`_ack_hub_connections_now()` in
    `callbacks_hub.cpp`: lwIP's active TCP connections on local port 12021, `tcp_ack_now()` +
    `tcp_output()`, under `LWIPMutex`). It reaches under the core's `WiFiClient`, like the WiFi
    join: check it after a core update.
  - **Core 6.3.1 checked 2026-10-28** (the user installed it after flashing the alt v2 image, so
    that image is 6.3.0). Against the 6.3.0...6.3.1 diff, all three reaches under the core hold:
    the join's `cyw43_*` calls (neither `CYW43shim` nor `lwIP_CYW43` changed); `LWIPMutex` (only
    `lwip_init()`'s order under FreeRTOS moved); and the ACK and priority walks (the generated
    lwIP wrap list, which replaced the copied one in `core_wrap.txt`, is the same 210 entries,
    `tcp_output` and `tcp_setprio` among them). `WiFiClient` lost `stopAll()` and its client list,
    which nothing here uses. SPI now masks a `usingInterrupt()` handler (ACAN2517's) before it sets
    the bus up again: a fix. Both boards compile under it (`--warnings all`: none from what 6.3.1
    changed; the core's only one is BearSSL's client hiding `WiFiClient::write(uint8_t)`); the
    linker map lists the same archives; no function in RAM calls into flash.
    `THIRD_PARTY_NOTICES.md` names 6.3.1.
  - **Core 6.3.2 checked 2026-11-02.** From the same source, the normal Pico 2 W image is 6.3.1's byte for
    byte, except the version in five assert paths and the identity marker's `built=` (726,716 bytes,
    compared with `objcopy`); the other three configurations are the same size. So the three reaches
    under the core hold, and so does the rule on polling `Serial` from Core 1. The 6.3.1...6.3.2 diff, for
    what touches this firmware, is whitespace and moved includes: its code changes are in audio, FreeRTOS-only
    locking, `PIOProgram` (not used here) and BearSSL's client, whose `write(uint8_t)` hiding was the
    core's one warning, gone now. The linker map lists the same archives, and the list of RAM-to-flash
    branches is the same. `THIRD_PARTY_NOTICES.md` names 6.3.2.
  - **Core 6.4.0 checked 2026-11-21** (installed 2026-11-17; the alt v2 bench board has run the CAN driver
    fix on it since 2026-11-18). From the same source (`5bfb988`), built on copies of the 6.3.2 and 6.4.0
    releases at paths of equal length, the normal Pico 2 W image changes only in the functions 6.4.0
    changed (735,248 bytes, 736 more; RAM 72 bytes more):
    - LittleFS takes a lock now (6.4.0's #3574): every `lfs_*` call goes through a wrapper holding a
      recursive mutex, which `main()` sets up before `setup()`. A 34-entry LittleFS wrap list joins the
      link. Uncontended here, since only Core 0 uses LittleFS.
    - `attachInterrupt()` goes through `attachInterruptParam()`, and the GPIO dispatcher is in RAM now.
      ACAN2517's CAN interrupt on Core 0 takes this path; nothing on Core 1 does.
    - `ethernet_arch_lwip_begin()`/`_end()`, which `LWIPMutex` calls on the Pico 2 W, lock the CYW43
      arch's async context directly instead of through `cyw43_arch_lwip_begin()`. It is the same context
      while the chip is up. The fix is for `cyw43_arch_deinit()`, which nothing here calls: the hub's
      `end()`s only leave the network or turn the access point off.
    - `WiFiClass` has a new member, for its new `powerOff()`/`powerOn()`, which nothing here calls.

    So the three reaches under the core hold. The join's `cyw43_*` calls: `CYW43shim`, `lwIP_CYW43` and the
    SDK's cyw43 driver are unchanged. `LWIPMutex`: as above. The ACK and priority walks, and `net_listen`'s
    abort of what is left on the port: `liblwip.a`, `lwipopts.h`, `WiFiClient`, `WiFiServer` and
    `ClientContext` are unchanged. The generated lwIP wrap list is the same 210 entries, with `tcp_output`,
    `tcp_setprio` and `tcp_abort` among them. The rule on polling `Serial` from Core 1 holds too: SerialUSB and
    TinyUSB are unchanged, and `ConsoleOut_usb_poll()` and `CallbacksHub_run()` are still called from
    `loop()`.

    Also unchanged: SPI, Wire, PicoOTA, the Pico SDK (with its hardware alarm, timer and PWM APIs),
    `libpico.a`, and `platform.txt`'s `FS_START`/`FS_END` (the file's only other change is the LittleFS
    wrap list). `boards.txt` only adds a board. 6.4.0's other changes are not used here: the LowPower
    library, `analogWriteRange()`, `Updater::_reset()` (the upgrade goes through PicoOTA), SerialUART's
    `end()`, `overflow()` and `getBreakReceived()` (the RailCom UART only calls `setPollingMode()`,
    `setRX()` and `begin()`), and IPv6 UDP.

    All five configurations build with `--warnings all`: Pico 2 W 734,880 bytes, plain Pico 2 377,300,
    both with `CS_COMPILE_DIAGNOSTICS` (744,688 and 386,764), and int_v1 735,432 (marker
    `board=cs-int-v1`). None warns from the core. The 39 warnings of the Pico 2 W and the plain Pico 2, all
    in this project's files, are the same as on 6.3.2. Both boards' linker maps list the same archives as
    on 6.3.2, with one new member, LittleFS's `wrap_lfs.cpp.o`. The list of RAM-to-flash branches is the same: 15 on the Pico 2 W (14 on the plain
    Pico 2), all in the core, the SDK and TinyUSB. The DCC interrupt's roots (the two alarm handlers, or the
    diagnostics stub, and the driver's RAM callbacks) are at the same `0x2000…` addresses, and nothing they
    reach calls into flash, in all five.

    **Found on the way, the toolchain's and not the core's:** the plain Pico 2 failed to link in one
    scratch build folder with `collect2.exe: fatal error: CreateProcess: No such file or directory`. Its ld
    command line came out exactly 32,767 characters, one more than Windows takes with the closing NUL.
    The toolchain gets longer lines through somehow, but not that exact length. 6.4.0's LittleFS wrap list
    made the line about 700 characters longer. The same objects linked from a folder one letter longer
    (32,905 characters), and with extra linker arguments at 32,770 to 32,867. The IDE's and arduino-cli's own build folder
    (`%LOCALAPPDATA%\arduino\sketches\<hash>`) is 35 characters shorter than that scratch folder, which
    makes the line about 4,800 characters shorter, well away from the limit. If that message ever appears,
    a build folder whose path has a different length works around it.

    WiFi itself has not been run through its checks on 6.4.0; int_v1's C4 runs it.
    `THIRD_PARTY_NOTICES.md` names 6.4.0 (the licenses are unchanged; LittleFS's new wrapper is LGPL-2.1
    like the rest of the core).
  - **Passed 2026-10-03:** losing the access point -- with a phone hotspot as the network, turned
    off and on several times; the station rejoined each time (the user).
  - **Found 2026-10-03, on the way to the hotspot:** (a) the hotspot refused the station at the
    handshake while it asked for WPA2 only; the join now tries WPA2/WPA3, then WPA2, and the console
    says why a join failed; (b) a WiFi name and password changed together in JMRI over WiFi stored
    only the name: the station reconnected on the name's write, dropping JMRI before the password
    came. CDI writes to the WiFi settings now take effect 3 s after the last one (the [WiFi] button
    still acts at once). Both bench-passed 2026-10-03.
  - **Passed 2026-10-03: two WiFi clients** -- JMRI on a Windows PC and on a Linux PC, both on the
    household network, connected at once; each sees the bus and the other's traffic (track power
    from either shows on the station and the other JMRI). One first showed "Unable to create
    connection "LCC" (M). The connection has timed out", and "2 clients" appeared only minutes
    later: a JMRI-side error -- that profile's new station address had not been saved (changed
    together with its protocol settings), so its first connects went to the wrong address (the
    user).
  - **Bench lesson (2026-09-27):** two nodes with the same node ID on the bus (the new board still
    on the default `05.01.01.01.94.01`, and another node with that ID) looked like a hub bug: JMRI
    showed two Verified replies and the other node's Protocol Support Reply (no CDI, so no
    Configure button). Provision each board's ID (`N` + 12 hex digits, then `Y`) before it joins
    the bus. And the Arduino IDE holding the COM port stops JMRI from opening the USB hub.
- **Console (step A).** Every console print in the project goes through `Console`
  (`src/console_out.*`) instead of `Serial` (1,254 call sites, the vendored libraries untouched;
  `Serial.begin()` stays). It keeps the last 1,000 lines of up to 128 characters in RAM and also writes
  to USB while USB is the console's. Each core builds its own line, so the two cores do not mix
  within a line. Output is held in RAM until the settings are loaded at boot, then replayed to
  USB if USB is the console's, so a JMRI hub port never sees the boot banner.
  - **The Console page** (the user's design, 2026-09-26): a fourth tab. The kept lines,
    surviving page changes; a scroll bar (drag the thumb,
    tap above/below to page), dragging the text scrolls too; it follows new output while at the
    bottom, [Newest] follows again. Redrawn at most every 150 ms.
  - Global libraries (TFT_eSPI_RA8876's init messages) still print to Serial directly, during
    setup() only.
  - **First bench run (the user, 2026-09-26): the station reset (watchdog, Core 0) while the
    Console page drew its first screenful.** It used font 1 at size 2 for fixed-width columns,
    which TFT_eSPI_RA8876 draws pixel by pixel: one screen took past 3 s. Now font 2 (16 px,
    proportional, 26 rows; a line too wide is cut at the scroll bar), and at most 4 rows are
    redrawn per loop pass (each row remembers which line it shows). Lines are kept up to 128
    characters (was 80), so the boot banner replayed to USB is no longer split at 80.
  - **Second bench run (the user, 2026-09-26):** the Console page passed (checks 1 and 2). The
    hub (check 3): a watchdog reset at boot, then JMRI got nothing. Found:
    - Arduino-Pico's USB serial writes only while the PC holds DTR (or with `ignoreFlowControl`);
      JMRI's GridConnect connection does not raise it, and the hub also skipped writing when
      `!Serial` (which is DTR). Every frame to JMRI was dropped. Now `ignoreFlowControl` while the
      hub is on, and only the room check.
    - The console's lock was set up by whichever core printed first; at boot both start at once.
      Now set up by `ConsoleOut`'s constructor, before main(). A possible cause of the reset, not
      a proven one: which core the watchdog blamed is to be read from the Console page.
  - **Third bench run (the user, 2026-09-26):** JMRI talks to the station, but functions work only
    sporadically, and the hub's "lost" count reached 300-600. The core's USB transmit buffer is
    256 bytes (`CFG_TUD_CDC_TX_BUFSIZE`), about 8 frames, and a burst of replies overflowed it. Now
    the hub queues text for USB in its own 16 KB ring (about 500 frames) and drains it as USB has
    room; a frame is lost only if JMRI stops reading until that fills.
    - Not a fault: after a station restart JMRI must be restarted too (the counts stayed at 0
      until it was). A restart makes the USB port disappear and come back, and JMRI's serial
      connection does not reopen by itself. Said in the CDI's LCC Hub description.
  - **Fourth bench run (the user, 2026-09-26):** JMRI's throttle stopped working while the Console
    page was showing, and worked on any other page. With the hub on every CAN frame is a console
    line (the Rx/Tx trace), and the page redrew up to 4 rows per pass for each: Core 0's loop
    slowed, and the CAN driver took only one frame per pass. Now the page draws rows only until
    3 ms have gone per pass (at least one), refreshes followed output at most every 300 ms and
    the counts every 500 ms, and shows how long a row takes; the CAN driver takes up to 4 frames
    per pass. **Bench-passed:** JMRI's throttle works on the Console page too. A row takes
    5356 us to draw in font 2 (measured), so the 3 ms budget draws one row per pass and a full
    screen of 26 rows about 140 ms spread over 26 passes.
- **The hub (step B, `callbacks_hub.*`).** The CDI's "LCC Hub" segment (origin 184, in reserved
  space, no `EEPROM_VERSION` bump): USB Port = Serial Console (default) or LCC Hub. The Console
  page's USB button switches it too (stored), which is also the way back when JMRI has the port.
  - Bus frames and the station's own transmitted frames go to USB as GridConnect (the library's
    own encoder), only whole and never waiting: dropped and counted when no program has the port
    open or USB is full.
  - JMRI's frames are parsed with the library's GridConnect parser, queued for the CAN controller
    (32; when full the hub stops reading USB, so USB holds JMRI back) and injected into the
    station's receive path (`CanRxStatemachine_incoming_can_driver_callback()`), flagged so they
    are not echoed back.
  - The Console page shows the hub's counts: out, in, lost.
- **Bench:** the Console page (scrolling, page changes, following); switch to the hub from the
  page; JMRI "CAN via GridConnect" on the station's serial port (any baud), with a second node on
  the CAN bus: JMRI sees the station and the other nodes, configures them, runs a throttle, reads
  a CV on the programming track, downloads firmware; back to the console from the page.

The plan as written before the build:

- **What.** Computers join the LCC bus through this station: JMRI with no separate USB-CAN adapter.
  - Frames go both ways between the CAN bus, the station's own nodes and every hub client, and
    between clients.
  - The format is GridConnect text (`:X19490AAAN;`), which the serial console already prints.
- **Both links, each enabled or disabled in the CDI (the user's decision, 2026-09-24):**
  - **USB.** To JMRI the station looks like an RR-CirKits LCC Buffer-USB: GridConnect over USB
    serial, opened with the same JMRI connection. It is also a node itself, so the hub has three
    jobs:
    - pass every CAN frame to USB;
    - send JMRI's frames onto CAN *and* deliver them to the station's own nodes (the command
      station and its train nodes), so JMRI can configure the station, run throttles and program;
    - send everything the station's nodes transmit to USB as well as onto CAN.

    JMRI then sees the station and every node on the CAN bus, as it does today through a separate
    adapter. Firmware upload from JMRI works over it too.
    - **The serial console while the USB hub is on — decided (the user, 2026-09-24):** the USB
      port carries only GridConnect.
      - Console output goes to a console page on the touch screen when that page is showing, and
        is otherwise dropped.
      - The console is a development and diagnostics tool, not needed in operation.
      - This adds a fourth page (Console) to Phase 12's navigation: a scrolling text view,
        output only.
      - With the hub off, the USB console works as it does today.
    - **Nothing else on the CAN bus — decided (the user, 2026-09-24): not supported.** Two nodes
      on the CAN bus are a known requirement.
      - JMRI connected by USB is not a CAN node and does not acknowledge CAN frames. So with the
        USB hub, a second physical node must be plugged into the command station's CAN bus.
        Document that; no code to work around it.
      - Still make sure an unacknowledged CAN bus can't hang the station. The CAN transmit queue
        may stall, but DCC and the watchdog must not be affected. Whatever JMRI sees in that
        state doesn't matter; it's an unsupported setup.
  - **WiFi.** JMRI connects with "LCC via TCP (GridConnect)", port 12021.
    - Advertise it with mDNS (`_openlcb-can._tcp`) so JMRI can find it.
    - Needs the Pico 2 W:
      - it fits the same socket;
      - its CYW43 wireless chip uses gp23/24/25/29, which the plain Pico 2 keeps internal and this
        board doesn't use;
      - one PIO state machine and some DMA. PIO is otherwise unused on this node (the DCC timer
        and the RailCom UART aren't PIO).
    - The FQBN changes to `rpipico2w`, and the WiFi stack runs on Core 0 only.
    - SSID and password are CDI strings. Security: passwords in config memory are readable over
      LCC; decide whether that's acceptable, or use provisioning over the serial console into the
      protected EEPROM region instead.
- **Load.** CAN at 125 kbit/s is at most ~1000 frames/s, about 30 KB/s as text, well within USB
  and WiFi. The risk is Core 0 time: CAN, LCC, the display, the hub and the WiFi stack all share it.
  - Measure the main-loop period with the hub busy.
  - The watchdog (3 s) is the backstop.
- **Bench:**
  - JMRI over USB only (with a second node on the CAN bus), then WiFi only, then both at once. Each
    sees every node on the bus, including the station itself, and can configure them.
  - The console page shows the console output while the USB hub is on.
  - Throttles work over each link.
  - Two WiFi clients see each other.
  - Traffic from CAN reaches both links.
  - Firmware upload over WiFi, a big stream of traffic.
  - Pulling WiFi, or JMRI disconnecting, doesn't disturb DCC or CAN.

### Phase 15 — JMRI roster and turnouts on the station, over WiFi — DONE (2026-09-27)

**Steps:** 15a the roster read into RAM, shown on the console -- **built and bench-passed
2026-09-27** (the user's log: `roster test` PASS on the W build; `roster reload` read JMRI's roster
from 192.168.10.178:12080, 2 locomotives, 5633 bytes in 473 ms, labels and momentary counts right;
the automatic read at connection was not seen, because `roster test` had already filled the table
before JMRI connected and the automatic read only runs while the table is empty); 15b the throttle screen picks from the roster, with JMRI's labels and momentary
flags -- **built and bench-passed 2026-09-27** (the user: a JMRI roster of 41 locomotives on the W, and check 6 on the plain Pico 2); 15c the Turnouts page -- **built and bench-passed 2026-09-27** (the user: the 64 LCC turnouts of
`CommonFiles/Layout24d.xml` loaded into JMRI, thrown from the page and from JMRI; then sorted and
4 to a row at the user's request).

**Settled 2026-09-27 (15a):**
- **The formats, from JMRI 5.17's own schemas** (`jmri.jar`, `jmri/server/json/roster/rosterEntry-server.json`,
  `.../turnout/turnout-server.json`): a roster entry has `name`, `address` (a string), `isLongAddress`,
  `road`, `number`, and `functionKeys`: `{name:"F2", label:"Horn" or null, lockable:false}` --
  lockable false is momentary. A turnout has `name` (system name), `userName`, `state` (2 closed,
  4 thrown, 8 inconsistent, 0 unknown). The user's WiFi profile roster already carries labels and
  lockable flags (Loco 100: F0 Light, F1 Bell latching, F2 Horn momentary).
- **Open point 1, the parser:** a small streaming JSON reader of our own (`src/jmri/jmri_json.*`),
  fed a byte at a time as the reply arrives, at most 512 bytes per loop pass; no library dependency.
  HTTP/1.0 so the reply is never chunked. Connecting waits at most 1 s (the core's `WiFiClient`
  connect blocks up to its timeout; refused is immediate).
- **Open point 2, following turnout state:** the library already hands the application every
  PC Event Report, registered or not (`on_pc_event_report`, `protocol_event_transport.c`), so LCC
  turnouts can be followed by listening, with no event registration. (JMRI's JSON over a WebSocket
  would also push state changes; not needed.)
- **Which JMRI:** the one connected to the WiFi hub (`CallbacksHub_wifi_client_address()`). Its web
  server must be running: JMRI's Preferences -> Start Up, "Start JMRI Web Server" (the user's
  LCC_CS_WiFi profile has port 12080 but no such startup action, 2026-09-27).
- **Code:** `src/jmri/jmri_roster.*` the RAM table (knows nothing about WiFi; also turns JMRI's JSON
  roster into entries, so any transport carrying that JSON can fill it), `src/jmri/jmri_link.*` the
  WiFi fetch (Pico 2 W build only; once per boot when a JMRI is connected, retried every 60 s).
  About 420 bytes per locomotive, at most 100, allocated as they arrive. Console: `roster`,
  `roster reload`, `roster test` (the parser's self test on a built-in sample; replaces the roster).
- **15c (built and bench-passed 2026-09-27):**
  - **JMRI's turnouts:** `GET /json/turnouts` right after the roster, same JMRI, same retries and
    reload (`jmri_link.cpp` now reads a list of documents). `src/jmri/jmri_turnouts.*` keeps only
    LCC turnouts: system name `M[n]T<thrown>;<closed>` with numeric events -- dotted bytes with or
    without leading zeros, or 16 hex digits. Which is which, from JMRI's own help
    (`help/en/html/hardware/openlcb/Names.shtml`): "A Turnout is defined by two Events: The one that
    it produces for THROWN and the one that it produces for CLOSED respectively". A turnout JMRI marks
    inverted has them swapped. Other systems' turnouts, and LCC turnouts written with named events
    (JMRI allows "EvtA;EvtB", resolved only in JMRI's event table), are counted and left out. At
    most 200, about 60 bytes each. The parser's value limit went 48 -> 64 (the system name is 49).
  - **The LCC side, `callbacks_turnouts.*`:** a tap sends the THROWN or CLOSED event as a PCER from
    the command station node, unregistered (open point 2); every PCER the station hears
    (`on_pc_event_report`, newly wired) updates the matching turnout, whoever sent it; only the
    command station node's copy counts, and a sent command sets the state itself (a node never hears
    its own report). Commands are queued by event ID (8 deep), so a reload cannot misdirect one.
  - **The Turnouts page** (a fifth tab, after Throttle): sorted by name (case-insensitive, numbers by
    value: "Turnout 9" before "Turnout 10"), 24 per page, 4 x 6 (the user, after the first bench run:
    sorted and denser), [< Prev] [Next >] in the title row; each button the name and state, green closed, brown thrown, grey unknown; a tap throws
    a closed turnout and closes any other. The Status page's Roster row now reads "N locos, M
    turnouts from <JMRI>".
  - **Console:** `turnouts`, `turnouts test` (a built-in sample: dotted, short-form inverted,
    16-hex, an internal and a named-event turnout left out).
  - **Bench checks:** (1) `turnouts test` PASS on either build; (2) in JMRI, add LCC turnouts to the
    Turnout Table (the user's LCC_CS_WiFi profile had none, 2026-09-27), then on the W the Roster row
    shows the count and the Turnouts page lists them with JMRI's states; (3) a tap throws/closes: the
    turnout (or JMRI's table, if nothing is wired) follows; (4) throw it from JMRI or a panel: the
    button follows; (5) an inverted turnout and a named-event one behave as described.
- **15b (built and bench-passed 2026-09-27):**
  - **Throttle page:** the selected locomotive is looked up in the roster by address and long/short
    on every pass (never kept: a reload frees the entries). If listed: the header shows its roster
    name with the address under it; each function button shows JMRI's label (font 4 if it fits,
    else font 2) with "F<n>" in the top-left corner; a function is momentary exactly when JMRI's
    roster says so, and "hold" moved to the top-right corner. Not listed: as before, the CDI's
    Throttle Screen setting decides momentary.
  - **Select view:** the right-hand panel has two tabs, Roster (N) -- a paged list, 5 per page,
    name left, address right, [< Prev] [Next >] -- and Remembered (the CDI quick picks). It opens
    on Roster when one is loaded. A roster read that finishes while the list shows redraws it.
  - **Status page (Pico 2 W build):** a Roster row under WiFi: "N locos from <JMRI's address>",
    "reading from JMRI...", "waiting for JMRI over WiFi", "no answer from JMRI, retrying", or
    "N locos, test sample". Tapping the row reads JMRI's roster again (the user's request).
  - **The 15a fix:** the automatic read now runs until JMRI's roster itself has been read; the
    self test's sample no longer stops it, and a `roster test` after a real read makes it read
    JMRI's again.
  - **Bench checks:** (1) boot the W with JMRI connected: the roster loads on its own and the
    Status page says so; (2) Select opens on the Roster tab, a tap on a name selects it; (3) its
    buttons show JMRI's labels, F2 "Horn" is momentary and F1 "Bell" latching as in JMRI (whatever
    the CDI says), and a locomotive not in the roster still follows the CDI; (4) change a label in
    JMRI, tap the Status page's Roster row: the button shows the new label; (5) more than 5
    locomotives page with Prev/Next; (6) on the plain Pico 2, `roster test` then Select shows the
    two sample locomotives.
- **15a bench checks:** `roster test` on either build prints PASS and two locomotives; on the W
  build with JMRI connected over WiFi and its web server running, the console reports the roster
  loaded and `roster` lists every JMRI locomotive with its label and momentary counts; with the web
  server stopped, one message a minute and nothing else; `roster reload` after a JMRI roster change.


**The direction (the user, 2026-09-26):** JMRI stays the home of the roster, the turnout table and
WiThrottle; nothing is kept twice. The station's WiFi (Phase 14, Pico 2 W build) is a link to JMRI:
GridConnect for control, plus reading JMRI's roster and turnout table so the station's own screens
can use them. **WiThrottle stays with JMRI:** phones connect to JMRI's WiThrottle server, whose LCC
traffic reaches the layout through the station's hub. A small WiThrottle server in the station for
layouts without JMRI (no roster, no turnouts) is a someday idea, not planned.

**Volatile, as recent as the last boot (the user's refinement):** the copy lives in RAM only, is
read from JMRI after each station boot, and is not stored in the EEPROM or flash. Without JMRI
after a boot there is simply no roster or turnout list; the throttle screen works by address as
today. (Flash would have been wrong anyway: writing it pauses Core 1, which runs DCC.)

**What it gives:**
- **Throttle screen:** pick a locomotive from the roster by name (alongside the keypad and the
  remembered list); its function buttons show JMRI's labels, and each function is latching or
  momentary as JMRI's roster says. The CDI's Throttle Screen momentary settings remain the fallback
  for a locomotive that is not in the roster.
- **Turnouts page (optional):** JMRI's turnout list by user name, with throw/close and the state.
  For LCC turnouts JMRI's system name holds the two event IDs (`MT<thrown>;<closed>`), so the
  station sends those events itself and follows them from anywhere (a panel, JMRI, a controller's
  feedback) to show the state. Turnouts that are not LCC ones are left out.

**How the station reads it:** JMRI's JSON interface on its web server (port 12080 by default), not
WiThrottle: the roster there has every function's label and whether it is lockable (latching) or
momentary; WiThrottle sends labels only when a locomotive is acquired and says nothing about
momentary. Endpoints to check against JMRI 5.17.1 before building: `/json/roster` (and a roster
entry's function keys), `/json/turnouts`.
- **Which JMRI:** the machine whose GridConnect client connects to the station over WiFi -- the
  station knows its address from that connection. A JMRI on USB only is not reachable this way;
  an optional JMRI address in the CDI could cover that (open).
- **When:** once per boot, when JMRI first answers; retried until it does. Open: whether a manual
  "Reload from JMRI" button is wanted as well.
- **Pico 2 W build only**, since the plain Pico 2 has no path to JMRI's web server. If JMRI one day
  serves the roster over LCC (the user's JMRI contact), the same RAM tables and screens would work on
  both builds: keep the tables and the screens independent of how the data arrives.

**Sizes:** the Pico 2 W build leaves about 230 KB of RAM. Roughly 300 bytes per locomotive (name,
address, 29 short labels, momentary flags) and 40 per turnout (user name and two event IDs): 100
locomotives and 200 turnouts are about 38 KB. The JSON is parsed as it streams in, not held whole.

**Open design points:**
1. The HTTP client and a streaming JSON parser (the core has `HTTPClient`; no JSON library is
   installed -- a small purpose-built parser, or a library dependency).
2. Following turnout state: the library's event lists are small and fixed per node
   (`USER_DEFINED_PRODUCER_COUNT` / `_CONSUMER_COUNT` 8, ranges 2) and allocated for every node,
   train nodes included; registering 2 x N turnout events that way costs a lot of RAM. Send the
   events without registering them as produced, and find how the application can see PCERs for
   events it has not registered as consumed (or read state changes from JMRI's JSON instead).
3. Where the loco picker and the Turnouts page sit in the page bar.

### Refinements, 2026-10-02 (the user's list) — DONE, bench-passed 2026-10-03

1. **Headless.** A station without its display runs as a bare node: LCC, JMRI, the CDI, the hub
   and the console all work. The display library (the user's fork `bocabob/TFT_eSPI_RA8876`) used
   to wait forever in `RA8876_Init.h` for a panel that never answers -- its PLL-lock loop retried
   with hardware resets indefinitely, and its SDRAM-ready loop had no exit. Both are now bounded
   by `RA8876_INIT_TIMEOUT_MS` (3 s, overridable), the rest of the sequence is skipped, and
   `tft.panelFound()` says so (a change in that repo, committed there with this one). `StatusDisplay_setup()` then leaves the
   display and the touch controller alone and `StatusDisplay_run()` does nothing.
   `STATUS_DISPLAY_ENABLED` still compiles it out. A bare node reaches JMRI over USB with the new
   console command `usb hub` (`usb console` back), since the Console page's button needs a display.
   `RA8876_RP2040` (the NATIVE-mode driver, compiled out here) was not changed.
2. **[Roster] button.** The Status page's Roster label is now a button (it was the whole row);
   it reads JMRI's roster and turnouts again. The status text lost its "(tap: ...)" hints.
3. **Boot with the main track off.** `_requested_on`/`_applied_on` start false, `setup1()` no
   longer powers the main track, and Core 0 sends Emergency Off once the node has logged in, so
   JMRI's power indicator shows OFF. JMRI's power button, the display's, or any node's Clear
   Emergency Off turns it on through the normal apply path (the one a watchdog-hold boot always
   used). The programming track is unchanged: powered idle, current-limited (the user's choice).
4. **The roster and turnouts load by themselves.** They loaded only once something connected over
   WiFi (LCC Pro, in the user's case): the station knew JMRI only as its WiFi hub's client. JMRI's
   web server announces itself by mDNS as `_http._tcp` with a `json` TXT key (jmri.jar,
   `jmri/web/server/WebServer`); the station keeps a standing LEAmDNS query for it (reinstalled
   whenever the hub restarts mDNS: `CallbacksHub_mdns_generation()`), uses the advertised address
   and port, prefers the one at the hub client's address if there are several, and falls back to
   the hub client on port 12080. A newly found JMRI is read at once, not at the next 60 s retry.
   Status texts: "waiting for WiFi", "looking for JMRI's web server".
5. **Fast clock** (`callbacks_clock.*`). The command station node is a Broadcast Time consumer of
   the default fast clock (`01.01.00.00.01.00`, JMRI's LCC clock generator), sends one Query after
   login, and once a generator has reported the Status page shows the time as a button in its top
   right corner (green running, maroon stopped) with the rate beside it; a tap sends Stop or Start
   to the generator. `OPENLCB_COMPILE_BROADCAST_TIME` on; `USER_DEFINED_{PRODUCER,CONSUMER}_RANGE_COUNT`
   2 -> 4 (the clock's ranges join the DCC gateway's and RailCom presence's): about 3 KB more RAM.
   Console `clock`.

**Bench checks:** (1) boot with the display unplugged: about 3 s more at boot, "running headless",
then the node in JMRI and LCC Pro, the CDI readable, `usb hub` lets JMRI connect over USB; (2) with
the display: [Roster] reloads; (3) boot: the main track off, JMRI's power indicator OFF, the power
buttons turn it on; (4) with JMRI on USB or a CAN adapter (not WiFi) and its web server running,
the roster and turnouts load by themselves after boot, and the console says "found by mDNS"; (5)
with JMRI's fast clock generator running, the Status page shows the clock, a tap stops and starts
it, and JMRI's clock follows; (6) a watchdog reset still boots held off (`wdt hang0`).

**First bench run, 2026-10-03 (the user):** headless, boot-off and the rest passed, with three
follow-ups, built and bench-passed the same day:
- **[Roster] seemed to do nothing**, and the roster loaded only after a long while. A press while
  JMRI had not been found was dropped at once (a console line only), and the mDNS query went out
  once, when WiFi came up: LEAmDNS asks again only when an answer's TTL runs out, so a JMRI that
  was not answering then was found much later. Now a press shows "checking for JMRI..." at once
  (for at least 1.5 s), sends a fresh query and keeps looking for 10 s, then reads -- or says "no
  JMRI found (kept N locos, M turnouts)"; and while no JMRI is found the query is sent again every
  15 s. The Roster and WiFi rows redraw every 0.5 s (was 1 s).
- **No fast clock shown:** not a fault. JMRI's LCC connection has a Fast Clock setting (off,
  consumer, generator; jmri.jar `OlcbConfigurationManager`), and the user's LCC_CS_WiFi profile
  stores none, so JMRI generates no clock on LCC and the station has nothing to show. Set it to
  generator in JMRI (Preferences -> Connections -> LCC -> Additional Connection Settings).
- **[WiFi] button** (the user's request): the WiFi row's label is a button that switches WiFi on or
  off (`ConfigMemHelper_set_wifi_on()`: the CDI's WiFi setting, stored, applied at once), green
  while on, grey while off.
- **The fast clock moved** (the user, once JMRI's generator was enabled: "too verbose and not where
  I would like"): just the time button in the Status page's top right corner -- green running,
  maroon stopped -- with the rate ("x4") to its right; no label, no running/stopped or tap wording.

### Refinements, 2026-10-05 (the user's list) — DONE, bench-passed 2026-10-05

1. **RailCom on the Status page.**
   - **Orientation cannot be shown on this hardware.** The detector has one comparator per current
     polarity, but they are NANDed before the opto, so the firmware sees that a bit came, not which
     way the current flowed. To get it, bring one comparator's output (before the NAND) to a spare
     GPIO through its own opto, then read it during Channel 1 or 2. `_orientation_of_sighting()`
     in `callbacks_presence.cpp` is where it plugs in; the LCC events already carry the orientation
     field (now always "unknown"). A board change, so for the alt v2 design if wanted.
   - **No RailCom query exists to send.** Decoders answer by themselves in the cutout after every
     packet, so the station already hears every RailCom loco all the time. Several answering in the
     same cutout corrupt each other, which is the likely cause of "none detected" with more than one
     on the track. RCN-218 (DCC-A) adds a logon; OpenDccCLib does not have it and few decoders do.
   - **The [RailCom] button** (black and white, where the label was): sends an entry event again
     for every address present, so a JMRI started after the station learns them (before, JMRI only
     learned of a loco at its next change). It also prints the `presence` report on the console.
     The button shows inverted for a second after a tap.
   - **The row** shows, like a JMRI Reporter's current and last report: the addresses present now,
     newest first ("143 (L), 3 (S)"), then in small grey text when the newest entered, and the last
     one to leave if that was the last event. With none present: "none on track", then "last: 143
     (L), entered 3 min ago, left 15 s ago", or "nothing heard since boot". Kept by Core 1's tracker
     (`CallbacksPresence_present()`, `_last()`), so it is right without LCC too.
2. **Console page.** The [Newest]/[Following] button is gone: the scroll bar has a spot at each end,
   ▲ jumps to the oldest line kept, ▼ to the newest and follows (▼ is grey while following). The USB
   button moved to Settings; the header still says what USB carries and whether LCC traffic is
   shown. A gear in the top right corner opens Settings.
3. **Settings page** (`page_settings.cpp`), reached only from the gear; its cross, in the same place,
   or any tab closes it. The shell has pages opened from a button (`DisplayUi_open()`/`_close()`);
   the tab they came from stays highlighted.
   - Options (stored): USB port (console / JMRI hub), LCC traffic (the console's Rx/Tx trace shown
     / hidden), fast clock (12 / 24 hour), and RailCom live (`rcverbose`, not stored).
   - Console commands: Configuration (`cfg`), CV status (`cvstatus`), RailCom stats (`rcstats`),
     Detect decoder (`enter`, then `detect`), and on a Pico 2 W Roster (`roster`) and Turnouts
     (`turnouts`). A tap types the command into the console (`ConsoleOut_type()`, read by Core 1
     before USB input) and shows the Console page at its newest line.
   - Restart, each after a Yes/No dialog: Reboot (`reboot`), Config defaults (`cfgdefaults`),
     Factory reset (`factoryreset`).
4. **Locomotives page** (`page_locos.cpp`), from a locomotive icon left of the Throttle page's
   power button (the Select and Release buttons narrowed to 130 to make room). Eight train nodes to
   a page: address, roster name, Set Speed, which throttle holds it ("this display", none, or the
   throttle's node ID) and "kept" if it is on the remembered list. A tap on one selects it on the
   Throttle page. [Release all] and [Clear remembered] ask first, then type `trains release` /
   `trainsclear`.
   - **Release all** (the user's choice): every locomotive gets Set Speed 0 (direction kept) and a
     speed 0 packet, and leaves the refresh cycle (`TRAIN_DCC_STOP_AND_DROP`: Core 1 removes the
     address's slots, then sends the packet once); the display's throttle lets go of its own. The
     train nodes and the throttles holding them stay, so JMRI keeps working and its next command
     brings its locomotive back. JMRI's throttle window still shows the old speed until then.
5. **Configuration.** A new CDI segment, "Display and Console" (origin 317, appended, no
   EEPROM_VERSION bump): Clock Format (12 / 24 hour) and Console LCC Traffic (show / hide), both 0
   by default. `CallbacksCan_set_trace()` switches the Rx/Tx trace at run time.
   - `cfgdefaults` now resets the settings only: it keeps the node name and description, the
     remembered locomotives, WiFi and the USB port (the user's choice). The new `factoryreset`
     resets everything but the node ID and reboots; the new `reboot` writes a pending remembered
     list first. New `trains` lists the train nodes; `trains release` is release all.

**Bench checks:**
1. Status page: the RailCom row with one loco (address, "entered ... ago"), after it leaves ("none on
   track", "last: ..."), and with two. [RailCom] inverts for a second, the console shows "announced to
   LCC again" and the presence report, and a JMRI Reporter for the station that was empty fills.
2. Console page: ▲ jumps to the top, ▼ to the bottom and follows (▼ grey); dragging still scrolls.
3. Gear → Settings, cross → Console (a quick double tap does not bounce back). Each option switches
   and survives a reboot (USB, LCC traffic, clock); RailCom live switches the per-cutout lines.
4. Each console button shows its output on the Console page; Detect decoder with a loco on the
   programming track.
5. Reboot, Config defaults (the WiFi, the name and the remembered list stay) and Factory reset (all
   gone, reboots, the node ID stays): No leaves things alone.
6. Throttle → locomotive icon → Locomotives: the list matches `trains`; a tap drives that loco;
   Release all stops every loco, and a JMRI throttle that moves its slider takes its loco back;
   Clear remembered empties the list (`cfg`).
7. The CDI's "Display and Console" segment in JMRI: both settings read and write, and the display
   follows.

**Bench, 2026-10-05 (the user): works.** One follow-up: on a colored button the row of small text
(font 2) had a background of another color than the button's and was very hard to read; on black
buttons it looked right. The rule now (the user's): a button has one background, its own fill, and
its text is legible on it. `DisplayUi_button_text_color()` (`display_ui.h`) draws font 2 without its
background box, pixel by pixel, and on colored buttons the text is white. Font 4 keeps its box,
which comes out in the right color. Changed: the Settings page's buttons, the Throttle page's
function buttons (number, "hold", a JMRI label in font 2), the Turnouts page's cells
("closed"/"thrown") and the Throttle and Program pages' button helpers. The cause is likely in the
display library: font 2's fast path writes each pixel's color itself, while `fillRect()` and font
4 go through other code. **The follow-up bench-passed the same day.**

### Display library RPiPico-RA8876, 2026-10-08 — DONE, bench-passed 2026-10-08

The user's aim: smooth page changes, scrolling and value updates without the blink of a clear
followed by a redraw, using the RA8876's own hardware where it helps. TFT_eSPI_RA8876 sends every
pixel over SPI and uses none of it; RA8876_RP2040 uses it but lacks the TFT_eSPI API every page is
written in. So the user had one library made of both: `RPiPico-RA8876`
(`C:\GdriveBG\Arduino\libraries\RPiPico-RA8876`, `bocabob/RPiPico-RA8876`), the TFT_eSPI API with
hardware fills, display pages, block copies, scrolling, off-screen composition, picture-in-picture
and the controller's ROM fonts. It also fixes the font 2 background colour above: the library sent
that path's pixels with their bytes the wrong way round for the RA8876.

1. **Switch to the library (done, builds).** `StatusDisplay.cpp` and every page use
   `RPiPico_RA8876`; the pins and SPI port are its constructor arguments (BoardSettings.h's
   `DISPLAY_*`, `DISPLAY_SPI_PORT`), so the sketch no longer sets up SPI1 itself. The library prints
   to `Console`. `src/DisplayDriver.*` (Turntable's unused RA8876_RP2040 wrapper) and the display
   driver selector in `BoardSettings.h` are gone. No change on screen is intended.
   **Bench-passed 2026-10-08** (Pico 2 W; the library's own HardwareTest first: 40 checks passed, none failed).
2. **Page changes without clearing and filling in (done, builds).** The display's memory holds
   whole screens. `_show_page()` (StatusDisplay.cpp) draws the new page -- page bar, `enter()` and
   its first `run()` -- on the screen not shown, then shows it in one step, and drawing carries on
   there. The Console page still fills its rows over several passes (item 4 changes that).
   **Bench-passed 2026-10-08.**
3. **Value updates without the blink (every page but the Console, builds).** A redraw that
   clears an area and then draws on it now runs inside a `DisplayUi_Steady` (display_ui.h): the
   drawing goes to an off-screen copy of the area, which is copied onto the screen in one step.
   Everything drawn inside one must lie within its rectangle; nested ones do nothing. On the
   Throttle page the header row (power button and locomotive icon included), the slider and its
   readout, each button and the right-hand panel are steady, and leaving the select view redraws
   the main view in one step instead of blanking it first. Font 2 on buttons has its background
   box again (`DisplayUi_button_text_color()`): the new library draws it in the right color.
   The Program, Turnouts, Locomotives and Settings pages, the page bar, the dialog and the round
   icons are steady too; leaving the Program page's editor, or a dialog, redraws the page in one
   step. **Bench-passed 2026-10-08.**
4. **The Console page in the ROM font, scrolled in hardware (done, builds).** Rows are in the
   controller's 8 x 16 character ROM font (`ROM_FONT_16`): the controller draws each character
   from one SPI command, and a row is 120 characters (a longer line is cut). A row is written over
   with opaque text padded to its width, so it needs no clear first. When the view moves (new
   output while following, a drag, the scroll bar), the rows already on screen are moved with
   `scrollRect()` and only the rows uncovered are drawn. The first pass after `enter()` draws
   every row, so the page appears complete when it is shown. The draw budget per pass
   (`DRAW_BUDGET_US`) stays, for the CAN trace's sake. **Bench-passed 2026-10-08.**

On the bench (2026-10-08, Pico 2 W, the 10.1" ER-TFTM101-1) the user's verdict on the whole
switch was "works beautifully". Merged into master the same day.

### Phase 16 — Boosters on the display — DONE, bench-passed with the booster on the layout 2026-11-26 and 2026-11-28 (built 2026-11-13, planned 2026-10-10)

The user's plan (2026-10-10): the integrated board's KiCad work is done, based on the unbuilt alt v2
daughter card; it waits on building and testing alt v2. Then the Booster (`LCC_RPiPico_Booster`,
whose power stage the alt v2 outcome decides). The station is to show every booster's status and
control it. Nothing is built; the Booster firmware has to produce what is below, so the format is
settled first.

**The user's decisions (2026-10-10):**
1. Boosters follow the layout-wide Emergency Off / Clear Emergency Off (JMRI's power button): one
   button for the layout. Per-booster on/off stays possible.
2. A booster's trip affects only its own district by default; switching the whole layout off on a
   trip is a CDI option ("costs us nothing").
3. The station controls boosters too: on, off, and reset of a latched trip.
4. The station's own main track is listed as the first booster.
5. A missing booster is asked for its status a few times, a few minutes apart.

**Written down 2026-11-13: `LCC_RPiPico_Common`'s `BOOSTER_STATION_PROTOCOL.md`, format version 1** (the
status record's bytes, the reason codes, the `.B0.xx` events, a fixed 5 s keep-alive, the POM relay, the
meters). The booster's side of it is written (its Phase 7), and this station's side too (2026-11-13):
"Built" at the end of this phase. The two ran together on the layout on 2026-11-26, with the booster's
int_v1 (its `int_v1_bringup.md` C6).

**How the data travels** (a family format between two of the user's projects: write it down once in
`LCC_RPiPico_Common` when the Booster work starts, and have both repos follow it):
- **Current and voltage:** the Location Services track meter reports this station already sends
  (`callbacks_meters.*`, reused on the Booster). JMRI shows each booster's meters by itself. Their
  event ID is `01.02` + the reporting node's ID, so a report names its booster.
- **Everything else:** a booster status report, a PC Event Report with payload. The payload is a
  versioned record:
  - a magic value and the format version;
  - state, and why it is in that state;
  - the last trip: reason, current at the trip, seconds since; trips since boot;
  - uptime, seconds since last switched on, temperature;
  - flags: DCC input present, RailCom cutout seen, driver fault;
  - the first characters of the booster's CDI node name, so the station needs no SNIP lookups.
  It is sent at login, at every state change, and as a keep-alive every few seconds.
- **Fixed control events** in each booster's own event space, at offsets the format defines (for
  example `<booster node ID>.B0.xx`), so the station can address any booster from its node ID alone.
  They are separate from the Booster's CDI-configurable events (Overload Trip/Clear, Power On/Off,
  Warning/Normal), which stay for JMRI Logix users:
  - `.B0.00` the status report (produced);
  - `.B0.01` power on, `.B0.02` power off, `.B0.03` reset a latched trip (consumed);
  - `.B0.04` send your status now (consumed).
- **Receiving:** OpenLcbCLib's `on_pc_event_report_with_payload` is called for every event report
  with payload, consumed or not (`protocol_event_transport.c`), so the station need not claim it
  consumes other nodes' events. The turnouts already use the payload-less version the same way.

**Discovery:**
- A booster appears when its first status report arrives; nothing to configure.
- The station remembers the boosters it has seen: a CDI list, auto-filled like Active Locomotives,
  clearable there.
- **Missing:** a remembered booster with no report within about 30 s of boot. **Lost:** one that
  stops reporting (three keep-alives missed).
- **Asking (decision 5):** a missing or lost booster gets "send your status now" (`.B0.04`) at once,
  then again a few minutes later, and once more after that; then the station stops asking, and the
  booster stays listed as missing. A tap on it on the booster page asks again.
- If the library allows, the same request also sends an addressed Verify Node ID, so the page can
  tell "not on the bus" from "on the bus but not reporting".
- The station announces Emergency Off at login (since 2026-10-02). Boosters that follow it
  (decision 1) report at once, so after a station boot every booster is usually known within a
  second.

**Display:**
- **Status page:** a [Boosters] button where the row's label goes, as [Roster] and [WiFi] are,
  with a synopsis beside it: "3 boosters: 2 on, 1 tripped (Yard, short, 12 s ago)", "1 missing",
  "none found". A new row at y 485: the Pico 2 W build's rows already reach 435.
- **Booster page** (a page opened from that button, `DisplayUi_open()`): the station's own main
  track first, then each booster, showing:
  - state: on, off, or tripped (short, overcurrent, thermal, undervoltage, driver fault, no DCC
    input, retrying);
  - current (average and peak), voltage, temperature;
  - uptime, and time since last switched on;
  - trips since boot, and the last trip: when, why, the current;
  - DCC input, RailCom cutout seen, last heard.
  Each booster has [On], [Off] and [Reset] (decision 3), and a missing one an [Ask again].

**CDI:**
- **Station**, a new Boosters segment: monitoring on/off; the keep-alive timeout; the remembered
  booster list.
- **Booster:** report interval and sensitivity (as the station's meters have); follow the
  layout's Emergency Off (default yes); on a trip, this district only (default) or the whole
  layout (sends Emergency Off).

**The station's own trip (decided by the user, 2026-10-10).** Today a main-track trip here
announces Emergency Off (`callbacks_protect.*`, Phase 5). Once boosters follow Emergency Off
(decision 1), that would switch every district off on a short in this one, the opposite of decision
2's default. So the station's own trip follows the same rule as a booster's:
- the same CDI choice, in its Short Circuit Protection segment;
- default this district only.

By default, then, JMRI's power indicator no longer shows a short here as OFF; the booster page,
the Status page and the console do. This is built with the rest of Phase 16. Until boosters follow
Emergency Off, today's announcement switches nothing else off, so it stays as it is.

**Found 2026-11-02 (alt v2's J3 on the scope, the user saw the conflict): that rule alone does not keep
the other districts up.** With the main track off J3 holds DC, no edges, so a booster's edge watchdog
cuts it in 21-29 ms (`booster_node_design.md` §6), whatever LCC says. The hardware is fine: the repeater's
DRV8874 stays awake and follows MAIN_PHASE and MAIN_ENABLE whatever MAIN_nSLEEP does, on v1C, alt v2 and
int_v1. The firmware stopped it: `_apply_power()` (`callbacks_power.cpp`) called the library's `power_off()`,
which stops the bit encoder and the timer before it drops nSLEEP.

**Built the same day, ahead of the rest of this phase** (bench-passed: `alt_v2_bringup.md`, "The repeater (J3)";
the library unchanged). The stream starts in `setup1()` and runs for as long as the station runs, and the
main track's on and off switch only MAIN_nSLEEP. So J3 keeps DCC and its cutouts at boot, after a trip and
through an Emergency Off. A hung or rebooting station still leaves DC, which is what the watchdog is for.
A booster follows Emergency Off by LCC now, with no watchdog behind it there; that is what its "follow"
setting needs (the user, 2026-11-02). Things said to a train while the track is off go out on J3 at once
instead of waiting in the scheduler, so this district gets them from the refresh after power returns.

Still to do, with the rest of this phase (both done 2026-11-13, below):
- what is held back while `CallbacksPower_main_track_is_on()` is false has to be looked at: the accessory
  queue and POM, which the boosters' districts would still need;
- the trip's Emergency Off also puts every train node in emergency stop, which the rule above removes.

**Built (2026-11-13, compiled for the v3.0 board, int_v1, int_v2, the diagnostics build and a plain Pico 2;
run on int_v1 with the booster on 2026-11-26: the bench checks below).** Follows `LCC_RPiPico_Common`'s `BOOSTER_STATION_PROTOCOL.md`, version 1.
- [x] **Receiving** (`callbacks_boosters.*`, Core 0). The station node's copy of every report with payload:
  `<ID>.B0.00` records (magic and version checked) and `01.02.<ID>` meter reports from a booster it knows
  (Track Current, Track Voltage, Supply Voltage by name). `.on_pc_event_report_with_payload` now goes to
  a dispatcher in the `.ino` that calls the relay (4e) and this.
- [x] **Discovery.** Up to 8 boosters. Present: a record within 15 s; lost: then none for 15 s; missing: a
  remembered one not heard within 30 s of this station's login; waiting: inside those 30 s. Found, lost,
  missing and every change of state or reason are logged on the console.
- [x] **Asking** (decision 5): a lost or missing booster gets `.B0.04` at once, 3 minutes later and 3 more
  after that, then no more until [Ask again] or `booster N ask`. A record ends the round.
  - "If the library allows": the addressed Verify Node ID needs the booster's alias, which a PC Event
    Report does not give us, so each ask sends one global Verify Node ID (at most every 10 s), and
    `on_verified_node_id` (now wired) marks a booster that answers. The page says "on the bus, but not
    reporting", "checking the bus" or "not on the bus".
- [x] **Controls** (decision 3): `.B0.01` on, `.B0.02` off, `.B0.03` reset, `.B0.04` status, as PC Event
  Reports from the station node, queued (8) and retried while the library's pool is full.
- [x] **This station as the first booster** (decision 4): `CallbacksPower_district_on()` / `_off()` /
  `_reset()` act on this track alone and send nothing on LCC. On counts as a new request, so it lifts a short
  circuit or watchdog hold, as `.B0.01` clears a booster's trip. Reset lifts a short circuit hold only;
  the track comes back if it is requested on (and the layout with it, with a Clear Emergency Off, if that
  trip had switched the layout off). JMRI's power button, the Status page's and Clear Emergency Off stay the
  layout's.
- [x] **The station's own trip** (the rule above): the CDI's Trip Scope, default this district only. The trip
  then cuts the track and sends nothing; the whole layout sends Emergency Off as before, and a retry or
  [Reset] then sends Clear Emergency Off. Not in the Short Circuit Protection segment itself: it has no
  byte to spare (Throttle Screen follows it at 152), so Trip Scope is a 1-byte segment appended at 2761,
  shown right after Short Circuit Protection in the CDI. The emergency stop of every train node goes with
  the Emergency Off, so it no longer happens on a trip by default.
- [x] **Held back with the main track off:** the DCC gateway's queue and its refusals, the keypad, the
  Accessory Map's commands and refresh, and POM now ask `CallbacksPower_any_district_on()`: this main track
  or a reporting booster that says it is on. Meters, presence, protection and the pages keep asking about
  this main track.
- [x] **Display:** the Status page's last row, [Boosters] and its one-line synopsis (y 485 on a Pico 2 W
  build, 385 on a plain Pico 2 build), opens the Boosters page (`page_boosters.cpp`): this station first,
  then each booster, four to a page, with its state in color, two lines of detail and [On] [Off] [Reset],
  or [Ask again] for one not heard. A tap acts at once.
- [x] **CDI:** the Boosters segment (origin 2762, 249 bytes): Monitoring (On, the default / Off), and 8
  Remembered Boosters, each a node ID ("05.01.01.01.9F.60", 18 bytes) and a name (13 bytes), as text so a
  configuration tool shows them readably and a line can be cleared. The station fills a line at a new
  booster's first record and keeps its name current (written after a quiet second, as the locomotive
  list). A line cleared in the CDI, or `boosters forget`, forgets a booster; one still reporting comes back
  at its next record. `cfgdefaults` keeps the list. Appended, so no `EEPROM_VERSION` bump; the sanitizer
  empties a line whose node ID does not read as one.
  - The plan's "keep-alive timeout" is not a setting: the protocol fixes the keep-alive at 5 s, and lost
    at 15 s.
- [x] **Console:** `boosters`, `booster <n> on|off|reset|ask` (0: this station's main track), `boosters
  forget`. `cfg` shows the Trip Scope and the list.

**Bench checks.** The booster's `int_v1_bringup.md` C6 ran on the layout on 2026-11-26, mostly with the
console's `boosters` rather than this page. What it covered is noted under each check. The rest, the page's
own checks among them, passed 2026-11-28 (the user):
- [x] A booster appears on the Boosters page within a second of its login; the Status row counts it.
      - C6: listed in `boosters` after its login (its set-up's step 5), and present again after its VM off and
        on (step 9.3). The page, the second and the Status row were not recorded.
      **Passed 2026-11-28** (the user), on the page.
- [x] [On] [Off] [Reset] on its row act, and its row follows within a second; `booster 1 ...` the same.
      - C6: `booster 1 reset`, `off` and `on` acted (steps 5 and 8); the page's buttons were not recorded.
      **Passed 2026-11-28** (the user), on the page.
- [x] Unplug its LCC cable: lost after 15 s, asked at once ("not on the bus"); plugged back, present again.
      - C6 step 9.3, with the booster's VM off in place of the cable: lost, then present again. "Not on the
        bus" was not recorded.
      **Passed 2026-11-28** (the user), with the cable.
- [x] Reboot the station with the booster off the bus: missing after 30 s, asked three times, 3 minutes apart.
      **Passed 2026-11-28** (the user).
- [x] Its meters on the page match JMRI's meter window.
      - C6 step 9.4: JMRI's meter window and the station's `boosters` as expected; the page was not recorded.
      **Passed 2026-11-28** (the user), on the page.
- [x] A short here with Trip Scope this district only: this track cut, the booster runs on, JMRI's power
      indicator stays ON; [Reset] on this station's row brings it back. **Passed 2026-11-26** (C6 step 6).
- [x] The same short with Trip Scope set to the whole layout: the booster follows the Emergency Off; a retry
      brings both back. (C6 step 7 took the layout off from the booster's own trip, not from one here.)
      **Passed 2026-11-28** (`int_v1_bringup.md` C7 step 7), with one tap of [Layout Power] and with Retry.
- [x] With this main track off and the booster on: an accessory command and a POM read reach the booster's
      district (the POM reply through the relay, 4e).
      - C6 step 4 passed the relay itself: JMRI's ops-mode reads and writes, and `pomread`, of a loco in
        the booster's district were answered through it (`railcom_lcc_reporting.md`, "The POM relay").
        Not recorded with this track off, nor an accessory command.
      - **Passed 2026-11-28** (the user), both with this track off.
- [x] The Boosters CDI: the list fills itself; a cleared line of a booster that is gone stays empty.
      **Passed 2026-11-28** (the user).

### Layout Power on the Status page — DONE, bench-passed on int_v1 2026-11-28 (written 2026-11-25)

The user's request (2026-11-25): a [Layout Power] button on the Status page, right of Track Power, in step
with JMRI's power button both ways.

What was there: since Phase 16 the Boosters page's row for this station acted on this track alone
(`CallbacksPower_district_*()`), but the Status page's power button and the Throttle page's power circle
were still the layout's: `CallbacksPower_touch_toggle()` sent Emergency Off / Clear Emergency Off, and
showed this track. The two meanings are now split:
- [x] **[Track Power]** (left, as before): this district alone,
  nothing sent on LCC (`CallbacksPower_district_toggle()`: on when the track shows off, which lifts a
  short circuit or watchdog hold, off when it shows on). The line below says why the track is off: short
  circuit, watchdog reset, firmware upgrade, "the layout's Emergency Off", or "switched off for this
  district only" (`CallbacksPower_off_by_district()`; the console's `prot` says the same).
- [x] **[Layout Power]** (right, same row; label at x 550, button 784-1004, green ON / red OFF as Track
  Power): JMRI's power button exactly (`CallbacksPower_layout_toggle()`, was `_touch_toggle()`). It
  toggles by the layout's state, not this track's, so a trip here for this district alone leaves it ON.
  The line below, while off, says who switched the layout off: "Emergency Off from LCC" (JMRI, a
  booster), "switched off here", "off since start-up", "short circuit here", "watchdog reset here",
  "firmware upgrade".
- [x] **The layout's state** (`CallbacksPower_layout_is_on()`, Core 0): set with the four events'
  published status, so by every Emergency Off / Clear Emergency Off consumed and every one this station
  sends (login, watchdog hold, firmware upgrade, a trip with Trip Scope the whole layout, its retry or
  [Reset], the button). The same state answers an Identify Producer, so a booster asking at its login and
  a JMRI started later both see what the button shows.
- [x] **The Throttle page's power circle** is the layout's, as JMRI's throttle window's power button (the
  user, 2026-11-25): it shows `CallbacksPower_layout_is_on()` and calls `CallbacksPower_layout_toggle()`,
  so it always matches [Layout Power]. It showed this track and sent the layout's events before.
- [x] District On is refused during a firmware upgrade (it used to make Core 1 answer with an Emergency Off
  to the layout, meant for JMRI's button).
- [x] No new canvas call: nothing in `web/index.html`. Compiled: int_v1 (Pico 2 W) and the v3.0 Node board
  on a plain Pico 2.

**Bench checks**, all passed 2026-11-28 on int_v1 with the Booster on the layout. `int_v1_bringup.md` C7 has
the steps, the set-up and the console lines. Its one finding is after the list:
- [x] **Login:** after a normal boot both buttons red; Layout Power "off since start-up", Track Power "the
      layout's Emergency Off"; JMRI's power indicator OFF.
- [x] **JMRI and [Layout Power] change each other:** JMRI's button ON: Layout Power and Track Power turn
      green within a second. JMRI's OFF: both red, Layout Power "Emergency Off from LCC". [Layout Power]
      ON: JMRI's indicator ON, the track on; [Layout Power] OFF: JMRI's indicator OFF, "switched off here",
      a running locomotive stops (its train node's emergency stop). Restart JMRI with the layout on: its
      indicator comes up ON.
- [x] **[Track Power] sends nothing:** with the layout on, [Track Power] OFF: the track off, "switched off
      for this district only", JMRI's indicator stays ON and Layout Power green (the console with Debug
      Messages on shows no PCER sent). [Track Power] ON again. With the layout off, [Track Power] ON powers
      this track alone; Layout Power stays red.
- [x] **The Throttle page's power circle** follows [Layout Power], not [Track Power]: green and red with
      it through the steps above, and a tap does what [Layout Power] does (JMRI's indicator follows).
      With the layout on and [Track Power] off, the circle stays green.
- [x] **A booster following** ("Follow Layout Emergency Off" yes): JMRI's button and [Layout Power] switch
      it off and on (the Boosters page's row follows); [Track Power] does not touch it. Reboot the booster
      with the layout on: it asks and comes on. Its own trip with "On a Trip" the whole layout: Layout
      Power red, "Emergency Off from LCC", JMRI's indicator OFF, this track off; one tap of [Layout Power]
      brings all back and clears the booster's trip.
- [x] **A trip here, Trip Scope this district only:** Track Power red, "short circuit"; Layout Power and
      JMRI's indicator stay ON, the booster runs on. One tap of [Track Power] brings the track back.
- [x] **A trip here, Trip Scope the whole layout:** both red, Layout Power "short circuit here", JMRI's
      indicator OFF, the booster follows. One tap of [Layout Power] (or JMRI's button) brings all back; with
      Retry set, the retry brings all back by itself and Layout Power turns green.
- [x] **Watchdog reset** (`wdt hang1`): after the reboot Layout Power "watchdog reset here", Track Power
      "watchdog reset", JMRI's indicator OFF; one tap of [Layout Power] lifts it.
- [x] **A browser's Screen tab** (View and Touch): both buttons drawn in the same places; a tap on Layout
      Power from the browser switches JMRI's indicator.
- [x] **Found in C7 step 3: "stay stopped" did not stop.** A locomotive running when the layout went off
      resumed at its old speed when it came back on, with Behavior After Power Returns at its default.
      - The cause: since the 2026-09-25 re-vendor (`c4af137`), the library re-sends a train's Set Speed
        itself once the last emergency clears (`protocol_train_handler.c`, TrainControlS 6.2). The
        station's "stay stopped" did nothing in `CallbacksTrain_on_emergency_exited()`, so the re-send
        went through. The passes of 2026-09-20 and 2026-09-24 (step 5's check 4, and Phase 4's bench) were
        before the re-vendor.
      - **Fixed 2026-11-28** in `callbacks_train.cpp`. With "stay stopped" the callback makes the train's
        Set Speed 0, in its direction, so the library's re-send is a stop, and a throttle that asks reads
        0. With "resume" it lets the re-send through; until now it also sent the speed itself, a second
        time. The end of a point-to-point e-stop is left alone. Re-checked on the layout
        the same day (C7 step 3.5): passed.
- [x] Re-check on the fixed firmware: `int_v1_bringup.md` C7 step 3.5, passed 2026-11-28.

### RailCom Detector: the detector's event ID in the CDI — DONE, passed on the layout 2026-11-27; its 0A default 2026-11-28

**Why** (LCC_RPiPico_Booster's `int_v1_bringup.md` C7, 2026-11-27): JMRI's Reporter takes every event
under the detector's six bytes as a locomotive report (`OlcbReporter`, 5.17.4). On the boosters, whose
detector used the node ID, it read their status record (`.B0.00`, every 5 s) as locomotive 0, and the
station's controls to them too. OpenLCB's DCC Detector working note builds the events from "the 6 byte
unique ID of the detector", which need not be the node's; the TCS 8-block boards here give each Reporter
its own address in their CDI.

**Decided (the user, 2026-11-27):** the detector's event ID in the CDI, on the station and the boosters.
For now in the next free slot, its default set in sequence as the other event IDs are; at the CDI's
reorganization (Phase 18) the detector's is the first event ID assigned (`<node ID>.00.00`), so that it
is the same on every node. The station's default is that already: it assigns no other. (The default
revised 2026-11-28: the node ID with 0A for its first byte, below.)

**Written:**
- `CDI.xml`: segment "RailCom Detector" at 3011, after Boosters: one `eventid`, Detector Event ID. Its
  upper six bytes name the detector; the lower two are not used.
- `config_mem_layout.h` (`CSCFG_ADDR_DETECTOR`, 8 bytes; `CSCFG_LEN_USED` 3019), `config_mem_t.detector`,
  `tools/check_cdi.py`'s paths. Appended: no byte moved, no `EEPROM_VERSION` bump.
- `config_mem_helper.cpp`: the default is the node ID's `.00.00` (this node makes no other event IDs, so
  the first in sequence); the sanitizer gives a value that cannot be an ID (all 0xFF on a chip that never
  held it, or all zero) the default; `cfgdefaults` keeps it (layout data, as the booster list); a write
  says it takes effect at the next reboot. `ConfigMemHelper_detector_id()`.
- `callbacks_presence.cpp`: the producer ranges and every event under that ID, read at boot; the boot and
  `presence` print it, and warn while it is the node ID.
- The station's Reporter (`MR05.01.01.01.94.FC.00.00`) showed no false locomotive in C7: nothing else of
  the station's was seen in its range. The ID moves anyway, for the same rule on every node.

**The image:** `CS_detector_int_v1.bin`, 767700 bytes, CRC-32 `7a8cc7aa`; `CS_detector_int_v1.uf2` CRC-32
`9543b50c` (sw 20.1, built 2026-11-27 15:44:55). The int_v1, int_v2 and v3.0 bench builds compiled with no
warnings; `tools/check_cdi.py`: all checks passed.

**To run:**
- [x] Load through JMRI's Download Firmware. The boot: "Config: no Detector Event ID stored yet -- the
      default written (this node's ID, .00.00)", then "RailCom detector: events under 05.01.01.01.94.FC
      (this node's ID)" and the warning. The other settings as before.
- [x] In JMRI's CDI, RailCom Detector > Detector Event ID: an unused ID from the block, `.00.00` after it;
      Write, then reboot. The boot and `presence` show it, no warning.
- [x] A Reporter in JMRI under the new six bytes: a locomotive on the main track shows there; the old
      Reporter (`MR05.01.01.01.94.FC.00.00`) shows nothing new.
- [x] `cfgdefaults` keeps it; `factoryreset` puts the default back.

**2026-11-27, passed** (the user: "checks pass"), with the booster's image N (its `int_v1_bringup.md` C7). The
console's lines and the ID chosen were not reported.

**The default revised (the user, 2026-11-28):** not an ID from the user's block, and none of the node's own
event IDs. It is the node ID with 0A for its first byte, `.00.00` after it: `0A.01.01.01.94.FC.00.00` here.
- **Why 0A:** OpenLCB's range for IDs a layout allocates itself (Unique Identifiers Standard §5.12). Its
  technical note says no properly allocated node or product has IDs there. The other five bytes are the node
  ID's, so the detectors' IDs are as unique as the node IDs.
- **Not for a modular layout,** where others may allocate from 0A too: set one from the block there.
- **Turned down:** changing bytes 2-4 (another holder's range in `05.01`, or a reserved one), and the node ID
  plus one (it claims the next node ID, whose own events JMRI would then read as locomotives; and it wraps at
  `.FF`).
- **Written:** `ConfigMemHelper_detector_default_id()` (`config_mem_helper.cpp`), used by the default, the
  sanitizer and `callbacks_presence.cpp`'s fallback; the boot and `presence` say when the ID is that default;
  the CDI's description; `_cdi_data[]` regenerated. A value already stored stays as set: `cfgdefaults` keeps
  it, and `factoryreset` writes the new default.
- **The image:** `CS_detector0A_int_v1.bin`, 768084 bytes, CRC-32 `2df167a6`; `CS_detector0A_int_v1.uf2`
  CRC-32 `03193c85` (sw 20.1, built 2026-11-28 09:23:52), in the booster's image folder. The int_v1, int_v2
  and v3.0 bench builds compiled with no warnings; `tools/check_cdi.py`: all checks passed.
- [x] Load through JMRI. The boot: "RailCom detector: events under" the ID set on 2026-11-27, "(the CDI's
      Detector Event ID)"; the other settings as before.
- [x] In JMRI's CDI, RailCom Detector > Detector Event ID: `0A.01.01.01.94.FC.00.00`; Write, then reboot.
      The boot and `presence`: "events under 0A.01.01.01.94.FC (the CDI's Detector Event ID: its default, the
      node ID with 0A for its first byte)", no warning.
- [x] A Reporter in JMRI, `MR0A.01.01.01.94.FC.00.00`: a locomotive on the main track shows there; the
      Reporter from 2026-11-27 gets nothing new and can go.

**2026-11-28, passed** (the user: "O's checks pass"), with the booster's image O (its `int_v1_bringup.md`
C7). The console's lines were not reported. JMRI's Reporter table: `MR0A.01.01.01.94.FC.00.00` showed
"Address 143(L)" in Report and Last Report, with the orientation unknown (int_v1 cannot tell); the booster's
`MR0A.01.01.01.94.EB.00.00` had it as its Last Report; the 2026-11-27 Reporters deleted.

### RailCom Detector: answering Identify Producers (PR 196) — written 2026-12-07, not run

**Why** (the user, 2026-12-07). Balazs Racz's openlcb/documents PR 196 (open; approved by Bob Jacobsen
2026-09-29) adds rules to the DCC Detector working note for answering an Identify Producers in the
detector's range:
- the loco's events get Valid or Invalid by whether it is in the block:
  - entry, orientation unknown: Valid when it is in;
  - exit: Valid when it is not;
  - West or East: Valid when it is in facing that way;
- West and East get Unknown from a detector that cannot tell them apart (int_v1, alt v2, v1C; int_v2 has
  RC_DIR);
- `<detector>.00.00` (exit, long address 0) gets, in order:
  1. a Producer Identified Valid for every loco in the block;
  2. `.00.00`'s own answer;
  3. a Producer Range Identified for the whole 64k range.

So a JMRI that starts after the station can learn what is present by asking. Until now the library
answered all of them Unknown: the range was registered with it, as two ranges of 32768. The PR says
nothing about the track-is-empty events (`0x3800`). None are produced here, so they get Unknown. Its
links, and the 06.8x/06.9x detector IDs learned the same day: `railcom_lcc_reporting.md`, section A.

**Written** (`callbacks_presence.*`, `callbacks_can.cpp`, `openlcb_user_config.h`):
- **Queries:** `CallbacksPresence_on_can_rx()`, from `callbacks_can.cpp`'s on_rx, takes Identify Producers
  for the range and Identify Events (global, or addressed to the station node). That is every frame from
  the bus and from the hub's links, all on Core 0. `CallbacksPresence_run()` answers them on Core 0.
- **Its own state:** "in the block" is a Core 0 table updated as each PCER goes out, so an answer never
  contradicts an event already sent.
- **The range:** the library no longer has it. It is announced as one range, at each login and to every
  Identify Events: `0A.01.01.01.94.FC.FF.FF` here. Range encoding: the low 16 bits are all the opposite of
  bit 16.
- **Library table:** `USER_DEFINED_PRODUCER_RANGE_COUNT` 4 → 2 (the fast clock's).
- **Console:** `presence` counts the answers.
- **Unchanged:** the library, the CDI and `EEPROM_VERSION`.

The Booster does the same: its `int_v1_bringup.md` C8, image P.

**The image:** `CS_identify_int_v1.bin`, 768956 bytes, CRC-32 `79a40542`; `CS_identify_int_v1.uf2` CRC-32
`eb567d56` (sw 20.1, built 2026-12-07 08:53:31). It is in the booster's image folder,
`C:\Users\Attic\Documents\Sandboxing\booster_fw_2026-11-25\`. The int_v1, int_v2 and v3.0 bench builds
compiled with no warnings. No CDI change, so `tools/check_cdi.py` was not rerun.

**To run:** the Booster's `int_v1_bringup.md` C8, with its image P. It has how to send the queries from
JMRI, and what each reply's header means. Here `sss` is the station's alias, `AAA` JMRI's.
- [ ] **Load through JMRI.**
  - **Expected** in the boot: "RailCom detector: events under 0A.01.01.01.94.FC (... its default ...)".
  - **Expected** in the traffic monitor after its login: `:X19524sssN0A01010194FCFFFF;`, the range. The old
    two (`…FC7FFF`, `…FC8000`) no longer appear.
- [ ] **The block's list.** With 143 on the main track (PRESENT in `presence`), send
  `:X19914AAAN0A01010194FC0000;`. **Expected,** in this order:
  1. `:X19544sssN0A01010194FCC08F;`: 143 is in.
  2. `:X19544sssN0A01010194FC0000;`
  3. `:X19524sssN0A01010194FCFFFF;`

  `presence`: "Identify Producers answered 1 (.00.00 lists the locos: 1x)".
- [ ] **Single queries,** 143 still there. Each gets one reply:
  - `…FCC08F` gets Valid (`19544`);
  - `…FC008F` gets Invalid (`19545`);
  - `…FC408F` gets Unknown (`19547`): int_v1 cannot tell West;
  - `…FCF800` gets Unknown: track-is-empty.
- [ ] **Gone.** With 143 gone (its exit event):
  - `…FCC08F` gets Invalid;
  - `…FC0000` gets only `…FC0000` Valid and the range.
- [ ] **Identify Events:** `:X19970AAAN;` gets `:X19524sssN0A01010194FCFFFF;` once, among everything else.
- [ ] **Nothing else changed.** The Reporter `MR0A.01.01.01.94.FC.00.00` takes 143 and clears it as before,
  and the fast clock still shows on the Status page.

### RailCom Detector: which way is West, a CDI setting, and on the display — PLANNED (the user, 2026-12-19)

**Why.** On int_v2, RC_DIR tells which way a reply's current runs through R4, and so which way the
locomotive faces. Which of the two is West depends on which rail the layout wires to J1 pin 2 (KOUT), and
layouts differ: the user wants it a CDI selection, not a compiled define ("people may want their own rule").

**Until then** (the user, 2026-12-19): the rule is **J1 pin 2 (KOUT) to the rail on your right as you look
West**. `callbacks_presence.cpp`'s two defines (`PRESENCE_ORIENTATION_KIN_TO_KOUT`, `…_KOUT_TO_KIN`) are set
to match it on int_v2's bench, `int_v2_bringup.md` B6 check 7.

**To build:**
- A one-byte selection in the "RailCom Detector" segment, appended after the Detector Event ID at 3019
  (`CSCFG_LEN_USED` 3019 → 3020; no byte moves, so no `EEPROM_VERSION` bump), then
  `py tools/check_cdi.py --fix-array`. Two values, the default the rule above:
  - J1 pin 2 (KOUT) on the right-hand rail, looking West;
  - J1 pin 2 (KOUT) on the left-hand rail, looking West.
- `callbacks_presence.cpp` follows it in place of the two defines. Configuration memory is Core 0's alone:
  map the direction to West or East where Core 0 builds the event, or hand the setting to Core 1 as one
  volatile byte.
- `cfgdefaults` keeps it: it is wiring, as the Detector Event ID and the booster list are.
- Every board shows it, but only int_v2 can tell the directions apart: the description says that the
  others report the orientation unknown whatever the setting.
- The Booster has the same choice (its `railcom_dir.h`, set on the bench "as the CS does"): the same
  setting there, with the same labels.

**On the display** (the user, 2026-12-19): each RailCom address shows its orientation beside it, on the
Status page's RailCom row (`page_status.cpp`, `_railcom_texts()`), for example "143L West, 2378L East".
- `presence_event_view_t` (`callbacks_presence.h`) carries the orientation of the entry event it shows:
  a loco turned round gets a new entry event (check 7: "left", then "entered" facing the other way), so
  the row follows it.
- Nothing is added when the orientation is unknown: every board but int_v2, and a window read as mixed.
- The row holds up to four addresses in font 4: if four with their orientations do not fit its width, use
  "W" and "E".
- The same text in the "last: …" detail, and the Boosters page has no RailCom row, so nothing there.
- The web page's Screen tab shows it with no change: it replays what the station draws.

### Phase 17 — Managing the station without JMRI — DONE, 17a-17d bench-passed 2026-10-13/14 (planned 2026-10-11)

The user's plan (2026-10-11): a management path besides JMRI. Today every CDI setting, the WiFi
network name and password included, can be changed only over LCC, i.e. from JMRI. The console has
`cfg`, `cfgdefaults` and `factoryreset`, nothing that sets a field, so a station without JMRI
cannot even be put on WiFi.

**The user's decisions (2026-10-11):**
1. Console commands for the WiFi settings, used from a serial monitor or from the display through
   a new on-screen keyboard.
2. On the Pico 2 W build, a web server running in normal operation (not a boot-time mode) that
   serves the station's own CDI.
3. Only the station is configured from it. Other nodes are not; the boosters stay as Phase 16
   plans them (status and control over LCC, on the display).
4. An access point mode with a default network name and password. It is on when the CDI holds no
   WiFi credentials, or when the WiFi setting's new third value, Access Point, is chosen (it was
   On / Off).
5. If possible, the access point can be chosen on the touch screen.
6. WiFi defaults to On (it was Off), so a new or factory-reset station comes up as an access point.
7. No fallback: a station that cannot join its stored network keeps trying, as today.
8. Phase 17 is for the Pico 2 W build only; a plain Pico 2 build gets none of it. The integrated
   board will be built only with a Pico 2 W.

**Added 2026-10-13 (17d, the user):**
9. A firmware update from the web page: drop a `.bin` on it (or pick one), and the station takes
   it as JMRI's Download Firmware does.
10. An identity check: every image carries what it is, and a file that is not for this station
    is refused, by the page and again by the station.
11. Allowed freely, with a confirmation, by default.
12. A setting for the web page, in the CDI: **Open** (everything on; the default), **Settings
    Only** (CDI changes, no firmware update), **Closed** (everything off; no page offered).
13. The Settings page's WiFi row is redone (17c): one [Network Credentials] button whose keyboard
    takes the network name and the password together, so they are always changed together; one
    [WiFi] button cycling Off / On / Access Point; and (17d) a [Web Page] button cycling Open /
    Settings Only / Closed in the column that frees.
14. A cycling button applies its choice 3 s after the last tap, not on each tap.

#### 17a — WiFi from the console, and an on-screen keyboard (Pico 2 W build) — DONE, bench-passed 2026-10-13

`wifi ap` waits for 17c, which adds the CDI's third value and redoes this Settings row (decision
13: [Network Credentials], a cycling [WiFi], then 17d's [Web Page]).

**Console** (`LCC_RPiPico_CommandStation.ino`, compiled only with `PICO_CYW43_SUPPORTED`):
- `wifi`: on or off, the network name, the password's length (not the password), and the link's
  state as the Status page's row shows it (`ConfigMemHelper_print_wifi()`, Core 0).
- `wifi on` | `wifi off`: stored, and applied at once, as the Status page's [WiFi] button is.
- `wifi ssid <name>`, `wifi pass <password>`: the rest of the line after one space, as typed
  (`_console_rest()`), since a name or a password may hold spaces (the tokens split on them). The
  console trims each line, so a value cannot end with a space. Nothing after the word clears it (no
  network; an open network).
- Checked on Core 1 (`ConfigMemHelper_wifi_ssid_valid()` / `_password_valid()`: 0–32 printable
  ASCII characters; none, or 8–63), then handed to Core 0 (`ConfigMemHelper_request_wifi_*()`;
  the strings under a critical section, set up before `main()`; a newer one replaces one not yet
  taken).
- Core 0 stores them through `ConfigMemHelper_config_mem_write()`, the function a CDI write calls,
  so the hub applies them by the same rule: 3 s after the last WiFi change. `wifi ssid` then
  `wifi pass` land together.
- The console echoes the typed line, password included; it can be read back over LCC anyway.

**On-screen keyboard** (`src/display/page_keyboard.cpp`; `DisplayUi_keyboard()` in `display_ui.h`):
- the title, the text with a cursor ('*' for a password until [Show]), [Cancel] and [OK]; a hint
  line under it and the count of characters; only the end of a long text, after a '<';
- four rows of ten keys: the digits, then QWERTY with `- _ . @` in the gaps. [#+=] swaps the letters
  for the other 28 printable symbols, so every printable ASCII character can be typed. The bottom
  row: [Shift] (stays until tapped again), [#+=], [Space], [Show] (a password only), [Del];
- the caller gives the maximum length (the CDI string's) and a minimum (a password: 8, or none).
  OK refuses a text in between and turns the hint red;
- it opens over the calling page, and opens that page again on OK (after `done(text)`) or Cancel;
  a tap on the page bar leaves it without `done()`;
- keys 92 × 72 pixels; the tap that opened it is ignored for 500 ms, and a key gives one character
  per 150 ms.

**Settings page** (`page_settings.cpp`), a WiFi row under Options (Pico 2 W build only). The other
rows moved up to make room: five rows now end at y 508, above the page bar.
- [Network] shows the name ("none" if empty), [Password] only whether there is one ("set" /
  "none"). A tap opens the keyboard with the current value. On OK the page calls
  `ConfigMemHelper_set_wifi_ssid()` / `_password()`, the functions the console's requests end in,
  and only if the value changed. It does not type the command into the console as its other rows
  do: the console would trim a trailing space and echo the password.
- [Off] [On]: the current one navy, the other black with grey text. `ConfigMemHelper_set_wifi_on()`,
  at once.
- The buttons follow a change made anywhere: the console, a CDI write, the Status page's [WiFi].

All of it is under `PICO_CYW43_SUPPORTED` (decision 8). The keyboard's file compiles in both builds,
but nothing calls it in a plain Pico 2 build, so the linker drops it.

**Compiled 2026-10-13** (arduino-cli, core 6.2.0, from scratch copies without `sketch.yaml`, no
warnings in either):
- Pico 2 W: 632,972 bytes flash, 302,052 bytes RAM (before: 626,864 and 301,656);
- plain Pico 2: 316,604 and 214,672 (before: 315,732 and 214,616). The 872 bytes are the Settings
  page's drawing, which both builds share. The map has none of 17a's functions or state.
- `check_cdi.py`: all checks passed (no CDI change).

The bench items are in "Checks and bench" below.

#### 17b — A web page for the station's CDI (Pico 2 W build) — DONE, bench-passed 2026-10-13

It runs in normal operation beside DCC, LCC and the hub. There is no boot-time mode: every CDI
setting already takes effect while the station runs.

**Firmware**, `src/application_callbacks/callbacks_web.*` (Core 0; the plain Pico 2 build gets
empty functions). `CallbacksWeb_initialize()` after the hub's in `setup()`, `CallbacksWeb_run()`
after `JmriLink_run()` in `loop()`:
- **Not the core's `WebServer` library.** Checked in core 6.3.0: it reads a request with
  `readStringUntil()` and `delay()` loops, allows 5 s per send (`HTTP_MAX_SEND_WAIT`), and serves
  one client at a time, so a slow phone could hold it past the 3 s watchdog. Instead, a small
  server on `WiFiServer` / `WiFiClient`, written as the hub's TCP link is: `setSync(false)`, and
  never more written than `availableForWrite()`.
- HTTP on port 80, `WEB_CLIENTS` (4) connections at once; more wait in lwIP's accept queue (not
  refused) until one is free. Connections are kept alive between requests (closed after 5 s idle);
  a `/cmd` reply, or one to a malformed request, ends its connection. `Cache-Control: no-store`.
  A request line and headers are read line by
  line into 160 bytes (only `Content-Length` matters; longer header lines are skipped); a body
  is at most 128 characters (64 bytes in hex). 256 request bytes per connection per loop pass.
- Requests:
  - `GET /`: the page, gzipped (`src/web/web_page_gz.h`);
  - `GET /cdi.xml`: `OpenLcbUserConfig_node_parameters.cdi`, as LCC's space 0xFF serves it;
  - `GET /info`: `{"nodeId":"05.01.01.01.94.02","host":"lcc-cs-019402"}` for the page's
    heading (`CallbacksHub_hostname()`, new);
  - `GET /mem?addr=&len=` (1–64): `ConfigMemHelper_config_mem_read()`, as hex;
  - `POST /mem?addr=` with 1–64 bytes in hex: `ConfigMemHelper_config_mem_write()`. A setting
    changed from the page therefore behaves as one changed from JMRI: applied at once, WiFi after
    3 s, Reset Control at the next boot. Logged on the console with the client's address;
  - `POST /cmd?do=reboot|defaults|factoryreset`: `ConfigMemHelper_request_reboot()` /
    `_defaults()` / `_factory_reset()`, once the reply has been acknowledged (a reboot would
    otherwise cut it off).
- **A write waits for the programming track.** It takes the display's gate
  (`CallbacksCvActivity_display_enter()`): while a service-track operation runs, or just after,
  the reply is 503 and the page tries again 300 ms later (up to 30 times). Whether an EEPROM write
  there disturbs an ACK is still the open check below; LCC's own writes do not wait.
- **Sending within lwIP's means.** The core's default lwIP (`lwipopts.h`, `__LWIP_MEMMULT` 1) has
  a 16 KB heap for every connection's unacknowledged data, and 5 TCP connections for the whole
  station. A `WiFiClient::write()` copies into that heap, and when the heap cannot take it the
  write waits for an acknowledgement on that connection for up to its timeout (5 s by default)
  even with `setSync(false)`: past the watchdog, and for ever if that connection has nothing in
  flight. So a reply goes out at most two segments (2,920 bytes) a pass, the web connections
  together keep at most four segments unacknowledged, and each web connection's timeout is
  250 ms (`setTimeout()`, which `write()` hands down). A reply cut off is logged with how far it
  got and why.
- **Closing without blocking.** `WiFiClient::stop()` waits up to 300 ms for the peer's ACKs, so a
  reply that ends its connection waits, over loop passes, until `availableForWrite()` is back to
  where it was at accept (all acknowledged), the client has closed, or 2 s have passed; anything
  more the client sent is read and dropped first (closing with unread data would reset the
  connection and could lose the reply). Then `stop(1)`. A connection with no progress for 10 s is
  dropped.
- **Listening follows the hub's mDNS** (`CallbacksHub_mdns_generation()`, as `jmri_link.cpp`
  does): on each new mDNS start the server begins and `_http._tcp` on port 80 is announced,
  **without** a `json` TXT key (`jmri_link.cpp` takes the first `_http._tcp` service with that key
  to be JMRI's web server); when WiFi goes down, every connection is closed and the server stopped.
  The hub needed no other change. The console says where the page is when it starts.
- Not from the page: the node ID (it stays the console's `N`/`Y`) and firmware upgrade (stays
  with JMRI).

**The page** (`web/index.html`, hand-written; `tools/build_web.py --fix-array` gzips it into
`src/web/web_page_gz.h`, never hand-edited; without the flag the script only checks that the
header is the page as it stands. The gzip is reproducible, and line ends are made LF first, so a
CRLF checkout gives the same array). 19.6 KB, 7.1 KB gzipped; no external files, since the station
may be on a network with no internet (or, after 17c, its own access point):
- reads `/info` and `/cdi.xml` and draws its form from the CDI, so the page carries no copy of the
  layout: a CDI change needs no page change, and `check_cdi.py` stays the one check;
- lays out space 253's segments the way a configuration tool does (each element after the last,
  after its `offset`; replicated groups expanded, named from `repname`): groups as boxes, an int
  with a map as a drop-down (a stored value not in the map is added as "(stored value N)"), an int
  without one as a number checked against the CDI's min/max, a string (size less the terminator,
  in UTF-8 bytes), an event ID (dotted hex), a float (4 or 8 bytes); names and descriptions as help
  text. A string named Password is masked, with [Show];
- a request lost on the way is sent again (3 times; never a `/cmd`, which must not run twice);
- reads the space in runs of nearby fields, 64 bytes a request; writes only the fields changed
  (each its whole width, zero-padded, as `ConfigMemHelper_set_wifi_*()` do), then reads them back
  and says so if the station kept another value;
- the heading is the node's name, then the model, Node ID, hostname and versions; a sticky bar
  with [Save n changes] and [Reload], and a status line; after a WiFi change it says the station
  moves to the new settings in 3 s and the page loses it; leaving with unsaved changes asks first;
- [Reboot], [Config defaults] and [Factory reset] at the bottom, each confirmed first (the factory
  reset's question says the station will not come back on this network until its WiFi is set
  again). After a reboot the page waits for the station and reads it again;
- light and dark (the device's setting), and a phone's width.

Like JMRI, the page does not enforce WPA2's 8-character minimum: the CDI's string has none. The
console and the display's keyboard do (17a).

A JMRI configuration window that is already open does not see a change made from the page until
it is refreshed.

**Tested in a browser 2026-10-13, against a stand-in for the station** (a Python server with the
same requests, memory filled from the CDI's defaults, answering one write with 503): all 70
settings read at the addresses `config_mem_layout.h` gives (WiFi at 216, its name 217, password
250); an edit of the node name, a drop-down, a number (3000 ms went out as `0b b8`) and the
password wrote exactly those fields at their full width, the 503 was retried, the read-back
cleared the changes and the heading followed the new name; a number out of range was refused
("200 to 60000"); [Reboot] asked, sent `/cmd?do=reboot`, waited and read the station again;
375 pixels wide with no sideways scrolling, light and dark.

**Compiled 2026-10-13** (arduino-cli, **core 6.3.0** from here on, from scratch copies without
`sketch.yaml`, no warnings in either):
- Pico 2 W: 644,624 bytes flash, 305,512 bytes RAM (17a on 6.3.0: 633,732 and 302,096; the page is
  7.3 KB of it, the four connections' buffers most of the RAM);
- plain Pico 2: 316,500 and 214,692 (17a on 6.3.0: 316,484 and 214,692): two empty functions;
- the DCC interrupt path is still all in RAM (the 22 functions reachable from the two alarm
  handlers, none loading a flash address); `build_web.py` and `check_cdi.py` pass.

**Bench, 2026-10-13 (the user: Firefox on a PC; the `.local` name and the bare address the same;
no watchdog reset; JMRI's hub connection unaffected throughout).**
1. First version: the page loaded, then "Could not read the station: Content-Length header of
   network response exceeds response Body": a reply ended before its length.
2. Second version (pacing, keep-alive, 250 ms write timeout; all three on guesses, see below):
   `Web: a reply to 192.168.0.37 was cut off after 2766 of 7263 bytes` -- the page itself, after
   exactly its first piece (154 bytes of header + 2,766 = 2,920).
3. Third version, with the connection's TCP state printed at the cut-off: one connection at a
   time (`web`: 2 connections, 2 requests, 2 cut off), `ESTABLISHED, unsent 0, unacknowledged 0`,
   the send buffer all free (11,680), `idle 4294967291 ms`.

**The cause, a bug of ours:** `_serve()` takes `now` at the start of a pass; `_send()` stamped its
write with a later `millis()`; `now - since_ms` then wrapped to about 4.29e9 and the reply was
closed as 10 s idle right after its first write. Every reply that took more than one write was
cut: in the first version (writes as large as the window), the 20 KB CDI; once replies went out in
2,920-byte pieces, the page too. Fixed: `_send()` stamps progress with the pass's `now`, and every
idle check goes through `_idle_ms()`, which counts a stamp later than `now` as no time.

The guesses made before the TCP state was printed were wrong: no watchdog reset, no second
connection (it was not Safari, and Firefox used one connection), no lost acknowledgements. Kept
anyway, as precautions that cost little: the pacing (lwIP's 16 KB heap is shared with the hub and
mDNS, and a write that cannot get heap does wait), keep-alive (a page load takes one of lwIP's 5
connections), the 100 ms write timeout (the least ClientContext takes as milliseconds), and the
diagnostics (`web`, and the TCP state at a cut-off).

Compiled with the fix (6.3.0, no warnings): Pico 2 W 647,032 bytes flash, 305,540 RAM; the
interrupt path still all in RAM. **Bench, the user, 2026-10-13: the page loads and reads all 70
settings; saving, the commands and two browsers at once pass (the list in "Checks and bench").**

**From that bench run (the user's decisions, 2026-10-13):**
- [Config defaults] switched the console's Rx/Tx trace on: "Console LCC Traffic" defaulted to
  Show (2026-10-05, to keep the behavior from before the setting existed), and `cfgdefaults` does
  not keep it. Now its default is Hide (`CSCFG_TRAFFIC_DEFAULT` in `config_mem_layout.h`; the CDI's
  `<default>` 1; `check_cdi.py` follows the alias). The same byte, so no `EEPROM_VERSION` bump;
  stored values are kept. The trace is also off at boot until the setting is applied
  (`callbacks_can.cpp`), where it was on.
- The Settings page's button "LCC traffic" is now "Debug Messages" (the user could not find it);
  the Console page's header and the console's messages say "debug messages" too. The CDI keeps
  the name "Console LCC Traffic", with "Debug Messages" in its description.
- Firefox on Android opened `https://` for an address typed without a scheme and could not
  connect; with `http://` typed the page works. The console's line now gives both forms with the
  `http://` (`CallbacksHub_wifi_address()`, new) and says to type it.

#### 17c — Access point mode (Pico 2 W build) — DONE, bench-passed 2026-10-13

**As built** (the plan follows below, as it was):
- **Config.** `CSCFG_WIFI_AP` (2) and `CSCFG_WIFI_DEFAULT` (On) in `config_mem_layout.h`; the CDI's
  WiFi setting 0-2, default 1, its description naming the access point, its password and address.
  `_load_defaults()` sets On; `_sanitize_wifi()` takes the three and repairs anything else to On;
  `check_cdi.py` checks the three and the default. `ConfigMemHelper_wifi_mode()` and
  `_wifi_mode_name()`; `_set_wifi_mode()` (an unchanged mode says "already ..." and changes
  nothing); `ConfigMemHelper_choose_wifi_mode()` / `_wifi_mode_chosen()` for the cycling button,
  applied by `ConfigMemHelper_run()` once 3 s pass without another tap, whatever page shows by then;
  `ConfigMemHelper_set_wifi_credentials()` (both checked, both stored through the CDI write path,
  then applied at once). Console: `wifi ap`; `wifi` and `cfg` print the mode.
- **Defaults chosen:** the password `lccstation` and the address 192.168.42.1, the core's own
  default for an access point alone (`CS_WIFI_AP_PASSWORD`, `CS_WIFI_AP_ADDRESS` in
  `BoardSettings.h`); the CDI's description and the README give both.
- **Hub** (`callbacks_hub.cpp`). A second interface, `LwipIntfDev<CYW43> _ap`: the core's own driver
  as an access point, whose `begin()` does not wait (unlike its station mode, the reason for the
  hub's own station interface). `setAP()`, the hostname as its name, the password, a fixed address;
  the core's DHCP server (`dhcp_server_init()`) on its netif; the mDNS multicast filter; then the
  hub's port and mDNS (`_services_start()`, shared with a joined network), so the web page starts on
  it too (it follows the mDNS generation). `_want()` gives off, join or access point from the
  setting and whether a name is stored; the state machine gains `NET_AP`; a change of settings
  stops whatever runs (`_wifi_stop()`) and starts what is wanted; joining again makes the station
  interface the default route again. Status: "access point lcc-cs-xxxxxx, password lccstation,
  192.168.42.1, N clients"; `CallbacksHub_wifi_address()` gives 192.168.42.1, so the web page's
  console line names it.
- **Display.** The Status page's WiFi row falls back to font 2 when a line does not fit (the access
  point's); its [WiFi] counts Access Point as on. The Settings row as planned below; the keyboard a
  form of up to two fields (keys 58 pixels high). The factory reset's dialog says the station
  reboots as an access point.
- **Compiled 2026-10-13** (core 6.3.0, no warnings): Pico 2 W 653,280 bytes flash, 307,524 RAM (17b
  with the firmware guards: 647,952 and 306,396); plain Pico 2 317,836 and 215,632; the DCC
  interrupt path still all in RAM; `check_cdi.py` and `build_web.py` pass.
- **Bench, the user, 2026-10-13: the 17c tests passed** (the list in "Checks and bench": a factory
  reset to the access point, setting the network from a phone, Access Point chosen with
  credentials, a station that was Off staying Off, JMRI through the access point's hub, and the
  Settings page's new WiFi row).

**CDI:** the WiFi setting gets a third value, 2 = Access Point (max 1 → 2; `CSCFG_WIFI_AP` in
`config_mem_layout.h`), and its default becomes On (decision 6). Its description says when the
access point is on. The same byte: no byte moves, no `EEPROM_VERSION` bump. Then
`py tools/check_cdi.py --fix-array`. Where the firmware and the check have to follow:
- `_load_defaults()` (`config_mem_helper.cpp`) zero-fills, which is Off: it must set On.
- `_sanitize_wifi()` accepts only Off and On and turns anything else into Off: it must accept
  Access Point, and turn an unknown value into the default.
- `tools/check_cdi.py` checks the map against exactly Off and On, and the default against Off.
- `ConfigMemHelper_wifi_on()` becomes a getter for the mode, and `ConfigMemHelper_print_status()`
  (`cfg`) prints all three.

Stored values are kept: an existing station keeps its On or Off, and only a new or factory-reset
station (`factoryreset`, the Blue + Gold gesture) gets On. `cfgdefaults` keeps the WiFi settings, as
it does today.

**When it is on** (decision 4):

| WiFi setting | Network name stored | The station |
|---|---|---|
| Off | either | radio off |
| On | yes | joins that network, as today |
| On | no | access point |
| Access Point | either | access point |

**Defaults:**
- Network name: the station's hostname, `lcc-cs-<last 6 hex of the node ID>`. It is unique per
  station, so two stations in one room do not clash, and it is the name the Status page shows.
- Password: one fixed default (WPA2, 8 or more characters) in `BoardSettings.h` and the README. It
  is public, so in access point mode anyone in range who knows it can change settings. That is the
  same as anyone on a joined network today, through the hub's port 12021 or the page. Acceptable,
  since the access point is on only by choice, or before any credentials exist.
- Address: the core's soft-AP default, with its DHCP server for the clients (check both). The page
  is at `http://<address>/`, and at `lcc-cs-xxxxxx.local` if mDNS answers on the access point's
  interface (check).

**What runs over it:** the page; the hub, so a laptop on the access point can run JMRI with "LCC
via TCP"; and Phase 15's roster read, if that JMRI's web server runs. Check that the hub's
listener and mDNS work on the access point's interface. Starting the access point must not block
past the watchdog: the hub joins a network through its own interface today because the core's
`WiFi.beginNoBlock()` can block 15 s. Check the soft-AP start the same way.

**Display:**
- The Status page's WiFi row in access point mode: "Access point lcc-cs-xxxxxx, password …,
  <address>, N clients", so the display tells someone how to connect.
- The Status page's [WiFi] button stays on/off and acts at once: from Off it sets On, from On or
  Access Point it sets Off. With no network name stored, On is the access point anyway.
- **The Settings page's WiFi row, redone (decisions 13 and 14)**, in place of 17a's [Network]
  [Password] [Off] [On]:

  | Columns | Button | What it does |
  |---|---|---|
  | 0-1 | Network Credentials | shows the network name and whether a password is set; a tap opens the keyboard with both |
  | 2 | WiFi | cycles Off → On → Access Point → Off, showing the current value |
  | 3 | Web Page | 17d (empty until then) |

  - **[Network Credentials]**: the keyboard opens with two fields, the network name and the
    password; tap a field to type into it. OK checks both (the name 0-32 printable characters,
    the password none or 8-63), marks the one that is wrong, and stores both together in one
    call (a new `ConfigMemHelper_set_wifi_credentials()`, through the CDI write path as 17a's
    setters are), so the link moves once, to a name and password that belong together. Cancel
    stores neither.
  - **The keyboard learns more than one field** (`page_keyboard.cpp`, a form of up to two
    fields): each with its own label, maximum, minimum and masking (the password masked until
    [Show]); the keys a little shorter (about 60 pixels rather than 72) to make room for the
    second field. The one-field form stays for other callers.
  - **A cycling button applies its choice 3 s after the last tap**, showing the pending value
    meanwhile ("Off, in 3 s"): getting from one value to another can pass the third, and acting
    on each tap would start the access point for a moment, or drop JMRI's hub connection, on the
    way. The same 3 s rule that WiFi changes from the CDI follow. (As built: it is applied by
    `ConfigMemHelper_run()` when the 3 s are up, whatever page shows by then, rather than at once
    on leaving the page: the page has no hook for being left.)
  - The console keeps `wifi ssid` and `wifi pass` (typed within 3 s of each other they already
    land together, 17a) and gains `wifi ap`.

**First setup without JMRI:** a new or factory-reset station (WiFi On by default, no network name)
comes up as an access point. A phone joins it, opens the page and enters the layout's network; 3 s
later the station joins it. This also works headless.

**A network that cannot be joined** (wrong password, network gone): no fallback (decision 7). The
station keeps trying, as today. The way out is the Settings page ([WiFi] to Access Point, or new
[Network Credentials]), or on a headless station the console over USB (`wifi ap`, `wifi pass …`), or a factory
reset.

#### 17d — Firmware update from the web page (Pico 2 W build) — DONE, bench-passed 2026-10-14

The plan as written before the build; what changed in building it is under **As built** at the
end of this section.

With 17c's access point, a station can then be set up and kept current with nothing but a phone
or a laptop. JMRI's Download Firmware (Phase 9) stays as it is.

**One upgrade session for both paths.** `callbacks_firmware.cpp` already does all of it except
taking the file over HTTP: hold the main track off (`CallbacksPower_request_off_for_firmware_
upgrade()`), stage the image as `firmware.bin` in LittleFS, hand it to PicoOTA and reboot (its OTA
bootloader copies it into place), and give the track back by itself if the session goes quiet for
30 s. That becomes a session interface the LCC callbacks and the web server both use: begin,
append, commit, abort. One session at a time: a web upload is refused (409) while JMRI's runs, and
a Freeze while a web upload runs.

**The identity check (decision 10).**
- Every image carries a marker, a constant string kept by the linker (`__attribute__((used))`),
  e.g. `LCCFW1|Gamble|LCC Command Station|board=node30|chip=pico2w|hw=3.0|sw=20.1|built=<date>`:
  the manufacturer and model (the SNIP fields), the board selection (`BoardSettings.h`: the v3.0
  board or `CS_BOARD_INT_V1`), the chip (`pico2w` with `PICO_CYW43_SUPPORTED`, else `pico2`), the
  versions, the build date.
- **The page** reads the dropped file in the browser, finds the marker, and shows the file beside
  what the station runs (from `/info`, which gains the same fields): "LCC Command Station 20.1,
  Pico 2 W, v3.0 board, built ... -- this station runs 20.1, built ...". It refuses a file with no
  marker, another product, the other chip, or another board; an older or equal version only asks
  more firmly.
- **The station** checks again as the bytes arrive (a small matcher over the stream, so nothing is
  read back), and refuses to commit an image whose marker is missing or does not match. The page
  is a convenience; this check is the one that holds.
- **JMRI's path gets the same check** at Unfreeze: a JMRI upload of the wrong file is refused
  instead of flashed.
- Why the chip matters most: a plain Pico 2 image on a Pico 2 W loses WiFi, and with it the page;
  the station then needs USB or JMRI to recover.

**Requests (Open only, decision 12):**
- `POST /fw?offset=N` with up to 4 KB of the file as the body (`application/octet-stream`),
  written straight into the staging file; at most 4 KB per loop pass, so a pass never waits long
  on flash. Offset 0 begins the session. A piece must start where the last ended; a repeat of the
  last piece (its reply lost) is answered OK without writing again.
- `POST /fw?commit&size=N`: the size must match what arrived and the marker must have matched;
  then PicoOTA, the reply, and the reboot once the reply is acknowledged (as `/cmd` reboot does).
- `POST /fw?abort`: ends the session and gives the track back.
- The body limit for `/mem` stays 128 characters; `/fw` streams.

**The page:** a "Firmware update" section beside "Restart and reset": a drop zone and a file
picker; the file's identity against the station's; [Upload and restart] with a confirmation that
repeats both (decision 11); a progress bar; then it waits for the station to come back, as after
[Reboot], and shows the version it now runs. A piece that fails is sent again (3 times, as `/mem`
requests are). If the station is not Open, or does not offer firmware upgrade (Phase 9's run-time
guard: no room in LittleFS), the section says so instead.

**The "Web Page" setting (decision 12).** One byte, appended as a new CDI segment at origin 319
(after Display and Console), the way earlier segments were appended: no byte moves, no
`EEPROM_VERSION` bump; a value other than the three (an image from before it holds whatever the
chip had there) is repaired to Open.
- 0 Open (the default): the page, settings changes, firmware update.
- 1 Settings Only: the page and settings changes; `/fw` answers 403 and the page shows no upload.
- 2 Closed: the server does not listen and `_http._tcp` is not announced; open connections close.
  A change takes effect once the reply to the write that made it has gone out, so the page that
  closes itself still gets its answer.
- Set from JMRI's CDI, from the page itself (it draws every CDI field), and the console
  (`web open | web settings | web closed`; `web` alone shows the mode too). On the display: the
  Settings page's [Web Page] button, column 3 of the WiFi row 17c redoes, cycling Open → Settings
  Only → Closed and applied 3 s after the last tap (decisions 13 and 14).
- Kept by `cfgdefaults` (like WiFi and the USB port: how the station is reached); `factoryreset`
  makes it Open. Closed with no console at hand: JMRI's CDI, or a factory reset.
- `check_cdi.py` gains the segment's address, its map (exactly the three values) and its default.

**Costs and cautions:**
- A file of ~650 KB: about 160 flash sectors to erase at ~50 ms each, so roughly 15-30 s in all
  (JMRI over LCC takes about 4 minutes).
- Each erase stops Core 1 for its length (the core's flash writes do), which is why the main track
  is held off, as in JMRI's path. The programming track stays powered idle in both paths.
- Core 0 also waits during an erase, so CAN receive can miss frames during an upload; the station
  is in maintenance with its track off then.
- Page ~2 KB more gzipped; firmware a few KB; no vendored code changes.

**As built (2026-10-13):**
- **The marker** (`src/firmware_identity.*`): `LCCFW1|Gamble|LCC Command Station|board=node-v3.0|
  chip=pico2w|track=v1c|hw=3.0|sw=20.1|built=Oct 13 2026 15:39:18`. It gained `track=` (v1c,
  alt3a, alt5a, altv2: an image for other track hardware scales the current and the trip limits
  wrongly), and the board is `node-v3.0` or `cs-int-v1`. The station refuses another product (the
  manufacturer and model), board, chip or track hardware; the versions and the build time are
  only shown. The SNIP manufacturer, model and software version now come from
  `firmware_identity.h` (`CS_SNIP_MANUFACTURER`, `CS_SNIP_MODEL`, `CS_SOFTWARE_PATCH`), so the
  SNIP and the marker cannot differ; `check_cdi.py` checks CDI.xml's `<identification>` against
  them. The station's scanner matches the marker's own first seven characters, so the tag is in
  an image once; the page builds its copy of the tag from two pieces for the same reason.
- **An image from before 17d has no marker**, so it is refused, on JMRI's path as well: going back
  to one takes USB (BOOTSEL and the .uf2).
- **The session** (`CallbacksFirmware_session_*()`): begin, append, check, commit, abort, one
  source at a time (the other's begin is refused). A begin from the source already running starts
  the image again with the track still held off, as a repeated Freeze always did; the page's
  offset 0 does the same. The 30 s quiet timeout covers both sources. The commit checks the image
  whole, its byte count and its identity, and says on the console which part failed (both markers
  printed when they differ). Since 2026-11-26 an append carries its address (JMRI's write
  address, the page's offset in the file) and is placed by it, and the commit refuses a `.uf2` or
  an `.elf` (Phase 9, "Writes placed by their address").
- **Requests:** `POST /fw?offset=N` (body: up to 4096 bytes, read 512 at a time, at most 4 KB per
  pass), reply `{"next":N}`. Refusals come once the body is read, so the connection stays in step:
  403 Settings Only, 507 no room (Phase 9's boot check) or a write that failed (the session is
  then ended), 409 JMRI's session running, another browser's upload (by its address), no session
  for an offset other than 0, or the wrong offset (the reply says which one comes next). The last
  piece sent again is answered OK and not written. `POST /fw?do=commit&size=N` (the plan's
  `?commit`, written as `/cmd`'s `do=`): 409 if the size is not what arrived, 422 with the reason
  if the identity is not this station's, else the reply and the reboot once it is acknowledged,
  or 5 s after the commit whatever happens to the reply. `POST /fw?do=abort`.
- **`/info`** gained `fw` (the marker), `size` and `crc` (the running image's, below), `web`
  (`open` or `settings`), `upgrade` (Phase 9's boot check), `room` (LittleFS's room in bytes) and
  `session` (`none`, `lcc`, `web`).
- **The image's CRC-32** (the user, 2026-10-13). The marker's `built=` is when
  `firmware_identity.cpp` was last compiled, and the IDE reuses a compiled file that has not
  changed: the user's 17:07 export said 16:13:38, the same as the build before it, so the page
  called a different image "the firmware the station runs already", and would have called a
  failed update done. Now the station works out the CRC-32 of its own image once at boot (the
  flash from `XIP_BASE` to `__flash_binary_end`, some 50 ms; the boot banner prints it with the
  marker), and the page works out the same over the dropped file: the same CRC is the same
  image, and after an update the CRC decides whether it took (a station without `crc`, from
  before this, is judged by its marker). It holds however the image was loaded: the `.bin` is
  exactly that flash (its size = `__flash_binary_end - 0x10000000`), the `.uf2`'s blocks hold the
  same bytes (checked on the user's pair: identical, CRC `a3ab5556`; one extra block at
  0x10ffff00, family 0xe48bff57, outside the image), and the OTA loader writes the whole `.bin`
  from `XIP_BASE`. Two compiles of unchanged code give the same image while the IDE reuses its
  compiled files (Ctrl-U, then Export Compiled Binary); a fresh compile of `firmware_identity.cpp`
  moves `built=` and with it the CRC, so the page then says "different" for the same code, never
  "same" for different code (the user accepted this). The session also works out the CRC of an
  image as it arrives and prints it at the commit, to compare with the banner after the reboot.
  `built=` stays, shown and used only for the "looks older" hint.
- **The setting:** `callbacks_web.cpp` reads `ConfigMemHelper_web_mode()` every pass rather than
  being told. Closed: no new connections, connections waiting or partway through a request closed,
  a reply under way finished (its connection then closes), then the listener stops and the
  `_http._tcp` service is withdrawn (`MDNS.removeService()`). A web upload under way ends when the
  setting stops allowing it, or when WiFi goes down. The console's `web` prints the setting and an
  upload under way; `web open|settings|closed` sets it at once. The Settings page's [Web Page]
  is column 3 of the WiFi row, applied by `ConfigMemHelper_run()` 3 s after the last tap, as
  [WiFi] is.
- **The page:** a "Firmware update" section beside "Restart and reset": a drop zone (a tap opens
  the file picker; no `accept` filter, which some Android pickers apply too strictly), the file's
  identity beside the station's, refused with the reason (also a file larger than the room the
  station reported); an older file is asked about twice, the same build once with a note. Then the
  pieces with a progress bar and [Cancel] (which ends the session), the commit, and a wait of up
  to two minutes for the station, each try limited to 3 s. When the station is back with the file's
  identity, the page loads itself again (`/?updated`; the user, 2026-10-13, after an open tab kept
  17c's page), so the new firmware's own page shows, and it says the update is done; otherwise it
  says the station came back with its old firmware. Without Open or without `upgrade` the
  section says why instead.

#### Checks and bench
- [x] The programming-track bus rule: does an EEPROM write on Wire1 during an ACK measurement need
      it? **No** (bench, the user, 2026-10-14: `read1x 1 20` 20/20 alone, and 20/20 again under
      `eestress 120`: 5,849 page writes in 120 s, about 49 a second, 2,115 of them during a
      programming-track operation, so some 43 s of the reads ran with an EEPROM write every 20 ms). Display traffic was what corrupted ACKs (2026-09-23). LCC's writes and the page's take
      the same path, so one answer covers both.
      2026-10-14: the code was checked, and the bench test is ready. Only the display and the web
      page's /mem keep to the rule; a CDI write from JMRI, the remembered-locomotive list (written
      a quiet second after a throttle takes or releases a locomotive), the console's settings
      commands and the Settings page's delayed choices write the EEPROM whenever they come. A write
      is a page transfer, then the I2C_eeprom library's polling through the chip's write cycle (up
      to 5 ms, about as long as an ACK); `cfgdefaults` is some 25-30 ms of it. The detector's margin
      is small: 6 mA above a tracked baseline against a ~10 mA ACK, a 5-7 ms span, gaps of 348 us
      bridged. Likely harmless: the EEPROM is on the board (Wire1, gp6/7), draws ~3 mA while
      writing, with slow I2C edges, where the display drove a panel over a cable with fast SPI.
      But the 2026-09-23 bisect never split touch (I2C) from redraws (SPI), so only the bench can
      say. The test: console `eestress <s>` writes a 64-byte page on every pass, outside
      configuration memory (32000-32255), and reports how many writes overlapped a programming-track
      operation (`CallbacksCvActivity_operation_running()`). In the normal build on purpose: the
      diagnostics build's extra ISR work once hid the display's effect. Compare `read1x 1 20` alone
      with `read1x 1 20` under `eestress 120`: 20/20 both ways closes this; a spread means the EEPROM
      writes must wait for the programming track (the RAM image is current at once, so only the
      EEPROM's copy would be deferred, as the locomotive list already is). It came out 20/20 both
      ways, so EEPROM writes stay as they are. It also says the display's I2C bus was not what
      corrupted ACKs on 2026-09-23 through being I2C as such: the redraws (SPI, the panel over its
      cable) remain the likelier cause, though touch was never tested alone. `eestress` stays in
      the console for a later board (the integrated board's layout differs).
      The same bench paste showed the console's page address cut short ("http://192.168.10.1" for
      .155: a 24-byte buffer for up to 27 characters, 17b), and the console's `wifi` cut the access
      point's status line the same way (48 bytes for ~72, 17c); both buffers are larger now.
- [x] RAM: the server's listening socket and clients, beside the hub's 3 and the JMRI client.
      Static RAM is known (17b: +3,416 bytes, 218,776 left); lwIP's own pool use under load is
      not: watch for refused connections or a stalled hub while the page loads with JMRI on WiFi.
      2026-10-14, from the code: lwIP's sizes are the core's (its lwipopts.h, compiled into its
      library): 5 TCP connections for the whole station (ones still closing included), 32 send
      segments, 24 receive buffers, 7 UDP sockets, a 16 KB heap for unacknowledged data; its
      statistics are compiled out. The 5 connections are the tight one. The core's server lets lwIP
      hold 2 connections beyond the 4 the web page takes, so a page load alone can use all 5. When
      a sixth is needed and none is closing, tcp_alloc() aborts the quietest established
      connection of a lower priority than the newcomer's -- and the core's ClientContext gives
      every connection the lowest priority (TCP_PRIO_MIN, ClientContext.h:53), while a newcomer
      asks for TCP_PRIO_NORMAL (an incoming SYN at its listener's, tcp_in.c:659; an outgoing
      connect the same). So on a quiet layout JMRI's hub connection could be the one aborted: a
      second browser opening the page, or the roster read during a page load. Built (not yet on
      the bench): the hub keeps its connections at TCP_PRIO_MAX (callbacks_hub.cpp, "Keeping
      JMRI's connection"), so a newcomer can only push out a web or roster connection, which a
      browser asks for again; and the console's `net` (src/net_diag.*) counts lwIP's use itself --
      each pool's free list, the connections in lwIP's lists, the TCP data held, the heap's
      largest free block (asked for and freed at once), the C heap -- with the most since boot or
      `net reset`, and lists each connection with its role, state, quiet time and priority.
      `net protect off|on` switches the hub's priority for the bench's before-and-after.
      Bench (build/net_test/README.txt): everyday use with JMRI on WiFi, two browsers, a save and
      [Roster], then `net`; and `py net_hold.py <station>`, which holds 6 connections to port 80,
      with protection off (JMRI may be cut off) and on (one of the script's own is reset instead).
      **Bench, the user, 2026-10-14: passed.** Everyday use, most since `net reset`: TCP
      connections 4 of 5, send segments 7 of 32, UDP sockets 3 of 7, TCP data held 5,840 bytes
      (the web page's own cap, 4 segments), lwIP heap's largest free block never below 10,156 of
      16,384, C heap 187,008 free; the roster read 41 locomotives (127,079 bytes, 5.7 s) and 64
      turnouts. Receive buffers reached 24 of 24 (the item below). `net_hold.py` with `net
      protect off`: JMRI's hub connection was pushed out ("WiFi hub: client 1 disconnected"; JMRI
      connected again by itself) and two of the script's six were reset; with `net protect on`:
      JMRI stayed connected, and the script's two oldest were reset instead.
- [x] Receive buffers (PBUF_POOL, 24) reached their limit during the everyday-use test of
      2026-10-14. While none is free, the WiFi driver drops what arrives, and TCP sends it again:
      nothing failed, but it is the one pool that ran out. Likely the roster read (127 KB inbound
      in 5.7 s, the only bulk transfer into the station then): a connection's window is 8
      segments (TCP_WND), and received data stays in its buffers until the reader takes it. To
      find out: `net reset`, then only [Roster], then `net`; if that is it, the roster reader
      could take what has arrived faster, so fewer buffers wait.
      **Not the roster** (bench, the user, 2026-10-14): [Roster] alone (41 locomotives, 127 KB in
      4.0 s, and the turnouts) peaked at 9 of 24 -- one connection's window. Next suspect: JMRI
      connecting to the hub, which in the first run came right after `net reset`. JMRI sends a
      burst then (it asks every node), each GridConnect frame in a segment of its own (the hub
      acknowledges at once, 2026-10-03, so JMRI's Nagle does not gather them), and each segment
      holds a whole receive buffer until it is read. The hub reads at most 128 bytes a pass from a
      client and stops while its queue to the CAN controller is full (_read_link()), so during
      the burst the frames wait in lwIP's buffers; about 24 of them use all 24, and everything
      else arriving over WiFi is dropped (and sent again) until the CAN side catches up. Test:
      `net reset`, then have JMRI connect to the hub again (restart its connection), then `net`.
      If that is it, the hub could move what has arrived into a RAM queue of its own (a few KB
      hold a hundred frames where 24 buffers hold 24), still stopping to read when that is full.
      **It is** (bench, the user, 2026-10-14): JMRI connecting again, nothing else, peaked at 16 of
      24. And the two come together by design: the roster read starts when JMRI connects to the
      hub (jmri_link.cpp finds JMRI's web server through the hub's client), so JMRI's burst (16)
      and the roster read (9) overlap: 25 > 24, the first run's exhaustion. That happens whenever
      JMRI connects over WiFi with its web server running.
      Built 2026-10-14, not yet on the bench: each WiFi client gets a 4 KB input queue
      (HUB_TCP_IN, about 130 frames; 12 KB for the three). Every pass the hub moves what the client
      has sent into it in bulk (`_fill_in()`), so lwIP's receive buffers are free again at once,
      and parses from there as before, pausing while the CAN queue is full; when the input queue
      is full it stops reading, and TCP's window holds JMRI back as before. The immediate ACK
      (2026-10-03) now follows what is taken from the client. `net` shows the queue's fullest.
      Bench: `net reset`, JMRI connecting again, `net` (receive buffers should stay low, the
      input queue shows where the burst waited); then JMRI connecting with its web server running
      (the burst and the roster read together), `net` again.
      **Bench, the user, 2026-10-14: better, not enough.** Boot (roster read only): 8 of 24, the
      input queue unused. JMRI connecting: 15 of 24 (16 before), and the input queue FULL, 4096 of
      4096. JMRI connecting with the roster read: 18 of 24 (24, all of them, before). So nothing
      ran out, but JMRI's connect burst is larger than 4 KB: once the queue was full the rest
      waited in lwIP's buffers again. Likely why: on connecting, JMRI announces every event it
      knows (Producer/Consumer Identified for each of the 64 LCC turnouts' two events, and any
      sensors): hundreds of frames, sent over WiFi in a few ms while CAN takes a good part of a
      second to carry them, and growing with the layout.
      Built next (2026-10-14, the user's choice of three): the input queue 16 KB per client
      (about 530 frames; 48 KB for the three), the hub parses up to 512 bytes a pass from a link
      (128 before), and `net` shows for each connected client the bytes it sent in its first 5 s
      (its connect burst) and since it connected, to check the size against the layout. Bench:
      the same two runs again; the burst figure says whether 16 KB holds it. If not, the next
      step is to hold back the immediate ACK while the queue fills, so JMRI gathers its frames
      into full segments (one receive buffer for ~48 frames instead of one each).
      **Bench, the user, 2026-10-14: the queue size is not the answer.** Boot: 8 of 24. JMRI
      connecting: 18 of 24, the 16 KB queue full again; with the roster read: 14 of 24, full again.
      JMRI sent 64,100 bytes after connecting, the same both times (about 2,100 frames): far more
      than the turnout events, and only 428 of them in the first 5 s, all within 22 s. So no
      queue of a sensible size holds it while CAN carries it, and the 16 KB did no better than 4
      KB (15 and 18). What fills lwIP's buffers is that each frame comes in a segment of its own,
      which the immediate ACK causes. Nothing ran out in these runs.
      Built next (2026-10-14, the user's choice of three): the input queue back to 4 KB (36 KB of
      RAM back); while a client's queue is more than half full the hub holds back its immediate
      ACK for that client (named by its port), so JMRI's Nagle gathers its frames into full
      segments, ~48 to a receive buffer; and `net` shows each client's busiest second instead of
      its first 5 s, and how often the ACK was held back. Outside a backlog the ACK stays
      immediate, so 2026-10-03's firmware upload speed over WiFi stands. Bench: the same runs; the
      receive buffers should fall well below 14-18.
      **Bench, the user, 2026-10-14: no change** -- JMRI connecting 18 of 24, with the roster
      read 17, though the ACK was held back 1,700 and 1,491 times. So the frames were not one to a
      segment. JMRI's busiest second was 25-30 KB (about what CAN carries, ~1,000 frames a second),
      the 64 KB arrives faster than that, and while the hub is behind lwIP holds a full TCP window
      of it: 11,680 bytes (TCP_WND, the core's) in 17-18 buffers is about 650 bytes, ~20 frames, a
      segment. Neither the queue's size nor the ACK's timing changes how much one window takes,
      so during a burst larger than CAN can carry, one JMRI connection costs about 18 of the 24
      buffers. Since the first fix no run has run out (worst 18), the roster read included.
      **Closed 2026-10-14 (the user's choice):** the ACK hold-back taken out again (no effect;
      the hub acknowledges at once as on 2026-10-03); the 4 KB input queue, 512 bytes a pass and
      `net`'s queue and busiest-second figures kept. And the roster read waits out a new hub
      client's burst (`CallbacksHub_wifi_settling()`, jmri_link.cpp): at least 10 s after a
      client connects, then until the hub has been caught up for 3 s, at most 60 s; a [Roster]
      press waits too, and the console says so. That is the one overlap seen to run them out:
      JMRI starting up connects to the hub and announces its web server at once, so the first
      roster read began inside its burst. What remains: a JMRI connect burst takes about 18 of
      the 24 buffers, and another large transfer at that moment could still take the rest
      briefly; TCP sends again, nothing is lost. Not yet on the bench: the wait itself.
      **Bench, the user, 2026-10-14: the wait did not engage.** JMRI connecting alone: 14 of 24;
      then JMRI connecting and [Roster]: 24 of 24 again, with no "waiting" line on the console.
      Most likely [Roster] came more than 10 s after JMRI connected and before its burst began:
      the burst starts when JMRI's own start-up reaches it, not at a fixed time after the
      connection (in all runs it was done within 22-36 s). And the roster reader is not the lever:
      any transfer into the station from a faster sender fills the window offered (8-9 buffers
      for the roster at 512 bytes a pass), so only keeping the two apart helps. Reopened.
      Built next (2026-10-14, the user's choice A): the wait follows the burst itself. After a hub
      client connects, a read waits until the client has had a second with 8 KB or more
      (HUB_BURST_BYTES; JMRI's busiest is 25-30 KB, its everyday traffic far less) and then 3 s
      without another and without the hub being behind; a client that sends no burst is waited
      out for 60 s. The 10 s minimum is gone. Bench: JMRI connecting, [Roster] at once and again
      later in the wait; the console says "waiting", the read follows the burst, and `net`'s
      receive buffers stay at the burst's own (~14-18).
      **Bench, the user, 2026-10-14: passed; closed.** JMRI connecting with [Roster] pressed at
      once: "waiting for the WiFi hub's new connection to settle", the roster read after the burst,
      and a second [Roster] read at once; receive buffers at most 17 of 24 (the burst's own), JMRI's
      busiest second 26,020 bytes, 64,116 in all. What remains is written above: a JMRI connect
      burst takes ~18 of the 24 buffers by itself.
- [x] `BoardSettings.h`: `CS_BOARD_INT_V1` refuses a build that is not for the Pico 2 W
      (`#error` without `PICO_CYW43_SUPPORTED`), since that board is built only with one
      (decision 8). Added 2026-10-14; checked with the compiler's preprocessor on a copy set to
      the integrated board and alt v2: it stops a plain Pico 2 build and lets a Pico 2 W one by.
- [x] 17a: the plain Pico 2 build still compiles, without any of it (2026-10-13).
- [x] 17a, console: `wifi` prints the settings and the link; `wifi ssid` / `wifi pass` with spaces
      and symbols, then the link moves 3 s after the last one; `wifi pass` alone and `wifi ssid`
      alone clear them; a 7-character or 64-character password and a 33-character name are refused
      on the console, nothing stored; `wifi off` / `wifi on` act at once.
- [x] 17a, display: the Settings page's WiFi row on the 7" and the 10.1"; the keyboard types every
      key (letters, capitals, digits, both symbol rows, space), [Del], [Show]/[Hide], a long text
      scrolls with its '<'; a password of 1-7 characters is refused with the hint in red; OK stores
      it and the station joins 3 s later; Cancel and a tab tap store nothing; [Off] [On] act at
      once and follow the Status page's [WiFi]; a change from the console or JMRI's CDI shows on
      the row.
- [x] 17b (2026-10-13, Firefox on a PC): the console says where the page is once WiFi is up;
      `http://lcc-cs-xxxxxx.local/` and the bare address open it; it reads all 70 settings; Phase
      15 still finds JMRI (roster and turnouts loaded), not the station; JMRI's hub connection
      unaffected; no watchdog reset.
- [x] 17b (2026-10-13): each kind of setting changed from the page and seen in JMRI after a
      refresh, and the other way round; the console logs each write with the client's address; a
      WiFi change from the page; [Reboot], [Config defaults], [Factory reset]; two browsers at once;
      a save while JMRI reads CVs on the programming track waits and goes through.
- [x] 17b, the page on an Android phone (Firefox), at the `.local` name and at the address, once
      `http://` was typed: without it, it went to `https://` by itself and could not connect. The
      console now prints the page's address in both forms with `http://`, and the README says to
      type it.
- [x] 17b (2026-10-13, the user: the remaining 17b tests passed): a firmware upload over WiFi
      (with Phase 9's new Flash Size guards in); after [Config defaults] the console's Rx/Tx trace
      is off, and the Settings page's button reads "Debug Messages".
- [x] 17c (2026-10-13): a factory reset → WiFi On → access point; a phone joins it, sets the network, the
      station joins that; Access Point chosen with credentials stored → access point; a station
      that was Off before the update stays Off; JMRI through the access point's hub.
- [x] 17c's Settings row (2026-10-13): [Network Credentials] types both fields and stores them together (one
      reconnect), refuses a 1-7 character password with that field marked, Cancel stores
      nothing; [WiFi] cycles, shows "…, in 3 s", applies once 3 s after the last tap (On → Off
      passing Access Point starts no access point), and at once when the page is left; the 7"
      and the 10.1".
- [x] 17d: a firmware update from the page, PC and Android, at home and through the access point:
      the identity shown beside the station's, the confirmation, the progress, the reboot and the
      new version shown; the main track held off and given back on abort and after a quiet 30 s;
      refused with a file for another product, the other chip (a plain Pico 2 image) or another
      board, by the page and, with the page's check bypassed, by the station; a JMRI upload of the
      wrong file refused at Unfreeze; a web upload while JMRI's runs, and the reverse, refused.
      So far (2026-10-13, the user): with 17d installed, a firmware update from the
      page worked, "very fast". The open tab needed a reload first: it still held 17c's page.
      The page now loads itself again after an update; that worked on the station too.
      2026-10-14, the user: all of it passed, with the image checksum in, and the refusals tried
      with build/fw_test's copies (other chip, board, track hardware, product, no identity) on the
      page, through fw_upload.py with the page bypassed, and through JMRI.
- [x] 17d's setting (2026-10-14, the user: passed): Settings Only hides the upload and `/fw` answers 403; Closed takes the page
      and its mDNS service away, and the page that set it still gets its reply; `web open` brings
      it back; an older image's stray byte reads as Open; `cfgdefaults` keeps it, `factoryreset`
      makes it Open; `check_cdi.py` passes; the Settings page's [Web Page] cycles and applies 3 s
      after the last tap (Closed → Settings Only does not open the page on the way).
- [x] When built: README, and CLAUDE.md's status (2026-10-13).

### Integrated board: Blue/Gold buttons and the reset gesture — DONE, bench-passed on int_v1 2026-11-22 and 2026-11-28 (written 2026-10-10)

The integrated board (KiCad `RPiPico_CS_int_v1`; schematic and PCB updated by the user 2026-10-10,
not ordered) has Blue on gp14 (SW302 through JP310, shared with `DISPLAY_RST`) and Gold on gp15
(SW303 through JP305), so the factory reset gesture of `LCC_NODE_STANDARD.md` §7.2 can run there.
The v3.0 board's buttons are on gp5/gp28, which this node uses for MAIN_nFAULT and SVC_CS.

- `BoardSettings.h`: a board selection, `CS_BOARD_INT_V1` (commented out; the v3.0 board with a
  track daughter card stays the default). With it, `BLUE_BUTTON_PIN` 14, `GOLD_BUTTON_PIN` 15 and
  `CS_HAS_RESET_BUTTONS`; the build stops (`#error`) unless `CS_TRACK_HW_ALT_V2` is selected too.
- The `.ino`: `_check_factory_reset_gesture()` (compiled in only with `CS_HAS_RESET_BUTTONS`) runs
  first thing in `setup()`, before `StatusDisplay_setup()` takes gp14. Blue + Gold held 2 s requests
  the reset; `setup()` then does it right after `ConfigMemHelper_initialize()` with
  `ConfigMemHelper_reset_and_write_default()`, the console's `factoryreset` function: everything
  but the node ID, and boot continues on the defaults with no reboot. The watchdog is not armed
  yet at that point (it waits for both loops), so the hold is safe.
- The gesture's circuit, a button and an LED on the same line, read with the internal pull-up, has
  worked on Turntable's v3.0 board (the user). int_v1's LEDs sit behind 1 kΩ (560 Ω there), so they
  pull the idle level down less.
- Not done for this board yet: `BOARD_HARDWARE_VERSION_STR` (still "3.0"), which `CDI.xml`'s
  `<hardwareVersion>` mirrors. Decide it when the board is adopted, with alt v2's CDI trip-current
  change. **Done 2026-11-22** (`int_v1_bringup.md` B0): the repo selects `CS_BOARD_INT_V1`, and the
  hardware version follows the board, "int_v1" here (the user).
- **Compiled 2026-10-10** (arduino-cli, core 6.2.0, from scratch copies without `sketch.yaml`):
  - default selection, Pico 2: clean, no warnings, 315,724 bytes, the same as before the change
    (the gesture compiles out);
  - `CS_BOARD_INT_V1` + `CS_TRACK_HW_ALT_V2` with alt v2's trip range (9684/8800 mA in
    `config_mem_layout.h` and `CDI.xml`, `check_cdi.py --fix-array`), Pico 2 W: clean, 628,896
    bytes, the gesture linked in;
  - `CS_BOARD_INT_V1` without `CS_TRACK_HW_ALT_V2`: stops at the `#error`, as intended.

Bench, once the board exists:
- [x] Blue + Gold held from power-up: the console shows the request and then "Factory reset done";
      the settings and locomotive list are back to defaults and the node ID is unchanged.
      **2026-11-22** (`int_v1_bringup.md` B1, after the switches were resoldered): settings back to
      defaults, node ID kept. Held 5 s from power-up: the firmware reads the buttons about 2 s in.
- [x] Released before 2 s: cancelled, nothing reset. **Passed 2026-11-28** (the user).
- [x] Blue alone, or Gold alone, held at boot: nothing happens. It matters most for Blue alone: if GP15
      read low under D301's load, Blue alone would reset everything. **Passed 2026-11-28** (the user):
      a normal boot with either, nothing reset.
- [x] The display comes up normally afterwards (gp14 is its reset line). Every boot runs the check
      before gp14 becomes the display's reset, and the display came up through Parts B and C (C3
      passed).

### Integrated board: Pico AGND/ADC_VREF schematic fix — 2026-10-10

Two DRC "shorting items" errors on the Pico's pads 33 and 35 came back after every Update PCB from
Schematic. The cause was on the root sheet: orphan `AGND` and `AREF` global labels, each capped with a
no-connect flag, left over from the daughter card's IO3 header. Through the labels, the flags marked
Pico pins 33 (AGND) and 35 (ADC_VREF) as no-connect, and for a no-connect pin Update PCB gives each
pad with that number its own net. The Pico footprint stacks a through-hole and an SMD pad on every
pin, so the overlapping pads got `AGND`/`AGND_1` and `AREF`/`AREF_1`.

Fixed in the schematics of `RPiPico_CS_int_v1` and `RPiPico_Booster_int_v1` (KiCad README of each):
- the orphan labels and their no-connect flags are removed;
- pin 33 (AGND) is tied to GND (the Pico datasheet allows it; the ADC inputs here are
  ground-referenced);
- pin 35 (ADC_VREF) has a no-connect flag on the pin, like pins 36 and 37 (the Pico filters its own
  ADC reference).

The netlist was checked before and after: no other connection changed. No firmware change.
- [x] In KiCad: Update PCB from Schematic once, then DRC: the two shorts are gone. (The KiCad
      README: DRC 0 errors, 0 unconnected, 2026-10-11, after the supply sheet's update.)

### Integrated board: one supply, LCC injection at 12 V or 15 V — schematic 2026-10-10

The user's decision: one power supply and one ground, 24 V at most. J6 feeds the track, the logic
and LCC injection, as `LCC_NODE_STANDARD.md` §4.1 (Rev 25) has it for a command station. Before,
the logic ran from a separate VEXT jack through two 18 V regulators, and injection put VEXT
straight on the bus.
- A new sheet, Power Supplies:
  - the logic supply comes from VM through a ferrite;
  - an LMR33630B makes the 5 V (3.8–36 V in) and replaces IC306;
  - a second LMR33630B makes the injection supply from VM. J401 selects 12.0 V or 14.5 V (never
    over 15 V; no shunt = 12 V), and a diode blocks back-feed from another LCC supply.
- The LCC Node sheet loses:
  - the VEXT jack and its LED;
  - the BUS diodes (the station never takes bus power);
  - the old 5 V regulator.

  The 3.3 V regulator now runs from 5 V, and J303 turns injection on or off.
- ERC: no errors, warnings at or below the old count. Netlist checked. Details, parts and the
  layout to-do are in the KiCad project README.
- No firmware change: the pins are the same. The supply voltage sense on GP28 already reads VM.
- [x] In KiCad: Update PCB from Schematic, place the two regulators, silkscreen (the user,
      2026-10-11). DRC: 0 errors, 0 unconnected. J303 became a 2-pin header; J307 pin 1 is an
      unfused 12/15 V auxiliary tap, which may become test points.
- [x] U402's input capacitors (C408/C407) against pins 1–2, as on U401; the 0.01 mm +5V track
      stub deleted (2026-10-11). DRC: 0 errors, 0 unconnected.
- [x] Bench: both settings of J401, with and without load (12.0 V and 14.5 V). **int_v1, 2026-11-22
      and 2026-11-24:** A3 no load (14.5 V, never over 14.98 V; 12 V with the shunt off), A5 under load
      (12.0 V at 1 A, 14.5 V at 0.8 A, 12 V at 0.5 A at a jack), C2 at the jacks (11.62 V, then 14.6 V).
- [ ] A second LCC supply on the bus with the station off (no back-feed into VM): `int_v1_bringup.md`
      A5's optional item, passed on by the user.

### Phase 18 — CDI reorganization — PLANNED (2026-10-22), near the end

The user's plan (2026-10-22): put the CDI in a clearer order once the features are nearly complete.
It is a breaking change: the layout moves, `EEPROM_VERSION` is bumped, and the first boot writes the
defaults.
- **No migration** of old settings (the user's decision): this is still development, the bench node
  is the only one, and it is set up again by hand.
- **Room to grow** (the user's decision): each top-level segment gets a fixed origin with spare bytes
  after it, and each nested group spare bytes before the next one (the CDI's `offset`). A later
  setting then goes into the spare bytes with no breaking change, as the 2026-09 additions went into
  reserved space.
  - The defaults write the spare bytes as 0. So, as today, a new setting's 0 should be its default or
    out of range, and the sanitizer repairs it on the first boot after the update.
  - `config_mem_t` carries the spare bytes as `reserved_*` arrays, so they read back as 0 over LCC.
  - The EEPROM is 32 KB, so space is no concern. The exact origins and sizes are chosen when this is
    built, sized for what each part may plausibly gain, for example a longer remembered-locomotive
    list or more boosters.

**The new order:**
1. **Node** (origin 0) and **Reset Control** (127), as now. They cannot move: SNIP and ACDI read the
   node name from offset 0.
   - **RailCom Detector** (the user, 2026-11-27; revised 2026-11-28): wherever its segment goes, its
     Detector Event ID's default is the node ID with 0A for its first byte, `.00.00` after it, the same
     rule on the station and the boosters. It takes none of the node's own event IDs, so the
     reorganization need not keep a place in the sequence for it. (Until 2026-11-28: the first event ID
     assigned, `<node ID>.00.00`.)
2. **Command Station**, one segment with nested groups:
   - **Operational Parameters:** behavior after power returns, RailCom presence timeout, Max Active
     Locomotives (today's "Command Station" segment);
   - **Protection:** today's "Short Circuit Protection", plus Phase 16's choice for the station's
     own trip (this district only, the default, or the whole layout);
   - **LCC:** the USB port's role (today's "LCC Hub");
   - **WiFi:** WiFi Off / On / Access Point, network name, password;
   - **Web Page:** Open / Settings Only / Closed (and Phase 20's Web Screen, once it is built);
   - **Meters:** today's "Track Meters" and "Track Meter Sensitivity" merged (reports, supply
     voltage, report interval, current and voltage sensitivity).
3. **Active Locomotives:** the remembered list, as now.
4. **Display and Console:** clock format, console LCC traffic.
5. **DCC Gateway:** mode, pulse time, queue time limit; Phase 19's accessory numbering and refresh
   at track power on (until then in the head of 19b's segment).
6. **Boosters:** Phase 16's segment.
7. **Accessory Map:** Phase 19b's table of named lines. Last, so its line count can grow into the
   free EEPROM without moving anything else.

**Throttle Screen is dropped.** Its 29 settings are not worth it for a convenience throttle. A
locomotive in JMRI's roster still follows the roster's momentary flags. Any other locomotive gets a
fixed rule, today's default: F1 and F2 momentary (bell and horn on most sound decoders), the rest
latching.

**Order with Phase 16:** do this just before Phase 16, or together with it. Boosters and the trip
choice then go straight into their final places, and there is only one breaking change.

**What changes:**
- `CDI.xml`, then `py tools/check_cdi.py --fix-array`.
- `config_mem_layout.h` and `config_mem_t` rewritten, as structs that mirror the groups. Code
  elsewhere uses the `CSCFG_*` constants and the accessors, so it follows mostly by itself.
- `check_cdi.py`'s list of element paths rewritten for the new layout; it is the check that a byte
  is not off.
- `config_mem_helper.cpp`: the repairs for images from before each segment existed ("no ... stored yet
  -- defaults written") go: any image whose `EEPROM_VERSION` differs gets the defaults. The range
  sanitizers stay. They catch a tool that ignores `<min>`/`<max>`, and they are how a setting added
  later in the spare bytes gets its default.
- The throttle page: the fixed F1/F2 rule instead of `ConfigMemHelper_function_momentary()`.
- The station's web page needs nothing. It draws its form from the CDI, nested groups and `offset`s
  included (`walk()` in `web/index.html`, checked 2026-10-22). JMRI shows nested groups as nested
  panels.
- `cfgdefaults` keeps the same things as now (node name, remembered locomotives, WiFi, USB port, Web
  Page), from their new places, and Phase 19's accessory map.

**Afterwards:** set up the bench node again: name, WiFi, and any settings that were not defaults. A
JMRI backup of the CDI saved before this phase will not restore onto the new layout.

### Phase 19 — DCC accessory enhancements — 19a-19c DONE, bench-passed 2026-10-23; 19d planned (planned 2026-10-22)

The user's plan (2026-10-22): build on the DCC gateway (Phase 10) with a way to send accessory
commands from the screen and a map from any LCC event to a DCC accessory. **Order:** 19a first (no
CDI change), then 19b and 19c together, then 19d only if wanted.

The map's idea comes from RR-CirKits' LCC-LocoNet Gateway (manual rev a.2, firmware B6b). It has
1024 lines, each a name, a LocoNet address, a message type and two event IDs the user chooses. Its
Special Interrogate has every LocoNet device report its state again. LocoNet itself is not wanted.

**Numbering, for all of Phase 19.** The station counts as OpenMRN does (Phase 10): basic accessory n
is output n - 1, and an extended accessory's number is its packet address. In NMRA/JMRI numbering,
both kinds are the wire's address minus 3:
- JMRI DCC turnout 1 is output 4, which is our accessory 5;
- extended user address 1 is packet address 4.
The screen shows and takes either (19a's toggle). The events never change.

#### 19a — Accessory keypad (screen only) — BUILT 2026-10-22; bench-passed 2026-10-23 (no signal decoder to show an aspect)

**Built 2026-10-22**, as planned below:
- `src/display/page_accy_keypad.cpp` (`PageAccyKeypad`):
  - the header has [Basic | Extended], [LCC # | JMRI #] and the cross (top right, as on the
    Settings page);
  - the Program page's keys, in the same place, and a number field (and an aspect field for
    Extended), the selected one framed in yellow;
  - beside them, the number both ways, the board and port, and the well-known LCC events;
  - [Closed] / [Thrown] or [Send], and a result line.

  Switching the numbering converts the number typed, so the same decoder stays selected.
- The Turnouts page: [Keypad] in the title row (x 440), and a line about it under the empty-list
  messages.
- `callbacks_accessory.*`:
  - `_enqueue()`, shared by the event handler and the keypad;
  - `CallbacksAccessory_screen_command()` / `_screen_extended()` (Core 0; logged as
    "Keypad: ...", with the packet's bytes for an extended one);
  - `CallbacksAccessory_basic_event()` / `_extended_event()` for the page;
  - `accy` counts "from the keypad".
- **Compiled 2026-10-22** (arduino-cli, core 6.3.0, `--warnings all`; none from the files
  touched):
  - Pico 2 W: 675,648 bytes flash, 322,644 RAM (the commit before: 671,752 and 322,544);
  - plain Pico 2: 328,604 and 217,148.

  No interrupt code was touched.

**As planned:**
- **The page:** a [Keypad] button on the Turnouts page opens a keypad page (`DisplayUi_open()`, the
  way Settings and Locomotives are opened).
  - **Basic:** an accessory number, then [Closed] or [Thrown].
  - **Extended:** an address and an aspect (0-255), then [Send].
- **Numbering toggle:** [LCC #] / [JMRI #], LCC by default. The page shows each command in both,
  for example "Accessory 5 = JMRI DCC turnout 1". The choice lasts until the next reboot, until
  19b's segment holds its default.
- **The command path.** The display runs on Core 0, so the keypad pushes into the gateway's
  Core 0 -> Core 1 ring:
  - the enqueue in `CallbacksAccessory_on_consumed_event_pcer()` becomes a function of its own;
  - the gateway's mode and the queue rule stay in the event handler.
  The pulse time's off packet follows as for an LCC event. The console's `accy` runs on Core 1 and
  calls `_carry_out()` directly; it stays as it is.
- **Like the console:** it works whatever the gateway's mode. With the main track off a command is
  refused, with a message on the page, and not queued.
- It also covers decoders that learn their address from a command, such as the Switch-It.
- On a plain Pico 2 build, the Turnouts page only says that JMRI's turnouts need the Pico 2 W. The
  keypad gives it a use there.

**Bench (19a):**
1. `5` [Closed] / [Thrown] throws the Switch-It, as `accy 5 c|t` does.
2. [JMRI #] `1` throws the same decoder.
3. Extended, address `4`, aspect `5`, [Send]: the console prints `[DCC 81 71 05 F5]` (Phase 10's
   table).
4. With the main track off, a command is refused with a message, and nothing is queued.

**Bench, the user, 2026-10-23: 19a passes, checks 1-4.** Check 3 passed on the console's printed
bytes; no decoder has shown the aspect, since there is no signal decoder on the bench (as for Phase
10's extended accessories).

#### 19b — Accessory Map (CDI) — BUILT 2026-10-22; bench-passed 2026-10-23

**Built 2026-10-22**, with the user's four decisions (end of this phase) and these changes from the
plan below:
- **A line is 38 bytes, with no spare bytes of its own.** A CDI `offset` skips bytes before an
  element, so a repeated group cannot end in spare bytes; the 6 spare bytes are in the head. The map
  is 8 + 64 x 38 = 2,440 bytes, at 320-2759.
- **For a turnout the two events have fixed meanings**, as on the LCC-LocoNet Gateway: Event A
  closes, Event B throws. Only a signal has a value per event (Aspect A, Aspect B).
- **The station's own reports reach its own consumers** (`CallbacksAccyMap_own_report()`). It never
  hears them, so whatever it sends is handed to its DCC gateway, its JMRI turnout list and the map's
  other lines: a line's event, and a JMRI turnout tapped on the Turnouts page. Before, a JMRI turnout
  on the well-known DCC accessory events, tapped on the Turnouts page, sent its event, and this
  station's own gateway never moved the decoder.
- `CSCFG_SPACE_HIGHEST_ADDRESS` 511 -> 4095, clear of the map's last byte.
- `check_cdi.py` follows the CDI's `offset` (once before a replicated group, as JMRI and the web
  page read it), and checks every line's elements and the map's choices.
- Reset Control's CDI text: this node creates no event IDs of its own (the map holds only the ones it
  is given), so both clearing choices clear the map too.
- The keypad (19a) now starts from the head's Keypad Numbering, at its first visit after a boot.

Where it is:
- `CDI.xml` (segment "Accessory Map"), `config_mem_layout.h` (`CSCFG_*MAP*`);
- `config_mem_helper.*`:
  - the struct;
  - `_sanitize_map()`, at boot for every line, after a write for the head and the lines it touched,
    written back for those only;
  - `cfgdefaults` keeps the lines (layout data);
  - `ConfigMemHelper_map_line()`, `_write_map_line()`;
- `callbacks_accy_map.*` (new): matching, state, refresh, learn, the station's own reports, and the
  console's `accy map` and `accy map <line> a|b`;
- `callbacks_accessory.*`: each ring entry carries an off packet rule; `CallbacksAccessory_map_lcc()`
  (the LCC rules) and `_map_screen()` (the keypad's); every command heard or taken on Core 0 is noted
  for the map (`CallbacksAccyMap_note()`);
- `callbacks_turnouts.cpp` (its own reports through `CallbacksAccyMap_own_report()`) and the sketch
  (one `on_pc_event_report` hook for both; `CallbacksAccyMap_run()` in `loop()`).

**As planned:**

- **A new CDI segment, "Accessory Map".** It is appended after Web Page at origin 320, so no byte
  moves and `EEPROM_VERSION` is not bumped. Phase 18 then puts it in its final place (its item 7).
  - **Head:** accessory numbering (the default for 19a's toggle), refresh at track power on (19c, off
    by default), and spare bytes.
  - **64 lines**, about 40 bytes each: about 2.6 KB of the EEPROM's 32 KB. Each line has:
    - a name, 16 bytes;
    - a kind: unused (the default), basic or extended;
    - an accessory number (basic) or address (extended), 2 bytes;
    - event A and its value, then event B and its value, 8 + 1 bytes each. A value is closed or
      thrown for a basic accessory, and an aspect for an extended one;
    - the off packet: as the gateway's mode, always or never (twin-coil versus stall-motor
      machines);
    - spare bytes.
  - An event of all zeros is unset.
- **What it is for:** a producer's own events drive a DCC decoder, and nothing has to be re-taught
  the well-known events. Examples: a Tower-LCC button, a Signal LCC's aspect events, or a JMRI
  turnout or Logix with its own events. The well-known events keep working as they do. A line and
  a well-known event may drive the same accessory.
- **Matching:**
  - the station uses `on_pc_event_report`, which the library calls for every PC Event Report,
    registered or not, as the Turnouts page does (Phase 15, open point 2);
  - only the command station node's copy counts;
  - each event is compared against config memory's RAM image (`ConfigMemHelper_config_data`), so
    there is no EEPROM traffic;
  - a match goes through the gateway's ring, with its mode and queue time limit.
- **Not registered as consumers.** So the station does not answer Identify Consumers for these
  events, and JMRI does not list it as their user. Registering them is not worth it: the library
  keeps the event lists in every one of the 33 nodes in the pool, at 16 bytes per event. That is
  128 events x 16 x 33, about 66 KB of the Pico 2 W build's ~230 KB free (as last measured, Phase
  15).
- **The station's own commands:** when the screen or the console commands a line, the station also
  sends the line's event (A or B) as a PC Event Report from the command station node, so JMRI and
  panels follow. A node never hears its own report, so the station queues the packet itself as well.
- **State:** each line's last value, sent or heard, is kept in RAM and is unknown after a boot. It
  is set by the line's own events or by the well-known event for the same accessory. DCC has no
  feedback.
- **`cfgdefaults` keeps the map**, as it keeps the remembered locomotives, because it is layout
  data; `factoryreset` clears it. This is proposed, and CLAUDE.md's list follows when it is built.
- **Console:** `accy map` lists the lines in use; `accy map <line> a|b` commands one.
- **Build notes:**
  - run `py tools/check_cdi.py --fix-array`, after extending its element paths for the new segment;
  - `_write_defaults_to_storage()` keeps a whole `config_mem_t` on the stack (`check`) for its
    read-back. At about 2.9 KB, it moves off the stack, as `keep` already is;
  - the sanitizer: a kind byte out of range becomes unused, since an EEPROM from before reads
    whatever was there. A value out of range for its kind is cleared;
  - the web page needs nothing, because it draws the segment from the CDI.

**Bench (19b):**
1. A line with events sent from JMRI's "Send CAN frame" tool, or from a Tower-LCC button: A closes
   the Switch-It and B throws it.
2. With the gateway's mode off, mapped events are ignored too. With the main track off, they are
   queued, then sent or dropped by the limit.
3. A JMRI turnout with the line's two events follows a command given on the console.
4. `check_cdi.py` passes; JMRI's CDI and the web page show the segment; the first boot after the
   update reads every line as unused.
5. (Added at the build.) A JMRI turnout on the well-known events for the Switch-It's accessory,
   tapped on the Turnouts page's JMRI view, throws the Switch-It.
6. (Added at the build.) Two lines listening for the same event both act when one of them is sent
   from the screen.
7. (Added at the build.) `cfgdefaults` keeps the lines; `factoryreset` clears them.

**Bench, the user, 2026-10-23: 19b passes, checks 1-7.**

#### 19c — The map on the screen — BUILT 2026-10-22; bench-passed 2026-10-23

**Built 2026-10-22**, with these changes from the plan below:
- **The Turnouts page:**
  - `[JMRI | Station]` in the title row. Until it is tapped, the page opens on JMRI when JMRI's
    list holds a turnout, on Station otherwise (JMRI's list loads some time after a boot).
  - The Station view has 20 lines to a page (4 x 5), over a row of [Edit], [New line] and
    [Refresh], with a line of text for the result.
  - While [Edit] is on (the lines framed in yellow), a tap opens the editor. [New line] opens it on
    the first unused line.
- **The editor (`src/display/page_accy_edit.cpp`):**
  - its own keys, on the right, for the number and a signal's two aspects;
  - per event, [Learn] and [None]. The editor's [Save] / [Cancel] stand in for a separate
    OK/Cancel of a learned event, which waits in the draft until saved;
  - [Clear line] stores at once, after a Yes/No dialog.
- **Refresh:** one command every 250 ms through the keypad's rule. It stops when the main track goes
  off, and sends no events.

**Compiled 2026-10-22, 19b and 19c together** (arduino-cli, core 6.3.0, `--warnings all`; none from
the files touched; `check_cdi.py` passes):
- Pico 2 W: 691,128 bytes flash, 330,756 RAM (19a: 675,648 and 322,644). About 7.6 KB of the RAM
  is the map three times: the image, and `cfgdefaults`' and the defaults' read-back copies, which are
  static;
- plain Pico 2: 346,924 and 225,732 (19a: 328,604 and 217,148).

No interrupt code was touched.

**As planned:**

- **Buttons:** the lines in use appear on the Turnouts page as named buttons, with JMRI's turnouts
  and in the same colors: green closed, brown thrown, grey unknown. An extended line shows its
  aspect. A tap sends the other of the line's two values.
- **Editing**, on a page opened with `DisplayUi_open()`:
  - the name with the keyboard (`DisplayUi_keyboard()`), the kind, the number with 19a's keypad,
    the values, the off packet, and [Clear];
  - **[Learn A] / [Learn B]:** the next PC Event Report heard on the bus goes into that event. It
    is shown for [OK] or [Cancel] before it is saved. The event hook only stores it, and the page
    shows it from its `run()`, since a page never draws from a callback. The fast clock's events
    are skipped: they arrive every fast minute;
  - saves go through `ConfigMemHelper_config_mem_write()`, the path a CDI write takes (a line fits
    in one 64-byte write), so JMRI and the web page show the same.
- **[Refresh]:** sends every line's known value again (the idea of the Gateway's Special
  Interrogate). It is paced so a capacitor discharge unit can recharge. The head's setting does the
  same at every track power on.

**Bench (19c):**
1. Learn takes a panel button's event; Cancel leaves the line as it was; no clock event is taken.
2. An edit on the screen shows in JMRI's CDI after Refresh All, and an edit in JMRI shows on the
   screen.
3. [Refresh] sends the known values again and skips the unknown ones.
4. (Added at the build.) [New line], [Edit] and [Clear line]; the keyboard opens the editor again
   with the draft as it was; a plain Pico 2 build opens the Turnouts page on Station.

**Bench, the user, 2026-10-23: 19c passes, checks 1-4.**

#### 19d — Later, only if wanted

- **Routes:** one event or button sends a list of accessory commands, spaced for a capacitor
  discharge unit. JMRI already does routes, so this helps mainly without JMRI. Its bench check needs
  what Phase 10's deferred route test (test 6) needs: more equipment than the bench has.
- **Accessory decoder CVs on the main.** OpenDccCLib builds the basic and extended accessory
  ops-mode CV write, verify and bit packets
  (`DccApplicationCommandStationPacket_load_accessory_*_cv_*`), so the Program page could get an
  accessory mode. It would only write: there is no read-back.
  Check when it is built whether `callbacks_dcc_cv.*`'s POM path can carry these packets.

**Decided by the user (2026-10-22)**, the four that were open:
1. 64 lines.
2. The Turnouts page gets a [JMRI | Station] switch, not one list mixing both.
3. The map's Number field is always in LCC numbering, and the CDI's description says so (the CDI
   cannot convert numbers).
4. A refresh sends one command every 250 ms, until routes bring a setting for it.

### Phase 20 — The display on the web page — DONE: 20a, 20b and 20c bench-passed 2026-11-05 (planned 2026-11-03)

The user's request (2026-11-02, planned 2026-11-03): the display's output on a web page the station
hosts. Every page of the display, live, in a browser, beside the panel and not instead of it. Pico 2
W build only, like Phase 17. A headless station gets a screen it does not have today (20c).

**Why the station sends drawing commands, not pixels** (from the code and the build's map):
- A screen is 1024 x 600 x 2 = 1.2 MB. The chip has 512 KB of RAM, about 189 KB of it free, so the
  station cannot hold a copy of the screen.
- Reading the panel back takes 32 SPI bits per pixel (`_readMemPixel()`): about 1 s per screen at
  20 MHz, all on Core 0, which also runs CAN and WiFi. A headless station has no panel to read.
- HTML pages of their own, fed by JSON, would suit a phone best and let each viewer pick a page. But
  about 6,800 lines of page code would exist twice, and every later display change is made twice.
- The pages make only 17 different display calls and none reads a pixel back, so they can be
  replayed on a browser's canvas. A page should come to a few KB (an estimate until 20a measures it).

**Choices this plan assumes, for the user to confirm or change:**
1. One shared screen. The browser shows the page the panel shows, and a tab tapped in the browser
   changes the panel too. Viewers cannot pick their own page: pages hold one copy of their state.
2. View only by default. A new CDI setting, Web Screen: View Only (the default) / View and Touch /
   Off (20b). Touch means track power and throttles from the browser, with no login, the same
   exposure as the hub's port (Phase 17c).
3. The panel wins. A finger on the panel takes over from a browser's; among browsers, the first
   finger down keeps it until it lifts.
4. One web page with two tabs, Settings and Screen (the user, 2026-11-03): the screen is part of
   `web/index.html`, not a page of its own. `/` opens on Settings as it does today, and `/#screen` opens
   straight on the screen, so a phone can bookmark it. The CDI fields are read when Settings is first
   shown, so the screen does not wait for them, and the screen is asked for only while its tab shows,
   so it does not compete with a CDI read or a firmware upload from that tab.
5. A headless station gets it too (20c, last).

**Build order:** 20a, 20b, 20c. Nothing waits on hardware. A page added later (Phase 16's Boosters)
needs nothing here unless it uses a new display call.

**Where it stands (2026-11-05):** 20a is bench-passed: all its checks below. Web Page Closed and back
failed, then passed once fixed (see that check, which also holds one reboot failure that did not come
back). Before the bench (2026-11-03), the page was tried in a browser against a stand-in for the
station, written for the purpose and not kept. 20b (built 2026-11-05, the user: "do 20b") is
bench-passed the same day: all its checks below, after a stand-in run before the bench. 20c (built
2026-11-05, the user: "do 20c") is bench-passed the same day.

#### 20a — The screen in a browser, view only

**The wrapper** (`DisplayUi_Canvas`, in `display_ui.h`; the encoder and its ring in a new
`src/display/screen_mirror.*`). `DisplayUi_tft()` returns it instead of the library's object, so the
68 lines `RPiPico_RA8876 &tft = DisplayUi_tft();` change their type and nothing else.
- It has exactly the 17 calls the pages use: `setTextColor`, `setTextDatum`, `setTextPadding`,
  `textWidth`, `drawString`, `fillRect`, `drawRect`, `drawFastHLine`, `fillTriangle`,
  `fillSmoothCircle`, `drawSmoothArc`, `drawWideLine`, `scrollRect`, `setDrawPage`, `showPage`,
  `beginComposite`, `endComposite`.
- Each forwards to the panel and, while someone is watching, adds one command to the ring. A page
  that uses any other call does not compile until the call is added at both ends, so the mirror
  cannot silently miss one.
- `StatusDisplay_setup()` keeps the library's object for `init()`, `setRotation()`, `setLogOutput()`,
  `panelFound()` and `fillScreen()`. RPiPico-RA8876 itself does not change.
- A plain Pico 2 build's wrapper only forwards: no ring, no commands.

**The ring.** 16 KB of static RAM on Core 0, one command per call in the order made: an opcode, then
16-bit coordinates and RGB565 colors, and a string with its length (`fillRect` 12 bytes, `drawString`
18 plus its text). With no request for 3 s it stops recording, and a draw call then costs one
check. Its position is a running byte count, moved on past anything still valid when recording stops,
so a browser's old position is always seen as too old.

**The requests** (`callbacks_web.cpp`, on its existing keep-alive connections and send pacing):
- `GET /draw?since=N`: a short head (where to ask from next, a start-over flag, the screen's size,
  which `int_v1`'s panel may change), then the commands from N, whole commands only, at most
  2 x TCP_MSS (2,920 bytes, the server's piece per pass). Empty if nothing is new.
- The reply is copied into one shared buffer, because the ring can move on while a reply is still
  going out. A request that finds the buffer busy gets 503, and the page asks again.
- The browser asks again at once after a reply with commands, otherwise after 150 ms. No WebSocket:
  it needs nothing the server does not have, and Firefox has `fetch` over plain `http://`.
- It is served with the Web Page setting Open or Settings Only. Closed stops the server, as today.
- `/info` adds `"screen"`: whether this station has a screen to show. The Screen tab appears only if so.

**Starting over.** With no `since`, or one older than the ring holds, the reply says start over and
the shell repaints. That is also how a browser that fell behind recovers. A repaint is asked for at
most once per 2 s, so a browser that cannot keep up does not keep the panel redrawing.

**The repaint** (`StatusDisplay.cpp`, under the programming track's bus rule like all drawing). It
draws the page on the hidden screen and shows it, as a tab change does, so the panel shows no flicker.
Two things stop it from simply being `_show_page()` (checked 2026-11-03, reading each `_enter()`):
- `_show_page()` clears `_dragging`, and then a finger's lift never calls `release()`: a momentary
  function held on the panel would stick on. `_repaint()` keeps `_dragging`.
- Some `enter()`s close what is open. `DisplayUi_repainting()` says this is a repaint, and those
  pages keep their state and draw it again:
  - Throttle: `_view` stays, and a repaint in `VIEW_SELECT` calls `_draw_select_view()` (not
    `_open_select()`, which clears the digits typed).
  - Program: `_view` stays, and `VIEW_EDIT`'s drawing moves out of the function that opens it, with
    its title kept.
  - Settings and Locomotives: `_confirm` stays, and the dialog is drawn again after the page.
  - Console: `_drag` stays. Keyboard and the others: `_entered_ms` stays, so a tap is not ignored.
  - Status, Turnouts, the keypad and the line editor need nothing (the editor's `_dirty_all` already
    draws its dialog).

**The page** (the Screen tab of `web/index.html`, the only web page, built as before):
- A `<canvas>` of the screen's size, scaled by CSS to the window, and one off-screen canvas for each
  of the station's drawing pages (the two screens and the composite page). Every command maps to one
  canvas operation.
- **No fonts are sent: the text is the browser's own (the user, 2026-11-03).** The station measures
  text with its own font widths, and 16 `textWidth()` calls decide what fits and where the next thing
  goes. So each string carries the box the station worked out (left, top, width, height), and the
  browser fills that box and squeezes its own font to the width if it would overrun (`fillText()`'s
  `maxWidth`). Every position matches the panel; only the letter shapes differ. Datum and padding are
  worked out on the station, from the library's `drawString()`, so the page has no copy of that logic.
- The Console's `ROM_FONT_16` becomes a browser monospace font: columns line up as on the panel.
- Canvas anti-aliasing draws the circles and arcs, so their edge pixels may differ; positions do not.
- A failed request shows "Reconnecting..." and keeps trying. A hidden tab stops asking
  (`visibilitychange`) and starts over when shown.

**Also:**
- `tools/build_web.py` does not change; there is still one page.
- The console's `web` adds: whether anyone is watching, requests and bytes sent, repaints, the last
  page drawn and the largest with their sizes, how far behind a browser has been, and how often one
  fell off the ring.
- `callbacks_web.h`'s header gets the new requests. `CLAUDE.md` is updated when this is built.

**Checks (20a):**
- [x] Plain Pico 2 and Pico 2 W builds compile, and `py tools/build_web.py` passes (2026-11-03).
- [x] No browser open: the panel works as before, and `web` shows nothing recorded.
- [x] `/` still opens on Settings and works as before: saving, the commands, a firmware upload. The
      Screen tab, and `/#screen` opened directly, which reads no CDI field until Settings is tapped.
- [x] Firefox on the PC, beside the panel: Status; Throttle and its picker; Turnouts (JMRI, Station,
      keypad, line editor); Program and its editor; Console (scrolling, scroll bar); Settings;
      Locomotives; the keyboard. Same layout, same text in the same place.
- [x] Changes follow within about 200 ms: track current, fast clock, a function, a page change.
- [x] Joining disturbs nothing. Open a browser during each of: the Throttle picker with digits typed;
      Program's editor; a Settings dialog; a finger holding a momentary function, which must still
      release on lift.
- [x] `web`: each page's repaint size, and the high-water mark. This settles the ring's 16 KB: a
      repaint larger than the ring could never catch up.
- [x] Text: nothing overruns its button or the next item in Firefox on the PC and on Android, and
      the browser's font sizes look right beside the panel (they are a guess until seen).
- [x] Firefox on Android, by address and by `.local` (type the `http://`): it fits, and it starts over
      and matches after going to the background and back. (The user ticked the checks to here, 2026-11-05.)
- [x] WiFi off and on, a station reboot, Web Page Closed and back: the page says so and recovers.
      **Failed, 2026-11-05:** Web Page Closed and back disconnected the browsers, as it should, and the
      site did not come back. The cause below comes from reading the code; `net` on the station was
      not looked at.
      - lwIP here has no SO_REUSE, so `tcp_bind()` refuses port 80 while any connection on it remains,
        and one the station closed stays in TIME_WAIT for 2 minutes. `WiFiServer::begin()` says nothing
        when the bind fails, and `_start()` then counted itself as listening and never tried again.
      - `WiFiServer` keeps connections it accepted and nobody took when it stops. Each holds the port
        and one of lwIP's 5 connections, and a browser's request waits on it unanswered. The page's
        `/draw` had no time limit, so it could wait there for minutes.
      - The code is Phase 17d's. Re-opening within 2 minutes of closing a connection would always have
        failed; a Screen tab keeps a connection open, so now it happens every time.
      - Fix, in `src/net_listen.*`: `NetListen_stop()` drops what the
        server accepted and nobody took; `NetListen_start()` aborts what is left on the port before
        binding, and says whether it worked. The web server tries again every second if not; the page
        gives up a `/draw` after 5 s. Tried on the stand-in only: a hung request, then recovery.
      - The hub's port had the same unchecked `begin()`, though it was never seen to fail on the bench,
        so it uses the same two functions and retries the same way (the user, 2026-11-05). So this check
        also covers the hub: JMRI connects again over WiFi after WiFi off and on.
      - **Re-test on that build, 2026-11-05:** Web Page Closed and back, and WiFi off and on, passed.
      - **One reboot failure, not reproduced, cause unknown:** in that re-test the PC's Firefox stayed on
        "Reconnecting..." on the Screen tab while Android's recovered. The page still worked: Settings,
        then its Reload button, read the station as usual. It did not come back in three more tries:
        - the user's own Firefox, in a newly opened tab, recovered after a reboot;
        - two headless Firefoxes on the real station, by address and by `.local`, were back within about
          2 s of the station's 9 s outage, on the logged requests. JMRI answered the roster read, but its
          hub connection was not live (found later, see the next check), so this run had no connect burst
          from JMRI and does not rule that out;
        - real Firefox against the stand-in recovered in 0.5 s, with connections refused and with requests
          left hanging.
        The failing tab may have been open since before the last firmware load, and so running the page
        without the 5 s limit on `/draw`; that was not confirmed.
      - So the note now says for how long and why (the user, 2026-11-05), where "Reconnecting..." covered
        every case: `Not updating for 34 s:` then `no answer from the station`, `cannot reach the station
        (...)`, `connected, waiting for the station to draw`, `connected, but the station is busy`, or
        `could not draw what the station sent (...)`, which also goes to the browser's console. Each was
        checked in real Firefox against the stand-in, and on the station through a reboot (2026-11-05, the
        user). If this happens again, the note says which it is.
- [x] The access point works too (the user, 2026-11-05).
- [x] JMRI on WiFi, a viewer, a second browser saving settings, and [Roster], then `net`: connections
      at most 5, JMRI not cut off, TCP data held at most 4 segments. A viewer takes one connection of
      5, and everyday use peaked at 4 (2026-10-14). If it is too tight, the core's "IPv4 Only - 32K"
      stack doubles lwIP's sizes (seen on the plain Pico's entry in `boards.txt`; check the Pico 2 W's).
      **First run, 2026-11-05, does not count:** `net` showed most 3 connections, 5840 bytes held (4
      segments, the limit), 9 of 24 receive buffers, the heap's largest block at least 8616, and the C
      heap at 145176. But it listed no hub connection and the hub's input queue had most 0, so JMRI was
      not connected. To run again with a `hub` line in `net`, and a viewer open when it is printed.
      **Found on the way:** the PC still showed JMRI's socket as ESTABLISHED (port 53876, the same one
      as before a reboot), with no such connection on the station. So a station reboot can leave JMRI
      holding a dead connection it does not notice while it sends nothing. Minutes later it was on a new
      port (56871), connected 16 s before the next `net`; what prompted that is not known.
      **Second run, 2026-11-05, with JMRI restarted after `net reset`:** its burst was 64,564 bytes, busiest
      second 25,452, as in October; the hub's input queue reached 4096 of 4096; receive buffers most 16 of
      24; connections most 3 of 5; TCP data held most 256 bytes. JMRI stayed connected, a setting saved
      from a second browser, and the roster (41 locomotives) and turnouts (64) read. But no viewer was
      active: no `web` connection but a closed one, and too little data held for a repaint.
      **Third run, 2026-11-05, passed, with a viewer on throughout:** connections most 4 of 5, receive
      buffers most 17 of 24, TCP send segments most 9 of 32, the heap's largest block at least 13236, C
      heap 144984 at least. JMRI stayed connected through its burst (64,572 bytes, busiest second 27,616)
      and the roster and turnouts read twice. The viewer, logging every request for 4 minutes, had no
      failure and no note, its slowest request 145 ms, about 6 requests a second throughout: JMRI's burst
      does not stall a viewer that is already connected. TCP data held was only 339 bytes, since no
      repaint fell in this window (5840, the limit, in an earlier window). A viewer connecting during the
      burst was not tried, so this does not settle the one reboot failure above.
- [x] The Console page with Debug Messages on and busy CAN: at most one repaint per 2 s, and the panel
      and JMRI stay responsive. Passed, 2026-11-05, through JMRI's whole connect burst with every frame on
      the console (about 2,000 lines): no repaint at all (6 since boot, before and after), no browser off
      the end of the ring, at most 3611 bytes behind, 76 KB sent to the viewer, no reply cut off, and the
      panel and JMRI kept up (the user). The largest page so far is Program at 3611 bytes, about a fifth
      of the ring, so 16 KB is enough.
- [x] Programming track with a viewer open: 20 CV reads and writes, from JMRI and the Program page,
      with no failures. The display pauses during an ACK as always, but the polling's WiFi traffic does
      not, and that is new.
      **First run, 2026-11-05:** 38 reads and writes in a row were clean, with the viewer on throughout
      (`web`: 15445 requests, none cut off, at most 6721 bytes behind, off the end 0 times). Then writing
      CV 8 = 151 (its own value, an ESU decoder) from the Program page failed to verify, and every operation
      after it answered "no locomotive detected", from JMRI and the panel, until [Programming] on the
      Status page turned the track off and on. That cycles the decoder's power and restarts the station's
      service track, so it does not say which side had stopped.
      It repeats every time, and the decoder keeps its settings. CV 7 was no test: this decoder accepted
      the write of its own value. From the code, the decoder looks the likelier: the station treats a write
      to CV 8 like any other, except for skipping its CV 8 probe, and the verify that failed was of the
      value CV 8 really holds, which this decoder answers when it is read. Not proved.
      **Settled the same day: the decoder is what stops.** With the locomotive lifted off the track, the CV
      8 write failed as before; with it put back, CV 1 read at once, without [Programming]. That is the
      station's same path, with a decoder that never heard the write, so the station does not stick. Passed
      on the 38 clean operations. Whether the Screen tab was closed for the repeat through the (other CV)
      row was not noted, so a viewer's having no effect on the CV 8 failure itself was not tested apart.
      Since then CV 8 is read only on the Program page (the user), like CV 7; the (other CV) row can
      still write it, for a reset on purpose. And after a write to CV 8 from LCC or the panel the station
      cycles the track's power itself (the user): on for 2 s in case it was a factory reset, off for 1 s,
      and the next request waits that out, then powers it and waits its usual second. Bench-passed
      2026-11-05 (the user): a CV 8 write, then a read of CV 1 with nothing touched, from the panel and from
      JMRI; the CV 8 row's Write greyed out. A factory reset (CV 8 = 8) was not tried, so whether 2 s is
      long enough for one is not known.
- [x] DCC on the scope with a viewer open and the Console scrolling: '1' halves still 57.8-58.2 µs.
      **2026-11-05, with the Console page scrolling through JMRI's connect burst (`20a6.csv`, `20a7.csv`, 400
      ms at 20 µs a point, the 40 ms/div timebase):** 7577 '1' halves 57.84-58.22 µs, median 58.01; 2508 '0'
      halves 115.80-116.17 µs; a '1' bit's halves within 0.32 µs; every edge within 0.63 µs of the 58 µs
      grid; 111 packets with good checksums, none bad; all inside S-9.1. Measured the same way, the records
      from before a viewer existed are no better: `early_noload.csv` '1' halves 57.76-58.18 µs, `early_8A.csv`
      57.68-58.24 µs. (`20a1.csv` and `20a2.csv`, 40 ms at 2 µs a point, hold too few to count: 57.91-58.10 µs.)
      `web` shows 960 requests over the run. Its last line says "not being watched" only because the tab
      was left afterwards, to move the files; it was showing during both records (the user). Passed.
      The method matters at 20 µs a point: an edge is placed from the levels of the two points around its
      0 V crossing. Treating a point within 20% of a rail as settled gave a false 55.9-60 µs.
- [x] A viewer open for an hour: no watchdog reset, and the C heap (`net`) does not fall.
      **2026-11-05, 14:03-15:08, two viewers:** a headless Firefox on `/#screen` (a throwaway profile,
      logging every request), and the user's own Screen tab on the PC, with the panel's pages changed
      now and then. The C heap was 144,576 bytes free before and after, and that was also its least
      since boot. JMRI's hub connection went from 1206 s to 5116 s old, so the station never restarted
      and JMRI held on throughout; ping never lost it, and the drawing position never went back.
      `web`, between the readings before and after: 47,164 screen requests, 0 replies cut off, never off the end of the ring (at
      most 6776 bytes behind of 16,384; the largest page, Program, 3611 bytes), no retransmissions.
      The headless viewer had 24,649 answered, 21 ms on average (about 450 a minute while the panel
      changed, 353 when idle), and 13 answered 503: the reply buffer was busy with the other viewer,
      always while the panel was changing, and the page asked again without its note showing. Two
      slow spells, 14:48-14:52 (29-39 ms on average, at most 360 ms) and one 1.4 s answer at 15:07,
      look like WiFi; nothing failed.

#### 20b — Touch from the browser, and the Web Screen setting

**The finger travels with the polling:** `GET /draw?since=N&b=B&t=T&f=1&x=X&y=Y`, or `&b=B&t=T&f=0`
lifted (as built, 2026-11-05: `b` and `t` were added to the plan's `x`, `y`, `f`). B is the browser, a
number the page picks when it loads; T its touch, counted up at each touch-down. It says the finger's
state, not an event, so a repeated request does no harm. While a finger is down, the page asks every
50 ms. `screen_mirror.h` has the whole of it.

- **The page.** Pointer Events, with `touch-action: none` only while touch is allowed, so a drag moves
  the slider and not the page (and View Only still lets a phone scroll and zoom). Coordinates are
  scaled back to the screen's. Every touch-down and every lift is queued and sent at least once, in
  order, so a tap quicker than a request still arrives as a down and a lift. A long press opens no
  context menu.
- **One finger at a time** (`screen_mirror.cpp`). The first browser touch-down holds the screen until
  it lifts. A touch made meanwhile is not followed, even after the screen is free, until it lifts and
  touches again: that is what B and T are for (the station remembers the touch it judged for each of the
  last 4 browsers). The panel wins: the shell tells the mirror at every poll, and a browser's finger
  then lifts. The head's `SCREEN_FLAG_TAKEN` tells a page whose finger is not followed, and it says
  so while its finger is down.
- **Shell.** `_poll_touch()` now has `_finger_down()`, `_finger_move()` and `_finger_up()`, which the
  panel's finger and a browser's both go through, inside `StatusDisplay_run()` and under the bus rule.
  The shell takes one thing the browser's finger did per 50 ms poll from a queue of 16 (moves merged),
  so a quick tap holds a momentary button for one poll, as at the panel. A held finger is reported
  at every poll as a drag at the same point, as the panel's is.
- **Dead man.** A followed finger with no request for 500 ms counts as lifted, so `release()` runs and
  a momentary function ends when WiFi drops or the tab closes; the console says so. The train keeps
  its last speed, as it does when someone walks away from the panel.
- **Log.** One console line per connection, as `/mem` writes do: `Web: screen touched from <address>`.
  `web` adds the browser touches since boot, those not followed, ended by the panel, and ended by the
  dead man.

**The setting.** CDI segment "Web Screen", origin 2760, 1 byte, appended after the Accessory Map.
- 0 View Only (the default), 1 View and Touch, 2 Off. No byte moves, so no `EEPROM_VERSION` bump; the
  chip's 0xFF on the first boot goes to the default through the sanitizer.
- View Only ignores the finger, and the head's `SCREEN_FLAG_TOUCH` is clear, so the page says view only.
  Off answers `/draw` with 403 and the station's reason, and `/info`'s `"screen"` is false, so a page
  loaded then offers no Screen tab. `/info` also has `"touch"`. Web Page Closed stops all of it. The
  setting is read at every request, so a change applies at a browser's next one.
- `cfgdefaults` keeps it, like Web Page; `factoryreset` resets it.
- Console: `web screen view | touch | off`, and it appears in `cfg`'s and `web`'s output. The Settings
  page's WiFi row has no free column (Network Credentials takes two, WiFi and Web Page the others), so
  it is set from the console, the CDI and the settings web page only.
- `py tools/check_cdi.py --fix-array` run; it checks the new segment's place, values and default.

**Tried before the bench (2026-11-05), against a stand-in:** a Python copy of the station's finger
logic and the shell's touch poll behind the real page, in a real Firefox (headless, a throwaway
profile), with real pointer input, once as a mouse and once as touch: 26 of 26 each time. View Only
(nothing sent, the page says so); a tap lands where tapped, with the canvas scaled to 784 px wide; a
tap with no pause at all, and three in a row, each one down and one lift, the down held for a poll; a
drag; a tab in the page bar; asking every 50 ms while held; the panel taking over, the page saying so,
and the finger still held not followed after the panel lifts; a second browser not followed, before
or after the first lifts, until it touches again; the dead man 0.53 s after the tab went away; View
Only set while held; Off. The stand-in and the test were written for the purpose and not kept. That
the Python copy matches the C was checked by reading, not by running the C.

**Checks (20b):**
- [x] Plain Pico 2 and Pico 2 W builds compile with no warnings, `py tools/check_cdi.py` and
      `py tools/build_web.py` pass (2026-11-05). Pico 2 W: 715,256 bytes of flash, 172,752 bytes of RAM left.
- [x] The first boot on this build: `cfg` says `its screen: view only`. If the chip's byte at 2760 was not
      already 0, the boot also says `Config: no Web Screen setting stored yet -- View Only written`, once.
- [x] View Only: taps do nothing and the page says view only. Off: 403 and a message. Each setting
      from JMRI, the settings web page and the console, and it survives a reboot.
- [x] View and Touch: page tabs, a button, the throttle slider, the keyboard (a password stays `*`).
- [x] A momentary function held from the browser ends when the finger lifts. It also ends within about
      0.5 s of closing the tab, and of turning off the PC's WiFi.
- [x] A very quick tap on a phone registers once, and the power button does not fire twice.
- [x] The panel takes over from a browser's finger; two browsers do not fight.
- [x] The whole of 20a's programming-track check again, with taps during it.
      **All of 20b's bench checks passed, 2026-11-05 (the user: "20b tests pass").**

#### 20c — A headless station's screen

Before this step `StatusDisplay_run()` returned at once with no panel. Now, on a Pico 2 W build, while
a viewer is requesting, it runs the pages and takes the web finger, with no touch controller.
- The wrapper does not forward without a panel. So no panel call is made, by construction, and the
  library's `_panelFound` checks need no audit. `textWidth()` reads only font tables.
- With no request for 3 s the pages stop, as a headless station's do today. The next viewer starts over.
- The shell keeps its screen numbers (`_front`) as usual. Nothing else in it depends on the panel.

**As built (2026-11-05):**
- `DisplayUi_Canvas` sends a drawing call to the library only once `attach()` has been called, which
  `StatusDisplay_setup()` does when a panel answers. Without one, a call only goes into the ring;
  `drawString()` returns the text's width and `scrollRect()` true (no page uses either). What still
  reaches the library is RAM only, checked in RPiPico-RA8876's source: `setTextColor()`,
  `setTextDatum()` and `setTextPadding()` set fields, and `textWidth()` and `fontHeight()` read font
  tables.
- `StatusDisplay.cpp`: `_headless`, set when no panel answers in a Pico 2 W build (`CS_SCREEN_MIRROR`),
  which also makes the screen available to `/info` and `/draw` (`ScreenMirror_begin(false)`).
  `StatusDisplay_run()` goes on only while `ScreenMirror_on()`, under the bus rule as always. The touch
  poll reads no touch controller then, only a browser's finger.
- The first viewer's request makes the first page, Status, as the first pass with a panel does. A later
  viewer starts over, and `_repaint()` draws the page the pages stopped on, with its state kept.
- The boot's headless message adds that the Screen tab shows the pages; `web` says the pages are running
  for a browser, or stopped until one asks.
- A plain Pico 2 build is as before: headless means no pages at all.

**Checks (20c):**
- [x] Plain Pico 2 and Pico 2 W builds compile with no warnings (2026-11-05). Pico 2 W: 714,432 bytes of
      flash, 172,744 bytes of RAM left.
- [x] A station with no panel attached: the boot's headless message; no viewer, no pages run (`web`:
      "no panel, its pages stopped until a browser asks").
- [x] A viewer: every page works, with taps if the setting allows them.
- [x] Viewer closed: the pages stop within about 3 s (`web`).
- [x] The hub over WiFi and JMRI behave as in 20a's check.
      **All of 20c's bench checks passed, 2026-11-05 (the user: "20c test pass").**

**The canvas fits the window (2026-11-05, the user):** a phone or tablet turned sideways showed the
screen at the window's full width, taller than the window, and with touch on a swipe on the canvas is
a finger, so the cut-off part could not be scrolled to. Now `screenFit()` in `web/index.html` sizes the
canvas to the window's width and the height left below the tabs, in the screen's shape, again on every
resize (turning the device). In a window 560 px tall or less, the Screen tab hides the page heading for
room. Not made scrollable: a swipe would fight the throttle slider. Tried in a headless Firefox against
the stand-in at six window shapes (phone and tablet each way, desktop, a small sideways tablet): all of
the screen and its two lines in view with nothing to scroll, the screen's shape kept, a tap landing
within a pixel; 20b's touch tests again, 26 of 26. Bench-passed the same day on the user's tablets
("the screen sizing fix works").

**Found (2026-11-05): Chrome on two Android tablets loses the station's `.local` name.** Opened by
`http://lcc-cs-0194fb.local/`, the page loaded and worked, then "site can't be reached"; reloading or
restarting Chrome did not bring it back, rebooting the tablet did, and the cycle repeated (one tablet
ran fine by name for over 10 minutes, then dropped). At a failure the tablet's
`chrome://net-internals/#dns` lookup said `net::ERR_NAME_NOT_RESOLVED`: no answer, not a wrong one.
- The station is not the cause: it answered its name correctly throughout, asked directly (20 of 20)
  and asked the network-wide way, as a tablet does (192.168.10.155, TTL 120 s, about 6 ms), including
  during that tablet's failure. Desktop Chrome by address ran 4.5 minutes with three reloads.
- Ruled out along the way: Steam on the PC (first suspected; quitting it changed nothing); the PC's
  JMRI, whose mDNS library answers every query with its own names (`DESKTOP-...local`, `jmri-...local`,
  TTL 3600), never the station's, so harmless (first misread as answering for any name); the router,
  whose DNS knows no device names (so no `.lan`-style name to use instead).
- So the loss is between the tablet and the network: mDNS travels as WiFi multicast, which is sent
  unacknowledged and is easily missed by a device saving power, and Android keeps a failed lookup
  until it restarts. The station's 120 s answer lifetime (`MDNS_HOST_TTL` in the core's LEAmDNS) makes
  a tablet ask again every 2 minutes; it is a constant there, not settable from the sketch.
- What to do: on Android tablets, bookmark the station's address (`http://192.168.10.155/#screen`), and
  reserve that address for the station in the router's DHCP settings so it never changes. Windows and
  Firefox on Android have kept the name working.
- So the page shows the address (the user, 2026-11-05): `/info` has `"ip"`, the station's address on
  the browser's own connection (the home network's, or 192.168.42.1 on the access point), and the
  header shows `Address: http://<ip>/` as a link, with `#screen` on the Screen tab. Opened by name, it
  adds "(bookmark this one: some tablets lose the .local name)". Tried against the stand-in (by name,
  by address, the link following the tab; the canvas fit's 14 checks again with the taller header).

**After Phase 20:** Phase 18's Web Page group takes the Web Screen setting.

### To-do and findings, 2026-10-28 (alt v2 bench, B5)

- **To-do (the user):** the Status page's "Programming:" title becomes a button that toggles the
  programming track: `enter` / `exit`. **Done the same day (`page_status.cpp`, the .ino's
  `_console_enter()` / `_console_exit()`); the checks below all passed on the board 2026-10-29
  (the user).**
  - [Programming] sits where the label was, 200 px wide ("Programming" is 156 px in font 4). It is
    green while in service mode with the track powered, grey otherwise. A tap types `exit` on green
    and `enter` on grey into the console, as the Settings page does: both run on Core 1.
  - Changed 2026-10-29 (the user), after the checks; on the board the same day, looks right: grey is now black, like
    [RailCom], and all four label buttons ([RailCom], [Programming], [WiFi], [Roster]) are one
    width, 200 px (`LABEL_BTN_W`; the others were 160). The values start at 260, clear of them.
  - The row without a result: "idle" (powered), "off" (after `exit`), "off: short circuit" (yellow).
  - At boot the track is powered (`power_on()` in `setup1()`) but not in service mode, so the
    button starts grey over "idle". Boot unchanged.
  - Found while doing it: the library's shared DCC timer is counted per start, not per track.
    Every `enter_service_mode()` starts it once more, and every `exit_service_mode()` stops it once,
    entered or not. The 58 µs tick (the main track's signal, every current reading) stops at 0. So
    an `exit` typed without an `enter`, at boot with the main off, stopped the tick; two of them
    with the main on stopped its signal.
  - So every exit now follows an enter:
    - `exit` while not entered (the boot state, B3's procedure) enters first.
    - `exit` with the track off and not entered does nothing.
    - `enter` leaves the library alone while entered.
    - The boot's `power_on()` is never undone, so the count stays at 1 or more and the tick keeps
      running with both tracks off. On alt v2 that keeps the supply reading going, which
      `alt_v2_bringup.md`'s "Known before the bench" item 1 said stops.
  - `exit` waits out an operation: the service-mode core ignores an exit during one, but the
    library still stops the track's signal and power.
  - `exit` also forgets a short circuit's cut (`CallbacksProtect_service_forget_cut()`). Before,
    a cut, then `exit`, then `prot svc on` powered a track whose signal was stopped: DC on the
    programming track.
  - `enter` powers a track a short circuit cut (`CallbacksProtect_service_restore()`), as the
    next LCC request would. Both now take Core 1's lock, like `callbacks_dcc_cv.cpp`'s
    `_ensure_service_mode()`.
  - On alt v2 `exit` drops SVC_nSLEEP, so GP28 reads the supply: the Status page's "V supply"
    and the third meter can be checked that way (Phase 11b reads it only while the programming
    track is off).
  - To check on the board:
    - At boot the button is grey and the row says "idle". A tap turns it green ("> enter" on the
      console), and another turns it grey with the row "off" ("> exit").
    - A read from JMRI while grey enters by itself, and the button turns green.
    - `exit` at boot turns the track off; typed again: "off already". The main track keeps
      running throughout, and with the main off `mcur` still reads the supply (alt v2).
    - After a programming-track short, the button is grey and the row "off: short circuit"; a tap
      powers it again.
- **Changed 2026-10-29 (the user): RailCom with the main track off.** The RailCom row said "none on
  track" with the track off, as if it had listened and heard nothing. RailCom cannot hear a decoder
  on an unpowered track, so now:
  - The row says "cannot read: track off". The small text behind it is the last locomotive to leave,
    or, in the moment after the track goes off, the addresses still listed until the presence
    timeout ends them ("3 (S) listed until the presence timeout").
  - The console's `presence` report, which [RailCom] also prints, gains a line "main track OFF:
    RailCom cannot hear decoders on an unpowered track", and its "nothing tracked" says "(the main
    track is off)".
  - Both read `CallbacksPower_main_track_is_on()`, so a trip, a watchdog hold or a firmware
    upgrade counts as off too. The addresses still leave at the presence timeout, with their LCC
    exit events, as before.
  - Bench-passed 2026-10-29 (the user): the main off, then [RailCom]: the row and the console say
    so; the main on with a RailCom locomotive: the row lists it as before.
  - Kept as it was (the user, 2026-10-29): with the track off, the addresses still leave at the
    presence timeout and JMRI gets their exit events.
- **Found: CV reads fail on alt v2.** An LCC read of CV 1 ended "0x2031 no locomotive detected"
  after 3135 ms: NO_ACK, no acknowledge was seen.
  - First suspect, the main bridge's switching on SVC_CS: **ruled out the same day.** `read 8`
    fails with the main track off too. With the main on, `mcur on` showed the decoder idling at
    8 mA (peaks 21-22), and the peaks rose at most 4 mA during the read.
  - Second suspect, the sense filter. **C113 68 nF on R112 24.3 kΩ is τ = 1.65 ms**, against v1C's
    as built 0.25 ms (C7 100 nF on the carrier's 2.49 kΩ; the 0.68 µF "bench-validated" filter
    never reached the v1C board, see `command_station_design.md`). The library counts an ACK only
    if the reading stays over the threshold (6 mA over baseline) for 4.93-6.96 ms, bridging dips of
    up to 348 µs.
    - Through 1.65 ms, a 6 ms ACK stays over 6 mA for 6 − τ·ln(A/(A−6)) + τ·ln(0.97·A/6) ms.
    - This decoder's ACK (about 10 mA, 5-5.6 ms on the August scope) comes out at about 4.8 ms:
      too short.
    - A standard 60 mA ACK comes out at about 9.6 ms: too long, rejected as over-current.
    - Only ACKs of about 10-17 mA pass. int_v1 has the same C113 and R112.
  - Next: scope SVC_CS (C113's top, ground on GND) during `read 8` for the ACK's height, width and
    tail.
  - First capture (`B5 data 1.csv`, 200 ms at 10 µs): no ACK in it, 200 ms of idle.
    - The scope showed 10× the real voltage: 0.872 V for the 87 mV that the firmware's 8 mA idle
      is.
    - SVC_CS itself is clean, ±1.5 mV real (±0.15 mA). The ADC sees peaks 13 mA above idle with
      the main track on. That noise comes in after C113: U120, J5, GP28's trace, or the ground
      between the card and the Pico.
  - **Second capture confirms C113** (`B5 data 2.csv`, triggered, the same bare decoder with no
    motor). Idle is 7.3 mA. One ACK in the capture.
    - An RC-filtered pulse fits it: 9.6 mA high, 6.0 ms long, τ ≈ 1.95 ms (C113's tolerance).
    - It stays over idle + 6 mA for 4.93 ms. That is the library's minimum of 85 samples exactly,
      so with the sampling's phase and noise most attempts fall short: NO_ACK.
    - Its fall from 9.4 to 3.4 mA takes 1.6 ms, the RC's own.
    - A real locomotive's 60 mA ACK would stay over the threshold about 10 ms, past the 6.96 ms
      maximum, and be rejected as over-current.
  - **Remedy:** C113 68 nF → 10 nF. With R112 24.3 kΩ that is τ = 0.24 ms, the v1C board's as built
    (100 nF on 2.49 kΩ), with which this decoder read. A 10 mA ACK then stays over the threshold
    about 5.9 ms and a 60 mA one about 6.5 ms. Rework alt v2's C113; change int_v1's C113 (68 nF,
    Würth 885012207044, LCSC C337699) the same way. The noise that comes in after C113 is unaffected.
    **Alt v2 reworked the same day (C113 10 nF on the board): CV reads work.**
    - int_v1's schematic changed the same day: C113 is 10 nF, Walsin 0805N103J160CT, LCSC C575473.
      C114's LCSC fixed to C575473 too. Only part data moved; the netlist checked identical.
    - Found then: C110 and C11's LCSC C337699 is a 0402 part. Now C1729, CL21B223KBANNNC (the
      KiCad project's README, open item 7). No part in int_v1 carries C337699 any more.
    - The alt v2 schematic still shows 68 nF.
  - **B5 passed the same day** with C113 at 10 nF and R18 off: reads and writes from the console
    and from JMRI. The 210 mA trip fired at 237 mA (47 Ω at 11.9 V), and a dead short tripped
    through nFAULT (`alt_v2_bringup.md` B5). **B6 (RailCom) passed the same day.** Left: B4, B7,
    B8 (waiting on load resistors) and B9.
- **Found: "Detect decoder" (Settings page, `enter|detect`) seems to hang the station.**
  `CallbacksCvActivity` keeps the display off its bus for the whole of a detect.
  - With no ACK, the library's detect scans paged 0-255, register 0-255 and address-only 1-127.
  - Each no-ACK probe runs 4 times (`USER_DEFINED_DCC_SERVICE_MODE_RETRIES` 3).
  - So the display stays frozen for many minutes. The USB console prints the result at the end.
  - The library has no abort. Settle it after the ACK problem: for example, the station first
    tries a direct-mode probe and runs the full scan only if that one answers, or only on request.
  - With ACKs fixed (C113), detect did not freeze any more (the user, 2026-10-28): the decoder
    answers, so the scans end early.
  - **Done the same day, the user's choice (the .ino, `_on_detect_probe_complete()`):**
    - `detect` first reads CV 8 in direct mode, a few seconds.
    - Only if that answers does it start the library's detect, from the read's completion
      callback.
    - With no answer it stops and says that `detect full` tries paged, register and address-only
      mode too.
    - Both print a line on how long they may take.
    - The Settings page's "Detect decoder" (`enter|detect`) gets this by itself.
    - Not on the board yet.

### To-do and findings, 2026-10-30 (alt v2 bench, B4 and B7)

- **B4 passed:** the main track reads about 5 % high (1.04 at 1 A, 1.05 at 2 A, against the supply's
  current), inside the amplifier's 18-22 V/V. No correction. `alt_v2_bringup.md` B4.
- **B7's software trip passed** (3 A load, 2400 mA, the current rule).
- **Found: a far-end short the driver holds by chopping never trips.** A quarter at the end of 19 ft
  of 12 AWG to a power block on the layout, bench supply at 12 V, trip at 8800 mA:
  - turning the track on into it: tripped most times, but a couple of times it chopped on;
  - dropping it on the running track: chopped on 3 times of 3, and the quarter heated.

  While it chopped, the display showed about 3 A, TP204 switched fast and D201 stayed lit.
  - Why: the readings (current and the fault line) are taken in the tick that flips the outputs, a
    few µs after it (`dcc_config.c`'s tick toggles, then samples), and most of a packet is '1' bits.
    Just after an edge, the driver has only started driving again (SNSOUT high) and the bus's
    inductance is still turning the current round. So the samples saw a small current and a high
    fault line, under both halves of the rule.
  - The trips were most likely the driver's own overcurrent shutdown (the fault line low for 3 ms
    between retries), which sampling does see.
  - int_v1 has the same driver with SNSOUT on the same line.
- **Fixed the same day: the chopping is counted in hardware** (`MAIN_FAULT_CHOP_EDGES`, alt v2
  only). PWM slice 2 counts MAIN_nFAULT's falling edges (GP5 is its B input), one per chop; Core 1
  reads the count with each 5 ms window (`RP2350DccDriver_current_take_window()`, nothing added to
  the tick). A window with 16 or more (`PROTECT_CHOP_EDGES`) is over the limit, under the same
  leaky counter and Trip Time. The trip message names it ("the driver holding the current at its
  own limit"); `mcur` and `mcur on` show the chops per second, `prot` the rule. Both builds clean,
  the tick's functions still in RAM. **On the board the same day:** every quarter short tripped
  on the count, 146-169 falls in 5 ms (about 30,000 chops a second), while the readings showed
  2.6-2.7 A average. Normal running the same day, no load and the 6 Ω load across power-ons:
  "nFAULT low 0, chops 0" every time (`alt_v2_bringup.md` B7).
- **Changed the same day (the user): the programming track starts off.** `setup1()` puts its bridge
  back to sleep right after `power_on()`, which still starts the shared timer. The first
  programming request (JMRI, the display's Program page) powers it and waits a second
  (`SERVICE_RESTORE_SETTLE_MS`) for a decoder to wake; the console's `enter` and the Status page's
  [Programming] power it as before. On alt v2 the supply is now read from boot. **On the board the
  same day:** the supply read right after boot, and JMRI's first read (CV 8) took 2.7 s with the
  wait, then reads and writes as usual.
- **Found the same day: after a trip the display's red power button asked for OFF first.** A trip
  leaves the last request ON (the station never hears its own Emergency Off), and
  `CallbacksPower_touch_toggle()` toggled that, so it took two touches. **Fixed:** while the track
  is held off (a trip, or after a watchdog reset) a touch asks for ON. Both builds clean;
  **passed on the board the same day** (one touch after a dead short at J1).
- **Dead short at J1 (B7), the same day:** tripped on the fault line, 95 % of the readings low, with
  13.6 A peak and 6.5 A average read meanwhile, so most likely chopping rather than the driver's
  shutdown and retry.
- **The far-end short on the layout's HDR-150-15 at 15 V, the same day:** both tripped on the
  count (174 falls in 5 ms) and the station kept running, so the supply did not hiccup. The J1
  short there tripped on the fault line (100 % low, 12.3 A peak / 6.3 A average read), again
  without a reboot. The FET diode checks and a run with the 6 Ω load passed afterwards. Left in
  B7: SP on the scope (waiting for the probe's parts).
- **Found in B8: the 8800 mA default leaves no margin over 8 A.** On the way up it tripped at
  7.6 A on the supply (7.7 A real): average 8109 mA, peak 8830 mA. Steady at 7.45 A real the
  reading was 7955 mA average (6.7 % high) and 8128 mA peak (2 % over), so the steady trip point
  is about 8.07 A real, and a transient (the voltage being raised, a power-on) trips below 8 A.
  The current rule takes each window's peak for the DRV8874's chopping; on alt v2 the chop count
  now sees chopping, so the current half could take the window's average there instead, and the
  default could sit further from 8 A. Decide after B8 (int_v1 has the same amplifier). B8 goes
  on at 9684 mA.
- **Found in B8: the main track stops reading 35.8 minutes after a power-on (every board).**
  At 8 A, about 36 minutes in, `mcur` said "no readings" and the display 0 mA while the supply
  still delivered. `_main_ready()` (the 1.5 ms wake gate of 2026-10-28, `rp2350_dcc_driver.cpp`)
  compared `(int32_t)(time_us_32() - _main_ready_us) >= 0`, which turns false 2^31 µs after the
  power-on and stays false for 35.8 minutes, then repeats. No readings meant no protection at all:
  `_evaluate_main()` skipped windows without readings, the chop count included. In 78f6588 and
  d8450a7. **Fixed the same day:** the wake time is latched (`_main_awake`) once passed; a window
  without readings is still judged on the chop count; `_accumulate_display()` warns once when a
  powered main track gives no readings for 2 s. Both builds clean, no flash call from the tick.
  **Passed on the board the same evening** (B8 run again from cold with it): at 38 minutes still
  4044 readings a second, and the cutouts' offset readings had gone on at the same rate past
  35.8 minutes (`alt_v2_bringup.md` B8).
- **B8 passed, 2026-10-30:** 38 minutes at 8.07 A real, the thermocouple held on each pad until
  the meter settled. D5/D6 (the RailCom detector's Schottkys, the hottest parts) settled at
  51-54 / 49-51 °C, D5 2-3 °C hotter throughout: its cathode pad's zone (KOUT, 161 mm²) is about a
  ninth of D6's (GND_ANALOG). The rest about 37-40 °C (the first run). In this run the peak sat
  about 450 mA over the average (the first run 173-185 mA), the highest second 9115 mA. So the
  default-trip decision above is still open.
- **Decided the same evening (the user): the setting matches the real current, on the trip and on
  the display.** Built the same evening, both builds clean, the cutout functions still in RAM:
  - A main-track current calibration per board (`RP2350DccDriver_set_main_current_cal()`, parts
    per ten thousand), applied in `RP2350DccDriver_main_current_ma()`, so the display, `mcur`,
    JMRI's meter and the trip all see real amps. Every board has it (IPROPI is ±6 % too). A fixed
    constant could not do it: the DRV8701E's gain is 18-22 V/V from part to part.
  - Set with the console's `mcal <real mA>` (scales the last second's average; at least 1000 mA;
    0.8-1.2), `mcal clear`, `mcal` (Core 1, `CallbacksProtect_calibrate()`). Core 0 stores it in
    the protected region at +13 (`NodeIdentity_*_main_current_cal()`, through
    `ConfigMemHelper_request_main_current_cal()`), claimed in the Node Standard as Rev 29: like the
    node ID, a property of the board that `cfgdefaults` and `factoryreset` must not reset. Loaded
    in `setup()` with the node ID; the boot banner prints it.
  - Alt v2 judges the trip current on each 5 ms window's average (`MAIN_TRIP_ON_AVERAGE`,
    `CommandStationTrackHw.h`); the DRV8874 boards keep the peak. The trip messages, `mcur` and
    `prot` name which.
  - `mcur` shows the driven share of the last second (the cutouts' braked time is summed in
    `end_cutout()`), so a supply's DC current gives the real current exactly, not by the 0.95 guess.
  - `prot`'s "driver limits at" is now in calibrated amps.
  - Not on the board yet: `alt_v2_bringup.md` B8b.
- **Found the same night, B8b's first try: the readings had two states, about 1 % apart,** and a
  track power off and on (or a reboot) could switch them, with VM at J6 and the Pico's 3V3 steady
  on a meter. A power-on restarts the DCC bit encoder at whatever tick; the main reading came every
  4th tick from a free-running counter, and every bit is an even number of ticks, so the readings
  during '0' bits all fell just after edges or all mid-half-bit, a coin toss at each start. This is
  likely also why B8's two runs put the reading's error at 6.2 % and 4.3 %. **Fixed:** every 5th
  tick (`MAIN_SAMPLE_EVERY_TICKS`), an odd period, so each window holds both parities. Both builds
  clean, the tick's path still in RAM. On the board the same night: the toggles no longer flip it (the user).
- **Changed the same night (the user): the code's default reflects the typical hardware, and `mcal`
  only refines it, from readings the user takes, with no arithmetic.**
  - `MAIN_CS_TYPICAL_PER10K` (`CommandStationTrackHw.h`): what a kind of board reads against the
    real current, applied before the board's own refinement. Alt v2 9550, from this card's B4/B8/B8b
    data (about 4.5 % high on the datasheet's scaling); the DRV8874 boards 10000 (not measured).
    To be set to this card's measured value after B8b's `mcal`.
  - `mcal <loaded> <no load>`: the track supply's own current with the load and with the main
    track on and nothing on it, in mA or in A with a point. The station divides the difference by the
    last second's driven share and prints the working. The one-current form is gone: the first try
    used it with a figure not yet divided by the share.
  - `mcal clear` goes back to the typical scaling; `mcal`, `mcur`, `prot` and the boot banner name
    both factors. The stored value's format is unchanged (+13), now a refinement.
  - Both builds clean, the tick's path still in RAM. On the board by 2026-10-31: `prot` showed
    x0.9550 typical, refined x1.0166 with the first U201.
- **2026-10-31: the card's U201 was lost while probing SP for B7.** The homemade ground spring
  touched it when a tug on the J6 leads moved the card (not held down) under the probe in its
  holder. Every power-on then faulted: "the driver's fault output low in 100% of the readings" at
  0 mA, nothing on J1. The firmware did what it should: it cut the power every time, on the fault
  line. The FETs, their gates, and VM, DVDD and AVDD to GND checked good.
  - U201 replaced the same day; A4's main-track steps pass again (the user).
  - On the Node board: no load clean (offset 60.3 mV, the old chip 48.0), `mcal` x1.0087 (the old
    chip x1.0166). A quarter tripped on the count (172 falls in 5 ms). The refinement survives a
    reboot and `cfgdefaults`.
  - B8b's trip at a 7000 mA setting passed: "7013 mA average", with the load at 6.93 A from the
    supply's current. The display and JMRI's meter agreed. The trip comes about 1 % under the
    setting, from the 5 ms windows' scatter (the safe side).
- **The typical scaling, from two chips (2026-10-31):** x0.9709 and x0.9633 against the datasheet,
  so `MAIN_CS_TYPICAL_PER10K` 9550 → 9670, their mean. A stored refinement is relative to it: the
  card reads about 1.3 % high on this build until `mcal` again. Both builds clean. On the board the
  same day: `mcal` x0.9927 on top of 9670.
- **B7's SP measurement passed (2026-10-31, the new U201, J201 on 3-4):** SP's lowest sample is
  −0.07 V with the load and in the quarter, against TI's −0.5 V. The quarter's chopping looks as
  designed: a 24 µs off time, about 8 µs of drive, about 160 chops per 5 ms. With it B7's quarter
  item passed: both ways of applying the quarter trip on the count since the fix. SP is to be looked at
  again at the J201 setting B9 picks, and on int_v1 (its own layout). Also seen: TP201 floats to
  mid-supply for 0.1-0.2 µs about 0.7 µs after each edge with a load (the dead time), for B9's
  J201 item. One '1' half-bit pair of 62.7/53.3 µs in 27 halves: the open late-edge item (B2).
- **B9 (2026-11-01, `alt_v2_bringup.md` has the data):** J201 on 1-2 picked (the user). No jumper
  rings an open bus to 21.7 V across the rails at VM 12 V, with emissions up to 14 dB higher, so 5-6
  was not run. 1-2 is up to 4 dB quieter than 3-4 at 8 A and ran no hotter; a quarter still trips on
  the count (159 falls). At 8 A at the end of 19 ft the slope is 3.9-4.3 V/µs at any J201 setting: the
  bus's inductance sets it. int_v1 had the same jumper, and fits 1-2's 33k directly since 2026-11-02. The
  emissions comparison with v1C was dropped (the user: a different driver), so B9 is
  done.
  - **The half-bit timing fails S-9.1, in firmware:** in 20 ms, 5-7 % of edges came 3-22 µs late, at
    no regular spacing, '1' halves as bad as 35.7-79.8 µs at no load, 12 of 198 outside the decoders'
    52-64 µs. B2's open late-edge item, worse than the 99.7 % within 3 µs of 2026-09-26. Cause found
    with a late-tick recorder in `timing` (the diagnostics build): Core 1's console polled
    `Serial.available()` on every pass of `loop1`, which runs `tud_task()` with interrupts off in
    flash; and the protection's window copy, from flash with interrupts off. Fix: USB input read on
    Core 0 (`ConsoleOut_usb_poll()`), the window copy in RAM. On the board the same day (diagnostics
    build, 14 s): tick to tick within 3 µs 99.98 % (94.97 % before), 3 µs or more late 0.05 % (3.5 %),
    worst 18 µs (33), the largest while the console took in a typed command. On the normal build, no
    load and 8 A, 400 ms: 3 of 7649 '1' halves outside S-9.1's 55-61 (one edge 3.7 µs late, one at the
    limit), none outside the decoders' 52-64. S-9.1's t1d, the two halves of a '1' bit within 3 µs, which
    B9 had not been checking: 0.55 % of bits over (21 % before the fix), from the 2-4 µs the flash
    fetches cost. So the tick's alarm now fires 4 µs early and the tick waits in RAM for its microsecond
    (`DCC_TICK_EARLY_US`, about 7 % of Core 1's time). On the board (diagnostics build, 11 s): 190660 of
    190669 ticks within 1 µs, the 6 late ticks all from console commands. On the normal build, 400 ms, no load
    and 8 A: '1' halves 57.8-58.2 µs, '0' halves 115.8-116.2 µs, a bit's two halves within 0.3 µs, so all
    three of S-9.1's limits pass. RailCom still reads on the track (`pomread`, `presence`). Only a typed
    command still makes a few edges late.
  - **Presence dropouts:** the 2 s presence timeout against the library's refresh pacing (a stopped
    loco's slot every 0.4-0.8 s, two packets per sighting). `pexit 5000` stops them. The default is
    5 s since (CDI, `config_mem_layout.h`, `callbacks_presence.h`; no byte moved, so no
    `EEPROM_VERSION` bump; a board keeps its stored value until a CDI write or `cfgdefaults`).
- **B11 (2026-11-02, boxes in `alt_v2_bringup.md`):** the layout run, a quarter and a CV read again, since
  all of them predated the late-edge fix and the early tick. All three passed the same day, on the normal
  build under core 6.3.2. The repeater on J3 ran the same day as built, 100Ω (Phase 8); it showed DC with the main track off, which
  would cut every booster on a station trip, so the DCC stream now runs on (Phase 16); from boot, after a
  trip and through a firmware upload it bench-passed the same day.
- **Next: order int_v1 and the Booster (2026-11-02).** The bench forces no change to either circuit: every part
  int_v1 shares with alt v2 connected the same, and only C113 and R7/R8 differed in value. Order list:
  `int_v1_parts_order.md`.
  - Changed on both sheets the same day, by script: J201, R205 and R206 out, R204 (33k) straight from U201's IDRIVE
    to GND, since B9 settled on that setting and a shunt falling off meant the fastest edges; IC305's fields say
    24LC256, the part fitted all along. Netlist: only R204 pin 1 joining U201 pin 12. ERC unchanged.
  - In KiCad first, both boards: Update PCB from Schematic, R204 next to U201's pin 12, the old IDRIVE track
    cleared, `silkscreenvalues.py`, new gerbers.
- **POM and presence, found 2026-11-02 (`alt_v2_bringup.md`, the power on/off box):** POM reads failed most
  attempts and presence dropped out. Not the stream and not the DCC phase: the same on the firmware before
  it, on every power-on. Three firmware faults and one fact, all in `rp2350_dcc_driver.cpp`:
  - with a loco drawing current RX is low while the track is driven, so the receiver read a false 0x80 at
    each brake. Dropped when Channel 1's window opens;
  - extra bytes in Channel 1's drain were moved into Channel 2, assuming the drain ran late. That made Channel 2
    7 bytes, which the library refuses, losing the POM reply. Now only a late drain does that;
  - B9's USB fix made `loop1()` quick enough that the scheduler dispatches the next packet before a cutout
    is armed, so the reply test misjudged which packet a cutout followed. A real race, but not the main cause;
  - the fact: two decoders on one detector collide in Channel 1 (S-9.3.2), so presence by address needs the
    loco alone. Bench, on a diagnostics build: POM 6 of 6 on the first attempt with two locos, and with 143 off
    the track 2378 stayed present, "9C 95" and "95 93" in turn.
  - So a Channel 2 reply also counts as a sighting (the user, 2026-11-02; `CallbacksPresence_on_channel2_reply()`):
    only the addressed decoder answers there, and the packet its cutout followed names the loco. It sees only
    locos the station sends packets for, and decoders with Channel 2 enabled. Bench-passed the same day on
    the normal build: 2378 and 143 both present with no throttle, and going and coming with the track power.
- **Console messages corrected the same day:** `cfgdefaults` now lists everything it keeps (the
  Accessory Map's lines were missing, and Core 1's line left out the web page setting), and both it
  and `factoryreset` say the current calibration is kept. The boot banner no longer says Phase 4 is
  in progress or that the programming track is powered at boot.

## Cross-repo housekeeping (not a firmware phase)

- [x] Added `LCC_RPiPico_CommandStation` to `LCC_NODE_STANDARD.md`'s
      "Current node projects" list in `LCC_RPiPico_Common` (Rev 15) —
      flagged inline there as not yet compliant with §7–§7.3 (LCC/CAN
      integration and CDI/EEPROM config memory haven't been implemented
      here yet — see Phase 4).
- [x] Rev 27 of `LCC_NODE_STANDARD.md` (2026-10-13, the user's request): its new §10.1 makes this
      repo's two firmware-upgrade guards family rules -- the build stops without the 2 MB
      LittleFS (`FS_START`/`FS_END`), and the protocol is advertised only when LittleFS has room
      for an image -- and says `sketch.yaml` is arduino-cli only; §2's build line corrected.
      `LCC_RPiPico_Common`'s `StandardVersion.h` is 27; this repo's stays at 20 (the user), so its
      SNIP and CDI software version are unchanged.
