# Proposal (U9) — idle-backoff auto-refresh in the DCC packet scheduler

**Drafted 2026-09-22, not posted.** Everything below the `---` is the text to post, as an issue (or a
discussion) on [JimKueneman/OpenDccCLib](https://github.com/JimKueneman/OpenDccCLib) — the heading and
this preamble are notes for us. It is a new behavior, not a fix, so like L1 on the OpenLcbCLib side it
goes up as a proposal with the patch offered, not as a pull request first. The ledger entry is U9 in
[README.md](README.md); the patch is
[patches/idle_backoff_refresh/0001-Idle-backoff-auto-refresh.patch](patches/idle_backoff_refresh/0001-Idle-backoff-auto-refresh.patch).

Before posting:

1. **Bench test, not just simulated.** This has NOT run on real hardware yet — see "Testing" below for
   exactly what has and has not been checked. Update that paragraph once LCC_RPiPico_CommandStation's
   Phase 6 bench list (`work_plan.md`) covers it.
2. **Copyright line** — set whatever you want published; the local files don't add one (they only touch
   existing files, none of which are new).
3. This grew out of raising `USER_DEFINED_TRAIN_NODE_COUNT` from 4 to 32 for our own project, not out of
   anything wrong with the existing scheduler at small pool sizes — say so if that context is useful,
   drop it if not.

**Title:** Proposal: idle-backoff auto-refresh, so a large scheduler pool doesn't dilute refresh rate for
actively-changing packets

---

## What

Give `DccScheduler_run()`'s auto-refresh round-robin two speeds instead of one: a slot with a command
that just changed is refreshed every round, same as today; once that has been resent a few times (long
enough to survive one lost packet) it drops to a much slower "keep-alive" cadence, freeing its round-robin
turns for slots that are still actively changing. A new real command on that slot immediately returns it
to full-rate refresh.

Two new `uint8_t` fields on `dcc_scheduler_slot_t` (`prompt_sends_left`, `cold_countdown`), a small tick
function called once per packet cycle, and a two-pass `_select_refresh()` (any slot still owed a prompt
send always wins the cycle over every merely-due cold slot, so a real command is never queued behind a
batch of keep-alives — see "How the two passes came about" below). No public API changes;
`DccScheduler_insert()` and `_run()` keep their existing signatures.

## Why

A command station with many locomotives in its scheduler pool but only a few actually being driven at
any moment — the common case, not the exception, once the pool is sized for a realistic roster rather
than "how many are moving right now" — spends round-robin turns equally on all of them today. With N
auto-refresh slots the round trip is roughly N packet cycles regardless of how many of those N locomotives
anyone is actually adjusting, so a large pool directly costs the responsiveness of the few that matter.

A DCC decoder does not need to be told an unchanged command often; S-9.2 sets no minimum refresh rate for
one. It needs to hear a *new* command promptly, and something periodically after that mostly so it knows
the command station is still there. Separating those two needs — fast delivery of what just changed,
slow upkeep of what didn't — lets a scheduler pool grow to fit a real roster without that growth cost
being paid by every locomotive whether it needs it or not.

## How the two passes came about

The first draft used one pass: a slot was "due" if it still owed a prompt send OR its cold-backoff
countdown had reached zero, and the round-robin scan returned whichever due slot it reached first from
its current position. Simulating it (not on hardware — a standalone Python model of exactly this state
machine) surfaced a real problem before it reached any real code: several locomotives inserted around the
same real time (a session start, several throttles picked up together) end up with their cold countdowns
loosely synchronized, so a *batch* of them can become due on the same packet cycle. In the one-pass
version, whichever slot the round-robin scan reached first that cycle — cold keep-alive or not — is what
got sent, so a just-issued real command could end up queued behind as many as `SLOT_COUNT - 1` merely-due
keep-alives that happened to sit earlier in the ring: exactly the delay this whole change exists to avoid,
reappearing through a different door. Splitting `_select_refresh()` into two full passes — any
prompt-pending slot first, a due cold slot only if none remain — removes that path entirely: a slot with
a real command pending can never lose its turn to one that is merely due for upkeep, in any ring
configuration. Round-robin fairness is unaffected *within* each tier: several simultaneously-prompt slots
still take turns fairly among themselves (as they must — genuinely simultaneous real commands should
share bandwidth, not queue by coincidence of memory position), and so do several simultaneously-due cold
ones.

## Testing

**Not bench-tested yet.** Both configurations of LCC_RPiPico_CommandStation (the project this was written
for) compile clean with `-Wall -Wextra` with this change; behavior has been checked only by simulation —
a standalone Python model of the exact state machine (not part of either repository), covering: a single
slot's burst-then-settle shape (3 fast sends, then exactly one send every backoff interval); a continuous
stream of changes staying at full rate throughout (no premature backoff while genuinely active); many
slots cold at once not queuing behind each other (each keeps its own independent cadence); one active
slot getting full-rate service among many idle ones; and — the case that found the two-pass fix — one
continuously active slot never delayed by a batch of cold slots recurrently coming due together, checked
over many repeat periods after an initial synchronized start. No unit test in this repository's own
GoogleTest suite has been written or run against it (Windows, same limitation as U1–U8 and L1).
