# Pull request #1 — RailCom fixes

Posted 2026-09-19 as [PR #1](https://github.com/JimKueneman/OpenDccCLib/pull/1) from `bocabob:fix/railcom-decoding`
(built with `git am patches/railcom/*.patch`; the patches apply to upstream `a02ba69`). Everything below the `---`
is the description as posted, verbatim.

**Title:** RailCom: standard 4/8 code words, ACK padding, POM one-shot send, begin_cutout wiring

---

Four independent fixes found bringing up an RP2350-based command station (a private project built on this
library) against a real RailCom decoder (an ESU decoder at short address 3). With all four applied, on
hardware:

- Channel 1 alternates ADR1 `0x00` / ADR2 `0x03` (address 3) on every cutout;
- POM verifies read back CV9 = 40 (`AC E2`), CV5 = 255 (`A5 33`) and CV6 = 88 (`AA 65`), exactly as
  LokProgrammer reports them;
- idle Channel 2 traffic decodes as DYN (id 7).

| # | Commit | What was wrong | How it showed up |
|---|---|---|---|
| 1 | RailCom: use the S-9.3.2 Table 2 4/8 code words | Both 4/8 tables are not the standard code words: 16 of 64 encode entries aren't 4-of-8 words (`0xAB`, `0xD3`, `0xB3`, ...) and 63 of 64 differ from the spec. | CV1 = 3 read back as 19; ADR1/ADR2 decoded as id 0 / id 3; CV9 and CV5 replies were rejected as invalid (`0xE2`, `0x33` aren't in the table). The decoder-role encode path uses the same table, so a decoder built from the library transmits non-standard words. |
| 2 | RailCom: keep a Channel 2 datagram that is followed by ACK padding | `DccRailcomUtilities_decode_ch2()` returns false at the first ACK/NACK/invalid byte, discarding the datagram before it. S-9.3.2 lets a decoder fill the rest of the 36-bit data channel with ACK. | Every POM reply was lost: the decoder sends `<2 data bytes> 0F 0F 0F 0F`. |
| 3 | Command station: send CV/POM packets once (repeat_count 0 -> 1) | `_cv_ops_common()` builds packets with `repeat_count = 0`; the scheduler's one-shot path (`_select_one_shot()`) never selects a slot with 0. | A POM verify was accepted (and occupied a slot) but never appeared on the track. |
| 4 | Config: call begin_cutout() when a RailCom cutout completes | `DccRailcomCommandStation_begin_cutout()`, the only place `cutout_pending` is set, is never called, so `DccRailcomCommandStation_run()` returns immediately. | No RailCom byte was ever decoded, whatever the hardware did. Calling it at cutout *start* instead (the first attempt) reads stale bytes and mislabels Channel 1 vs Channel 2 datagrams. |

## Evidence

- **Patch 1** — all 64 values checked against S-9.3.2 Table 2 and RCN-217 section 2.5 (the two agree). The
  three reserved four-ones words (`0xE1`, `0xC3`, `0x87`) stay invalid; ACK `0xF0`/`0x0F` and NACK `0x3C`
  are unchanged. The new tests compare the encoder with the full spec table and check the four-ones
  property.
- **Patches 2-4** — behavior observed on the hardware above; patch 4's address label handles short (1-127)
  and long (`0xC0`-`0xE7`) addresses only.

## Tests

- The existing tests hard-coded the old values (`0x01 -> 0xAB`, `0x3F -> 0xC4`, and the raw byte arrays in
  `dcc_railcom_command_station_Test.cxx`). Patch 1 updates them mechanically to the same 6-bit values with
  the standard code words (33 code words in 19 lines; each keeps its decoded value).
- New tests: full spec table, four-ones property, reserved words invalid (patch 1); ACK padding, a real
  captured POM reply (`AC E2 0F 0F 0F 0F` -> 40), an all-ACK window (patch 2); `repeat_count == 1`
  assertions on the four CV/POM packet tests (patch 3). Patch 4 adds none; the existing `dcc_config` tests
  that drive the cutout to completion should be unaffected (`begin_cutout` only records the address and sets
  the flag).
- **The suite has not been run.** The test build is Linux/macOS-only and this was prepared on Windows.
  Instead, every changed source and test compiles cleanly (`-Wall -Wextra`, no warnings) with
  `arm-none-eabi-gcc -fsyntax-only` under the `command_station`, `typical` and `decoder` test configs (tests
  against a small gtest stand-in), the series applies to a fresh checkout with `git am`, and the expected
  values in the changed/new tests were re-derived independently from the spec table. Please run `make` in
  `test/` before merging.

## Things you may want to decide differently

- **Patch 3 covers the CV/POM builders only** (the ones verified on hardware). About two dozen other
  builders in `dcc_application_command_station_packet.c`, and those in `dcc_packet_encoder.c`, also set
  `repeat_count = 0`; any that is meant for `send_packet()` has the same problem. One change that would cover
  all of them: treat 0 as 1 for non-auto-refresh slots in `DccScheduler_insert()`.
- **Patch 2 stops at the first ACK/NACK/invalid byte**, so a corrupted byte after two or more good ones
  returns the shorter datagram rather than failing. Stopping on ACK/NACK only (invalid still fails) is a
  one-line change if you prefer it.

Related, filed separately: the cutout being armed half a bit early (no patch) — see the issue.
