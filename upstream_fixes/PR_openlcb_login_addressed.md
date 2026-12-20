# OpenLcbCLib pull request draft — L3, addressed messages during login

**Posted 2026-09-26 as [PR #14](https://github.com/JimKueneman/OpenLcbCLib/pull/14).** Drafted 2026-09-25 for `JimKueneman/OpenLcbCLib`, from `bocabob:fix/addressed-msg-during-login`
(fork clone `C:\GdriveBG\Arduino\OpenLcbCLib`, one commit `92541369` on upstream `master` `9e290859`; also saved as
`patches/openlcb_login_addressed/`). This is the upstream form of local fix L3 (`README_openlcb.md`), with the
`[local L3]` markers left out. Everything below the `---` is the description as posted, verbatim.

**Title:** Deliver addressed messages to a node still announcing its events

---

## Deliver addressed messages to a node still announcing its events

A node that has sent Initialization Complete but is still sending its Producer/Consumer Identified messages drops every message addressed to it.
- **Where:** `OpenLcbMainStatemachine_handle_try_enumerate_first_node()` and `_next_node()` hand the incoming message to a node only when `run_state == RUNSTATE_RUN`. After Initialization Complete a node spends a few more passes in `RUNSTATE_LOAD_CONSUMER_EVENTS`, `RUNSTATE_LOAD_PRODUCER_EVENTS` and `RUNSTATE_LOGIN_COMPLETE`. Anything addressed to it in those passes is freed without a reply.
- **Why it matters:** the Message Network standard makes a node answerable from Initialization Complete on, and other nodes act on that. JMRI sends its Traction controller-assign request about a millisecond after a new train node's Initialization Complete, and it does not re-send it. So the first throttle on a locomotive that has no train node yet hangs.

**Change (`openlcb_main_statemachine.c`):** a new `_node_accepts_message()` replaces the two `run_state == RUNSTATE_RUN` checks.
- In `RUNSTATE_RUN` a node gets every message, as before.
- In the three states above it also gets **addressed** messages, except Identify Events addressed (`MTI_EVENTS_IDENTIFY_DEST`). That reply would use the event enumerators the login is still using to send the Identified messages.
- Global messages still wait for `RUNSTATE_RUN`. The login already announces the node's events, so a global Identify Events in that window loses nothing.
- The states are listed rather than compared, because their values are not in login order (consumer 11, producer 12, login complete 13, but producers are sent first).
- Sibling dispatch (a node's messages to other nodes on the same device) is unchanged.

**Tests (`openlcb_main_statemachine_Test.cxx`):**
- first-node path: Traction, Verify Node ID addressed and SNIP request are processed in each of the three states;
- Verify Node ID global and Identify Events addressed are not;
- nothing is processed before Initialization Complete (reserve ID, alias map definition, load Initialization Complete);
- next-node path: an addressed message is processed during login, a global one is not.

**What I checked here:**
- `-fsyntax-only -Wall -Wextra` with the ARM GCC from the Arduino-Pico core, across every `src/openlcb`, `src/drivers/canbus` and `src/utilities` source, in all eight `test/user_config` configs. The diagnostics are identical to `master`'s.
- The test file compiles in the `typical` config against a small gtest stand-in, with no new warnings.
- I can't run GoogleTest on this machine.

**Bench:** the same change is in [LCC_RPiPico_CommandStation](https://github.com/bocabob/LCC_RPiPico_CommandStation) (RP2350 + MCP2517FD), a DCC command station that creates a train node when JMRI 5.17.1 first asks for a locomotive. Before: the first throttle on a new locomotive hung. After: JMRI takes the new locomotive on the first try, and every early query is answered. Tested on real hardware.

🤖 Generated with [Claude Code](https://claude.com/claude-code)
