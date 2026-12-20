# OpenLcbCLib pull request draft — L4, a train echoes a throttle's commands

**Posted 2026-09-26 as [PR #15](https://github.com/JimKueneman/OpenLcbCLib/pull/15).** Drafted 2026-09-25 for `JimKueneman/OpenLcbCLib`, from `bocabob:fix/listener-source-id`
(fork clone `C:\GdriveBG\Arduino\OpenLcbCLib`, one commit `aba49614` on upstream `master` `9e290859`; also saved as
`patches/openlcb_listener_source_id/`). This is the upstream form of local fix L4 (`README_openlcb.md`), with the
`[local L4]` markers left out. It is independent of the L3 pull request; either can go first. Everything below the
`---` is the description as posted, verbatim.

**Title:** Fill in source_id for messages from a train listener

---

## Fill in source_id for messages from a train listener

A train forwards a listener's own commands straight back to it.
- **Where:** `_forward_to_next_listener()` (`protocol_train_handler.c`) skips the listener that sent the command by comparing `entry->node_id == incoming->source_id`. On CAN a received message carries only the sender's alias: nothing fills in `source_id`, so it is 0 and the skip never matches.
- **Why it matters:** JMRI attaches itself as a listener of the train it drives. Every speed and function command it sends comes back to it with the forwarded flag set.

**Change:** the CAN receive side fills in `source_id` when the sender's alias belongs to a registered listener.
- **`alias_mapping_listener.{c,h}`:** a new `AliasMappingListener_find_by_alias(alias)`, beside `_find_by_node_id()`. It returns NULL for alias 0, so a listener whose alias is not resolved yet never matches.
- **`can_rx_message_handler.{c,h}`:** a new optional `listener_find_by_alias` in `interface_can_rx_message_handler_t`. `CanRxMessageHandler_single_frame()` and `_last_frame()` call it just before the message is queued, and fill in `source_id` only if it is still 0. NULL means the feature is not linked in, so existing configurations are unchanged.
- **`can_config.c`:** wired to `AliasMappingListener_find_by_alias` under `OPENLCB_COMPILE_TRAIN`, next to the other listener hooks.

It relies on the listener's alias being resolved, which the existing listener verification does when a listener attaches.

**Tests:**
- `alias_mapping_listener_Test.cxx`: `find_by_alias` finds a resolved entry, and returns NULL for an unknown alias, for alias 0 (an entry not resolved yet), after unregister, and after a flush.
- `can_rx_message_handler_Test.cxx`:
  - a single frame from a known listener gets its Node ID;
  - one from any other sender keeps `source_id` 0;
  - with the lookup not linked in, `source_id` stays 0 and nothing is looked up;
  - a multi-frame message gets its Node ID when the last frame completes it, and nothing is looked up while it is still being assembled.

**What I checked here:**
- `-fsyntax-only -Wall -Wextra` with the ARM GCC from the Arduino-Pico core, across every `src/openlcb`, `src/drivers/canbus` and `src/utilities` source, in all eight `test/user_config` configs. The diagnostics are identical to `master`'s.
- Both test files compile in the `typical` config against a small gtest stand-in, with no new warnings.
- I can't run GoogleTest on this machine.

**Bench:** the same change is in [LCC_RPiPico_CommandStation](https://github.com/bocabob/LCC_RPiPico_CommandStation) (RP2350 + MCP2517FD), with JMRI 5.17.1 throttles. Before: every speed and function command JMRI sent came back to it as a forwarded copy in the CAN monitor. After: no forwarded copies, and throttles behave as before. Tested on real hardware.

🤖 Generated with [Claude Code](https://claude.com/claude-code)
