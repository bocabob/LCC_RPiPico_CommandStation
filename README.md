# LCC_RPiPico_CommandStation

A dedicated LCC command station built on a Raspberry Pi Pico 2 (RP2350). It generates DCC for a
main track and a programming track, reads RailCom, is a full node on the LCC (OpenLCB) bus, and
has a 7" to 10.1" capacitive-touch SPI display for status, a throttle and CV programming. JMRI sees it as an
LCC command station: its throttles drive locomotives through it, its programmer reads and writes
CVs through it, and its power button and meters work with it. The station can also be JMRI's
connection to the LCC bus: over WiFi on a Pico 2 W, or over USB on the bench (on a layout, USB can
create a ground loop through the PC; see Safety).

No accessory or animation logic runs here (no NeoPixels, no turntable or roundhouse control);
that stays on the sibling `LCC_RPiPico_*` nodes.

## Status (2026-11-28)

Built and validated on real hardware: Phases 0–7, 9, 11–17 and 20, 19a–19c, Phase 10's basic
accessories, and two rounds of refinements (2026-10-02 and 2026-10-05). That covers DCC generation,
the programming track, RailCom, the LCC integration (JMRI throttles, programming track and ops-mode
programming, track power, configuration memory), short-circuit protection and the watchdog, the
touch display (seven pages), JMRI track meters, firmware upgrades through LCC, the DCC accessory
gateway with its keypad and its Accessory Map (Phase 19), the LCC hub over WiFi (and USB on the bench), JMRI's
roster and LCC turnouts on the display, running without a display, and (Phase 17, Pico 2 W)
managing the station without JMRI: WiFi from the console and an on-screen keyboard, the station's
own access point, and its own web page for every setting and for firmware updates, which also shows
the display live in a browser, and lets the browser work it if the setting allows, even on a
station with no display attached (Phase 20). With `LCC_RPiPico_Booster` on the layout: the
boosters on the display (Phase 16), the RailCom relay that brings a booster district's POM replies
back to JMRI (4e), and the Status page's Layout Power button, in step with JMRI's.

Still open:
- **Phase 8**, the DCC repeater over the LCC cable: on alt v2 (its J3, checked 2026-11-02) and on
  the integrated board (its C1, 2026-11-24). Alt v2's drove `LCC_RPiPico_Booster`'s int_v1 bring-up
  from 2026-11-17, so the booster's input stage has followed it. The two integrated boards ran
  together on the layout 2026-11-26 (the Booster's `int_v1_bringup.md`, C6). What is left is
  int_v2's: PTCs against a held short, and the label (Full Scale, the output current, which pin is
  A and B) on its silkscreen.
- **Phase 10 leftovers:** a route test that needs more equipment, and a test of extended
  accessories (signal aspects) with a signal decoder: the station's packets are checked byte for
  byte against the standard, but no signal decoder has shown an aspect yet.
- **Phase 19d**, routes and accessory decoder CVs on the main: planned, only if wanted. The
  keypad's signal command, like Phase 10's, is checked byte for byte but not yet on a signal
  decoder.

[work_plan.md](work_plan.md) has the exact status of every phase.

## Hardware

The board this firmware is published for is the **integrated command station board**
(`RPiPico_CS_int_v1`, a Pico 2 W build). It was built by 2026-11-22, and its bring-up
(`int_v1_bringup.md`) has passed, through C5, a run on the layout. Since 2026-12-17 the repo selects
its second spin, int_v2, for that board's bring-up; going back to int_v1 is three edits
(`int_v2_bringup.md` B0, the other way). The
features listed under Status were first proven on development hardware that will not be published;
the firmware keeps that hardware's selections for the bench.

| Hardware | Selected in `BoardSettings.h` | Status |
|---|---|---|
| `RPiPico_CS_int_v1`, the integrated board: DRV8701E and external FETs, 8 A main track (Pico 2 W only) | `CS_BOARD_INT_V1` with `CS_TRACK_HW_ALT_V2` | **The published design**; the repo selected it until 2026-12-17. Designed 2026-10-10, built by 2026-11-22; its bring-up (`int_v1_bringup.md`) passed through C5, a run on the layout. |
| `RPiPico_CS_int_v2`, the integrated board's next spin: int_v1 with the RailCom detector read at ground level and its direction on gp15, PTCs on the repeater, a fan header, JLCPCB-assembled (Pico 2 W only) | `CS_BOARD_INT_V2` with `CS_TRACK_HW_ALT_V2` | Built by JLCPCB, arrived 2026-12-16; its bring-up (`int_v2_bringup.md`): Part A passed 2026-12-17, and the repo selects it since; the firmware booted on it the same day (B0). |
| Raspberry Pi Pico 2, Pico 2 W | the IDE's board setting | Both bench-proven. The integrated board takes the Pico 2 W. |
| BuyDisplay RA8876 displays: the 7" and the 10.1" ER-TFTM101-1; or no display | nothing to select | Bench-proven, all three. |
| Development only, not published: the family's v3.0 Node board with the v1C track card (Pololu DRV8874 carriers, 6N137 RailCom detector) | `CS_TRACK_HW_V1C` | Built. Every feature above is bench-proven on it. |
| Development only, not published: the alt v2 track card, the integrated board's track driver on its own | `CS_TRACK_HW_ALT_V2` | Built 2026-10-27; its bench (`alt_v2_bringup.md`) passed 2026-11-02. It proved the integrated board's track driver first. |
| Development only, not built: the alt board, 3 A or 5 A main track | `CS_TRACK_HW_ALT_3A`, `CS_TRACK_HW_ALT_5A` | Never built. |

## Safety

This is a hobby project, not a certified product. It has had no FCC or other compliance testing,
it is not a toy, and it comes with no warranty ([LICENSE](LICENSE)). Build and run it at your own
risk.

- **Track power is real power.** The main track driver puts amps into the rails. A short through
  a derailed wheel, a dropped tool or a wiring fault can heat wires, rails and boards quickly.
- **Supply:** one listed (UL or ETL) regulated DC supply, 24 V at most; the integrated board's
  design limit. The track gets the supply's voltage, so use what your scale needs.
- **The LCC bus** is powered only through the integrated board's own injection regulator, at
  12 V or 14.5 V (J401), never straight from the track supply (the Node Standard's bus power
  rules).
- **USB is for the bench.** The station's ground is the layout's reference: the LCC bus and the
  boosters' common both tie to it. A USB cable to a mains-powered PC ties the PC's ground to it too,
  which can create a ground loop. On the layout, connect JMRI over WiFi (or through an isolated
  LCC adapter).
- **Fuse the supply's output for your layout, not for the board.** The board is designed for 8 A,
  far more than an HO or N layout should see in a short. A fuse at the supply also covers a wiring
  fault the track driver cannot see.
- **Set the Trip Current for your layout.** The default, 8800 mA, is sized to the driver's 8 A
  rating, not to your track. At that current a short can overheat thin feeders and damage wheels
  and rails before it trips. Most HO and N layouts want a few amps.
- **What protects the track, and its limits** (design values, which alt v2's bench confirmed for
  the same track driver):
  - The firmware cuts the main track when the current stays over the Trip Current for the Trip
    Time (default 30 ms), or when the driver keeps shutting itself down (a hard short, or
    overheating).
  - The track driver also holds the current at its own limit: roughly 9.5–13.7 A on the main
    track, with its parts' tolerances; about 300 mA on the programming track.
  - The main track is off at boot and after a watchdog reset, until JMRI's power button or the
    display's turns it on.
- **Leave Action After a Trip at Stay Off** unless someone is watching the layout. Retry switches
  the power back on into a short by itself.
- **Do not leave it running unattended.**
- **WiFi (Pico 2 W build):** the access point's password, `lccstation`, is the same on every
  station and is published here. Anyone who can join the station's network (its own access point,
  or yours) can reach the hub and the web page:
  - switch track power on and drive trains;
  - change any setting;
  - with the Web Page setting at Open, the default, load firmware.

  Use the access point only to set the station up, then choose WiFi On (your own network) or Off.
  Set the Web Page to Settings Only or Closed when other people share the network.

## What it does

```mermaid
flowchart LR
    JMRI["JMRI<br/>(throttles, programmer,<br/>power, meters)"]
    Nodes["Other LCC nodes<br/>(panels, Logix,<br/>sibling nodes)"]
    subgraph CS["Command station (RP2350)"]
        direction TB
        LCC["Core 0: LCC node<br/>+ train nodes, CDI,<br/>display, console, hub"]
        DCC["Core 1: DCC engine<br/>58 µs tick, RailCom,<br/>current monitor"]
        LCC <-->|train commands,<br/>CV requests| DCC
    end
    Main["Main track<br/>(DRV8874 booster)"]
    Prog["Programming track<br/>(current-limited booster)"]
    Decoders["DCC decoders"]
    JMRI <-->|CAN bus or WiFi<br/>USB on the bench| LCC
    Nodes <-->|CAN bus| LCC
    DCC --> Main --> Decoders
    DCC --> Prog
    Decoders -.->|RailCom| DCC
```

### DCC generation
- DCC packets for the **main track** and the **programming track**, from
  [OpenDccCLib](https://github.com/JimKueneman/OpenDccCLib)'s packet scheduler, with automatic
  refresh of every active locomotive.
- Bit timing from a 58 µs hardware-timer tick on Core 1. The whole interrupt path runs from RAM,
  so flash activity (the display, for example) cannot delay it.
- Main track through a DRV8874 H-bridge; the track driver hardware (three variants) is one
  selection in `BoardSettings.h`.

### Locomotive control from LCC
- Every locomotive JMRI (or any LCC throttle) acquires becomes a **train node** on the station,
  created on demand by Train Search or by JMRI's Verify Node ID for the locomotive's address. Short
  and long addresses both work.
- Speed, direction, F0–F28, emergency stop, and controller assignment follow the LCC Traction
  Protocol. Commands are queued on Core 0 and applied to the DCC engine on Core 1.
- Up to 32 locomotives at once (a configuration setting). A list of up to 8 locomotives is
  re-created at every boot, so throttles that JMRI kept open keep working after a restart.
- **Release all** (the display's Locomotives page, or the console's `trains release`) stops every
  locomotive and stops refreshing it; the throttles keep their locomotives, and a throttle's next
  command brings its one back.
- After track power returns, locomotives either stay stopped or resume their speed (a setting).

### Programming
- **Programming track (service mode):** direct, paged and register mode CV reads and writes. JMRI
  uses the station as its programming track through LCC memory space `0xF8`.
- **Programming on the main (POM):** JMRI's ops-mode programmer writes CVs to a locomotive on the
  main track and reads them back over RailCom.
- Slow operations announce their expected time (4 s), so JMRI does not re-send them.

### RailCom
- An opto-isolated detector reads the decoders' RailCom replies in the cutout the station inserts
  after each packet.
- Used for POM read-back, and for **presence**: a locomotive seen by RailCom is reported on LCC as
  a DCC Detection event (entered / left, with a configurable timeout). The display's [RailCom]
  button reports every locomotive present again, for a JMRI started after the station.
- Decoders answer by themselves after every packet, so there is nothing to query: the station
  hears every RailCom locomotive all the time, as long as two do not answer in the same cutout.
- Which way a locomotive faces is not reported: the detector combines its two current polarities
  before the opto. Separating them would take a board change.

### Track power and protection
- JMRI's power button (and any LCC node) switches the main track with the standard Emergency Off /
  Clear Emergency Off events; the station announces its own changes the same way. The main track
  is off at boot, and JMRI's power indicator says so.
- **Short-circuit protection:** the current monitor samples every 58 µs. A trip (over the trip
  current, or the driver reporting a fault, for the trip time) cuts the main track, announces
  Emergency Off, and then stays off or retries, as configured. The programming track has fixed
  limits and reports a short to JMRI as a programming error.
- **Watchdog:** if either core stops running for 3 s the chip resets, and the station comes back
  with the main track held off until JMRI's power button turns it on again.

### DCC accessory gateway
- The standard LCC DCC accessory events become DCC accessory commands on the main track, so JMRI
  turnouts, Logix or an LCC panel button can throw DCC turnouts (up to 2048 outputs). Commands sent
  while the track is off wait for power, up to a set time.
- The extended accessory events become DCC signal aspect commands (2048 addresses, 256 aspects),
  numbered as OpenMRN and TCS command stations number them.
- **The Accessory Map** (64 lines, after RR-CirKits' LCC-LocoNet Gateway): any LCC event can drive
  a DCC accessory. A line listens for two events: for a turnout, one closes it and one throws it;
  for a signal, each sends its aspect. So a panel button, a Signal LCC or a JMRI turnout with events
  of its own drives a DCC decoder without being taught the standard events. Set up in the CDI, or
  on the display, where [Learn] takes the event of the next button pressed. The station keeps each
  line's last state, sends the line's event when the display or the console changes it, and can send
  every known state again ([Refresh], or each time the main track comes on). The console's
  `accy map` lists the lines.

### JMRI meters
- Main track current and voltage appear in JMRI's meter window by themselves, sent as LCC Location
  Services reports.

### Touch display (7", five pages, and two more behind buttons)
- **Status:** track power (a touch button), why power is off, track current, the RailCom addresses
  on the track with when they entered (or the last one to leave), the last programming result, the
  number of locomotives, (on a Pico 2 W) WiFi and what of JMRI's roster and turnouts is loaded,
  with a [Roster] button to read them again, and the layout's fast clock once one is running (tap
  it to stop or start the clock). The [RailCom] button tells JMRI again which locomotives are
  present.
- **Throttle:** select a locomotive by keypad, from the boot list, or by name from JMRI's roster; a
  speed slider, direction, F0–F28 with latching or momentary buttons (horn, bell), and a power
  button. A roster locomotive shows its name and JMRI's function labels, and its buttons latch or
  not as JMRI's roster says. It shares locomotives with JMRI: taking control, handing back, and
  following JMRI's changes.
- **Locomotives** (the locomotive button on the Throttle page): every locomotive the station has,
  with its speed and which throttle holds it; tap one to drive it, or release all, or clear the
  list of locomotives brought back at boot.
- **Turnouts:** [JMRI] lists JMRI's LCC turnouts by name, sorted, 24 to a page, each showing closed
  or thrown; a tap throws or closes it by sending its LCC event, and a change made anywhere shows
  here. [Station] lists the Accessory Map's lines the same way, with [Edit] and [New line] to set
  them up (name, turnout or signal, number, the two events by [Learn], the off packet) and
  [Refresh].
- **Keypad** (the [Keypad] button on the Turnouts page): a DCC accessory by number, closed or
  thrown, or a signal's address and aspect, sent at once, with or without JMRI. Numbers are typed
  in the station's LCC numbering or in JMRI's, which is 4 lower for a turnout; the page shows both,
  and the LCC events for that accessory.
- **Program:** a CV table for the programming track, or POM on a chosen locomotive, like JMRI's
  CVs tab.
- **Console:** the last 1,000 lines of the station's console, with scrolling (a tap at either end
  of the scroll bar jumps to the oldest or the newest line), and the hub's frame counts.
- **Settings** (the gear on the Console page): the USB port's role, Debug Messages (the console's
  line for every CAN frame; off by default), the clock's 12 or 24 hour form, live RailCom output,
  on a Pico 2 W the WiFi network credentials (the name and password together, typed on an
  on-screen keyboard), WiFi Off / On / Access Point and the web page's Open / Settings Only /
  Closed (each applied 3 s after the last tap), buttons for the most useful console
  commands, and reboot, settings defaults and factory reset, each asking first.
- Every button has one background color, and its text is legible on it.
- **In a browser** (Pico 2 W build): the web page's Screen tab shows the display live, whatever
  page the panel shows, in any number of browsers at once, sized to fit the window whichever way a
  phone or tablet is turned. A station with no display attached has the same pages there, run
  while a browser watches. `http://lcc-cs-xxxxxx.local/#screen` opens straight on it, so a phone can
  bookmark it (if an Android tablet loses the station by that name, its address works too). The
  station sends what it draws, not pixels, and no fonts: positions match the panel, while letters
  are the browser's own. The tab asks only while it shows (a minimized browser stops asking); if
  it stops updating, a line under the screen says for how long and why (no answer from the station,
  or the station busy).
- **Touch from a browser:** the Web Screen setting (in the CDI, the settings web page, or the
  console's `web screen view | touch | off`) is View Only by default. With View and Touch, a finger
  or the mouse on the Screen tab works the station as a finger on the panel does, with no password,
  like everything else on the station's network. One finger at a time: the panel's always wins, then
  the first browser to touch, until it lifts. A browser that goes quiet for half a second (its tab
  closed, its WiFi gone) counts as lifted, so a held horn or bell stops. Off removes the Screen tab.

### LCC hub: JMRI without a separate adapter
- **WiFi (Pico 2 W build):** the station joins the network set in its configuration and serves
  GridConnect on TCP port 12021 to up to 3 clients, advertised by mDNS (`_openlcb-can._tcp`). This
  is the connection for running a layout.
- **Its own access point (Pico 2 W build):** with no network set (a new or factory-reset station),
  or with Access Point chosen, the station opens its own WiFi network instead: `lcc-cs-xxxxxx` (the
  last six hex digits of its node ID), password `lccstation`, the station at 192.168.42.1. Join it
  from a phone or a laptop and open `http://192.168.42.1/` to set the station up without JMRI;
  JMRI can also connect to the hub there. The display's Status page shows how to join it.
- **USB, on the bench only:** JMRI opens the station's USB port as a GridConnect connection (like
  an LCC Buffer-USB). The USB port is then the hub, and the console moves to the display. Not on a
  layout: the cable ties a mains-powered PC's ground to the layout's, which can create a ground
  loop (see Safety).
- Frames from JMRI go onto the CAN bus and into the station's own nodes; frames from the bus and
  from the station go to every connected client.

### JMRI's roster and turnouts (Pico 2 W build)
- After each boot the station reads JMRI's roster and LCC turnouts from JMRI's web server, which
  it finds by mDNS however JMRI is connected to the bus (`/json/roster`, `/json/turnouts`; JMRI's
  web server must be running).
  They are kept in RAM only, as recent as the last boot: JMRI stays the one place they are kept.
  WiThrottle stays with JMRI too.

### Configuration and firmware
- All settings live in an I2C EEPROM and are edited from JMRI's Configure Nodes (a full CDI): power
  behavior, RailCom presence timeout, locomotive limits and the boot list, short-circuit protection,
  meters, the DCC gateway and its Accessory Map, momentary functions for the display's throttle,
  the USB port's role, WiFi, the web page, and the display's clock form and console traffic. The WiFi password is
  readable over LCC like every other setting.
- On a Pico 2 W the WiFi settings can also be set without JMRI: the console's `wifi`, `wifi on` /
  `wifi off` / `wifi ap`, `wifi ssid <name>` and `wifi pass <password>`, the display's Settings
  page, or the station's web page.
- **Its own web page (Pico 2 W build):** every setting in the CDI, from any browser on the
  station's network, at `http://lcc-cs-xxxxxx.local/` (the last six hex digits of its node ID) or
  `http://` and its address (the console prints both once WiFi is up). Type the `http://`: a
  browser that tries `https://` first (Firefox on Android) finds nothing there. The page draws its
  form from the station's CDI and saves only what was changed, as JMRI would. Its heading shows the
  station's address as a link: some Android tablets lose the `.local` name, so bookmark that there.
  Reboot, settings defaults and factory reset are there too. No password: anyone on
  the network can already reach the station's settings through the hub. With a display, the page
  has two tabs: Settings, and Screen (see the touch display above).
- **Firmware update from the web page:** drop the new `.bin` (or pick it) in the page's Firmware
  update section. The page shows what the file is beside what the station runs, refuses a file
  that is not for this station, and asks before it sends it; the main track is off during the
  update, and the station restarts into the new firmware. About a minute in all.
- **A firmware identity in every image** (since Phase 17d): the product, board, chip (Pico 2 or
  Pico 2 W), track hardware, versions and build time. The station checks it before it takes an
  image, from the web page or from JMRI, and refuses one that is not for it. An image built before
  17d has no identity, so it is refused too: going back to one takes USB.
- **The image's checksum:** the station prints the CRC-32 of its own image at boot and reports it to
  the page, which works out the same over the file you drop. Equal checksums mean exactly the
  firmware the station runs, and after an update the checksum shows whether it took. The `.bin`
  and the `.uf2` from one build hold the same image, so it does not matter which one was loaded.
- **The Web Page setting:** Open (the default: settings and firmware update), Settings Only (no
  firmware update), or Closed (no page at all). In the CDI, on the display's Settings page, and on
  the console (`web open`, `web settings`, `web closed`).
- Firmware upgrades through JMRI's Download Firmware, over LCC.
- A serial console on USB (on the bench, when USB is not the hub) for diagnostics and direct CV access; `help`
  lists its commands. The display's Console page shows its output either way, and its Settings
  page runs the most useful commands.
- **Resets:** `cfgdefaults` puts the settings back to their defaults but keeps the node name, the
  boot list of locomotives, WiFi, the USB port's role, the Web Page setting and the Accessory Map's
  lines; `factoryreset` resets all of it and
  reboots; `reboot` just restarts. None of them touch the node ID.

## How it is built

- **Two cores:** Core 1 runs the DCC engine and everything time-critical (the 58 µs tick, the
  RailCom cutout, current sampling). Core 0 runs the LCC stack, the train nodes, the display, the
  console, the hub and the EEPROM.
- **Two libraries by Jim Kueneman**, both vendored (copied into `src/`) and used as-is:
  [OpenDccCLib](https://github.com/JimKueneman/OpenDccCLib) for DCC and
  [OpenLcbCLib](https://github.com/JimKueneman/OpenLcbCLib) for LCC. Fixes this project found were
  sent upstream; [upstream_fixes/](upstream_fixes/README.md) records them.
- **Hardware:** the family's v3.0 node board (MCP2517FD CAN controller, I2C EEPROM), a DRV8874 main
  track booster, a current-limited programming track booster, an opto-isolated RailCom detector,
  and a BuyDisplay 7" RA8876 display with capacitive touch. IO1 is taken by the display; see
  [pin_map_and_interfaces.md](pin_map_and_interfaces.md).

## Building

- Arduino IDE with the Arduino-Pico core (earlephilhower `rp2040`; 6.5.0 for the current builds).
- Board: **Raspberry Pi Pico 2**, or **Raspberry Pi Pico 2 W** for the WiFi build (FQBN
  `rp2040:rp2040:rpipico2` or `rpipico2w`, with `flash=4194304_2097152`). The board setting is what
  compiles WiFi in. **Never put a Pico 2 W image on a plain Pico 2.**
- **Tools > Flash Size: "4MB (Sketch: 2MB, FS: 2MB)".** Firmware upgrade (through LCC or the web
  page) keeps the new image in that filesystem, and the build stops with an error without it. The IDE remembers the
  setting per sketch and has lost it more than once, so check it after changing boards.
  `sketch.yaml` does not set it in the IDE: only arduino-cli reads that file, where it makes the
  Pico 2 W with this split the default.
- Global Arduino libraries it expects (not copied into this repo): `RPiPico-RA8876`
  (`bocabob/RPiPico-RA8876`, the display), `ACAN2517`, `I2C_eeprom`.
- **Without a display** the station runs headless: everything but the screen works, and JMRI
  reaches it over WiFi. On the bench, the console command `usb hub` lets JMRI connect over USB
  instead (the display library's init gives up after 3 s when no panel answers).
- A new board's node ID is set once on the serial console: `N` followed by the 12 hex digits, as
  JMRI shows them (`N05.01.01.01.94.02`) or together (`N050101019402`); check the ID in the reply, then
  `Y`. Until then it uses a default, which must not be left on two boards on the same bus.

## Start here

- [work_plan.md](work_plan.md): the phased build plan, per-phase status, bench results and open
  decisions.
- [architecture_decisions.md](architecture_decisions.md): why OpenDccCLib + OpenLcbCLib, how they
  fit together, and why the RP2040 community DCC projects (rp2da2, pico_dcc, pico-cs) were
  evaluated but not used as the software base.
- [command_station_design.md](command_station_design.md): the circuits: DRV8874 booster wiring,
  the opto-isolated RailCom detector, component values and their sources.
- [pin_map_and_interfaces.md](pin_map_and_interfaces.md): the pin map, why IO1 is reserved for the
  display, and how OpenDccCLib's interfaces map onto the RP2350's peripherals.
- [railcom_lcc_reporting.md](railcom_lcc_reporting.md): how RailCom data appears on LCC (DCC
  Detection events, CV access through memory space `0xF8`).
- [drv8874_wiring.md](drv8874_wiring.md) and [svc_track_wiring.md](svc_track_wiring.md): wiring
  lists and bring-up checklists for the main and programming track boosters.
- [rp2040_pio_budget_notes.md](rp2040_pio_budget_notes.md): PIO state-machine budget and GPIO
  absolute-maximum ratings, from the datasheet.
- [CLAUDE.md](CLAUDE.md): the facts any code change has to respect, file by file.

## Relationship to the node family

This node follows the cross-project conventions in
[../LCC_RPiPico_Common/LCC_NODE_STANDARD.md](../LCC_RPiPico_Common/LCC_NODE_STANDARD.md) and is
listed in its "Current node projects". The Standard records its two deliberate deviations: no
generated `Documentation/` artifacts (the CDI layout is a hand-written header checked by
`tools/check_cdi.py`), and no Blue+Gold reset gesture (those pins are track signals here; the CDI's
Reset Control setting does the same job). The second applies to the current board only: the
integrated board (KiCad `RPiPico_CS_int_v1`) moves Blue and Gold to gp14/gp15, and a
build with `CS_BOARD_INT_V1` in `BoardSettings.h` runs the gesture there (`pin_map_and_interfaces.md`).

## Repository history

This public repository starts on 2026-12-20, with the project as it stood that day. The development
history before then is kept privately. Commit hashes that the documents cite from before that date
(for example `ff30035`, the OpenDccCLib re-vendor) refer to that history.

## License

- **This project's own files** are under the BSD 2-Clause License, in [LICENSE](LICENSE): the
  firmware written here, the tools, the web page and the documentation.
- **Third-party code:** [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) lists every library in
  the firmware, vendored or linked at build time, with its license and notices. [licenses/](licenses/)
  holds the long license texts. Both go with every firmware release. The Arduino-Pico core is
  LGPL-2.1, so a release also offers the core's source; that file says how.
- The two libraries the station is built on, both by Jim Kueneman and BSD-2-Clause:
  [OpenLcbCLib](https://github.com/JimKueneman/OpenLcbCLib), the LCC/OpenLCB stack, and
  [OpenDccCLib](https://github.com/JimKueneman/OpenDccCLib), the DCC protocol engine.
