# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

See [../LCC_RPiPico_Common/LCC_NODE_STANDARD.md](../LCC_RPiPico_Common/LCC_NODE_STANDARD.md) for cross-project conventions (toolchain, board versioning, dual-core contract, CDI/EEPROM handling, naming). This file documents only what is specific to this node.

**Repository (2026-12-20):** `origin` is the public `bocabob/LCC_RPiPico_CommandStation`, which starts that day
with one commit. The history before it is the private, archived `bocabob/LCC_RPiPico_CommandStation_archive`,
the local remote `archive` (`git log archive/master`): commit hashes the documents cite from before
2026-12-20 are there. It holds material from others that the user does not publish (its
`archive/third_party_notes.md`), so never push `archive/*` refs or old commits to `origin`, and never
write that material back into this repository's files.

## Status

Phases 0–7, 9 and 11–15 (Phase 14 completed 2026-10-03), Phase 10's basic accessories, and the
refinements of 2026-10-02 are built and validated on real hardware. `work_plan.md` has the details
and the dated history of every phase. Still open:
- **Phase 8**, the LCC-cable DCC repeater: on alt v2's J3, 100 Ω as built, the level, the cutout (a brake), a short and the DC with the main track off were checked 2026-11-02 (`alt_v2_bringup.md`). On int_v1's 2.2 Ω (C1, 2026-11-24): ±11.2-11.6 V into
  100 Ω at 12 V, on the 8.5 V line at about 9 V; U1 chops a short at 2.25-2.5 A, about 2.7 W in each of
  R7/R8. The Booster's input stage has followed alt v2's J3 since its int_v1 Part B (2026-11-17). The two integrated boards ran together on the layout 2026-11-26 (the Booster's `int_v1_bringup.md` C6): its input stage read this station's packets with none bad and its cutouts paired with them, and the two districts were in phase across the gap. A held short at the jack puts about a quarter of VM, in watts, into each of R7/R8 (found 2026-11-12). int_v2 adds two PTCs after them (2026-11-13, schematic); int_v1 as built has none (`work_plan.md` Phase 8). On int_v2 (`int_v2_bringup.md` C1, 2026-12-20) a held short at the jack trips one in about a second at 12 V and 0.36 s at 24 V, R7 no warmer than 30 °C; on the layout (C5) the Booster's int_v1 read this station's packets through them with none bad. The S-9.1.2 §5 label is int_v2's too, on its silkscreen (the user, 2026-11-28); int_v1 gets none. The DCC stream runs on with the main track off since 2026-11-02, so a station trip does not cut the boosters through J3 (`work_plan.md` Phase 16; bench-passed, `alt_v2_bringup.md`). Decided
  2026-10-10 to meet S-9.1.2: R7/R8 100 Ω → 2.2 Ω, and a 10 kΩ bleed resistor across
  `ALT_L`/`ALT_H`. In `RPiPico_CS_int_v1` since 2026-10-10 (the bleed is R11). Alt v2 stays as
  built (built 2026-10-27; int_v1 supersedes it), so don't propose changes to its design.
- **Alt v2 bring-up** (built 2026-10-27): the checklist is `alt_v2_bringup.md`, card alone first,
  then on the Node board with the `CS_TRACK_HW_ALT_V2` build. Part A passed 2026-10-27, Part B
  2026-11-01 (B9's comparison with v1C dropped: a different driver). The repo selects
  `CS_TRACK_HW_ALT_V2` (trip range 9684/8800). B11, the re-check on the final firmware (core 6.3.2), and the repeater on J3 as built passed 2026-11-02. Going back to v1C is the
  same three edits (`alt_v2_bringup.md` B0) the other way, and a USB load.
- **int_v1 bring-up** (built 2026-11-22, all at once on a hot plate): **passed 2026-11-24**, C5 (the
  layout run) the last (`int_v1_bringup.md`). The repo selected it, hardware version "int_v1", until int_v2's B0 (2026-12-17). Findings:
  - A3 found FB401 open, a joint A1's look had passed.
  - B8: at 8 A the board ran hotter than alt v2 (D5 80 °C, measured under insulation).
  - B9: at 24 V a loaded edge floats and rings about 2.4 MHz at J1. That leaves one short dip at the
    bus's far end, and no decoder minded it on the layout. The snubbers R210/C212 and R211/C213 stay
    unfitted.
  - C3-5: with the main track at 8 A the programming track lost every ACK. The bench decoder's were only
    5.1-6.0 mA over its idle, against a 6 mA threshold. The threshold has been per board since: 3 mA on
    R112's 24.3k (`SVC_ACK_THRESHOLD_MA`).
  - C3-5f: a touch already on the glass at boot, most likely a scope lead, switched the main track on. The
    panel now takes no touch until it has seen the glass clear (`_poll_touch()`).

  Optional checks left: A3's hot plug, A5's back-feed, B2 5b, B6 3-4. The reset gesture's single-button
  and short-hold cases passed 2026-11-28.
- **int_v2 bring-up** (JLCPCB-built, arrived 2026-12-16; KiCad `RPiPico_CS_int_v2`, repo
  `LCC_RPiPico_CommandStation_Board`): **passed 2026-12-20**, C5 (the layout run, with the Booster's int_v1) the last. The checklist is `int_v2_bringup.md`, int_v1's order with v2's
  changes. A1-A6 passed 2026-12-17, with A6b: the detector trips each way at DC, RC_DIR as the firmware assumes. The repo selects int_v2 since its B0
  (2026-12-17, hardware version "int_v2"; 741,856 bytes on core 6.5.0, no warnings), which booted on
  the board that day: node ID 05.01.01.01.94.FD. B1 (both tracks off, and the reset gesture: Blue alone boots normally) passed 2026-12-18. B2 (main track on, no load), B3 (the supply reading) and B4 (`mcal` x1.0570, kept) and B5 (the programming track, reads at 6.9 A on the main) passed 2026-12-18, and B6, passed 2026-12-19 (RC_DIR read East and West, the defines set to the rule below; a reply steps 48 mV, 26.9 mA, in R4; no framing error in 5736 frames, though the detector stretches every low 1.4 µs). Which way is West: J1 pin 2 (KOUT) on the rail to the right looking West, for now; a CDI selection is planned (the user, 2026-12-19; `work_plan.md`). B7 (short circuits, at 12 V and on the layout's 15 V supply) passed 2026-12-19: derailments trip on the chop count (139-173 in 5 ms), a dead short at J1 on the fault line, SP no lower than about −68 mV. B8 (8 A, 2026-12-19, on standoffs with foam under the bridge, since its Pico is underneath): D5 and D6 about 83 °C without a fan (int_v1 80/77 on a mat), 50-52 °C with a 40 mm fan 13 mm above them. B9 (24 V) passed 2026-12-19: edges 0.40-0.50 µs, a loaded edge rings 5-7 crossings at 2.4-3 MHz as int_v1's (snubbers stay unfitted), VM under 27 V through derailments with the electrolytic C210, SP no lower than −68 mV. C1, the repeater at the LCC jack, passed 2026-12-20 (the bleed 9.98 kΩ, the S-9.1.2 label legible): checks 1-3 2026-12-19 (about ±11.4 V into 100 Ω at 12 V; S-9.1.2's ±8.5 V needs VM of 9.5 V or more, as on int_v1), and check 4 2026-12-20: a held short there trips a PTC about a second in at 12 V and 0.36 s in at 24 V, R7 no warmer than 30 °C, and DCC returns at the same level once the PTC cools. C2 (LCC: JMRI, settings both ways, its programmer, the injection at 15 and 24 V, CAN at 8 A, the first on JLC's Y301) passed 2026-12-20. C3 (the 7" and 10.1" panels, reset, headless, no interference at 8 A, a touch at boot) passed 2026-12-20. C4 (WiFi: joining, pings near the power stage at 8 A, the web page's update, an int_v1 image refused, JMRI's roster and turnouts, JMRI's Download Firmware, back on CRC 19cec1e4) passed 2026-12-20. C5 (the layout run with the Booster's int_v1: two locomotives, presence with orientation, POM, the Booster reading this station's DCC through F1/F2 with none bad, the gap, a short, the programming track, Layout Power) passed 2026-12-20. Optional checks not run: A5's back-feed, A6 5, B8 5b, B9 6/6b. On 2026-12-18 the tip of a scope ground clip touched U402, the injection buck, with VM on, and burned it (`int_v2_bringup.md`, after B6 check 2: recovery R1-R6); a new U402 was fitted 2026-12-19 and works. B2: RX on GP27 stays high through the drive and the cutouts; the display and JMRI over WiFi run. What is new on it:
  - the ground-level RailCom detector (U601, IC601) with RC_DIR on gp15, and West/East in `presence`;
  - F1/F2 on the repeater;
  - the fan on J402;
  - JLC's parts, C210 now an electrolytic.

  The risk A4 checked before any firmware did not show (2026-12-17): while U201 sleeps the detector's 680k
  bias could have lifted the comparator inputs past the LM393B's range, and a low RC_DIR at boot would
  make Blue alone a factory reset. KIN read 0.49 V and both outputs were high; B1 repeats the gesture.
- **Phase 10 leftovers:** the route test (needs more equipment), and extended accessories (signal
  aspects) with a real signal decoder. They were built 2026-10-10 on OpenDccCLib's #19 fix (our
  #18), and the bench (2026-10-10) checked the packet bytes the station sends against the standard;
  there is no signal decoder on the bench (`work_plan.md` Phase 10).
- **4e**, the Booster → command station POM relay: both sides written 2026-11-13, passed on the layout
  2026-11-26 (the Booster's `int_v1_bringup.md` C6 step 4: with the loco out of this station's detector's
  reach, JMRI's ops-mode reads and writes and the console's `pomread` were all answered through the relay)
  (`railcom_lcc_reporting.md`, section E). A booster pairs each cutout with its packet and sends Channel 2
  after CV-access packets as `<booster ID>.B0.10`. Here, `callbacks_relay.*` takes it on Core 0 and decodes
  it on Core 1, and `CallbacksDccCv_on_relayed_pom()` judges it by the same `_packet_is_our_read()` as a
  local reply. Console `relay`.
- **Phase 16**, the boosters on the station's display (`callbacks_boosters.*`, `page_boosters.cpp`): written
  2026-11-13, bench-passed with the Booster's int_v1 on the layout: 2026-11-26 (its C6), mostly from the
  console, and the page's own checks and the rest 2026-11-28 (`work_plan.md` Phase 16). It follows `LCC_RPiPico_Common`'s `BOOSTER_STATION_PROTOCOL.md`:
  each booster's status record (`<ID>.B0.00`) and meter report, kept on Core 0, up to 8; present, lost
  (15 s without a record), missing (a remembered one not heard within 30 s of login, asked three times, 3
  minutes apart, with a global Verify Node ID); `.B0.01`-`.04` sent from the station node. The Status
  page's [Boosters] row opens the Boosters page: this station's main track first, then each booster, with
  [On] [Off] [Reset]. This station's row acts on this track alone and sends nothing on LCC
  (`CallbacksPower_district_*()`), as the Status page's [Track Power] does since 2026-11-25. The CDI's Trip Scope (default this district only) decides whether a
  trip here sends Emergency Off. Accessory commands and POM go on while a booster is on with this track
  off (`CallbacksPower_any_district_on()`). Console `boosters`, `booster <n> on|off|reset|ask`, `boosters
  forget` (`work_plan.md` Phase 16, "Built", and its bench checks).
- **Layout Power** (the user, 2026-11-25; bench-passed on int_v1 with the Booster 2026-11-28,
  `int_v1_bringup.md` C7; `work_plan.md`, right after Phase 16, has the record): the Status page's first row has two buttons. [Track Power], left,
  is this track alone, nothing on LCC (`CallbacksPower_district_toggle()`); until 2026-11-25 it was the
  layout's. [Layout Power], right, is JMRI's power button exactly (`CallbacksPower_layout_toggle()`) and
  shows the layout as JMRI sees it (`CallbacksPower_layout_is_on()`, Core 0): set with the four events'
  published status, by every Emergency Off / Clear Emergency Off consumed and every one this station
  sends, since it never hears its own. A new sender of either event must go through `_publish_state()`.
  The Throttle page's power circle is the layout's too, as JMRI's throttle window's (the user, 2026-11-25).
- **The refinements of 2026-10-05** (`work_plan.md`, last section), bench-passed the same day:
  the Settings and Locomotives pages, the RailCom row and button, the Console page's scroll-bar
  spots, the CDI's "Display and Console" segment, and console `reboot`, `factoryreset`, `trains`.
  One background per button, text legible on it (the user's rule). From 2026-10-05 to 2026-10-08
  a button's font 2 text was drawn without its background box, which the old library drew in the
  wrong color; the new one does not (`DisplayUi_button_text_color()`).
- **The display library switch, 2026-10-08** (`work_plan.md`, "Display library RPiPico-RA8876",
  bench-passed 2026-10-08): RPiPico-RA8876, pages drawn out of sight and then shown,
  clear-then-draw redraws inside `DisplayUi_Steady` (no blink), the Console in the controller's ROM
  font with hardware scrolling.
- **Phase 17**, managing the station without JMRI (Pico 2 W build only; planned 2026-10-11).
  17a (bench items ticked by the user, 2026-10-13): console `wifi` commands (handed to Core 0 by
  `ConfigMemHelper_request_wifi_*()`, stored through `ConfigMemHelper_config_mem_write()` like a CDI
  write), the on-screen keyboard (`page_keyboard.cpp`, `DisplayUi_keyboard()`), and the Settings
  page's WiFi row. 17b, the station's own web page for its CDI (`callbacks_web.*`,
  `web/index.html`): bench-passed 2026-10-13 (Firefox on a PC and on Android; saving both ways
  with JMRI, the commands, a firmware upload over WiFi). Its idle checks go through `_idle_ms()`: a progress stamp
  later than the pass's `now` once wrapped `now - since_ms` and cut every multi-write reply. 17c
  bench-passed 2026-10-13: WiFi Off / On / Access Point (On the default; On with no
  network name opens the access point), the access point a second interface in `callbacks_hub.cpp`
  (the core's `CYW43` as AP, which does not wait, with the core's DHCP server; `lcc-cs-xxxxxx`,
  `CS_WIFI_AP_PASSWORD`, `CS_WIFI_AP_ADDRESS` 192.168.42.1), `wifi ap`, and the Settings page's
  WiFi row redone ([Network Credentials] with a two-field keyboard; [WiFi] cycling, applied by
  `ConfigMemHelper_run()` 3 s after the last tap). 17d bench-passed 2026-10-14: a firmware
  update from the web page (`POST /fw`, 4 KB pieces streamed into the upgrade session; the page
  loads itself again afterwards), an identity marker in every image (`src/firmware_identity.*`),
  checked by the page, by the station for the web and for JMRI's Download Firmware alike, the
  image's CRC-32 to tell images apart exactly, and the CDI's "Web Page" setting (Open, the default
  / Settings Only / Closed; console `web open|settings|closed`; the Settings page's cycling
  [Web Page]). Test copies for the refusals: `build/fw_test/` (not in git). Still open in
  `work_plan.md`'s Phase 17 checks: none (the RAM check passed 2026-10-14: the hub's protection
  holds JMRI's connection, console `net` shows lwIP's use, and the roster read waits out JMRI's
  connect burst; bench-passed 2026-10-14). An EEPROM write during an ACK
  measurement does not need the programming-track bus rule (bench 2026-10-14, console
  `eestress`).
- **Phase 19**, DCC accessory enhancements (planned and built 2026-10-22). 19a-19c bench-passed
  2026-10-23: 19a, the accessory keypad (its signal command checked by the bytes the console
  prints, since no signal decoder is on the bench); 19b, the Accessory Map
  (`callbacks_accy_map.*`, CDI segment at origin 320); 19c, the map on the Turnouts page and its
  line editor (`page_accy_edit.cpp`). Still open: 19d (routes, accessory CVs on the main), only if
  wanted (`work_plan.md` Phase 19).
- **Phase 20**, the display on the web page (Pico 2 W build only; the user's request, 2026-11-02). 20a,
  view only, bench-passed 2026-11-05 (`work_plan.md`): DCC timing with a viewer on matches the records
  from before it (57.84-58.22 µs), and an hour with two viewers left the C heap where it was. 20b
  (touch from the browser, the Web Screen setting) is bench-passed 2026-11-05 (`work_plan.md`). 20c (a
  headless station's screen) is bench-passed 2026-11-05 too. Android Chrome tablets lose the station's
  `.local` name until rebooted while the station answers mDNS correctly; they use its address
  (`work_plan.md`, after 20c, has what was ruled out).
  What a change has to respect:
  - Pages draw through `DisplayUi_Canvas` (`display_ui.h`), which has exactly the library calls they
    use. A new call does not compile until it is added there and in `web/index.html`'s
    `screenCommand()`, so the browser's copy cannot silently miss one.
  - While a browser asks, each call also goes into a 16 KB ring (`src/display/screen_mirror.*`), which
    the page's Screen tab reads through `GET /draw?since=N` and replays on a canvas. The station cannot
    hold a screen (1.2 MB) or read one back in reasonable time, so it sends what is drawn, not pixels.
  - No fonts are sent (the user, 2026-11-03): a string carries the box the station worked out in its own
    font's widths, and the browser fits its own font into it. So positions match the panel and letter
    shapes differ.
  - A browser that joins or falls behind gets the page drawn again from scratch on the hidden screen
    (`_repaint()`, at most once per 2 s), so `enter()` can now run on a page in use. It must check
    `DisplayUi_repainting()`, and not close what is open or reset what a finger is doing; and the shell
    keeps `_dragging` through it, or a held momentary function would never get its `release()`.
  - One web page with two tabs (the user, 2026-11-03). `/#screen` opens straight on the screen. The CDI
    is read when Settings is first shown, and `/draw` is asked for only while the Screen tab shows.
  - lwIP here has no SO_REUSE, so a port cannot be bound while any connection on it remains (TIME_WAIT
    lasts 2 minutes), and `WiFiServer::begin()` fails silently. So the web server and the hub both
    start and stop through `src/net_listen.*`, and retry every second if the port cannot be had.
    `NetListen_start()` aborts what is left on the port, so call it only with your own connections on
    it closed. It reaches under `WiFiServer`: check it after a core update.
  - A browser's finger (20b, the Web Screen setting View and Touch) rides on `/draw` as its state
    (`&b=&t=&f=&x=&y=`, `screen_mirror.h`), and goes through the shell's same `_finger_down()`,
    `_finger_move()` and `_finger_up()` as the panel's, so pages cannot tell them apart. One finger at a
    time: the panel's wins, then the first browser's touch until it lifts. The shell takes one thing it
    did per 50 ms poll, and a finger with no request for 500 ms counts as lifted, so a momentary
    function ends when a tab closes. The setting is read at every request; View Only ignores the
    finger, Off answers `/draw` 403.

What each part is and the facts a change has to respect:
- **DCC generation (Phases 0–1).** Timer (since 2026-09-26): two claimed hardware alarms, the
  58 µs tick and the RailCom one-shot, with their own interrupt handlers on Core 1. The whole
  interrupt path runs from RAM: the driver's functions through `__not_in_flash_func()`, the
  library's through `DCC_ISR_FUNC` (OpenDccCLib's hook, our #17). A new function called from
  either interrupt must be placed in RAM the same way; check with the linker map that nothing on
  the path is at a `0x10…` address. A claimed alarm's interrupt has to be enabled in
  `timer_hw->inte` as well as at the NVIC. The tick's alarm fires `DCC_TICK_EARLY_US` (4) before it
  is due and the tick waits in RAM for its microsecond: an interrupt waits out Core 1's flash
  fetches, 2-4 µs at times, and S-9.1's t1d allows 3 µs between a '1' bit's halves (2026-11-01;
  on the scope since, '1' halves 57.8-58.2 µs).
  Scope: '1'
  bits 58/58 µs, '0' bits 116 µs -- correct per `dcc_bit_encoder.c`'s tick counting, inside
  NMRA S-9.1's ≥95 µs floor, not a bug.
- **Programming track (Phase 2)**: direct, paged and register CV read/write. Every service-track
  operation goes through `callbacks_cv_activity.*` (see the design-docs table). The library's
  shared DCC timer is counted per start, not per track, and the 58 µs tick stops at 0: so every
  `exit_service_mode()` must follow an `enter_service_mode()` (the console's `exit` enters first
  when not entered), `enter` leaves the library alone while entered, and the boot's `power_on()`
  is never undone (2026-10-28, `_console_enter()` / `_console_exit()`). The Status page's
  [Programming] types them. A write to CV 8 leaves the bench's ESU decoder (CV 8 = 151) silent until
  its power is cycled, every time, so all that followed answered "no locomotive detected" (bench
  2026-11-05; the station does not stick: a CV 8 write with the decoder lifted off, and a read once it is
  back, works). So CV 8 is read only on the Program page, though its (other CV) row can still write it
  for a reset on purpose, and after an LCC or panel write to CV 8 the station cycles the track's power
  itself: on for 2 s, off for 1 s, and the next request waits that out (`callbacks_dcc_cv.h`; bench-passed
  2026-11-05, though not with a factory reset). The console's own `write` does not do this.
  An ACK counts as a margin over the tracked idle current, per board: `SVC_ACK_THRESHOLD_MA` and the
  idle tracker's `SVC_ACK_FREEZE_MA` (`board_configs/CommandStationTrackHw.h`). They are 6/4 mA on v1C
  and 3/2 mA on R112's 24.3k (2026-11-24, `int_v1_bringup.md` C3-5d). `dcc_user_config.h` includes
  `BoardSettings.h` for it, so the board headers must stay preprocessor lines only: the DCC library's C
  files include them.
- **RailCom (Phase 3)**: cutout timing, opto-isolated detector, byte decode; POM read-back
  checked against a LokProgrammer. The cutout steps are scheduled from deadlines, so one step's
  lateness does not carry into the next window edge. Three facts from the alt v2 bench (2026-11-02, `alt_v2_bringup.md`): with a loco drawing current RX is low while the track is driven, so the receiver reads a false 0x80 at each brake, dropped when Channel 1's window opens; bytes past 2 in Channel 1's drain move to Channel 2 only if that drain ran late; and every decoder answers in Channel 1 after a packet for any loco, so two on one detector collide there (S-9.3.2). Channel 2 and POM are not affected. A decoder answers a POM read in the cutout after its second transmission. `loop1()` is now quick enough that the scheduler may dispatch the next packet before a cutout is armed (`RC_NEXT_DISPATCH_US`).
- **LCC (Phase 4).** CAN driver and node visible in JMRI. Traction Protocol → OpenDccCLib
  bridge (`callbacks_train.*`): JMRI throttles drive locos -- speed, lights, functions, short
  and long addresses (long confirmed 2026-09-24). Train commands are queued on Core 0 and
  applied on Core 1 (`CallbacksTrain_dcc_run()` in `loop1`). When the last emergency clears,
  the library itself re-sends each train's Set Speed (TrainControlS 6.2; since the 2026-09-25
  re-vendor). So the CDI's Behavior After Power Returns "stay stopped" (the default) works by
  making that Set Speed 0 in `CallbacksTrain_on_emergency_exited()` first (2026-11-28; until
  then every loco resumed, found in `int_v1_bringup.md` C7 step 3; re-checked in its step 3.5).
  JMRI acquires a train by
  sending Verify Node ID Global at `0x060100000000 | DCC address` (long addresses ORed with
  `0xC000`), *not* via Train Search, so train nodes are created from either path (see
  `callbacks_train.*` and `callbacks_can.cpp`). A Train Search that creates a node treats an
  address over 127 as long even without the search's long flag (a UWT-100 does not set it).
  A train node's SNIP user name is its DCC address ("143", "3 (L)"), made up in
  `config_mem_helper.cpp`; throttles such as the UWT-100 list trains by it. Train nodes live only in RAM and JMRI caches
  their aliases, so the locomotives listed in configuration memory get their nodes re-created
  at every boot; one that is not listed needs its throttle reopened after a reboot. Track power:
  JMRI's power button = Emergency Off / Clear Emergency Off → main track (`callbacks_power.*`).
  The main track is OFF at boot (since 2026-10-02): Emergency Off is announced at login, and
  JMRI's power button or the display's [Layout Power] turns it on ([Track Power]: this track alone).
  A reboot the station plans (`reboot`, JMRI's reboot request, a factory reset, a new node ID) first takes
  the layout off, as [Layout Power] does, and reboots 250 ms later (`CallbacksPower_layout_off_for_reboot()`,
  2026-11-26), so the boosters go off at once, not when the stream stops. When a WiFi client joins the hub
  (JMRI, most often after a reboot dropped it), the station says the layout's state to it, 3 s and 15 s
  later, as Producer Identified Valid (`CallbacksPower_hub_client_connected()`). JMRI asks nothing when
  it reconnects, and its indicator had kept the state it last saw. On and off are MAIN_nSLEEP alone (2026-11-02): the DCC stream starts in `setup1()` and runs for as long as the station runs, because the LCC cable's repeater follows the same two pins, so never call the library's main-track `power_off()` (`callbacks_power.h`). The programming track starts off too (the
  user, 2026-10-30): `setup1()` puts its bridge back to sleep right after the boot's `power_on()`,
  and the first programming request powers it and waits a second for a decoder to wake
  (`callbacks_dcc_cv.cpp`, `SERVICE_RESTORE_SETTLE_MS`).
  With more than one node, an LCC send returning true means accepted, not yet sent, and a send
  returns false when the buffer pool is empty: every sender must retry or count that (all do;
  see `upstream_fixes/README_openlcb.md`).
- **RailCom data on LCC (Phase 4 step 4, `railcom_lcc_reporting.md`).**
  - 4a: presence → LCC DCC Detection events (`callbacks_presence.*`). Decoders answer packets
    for other addresses, so un-commanded locos show up in `presence`. With two on the track Channel 1 collides, so a Channel 2 reply also counts as a sighting (2026-11-02): only the addressed decoder answers there, and the packet its cutout followed names the loco. Since 2026-12-07 (written, not run) it answers Identify Producers and Identify Events for its range itself, by openlcb/documents PR 196's rules, taking them in `callbacks_can.cpp`'s on_rx; the library no longer has the range, which it answered Unknown (`work_plan.md`, "RailCom Detector: answering Identify Producers").
  - 4b: CV access through memory space `0xF8`, the space JMRI's programmer uses. First a local
    library addition (L1); upstream since 2026-09-24.
  - 4c: the command station node as JMRI's programming track (service mode).
  - 4d: a train node's `0xF8` as JMRI's ops-mode programmer (POM over RailCom, with a read-back
    to confirm writes). 4c and 4d are in `callbacks_dcc_cv.*`.
  - 4e: POM replies from a booster's district, relayed over LCC (`callbacks_relay.*`, 2026-11-13).
  - `callbacks_dcc_cv_stub.*` is a **fake** responder (made-up values, nothing reaches a decoder),
    **off by default** (`DCC_CV_BENCH_STUB 0`), kept only for the library's timeout/retry paths.
    It can be deleted whenever it is no longer wanted.
- **Configuration memory (Phase 4 step 5).** The I2C EEPROM (`src/config/`,
  `src/pico/rpi_pico_drivers.cpp`) holds a real CDI (`CDI.xml`, compiled into
  `openlcb_user_config.c`) and the settings behind it:
  - Reset Control, read at boot (238 normal / 51 or 255 clear to defaults at the next reset);
  - behavior after power returns (stay stopped / resume at Set Speed);
  - the RailCom presence timeout;
  - Max Active Locomotives;
  - the 8-slot list of locomotives re-created at boot;
  - Short Circuit Protection;
  - Track Meters (Phase 11), and Track Meter Sensitivity (2026-09-27: an unchanged reading is not
    re-sent, except once a minute);
  - Throttle Screen: latching or momentary for each function button on the display's throttle;
  - DCC Gateway (LCC accessory events -> DCC accessory commands);
  - LCC Hub and WiFi (Phase 14);
  - Display and Console (2026-10-05): the fast clock's 12/24-hour form, and whether the console
    shows the Rx/Tx trace of every CAN frame (`CallbacksCan_set_trace()`; "Debug Messages" on the
    Settings page; hidden by default since 2026-10-13, `CSCFG_TRAFFIC_DEFAULT`);
  - Web Page (Phase 17d, origin 319, appended): Open / Settings Only / Closed, which
    `callbacks_web.cpp` follows on its own (`ConfigMemHelper_web_mode()`);
  - Accessory Map (Phase 19b, origin 320, appended; 8 + 64 x 38 bytes): any LCC event to a DCC
    accessory (`callbacks_accy_map.*`). Its events are matched through `on_pc_event_report`, not
    registered as consumed: the library keeps event lists in every node of the pool.
    `CSCFG_SPACE_HIGHEST_ADDRESS` is 4095 since.
  - Web Screen (Phase 20b, origin 2760, appended; 1 byte): View Only (the default) / View and Touch /
    Off, which `callbacks_web.cpp` reads at every `/draw` (`ConfigMemHelper_web_screen()`; console
    `web screen view|touch|off`). Phase 18 moves it into the Web Page group.
  - Trip Scope (Phase 16, origin 2761, appended; 1 byte): a trip here switches off this district only
    (the default) or the whole layout (sends Emergency Off). Shown right after Short Circuit Protection.
  - Boosters (Phase 16, origin 2762, appended; 249 bytes): Monitoring, and 8 remembered boosters, each a
    node ID and a name as strings, which the station fills itself (`ConfigMemHelper_booster_remember()`).

  `cfgdefaults` resets the settings but keeps the node name, the remembered locomotives and boosters, WiFi,
  the USB port, the Web Page and Web Screen settings and the Accessory Map's lines; `factoryreset` resets all of it
  and reboots. Neither touches the node ID or the main track's current calibration (both in the
  protected region).

  The node ID lives in the protected EEPROM region (`N<12 hex>` then `Y` on the serial console).
  Only the command station node has a CDI or configuration memory; train nodes use their own
  `node_parameters_t` without either. **After ANY CDI change run
  `py tools/check_cdi.py --fix-array`** (it regenerates `_cdi_data[]`, then checks it; nothing
  else notices a stale array or a layout off by a byte), and bump `EEPROM_VERSION` in
  `BoardSettings.h` if any byte moved. The station's web page (Phase 17b) draws its form from the
  CDI itself, so a CDI change needs nothing there; **after any change to `web/index.html` run
  `py tools/build_web.py --fix-array`** (it regenerates the gzipped `src/web/web_page_gz.h`, then
  checks it).
- **Short circuit protection (Phase 5, `callbacks_protect.*`; its header comment is the
  design).** The 58 µs ISR also samples the main track's current sense. A trip is either of
  these, held for the trip time:
  - a peak over the trip current;
  - the driver's nFAULT low for half the readings (a hard short makes the DRV8874 shut down and
    retry instead of chopping, and the current reading almost never sees it).

  On alt v2 the current half judges each 5 ms window's average instead of its peak
  (`MAIN_TRIP_ON_AVERAGE`; the chop count sees the driver's limit). The main track's readings are
  real amps (2026-10-30): the code holds what the hardware typically reads
  (`MAIN_CS_TYPICAL_PER10K`, 9670 for alt v2: the mean of the first card's two DRV8701Es; a stored
  refinement is relative to it, so changing it means `mcal` again), and `mcal <loaded> <no load>`
  refines it per board from the track supply's own current with the load and without (the
  station takes off the no-load current and the cutouts' share itself; the user's rule: no
  arithmetic for the user). The refinement lives in the EEPROM's protected region at +13 (Node
  Standard Rev 29), kept by `cfgdefaults` and `factoryreset`. The main reading is taken every 5th
  tick: an even period made it depend on each power-on (`MAIN_SAMPLE_EVERY_TICKS`).
  A trip cuts the main track and, only with the CDI's Trip Scope set to the whole layout (Phase 16;
  the default is this district only), announces Emergency Off on LCC; then it stays off (the default) or
  retries, per the CDI segment. A programming-track short cuts that track and answers JMRI
  `0x2035`; the programming track's limits are fixed. Console: `mcur`, `prot`. The track driver
  hardware (v1C, alt 3 A, alt 5 A, alt v2) is one selection in `BoardSettings.h`
  (`board_configs/CommandStationTrackHw.h`); selecting another stops the build until the
  trip-current range in `config_mem_layout.h` and `CDI.xml` is updated. **Alt v2**
  (`CS_TRACK_HW_ALT_V2`, KiCad `RPiPico_CS_alt_v2`, built 2026-10-27, `alt_v2_bringup.md`) drives the main track with a
  DRV8701E and external FETs:
  - its current sense is a shunt amplifier with an offset, which the driver measures in each
    RailCom cutout;
  - its SNSOUT shares nFAULT, low on each chop at its current limit. Sampling the line misses
    sustained chopping (the readings come just after DCC edges; bench 2026-10-30, a quarter at the
    end of a bus never tripped), so PWM slice 2 counts the line's falling edges on GP5
    (`MAIN_FAULT_CHOP_EDGES`), and a window with `PROTECT_CHOP_EDGES` of them is over the limit.

  On every board the main track is read (current, nFAULT, offset) only from `MAIN_WAKE_US`
  (1.5 ms) after nSLEEP goes high: a driver still waking reads nonsense (alt v2 bench, 2026-10-28).
  That gate is latched once passed (`_main_awake`): compared alone, signed on 32-bit microseconds,
  it turned false 35.8 minutes after the power-on and blinded all main-track protection (bench
  2026-10-30). A main track that is on but gives no readings for 2 s is warned on the console.

  The Node board (v3.0 and v3.1) has the button LEDs on the pins this node shares with the
  buttons: D1 through R18 on GP28 (Gold), D12 through R19 on GP5 (Blue), to GND. With alt v2, D1
  clamps GP28 near 1.8 V. VM then reads low above about 18 V, and the programming track's reading
  tops out near 170 mA, below both its trip and U105's chopping. So the bench Node board has R18
  and R19 removed (the user, 2026-10-28; `alt_v2_bringup.md` B3). v1C's signals there stay under
  0.4 V. int_v1 has neither LED.
- **Board (`BoardSettings.h`, 2026-10-10).** Selected since 2026-12-17: `CS_BOARD_INT_V2`
  (`int_v2_bringup.md` B0); `CS_BOARD_INT_V1` from 2026-11-22 until then (`int_v1_bringup.md` B0). With no `CS_BOARD_INT_*` selected, the build is for the v3.0 Node board
  with a track daughter card. The SNIP hardware version follows the board ("int_v1", "int_v2", "3.0";
  the user, 2026-11-22), but `CDI.xml`'s `<hardwareVersion>` holds one value, so switching boards means
  changing it too and `check_cdi.py --fix-array` (which checks the two agree). The daughter cards are for
  development only; the integrated boards are the ones to be published (the user, 2026-10-28). `CS_BOARD_INT_V2` selects the next spin (KiCad `RPiPico_CS_int_v2`, built by JLCPCB, arrived 2026-12-16): int_v1 plus RC_DIR, the
  RailCom detector's direction output, on gp15 (`RAILCOM_DIR_PIN`), taken after the Blue+Gold check
  (`RP2350DccDriver_railcom_dir_initialize()`); PWM slice 7 counts its edges per RailCom window and the
  presence events carry West/East (written 2026-11-13, not tried on hardware; which direction is West is
  a define in `callbacks_presence.cpp`). `CS_BOARD_INT_V1` selects the integrated board (KiCad `RPiPico_CS_int_v1`,
  built 2026-11-22; it needs `CS_TRACK_HW_ALT_V2` too). Its Blue/Gold buttons are on gp14 (shared with
  `DISPLAY_RST`) and gp15, so the factory reset gesture (`LCC_NODE_STANDARD.md` §7.2, Blue + Gold
  held 2 s at boot) runs there: `_check_factory_reset_gesture()` first thing in `setup()`, then the
  console's `factoryreset` function right after `ConfigMemHelper_initialize()`. It is built only
  with a Pico 2 W: `BoardSettings.h` stops a plain Pico 2 build of it (2026-10-14). On the v3.0 board
  the button pins are MAIN_nFAULT and SVC_CS, so the gesture is compiled out
  (`CS_HAS_RESET_BUTTONS`). Anything new that touches gp14/gp15 at boot must come after the
  gesture check.
- **Watchdog (5c, `callbacks_watchdog.*`).** Resets the chip when either core stops running its
  loop for `CS_WATCHDOG_TIMEOUT_MS` (BoardSettings.h, 3 s, 0 = off). After such a reset the
  station boots with the main track held off and an Emergency Off announced, until JMRI's
  power button. Console: `wdt`, `wdt hang1` / `wdt hang0`.
- **Layout run (Phase 6)**: JMRI throttle control on real track alongside the four other
  `LCC_RPiPico_*` nodes, and two locomotives together (the OpenDccCLib refresh-pacing tests).
- **Status display (Phase 7, `src/StatusDisplay.*`, Core 0 only).** Shows track power and the
  layout's power (touch buttons, 2026-11-25), why power is off, track current, the last RailCom address, the last
  programming result and the locomotive count. Since 2026-09-26 (Phase 12, bench-passed)
  it has pages: `StatusDisplay.cpp` is the shell (display, touch, the page bar at
  the bottom), and each page is a `ui_page_t` in `src/display/` (Status, Throttle (Phase 12,
  `callbacks_throttle.*`) and Program (Phase 13, `CallbacksDccCv_screen_*`), all bench-passed). A page draws only from its `run()`/`enter()`, never from a
  callback, and the programming track's bus rule covers every page. The display library is the
  user's `RPiPico-RA8876` (since 2026-10-08; `TFT_eSPI_RA8876`
  before): the TFT_eSPI API plus the RA8876's hardware (fills, pages, block copies, scrolling,
  ROM fonts). Pins and SPI port are its constructor arguments; its messages go to `Console`.
  **Headless** (2026-10-02): with no panel the station runs without its display -- the library's
  init gives up after 3 s and reports `tft.panelFound()`. On a Pico 2 W (Phase 20c) the pages still
  run, but only while a browser's Screen tab is asking, drawing into its ring alone and taking only
  a browser's finger: `DisplayUi_Canvas` makes no panel call until `attach()`, which only a found
  panel gets, so a call added to it must keep its panel half behind `_attached`. The Status page also has
  [Roster] and [WiFi] buttons (Pico 2 W) and the layout's fast clock in its top right corner
  (`callbacks_clock.*`, a Broadcast Time consumer; event range counts 4). Its [RailCom] button
  announces the present addresses to LCC again; the row shows what Core 1's presence tracker
  holds, so it works without LCC. Two pages are opened from a button rather than the page bar
  (`DisplayUi_open()`, 2026-10-05): Settings (the Console page's gear), which runs console
  commands by typing them into the console (`ConsoleOut_type()`, read on Core 1 before USB), and
  Locomotives (the Throttle page's locomotive icon). Boosters (Phase 16, the Status page's [Boosters]) too. The keyboard (Phase 17a) is opened the same
  way by `DisplayUi_keyboard()`, which opens the calling page again on OK or Cancel. So is the
  accessory keypad (Phase 19a, `page_accy_keypad.cpp`, the Turnouts page's [Keypad]): its commands
  go into the DCC gateway's ring from Core 0 (`CallbacksAccessory_screen_*()`), treated as the
  console's `accy` treats them. And the Accessory Map's line editor (Phase 19c, `page_accy_edit.cpp`,
  `PageAccyEdit_open()`), from the Turnouts page's Station view ([JMRI | Station] switch).
- **JMRI track meters (Phase 11, `callbacks_meters.*`, bench-passed 2026-09-24).** Track current
  and voltage are sent as Location Services event reports with payload, which JMRI's meter
  window picks up by itself. The voltage is the CDI supply value while the track is on, 0 when
  off. On alt v2 (`CS_HAS_VM_SENSE`, Phase 11b, written 2026-09-30, bench-passed 2026-10-28 in
  `alt_v2_bringup.md` B3) the supply is measured instead: GP28 is shared with SVC_CS through an
  analog switch on `SVC_nSLEEP`, the track voltage is estimated from it, and a third "Supply
  Voltage" meter is sent. It reads only while the programming track is off, as it is from boot
  since 2026-10-30 ("Known before the bench" there). The CDI segment
  "Track Meters" controls it; console `meters`. The reports need the CAN
  transmit framing for an event with payload, which the library lacked; our fix (L2) is upstream
  as OpenLcbCLib #13.
- **Firmware upgrade through LCC (Phase 9)**: JMRI's Download Firmware works, including a real
  version change. It needs Tools > Flash Size "4MB (Sketch: 2MB, FS: 2MB)" for its LittleFS; the
  build stops otherwise (`callbacks_firmware.cpp`, on the core's `FS_START`/`FS_END`). The IDE
  keeps that setting itself and has lost it twice; `sketch.yaml` is read by arduino-cli only. At
  boot the upgrade is advertised (PIP `PSI_FIRMWARE_UPGRADE`, space 0xEF) only if LittleFS mounts
  with room for an image this size plus a quarter; otherwise the station node is created from a
  RAM copy of its parameters without them (`CallbacksFirmware_node_parameters()`).
  Since Phase 17d the upgrade is one session API (`CallbacksFirmware_session_*()`), used by the
  LCC callbacks and by the web page's `/fw`, one source at a time. Each write is placed by its
  address (2026-11-26, as the Booster's; passed on int_v1 that day, `int_v1_bringup.md` C6). Until
  then they were appended as they came, so a write JMRI sent twice, or a datagram short a frame,
  shifted the rest of the image. The first write's
  address is byte 0, the next byte is appended, a resend of bytes already taken is answered OK and
  skipped, and a hole or an overlap fails the write and the rest of the session. The web path
  passes its offset in the file. The commit refuses a `.uf2` or an `.elf` (PicoOTA would flash it
  as it is), and every ending prints the bytes taken, their CRC-32 and the resends skipped
  (`work_plan.md` Phase 9). Every image carries an identity
  marker (`FirmwareIdentity_marker`: `LCCFW1|` manufacturer, model, board, chip, track hardware,
  hardware and software versions, build time), and the session's commit refuses an image whose
  marker is missing or names another product, board, chip or track hardware. So the SNIP
  manufacturer, model and software version come from `src/firmware_identity.h`
  (`CS_SNIP_MANUFACTURER`, `CS_SNIP_MODEL`, `CS_SOFTWARE_PATCH`); `check_cdi.py` checks CDI.xml
  against them. Keep the tag `LCCFW1|` out of every other string in the firmware and the page.
  An image from before 17d has no marker and is refused: going back to one takes USB. The
  marker's `built=` is when `firmware_identity.cpp` was last compiled (the IDE reuses unchanged
  objects), so it is only shown; whether a `.bin` is the running image, and whether an update
  took, is decided by the image's CRC-32 (`FirmwareIdentity_image_crc()` over `XIP_BASE` ..
  `__flash_binary_end`, exactly the `.bin`'s bytes; `/info`'s `crc`; the boot banner prints it).
- **LCC hub (Phase 14, `callbacks_hub.*`)** over USB, and over WiFi on a Pico 2 W build: one
  codebase, two builds chosen by the IDE's board setting; never put a Pico 2 W image on a plain
  Pico 2. WiFi settings are the CDI's "WiFi" segment; CDI writes to them take effect 3 s after the
  last one (so JMRI's save of a name and password lands before the link moves); the Status page's
  [WiFi] button acts at once. The core's `WiFi.beginNoBlock()` blocks up to 15 s (longer than the
  watchdog), so the hub joins through its own interface, WPA2/WPA3 first, then WPA2. It also sends
  a WiFi client's TCP ACK at once (JMRI's Nagle plus lwIP's delayed ACK made a firmware upload take
  an hour), and takes what a WiFi client sends out of lwIP at once into its own 4 KB input queue
  (2026-10-14). JMRI's connect burst (~64 KB, faster than CAN) still holds a full TCP window,
  about 18 of lwIP's 24 receive buffers, whatever the queue's size or the ACK timing; so the
  roster read waits until a new hub client's burst has come and gone (`CallbacksHub_wifi_settling()`:
  a second with 8 KB or more from it, then 3 s quiet; 60 s if none comes).
  `net` shows the queue and each client's busiest second. It also keeps its WiFi connections at lwIP's highest priority (2026-10-14): lwIP has
  5 TCP connections in all, and when a sixth is needed it aborts the quietest lower-priority one,
  which the core's default priorities made JMRI's (console `net`, `src/net_diag.*`). All three
  reach under the core's `WiFiClient`/`WiFi`: check them after a core update
  (`work_plan.md` Phase 14). A headless station reaches JMRI over USB with console `usb hub`.
  The console is `Console` (`src/console_out.*`, mirrored on the
  display's Console page): **print with `Console`, never `Serial`** (only `Serial.begin()` and
  the hub's own GridConnect traffic use `Serial`). USB input is read on Core 0
  (`ConsoleOut_usb_poll()`) and queued for Core 1: SerialUSB's calls run `tud_task()`, which holds
  interrupts off in flash, so never poll `Serial` from Core 1 (it made DCC edges late, 2026-11-01).
- **JMRI roster and turnouts (Phase 15, `src/jmri/`, `callbacks_turnouts.*`,
  `page_turnouts.cpp`)**: on the Pico 2 W the station reads JMRI's roster and LCC turnouts from
  JMRI's web server into RAM after each boot (nothing stored). It finds that web server by mDNS
  (`_http._tcp` with a `json` TXT key), whatever way JMRI reaches the bus; the WiFi hub client is
  the fallback. The Status page's [Roster] button reads them again. The throttle screen picks locos
  from the roster; the Turnouts page throws LCC turnouts by sending their events and follows
  every turnout event on the bus. WiThrottle stays with JMRI. The station never hears its own PC
  Event Reports, so what it sends is handed to its own consumers (`CallbacksAccyMap_own_report()`,
  Phase 19b): the DCC gateway, the JMRI turnout list and the Accessory Map.
`src/dcc/` holds a vendored copy of OpenDccCLib (command-station role only,
decoder modules present but never compiled in — see `dcc_user_config.h`).
`src/openlcb/`, `src/drivers/canbus/` and `src/utilities/` hold a vendored
copy of OpenLcbCLib (the LCC/OpenLCB protocol stack). `src/rp2350_dcc_driver.*`
is the RP2350 DCC hardware driver, patterned directly on OpenDccCLib's own TI
MSPM0 reference implementation, not a from-scratch design; `src/pico/
rpi_pico_can_drivers.*`/`rpi_pico_drivers.*` are the analogous CAN/LCC
hardware drivers, copied from `LCC_RPiPico_Turntable`'s own adapted copies
(same v3.0 Node board) rather than fresh from OpenLcbCLib's `BasicNode`
example. Read [README.md](README.md) first, then [work_plan.md](work_plan.md)
for exact status per phase.

**Before touching `src/dcc/`, `src/openlcb/`, `src/drivers/canbus/` or
`src/utilities/`**: all four are vendored third-party source (BSD-2-Clause,
Jim Kueneman — the first is OpenDccCLib, the other three are OpenLcbCLib) —
don't change them to suit this project; work around it in the driver layer,
the sketch, or a wrapper. The one exception is a genuine library *error*:
fixing that in place is allowed, but only under the vendored-library rule in
the Node Standard (§10) — keep it minimal, mark it with a dated comment, list
it in [upstream_fixes/README.md](upstream_fixes/README.md) (OpenDccCLib) or
[upstream_fixes/README_openlcb.md](upstream_fixes/README_openlcb.md)
(OpenLcbCLib), and send it back up through git as a suggested fix (drafted
there; submitted only when the user says so). A re-vendor silently reverts
local fixes, so those ledgers are what have to be re-checked. Since the
2026-10-10 re-vendor (`ff30035`) OpenDccCLib carries no local change: U11, the
`DCC_ISR_FUNC` placement hook, is upstream as #17; the next would be U12. Since the
2026-09-27 re-vendor OpenLcbCLib carries no local change; the next one is L8.

`src/application_drivers/my_bb_captouch.*`,
`src/pico/rpi_pico_can_drivers.*`/`rpi_pico_drivers.*` and most of
`src/application_callbacks/*` are copied from `LCC_RPiPico_Turntable` or
adapted from OpenLcbCLib's own `BasicNode` example (see each file's own
header comment for exactly which); `callbacks_train.*` and
`callbacks_power.*` are CommandStation's own original code — nothing to copy
from, since none of the sibling nodes or BasicNode drive DCC/Traction
Protocol/track power. None of these are the vendored
library itself, they're the hardware-adapter and application layer meant to
be edited per project, so editing them here is normal, same as any other
project file. What's deliberately **not** vendored: the display library
`RPiPico-RA8876`, an already-installed global Arduino library
(`C:\GdriveBG\Arduino\libraries\`) — `#include` it the normal way, don't
copy it in here. Same for `ACAN2517` (CAN transceiver) and
`I2C_eeprom` (Rob Tillaart's EEPROM library, used by `src/pico/rpi_pico_drivers.cpp`
since step 5) — both already installed there too. See `work_plan.md` Phase 7 for why (written about the display,
same reasoning applies to these).

**Diagnostics build.** The bench tools added while chasing the bad ops-mode
CV reads (2026-09-21) -- the console's `timing`, `msample`, `rcraw`, `rcframe`,
`pomtrace`, `pomstrict`, `pomrepeat`, the 58 µs tick timing and the per-cutout
RailCom records -- exist only when `CS_COMPILE_DIAGNOSTICS` is defined
(uncomment it in `BoardSettings.h`, or build with `-DCS_COMPILE_DIAGNOSTICS`;
off by default, and the boot banner says when it is on). What they found is
fixed in every build: the RailCom UART's FIFO is read directly and a cutout's
bytes reach the library tagged with the window they arrived in
(see the comment above the ring in `rp2350_dcc_driver.cpp`), and a POM reply
counts only if its cutout followed our own read packet. Code that only
observes goes through the `_rcd_*` / `_diag_*` hooks in that file, which are
empty in a normal build -- build both configurations after touching them.

## Architecture

This node is a **dedicated command station** — DCC generation, RailCom (one
global Channel 2 detector), LCC, and a 7" capacitive-touch status display
(`src/StatusDisplay.*`, `work_plan.md` Phase 7) for status and periodic inputs. Deliberately
excludes accessory/animation logic that lives on the other four
`LCC_RPiPico_*` nodes (Turntable, Roundhouse, Clock_Lights, PixelLights) — no
NeoPixels here. The display is SPI1-based, not PIO, so it doesn't
touch the PIO budget concerns in [rp2040_pio_budget_notes.md](rp2040_pio_budget_notes.md)
(those were specifically about NeoPixels and RailCom channel count); it *did*
force a pin reallocation, though — see `pin_map_and_interfaces.md`.

Software is a hybrid of two sister libraries by the same author (both BSD-2-Clause,
no license conflict):

- **[OpenLcbCLib](https://github.com/JimKueneman/OpenLcbCLib)** — LCC/OpenLCB stack (CAN via MCP2517FD/SPI; the RP2350 driver layer is copied from `LCC_RPiPico_Turntable`'s own adapted copy, not OpenLcbCLib's `BasicNode` example — same v3.0 Node board, and Turntable's copy has real hardware fixes BasicNode's doesn't)
- **[OpenDccCLib](https://github.com/JimKueneman/OpenDccCLib)** — DCC protocol engine (packet scheduler, service-mode programming, RailCom cutout timing, CV storage), wired to the RP2350 driver layer (`src/rp2350_dcc_driver.*`) via its dependency-injection interface structs

Full rationale in [architecture_decisions.md](architecture_decisions.md).

## Key design docs

| File | Content |
|---|---|
| [architecture_decisions.md](architecture_decisions.md) | OpenDccCLib vs. rp2da2 comparison, hybrid decision, licensing |
| [command_station_design.md](command_station_design.md) | DRV8874 booster wiring, opto-isolated RailCom front end, component values + sources |
| [railcom_lcc_reporting.md](railcom_lcc_reporting.md) | Phase 4 step 4 decision: how RailCom data surfaces on LCC (DCC Detection events, CV access via memory space 0xF8), with sources and build order |
| [rp2040_pio_budget_notes.md](rp2040_pio_budget_notes.md) | PIO state-machine budget, RP2040 GPIO absolute-max ratings (datasheet-sourced) |
| [pin_map_and_interfaces.md](pin_map_and_interfaces.md) | Phase 0 output: pin map rationale, OpenDccCLib interface-to-peripheral mapping, dual-core split |
| [work_plan.md](work_plan.md) | Phased build plan, open decisions |
| [BoardSettings.h](BoardSettings.h) | Actual pin definitions (source of truth for firmware) |
| [board_configs/BoardPins_Node_v30.h](board_configs/BoardPins_Node_v30.h) | Physical v3.0 board connector topology |
| [drv8874_wiring.md](drv8874_wiring.md) | Phase 1 physical wiring list (this board's actual pins) + bring-up validation checklist |
| [alt_v2_bringup.md](alt_v2_bringup.md) | Alt v2 card (KiCad `RPiPico_CS_alt_v2`, built 2026-10-27) bring-up: the card alone on a bench supply, then on the Node board with the `CS_TRACK_HW_ALT_V2` build; probe safety (GND_ANALOG is the bridge's second output); what is known before the bench |
| [int_v1_bringup.md](int_v1_bringup.md) | Integrated board (KiCad `RPiPico_CS_int_v1`, built 2026-11-22) bring-up, passed 2026-11-24 (and C6, the upgrade's writes placed by address, 2026-11-26; C7, Layout Power, passed 2026-11-28): no firmware, then the firmware against alt v2's figures, then what only this board can check (U401/U402, 24 V, the repeater at 2.2 Ω, display, WiFi). The Booster's list is in its own repo |
| [int_v2_bringup.md](int_v2_bringup.md) | Integrated board's second spin (KiCad `RPiPico_CS_int_v2`, JLCPCB-built, arrived 2026-12-16) bring-up, passed 2026-12-20: int_v1's order, with the ground-level detector's static and scope checks, RC_DIR's West/East, F1/F2 against a held short at the jack, the fan, and the probe points that replace the removed test points |
| [svc_track_wiring.md](svc_track_wiring.md) | Phase 2 physical wiring list for the service-track booster (actively current-limited, different from main track) + validation checklist |
| [dcc_user_config.h](dcc_user_config.h) | OpenDccCLib feature flags — what's compiled in per phase |
| [src/rp2350_dcc_driver.h](src/rp2350_dcc_driver.h) / [.cpp](src/rp2350_dcc_driver.cpp) | RP2350 DCC hardware driver (Core-1-bound timer pool, GPIO, cross-core lock) and, since Phase 5, the current monitor: the 58 µs ISR samples both tracks' current sense (the one shared ADC) into per-window peak/sum/count statistics |
| [board_configs/CommandStationTrackHw.h](board_configs/CommandStationTrackHw.h) | Phase 5: which track driver hardware this is (v1C / alt 3 A / alt 5 A / alt v2, selected in `BoardSettings.h`) — R_IPROPI and VREF per driver, from which the current scaling, the drivers' own current limits and the trip current's range follow |
| [openlcb_user_config.h](openlcb_user_config.h) / [.c](openlcb_user_config.c) | OpenLcbCLib feature flags + the two `node_parameters_t` (command station node with CDI/config memory; every train node without) and the compiled-in CDI (`_cdi_data[]`, GENERATED from CDI.xml — never hand-edit) |
| [CDI.xml](CDI.xml) | The command station node's Configuration Description Information: Node name/description, Reset Control, Command Station options, Track Meters, Track Meter Sensitivity, DCC Gateway, Short Circuit Protection, Throttle Screen, LCC Hub, Active Locomotives, WiFi, Display and Console, Web Page, Accessory Map, Web Screen. Byte layout = `src/config/config_mem_layout.h` + `config_mem_t`; verify with `py tools/check_cdi.py` |
| [src/config/](src/config/) | Step 5: `config_mem_layout.h` (where things live in config memory), `config_mem_helper.*` (RAM image ↔ EEPROM, the LCC read/write hooks, settings, remembered locomotives), `node_identity.*` (node ID + `EEPROM_VERSION` marker in the protected region). **Core 0 only** — the EEPROM on Wire1 is never touched from Core 1 |
| [web/index.html](web/index.html) / [tools/build_web.py](tools/build_web.py) | Phase 17b: the station's web page (draws a form from `/cdi.xml`, reads and writes config memory through `/mem`; since 17d a firmware update through `/fw`, after checking the file's identity marker against `/info`'s; since 20a a Screen tab, the display replayed from `/draw`); `build_web.py --fix-array` gzips it into the generated `src/web/web_page_gz.h`, plain `build_web.py` checks that header is the page. Run after any change to the page |
| [src/display/screen_mirror.h](src/display/screen_mirror.h) / [.cpp](src/display/screen_mirror.cpp) | Phase 20a: the ring of drawing commands for a browser, `/draw`'s reply format and the commands' numbers (`web/index.html` has the other end), and the repaint's timing. Does nothing in a plain Pico 2 build |
| [src/net_listen.h](src/net_listen.h) / [.cpp](src/net_listen.cpp) | Starting and stopping a `WiFiServer` so that it can start again, for the hub's port and the web page's (2026-11-05). Pico 2 W build only |
| [tools/check_cdi.py](tools/check_cdi.py) | Checks `_cdi_data[]` == CDI.xml, `<identification>` == `.snip`, every CDI element's address == the layout header, the numeric settings' min/max/default == the layout constants, Reset Control's and the short-circuit action's maps == the values the firmware acts on. `--fix-array` regenerates `_cdi_data[]` first. Run after any CDI change |
| [LICENSE](LICENSE) / [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) | BSD-2-Clause for this project's own files (2026-10-21); every third-party library in the firmware, vendored or linked, with its license and notices (long texts in `licenses/`). Add a new library there, and check the list against the linker map after a core or library update |
| [StandardVersion.h](StandardVersion.h) | This repo's copy of `LCC_RPiPico_Common`'s Node Standard revision counter (§7.3) — kept in sync by hand, no shared/imported copy |
| [src/pico/rpi_pico_can_drivers.h](src/pico/rpi_pico_can_drivers.h) / [.cpp](src/pico/rpi_pico_can_drivers.cpp) | RP2350 CAN hardware driver (MCP2517FD/SPI0, gp0-4) — copied from Turntable |
| [src/pico/rpi_pico_drivers.h](src/pico/rpi_pico_drivers.h) / [.cpp](src/pico/rpi_pico_drivers.cpp) | LCC housekeeping driver (100ms timer, cross-core lock) plus, since step 5, the I2C EEPROM on Wire1 (config memory bounded to `CONFIG_MEM_SIZE`, `nvm_raw_*` for the protected region). Internal-flash storage is refused at compile time — a flash erase stalls the DCC ISR |
| [src/application_callbacks/](src/application_callbacks/) | CAN/OpenLCB lifecycle callbacks (`callbacks_can.*`, `callbacks_olcb.*`, `callbacks_config_mem.*`, adapted from OpenLcbCLib's `BasicNode` example); `callbacks_train.*` is CommandStation's own Traction Protocol ↔ OpenDccCLib bridge, `callbacks_power.*` its LCC Emergency Off/Clear Emergency Off ↔ main track power bridge (also the short circuit trip's hold and announcement), `callbacks_protect.*` its short circuit protection and track current monitor (Phase 5), `callbacks_presence.*` its RailCom presence → LCC DCC Detection events, `callbacks_relay.*` boosters' POM replies over LCC into the ops-mode programmer (4e), `callbacks_boosters.*` the boosters' status records, meters and controls (Phase 16), `callbacks_meters.*` track current/voltage → JMRI's meter window (Phase 11), `callbacks_dcc_cv.*` LCC CV space 0xF8 ↔ the DCC engine (the command station node as JMRI's programming track via service mode, step 4c; a train node's ops mode via POM over RailCom, step 4d), `callbacks_cv_activity.*` the door every service-track operation must go through (never call the library's `DccApplicationCommandStationServiceTrack_*` read/write/detect directly): it keeps the status display off its SPI/I2C buses while the programming track measures an ACK -- display traffic was bench-proven to corrupt it, 2026-09-23 -- except the touch panel's reads, which go on since 2026-12-18 with a touch kept for the page (`_poll_touch_held()`, so the Program page's Stop answers a tap; `read1x` stayed 20/20 with it at 3 mA, `int_v2_bringup.md` B5 check 7) -- and holds the last CV result the display shows, and `callbacks_dcc_cv_stub.*` a dormant **fake** responder for a train node's 0xF8 (step 4b; off by default; kept for the library's timeout/retry paths), `callbacks_watchdog.*` the hardware watchdog (5c), `callbacks_firmware.*` firmware upgrade through LCC (Phase 9, ported from Turntable), `callbacks_accessory.*` the DCC gateway (LCC DCC accessory events → DCC accessory packets, Phase 10), `callbacks_accy_map.*` its Accessory Map (any LCC event → a DCC accessory, the station's own reports to its own consumers, Phase 19b), `callbacks_throttle.*` the display's throttle as an LCC Traction controller of the station's own train nodes (Phase 12), `callbacks_hub.*` the LCC hub over USB and WiFi (Phase 14), `callbacks_web.*` the station's own web page for its CDI (Phase 17b; a small non-blocking HTTP server, not the core's WebServer library, which blocks) and its firmware update (17d, into `callbacks_firmware.*`'s session), `callbacks_turnouts.*` the Turnouts page's LCC side (Phase 15c), and `callbacks_clock.*` the fast clock (Broadcast Time consumer); none of these from BasicNode |
| [src/openlcb/](src/openlcb/), [src/drivers/canbus/](src/drivers/canbus/), [src/utilities/](src/utilities/) | Vendored OpenLcbCLib source — upstream `master` `54cb7a87`, no local changes, tracked in [upstream_fixes/README_openlcb.md](upstream_fixes/README_openlcb.md)); see note above |
| [LCC_RPiPico_CommandStation.ino](LCC_RPiPico_CommandStation.ino) | Main sketch: `dcc_config_t` wiring (Core 1) + `can_config_t`/`openlcb_config_t` wiring (Core 0) |
| [src/dcc/](src/dcc/) | Vendored OpenDccCLib source — genuine library errors only, tracked in `upstream_fixes/`; see note above |
| [upstream_fixes/](upstream_fixes/README.md) | Ledger of local fixes to the vendored OpenDccCLib, plus the patches and PR/issue drafts that send them upstream. [README_openlcb.md](upstream_fixes/README_openlcb.md) is the OpenLcbCLib ledger (open defects, and ones observed but not fixed); L1's proposal as sent is [PROPOSAL_dcc_cv_space.md](upstream_fixes/PROPOSAL_dcc_cv_space.md) |
| [src/application_drivers/my_bb_captouch.h](src/application_drivers/my_bb_captouch.h) / [.cpp](src/application_drivers/my_bb_captouch.cpp) | Vendored from Turntable — BBCapTouch capacitive touch driver (Apache-2.0, Larry Bank/BitBank, modified by Bob Gamble) |
