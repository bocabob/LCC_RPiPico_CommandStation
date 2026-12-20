# Upstream fixes for the vendored OpenDccCLib

`src/dcc/` is a vendored copy of [OpenDccCLib](https://github.com/JimKueneman/OpenDccCLib)
(Jim Kueneman, BSD-2-Clause). The vendored-library rule
([LCC_NODE_STANDARD.md](../../LCC_RPiPico_Common/LCC_NODE_STANDARD.md) §10) allows fixing a
genuine library *error* in place, on the condition that every such fix goes back up through git
as a suggested fix. This directory is the ledger of those fixes and the outbox for sending them.

**Baseline (2026-10-10): upstream `main` at `ff30035`, with no local changes.** `src/dcc/` is
upstream `main` as-is (line endings aside). Every fix and hook this project made to the library is
merged upstream; the last, U11, as #17. The next local change would be U12.

**What the 2026-10-10 re-vendor changed here** (from `364ae1d`; 12 files):
- **#17 (our U11):** the `DCC_ISR_FUNC` placement macro, merged as we had it; only our
  `[local U11, ...]` marker comments went away.
- **#19 (closes our #18), BREAKING:** `load_accessory_extended`, `_extended_stop`, `_nop` and the
  extended CV builders take the 11-bit packet address A10..A0 (0-2047) and encode NMRA S-9.2.1
  2.4.2, as JMRI and OpenMRN do. Nothing here called them before; the DCC gateway's extended
  accessories (2026-10-10) are built on it.
- **#20, BREAKING, decoder side only:** output-address mode follows the S-9.2.2 draft. This project
  never compiles the decoder role.

Upstream removed `dcc_application_accessory_decoder_railcom.*` in 2026-09; this copy has not had them
since.

**What the 2026-09-25 re-vendor changed here** (30 upstream commits since `d34bb2f`, 5 BREAKING; kept
as the record):
- **RailCom channel tagging (#16, closes #7):** `uart_read` now returns each byte with the window it
  arrived in, and the library decodes each channel from its own bytes.
  - `src/rp2350_dcc_driver.cpp` tags the bytes of the drain at the end of Channel 1's window as
    Channel 1, the rest as Channel 2.
  - Its own frame check is gone: hand a cutout over only if it starts with a valid Channel 1
    datagram (2026-09-21, and the diagnostics `rcframe` switch). It existed only because of the
    old count split.
  - `dcc_railcom_datagram_t.valid` became `result` (`DCC_RAILCOM_RESULT_*`), in the sketch and in
    `railcom_datagram_decoder.cpp`.
- **Renames and removals:**
  - `dcc_service_mode_result_t` is now `dcc_service_mode_result_enum`;
  - `DCC_SERVICE_MODE_NOT_IN_SERVICE_MODE` is gone;
  - `dcc_output_hw_t` lost `timer_start`/`timer_stop`;
  - `on_accessory_srq` is gone (never used here).
- **Behavior:**
  - the service track's `track_power_set` is called again on entering and leaving service mode
    (fixes "Observed, not fixed" 2, below);
  - a direct read with no decoder completes `NO_ACK` (our #12; fixes 1), so the CV 8 probe in
    `callbacks_dcc_cv.cpp` now runs after a failed write only;
  - a single-bit read reports `NO_ACK` too (#15);
  - direct write progress is 2 steps.

Not vendored: upstream's `*_Test.cxx` files and `CMakeLists.txt`. `LICENSE` is ours: the BSD-2-Clause
text from the library's file headers (2026-10-21; until then it held a saved "404: Not Found" page
from the first vendoring).

To check the copy, or to re-vendor, copy everything in the fork's `src/dcc/` except `*_Test.cxx` and
`CMakeLists.txt` over `src/dcc/`, then `git diff`. Git normalizes line endings, so only real changes
show.

The earlier baselines, kept as the record: `faf4a0e` (from upstream `a02ba69`) carried local
fixes U1–U10. The 2026-09-23 re-vendor and the fork's `vendor/commandstation-2026-09-23` and
`-2026-09-24` branches carried our open PRs ahead of their merge. Git has this file's history.

## Ledger

| ID | What | Files in `src/dcc/` | Upstream status |
|---|---|---|---|
| U11 | **A local feature at the user's direction (2026-09-26), not an error fix.** An optional placement macro, `DCC_ISR_FUNC(name)`, for the functions the 58 µs timer ISR and the RailCom one-shot ISR run. Default: just the name, an `#ifndef` default in `dcc_defines.h` with a Doxygen comment (moved from `dcc_types.h` 2026-10-05, Jim's review: `dcc_types.h` may hold only validation `#if`s). This project defines it in `dcc_user_config.h` as the Pico SDK's RAM section, so the whole interrupt path runs from RAM and Core 0's flash traffic cannot stall it (`work_plan.md` Phase 10). Marked: `DccConfig_58us_timer_isr`, `DccConfig_railcom_oneshot_timer_isr`, `DccConfig_railcom_cutout_is_active`, `_main_on_packet_complete`, `_service_on_packet_complete`, `_railcom_cutout_begin_wrapper`, `DccBitEncoder_tick_isr` and its three static helpers, `DccScheduler_on_packet_complete`, `DccServiceModeCommon_ack_sample` and its two static helpers, `DccServiceModeCommon_on_packet_complete`, `DccRailcomCutout_begin`, `DccRailcomCutout_timer_isr`; and since 2026-10-05 (Jim's review found them missing: the one-shot ISR calls them when a cutout completes) `_railcom_cutout_complete_wrapper` and `DccRailcomCommandStation_begin_cutout`. Each line carries `[local U11, <date>]` | `dcc_defines.h`, `dcc_config.c`, `dcc_bit_encoder.c`, `dcc_scheduler.c`, `dcc_service_mode_common.c`, `dcc_railcom_cutout.c`, `dcc_railcom_command_station.c` | **merged 2026-10-06 as `a42c6f1`, re-vendored 2026-10-10 (`ff30035`); no longer a local change.** Submitted 2026-09-26 as [PR #17](https://github.com/JimKueneman/OpenDccCLib/pull/17) ([PROPOSAL_dcc_isr_func.md](PROPOSAL_dcc_isr_func.md), fork branch `feature/isr-placement-macro`, `1c16fc8`); bench-passed 2026-09-26. **Jim's review (2026-10-04):** accept once the two cutout-complete functions are added, the default moved to `dcc_defines.h`, and given a Doxygen comment; all three done on the branch 2026-10-05 (`99ca80e`, [comment](https://github.com/JimKueneman/OpenDccCLib/pull/17#issuecomment-5995569774)) and mirrored here, bench-passed 2026-10-05; awaiting his merge (longest tick 107 → 16 µs, cutout DELAY step late > 10 µs 8 % → 0; `work_plan.md` Phase 10) |

When a vendored-ahead PR merges unchanged, the next re-vendor from `main` is identical for those files;
delete its row. If Jim changes it first, re-vendor from `main` and re-check.

Status values: *drafted* → *submitted* (add the PR/issue link) → *merged upstream* (add the
upstream commit). Once a fix is in the vendored copy through a re-vendor, delete its row.

**Merged and removed at the 2026-09-23 re-vendor:** U1–U4
([PR #1](https://github.com/JimKueneman/OpenDccCLib/pull/1), `a1526cb`), U5–U7
([PR #2](https://github.com/JimKueneman/OpenDccCLib/pull/2), `91bf74f`), U8 (our issue #3, fixed by Jim's own
[PR #4](https://github.com/JimKueneman/OpenDccCLib/pull/4), `2eef852`), and U10
([PR #6](https://github.com/JimKueneman/OpenDccCLib/pull/6), `a8fa815`). All were bench-tested here first.

**Merged 2026-09-24, and their rows removed:** U9, the auto-refresh pacing (issue #5, closed). It
went in as [#9](https://github.com/JimKueneman/OpenDccCLib/pull/9) (`cbeb5ad`) and
[#10](https://github.com/JimKueneman/OpenDccCLib/pull/10) (`1bb0f03`), and Jim followed up with
[#11](https://github.com/JimKueneman/OpenDccCLib/pull/11) (`d34bb2f`): a fairness test, bench proof
and docs, with no library source change. The comment-date fix went in as
[#8](https://github.com/JimKueneman/OpenDccCLib/pull/8) (`1de5a57`). Issue
[#3](https://github.com/JimKueneman/OpenDccCLib/issues/3) is closed too; #4 fixed it.

**Other upstream changes that came with it:**
- `dcc_packet_encoder.*` is deleted (`e6d261b`). It was an uncalled duplicate of the packet builders.
- The packet builders now set spec-correct `repeat_count` defaults (`2062cb8`, the `DCC_REPEAT_*` table in
  `dcc_defines.h`). This project's only one-shot sends are unaffected:
  - `src/application_callbacks/callbacks_dcc_cv.cpp` still sets its POM counts itself on purpose (a write is
    sent 4 times, a verify twice, as OpenMRN does).
  - The console's `pom` uses the verify builder's default of 1, as before.

The drafts as posted ([PR_railcom.md](PR_railcom.md), [PR_service_mode.md](PR_service_mode.md),
[ISSUE_cutout_arming.md](ISSUE_cutout_arming.md), [PROPOSAL_idle_backoff_refresh.md](PROPOSAL_idle_backoff_refresh.md))
and `patches/` are kept as the record of what was sent. None of them is re-applied any more.

## Watching upstream

- **[Issue #7](https://github.com/JimKueneman/OpenDccCLib/issues/7)** is closed: Jim's #16 tags RailCom bytes
  by channel window, re-vendored 2026-09-25, and this project's count-split guard is removed (above).

## Observed, not fixed

Items 1 (a direct-mode read could not report "no decoder") and 2 (`exit_service_mode()` left the
service track at DC) were fixed upstream, by our #12 and by Jim's `0217f43`; both re-vendored
2026-09-25. Git has their text.

3. **Fixed upstream by #19 (2026-10-10), re-vendored the same day.** Kept as the record:
   **The extended accessory builders place the 11-bit address bits differently from NMRA S-9.2.1** (found
   2026-09-24 while building Phase 10, the DCC gateway). **Raised 2026-09-26 as
   [issue #18](https://github.com/JimKueneman/OpenDccCLib/issues/18)**, with a suggested fix and an offer of a PR. `load_accessory_extended`, `load_accessory_nop`,
   `load_accessory_extended_stop` and `_acc_extended_cv_common` (`dcc_application_command_station_packet.c`)
   put address bits 0-5 in the first byte, bits 6-8 (inverted) in the second, and bits 9-10 in its `AA`
   field.
   - **The standard's layout is the same as a basic accessory's:** bits 2-7 in the first byte, bits 8-10
     (inverted) in the second, bits 0-1 in `AA`. JMRI (`NmraPacket.accSignalDecoderPktCommon`) and
     OpenMRN (`Packet::add_dcc_accy_address`) both do that.
   - **Effect:** extended address 1 goes out as board 1, port 0 (output 4 by the standard's numbering).
     The mapping is a bit rotation, so every address still reaches *some* decoder, and a decoder that
     learns its address from this library works, but one programmed by CV or by another system does
     not match.
   - **Scope:** the library's decoder side parses extended packets the same way, so the library agrees
     with itself. Its basic accessory encoder and decoder are correct: the decoder even labels the
     first byte's bits "A2-A7".
   - **Not fixed here:** Phase 10 sends basic accessories only, because the vendored OpenLcbCLib cannot
     declare the extended event space as a range anyway. When extended accessories are added (after an
     OpenLcbCLib re-vendor), raise this with Jim first; the fix touches encoder, decoder and tests
     together.

## Working with the fork

The fork is `bocabob/OpenDccCLib`, cloned at `C:\GdriveBG\Arduino\OpenDccCLib` (`origin` = the fork,
`upstream` = Jim's repo). Each fix gets its own branch from `upstream/main` and its own PR. To answer a
review, commit to the same branch and push; the PR updates itself.

**Checks available on this Windows machine:**
- GoogleTest and the HIL bench can't run here; Jim runs them.
- `arm-none-eabi-gcc`, the one bundled with the Arduino RP2040 core under
  `%LOCALAPPDATA%\Arduino15\packages\rp2040\tools\pqt-gcc\`, runs
  `-fsyntax-only -Wall -Wextra` over every `src/dcc/*.c` in all seven `test/user_config/` configs. It also
  checks the test files, against a small gtest stand-in.
- Where a test's expected values aren't obvious, they are checked against a Python model of the code
  under test.
- `documentation/compliance/validate_compliance.py --strict` should report no more errors than on `main`.

**A future local fix** gets a dated comment in `src/dcc/` and a row here, and goes up as a PR on its own
branch. When it comes back through a re-vendor, delete the row. After any re-vendor, re-run the
RailCom and service-mode checks on the bench (`pom 3 9 40`, `detect`, `read1x 1 20`).

`patches/**/*.patch` are marked `-text` in `.gitattributes` so git's CRLF conversion can't corrupt them.
