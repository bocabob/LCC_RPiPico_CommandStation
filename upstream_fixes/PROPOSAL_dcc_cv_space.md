# Proposal (L1) — DCC CV memory space 0xF8 with deferred replies

**Drafted 2026-09-20, refreshed and posted 2026-09-24 as [issue #11](https://github.com/JimKueneman/OpenLcbCLib/issues/11).** Everything below the `---` is the text to post, as an issue (or a discussion)
on [JimKueneman/OpenLcbCLib](https://github.com/JimKueneman/OpenLcbCLib) — the heading and this preamble are notes
for us. It is a new API rather than a fix, so it goes up as a proposal with the patch offered, not as a pull
request first. The ledger entry is L1 in [README_openlcb.md](README_openlcb.md); the patch is
[patches/openlcb_dcc_cv/0001-Add-DCC-CV-memory-space-0xF8-with-deferred-replies.patch](patches/openlcb_dcc_cv/0001-Add-DCC-CV-memory-space-0xF8-with-deferred-replies.patch).

Before posting:

1. **Check the "Testing" paragraph says what you ran.** The step 4b–4d bench tests were reported passed on
   2026-09-20 and the paragraph now says so, in general terms: JMRI's OpenLCB programmer on a programming track and
   on a locomotive. Add the JMRI version (I don't have it), and drop or tighten anything you did not do. The library is
   used by real CV work — the programming track (4c) and ops-mode POM (4d) in
   `src/application_callbacks/callbacks_dcc_cv.cpp` — and the everyday paths are covered by their tests in
   [work_plan.md](../work_plan.md). The awkward ones (the library's own timeout, JMRI's re-send absorbed, the
   synchronous answer) are in the step 4b test, which needs `DCC_CV_BENCH_STUB` set to 1 in
   `src/application_callbacks/callbacks_dcc_cv_stub.h` (the fake CV responder answers by CV number, diverting
   a train node's requests from POM to it); whether that was run is not recorded, so the paragraph makes no claim about them.
2. **Copyright line.** The two new files (`openlcb_application_dcc_cv.{c,h}`) say `Copyright (c) 2026, Bob`, taken from
   the git author name. Set whatever you want published, in the local files and in the patch.
3. **Upstream.** Checked 2026-09-24: HEAD is still `161029165` (2026-05-14). The patch is now one commit, `ac1dbb68`, on
   branch `feature/dcc-cv-space` in `C:\GdriveBG\Arduino\OpenLcbCLib`, a clone of the `bocabob/OpenLcbCLib` fork. The
   fork's own `master` is 150 commits behind upstream and was not used. The clone is a sparse checkout, because two
   `.webloc` files under `reference_material/` have a `:` in their names, which Windows can't create. See
   [README_openlcb.md](README_openlcb.md). The patch applied cleanly with `git am`, and was compiled against upstream
   HEAD in all eight of upstream's `test/user_config/` configurations (see "Testing" below).
   Pushed 2026-09-24; the branch head is `2bd1d44`, with a second commit that sets the copyright line to "Bob Gamble".
4. The three smaller defects listed at the end are recorded in the ledger under "Observed, not fixed"; they are not
   drafted as issues of their own.

**Title:** Proposal: DCC CV memory space (0xF8) with deferred replies, for JMRI/OpenMRN programmer support

---

## What

Serve Memory Configuration address space **0xF8** — one DCC configuration variable per byte, address = CV number − 1
— and let the application answer a CV request *after* the datagram handler has returned, instead of inside it.

## Why

JMRI's OpenLCB programmer ([`OlcbProgrammer`](https://github.com/JMRI/JMRI/blob/master/java/src/jmri/jmrix/openlcb/OlcbProgrammer.java),
`SPACE_DCC_CV = 0xF8`) and OpenMRN's [`TractionCvSpace`](https://github.com/bakerstu/openmrn/blob/master/src/openlcb/TractionCvSpace.hxx)
read and write CVs through it: an ops-mode (POM) read/write goes to the **train node**, a service-mode one to the node that
produces the programming-track event `09.00.99.FE.FF.FF.00.02`. It is a convention between those two projects — the adopted
Train Control standard defines only 0xF9 and 0xFA — so it may deserve a Working Note, but it is what DecoderPro speaks today.

A command station built on OpenLcbCLib cannot be programmed from DecoderPro without two things the library lacks:

1. **The space.** The handlers dispatch a fixed list (0xFF … 0xF9, 0xEF); anything else is rejected as address space unknown.
2. **A way to answer later.** The read/write handlers are two-phase (Datagram Received OK, then the reply is produced in the next
   call). A CV operation on a real decoder takes from ~100 ms to a couple of seconds and completes elsewhere — a POM read waits for the
   decoder's RailCom answer in the next cutout, a service-mode read is a task on another core — and the main state machine handles
   one incoming message at a time, so waiting inside phase 2 stalls the whole node (every other incoming message queues behind it).

## Proposed API

Opt-in with `OPENLCB_COMPILE_DCC_CV` (requires `OPENLCB_COMPILE_MEMORY_CONFIGURATION`); two optional hooks in `openlcb_config_t`:

```c
uint16_t (*dcc_cv_read) (openlcb_node_t *node, uint32_t cv_address, uint8_t *value, uint16_t handle);
uint16_t (*dcc_cv_write)(openlcb_node_t *node, uint32_t cv_address, uint8_t value,  uint16_t handle);
```

A hook returns `S_OK` (value in `*value`), an OpenLCB error code, or `OPENLCB_DCC_CV_RESULT_PENDING`. On *pending* the library remembers
who asked, sends nothing yet, and the application later calls

```c
bool OpenLcbApplicationDccCv_complete(uint16_t handle, uint16_t result, uint8_t value);
```

from the same context as `OpenLcbConfig_run()`; the library then builds and sends the Read/Write Reply OK/Fail datagram from
`OpenLcbConfig_run()`. `OPENLCB_DCC_CV_ERROR_*` constants give the node-specific codes JMRI understands (0x2031 no loco … 0x2035
programming track short, 0x1021 disabled).

Behaviour worth knowing:

- **One CV (one byte) per request**, as JMRI and OpenMRN send them; other lengths get `ERROR_PERMANENT_INVALID_ARGUMENTS`.
- **Timeout.** If the application never completes a request, the library answers `ERROR_TEMPORARY_TIME_OUT` after
  `USER_DEFINED_DCC_CV_TIMEOUT_TICKS` (default 80 = 8 s). JMRI's `MemoryConfigurationService` re-sends a request that has had no
  reply for 3 s and gives up after three sends, so 8 s answers before it does.
- **Duplicates.** That re-send is an identical datagram while the first request is still outstanding. It is absorbed (no second
  operation on the track); the one reply answers both.
- **Table.** `USER_DEFINED_DCC_CV_PENDING_COUNT` slots (default 4); a full table answers `ERROR_TEMPORARY_BUFFER_UNAVAILABLE`.
- With the flag off nothing changes.

## Change

13 files, about 910 lines added and none removed, most of it the new, heavily commented `openlcb_application_dcc_cv.{c,h}`. The rest is
additive: `CONFIG_MEM_SPACE_DCC_CV`, an `address_space_dcc_cv` field in `node_parameters_t`, `memory_read/write_space_dcc_cv` in the datagram
interface with their dispatch cases, `…_read_space_dcc_cv()` / `…_write_space_dcc_cv()` dispatchers in the config-memory handlers, the space
in Get Address Space Information, and the wiring/periodic call in `openlcb_config.[ch]`. The change is on
[`bocabob/OpenLcbCLib` `feature/dcc-cv-space`](https://github.com/bocabob/OpenLcbCLib/tree/feature/dcc-cv-space), on top of
`161029165`; I'll open it as a pull request if you want the shape as it is.

## Testing

Compiled against `161029165` with `arm-none-eabi-gcc -fsyntax-only -Wall -Wextra`, every file in `src/openlcb`, `src/drivers/canbus` and
`src/utilities`, in each of the eight `test/user_config/` configurations:
- **Flag off:** the diagnostics are identical to `master`'s: the same 43 existing warnings, no errors.
- **Flag on:** in `memory_config`, `typical` and `bootloader` (which enables memory configuration itself), no new warnings. In the other
  five it stops at the intended `#error "OPENLCB_COMPILE_DCC_CV requires OPENLCB_COMPILE_MEMORY_CONFIGURATION"`.

In daily use on hardware since 2026-09-20: an RP2350 command station node, with JMRI's OpenLCB programmer 5.17.1.
That covers CV reads and writes through the programming-track node (service mode, including JMRI's re-sends of a slow read) and to a
locomotive's train node (ops mode, POM over RailCom). No unit tests are included yet. If you want the shape as proposed, I'll add
GoogleTest coverage in the style of the existing `*_Test.cxx` before it goes in.

## Questions

1. Is a separate flag the right shape? I kept it out of `OPENLCB_COMPILE_TRAIN` because a programming-track node is not a train node.
2. Deferral is specific to this module here, to keep the change additive. The same limitation applies to any slow address space; would you
   rather have a general "reply later" mechanism in the read/write handlers, with this space as its first user?
3. Names: `CONFIG_MEM_SPACE_DCC_CV`, `address_space_dcc_cv`, `OPENLCB_DCC_CV_*`, `OpenLcbApplicationDccCv_*`.

## Also noticed while doing this (no patches; happy to open separate issues)

- The read/write overrun clamp (`_check_for_read_overrun()` / `_check_for_write_overrun()`) adds a byte when a transfer ends exactly one byte short
  of `highest_address`: `address + bytes >= highest_address` gives `highest_address - address + 1`, i.e. `bytes + 1`. A one-byte write at
  `highest_address − 1` becomes a two-byte write. (The comparison should be `address + bytes > highest_address + 1`.)
- `OpenLcbMainStatemachine_send_with_sibling_dispatch()` writes into the single Path B slot without checking that it has been dispatched, and the
  sibling dispatch reads the same slot in place, so two application sends close together can overwrite each other's sibling copy.
- `node->last_received_datagram` is only ever assigned `NULL`, so the resend path in `ProtocolDatagramHandler_datagram_rejected()` has nothing to resend.
- `OpenLcbUtilities_generate_event_range_id()` always fills the mask with 1-bits. For a range whose base has the bit above the run set (e.g. the
  upper half `X.8000`–`X.FFFF` of a 2^16 block), the ID needs 0s in the low bits, so receivers decode a range twice as wide or more. That's harmless
  within the standard's 50 % tolerance. A possible fix, after computing `mask`: `if (base_event_id & (1ULL << bitsNeeded)) return base_event_id & ~mask;`
- `OpenLcbUtilities_is_event_id_in_consumer_ranges()` / `_producer_ranges()` include one event past the range: `end_event = start_base + event_count`
  with `event_id <= end_event`; it should be `<`.
