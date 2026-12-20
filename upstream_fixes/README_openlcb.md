# Upstream fixes for the vendored OpenLcbCLib

`src/openlcb/`, `src/drivers/canbus/` and `src/utilities/` are a vendored copy of
[OpenLcbCLib](https://github.com/JimKueneman/OpenLcbCLib) (Jim Kueneman, BSD-2-Clause) — the
MustangPeak OpenLcbCLib C library, same treatment as `src/dcc/`'s OpenDccCLib under the
vendored-library rule ([LCC_NODE_STANDARD.md](../../LCC_RPiPico_Common/LCC_NODE_STANDARD.md) §10):
don't change these to suit this project; a genuine library *error* may be fixed in place, but the
fix has to go back upstream through git as a suggested fix. This file is the ledger for those
directories specifically — see [README.md](README.md) for OpenDccCLib's.

**Not the same file as `src/pico/rpi_pico_can_drivers.*` / `rpi_pico_drivers.*`.** Those are the
RP2350/Arduino-Pico hardware adapter — Jim's own reference MCU-port files (see their header
comments: "A new supported MCU/PC will create a file that handles the specifics"), meant to be
copied and locally adapted per project, the same category as this repo's own
`src/rp2350_dcc_driver.*`. Editing them freely is normal; they don't go through this ledger.

**Baseline (2026-09-27): upstream `master` at `54cb7a87`, no local changes.** `src/openlcb/`,
`src/drivers/canbus/` and `src/utilities/` are upstream as-is (line endings aside; upstream's
`*_Test.cxx` and `CMakeLists.txt` are not vendored).

**Checked 2026-12-07: still current.** Upstream `master` is `76957356` (2026-10-24). Since `54cb7a87`
it changes only `.github/workflows/wasm.yml`, which is not vendored. The three directories here (and
the Booster's) compare equal to it, line endings aside, so there was nothing to re-vendor. The same
day Turntable, Roundhouse, Clock_Lights, PixelLights and NodeTest were re-vendored to it from
`8917d46c` (2026-04-05). Each needed only `OPENLCB_COMPILE_CAN` in its `openlcb_user_config.h`, and
each builds with no new warnings; none has been bench-checked since. NodeTest is not a git repo.
Roundhouse_3, the `- Copy` folders and the older experiment folders were left as they are.

**Second re-vendor the same day, `aa356515` -> `54cb7a87`:**
- **#31, device-wide handlers once per message.** Train Search's no-match decision (which makes
  this station allocate a train node) was taken while the LAST node in the list processed the
  search, and skipped if that node was not logged in -- here the last node is usually a train node
  just created and still logging in, so such a search could fail to allocate. It now runs once
  per message, after every local node has seen it (`_message_finished()`). Also the Train Search
  reply watcher and Broadcast Time. `on_train_search_no_match_with_allocate` is called as before.
  JMRI does not exercise this path (it acquires by Verify Node ID); LCC throttles that search do.
  Bench-passed 2026-09-27, including a TCS UWT-100 acquiring a locomotive the station did not have.
- **#32**, Read Stream waits for a free stream entry: not used here.

**What the first 2026-09-27 re-vendor brought in** (`9e290859` -> `aa356515`):
- **#22, the dispatch stack** for messages between nodes on one device: every message goes to the
  wire first, then to each local node in turn; answers are finished one level deeper; application
  sends wait in a send queue, one slot per buffer. It replaces our L3 (through #16's rule: messages
  reach a node from Initialization Complete), L5 (#18, closed) and L7 (#20, closed). Bench-passed
  2026-09-27 at `59a331fd` on the Pico 2 and the Pico 2 W, before the merge
  ([report](https://github.com/JimKueneman/OpenLcbCLib/pull/22#issuecomment-5857377133)).
  - **What an application has to know:** with more than one node, a send returning true means
    accepted, not yet on the wire, and a send returns false when the buffer pool is empty. Every
    sender here already retries or counts a false return. The pools (`openlcb_user_config.h`) must
    hold one burst of application sends plus the incoming messages waiting.
  - Datagram resend now works (`last_sent_datagram`, renamed from `last_received_datagram`), which
    closes "Observed, not fixed" 5 below.
- **L4** (#15) and **L6** (#19), merged 2026-09-26.
- #14 (our L3 as sent) was merged on 2026-09-27 and reverted the same day (#30); #16 is the version upstream.
- Also merged 2026-09-26/27 and not used here, or not changing anything we do: #17 streams match
  their peer by Node ID or alias; #23 Broadcast Time report queue; #24 CAN reassembly rejects
  reach the wire; #25 TCP login; #26 addressed messages match by Node ID when present, else by
  alias (alias 0 never matches); #27 comment for #21; #28 dead write removed; #29 Train Reserve
  holder by alias. Streams default to 2 at once on a device with more than one node (about 256
  bytes of RAM).

The previous baselines were `9e290859` (2026-09-25, which brought L1, the DCC CV space 0xF8, as
Jim's own version, and L2, events with payload over CAN) and `8917d46c` (2026-04-05, vendored
2026-09-19). Git has this file's history, including what each re-vendor changed.
`PROPOSAL_dcc_cv_space.md` and `patches/openlcb_dcc_cv/` are kept as the record of what was sent
for L1.

## Ledger

| ID | Change | Files | Local commit | Upstream status |
|---|---|---|---|---|
| — | none | | | |

Status values as in [README.md](README.md): *drafted* → *submitted* (add the issue/PR link) →
*merged upstream* (add the upstream commit). Once a change is in the vendored copy through a
re-vendor, delete its row. Mark every local change in the code with a one-line
`[local L<n>, <date>]` comment (the next is L8), so `grep -rn "local L" src/` finds them all.

## Proposed, no local change

Features asked of Jim that change nothing in the vendored copy, so they take no L number. If one is
accepted and we need it before a re-vendor, it gets a ledger row then.

- **Posted 2026-12-07 as [issue #34](https://github.com/JimKueneman/OpenLcbCLib/issues/34):** an
  application hook for Identify Producers/Consumers of an event inside a registered range
  ([PROPOSAL_range_identify.md](PROPOSAL_range_identify.md)). Today
  the library answers every such query Unknown. The RailCom detector's PR 196 answers need the
  application's state, so `callbacks_presence.cpp` (and the Booster's `booster_presence.cpp`) leave
  their 64k range unregistered and answer and announce it themselves, reading the queries in the CAN
  `on_rx` callback. With the hook, both would register the range again and drop that.

## Working with the fork

- **The fork clone** (2026-09-24) is at `C:\GdriveBG\Arduino\OpenLcbCLib`: `origin` is `bocabob/OpenLcbCLib`, `upstream` is
  Jim's. The fork's own `master` is 150 commits behind upstream, so branch from `upstream/master`. Upstream has two `.webloc`
  files with `:` in their names, which Windows can't create, so this clone has two settings:
  - `core.protectNTFS false`, so git will check out a tree that contains those paths.
  - A sparse checkout (`.git/info/sparse-checkout`) that leaves out both `reference_material/` folders, so the files are never
    written.

  Don't `git add -A` there. Stage by name.
  It was cloned as `OpenLcbCLib_fork` and renamed after the old non-git snapshot folder was deleted.

## Observed, not fixed

- **Noted 2026-09-26 (Phase 14, the LCC hub), corrected 2026-09-27, not raised:**
  `OpenLcbGridConnect_copy_out_gridconnect_when_done()` (`openlcb_gridconnect.c`) keeps its parser
  state in statics, so one program can parse only one stream with it. Its header says so ("NOT
  thread-safe"), and a single-port node never meets it; the hub parses each link with its own
  parser and uses only the stateless `OpenLcbGridConnect_to_can_msg()`. **Not a defect.** The first
  version of this note also said the data state wrote past `_receive_buffer`: wrong. The index is
  bounded (`> MAX_GRID_CONNECT_LEN - 1` starts over), a full frame puts `;` at 27 and the NUL at 28
  of 29 bytes, and 17 data digits are refused by the even-count check before the NUL is written;
  the bound was already in `9e290859`. Left with Jim unraised (2026-09-27, the user): at most a
  suggestion for a caller-owned parser state, which nothing here needs.
- **Raised 2026-09-26 as [issue #21](https://github.com/JimKueneman/OpenLcbCLib/issues/21), closed by
  Jim 2026-09-27:** the train side does not send Controller Changing Notify to the previous
  controller. Jim keeps it that way on purpose (waiting for the reply would delay the new throttle's
  assign by up to 3 s; JMRI ignores the notify; OpenMRN does the same) and says so in a comment in
  `protocol_train_handler.c` (#27).

Items 1-3 (the range-ID mask, the range check's off-by-one, the config-memory overrun clamp) were
fixed upstream and re-vendored 2026-09-25; items 4 (the single sibling-dispatch slot, our L5) and 5
(datagrams never resent) were fixed by #22 and re-vendored 2026-09-27. Git has their text.

