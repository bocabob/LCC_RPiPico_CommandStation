# Pull request #2 — service-mode hang and crash fixes

Posted 2026-09-19 as [PR #2](https://github.com/JimKueneman/OpenDccCLib/pull/2) from `bocabob:fix/service-mode-hangs`
(built with `git am patches/service_mode/*.patch`; the patches apply to upstream `a02ba69`). Everything below the `---`
is the description as posted, verbatim.

**Title:** Service mode: check primitive return values (silent hangs) and skip unwired detect stages (crash)

---

Found enabling service-mode CV programming on an RP2350 command station (a private project built on this
library, DRV8874 programming track) against a real decoder. Two bug classes, three commits:

| # | Commit | What was wrong | How it showed up |
|---|---|---|---|
| 1 | Service mode: check begin_operation() in the preset/page-select handoff | The address, paged and register primitives start a second operation from the first one's completion callback and ignore `begin_operation()`'s result. If the shared context isn't idle, nothing is queued, but the primitive's state has already moved on. | State stuck at COMMAND / DATA_ACCESS, no completion callback, and every later call of that primitive rejected. Fixed by inspection (same pattern as #2); not separately reproduced. |
| 2 | Service mode tasks: fail with BUSY when a primitive cannot start | The task orchestrators (direct, paged, register, detect) ignore the primitives' bool result, with the same consequence one level up. | `detect` on a real decoder hung for 10-20 minutes with no output. With the checks it completes in a few seconds, reports direct/paged/register supported, and CV reads return real values. |
| 3 | Service mode detect: skip stages whose primitive is not wired | `detect` calls every probe unconditionally; `dcc_config.c` leaves a probe's pointer NULL when its `DCC_COMPILE_SERVICE_MODE_*` flag is off. | With ADDRESS mode compiled out, `detect` called a NULL pointer once paged/register finished and crashed the MCU (the DCC output froze repeating the last packet). |

On failure the primitives/tasks return to IDLE and report `DCC_SERVICE_MODE_BUSY` through the existing
callback (or return false from the public entry points, like the existing guards).

## Tests

- No existing test is affected by inspection: every primitive mock in the task tests returns `true` by default
  (`*_return = true` in each `SetUp`) and none sets it to `false`, and the detect tests always wire all four
  probes. Nothing in the suite covers a failing primitive or an unwired stage.
- **No new tests are included, and the suite has not been run** (Linux/macOS-only build; this was prepared on
  Windows). Every changed file compiles cleanly (`arm-none-eabi-gcc -fsyntax-only -Wall -Wextra`, zero warnings)
  under upstream's `command_station` test config (all service-mode flags on), and the series applies to a fresh
  checkout with `git am`.
- Tests worth adding, using the existing mocks: a primitive mock returning `false` -> expect
  `DCC_SERVICE_MODE_BUSY` through `on_complete`/`on_detect` and the state back at IDLE (per primitive and per
  task, including a follow-up call that must be accepted); `detect` with a NULL `address_verify` (and with
  NULL `paged_verify` / `register_verify` / `direct_verify_bit`) completes without calling it.
