# RailCom data on LCC — design decision (Phase 4, step 4)

Decided 2026-09-20. **4a (presence events), 4b (library groundwork for `0xF8`), 4c
(the command station node as a DCC programming track) and 4d (POM on train nodes) are
built and their bench tests were reported passed on 2026-09-20** (no logs were sent;
see "Bench results" near the end for what that does and does not settle) — see
"Implemented" under A and B/C below; only the booster relay (4e) is not built. The
build order is the 4a–4e checklist under step 4 in [work_plan.md](work_plan.md).

The question step 4 had to answer: should RailCom-decoded data — locomotive
addresses, POM CV results — surface back out on LCC, and if so as what?

**Answer: yes, and only through mechanisms the LCC ecosystem already consumes.**
Nothing custom is needed for the command station's own detector. Two different
things are hiding in "RailCom data", and they map to two different LCC
mechanisms:

| RailCom datum | LCC surface | Consumer that exists today | Library support | Build |
|---|---|---|---|---|
| Channel 1 address broadcasts — *which locos are on my track* | **DCC Detection Protocol** events (PCER) | JMRI `OlcbReporter` | encode/decode helpers only; PCER send and producer ranges exist | 4a |
| POM CV read/write result (Ch2 POM/ACK) | **Memory Configuration space `0xF8`** on the *train node* | JMRI `OlcbProgrammer` (ops mode) | the library had **none** (no `0xF8`, no way to defer a reply); 4b adds both locally | 4b + 4d (built) |
| Service-mode (programming track) CV read/write — not RailCom, same surface | space `0xF8` on the *command station node*, found through a producer event | JMRI global programmer | same, via 4b | 4b + 4c (built) |
| Channel 2 dynamic data (speed etc.) | Train Control `Query Speeds` → `actual_speed` | none confirmed | field exists in `train_state_t` | optional, later |
| RailCom from a *booster's* district | needs a relay to the command station | — | none | 4e, deferred |

Everything below is the evidence and the design behind that table.

## What this firmware has today

- **Decode**: OpenDccCLib hands the application `(address of the packet before
  the cutout, channel, datagram id, data bytes)`. `src/railcom_datagram_decoder.*`
  interprets it (RCN-217) and keeps a small per-address cache: the address
  reconstructed from a matching ADR1+ADR2 pair, Info1, and the last POM value.
  Today it only feeds the serial console (`rcread`, `rcverbose`, `pom`).
- **Hardware**: one global detector on the main track output. It does **not**
  localise a loco — it says "this address answered somewhere on the track this
  board drives". Booster districts need their own detectors (the three-board
  RailCom architecture: CommandStation and Booster each get their own detector;
  see `command_station_design.md`).
- **One loco at a time** (found on the bench 2026-11-02): every decoder sends its
  address in Channel 1 after a packet for any loco, so two on one detector collide
  and neither address decodes. S-9.3.2 says as much: it works only with the decoder
  alone on the section. POM and the rest of Channel 2 are not affected, since only
  the addressed decoder answers there. So a Channel 2 reply also counts as a sighting
  of the loco its cutout's packet was for. That covers locos the station is sending
  packets for, and decoders with Channel 2 enabled in CV28; any other loco still has
  to be alone to show.
- **Polarity is lost**: the front end has one comparator section per current
  polarity, but they are combined through a NAND before the opto
  (`command_station_design.md`, "Gate stage as actually built"), so firmware
  sees only "an excursion happened". That matters for orientation below.

## A. Presence → DCC Detection Protocol (4a)

Specified by the OpenLCB *DCC Detector Working Note* (still a draft; the note
says it has been implemented in several products and works for its served use
cases).

- A detector sends a **PCER** whose Event ID is: 6-byte detector unique ID
  (normally its node ID) · 2-bit status · 14-bit DCC address.
  - status `0b00` unoccupied/exit, `0b01` occupied facing West, `0b10` facing
    East, `0b11` occupied, orientation unknown.
  - address: high bits `0x38` = short, `0x39` = consist, `0x3800` = "track is
    empty", anything else = long (S-9.2.1.1 / RCN-218 encoding).
  - Example from the note, detector `06.80.99.30.03.50`, loco 3S:
    `…F8.03` arrives (orientation unknown), `…38.03` leaves; `…F8.00` "track is
    empty" arrives, `…38.00` leaves. "Track empty" events are optional.
- The detector must answer Verify Events / Identify Producers with its events or
  range. Consumers configure the detector's ID themselves (it cannot be
  discovered), and may consume the whole 16-bit tail as a range.
- **JMRI consumes this today**: `OlcbReporter` (since 5.3.5). Its system name is
  the detector's base event ID (`<detector ID>.00.00`); it announces itself as a
  consumer range, and any PCER inside the range updates the reporter with the
  address, or removes the loco on an exit. Entry direction bits map to
  forward/backward, unknown to unknown; `0x3800` arrival clears the reporter.
  Later fixes for orientation and for several RailCom reporters are in JMRI
  PRs 15466 and 15468.

**Design for this node**

- Detector ID = the command station's node ID `05.01.01.01.94.01`, so the JMRI
  reporter is `…94.01.00.00`. **Since 2026-11-27** the CDI's Detector Event ID, and
  since 2026-11-28 by default the node ID with `0A` for its first byte
  (`work_plan.md`, "RailCom Detector"). Where other detectors' IDs come from, as
  learned 2026-12-07 from the OpenLCB list (Andrew Crosland, from Balazs Racz in
  private correspondence; not in any published document yet): `06.8x.xx.yy.yy.yy`,
  x.xx a 12-bit DCC manufacturer ID and yy.yy.yy the manufacturer's (the note's own
  example `06.80.99.…` is manufacturer 0x099, TCS); `06.9x` for manufacturers without
  one, assigned by the OpenLCB group. The Unique Identifiers TN expects the `06` range
  to hold "virtual Node" IDs that a device provides, though the standard itself still
  says no event IDs may be defined from it. TCS's detectors follow this (Bob Jacobsen,
  the same list). `0A` stays right for a home layout; `06.9x` would be the way to a
  detector ID that is unique beyond it.
- **Entry** the first time a full address is reconstructed from an ADR1/ADR2
  pair; **exit** after a configurable quiet period (start at ~1 s, tune on the
  bench — an ADR pair needs two cutouts and several locos on one track collide).
  Send only on change, never per cutout.
- **Orientation `0b11` (unknown)** — the note explicitly allows this for a
  detector that has no hardware to tell current direction apart, which is this
  board. A future board revision could bring the two comparator outputs out
  separately if West/East ever matters.
- Optional "track is empty" pair, per the note's example.
- Declare the producer range: the whole 16-bit tail is 2^16 events, but the
  vendored library's `event_range_count_enum` tops out at 2^15, so register two
  ranges of 32768. The main node has exactly 2 producer ranges configured
  (`USER_DEFINED_PRODUCER_RANGE_COUNT`). **Replaced 2026-12-07** (below,
  "Identify Producers"): the station answers for the range itself, as one range.
- Needs `OPENLCB_COMPILE_DCC_DETECTOR` turned on (currently commented out) for
  the encode helpers.
- **Core discipline**: RailCom decode runs on Core 1, LCC on Core 0. Core 1 pushes
  `{address, seen}` into a small single-producer/single-consumer ring; Core 0
  drains it from `loop()` and sends the PCER. The same channel is what 4d needs to
  deliver a POM result. Do not call the LCC library from Core 1.
- Only RailCom-equipped decoders are visible.

**Implemented 2026-09-20 (4a); bench test reported passed the same day**

- `src/railcom_datagram_decoder.*`: a new address callback, fired whenever an
  ADR1+ADR2 pair reconstructs a full address (short / long / consist; address 0
  is never reported). It also passes the address of the packet the reply
  followed.
- `src/application_callbacks/callbacks_presence.*`: the tracker (Core 1), the
  Core 1 → Core 0 ring (16 events), and the emitter (Core 0). An address must
  be reconstructed **twice within 1 s** before an entry event, so one corrupted
  read cannot announce a loco; an **exit** follows when it has not been heard for
  **5 s** (2 s until 2026-11-01; 200–60000; since step 5 it is the CDI's "RailCom Presence Timeout", stored in the
  EEPROM and applied at boot; `pexit <ms>` on the console is a temporary override). Only entry/exit are sent — no
  "track is empty" pair, no periodic refresh. Two producer ranges (2 × 2^15)
  are registered on the command station node before login. Events wait until
  the node is logged in.
- `OPENLCB_COMPILE_DCC_DETECTOR` is now on.
- Serial console: `presence` lists what is tracked and the counters; `pexit`.
- Events (detector `05.01.01.01.94.01`): 3S enters `…94.01.F8.03`, leaves
  `…94.01.38.03`; long 1234 enters `…C4.D2`, leaves `…04.D2`; consist 5 enters
  `…F9.05`. Checked against the working note's own examples.

**Identify Producers (written 2026-12-07, not run; `work_plan.md`, "RailCom Detector:
answering Identify Producers").** Balazs Racz's openlcb/documents PR 196 (open; approved by
Bob Jacobsen 2026-09-29) adds rules to the note's Interactions section. An Identify Producers
for an event in the range gets Valid or Invalid by whether the loco is in the block (exit:
Valid when it is not). West and East get Unknown from a detector that cannot tell them apart,
and every event from one that sends no exits. The event ending `.00.00` gets a Producer
Identified Valid for every loco in the block, then its own answer, then a Producer Range
Identified for the whole 64k range. So a consumer that starts late can learn what is present.
Until then the library answered every such query Unknown, since the range was registered with
it. Now `callbacks_presence.cpp` answers them, and the range is no longer the library's. It
takes the queries in `callbacks_can.cpp`'s on_rx (the bus and the hub's links alike) and
answers from what its PCERs have said, so no answer contradicts an event already sent. It also
announces the range as one 64k range, at login and to every Identify Events. The track-is-empty
events are answered Unknown, since none are produced. The Booster does the same (its
`booster_presence.cpp`).

**JMRI setup (from JMRI's source):** add a Reporter on the LCC
connection with system name `MR05.01.01.01.94.01.00.00` (`M` is JMRI's default
LCC prefix). It should then show `3` on entry and clear on exit.

**Bench test that also settles an open question — SETTLED: YES (user report,
2026-09-20).** With loco 3 on the track and only address 5 commanded (`loco 5`),
`presence` tracked loco 3 and its "after a packet for a different address" count
climbed: **the bench decoder answers packets addressed to other locos, so
un-commanded locos are visible** (one decoder type; the loco-3 decoder is the only
one tried). What that leaves open is under "Bench results" below. The test as it
was written: RCN-217's wording on when a
decoder sends its address on Channel 1 could not be checked here (no PDF tools;
web sources only say "after every packet to a mobile decoder"). Two readings:
decoders answer only packets addressed to *them*, or they answer packets for
*any* mobile address. Test: loco 3 on the track, `loco 5` at the console (commands
address 5, which nothing answers), then `presence`. If loco 3 is tracked and its
"after a packet for a different address" count grows, decoders answer other
addresses' packets, and **un-commanded locos are visible too**. If loco 3 never
appears, only locos the command station is addressing can be seen — which is
still what JMRI throttles are driving, but not "everything on the track". Either
way the tracker works; this only says how far to trust "not seen".

**Orientation — what it would take.** Fixing or rebuilding the NAND stage as
designed does not add it; that stage is exactly where polarity is thrown away.
Reportable needs three things:

1. *Hardware:* keep a polarity-specific signal. The smallest change is one more
   opto carrying ONE comparator section's output (before the NAND) to a spare
   GPIO, alongside the existing combined path. (Section 2, `+`=REF_PLUS, goes low
   on a positive excursion of SENSE; section 1 on a negative one.)
2. *Firmware:* clear a latch when the cutout opens, and read it when Channel 1
   closes — a pulse on the polarity input means one orientation, none means the
   other. The RP2350's GPIO edge status can be that latch. The decoder's whole
   reply is one polarity, so one input is enough. `_orientation_of_sighting()`
   in `callbacks_presence.cpp` is the one place it plugs in; the event changes from
   `0b11` to `0b01`/`0b10`.
3. *Calibration:* which comparator means West is fixed by how the sense resistor
   sits against Rail A/B (RCN-217: West = positive across Rail A − Rail B while
   the decoder transmits). Put a loco on the rails each way round once.

Two locos in opposite orientations in the same cutout would fire both
comparators; that case has to fall back to "unknown".

## B/C. CV programming → Memory Configuration space `0xF8` (4b, 4c, 4d)

This is the part the plan item did not anticipate, and the larger one. It is
what JMRI's DecoderPro needs to program CVs through an LCC command station.

**The convention** (JMRI `OlcbProgrammer`, OpenMRN `TractionCvSpace`; *not* in the
adopted Train Control standard, which defines only spaces `0xF9` and `0xFA` —
this is a de facto convention between those two implementations):

- Space **`0xF8`**, byte-addressed, **address = CV number − 1**, one byte per
  read/write. (OpenMRN additionally exposes an indexed form for CDI editors:
  index at `0x7F000000`, value at `0x7F000004`.)
- **Ops mode / POM**: the target is the **train node** for the address (found with
  the same node-ID guess as throttles). A read becomes a POM CV verify; the
  RailCom value is the reply. A write becomes a POM write; RailCom ACK is success.
- **Service mode / programming track**: JMRI's global programmer sends *Identify
  Producers* for `09.00.99.FE.FF.FF.00.02` (`IS_PROGRAMMINGTRACK_EVENT`) and uses
  whichever node answers as the target. **Your own log already shows JMRI asking**
  (`Rx: :X199146FEN090099FEFFFF0002;`) — nothing answers today, so DecoderPro's
  service-mode programmer reports "No programming track found".
- Error codes JMRI understands: `0x2031` no loco, `0x2032` verify failed,
  `0x2033` no RailCom reply, `0x2034` garbage RailCom response, `0x2035`
  programming-track short, `0x1021` disabled, `0x1042` unimplemented, `0x1080`
  invalid arguments. JMRI deliberately treats a POM write's `0x2033` as success.
- Reference timing (OpenMRN): POM read packet sent twice, wait 500 ms for RailCom,
  retry up to 10× on unknown responses, give up after ~2 s.

**Library gap** (closed locally by 4b, below) — the vendored OpenLcbCLib could not host this without a change:

1. Its memory-config handlers dispatch a fixed list of spaces (`0xFF`…`0xF9`,
   `0xEF`); anything else is rejected as "address space unknown". There is no
   `0xF8`.
2. The read handler is two-phase (ACK, then produce the reply in the same call;
   the write handler follows the same pattern). There is a "delayed reply time"
   hint for the ACK, but no path for "not ready yet, ask me again". A POM or
   service-mode operation takes up to ~2 s and completes on the other core.

So 4b is a **library extension** (new space + deferred-reply support). Under the
vendored-library rule (`CLAUDE.md`) that means a dated change in the vendored
copy, an entry in `upstream_fixes/`, and a drafted proposal to Jim Kueneman for
the user to submit — this is a feature rather than a bug fix, so raise it with him
before writing much. Blocking the LCC loop for up to 2 s instead is technically
possible but is not proposed.

Reusable on our side: the service-mode task engine (direct/paged/register CV
read/write with completion callbacks), the POM packet builders, and the RailCom
POM/ACK decode already validated on hardware.

**Implemented 2026-09-20 (4b); bench test reported passed the same day**

- **Library** (local change L1, [upstream_fixes/README_openlcb.md](upstream_fixes/README_openlcb.md);
  proposal for Jim in [upstream_fixes/PROPOSAL_dcc_cv_space.md](upstream_fixes/PROPOSAL_dcc_cv_space.md);
  patch in `upstream_fixes/patches/openlcb_dcc_cv/`): space `0xF8` in the datagram
  dispatch, the read/write dispatchers, Get Address Space Information and
  `node_parameters_t`; and a new `src/openlcb/openlcb_application_dcc_cv.{c,h}`,
  behind `OPENLCB_COMPILE_DCC_CV` (on in `openlcb_user_config.h`).
- **How a request is answered.** The datagram handler still sends Datagram Received
  OK (Reply Pending) first, as for every space. Then it calls the application's
  `dcc_cv_read` / `dcc_cv_write` hook (fields in `openlcb_config_t`), which returns
  `S_OK` (value in `*value`), an OpenLCB error code, or
  `OPENLCB_DCC_CV_RESULT_PENDING`. On *pending* the library keeps `{node, requester,
  address, command}` in a 4-slot table and the application later calls
  `OpenLcbApplicationDccCv_complete(handle, result, value)`; `OpenLcbConfig_run()`
  then builds and sends the reply datagram. One CV (one byte) per request. If the
  application never completes, the library answers `0x2011` after 8 s.
- **Cross-core rule for 4c/4d.** The hooks run on Core 0 inside `OpenLcbConfig_run()`
  and `complete()` takes no lock, so it must be called from Core 0 too. The DCC work
  (service-mode engine, POM packets, RailCom result) runs on Core 1; it hands its result
  to Core 0 the way `callbacks_presence` hands over presence events, and `loop()` calls
  `complete()`.
- **What JMRI does with it** (read from OpenLCB_Java's `MemoryConfigurationService` and
  JMRI's `OlcbProgrammer`; not observed yet):
  - It re-sends a request that has had no reply for **3 s**, three sends in all, and then
    reports failure. So a slow operation makes JMRI send the *same request again* while the
    first is still running. The library absorbs an identical outstanding request (no second
    operation on the track; the one reply answers both), and its 8 s timeout reply lands before
    the third try runs out.
  - A **write** waits for the reply datagram too when the ack carries Reply Pending, which
    the library always sets — so a POM write's `0x2033` (no RailCom) comes back as a Write
    Reply Fail, and `OlcbProgrammer` then counts it as success.
  - **Do not advertise a reply delay** (the `config_mem_*_delayed_reply_time` hooks): OpenLCB_Java
    computes the wait as `1 << (flags & 0x0F) * 1000`, which for any non-zero exponent is a
    nonsense number of milliseconds (`*` binds tighter than `<<`); with exponent 0 it uses 3 s. Left unset.
  - Unknown `0x2xxx` codes come out as a sequence error, unknown `0x1xxx` as not implemented;
    the codes it knows are `OPENLCB_DCC_CV_ERROR_*` in `openlcb_application_dcc_cv.h`.
- **The application side of 4b was a fake.** `src/application_callbacks/callbacks_dcc_cv_stub.*`
  (loud in its header) answers with made-up values and touches no decoder. It exists to
  exercise the library. Because the train nodes and the command station node share one
  `node_parameters_t`, *both* serve `0xF8`; the hooks tell them apart by
  `node->train_state` (train node → POM, command station node → service mode).
  **Since 4c the stub answers for train nodes only** (the command station node's `0xF8` is
  real, next section), and **since 4d it is OFF by default**: `DCC_CV_BENCH_STUB` is 0, real POM
  answers a train node, and the stub is dormant. Set it to 1 to run the table below — a train
  node's `0xF8` then answers fake INSTEAD of POM, and the boot banner says so. It is kept only
  because the timeout, retry-absorption and synchronous paths in the table cannot be reproduced on
  demand with real CV work; delete `callbacks_dcc_cv_stub.*` (and the two lines in
  `callbacks_dcc_cv.cpp`, the include and the `#if DCC_CV_BENCH_STUB` branches) once the 4b bench
  test has been done.
- Space `0xF8` is declared with `highest_address = 0x00FFFFFF` (the 24-bit CV range of
  RCN-217 extended addressing), not 1023, so the library's overrun clamp — which adds a byte to a
  transfer ending one byte short of the top; see the ledger — cannot touch CV 1023. The
  application hook range-checks the CV.

**Bench test for 4b.** Set `DCC_CV_BENCH_STUB` to 1 in `callbacks_dcc_cv_stub.h` and flash; the
console prints `*** ...EXCEPT that DCC_CV_BENCH_STUB is 1` at boot. In JMRI, on the LCC connection,
open an **ops-mode programmer for address 3** (that talks to loco 3's train node, which exists at
boot) and read and write CVs from the basic programmer. The stub answers by CV *number*:

| CV | Stub does | JMRI should show |
|---|---|---|
| 1–999, 1006–1024 | answers after 300 ms; a read returns the last value written there this power-up, else `0xA5` (165) | the value, after a short wait; write OK; read-back = what was written |
| 1000 | answers at once (the synchronous path); read `0x5A` (90) | 90 |
| 1001 | fails at once, `0x2031` | "no locomotive detected" |
| 1002 | fails after 300 ms, `0x2033` | read: no acknowledge; **write: OK** (JMRI's own rule) |
| 1003 | never completes; the library answers `0x2011` after 8 s | a failure after ~8–9 s; the console has **one** "read CV 1003" line — JMRI's re-sends at 3 s and 6 s are absorbed silently, so they must not add lines |
| 1004 | answers after 4 s (read `0x44`, 68) | exactly one result, after ~4 s, despite JMRI's 3 s re-send |
| 1005 | completes from inside the hook (read `0x77`, 119) | the value, on the next loop pass |

Also worth a look in the console log: no `library refused it (stale handle)` line for CV 1004
(that would mean the timeout beat the stub). This confirms the library and the JMRI dialogue, not
any CV work — nothing is sent to a decoder.

**Implemented 2026-09-20 (4c); bench test reported passed the same day — the command station node as
JMRI's programming track**

- **Code:** `src/application_callbacks/callbacks_dcc_cv.{h,cpp}` (its header has the full design). No
  library change: 4c is application code on top of 4b.
- **Finding it.** The command station node registers as a producer (status Valid) of `09.00.99.FE.FF.FF.00.02`,
  "node is a DCC programming track", before its first login. JMRI's global programmer asks for that event
  with Identify Producers when its connection starts, and also acts on a Producer Identified that arrives
  later (from JMRI's source), so it is found whichever of JMRI and the node starts first; JMRI does not look
  at the status. So the service-mode programmer no longer reports "No programming track found" (the first
  bench log shows JMRI asking, with nothing answering). The event is not in the vendored library's
  `openlcb_defines.h`; the value is from JMRI (`IS_PROGRAMMINGTRACK_EVENT`) and from an OpenMRN-based command
  station (`FixedEventProducer<0x090099FEFFFF0000U | 2>`, balazsracz/openmrn_cue).
- **Doing it.** Core 0's hook posts the request and returns *pending*; Core 1 runs it on the service-mode
  engine (`DccApplicationCommandStationServiceTrack_direct_read_cv` / `_direct_write_cv`, the console's
  `read` / `write`) and posts the result; Core 0's `loop()` calls `OpenLcbApplicationDccCv_complete()`. One
  request slot and one result slot, each published by bumping a byte counter that only the writing core
  touches; one operation at a time (a second gets a temporary error at once — JMRI sends one at a time). CV
  1..1024, direct byte mode only (the only mode JMRI's OpenLCB programmer offers).
- **Service mode is entered once and never exited.** `exit_service_mode()` stops the service track's encoder,
  which leaves the bridge at a constant polarity — DC — so the LCC path avoids it (recorded in
  `upstream_fixes/README.md`, "Observed, not fixed"). Being in service mode while idle sends nothing.
- **"No locomotive" needs a workaround.** A direct-mode read is eight "is this bit 1?" verifies and always
  completes `SUCCESS`, so an empty track reads as `0`, the same as a CV that holds 0. To avoid telling JMRI
  zeros for silence, a read that comes back 0 is followed by a read of CV 8 (manufacturer ID, non-zero on any
  real decoder): non-zero → a decoder answered and the 0 is genuine; else `0x2031` no locomotive. A write that
  fails to verify gets the same check to choose between `0x2031` and `0x2032` verify failed. The proper fix is
  a trailing verify-byte in the library's direct read (suggested in `upstream_fixes/README.md`, not applied).
- **Answers.** `S_OK`; `0x2031` no locomotive; `0x2032` write did not verify (decoder present); `0x2020`
  engine busy (also: refused, another operation running); `0x1080` CV out of range; `0x2080` for an engine
  result that should not happen; `0x2035` programming-track short (since 2026-09-21, Phase 5: the short
  circuit protection cuts the track and the operation that was running answers this when it ends — see
  `callbacks_protect.h`; bench test pending). **Not produced:** `0x2033`/`0x2034` (POM only).
- **How long** (computed from the engine's packet counts, 8-9 ms per verify packet, three retries per
  unacknowledged verify — not measured): a CV read takes about 1 s (all ones) to 2.5 s (all zeros); a write
  about 0.3 s; concluding "no locomotive" on an empty track takes about 5 s (a zero read, then the CV 8 probe;
  a failed write about 3.5 s). The library answers `0x2011` at 8 s, JMRI re-sends at 3 s and 6 s (absorbed)
  and gives up at about 9 s, so those all fit; a slow decoder or a heavily noisy track would not.
- **Console:** `cvstatus` (requests, results by kind, CV 8 probes, what is in flight). Each operation prints two
  lines, `LCC CV read CV 3 requested -> programming track` and `LCC CV read CV 3 -> 4 (0x4), 1023 ms` (or
  `FAILED 0x2031 no locomotive detected`).
- **Not this section:** a *train* node's `0xF8` (JMRI's ops-mode programmer, POM) is step 4d, next.

**Bench test for 4c.** Flash. The boot banner says the node is the DCC programming track for JMRI's
service-mode programmer (and that a train node's `0xF8` is still a fake). In JMRI, on the LCC connection, open
a service-mode (programming-track) programmer — the Comprehensive Programmer, or DecoderPro's, set to the
programming track — in *Direct Byte* mode. (I could not check JMRI's menu names from here.)

1. **Found:** it should no longer complain "No programming track found". In the CAN log JMRI's
   `Identify Producers` for `090099FEFFFF0002` gets a Producer Identified from `05.01.01.01.94.01`, and the
   node's own login announces the same event.
2. **Empty programming track:** read CV 1. After about 5 s JMRI reports "no locomotive detected". The console
   shows `read CV 1 requested`, then `FAILED 0x2031 ... ms` (~5000), and `cvstatus` counts one probe.
3. **Decoder on the programming track** (the one Phase 2 validated with the console: `read 1` / `read 3` gave 3 / 4):
   read CV 1, 3 and 8 — compare with the console's `enter`, `read <cv>`. A CV that reads 0 on that decoder
   should come back 0, not "no locomotive" (the CV 8 probe found the decoder), and cost an extra second.
4. **Write:** write CV 3 to a new value, read it back, put it back. A write should take about 0.3 s.
5. **Nothing else broke:** JMRI throttle control, power, presence events (4a) and the ops-mode fake (4b) work as before.

If a request never completes, `cvstatus` shows it "in flight"; after 20 s Core 0 abandons it and says so.

**Implemented 2026-09-20 (4d); bench test reported passed the same day — a train node's `0xF8` is ops mode
(POM over RailCom)**

- **Code:** the same `callbacks_dcc_cv.{h,cpp}` (its header has the design): the hooks dispatch on
  `node->train_state`, so JMRI's ops-mode programmer for an address reaches that address's train
  node and the DCC address to program is the node's own (`OpenLcbApplicationTrain_get_dcc_address()`,
  read on Core 0 at hook time). The POM state machine runs on Core 1, ticked from `loop1()`. Two small
  additions elsewhere: `RailcomDatagramDecoder_set_pom_callback()` (a decoded Channel 2 POM datagram is
  handed to `CallbacksDccCv_on_pom_datagram(address, value)`) and `CallbacksPower_main_track_is_on()`.
  `CallbacksDccCv_on_pom_datagram()` is the "RailCom result for address X" entry point the 4e booster
  relay should feed, so a local and a remote detector reach the same code.
- **Read.** A POM CV *verify* packet (value 0) is sent to the loco twice back to back; a RailCom decoder
  answers with the CV's real value in a Channel 2 POM datagram (ID 0) in the next cutout, whether or not
  it matches (what the console's `pom` command is written around; see "Not verified" for how far that
  was checked). The datagram's address
  tag is the one decoded from the packet's own bytes, so a long-address loco is matched correctly. No
  answer in 350 ms → send again, four attempts in all (~1.4 s), then `0x2033`. OpenMRN does the same
  with 500 ms and about 2 s in total.
- **Write.** The write packet goes out four times back to back (the standard wants a POM write to reach
  the decoder at least twice; OpenMRN also sends four), then after 120 ms the CV is **read back**. Same
  value → success. A different value → asked again up to three times (the decoder may still be
  storing it), then `0x2032` write did not verify. No answer at all → `0x2033`, which JMRI's programmer
  counts as *success* for a POM write ("we swallow the NO_RAILCOM error for writes", in its source): it
  cannot tell a decoder without RailCom from one that did not hear the packet, and after a write to the
  decoder's own address (CV 1, 17, 18, 29) nothing is left at the old address to answer. Confirming
  writes is a choice this station makes — most command stations don't — and if some decoder's read-back
  legitimately differs from what was written, making a mismatch non-fatal is one line (`_pom_got_reply`).
- **Answers.** `S_OK`; `0x2033` no RailCom reply; `0x2032` write did not verify; `0x1021` main track
  power is off (returned at once — with LCC Emergency Off no packet goes out and nothing can answer, so
  waiting out the attempts would blame RailCom for nothing); `0x2020` engine busy; `0x1080` CV out of range.
  **Not produced:** `0x2034` garbage response and `0x2031` for POM. The library's Channel 2 decode keeps
  only complete datagrams, so a bare ACK/NACK, a BUSY and a garbled reply all look like silence, and
  RailCom silence is `0x2033` whatever its cause.
- **One operation at a time, across both kinds**: an ops-mode operation blocks a programming-track one and
  vice versa (the second gets `0x2020`). JMRI sends one at a time; two programmer windows working at once
  would collide. Splitting the lane per kind is easy if that ever matters — the two need different hardware.
- **How long** (an estimate, not measured): a read of a decoder that answers takes tens of milliseconds
  (a packet pair, then the cutout), concluding "no RailCom reply" ~1.4 s, a confirmed write ~0.2 s, an
  unconfirmed one ~1.5 s. The library answers `0x2011` at 8 s.
- **Console:** `pomread <address> <cv>` and `pomwrite <address> <cv> <value>` run the *same code* as JMRI's
  ops-mode read/write without LCC and print `Console POM read CV 8 (loco 3S) -> 151 (0x97), 43 ms`
  (address ≥ 128 is treated as long). `cvstatus` now counts POM requests and results too.
- **Which decoders:** those that answer a POM verify with a Channel 2 POM datagram. A decoder without
  RailCom (or with it switched off, CV28) reads as "no RailCom reply", and a write to it cannot be
  confirmed (JMRI shows success).
- **The fake stub is off** (`DCC_CV_BENCH_STUB 0`); see the 4b section for what it is still good for.

**Bench test for 4d.** Loco 3 (the ESU that answered `pom 3 9 40`) on the powered main track.

1. **No LCC first:** `pomread 3 8` at the console prints the manufacturer ID (151 for ESU) within about
   100 ms; `pomread 3 1` gives 3. This validates the RailCom path on its own. If it prints
   `FAILED 0x2033` after ~1.4 s, use `rcverbose` and the existing `pom 3 8 0` + `rcread 3`.
2. **Write:** `pomwrite 3 3 <n>` on a harmless CV (CV 3, acceleration; note the old value first with
   `pomread 3 3` and put it back). It should print `= <n>` in about 0.2 s.
3. **JMRI ops-mode programmer, address 3:** read CV 1, 8 and 29; write CV 3 and read it back.
4. **Negatives:** `pomread 9 1` (nothing at address 9) → `FAILED 0x2033` after ~1.4 s, and JMRI shows "no
   acknowledge" for a read but success for a write (its rule). Press JMRI's power button to switch the
   layout off, then read: an immediate `0x1021 main track power is off`. Switch it back on.
5. A **long-address** loco, if you have one, is untried: JMRI's ops-mode programmer for it goes to a node ID
   `06.01.00.00.C0..E7.xx`, and the packet carries the two-byte long address.

Finally re-run the 4c programming-track checks: both kinds share one pipeline.

## D. Dynamic data → `actual_speed` (optional)

RailCom Ch2 DYN carries speed. Train Control's `Query Speeds` reply has an
`actual_speed` field and `train_state_t` already has it. The datagram decoder does
not decode DYN yet ("payload decode not implemented"). Low value until a consumer
wants it; not scheduled.

## E. Booster districts (deferred)

A booster's detector sees its own district only. Its **presence** needs no relay —
it produces DCC Detection events under its own node ID, and consumers subscribe to
each detector (built 2026-11-13: `LCC_RPiPico_Booster`'s `booster_presence.*`). Its
**POM replies** do need to get back to the command station that sent the read; there
is no standard for that (TCS's B-106 documents only that "RailCom data transmission
over LCC must be enabled"). Because both nodes are ours, a custom relay is possible:
designed below. **Requirement to keep in mind:** give the command station one internal
entry point that receives "a RailCom result for address X" so the local detector and a
future remote one feed the same code.

### The POM relay (designed and written 2026-11-13, both sides; passed on the layout 2026-11-26)

**Passed 2026-11-26** (the Booster's `int_v1_bringup.md` C6 step 4, both int_v1 boards on the layout):
with locomotive 143 in the Booster's district, out of this station's detector's reach, JMRI's ops-mode
reads of CV 1 and CV 3, the writes of CV 3 and back, and the console's `pomread 143 1` were all answered.
The Booster's `d` counted 22 relays sent and none lost. The station's `relay` counted 22 received and none
malformed, and its `cvstatus` 14 relayed POM replies, 7 taken as the answer. There are several relays per
read because the station repeats each POM packet.

- **The booster's side** is in `LCC_RPiPico_Booster` (`track_power.cpp`, `booster_railcom.cpp`). The
  pairing is checked by `tools/sim_track_power.py` there. To send the event with payload, the
  booster's OpenLcbCLib was re-vendored to this station's copy: its August copy could not frame one on
  CAN.
- **The station's side** is `callbacks_relay.*`, with `CallbacksDccCv_on_relayed_pom()`, as described
  under "On the station" below.

**What the station needs.**
- A POM read here (`callbacks_dcc_cv.h`) sends the verify packet twice. It waits 350 ms for a Channel 2
  POM datagram (ID 0), up to four attempts.
- A reply counts only if its cutout followed this station's own read packet, judged from the packet's
  bytes. This is the strict rule. The library's address tag names the *next* packet, which is wrong
  whenever another loco's packet comes between.
- So a relayed reply has to carry **the packet its cutout followed**, not just an address. The 350 ms
  leaves plenty of time for LCC.

**What the booster has to do: match each cutout to its packet exactly.**
- **Why it is needed:** the booster decodes the DCC itself (`track_power.cpp`), but from a 5 ms timer,
  behind the cutouts its reader times from gp21. A guess such as "the last POM packet seen" could tag an
  old reply with a newer packet: a write's read-back starts 120 ms after the write, and the next
  operation can follow at once. That is the mix-up the strict rule exists to prevent.
- **Each half-bit gets a position.** The PIO pushes every half on its own (autopush at 1 bit, not 32).
  A DMA channel copies them into a 1 KB ring of one byte per half, 60–120 ms of DCC. It runs with the
  RP2350's endless transfer count, so nothing re-arms it.
- **Each cutout records a position.** gp21's falling edge records the DMA's count (the halves so far)
  with the cutout's sequence number. The packet's end bit is in the ring by then: its last edge comes
  about 26 µs before the cutout.
- **The decoder pairs them.** Still every 5 ms, it reads the ring. When it passes a cutout's position,
  the packet that ended within the last few halves is that cutout's packet: the end bit, plus the half
  the cutout cut short. With no valid packet there, the cutout has no packet.
- **Frames find their packet.** The reader's frames (`booster_railcom.*`) carry the same sequence
  number, so the loop pairs each frame with its packet.
- **Checked by simulation.** `tools/sim_track_power.py` gains cutout positions to check the pairing.

**Which frames go.**
- A frame goes when its Channel 2 has bytes and its packet is a configuration-variable access to a
  locomotive. That means an instruction byte `111x xxxx` (RCN-214: the long form 1110, which covers POM
  and XPOM, and the short form 1111) after a short (1–127) or long (0xC0–0xE7) address.
- Speed and function packets' Channel 2 traffic stays on the booster.
- Every such frame goes. A read sends two verify packets and a write four, and the station takes the
  first reply that fits.

**The message.**
- **The event:** a PC Event Report with payload, `<booster node ID>.B0.10`. It sits in the fixed block
  CS Phase 16 sets aside in each booster's own event space (.B0.00 status, .B0.01–.04 control). The
  booster registers it as produced.
- **The family format:** when Phase 16's format is written into `LCC_RPiPico_Common`, this goes in with
  it.
- **The payload, after the event ID:**

| Byte | Content |
|---|---|
| 0 | Format version: 1 |
| 1 | Flags: 0 (reserved) |
| 2 | P: the packet's length without its check byte (2–8) |
| 3 … 2+P | The packet's bytes |
| 3+P | R: Channel 2's byte count (1–6) |
| 4+P … 3+P+R | Channel 2's raw 4/8 codewords |

- **Size:** at most 18 bytes after the event ID, 26 in all, or four CAN frames. That is more than
  OpenLcbCLib's BASIC payload holds, so the booster sends it from a larger buffer.
- **Raw codewords, not a decoded datagram.** The station decodes them with the same OpenDccCLib code as
  its own detector's bytes, so the two paths cannot disagree.
- **Why an event and not a datagram:**
  - The booster need not know the station's node ID.
  - OpenLcbCLib calls `on_pc_event_report_with_payload` for every such report, consumed or not. So the
    station declares nothing, as Phase 16's status reports intend.
  - There is no datagram acknowledgement to handle.
  - The cost is that every node sees it, which POM's rarity makes negligible.

**On the station** (written 2026-11-13, `callbacks_relay.*`).
- **Core 0,** `on_pc_event_report_with_payload`: an event ending in .B0.10 with version 1 goes into a
  Core 0 → Core 1 ring. Other versions, and lengths that do not fit, are dropped.
  - The library calls it once for each node of the pool. Only the station node's copy is taken, as
    the turnouts and the Accessory Map do.
- **Core 1** (`CallbacksRelay_run()` in `loop1`): it decodes the codewords with the library's
  `DccRailcomUtilities_decode_ch2()`, the decoder the local detector's bytes go through.
- **The POM entry:** a POM datagram goes to `CallbacksDccCv_on_relayed_pom()` with the relayed packet.
  - It and the local `CallbacksDccCv_on_pom_datagram()` share one test,
    `_packet_is_our_read()`, so a relayed reply counts by exactly the rule a local one does. That is
    the single entry point this section asked for.
  - The test reads only the first three bytes, so the check byte the relay leaves out does not
    matter.
- **Not counted as presence here:** each booster reports its own district.
- **Two detectors hearing one reply** (a loco across a gap): the first that fits wins, and the rest
  arrive when nothing waits.
- **Console:**
  - `relay`: what came in, what was malformed, and what went to the programmer;
  - `cvstatus`: the relayed replies, and how many were taken;
  - `pomtrace` (diagnostics build): marks a reply RELAYED, with the booster's node ID.

**What the pairing gives the booster too.** A Channel 2 reply counts as a sighting of the packet's loco,
the station's rule of 2026-11-02. So two locos in one district still show while they collide in Channel 1.

**Not covered:**
- An XPOM read's longer reply is carried, but the station's POM code reads only the 8-bit POM datagram
  today.
- Channel 1 is not relayed: presence stays local.
- The programming track is the station's own.

**Build order:**
1. The booster's half positions, DMA and pairing, with the simulation.
2. Its Channel 2 decode and sightings.
3. The relay sender.
4. The station's ring and the entry point taking the packet.
5. The bench: a loco in a booster's district, read and written from JMRI's ops-mode programmer.


**An electrical path instead, seen 2026-11-12.** Mike Dunston's MRC command station sends
RailCom back over the LCC cable's DCC pair (his CS v0.81 schematic, page 7, "RailCom
Mosfet bridge for OpenLCB Power Station interface feedback support":
https://atanisoft.github.io/Nexxt-HW-doc/cs/CommandStation-v0.81-schematic.pdf).
- In the cutout, a FET bridge connects a 100 Ω ±15 % load across the pair: four 24.9 Ω
  resistors, with the middle at ground.
- A comparator reads the A half (49.8 Ω to ground) against a 101 mV reference, so about
  2 mA. Its output goes onto the same UART line as his track detector.
- Two digital transistors (DTC143T), one across each half, flag a large current on a
  "short" line, which the track detector shares.
- So a booster can put its district's RailCom on the pair, and the station decodes it like
  its own track's.

Neither of our int_v1 boards can do it as built:
- The CS's repeater (U1) brakes the pair in the cutout. The DRV8874's current sense reads
  its low-side FETs, one of them in a brake, so it would see a booster's current. But it
  could not be used:
  - ALT_CS goes only to R113 and C114, not to the Pico.
  - C114's 10 nF across 15k4 (τ ≈ 150 µs) is far too slow for 250 kbaud.
  - The sense's error below 0.4 A is ±30 mA, the size of a RailCom bit's current.
- The Booster's input is two 6N137s, which only receive. To send, it would need a current
  driver onto the pair, switched on during the cutout (it already sees the cutout on gp21).
- While one booster sends, every other booster's input must still read the cutout.

So this is a next-spin choice for both boards, against the LCC relay above, which needs no
hardware.

## Order of work and why

1. **4a presence events** — no library change, immediately visible in a JMRI
   reporter, and it builds the Core 1→Core 0 reporting channel that 4d needs.
2. **4b library groundwork for `0xF8`** — proposal to upstream first, then implement.
   Implemented locally 2026-09-20 (ledger L1, bench test reported passed); the proposal
   to Jim is drafted but not posted.
3. **4c programming-track node** — the service-mode engine already exists; needs
   the producer event plus `0xF8` on the command station node. Built 2026-09-20
   (`callbacks_dcc_cv.*`), bench test reported passed.
4. **4d POM on train nodes** — `0xF8` on every train node, wired to POM packets and
   the RailCom result. Built 2026-09-20 (`callbacks_dcc_cv.*`), bench test reported passed.
5. **4e booster relay** — when Booster is activated.

If DecoderPro programming matters more to you than presence reporting, 4b–4d can
go first; 4a is only ordered first because it needs no library work.

## Bench results, and what is still not verified

**Reported 2026-09-20: the 4a, 4b, 4c and 4d bench tests passed** — as they are written in this document;
no logs or numbers were sent. Taken at that, this settles: presence events reach JMRI (4a); the library's
deferred replies work against JMRI (4b); JMRI finds the node as the programming track, reads and writes CVs
on it, and gets "no locomotive" from an empty track (4c); and ops-mode POM reads and writes work, with the
read-back (4d) — which also shows that the ESU decoder answers a POM verify carrying value 0 with the
CV's *real* value, and accepts four back-to-back write packets (the `pomread 3 8` step and the write +
read-back step would not have passed otherwise).

Still not recorded, or never checked:

- **4a's open question is settled — yes** (reported 2026-09-20 after the first "passed": loco 3 was
  tracked while only address 5 was commanded, its "different address" count climbing). Un-commanded locos
  ARE visible, so "not seen" is meaningful wherever packets are being sent. **Two things that answer does not
  cover, both untried:** (a) `railcom_datagram_decoder.cpp` pairs a decoder's ADR1 and ADR2 halves per
  COMMANDED address (the address of the packet before the cutout). The test had one commanded address. With
  several addresses commanded at once, an un-commanded loco's two halves can land after packets addressed to
  different locos and never pair up; if presence misses a loco while several throttles are driving, make the
  pairing global (an ADR1 pairs with the next ADR2 whatever was commanded). (b) Every decoder answers, so two
  RailCom locos in the detector's section still corrupt each other, as noted at the top. Also still open: the
  right exit timeout for presence (2 s was a guess, 5 s since 2026-11-01, `alt_v2_bringup.md` B9; since step 5 it is a CDI setting, so it can be tuned from
  JMRI without a reflash), and whether the JMRI reporter was tried (its system name is from JMRI's source).
- **Measured timings** for 4c/4d. The console prints milliseconds per operation; the figures above are computed
  from packet counts. Worth noting a few (an empty-track read, a decoder read, a POM read/write).
- **A long-address locomotive**, end to end: its node ID (`06.01.00.00.C0..E7.xx`), the POM packet's
  two-byte address, and the presence event. Untried.
- **The CV 8 probe** (4c) misclassifying a real decoder — no report of it, still an assumption that CV 8 is
  non-zero and readable in direct mode on whatever decoder goes on the programming track.
- **JMRI's reaction to `0x2032`** from a POM read-back that legitimately differs from what was written
  (some decoders clamp or re-map a value): whether its ops-mode window aborts a "write all". Making a
  mismatch non-fatal is one line (`_pom_got_reply`).
- How TCS's command stations relay booster RailCom (undocumented publicly) — 4e. One answer,
  from MRC's design, is in section E: RailCom read back over the LCC cable's DCC pair.
- The library patch for Jim applies to his current HEAD (`git apply --check`) but was compiled
  only against the April snapshot this repository vendors.

## Sources

- DCC Detector Working Note — [DccDetectorWN.txt](https://github.com/openlcb/documents/blob/master/drafts/generated/DccDetectorWN.txt), and its West/East orientation change, [openlcb/documents PR 194](https://github.com/openlcb/documents/pull/194); its Identify Producers rules, [openlcb/documents PR 196](https://github.com/openlcb/documents/pull/196) (open as of 2026-12-07)
- Unique Identifiers — [UniqueIdentifiersS.txt](https://github.com/openlcb/documents/blob/master/standards/generated/UniqueIdentifiersS.txt) §5.8 (`06`), §5.12 (`0A`); [UniqueIdentifiersTN.txt](https://github.com/openlcb/documents/blob/master/standards/generated/UniqueIdentifiersTN.txt) §2.5.8, §2.5.12
- JMRI [OlcbReporter.java](https://github.com/JMRI/JMRI/blob/master/java/src/jmri/jmrix/openlcb/OlcbReporter.java), [OlcbProgrammer.java](https://github.com/JMRI/JMRI/blob/master/java/src/jmri/jmrix/openlcb/OlcbProgrammer.java), [OlcbThrottle.java](https://github.com/JMRI/JMRI/blob/master/java/src/jmri/jmrix/openlcb/OlcbThrottle.java); reporter fixes [PR 15466](https://github.com/JMRI/JMRI/pull/15466), [PR 15468](https://github.com/JMRI/JMRI/pull/15468)
- OpenMRN [TractionCvSpace.hxx](https://github.com/bakerstu/openmrn/blob/master/src/openlcb/TractionCvSpace.hxx) / [.cxx](https://github.com/bakerstu/openmrn/blob/master/src/openlcb/TractionCvSpace.cxx), [TractionDefs.hxx](https://github.com/bakerstu/openmrn/blob/master/src/openlcb/TractionDefs.hxx)
- OpenLCB_Java [TractionControlRequestMessage.java](https://github.com/openlcb/OpenLCB_Java/blob/master/src/org/openlcb/messages/TractionControlRequestMessage.java) (the `MPH` speed constant), [MemoryConfigurationService.java](https://github.com/openlcb/OpenLCB_Java/blob/master/src/org/openlcb/implementations/MemoryConfigurationService.java) (the 3 s retry, the write-waits-for-reply rule and the reply-pending timeout expression, 4b)
- Train Control standard text — [TrainControlS.txt](https://github.com/openlcb/documents/blob/master/standards/generated/TrainControlS.txt) (memory spaces `0xF9`/`0xFA` only)
- TCS RailCom support note — [docs.tcsdcc.com](https://docs.tcsdcc.com/wiki/Support_-_RailCom%C2%AE)
