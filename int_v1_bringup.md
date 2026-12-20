# int_v1 bring-up (RPiPico_CS_int_v1)

The integrated command station (KiCad `RPiPico_CS_int_v1`; its README has the design). PCBs ordered
2026-11-02, parts 2026-11-03, **built by 2026-11-22** (the user, all at once on a hot plate, from the ibom of
2026-11-21); the bench starts at A1. Drafted 2026-11-03, from the netlist of 2026-11-02. The
Booster has its own list, `LCC_RPiPico_Booster/int_v1_bringup.md`: Parts A to C5 passed 2026-11-15 to
2026-11-18, on the same supplies, Pico, EEPROM, buttons and power stage as here. What it found that
applies here is in A4, B0, B1 and "Known before the bench". Its C6, the two boards together on the layout,
waited for this board's Parts A and B, then C1 and C2 (the user, 2026-11-20), and passed 2026-11-26: the
Booster read this board's repeater cleanly, and the POM relay (4e) worked.

The firmware compiles for this board (2026-11-21, core 6.4.0). The repo selected it from B0 (2026-11-22) until int_v2's B0 (2026-12-17);
compiled that day with arduino-cli, no warnings, 735,352 bytes, its marker reads
`board=cs-int-v1|chip=pico2w|track=altv2|hw=int_v1|sw=20.1`.

Alt v2 (`alt_v2_bringup.md`) proved the power stage, the firmware, the trip and RailCom; the figures to
expect in Parts B and C are its measurements. From B2 on, each step is a set-up and then its checks, in
order, with what to expect (rewritten so 2026-11-23, at the user's request). What this board is the first to test:
- U401 and U402, the 5 V and injection supplies, and J327;
- this layout around R201, U201, D5 and D6;
- 24 V, which alt v2 only ran at no load (its 8 A runs were at 12-15 V);
- the repeater at 2.2 Ω, with the bleed resistor;
- the Node parts on one board: EEPROM, buttons, FFC display, WiFi antenna.

The order:
- **Part A**, no firmware, the Pico held in reset;
- **Part B**, the firmware;
- **Part C**, what only this board can check.

Each step says what to expect and when to stop.

## Before anything

- **GND_ANALOG is not ground.** It is KIN (TP202), the bridge's second output, and the RailCom
  detector (U4, U5, U6, IC1, U7 pins 1-4) floats on it. With USB to the PC, GND is earthed, and so is
  a mains scope's clip. A clip on TP202, KOUT, TP201 or the detector shorts a bridge output to ground.
  - Scope clips go on GND only: TP206, J1 pin 3 or J6 pin 2.
  - **ALT_L and ALT_H are bridge outputs too** (U1): RJ45 pins 4 and 5, R11's pads, D3, D4. Tips only.
  - Track voltage: CH1 on TP201, CH2 on J1 pin 2, math CH1 − CH2.
  - The detector's supplies: a battery meter, black lead on TP202.
- **U201 was lost once to a probe** (alt v2, B7). Hold the board down as well as the probe, tie the J6
  and J1 leads to the bench, and lift the probe and turn the track off before changing anything.
- **A current-limited bench supply** for every first power-up. VM stays at 24 V or less: C1 and C2 are
  35 V parts.
- **USB alone runs only the Pico.** Pin 36 (its 3V3) is not connected: +3V3 comes from IC301, so
  without J6 and J327 there is no CAN, EEPROM or display. Power J6 first.
- Nothing on J1, J2, the RJ45 jacks or J311 until a step says so. J303 and J327 off, J401 off.
- **Some parts differ from the sheets' fields:** `int_v1_parts_order.md`, section 2.
- If you solder in stages, the supplies first (A3, A4), then the rest, so each step finds its own fault.

## Part A: no firmware

### A1. Look (unpowered)

- [x] U201 (VQFN-24, 0.5 mm pitch): pin 1 mark, every pin wetted, no bridges. U401 and U402: pin 1,
      and their pads soldered.
- [x] **After the hot plate:** under a magnifier, no tombstoned 0805 or 1206 part, no solder balls, no bridge
      along U1, U105 (0.65 mm), IC302 and the SOICs. Each SOT-23-5/6 lead down on its pad (IC1, U120): the
      Booster's B2 found a lifted pin there, which its A1 had passed; this board's A3 found FB401 open, which
      this look had passed (2026-11-22). If the Pico went through the hot plate
      too, its own parts still sit square.
- [x] Polarity and orientation:
  - C1, C2, C210, C302;
  - D1, cathode on VM;
  - D5 and D6, cathode = the large pad: D5's on KOUT, D6's on KIN;
  - D309 and D401, band on the cathode: D309's toward C302, D401's toward INJ_OUT;
  - D7-D10, D202, the LEDs;
  - Q1, tab = drain = VTRACK;
  - U1, U105, IC301, IC302, IC303, IC305 pin 1;
  - U4 (79L05) and U5 (78L05): their SOT-89 pinouts differ;
  - U6, U7, IC1, U120.
- [x] U7 is an ISO6720**B**DR, not the F version. IC305 is a 24LC256 in the narrow package.
- [x] D401 is the SMA part, SSA34-E3/61T.
- [x] **J316 bridged 2-3**, to +3V3. It ships open, and without it the station has no configuration
      memory. Not 1-2: that puts IC305 and its pull-ups R313, R314 on 5 V, at the Pico's pins.
- [x] Solder jumpers, otherwise as drawn:
  - bridged in copper: JP101 (1-2), JP301, JP302, JP303, JP304, JP305, JP310;
  - open: JP2 (Q1 in circuit), JP306-JP309 (IC305's address and write protect), JP334, JP335.
- [x] R204 33k, R212 and R213 10 Ω fitted. R210, R211, C212, C213 and C214 not fitted.
- [x] R7 and R8 2.2 Ω, R11 10 k, C113 10 nF.
- [x] **Voltages the values do not show** (the ibom against the orders, 2026-11-21; the KiCad project's
      ibom has them in its Build Note column since, its README "The first build's BOM and ibom"):
  - C15 and C16 50 V (CL31B104KBCNFNC). They hold the detector's rectified supply, about VM − 0.7 V against
    GND_ANALOG, so 23 V at 24 V. The rest of the ibom's "100nF" 1206 row is on 5 V or less, and its 16 V
    SH31B104K160CT does there.
  - C402 and C408 50 V, the same part: they are on VM.
  - C411, C412 and C413, the injection output (up to 15 V), 25 V or more: CC1206KKX5R8BB226 on C411 and C412.
    The ibom puts C405 and C406 (+5V) in the same row; the 16 V CL31A226MOCLNNC does for those two.
- [x] **Out of the KiCad BOM, but in the ibom since 2026-11-21:** a 1x2 header on J327, or the logic has no power;
      J316 and the solder jumpers above. J324 is optional, but a header there makes A4's short and B0's reset
      easier. R210 and R211 (not fitted) are out of the ibom since.
      **2026-11-22** (the user): A1 passes, every item.

### A2. Meter (unpowered)

| Between | Expect | Otherwise |
|---|---|---|
| J6.1 – J6.2 | climbs (bulk capacitors charging) | a short on VTRACK/VM |
| +5V (J312 pin 1) – TP206 | kilohms or more | under 100 Ω: a short on 5 V |
| +3V3 (R207 pad 1) – TP206 | kilohms or more | under 100 Ω: a short on 3.3 V |
| INJ_OUT (J303 pin 1) – TP206 | about 110 kΩ (R403, R404), climbing | a short on the injection side |
| Diode test, red on TP206, black on TP201 | about 0.5 V: Q202's body diode | 0 V: Q202 shorted, or a bridge |
| Red on TP201, black on VM (C210 +) | about 0.5 V: Q201 | |
| Red on TP206, black on TP202 | about 0.5 V: Q204 | |
| Red on TP202, black on VM | about 0.5 V: Q203 | |
| Each of those four reversed | 2.3-2.8 V on alt v2: not open, since the other FET's body diode conducts | under about 0.3 V: a leaky or shorted FET |
| TP202 – J1.2 | about 1.8 Ω (R4) | |
| R3, R6, R15 pad 1 – TP206 | 8-10 kΩ | |
| R16, R17, R18 pad 1 – TP206 | 8-10 kΩ | |
| JP101's middle pad – TP206 | 0 Ω | PMODE not low |
| RJ45 pin 4 – pin 5 | about 10 kΩ (R11) | |
| RJ45 pins 3, 6, 7 – TP206 | 0 Ω (JP304, JP301) | |
| RJ45 pin 8 – J303 pin 2, each jack | under an ohm or two (F301, F302) | |

On the four supply rows, read the meter's first figure, not where it settles. A good rail starts low and
climbs as its capacitors charge; a short reads near 0 Ω at once and stays there. The Booster's +3V3 row
passed here with a dead short on it, found only in A4.

On the low rows (R4, the 0 Ω rows, F301 and F302), short the meter's leads together on the same range first
and take that off: a handheld reads a few tenths of an ohm there with nothing between its leads. In circuit
nothing can read higher than the part itself: whatever sits across R4 (D5, D6, R5's path) only lowers it.

**2026-11-22** (the user): A2 passes, every row; figures not noted, except TP202 – J1.2 (R4): 2.4 Ω, with
the leads shorted 0.5-0.6 Ω, so R4 is 1.8-1.9 Ω. It is PNP300JR-73-1R8, 1.8 Ω ±5 % (1.71-1.89 Ω): within it.

### A3. VM alone, J327 off

The logic has no power, so U201 and U105 sleep. U402 runs: it is on VM directly.

- [x] 12.0 V into J6 (pin 1 +), limit 50 mA. The capacitors take about a quarter of a second, then a few
      mA: D2 through R2, the VM divider, U402 and the sleep currents. Over 10 mA: switch off and find it.
      D2 lit.
- [x] VM at C210 +: 12.0 V. From J6.1 to C210 +: a few millivolts. About 0.5 V means Q1 is off.
- [x] Q1's gate: about 10 V below VM.
- [x] VM_SENSE (C120): 1.00 V, VM × 9.1/109.1. Perhaps less: the Booster read 0.79 V at this step (2026-11-15),
      its gp28 clamping into the unpowered 3.3 V rail. Here VM_SENSE meets U120 first, unpowered too. A6 reads it
      with the logic on.
- [x] J327 pin 1: 11.3-11.7 V (FB401, then D309, which drops less with only the meter on it). J327 pin 2 and
      +5V: 0 V. Near 0 V: FB401 or D309 open, or D309 backwards (its band faces J327).
- [x] ALT_L and ALT_H (R11's pads): 0 V.
- [x] INJ_OUT (J303 pin 1): at 12 V it follows the supply, about 11.5 V. J303 pin 2: 0 V, D304 off.
- [x] Raise VM to 15 V: INJ_OUT 12.0 V (11.8-12.2).
- [x] J401 shunt on 1-2, VM 24 V: INJ_OUT 14.5 V, and never over 14.98 V. Shunt off: 12 V at once.
- [x] Optional, 12 V reversed, limit 50 mA: no current (Q1).
- [ ] The supply the layout will use, plugged in hot: VM's rise at C210 stays under 2 V/µs (DRV8701E).

**2026-11-22** (the user): the rest passes. Three readings differ, and one step was not done:
- VM_SENSE 571 mV at 12 V, below the Booster's 0.79 V. It is a clamp, as there: the divider's 1.00 V comes
  through 8.3 kΩ (R120 ∥ R121), so 571 mV is about 50 µA through a protection diode into the unpowered 3.3 V
  rail. Harmless; A4 and A6 read it with the logic on.
- **J327 pin 1 530 mV, not 11.3 V: FB401 was open**, a joint the hot plate left unmade that A1's look passed.
  Fixed, J327 pin 1 reads 11.66 V. With only C302 and the meter on it, D309 carries almost no current, so the
  M7 drops about 0.35 V; with the logic's load (A4) it is nearer 0.7 V.
- J327 pin 2 445 mV and falling. Nothing feeds that side with J327 off (C401, C402 and U401's input), so it
  is a charge left behind, perhaps by the probe touching both pins. Read it again once pin 1 is right: 0 V.
- VM's rise at C210 not measured: before the layout.

### A4. The logic on

The Pico stays in reset: short J324's pads (RUN to GND), whatever it has loaded. VM 12 V, limit 200 mA.

**The Pico in reset pulls its pins down** (the pads' reset default). The Booster measured it on the same Pico 2
(its `int_v1_bringup.md` A4, 2026-11-15): 31 µA at 0.74 V, 38 µA at 1.7 V, 59 µA at 3.0 V, about 50 kΩ near 3 V.
A pin on a weak pull-up or a high source impedance reads low until the firmware sets the pin. A4 and A6 below.

- [x] Shunt on J327. A few tens of mA. Over 200 mA: switch off and find it.
      The Booster at this step (2026-11-15): its supply held 200 mA and VM fell to 4.8 V. A slow ramp from 0 V
      found it: U401 starts near 4.1 V and IC301 near 4.6 V, and the load came on with IC301, so it was on +3V3.
      It was a solder bridge from +3V3 to GND. Cleared, it drew 29 mA at 12 V. Its A2 +3V3 row had passed, so if
      the limit holds here, ramp VM and see which supply the load comes on with.
- [x] +5V (J312 pin 1): 5.02 V (4.93-5.11).
- [x] +3V3 (R207 pad 1): 3.3 V (3.2-3.4). The Pico's own pin 36: about 3.3 V.
- [x] VSYS (Pico pin 39): about 5 V. Q301 is on, with no USB.
- [x] TP204 (GP5) about 1.7 V, D201 glowing faintly: the Pico's pull-down against R207 (47 k), with R208 and D201
      from +3V3 to GP5 (the Booster: 1.7 V, D201 on). A fault, nFAULT or SNSOUT low, takes TP204 near 0 V and lights
      D201 fully. B1 checks 3.3 V and D201 off, with the firmware's pull-up. J316's middle pad 3.3 V.
- [x] VM 24 V: the same +5V and +3V3. U401 and IC301 stay cool to a finger.
- [x] VM back to 12 V. Take J327 off and on with VM up: +5V follows.

**2026-11-22** (the user): A4 passes, every item. VM_SENSE (C120) 738 mV at 12 V, the Pico's pull-down through
the divider's 8.3 kΩ, as the Booster's 0.741 V (A6's U120 row expects it).

### A5. Injection, under load

J327 off is fine here. Power resistors, as for alt v2's B4: 6 W in each of the first step's two, so the
aluminum-clad ones, and briefly. VM's limit 1.5 A: 12 W out of U402 at 15 V is about 0.9 A in.

- [x] VM 15 V, 12 Ω (two 6 Ω in series) from J303 pin 1 to TP206: INJ_OUT holds 12.0 V at 1 A.
- [x] VM 24 V, J401 on 1-2, 18 Ω (three 6 Ω in series, about 0.8 A): INJ_OUT holds 14.5 V. A few
      minutes: U402, L402, D401 warm, not hot. Shunt off afterwards.
- [x] Shunt on J303, an RJ45 breakout, 24 Ω (four 6 Ω) from pin 8 to pin 7, one jack, then the other:
      12 V, 0.5 A, D304 lit. Shunt off afterwards.
- [ ] Optional, a second supply, 12 V limit 50 mA, into J303 pin 2 with J303's shunt on and VM off: VM
      stays at 0 V (D401 stops another LCC supply back-feeding the board).

**2026-11-22** (the user): A5 passes, the first three items. The optional back-feed check not done.

### A6. Static drive by hand

Every driver at DC, current-limited, before the firmware drives them at DCC speed. As alt v2's A4.

Set-up:
- J324 still shorted. Each control line is low through its pull-down; a wire from R207 pad 1 (+3V3)
  takes it high.
- VM 12 V, limit 0.5 A.
- 47 Ω 5 W across J1.1-J1.2, or four strings of four 1/4 W 47 Ω in parallel.

Main track (U201):

| Step | R15 pad 1, nSLEEP | R6 pad 1, EN | R3 pad 1, PH | Expect |
|---|---|---|---|---|
| 1 | low | low | low | TP205 (VREF) 2.40 V. D201 off |
| 2 | high | low | low | After 1 ms, brake: 0 V on J1. DVDD (C206) 3.0-3.5 V; AVDD (C205) 4.4-5.2 V; VCP (C203 at U201 pin 2) 20.5-22.5 V. D201 off. TP203 = VOFF, 0-250 mV (alt v2's two chips: 49 and 60 mV) |
| 3 | high | high | low | Reverse: TP201 ≈ 0, KIN ≈ VM. One of D101/D102 lit. 0.25 A. TP203 about 51 mV above step 2. NEG5V_ANALOG (C18) −5 V against TP202 |
| 4 | high | high | high | Forward: TP201 ≈ VM, KIN ≈ 0. The other LED. 5V_ANALOG (C17) +5 V against TP202 |
| 5 | high | low | either | Brake again: 0 V on J1 |
| 6 | low | either | either | Asleep: J1 floats. D201 off |

- [x] Steps 1-6 as in the table. "D201 off" means not fully lit: with the Pico in reset it glows faintly, TP204
      about 1.7 V (A4). D201 bright, TP204 near 0 V, at any step means a fault: stop.
- [x] In steps 3 and 4, R11's pads show ±12 V too, with EN high whatever nSLEEP does: U1 follows. In
      step 5, both 0 V.
- [x] Programming track (U105), about 94-100 Ω across J2, R18 pad 1 (nSLEEP) and R17 pad 1 (EN) high:
      J2 shows ±VM as R16 pad 1 (PH) goes low and high; about 120-128 mA. Not 47 Ω: it is close to
      U105's chop point.
- [x] U120, read at Pico pin 34 (GP28). B3 reads VM again with the firmware's pad settings.
  - R18 pad 1 low: VM_SENSE, 1.00 V by the divider. With the Pico in reset its pull-down takes it to about
    0.75 V (the Booster's 0.741 V, through the divider's 8.3 kΩ).
  - R18 pad 1 high: SVC_CS, U105's IPROPI into R112 (24.3 k). It shows only while the programming track
    carries current: R17 high too, the 94-100 Ω on J2. With EN low it reads 0 V.
  - With the track carrying 120-128 mA, IPROPI is 450 µA/A of it, about 56 µA: 1.31-1.40 V into R112 alone.
    Through U120 the Pico's pull-down in reset takes about 30 µA of that, so C113 pad 1 and pin 34 both read
    about 0.6-0.7 V. C113 at 1.31-1.40 V with pin 34 at 0 V: U120's pin 1 (B2) is not connected.
- [ ] Remove the wires and J324's short.

**2026-11-22** (the user): steps 1-6, R11's pads and the programming track pass, and U120 with R18 low.
U120 with R18 high read 0 V at pin 34. The row did not say then that the programming track has to carry
current, or that the reset pull-down takes half of SVC_CS. Read again as above: C113 pad 1 and pin 34 both
0.635 V, so U120 passes, and Part A with it.

## Part B: the firmware

### B0. Build and load

- [x] `BoardSettings.h`: `CS_BOARD_INT_V1` uncommented, 2026-11-22 (`CS_TRACK_HW_ALT_V2` was selected already).
      The repo builds for this board since.
- [x] **The hardware version: "int_v1"** (the user, 2026-11-22). `BOARD_HARDWARE_VERSION_STR` now follows the
      board selected: "int_v1", "int_v2", or "3.0" for the Node board. `CDI.xml`'s `<hardwareVersion>` is
      "int_v1", and `check_cdi.py` reads the selection and checks the two agree. To build for the Node board
      again: comment `CS_BOARD_INT_V1` out, set `<hardwareVersion>` to 3.0, then `py tools/check_cdi.py --fix-array`.
- [x] Build: Pico 2 W, Flash Size "4MB (Sketch: 2MB, FS: 2MB)". The marker says `board=cs-int-v1`.
- [x] **Load it over USB, J6 powered.** The update (JMRI or the web page) refuses an image naming another
      board, so an image for the Node board and one for this board do not cross. A blank Pico shows up as the
      RP2350 drive by itself. Otherwise, as on the Booster (C0): hold BOOTSEL, short J324's pads for a moment,
      release BOOTSEL, and copy the `.uf2` onto the drive.
- [x] **No other node on CAN yet** (no LCC cable until C2), so the boot ends with "CAN: nothing has left for
      ... ms (no other node on the bus?): frames are dropped until one is taken", and runs on. Before
      2026-11-17 this was a watchdog reset every 3 s, found on the Booster (its C0). A watchdog reset here
      means the image lacks that fix.
- [x] The EEPROM is new, so everything starts at its default: trip current 8800 mA, WiFi On with no
      network, so the access point `lcc-cs-xxxxxx`. Provision the node ID, its own and not the alt v2
      card's: `N<12 hex digits>`, then `Y`.

**2026-11-22** (the user): loaded, and it boots fine. Node ID 05.01.01.01.94.FC, provisioned in the EEPROM's
protected region; B1's reboot confirms it stays.

### B1. First boot, both tracks off

VM 12 V, limit 1 A. USB to the PC.

- [x] The boot banner, `prot`: "alt v2 board, DRV8701E main track (8 A)". D201 off, TP204 3.3 V.
- [x] Trip Current to 2400 mA until B7, by the web page or JMRI, as alt v2 started.
- [x] Reboot: the setting and the node ID stayed. That is the EEPROM working: if not, look at J316.
- [x] TP205 2.40 V. `mcur`: main 0 mA, the offset still the typical 50 mV, the supply read at once
      (the programming track starts off) and within 1 % of a meter on C210 +.
- [x] **The factory reset gesture, new on this board.** GP15 is loaded by D301 (yellow) through R318 and
      JP305. With the internal pull-up, that LED may hold the pin near 1.8 V, as D1 held GP28 on the Node
      board (alt v2, B3), which is under the RP2350's 2 V for a sure high. The gesture wants both pins low,
      so:
  - the Booster, the same circuit (its C0 step 8, 2026-11-17): GP15 1.908 V, GP14 1.907 V. Both read high,
    and its button tests passed. GP14 matched GP15 there though D312 is drawn blue. The 1206 LEDs came from
    your stock: section 3 of `int_v1_parts_order.md` gives all three colours one LCSC number, C2297;
  - meter on Pico pin 20 (GP15): note the volts, and D312's colour. Pin 19 (GP14) is the display's reset
    once the gesture check is past: driven high, 3.3 V, D312 lit bright through R319. So pressing Blue then
    leaves D312 lit (R312 only draws 3.3 mA from the pin), while pressing Gold puts D301 out (GP15 keeps
    its pull-up). That LED test tells for Gold only;
  - **The firmware reads the buttons about 2 s after power-up**, after its wait for USB and the banner, and
    then wants them held 2 s more. So hold from power-up for 5 s, the console open: with both held it
    prints "Blue+Gold held at boot", then "factory reset requested". No line at all: one of them read high;
  - **Blue alone held 5 s at boot: a normal boot.** If that resets the settings, GP15 is reading low: a
    finding, and the fix is in the firmware or R318;
  - Gold alone held 5 s: a normal boot;
  - both held 5 s: settings back to defaults, node ID kept. Set Trip Current again.
  - The buttons, unpowered, ohms to TP206: Pico pin 19 (GP14) about 1 kΩ with Blue (SW302) pressed, through
    JP310 and R312, and far higher released; pin 20 (GP15) the same with Gold (SW303), through JP305 and
    R310. Across the switch's own legs: 0 Ω pressed.

**2026-11-22** (the user): B1 passes but for the gesture, which did not reset; the user suspects the Blue
switch: pressed, it leaves D312 lit, where Gold puts D301 out. That is GP14 driven high as the display's
reset, so it does not show a fault. The step said "both held 2 s" until then, too short for the firmware
(above): open until the switch test and a 5 s hold. Then the user resoldered the switches, and the factory
reset works: settings back to defaults, node ID kept. B1 passes. Blue alone and Gold alone, and GP15's volts,
not reported then.

**2026-11-28** (the user): Blue alone and Gold alone, each held 5 s at boot, and both released before 2 s:
a normal boot every time, nothing reset. GP15's volts were not taken.

### B2. Main track on, no load

**Set up**
1. VM 12 V, limit 1 A, J6. USB to the PC, the console open. Nothing on J1 or J2.
2. Scope probes at ×10, each compensated on the scope's calibrator square first (flat tops).
3. Hook points (TP201 and TP206 are bare pads, so a hook slides off them). Either:
   - J1's plug with a 2 cm solid stub in each screw, ends bent into hooks, kept apart (pin 1 to pin 3 is
     a short on the track). Pin 1 is MAIN_OUT1 (the same net as TP201), pin 2 KOUT, pin 3 GND; or
   - a resistor-lead tail soldered upright on TP201 and on TP206.

   **No tail on TP202**: it is KIN, a bridge output, and a ground clip there shorts it (above).
4. CH1 on J1 pin 1 (or TP201), CH2 on J1 pin 2. Both ground clips on J1 pin 3 (or TP206). DC, 5 V/div.
   Math CH1 − CH2 is the track voltage.
5. Console `booster 0 on`. (`booster 0 off` turns it off; booster 0 is this board's own track.)

**Checks**
- [x] **1. LEDs.** D101 and D102 (yellow, one per polarity) both lit. D201 (red, chopping) off.
- [x] **2. Timing.** Capture about 10 ms of both channels and export it as CSV: it holds two or more
      cutouts. On CH1 − CH2:
      - the track swings ±12 V;
      - '1' halves 57.8-58.2 µs, '0' halves 115-117 µs, the two halves of each '1' within 3 µs of each
        other;
      - the cutout: a flat 0 V. From the last edge before it, the 0 V starts 26-32 µs later and ends
        454-488 µs later.

      Send the CSV, or these figures.
- [x] **3. Edges.** 5 V/div (2 V/div clips this scope near 10 V), 200 ns/div, the fastest sample rate,
      trigger on CH1 rising through 6 V, Single. Export it, then the same on CH1 falling.
      - CH1 − CH2 goes from −9.6 V to +9.6 V (−80 % to +80 %) in about 0.5 µs, and crosses zero once;
      - CH1 alone and CH2 alone each stay between about −0.3 V and 12.9 V.

      More than that is this layout's: note it, and stop there. The snubbers' places are empty (R210/C212,
      R211/C213); if it rings, start at 2.2 Ω and 2.2 nF.
- [x] **4. `mcur`, a second after the track goes on:**
      - main track: the average (the second figure) near 0 mA, the peak under about 100 mA;
      - "nFAULT low 0", "chops 0";
      - "highest second since boot": note it (a power-on inside a second can lift it once);
      - "sense amplifier offset taken off": 0-250 mV, "from N readings in RailCom cutouts". `mcur` again a
        few seconds later: N has grown.
- [x] **5. Power-ons.** `mcur on` prints a line every second. `booster 0 off`, then `booster 0 on`, four
      times, a few seconds apart. Every line: "nFAULT low: main 0". "main chops" 0, except the second of
      each power-on (4-5) and power-off (1): the driver waking and going to sleep, far under the 16 in one
      5 ms window a trip needs. `mcur off`.
- [ ] **5b. Optional: what the fault line does at power-on.** CH1 on TP204 (a tail helps), clip on GND,
      2 V/div, 200 µs/div, trigger on CH1 falling, Single. `booster 0 on`: export. Then the same with
      `booster 0 off`. Expected: a few short lows within the first 1.5 ms after the power-on, while the
      DRV8701E wakes; one at the power-off.
- [x] **6. The detector's supplies.** A battery meter, black lead held on TP202 (a probe, not a clip):
      C17 pad 1 +5 V, C18 pad 1 −5 V.
- [x] **7. RailCom input.** Meter against TP206: Pico pin 32 (GP27, U7 pin 7) 3.3 V.
- [ ] `booster 0 off`.

Note: the '1' halves, the two cutout times, the edge time, each channel's lowest and highest, and the
offset.

**2026-11-23** (the user; `CS-B2-2.csv`, `CS-B2-3a.csv`, `-3b`, `-3a2`, `-3b2` in `Documents\Sandboxing`):
**B2 passes**, every check (5b, optional, not done).
- **Timing** (`CS-B2-2`, 100 ms at 5 µs, 14 cutouts): all 1324 edges on a 58.006 µs grid within ±0.8 µs.
  At this capture's resolution, '1' halves read 57.0-59.0 µs, the two halves of a '1' within 2.0 µs, and
  '0' halves 115.4-116.9 µs. The edge captures, at 67 ns, give the '1' halves exactly: 57.93-58.11 µs.
  The cutouts are brakes, each pin within 0.05 V of GND. They start 27.1-29.2 µs after the last edge and
  end 455.6-458.0 µs after it (`CS-B2-3b` at 67 ns: 27.63 and 455.96 µs). The next edge comes at
  463.0-464.3 µs.
- **Edges** (`CS-B2-3a2`, `-3b2`, 5 V/div, 67 ns, 31 edges): one zero crossing per edge. −80 % to +80 %
  across the rails: rising 0.52-0.60 µs, falling 0.58-0.59 µs. The rails against GND, VM 12.09 V: CH1
  −0.27 to 12.45 V, CH2 −0.18 to 12.15 V, inside −0.3 V and VM + 0.9 V. That overshoot is one step of the
  scope's ADC at 5 V/div (0.2 V) past each level, so no ringing to see. '0' halves at 67 ns: 115.95-116.06 µs.
  The first two captures (`-3a`, `-3b`) were at 2 V/div, where CH1 clipped at 9.95 V and CH2 at 9.53 V. Check
  3 said 2 V/div then, and now says 5 V/div.
- **`mcur`**: main 83 / 6 mA, then 50 / 7 mA; "nFAULT low 0", "chops 0"; the highest second since boot
  93 mA. The offset 44.1 mV from 35,920 cutout readings, then 44.4 mV from 37,637. Supply 12.09 V.
- **Power-ons** (`mcur on`, six times): "nFAULT low: main 0" in every line. "main chops" was 0 in every
  second but those with a power change: 4-5 in the second of each power-on, 1 in each power-off. The
  chop counter counts the fault line's falling edges whether or not the driver is awake. Its comment
  expects one when the driver wakes. The DRV8701E holds nFAULT low while it wakes, and the wake gate keeps
  the readings out of the first 1.5 ms. A trip needs 16 in one 5 ms window, so this is far from one. 5b
  can show the line itself.
- **Checks 6 and 7**: C17 +5 V, C18 −5 V, GP27 3.3 V.
- **On the way**: the power was switched from the web page's Screen tab (Web Screen set to View and Touch,
  no panel on the board), through the access point. So the access point, the web page and the headless
  Screen tab with touch work on this board and core 6.4.0.

### B3. Supply voltage reading

**Set up**
1. Both tracks off (as from boot), nothing on J1 or J2. Supply limit 1 A.
2. A meter on C210 + against TP206.

**Checks**
- [x] **1. 12 V.** `mcur`'s first line, "Supply (VM): … V, measured 0 s ago", within 1 % of the meter
      (0.12 V).
- [x] **2. 15 V**, then **24 V**: the same, within 0.15 V and 0.24 V.
- [x] **3. Held while programming.** VM back to 12 V. `enter` (the programming track on, nothing on it).
      `mcur` twice, a few seconds apart: "measured N s ago (held while the programming track is
      powered)", N growing. `exit`, wait 2 s, `mcur`: "measured 0 s ago" again.

**2026-11-23** (the user): **B3 passes.** Meter on C210 + against `mcur`:

| Meter | `mcur` | Difference |
|---|---|---|
| 11.99 V | 12.09 V | +0.10 V, +0.83 % |
| 14.99 V | 15.12 V | +0.13 V, +0.87 % |
| 23.99 V | 24.15 V | +0.16 V, +0.67 % |

The reading runs 0.7-0.9 % high throughout: about 0.5 % of gain and 0.04 V of offset, within the divider's
1 % resistors and the ADC's reference. 24 V reads as straight as 12 V: no LED loads GP28 here. After `enter`
the 12.09 V was held, "measured 16 s ago", then "23 s ago", with the programming track on at 2 / 1 mA. After
`exit`, "measured 0 s ago" again.

### B4. The current reading and `mcal`

**Set up**
1. The four 6 Ω power resistors: short the meter's leads, note that, then meter each and take it off.
   Label each with its value.
2. `prot`: the limit is 2400 mA. If it says 8800 (B1's factory reset), set Trip Current to 2400 on the
   web page first (access point `lcc-cs-xxxxxx`, password `lccstation`, `http://192.168.42.1`).
3. VM 12 V, limit 3 A. Nothing on J1. `booster 0 on`.

**Checks**
- [x] **1. No load.** Note the supply's current with all its digits: the no-load current. And `mcur`'s
      main line.
- [x] **2. 12 Ω** (two 6 Ω in series) across J1 pins 1-2. After a few seconds note the supply's current,
      `mcur`'s main average (the second figure) and its "driven NN.NN %" line. Send the three: the
      load's current is the supply's current less the no-load current, divided by the driven share, and
      `mcur` should be within about 3 % of it (10 % at worst, the amplifier's gain spread).
- [x] **3. 6 Ω** (one): the same.

      **2026-11-23** (the user), VM 12 V at the supply, trip 2400 mA. Each load's current is the supply's
      current less the no-load 0.045 A, divided by the 94.09 % driven:

      | Load | Supply | VM read | `mcur` peak / average | Load's current | `mcur` against it |
      |---|---|---|---|---|---|
      | none | 0.045 A | 12.09 V | 58 / 8 mA | 0 | |
      | 12 Ω | 0.958 A | 12.00 V | 989 / 923 mA | 970 mA | 4.9 % low |
      | 6 Ω | 1.810 A | 11.90 V | 1916 / 1807 mA | 1876 mA | 3.7 % low |

      Within the amplifier's ±10 %, though under the about 3 % expected. This chip reads lower than alt v2's
      two did: against the datasheet's scaling, without the typical x0.9670, it reads 1.6 % and 0.4 % low,
      where they read 2.9 % and 3.7 % high. `mcal` (5) corrects it for this board, so expect a refinement
      near x1.04. The two points also fit a gain of 0.976 with about 24 mA of offset, which the supply's
      three-digit no-load reading and the offset's warming (43.6, 45.3, 46.2 mV) can account for. "nFAULT low
      0, chops 0" throughout; the peaks 66 and 109 mA over the averages. The station draws 45 mA from 12 V
      here with the main track on and no load (no display, WiFi's access point up).
- [x] **4. Set up for the calibration.** `booster 0 off`. Trip Current to 8800 mA on the web page. Supply
      limit 10 A. The load: all four 6 Ω in parallel (1.5 Ω, 8 A at 12 V, 24 W in each), on the plate with
      the fan running.
- [x] **5. `mcal`.** `booster 0 on` at 12 V. Wait about 3 minutes: the load's current falls slowly as it
      warms. Note the supply's current with all its digits, then at once `mcal <that> <the no-load
      current>`, in A with a point (`mcal 7.912 0.270`) or in mA. It prints the load's current it worked
      out, its own reading, and the refinement: within a few percent of x1.0000, and "stored".
      `booster 0 off`.
- [x] **6. Kept.** `reboot`: the banner says "Main track current refined for this board ('mcal'): x…", the
      same figure. `cfgdefaults`, then `mcal`: still the same.

      **2026-11-23** (the user): Trip Current 8800 mA from the web page. At the 1.5 Ω load, `mcal 6.515
      0.045`: "(6515 - 45) mA / 93.92 % driven = 6889 mA; the last second read 6709 mA", **refined for this
      board x1.0268**, stored in the protected region. The reading was 2.6 % low at 6.9 A, as checks 2 and
      3's gain of 0.976 with a 24 mA offset predicts (2.7 %). Against the datasheet's scaling this chip is
      x0.9929 (0.9670 × 1.0268); alt v2's two were x0.9709 and x0.9633. After `reboot` the banner says
      "Main track current refined for this board ('mcal'): x1.0268", and `mcal` the same. Then `cfgdefaults`
      ("the node ID and the main track's current calibration are not settings"), and `mcal` still says
      x1.0268. **B4 passes.**
      The load drew 6.9 A, not 8 A: 12 V at the supply, less the drops (Schottky, FETs, R201, leads), into
      the four resistors warm.
      The banner also shows WiFi joined to the user's network (192.168.10.72, `lcc-cs-0194fc.local`), the
      LCC upgrade offered, and the image 762,788 bytes, CRC-32 9c74b729.

### B5. Programming track

**Set up**
1. VM 12 V, limit 1 A. The main track off. Nothing on J1.
2. The 47 Ω strings from A6 (four 1/4 W 47 Ω in series each): two in parallel make 94 Ω, four make 47 Ω.

**Checks**
- [x] **1. A decoder.** A locomotive on a short track on J2. `enter`, then:
      - `read 1`: its address, in 1-3 s;
      - `read 8`: its manufacturer (151 for ESU);
      - `write <cv> <value>` of a value it already has (CV 1, or CV 3 as read), in about a quarter of a
        second. Not CV 8: on ESU decoders a write there resets the decoder, which then stays silent until
        its power is cycled;
      - `exit`, and the locomotive off J2.
- [x] **2. 94 Ω** (two strings) on J2. `enter`, `mcur`: the programming track 115-141 mA (12 V / 94 Ω is
      128 mA). `exit`.
- [x] **3. 47 Ω** (four strings, about 255 mA). `enter`: within a second, "*** PROGRAMMING TRACK SHORT
      CIRCUIT: … mA peak, over the 210 mA limit for 150 ms -- programming track power cut". `exit`.
- [x] **4. A short**: a wire across J2. `enter`: "*** PROGRAMMING TRACK SHORT CIRCUIT: … the driver's fault
      output low in …% of the readings, for 150 ms -- programming track power cut". `exit`, the wire off.

JMRI's programmer is in C2, once JMRI is connected.

**2026-11-23** (the user): **B5 passes.**
- **The decoder** (ESU), from the display's Program page in the web page's Screen tab, so through the same
  LCC CV path JMRI uses: CV 1 → 100 in 2175 ms, CV 2 → 3, CV 3 → 4, CV 4 → 3 (2.4-2.6 s each), CV 8 → 151
  in 1666 ms, CV 7 → 255 in 967 ms. CV 3 written 5 in 219 ms, and read back 5.
- **94 Ω**: `mcur` 119 / 118 mA (12.09 V; the strings measured 94-100 Ω in A6). "highest second since boot
  299 mA" by then, from the decoder's earlier power-ons: a moment, well short of the 150 ms trip.
- **47 Ω**: "286 mA peak, over the 210 mA limit for 150 ms -- programming track power cut".
- **The short**: "113 mA peak, the driver's fault output low in 100% of the readings, for 150 ms --
  programming track power cut". U105 shuts down and retries, so the reading hardly sees it; the fault line
  cuts it.
- With the main track off since the reboot, `mcur`'s offset was back at the datasheet's 50.0 mV, "no cutout
  measured yet": it is measured only while the main track runs.

### B6. RailCom

**Set up**
1. VM 12 V, limit 1 A. A short track on J1 (in its plug, pins 1 and 2), and a RailCom locomotive whose
   address you know. `booster 0 on`.

**Checks**
- [x] **1. One locomotive.**
      - `presence`: lists its address within a few seconds.
      - `rcread <address>`: prints what the decoder has reported.
      - `pomread <address> 1`: answers its address, in about 30 ms (27-42).
- [x] **2. Two locomotives**, each acquired on a throttle (the display's, or JMRI's), so the station sends
      packets to both. Every decoder answers in Channel 1 after a packet for any locomotive, so two on one
      detector collide there (S-9.3.2), and each is then seen by its Channel 2 replies, which follow only
      packets for it. A locomotive no throttle has acquired is not seen while another is on the track.
      `presence` lists both, and a minute later both are still there with "heard" counts grown. Lift one
      off: it leaves the list within 5 s (the presence timeout), and the other stays.

**2026-11-23** (the user): check 1 passes. 143 (long) entered at the power-on; `rcread 143`: "confirmed
address: 143"; `pomread 143 1` → 5 in 35 ms (CV 1 is the short address, unused with a long one). `presence`:
"143L PRESENT … heard 715x, 0 of them after a packet for a different address", then 870x. 143 already had a
train node, so the station was sending its packets.
Check 2 as first written ("no throttle: presence lists both") was wrong. With 143 on the track, 2378 was not
seen until the throttle screen acquired it. Once it had a train node it entered, left, and entered again; the
power off then took both out. Check 2 is rewritten above.
Check 2 again, both acquired: **passes.** `presence` lists both, "2378L … heard 352x" and "143L … heard 337x",
then 637x and 623x a minute later, each "0 of them after a packet for a different address" (Channel 2 alone).
2378 lifted off: "LCC presence: 2378L left", and 143 stayed.
Checks 3 and 4, first captures (`CS-B6-3.csv`, `CS-B6-4.csv`, 2 ms at 0.1 µs, one cutout each, neither with a
reply in it):
- **3**: GP27 low while the track is driven, with a 0.7-1.0 µs high blip at every DCC edge, 58 µs apart
  (the current through zero as the bridge turns). High from the brake's start to 427 µs into it, the whole
  cutout, then low again. CH2 sat flat at 24.27 V, the top of the scope's range: its probe was likely on ×1
  with the scope set for ×10 (VM 12 V). It only marks the cutout here.
- **4**: KIN (CH2) in the cutout −0.04 to 0.00 V, within one of the scope's 40 mV steps (1 V/div, ×1) of
  GND: −12 to +20 mV in 2 µs averages. KOUT − KIN about 40 mV while the rail was driven low just before the
  brake (the locomotive's current in R4), then noise of ±10 mV through the cutout: no reply there.
- Both to capture again as above, for a reply: set aside for now (the user, 2026-11-23), on to B7. RailCom
  itself works (checks 1 and 2); what is open is the reply seen on GP27, and its size across R4.
Replies follow only some cutouts: a locomotive answers in Channel 2 only after a packet for it, so most
cutouts are silent. A 2 ms capture rarely holds one. So checks 3 and 4 take 100 ms (10 ms/div) at a time,
about 14 cutouts, with one locomotive on the track, acquired on a throttle, and `pomread <address> 1` typed
a few times during the capture. Repeat until a reply shows; the CSV shows them even where the screen cannot.

- [ ] **3. The receiver on the scope.** CH1 on Pico pin 32 (GP27, or U7 pin 7), 2 V/div. CH2 on J1 pin 1,
      5 V/div, its probe and the scope's setting both ×10. Both clips on GND. 10 ms/div, Single, trigger on
      CH2 falling. Export. With a locomotive drawing current, GP27 sits low while the track is driven, with
      a 1 µs high blip at each DCC edge, and high through each cutout (the flat stretch on CH2). A reply
      shows as low pulses inside a cutout.
- [ ] **4. For the next spin's detector** (`command_station_design.md`, "Next spin: read R4 at ground
      level"). Two things: KIN stays at GND in the cutout, and how large a reply is across R4.
      - KIN: CH1 on KOUT (J1 pin 2), CH2 tip on KIN (TP202), probes at ×1, both clips on GND (never on
        TP202), one cutout captured. CH2 within a few mV of 0 V there.
      - The reply: since KIN is at GND, KOUT alone shows R4's voltage. CH1 on KOUT, ×1, the most sensitive
        range (20 mV/div; outside the cutout the trace clips, only the cutout matters). CH2 on GP27 (Pico
        pin 32), 2 V/div, which marks where a reply is. 10 ms/div, Single, as in check 3. Expected: where
        GP27 shows a reply, KOUT steps up about 43-61 mV (24-34 mA in R4's 1.8 Ω) on its bits.
- [ ] `booster 0 off`.

### B7. Short circuits

**Set up**
1. The bench supply at 12 V, its limit 10 A, a 15 A fuse in its + lead. (A supply that folds back at a low
   limit hides what the driver does.)
2. Trip Current 8800 mA (as B4 left it), Trip Time 30 ms (the default). `prot` shows both.
3. A bus: a two-conductor cable of the layout's gauge and length (its longest run; 19 ft of 12 AWG will
   do), in a loose loop, not on a spool. J1 pins 1-2 at one end, a piece of track at the other. A quarter.
4. The board and its J6 and J1 leads tied down (above).
5. CH1 on J1 pin 1 (the track), CH2 on pin 4 of an RJ45 breakout in one jack (ALT_L, the cable's DCC).
   Both clips on GND. 5 V/div, 1 ms/div, Normal, trigger on CH1.

**Checks**
- [x] **1. A derailment.** `booster 0 on`. Drop the quarter across the rails at the far end. Within about
      30 ms the track goes off, D201 lit until then. The console: "*** MAIN TRACK SHORT CIRCUIT: … the
      driver holding the current at its own limit (its fault line fell N times in 5 ms) … -- power cut",
      N about 145-175. CH2 carries DCC throughout. Lift the quarter; `booster 0 on`: "Short circuit hold
      lifted", the track on. Three times.
- [x] **2. Turned on into it.** The quarter left on the rails, `booster 0 on`: the same trip. Three times.

      **2026-11-23** (the user): checks 1 and 2 pass, bench supply at 12 V. `prot`: "a 5 ms window's average
      over 8800 mA, or the driver's fault output low for half the readings, or the driver chopping at its
      limit (16 falls of its fault line in a window), for 30 ms (driver limits at 10683 mA)". Six trips, every
      one on the count: "the driver holding the current at its own limit (its fault line fell 142-155 times
      in 5 ms), for 30 ms -- power cut", the readings 2550-2612 mA average (2662-2708 mA peak) meanwhile.
      Each "this district only, nothing sent on LCC" (Trip Scope's default). Each `booster 0 on` after it:
      "Short circuit hold lifted", the track on. No reboot.
- [x] **3. SP.** Track off. CH1, a ×10 probe in a holder, with its ground spring (not the clip), tip on
      R212 pad 2 (U201's side), spring on R201 pad 2 (GND). R201's GND pad is 4-7 mm from U201's pins:
      hold the board and the probe down. CH2 on TP204 (SNSOUT; a tail there helps). CH1 at its most
      sensitive range, 5 µs/div, trigger on CH2 falling, Single. `booster 0 on`, then drop the quarter.
      Repeat a few times, exporting each. Expected: CH1's lowest sample
      above −0.5 V (TI's limit: −0.5 V continuous, −1 V for 10 µs). Track off and the probe lifted before
      anything is changed. If the driver chops with no overload, C214 is the place for a filter capacitor.
- [x] **4. A dead short at J1.** A short heavy wire across J1 pins 1-2 in the plug. `booster 0 on`: the
      track goes off within 30 ms, the console "… the driver's fault output low in …%" or the fault-line
      count. Remove the wire. VM off, then A2's four diode checks (TP206 to TP201, TP201 to C210 +,
      TP206 to TP202, TP202 to C210 +): each about 0.5 V.
- [x] **5. No reboot.** Through 1-4 the console shows no boot banner. After every trip, one
      `booster 0 on` turns the track on.

      **2026-11-23** (the user): checks 3, 4 and 5 pass.
      - **SP** (`CS-B7-3a.csv`, `-3b`, `-3c`; 1.33 ms each at 67 ns; CH1 SP at 79 mV steps, CH2 TP204). SP's
        lowest sample in all three is −0.03 V, its level in the brake, against TI's −0.5 V. Nothing below it,
        so it stays above about −0.07 V.
        - 3a and 3c, the quarter at the far end: the driver chops. SNSOUT is low 24.4 µs at a time (its fixed
          off time) and drives 9.1-10.3 µs between, about 15 µs for the first drive after a DCC edge. That is
          two chops per half-bit, about 170 per 5 ms, as the count's 141-155. SP rises to 0.05-0.13 V in each
          drive (about 11-13 A in R201's 10 mΩ, at this resolution) and falls back in each off time. 3c starts
          with 456 µs of normal driving, then the chopping.
        - 3b: the driver's own shutdown instead. SNSOUT high 1045 µs, then low to the capture's end (288 µs
          and more), SP never over 0.05 V.
      - **Three more quarters** tripped on the count, 141-151 falls in 5 ms, 2522-2547 mA average shown.
      - **The dead short at J1**: "1476 mA average (peak 2724 mA), the driver's fault output low in 100% of
        the readings, for 30 ms -- power cut". The fault line, as designed: in a hard short the driver shuts
        down and retries every 3 ms. The four diode checks afterwards about 0.5 V each.
      - No reboot through any of it.
- [x] **6. The layout's supply.** The same at 15 V on the layout's own supply: 1, 2 and 4, no reboot.

      **2026-11-23** (the user): passes, and **B7 passes.** Six quarters at the far end, every one on the
      count: "its fault line fell 158-173 times in 5 ms", 1907-1956 mA average shown (2036-2144 mA peak).
      The dead short at J1: "1592 mA average (peak 2780 mA), the driver's fault output low in 100% of the
      readings". No reboot: the supply held the station up through every short.

### B8. 8 A for 40 minutes

**Set up**
1. The bench supply, limit 10 A, the 15 A fuse. Trip Current 8800 mA.
2. The 1.5 Ω load (four 6 Ω in parallel) across J1 pins 1-2, on the plate with the fan running.
3. A thermocouple bead taped to D5's large pad (its cathode; D5 runs hotter than D6). Leave it there:
   a bead held by hand reads its contact more than the part.
4. `booster 0 on`, then raise VM until `mcur`'s main average reads about 8000 mA (near 13.5 V). Note the
   time: the minutes below count from here.

**Checks**
- [x] **1. Steady.** `mcur` every 5 minutes: the average near 8000 mA, "nFAULT low 0", "chops 0". Note
      the time, `mcur`'s main line, the offset and D5's temperature each time.
- [x] **2. D5 settles.** Every 2-3 minutes until two readings agree within 1-2 °C: expect about 50-55 °C.
      **Above 100 °C: `booster 0 off` and stop.**
- [x] **3. The rest.** Once D5 has settled, tape the bead to each for a minute, in turn, and note it: D6
      (a few °C under D5), the four FETs (about 35-40 °C), U201 (about the board round it), R201, then the
      parts new on this board: FB401, U401, IC301, Q1, J1 and J6. The logic parts (FB401, U401, IC301)
      should stay near the board's temperature, not the power stage's.
- [x] **4. Past 36 minutes**: `mcur` still reads (not "no readings").
- [x] `booster 0 off`.

      **2026-11-23** (the user): 42 minutes, and **B8 passes** on its rules (steady, no fault, under the
      100 °C stop, readings past 35.8 minutes). It runs hotter than alt v2, though: see below.
      - **`mcur`, five times:** 7749-7773 / 8145-8170 mA (average / peak), 3211-3236 readings a second,
        "nFAULT low 0, chops 0" every time, the highest second since boot 8204 mA, driven 94.1 % of each
        second. VM 12.99 V at the start, 12.90 V at the end. The offset taken off: 53.7 mV just after the
        power-on, then 59.8, 60.0, 60.5 and 60.1 mV (44 mV cold in B2): it rises with the heat as on alt v2
        (50 to 66 mV), and it is measured in the cutouts and taken off.
      - **Past 35.8 minutes:** the last `mcur` came just before the power-off at about 42 minutes. The
        offset's count says the same: 144963 cutout readings. That is one per cutout in which a sampled tick
        lands in the 100 µs window. Alt v2 sampled every 4th tick and counted 71-74 a second, so every 5th
        tick gives about 58 a second here, and 144963 is about 41.6 minutes. (The main readings agree:
        3220 a second here, 4040 on alt v2's B8, 4/5 of it.) Its 87193 is about 25 minutes, when D5 settled.
      - **Temperatures, settled** (the bead taped): D5 80 °C, settled about 25 minutes in; D6 77 °C; the
        FETs up to 56 °C; U201 55 °C; R201 66 °C; the board 53 °C in the hot area. No other part warm,
        the new ones (FB401, U401, IC301, Q1, J1, J6) among them. The power was switched off from the web
        page's Screen tab.
      - **Against alt v2's B8** (8.07 A real, this one 7.76 A): alt v2's D5 settled at 51-54 °C and D6 at
        49-51 °C, U201 at 39 °C, the other parts about 37 °C and the board 37-40 °C. So this board is about
        15 °C hotter all round, and D5/D6 sit 25-27 °C over the board round them, against 14 there.
      - **Not the copper:** D5/D6's copper is the same on both boards, from the two PCB files: KOUT (D5's
        cathode, with J1 pin 2 and R4) 164 mm² here and 161 mm² on alt v2, GND_ANALOG (D6's) 1553 and
        1440 mm², all four layers, the same stack-up (1 oz outside, 0.5 oz inside). Nor one bad joint:
        D5 and D6 are within 3 °C of each other, as on alt v2, though D6 has nine times the copper.
      - **How it was run** (the user): the board taped flat to a mat, no air moving round it, the room
        77 °F (25 °C). The bead with thermal paste, taped, under a wad of paper towel for a slight pressure.
        So the board shed its heat from its top alone, in still air, and the wad kept in some of the heat
        of each spot it read. A worst case: over the room, D5 rose 55 °C and the board 28 °C.
      - **What differs from alt v2:** how alt v2 sat and the room's temperature that day were not noted.
        The method differs too, and the two err in opposite directions: alt v2's settled figures were read
        with the bead held on each part until the meter settled, which reads low; this board's under the
        wad read higher than the part in open air. So the real gap is less than 25 °C, by an amount not
        known.
      - **Is 80 °C a problem?** Not for the parts: D5/D6 are SS10P4s, rated to 150 °C at the junction, and
        their reverse voltage is only the other's forward drop, so their leakage cannot run away. R201
        (0.6 W in a 2512) and J1 are well inside theirs. An enclosure adds its own rise: the same 55 °C
        at 40 °C inside a case puts D5 near 95 °C, still well under its rating. For the published board:
        mount it on standoffs with air under it, not flat on a surface.

### B9. 24 V

**Set up**
1. The bench supply at 24 V, never more (C1 and C2 are 35 V parts). Its limit 10 A, the 15 A fuse in its +
   lead. Trip Current 8800 mA, Trip Time 30 ms: `prot` shows both.
2. Scope probes at ×10. CH1 on J1 pin 1, CH2 on J1 pin 2, both clips on J1 pin 3 (the hooked stubs in J1's
   plug). DC, **10 V/div**: 5 V/div clips this scope at about 24.3 V. One step is then about 0.4 V. Math
   CH1 − CH2 is the track voltage.
3. At hand: one 6 Ω load on the plate with the fan; the bus (19 ft of 12 AWG in a loose loop, a piece of
   track at its far end) and the quarter.

**Checks**
- [x] **1. No load, the edges.** Nothing on J1 but the probes. `booster 0 on`. 200 ns/div, the fastest
      sample rate, trigger on CH1 rising through 12 V, Single; export. Then the same on CH1 falling.
      Expect CH1 − CH2 to go from −19 V to +19 V (−80 % to +80 %) in about a microsecond or less, and to
      cross zero once. CH1 and CH2 each stay between about −1 V and 25 V against GND. `booster 0 off`.

      **2026-11-23** (the user): passes. `CS-B9-1a.csv` and `-1b`: 4 ms each at 200 ns a sample, 0.2 V
      steps, nothing clipped.
      - 117 edges, each crossing zero once.
      - −80 % to +80 %: 0.51-0.60 µs, as at 12 V (B2: 0.52-0.60 µs), so the rails slew about twice as fast
        at twice the voltage. The first edge after each cutout: 0.68-0.69 µs, 463.8 µs after the last edge
        before it (B2: 463.0-464.3 µs).
      - The rails: CH1 −0.48 to 25.58 V, CH2 −0.39 to 24.86 V, each at most 0.4 V past its own levels
        (CH1 −0.08 and 25.18 V, CH2 0.02 and 24.66 V; the two probes' gains differ by 2 %).
      - At 200 ns a sample, a ring faster than about 400 ns would not show; none is expected with nothing
        on J1. Checks 2 and 6 want the fastest rate (200 ns/div gives 67 ns a sample).
- [x] **2. 6 Ω.** The 6 Ω across J1 pins 1-2, the probes still on. About 4 A and 96 W in the load: a minute
      or two at a time. `booster 0 on`. `mcur`: the average about 3900 mA, "nFAULT low 0, chops 0". Two edge
      captures at **5 µs/div** (a 1.33 ms record at 67 ns a sample, about 20 edges), Single, trigger on CH1
      rising through 12 V, then on CH1 falling. Expect each rail between about −1.5 V and VM + 2 V (26 V)
      against GND, and one zero crossing. `booster 0 off`, the load off.

      **2026-11-23** (the user): `mcur` and the rails pass. The edges are a finding, to be judged where a
      decoder sits: at the bus's far end (6b).
      - `mcur`, twice: 3778 / 3962 and 3786 / 3970 mA (average / peak), "nFAULT low 0, chops 0", VM
        23.82-23.83 V, the track estimated at 23.32 V (6.16 Ω: the load warm).
      - `CS-B9-2a.csv` and `-2b`, 4 ms each at 200 ns a sample, 0.2 V steps, nothing clipped. The rails stay
        inside the limits: CH1 −0.28 to 24.97 V, CH2 0.01 to 24.66 V.
      - **Each edge takes 2.0-2.4 µs** from −80 % to +80 % (0.51-0.60 µs with no load), in three parts:
        - the track flips past 4 V within about 0.4 µs;
        - then for about 1 µs it rings around 0 V, both rails together near 21.5 V. It swings back as far
          as 5 V on the old side (2 V or more in half the edges) and crosses zero 1-7 times;
        - then the rest of the edge. The last pass through ±4 V takes 0.2-1.0 µs (8-40 V/µs; S-9.1 asks
          for 2.5).
      - **Likely why:** when the outgoing FETs turn off, the inductance of the load and its leads keeps
        the current flowing through the body diodes, which flips the track early. That current dies out
        before the incoming FETs turn on, so both outputs float, tied together by the load, until they
        do. The gate drive is 12.5 mA (R204, 33 kΩ), as on alt v2's J201 1-2. Alt v2 saw the same float
        on TP201 (its B9). At 8 A on the 19 ft bus it had one zero crossing per edge: the bus's inductance
        carried the current through. So a load with little inductance, right at J1, shows it most.
      - At 200 ns a sample the ring is not resolved: it changes sign at every sample.
      - **Again at 67 ns** (`CS-B9-2a2.csv`, `-2b2`; 1.33 ms each, 36 edges). CH1 −0.48 to 25.38 V, CH2
        −1.20 to 25.07 V: inside the limits. Each edge 2.00-2.13 µs from −80 % to +80 %, 5-7 zero crossings.
        One rising edge in detail:
        - 0-0.5 µs: the rising rail goes from 0 V to its high level, but the falling rail only gets halfway
          (12.5 V), so the track reaches about +12 V;
        - 0.5-1.7 µs: the current has died out and both outputs float. The falling rail springs back up,
          the track swings back to −4.5 V, and both rails ring together near 22 V with a period of about
          410 ns (370-570 ns over all edges, about 2.4 MHz). The ring falls under 2 V within about 1 µs
          (first to last zero crossing 0.98-1.22 µs);
        - 1.7-2.3 µs: the falling rail's low-side FET turns on and it goes down in about 0.6 µs.

        Over all edges, the swing back toward the old side reaches 2.5-8.0 V, each time for about half a
        ring period (200 ns).
      - **If the ring shows at the far end too**, the board already has the places for a remedy: the
        snubbers R210/C212 (MAIN_OUT1) and R211/C213 (GND_ANALOG), not fitted. Their 2.2 Ω and 2.2 nF were
        meant for ringing in the tens of MHz. A 2.4 MHz ring wants a larger capacitor and resistor, to be
        worked out from 6b's figures.
- [x] **3. A derailment, with VM watched.** The bus on J1 pins 1-2. Move CH1: tip on C210 +, clip on J1
      pin 3. 10 V/div, DC, 10 µs/div, Normal, trigger on CH1 rising through 27 V. `booster 0 on`, then drop
      the quarter across the rails at the far end. Within about 30 ms the track goes off, D201 lit until
      then. The console: "*** MAIN TRACK SHORT CIRCUIT: … the driver holding the current at its own limit
      (its fault line fell N times in 5 ms) … -- power cut", N well over 16. If the scope triggers, export
      it: VM's peak must stay under 35 V. No trigger: VM stayed under 27 V. Lift the quarter;
      `booster 0 on`: "Short circuit hold lifted", the track on. Three times.

      **2026-11-24** (the user): passes. Three drops, three trips, each on the count: "its fault line fell
      159 / 159 / 160 times in 5 ms" (16 needed), for 30 ms, power cut, "this district only, nothing sent on
      LCC" (Trip Scope at its default). The scope never triggered, so VM stayed under 27 V each time. After
      each, one `booster 0 on` lifted the hold and turned the track on; no boot banner.
      - About 160 falls in 5 ms is one chop every 31 µs, as on alt v2 (146-169 at 12 V on 2026-10-30, 158-175
        at 12-14 V on 2026-11-02).
      - The current shown, 1267-1284 mA average and 1323-1448 mA peak, is lower than at 12-15 V, and it
        falls as VM rises: B7 at 12 V 2550-2612 mA, B7 at 15 V 1907-1956 mA, here 1267-1284 mA. Each time
        VM × the current shown is about 30 W. In the brake the current circulates in the two low-side FETs
        and R201 carries none, so R201 sees only the drive's share, the power the short itself takes at the
        driver's limit. That does not depend on VM, so the current shown halves as VM doubles. It is not
        what trips.
- [x] **4. Turned on into it.** After a trip, the quarter left on the rails, `booster 0 on`: the same trip,
      and the same watch on VM. Three times. Then lift the quarter.

      **2026-11-24** (the user): passes. Three power-ons into the quarter, three trips on the count: "its
      fault line fell 173 / 159 / 160 times in 5 ms", for 30 ms, power cut, nothing sent on LCC. The scope
      never triggered: VM under 27 V. Each `booster 0 on` lifted the hold and the retry count started over;
      no boot banner. The current shown, 1233-1293 mA average and 1301-1457 mA peak, matches check 3's.
- [x] **5. SP.** Track off. CH1, a ×10 probe in a holder, with its ground spring (not the clip): tip on R212
      pad 2 (U201's side), spring on R201 pad 2 (GND). R201's GND pad is 4-7 mm from U201's pins: hold the
      board and the probe down. CH2 on TP204 (SNSOUT), with its clip on J1 pin 3. CH1 at 200 mV/div (steps
      of 40 mV, the finest this scope has with a ×10 probe), CH2 at 5 V/div, 5 µs/div, trigger on CH2
      falling through 1.5 V, Single.
      `booster 0 on`, then drop the quarter at the far end. Three times, exporting each. Expect CH1's lowest
      sample above −0.5 V (TI's limit: −0.5 V continuous, −1 V for 10 µs). Track off and the probe lifted
      before anything is changed.

      **2026-11-24** (the user): passes. `CS-B9-5a.csv`, `-5b`, `-5c`: 1.33 ms each at 67 ns, CH1 in 40 mV
      steps, CH2 in 0.2 V steps. Three trips on the count, "its fault line fell 173 / 160 / 173 times in
      5 ms", nothing sent on LCC, no boot banner.
      - SP's lowest sample is −0.03 V in 5a and 5b, its level in the brake, and −0.07 V in 5c: five single
        samples one step lower, four of them in the normal driving before the short. Against −0.5 V.
      - 5c has 578 µs of normal driving, then the chopping; 5a and 5b chop throughout. SNSOUT is low
        24.4 µs at a time (the driver's off time), or 18.8-20.7 µs when a DCC edge cuts it short, and drives
        5.4-7.7 µs between (B7 at 12 V: 9.1-10.3 µs). Two chops per half-bit, 46 falls in 1.33 ms: 173 per
        5 ms, as the console's count.
      - SP rises in each drive and falls back in each off time. Its highest sample is the 0.05 V step every
        time, so under about 0.07 V, where B7 at 12 V reached the 0.13 V step (79 mV steps, so above
        0.09 V). 0.07 V in R201's 10 mΩ is 7 A, under the 8.2 A B8 carried with no chop, so at this range
        the scope reads SP low or misses its top. If it reads low by as much as half, SP's lowest is still
        about −0.14 V. Not needed for this check: TP203 (SO, 20 times SP, through R209) would show the
        current at the chop.
- [x] **6. The bus, nothing at its far end.** The quarter off the track. CH1 and CH2 back on J1 pins 1 and
      2, clips on J1 pin 3, 10 V/div. `booster 0 on`. Two edge captures at 5 µs/div (67 ns a sample),
      Single, trigger on CH1 rising through 12 V, then on CH1 falling. Note how far CH1 − CH2 rings over
      its level and for how long, and each rail's lowest and highest against GND. A second zero crossing
      at an edge is a finding. `booster 0 off`.

      **2026-11-24** (the user): passes. `CS-B9-6a.csv` to `-6d`: 1.33 ms each at 67 ns, 0.4 V steps,
      nothing clipped. Levels +24.96 / −24.74 V.
      - 59 edges, each crossing zero once. −80 % to +80 %: 0.67-0.73 µs (check 1, nothing on J1:
        0.51-0.60 µs; the bus's capacitance takes the difference).
      - No ring: CH1 − CH2 goes at most 0.8 V (two steps) over its level and is within 1 V of it 0.47-0.53 µs
        after the zero crossing. Alt v2's open bus rang with a period of about 150 ns, but only at its
        fastest gate drive; at 67 ns a ring like that would show.
      - The rails: CH1 −0.48 to 25.38 V, CH2 −0.39 to 25.47 V, inside −1.5 V and VM + 2 V.
      - 6a holds a cutout, as in check 1: the track at 0 V from 27.7 µs after the last edge, back to its old
        side at 456 µs, the next edge at 463.8 µs.
- [x] **6b. The 6 Ω at the bus's far end**, as a decoder there sees it. The probes at the far end (CH1 on
      the rail from J1 pin 1, CH2 on the other), their clips on a wire from J1 pin 3. A minute or two.
      `booster 0 on`, the same two captures. Note the zero crossings per edge and the swing back toward
      the old side. `booster 0 off`, the load off.

      **2026-11-24** (the user): S-9.1's slope passes. The bus turns check 2's ring into one short dip, which
      C5's decoders will judge.
      - `CS-B9-6b-1.csv` to `-6`: 1.33 ms each at 67 ns, 0.4 V steps. Levels at the far end +24.15 / −23.12 V.
      - 105 edges. Each goes from −4 V to +4 V in 0.27-0.47 µs, 17-30 V/µs against S-9.1's 2.5 V/µs.
      - Then each dips back once, about 0.5 µs after its zero crossing, to between +3.3 V and −1.3 V, and is
        back inside ±4 V for 0.07-0.20 µs. 92 edges cross zero once; 13 cross it three times, at most
        1.3 V past zero, for one to three samples. Check 2 at J1: back to −4.5 V, 5-7 crossings over 1 µs.
      - Then the track climbs to its level over about 2 µs (the bus's inductance into 6 Ω): −80 % to +80 %
        in 2.47-2.73 µs.
      - Each rail against J1 pin 3 at the far end: CH2 down to −8.07 V at the brake into a cutout, CH1 up to
        26.59 V (two samples at one edge). That is the drop along the bus, between the far end and J1's
        ground; a decoder sees only CH1 − CH2, and the board's outputs are at J1 (check 2).
      - Whether a decoder minds a dip that short is C5's question, on the layout (15 V): a locomotive that
        stutters, or RailCom and POM errors, would point back here, and the snubbers (check 2) are where a
        remedy would go.
- [x] **7. No reboot.** Through 1-6b the console shows no boot banner. After every trip, one `booster 0 on`
      turns the track on.

      **2026-11-24** (the user): no reboot through B9, and every trip was cleared by one `booster 0 on`.
      **B9 passes.**

## Part C: what only this board can check

### C1. The repeater at 2.2 Ω (Phase 8)

**Set up**
1. VM 12 V, limit 1 A. The main track off, as from boot: the jacks carry DCC whether it is on or off.
2. An RJ45 breakout in one jack. ALT_L is pin 4, ALT_H pin 5; both are bridge outputs (U1), tips only.
3. CH1 on pin 4, CH2 on pin 5, both clips on GND (TP206 or J1 pin 3). 5 V/div. Math CH1 − CH2.
4. A 100 Ω load for pins 4-5: two of B5's 47 Ω strings in parallel (94 Ω) will do.

**Checks**
- [x] **1. No load.** Two captures, exported:
      - a long record, as `CS-C1-1` (200 ms at 10 µs a sample): the levels, CH1 − CH2 ±12 V, and some 28
        cutouts;
      - the halves, at 5 µs/div (1.33 ms at 67 ns a sample, about 20 halves), Single, trigger on CH1 rising
        through 6 V: '1' halves 57.8-58.2 µs, '0' halves 115-117 µs. At 10 µs a sample an edge is placed
        only to within a few µs.

      **2026-11-24** (the user): the long record, `CS-C1-1.csv` (200 ms at 10 µs a sample; the scope
      averages at that rate, so its values come in steps of a few mV), passes; the halves need the 5 µs/div
      capture.
      - CH1 − CH2 +12.43 / −12.11 V. Each pin −0.13 to 12.45 V against GND.
      - 1948 '1' halves, mean 58.015 µs; 631 '0' halves, mean 116.016 µs. Each half reads 56.3-60.6 µs and
        114.0-117.7 µs: the 10 µs sampling, not the signal.
      - 28 cutouts, 6.96-7.08 ms apart. In each, both pins within 0.05 V of GND (−0.045 to +0.051 V) from
        26.4-29.1 µs after the last edge, so U1 brakes even with nothing on the jack. Check 3 asks it again
        under load.

      **2026-11-24** (the user): the halves pass, and **check 1 passes.** `CS-C1-1a.csv`: 1.33 ms at 67 ns,
      0.2 V steps. 17 '1' halves 57.92-58.12 µs, two '0' halves 115.89 and 116.12 µs; the edges sit on a
      58.005 µs grid within ±0.10 µs. Each of the 20 edges crosses zero once, −80 % to +80 % in 0.33-0.40 µs
      (30-40 V/µs through ±4 V). CH1 − CH2 +12.43 / −12.01 V.
- [x] **2. Into 100 Ω,** the load across pins 4-5, the probes still on. A long record, as in check 1:
      about ±11.4 V, and at least ±8.5 V (S-9.1.2). If the layout will run below 12 V,
      repeat at its lowest VM: 9 V gives about 8.5 V, so 9 V is the floor.

      **2026-11-24** (the user): passes at 12 V. `CS-C1-2a.csv` and `-2b`, 200 ms each at 10 µs.
      - 2a, 12 V: CH1 − CH2 +11.58 / −11.21 V. Each pin driven high 11.83 V (CH1) and 11.54 V (CH2), low
        0.33 V and 0.22-0.25 V: about 0.25 V of it is 115 mA in R7 or R8. Mean '1' half 58.009 µs, '0' half
        116.006 µs.
      - 2b, the lower VM (its levels are 0.74 of 2a's, so about 9 V): +8.60 / −8.28 V, right on S-9.1.2's
        8.5 V line. CH1's high reads 0.2-0.4 V over CH2's in every capture, loaded or not, so the two
        probes' gains can't settle which side of the line it is on. With some margin the floor is 9.5 V,
        not 9 V. The layout's supply is 15 V.
- [x] **3. The cutout at the jack**, in the same capture: each pin within about 0.05 V of GND, from about
      27 µs to 455 µs after the last edge before it.

      **2026-11-24** (the user): passes. 28 cutouts in each of 2a and 2b: both pins at −0.055 to −0.017 V on
      average, never over +0.045 V, from 26.1-29.5 µs after the last edge to 454-469 µs. The later ends
      are the 10 µs sampling: the track's 8 µs on its old side before the first edge (B9 check 1) falls
      between samples.
- [x] **4. A short at the jack, at 12 V only, for a second or two.** Never held, never at 24 V: R7 and R8
      would take about 3 W each at 12 V and 5.5 W at 24 V, against their 1 W (`command_station_design.md`,
      "Output protection").
      1. VM at 12 V, the 100 Ω off the breakout, the main track off.
      2. CH1 on R7 pad 1 (U1's OUT1), CH2 on R7 pad 2 (ALT_L), both clips on TP206. 5 V/div. Math
         CH1 − CH2 is the drop across R7: about 0.25 V into 100 Ω, about 5.7 V for 2.6 A.
      3. 5 µs/div (1.33 ms at 67 ns a sample), Single, trigger on CH1 rising through 6 V. Arm it only once
         the wire is on: the DCC on the jack would trigger it at once.
      4. A wire across the breakout's pins 4-5, then Single, then lift the wire: about a second in all.
         Export.
      5. Expect U1 to chop: CH1 − CH2 in pulses of about 5.7 V a few µs long, about 25 µs apart, on about
         a fifth of the time, and near 0 V between. The console shows no boot banner. With the wire off, DCC
         on the jack at once.

      **2026-11-24** (the user): U1 chops as expected. Two captures, each 1.67 ms at 83 ns, 0.2 V steps, the
      wire on throughout.
      - `CS-C1-4a.csv`, both probes on R7: 58 pulses across R7, 5.0-6.7 µs long, 25.6-30.8 µs apart (four
        per '0' half), on 21.3 % of the time, near 0 V between them while U1 brakes. When OUT1 drives high,
        OUT1 11.85 V, ALT_L 6.29 V, R7 +5.56 V: 2.5 A. When it sinks, OUT1 0.33 V, ALT_L 5.28 V, R7 −4.94 V:
        2.25 A. That is 11-14 W in R7 while on, about 2.7 W at 21 %, against its 1 W: the 3 W expected, and
        why a short at the jack is never held.
      - `CS-C1-4.csv` before it: CH1's tip was not on R7 pad 1 (it never rose over 0.33 V), but CH2 at ALT_L
        shows the same chopping, 41 pulses at 5.3 and 6.3-6.5 V. It also holds a cutout, 0 V through it;
        the first drive after it ran 40 µs before U1 chopped, then the chopping again.
      - The console stayed up, no boot banner, and with the wire off DCC was back on the jack at once (the
        user). **Check 4 passes.**
- [x] **5. The bleed.** VM off: a meter across pins 4-5, about 10 kΩ (R11).
      **2026-11-24** (the user): 9.98 kΩ.
- [x] **6. Label** the jacks (S-9.1.2 §5): Full Scale about 475 mA; pin 4 ALT_L, pin 5 ALT_H, and which of
      them is A (positive) and which B.
      **2026-11-24** (the user): moved to the int_v2 spin, as silkscreen by J301/J302 (its README, "Planned
      for v2"): Full Scale, about 200 mA with v2's PTCs, pin 5 ALT_H DCC A, pin 4 ALT_L DCC B (TCS's
      names). **C1 passes.**

### C2. LCC

**Set up**
1. An LCC cable from one jack to another node, the bus terminated at both ends. VM 12 V.
2. JMRI on the PC, connected by WiFi (USB on the bench only): the station's access point, or your network
   once C4 has it there.

**Checks**
- [x] **1. JMRI sees the node.** Its SNIP: "Gamble", "LCC Command Station", hardware version "int_v1". Its
      CDI opens.
- [x] **2. A setting both ways.** Change one in JMRI and save: the web page shows it. Change one on the web
      page: JMRI reads it back.
- [x] **3. JMRI's programmer** (service mode), a locomotive on J2: read CV 1 and CV 8, write a value it
      already has. With the main track off, then on.
- [x] **4. Injection.** VM 15 V. Shunt on J303: 12 V (11.8-12.2) on pin 8 of both jacks against pin 7,
      D304 lit, and a node with no supply of its own powered from the cable. Then VM 24 V and J401 on 1-2:
      14.5 V. J401 off, J303 off, VM back to 12 V.

      **2026-11-24** (the user): checks 1-4 pass. Check 4's readings at pin 8: 11.62 V with J401 off, then
      14.6 V twice with J401 on 1-2 (14.5 V expected).
      - 11.62 V is under 11.8-12.2. The 14.5 V setting reads right, and both settings share U402's reference
        and R403/R404, so the regulator's divider is not low.
      - It matches U402 following a 12 V supply: A3 read INJ_OUT about 11.5 V at VM 12 V, and 12.0 V at
        VM 15 V; A5 had 12 V at the jacks at 0.5 A. VM was 12 V for that reading (the user), so it is U402
        out of headroom, not a fault, and A5 already has the 12 V setting at the jacks with VM at 15 V.
- [x] **5. Under load.** B8's 1.5 Ω load at 8 A for a few minutes, CAN traffic running (JMRI reading the
      CDI). No CAN trouble: the console shows no "CAN: nothing has left for … ms" line (the driver's report
      when no node acknowledges its frames) and no boot banner, and JMRI's CDI read finishes without a
      timeout. The console has no command that shows the MCP2518's error counters, so errors that a resend
      corrects do not show.

      **2026-11-24** (the user): passes, no CAN errors. **C2 passes.**

### C3. Display

**Set up**
1. VM off. Plug the FFC into J311, contacts facing as on `Display101Adapter`.
2. J312 to the panel's supply (5 V or 3.3 V, from its datasheet).
3. JP334 stays open, as built.

**Checks**
- [x] **1. The 7" panel.** VM on: the pages draw, touch works. If the backlight stays dark: VM off, bridge
      JP334 1-2 (the backlight on +VIN; 2-3 would put it on GP15, the Gold button's pin).
- [x] **2. The 10.1" panel**: the same.
- [x] **3. Reset.** D312 (blue) is lit once booted: GP14, the display's reset, is high.
- [x] **4. Headless.** VM off, the FFC out, VM on: the station gives up on the panel after about 3 s and
      runs on (console, LCC, the web page's Screen tab).

      **2026-11-24** (the user): checks 1-4 pass.
- [x] **5. No interference.** The display on, the main track at 8 A (B8's load), a CV read on J2 from the
      Program page: the read works, no touches by themselves, no redraw errors.

      **2026-11-24** (the user): **fails: CV reads fail with the main track at 8 A.**
      - Main track off: CV 1 → 100 in 2176 ms, CV 4 → 3 in 2379 ms.
      - Main track on, 8 A: 9 reads, 2 answered, both right (CV 2 → 3; CV 3 → 5 on its second try). The
        other 7 ended "0x2032 write did not verify" after 2.4-3.1 s: the library's closing verify of the byte
        found no ACK. So nothing wrong was reported, only nothing at all.
      - C2 check 3 read with the main track on and no load, and passed. So it is the main track's current,
        and probably not the display, which keeps off its buses during an ACK (`callbacks_cv_activity.*`).
      - What the ACK detection has to see: about 10 mA over the decoder's idle current, about 1.1 mV per mA
        at the ADC, a 6 mA threshold, for 5-7 ms. Gaps of up to 348 µs inside an ACK are bridged.
      - The tick takes the programming track's reading a few µs after it toggles the main track's pins
        (`DccConfig_58us_timer_isr()`). Three places 8 A could reach that reading:
        - the main track's edges: 8 A reversing just before the reading;
        - the RailCom cutouts: the 8 A stops for about 430 µs after every packet, longer than the 348 µs
          the detector bridges. A ground or VM step lasting that long splits an ACK, or stretches it
          past 7 ms;
        - the main channel's reading, one tick in five, on the same ADC.
      - The touch and redraw parts of this check are not reported yet.
      - **Narrowed the same day** (the user):
        - At 8 A, JMRI's programmer with the display off the Program page: still read errors. So it is not
          the display.
        - The 6 Ω on J1 (1.86 A): no read errors. So it grows with the main track's current.
      - The sense: U105's IPROPI into R112 (24.3 kΩ) with C113 (10 nF), 10.9 mV per mA, filtered with a
        time constant of 243 µs. A 10 mA ACK is about 110 mV there, and the 6 mA threshold 66 mV.
        - A shift of 66 mV in the ground would take about 8 mΩ of shared ground at 8 A. The edges' few
          µs are lost in the filter. So the ADC's side is the less likely way in.
        - More likely the programming track's current itself changes: at each cutout the 8 A stops and VM
          rises by 8 A times the supply's source resistance, then falls when the 8 A returns. The
          decoder's input capacitor charges at the rise and, at the fall, carries the decoder, the ACK
          included, until it is back down. That leaves a gap in the track's current. At 8 A it could be
          longer than the detector's 348 µs bridge, so an ACK is split; at 1.86 A it is a quarter as long.
- [x] **5b. What the ADC sees.** The scope shows VM and the programming track's sense together, during a
      read.
      1. VM 12 V, the locomotive on J2, JMRI's programmer.
      2. CH1, ×10, on C210 + (VM); CH2, ×10, on R112 pad 1 (SVC_CS; pad 2 is GND). Both clips on TP206.
         CH1 at 5 V/div, CH2 at 500 mV/div.
      3. `CS-C1-1`'s setting (200 ms at 10 µs a sample: at that rate the scope averages, so steps of a few
         mV show). Trigger on CH2 rising, Normal, the trigger point a quarter of the way in.
      4. The main track on with nothing on J1. Read CV 1 from JMRI. Set the trigger level halfway between
         the decoder's idle and its ACKs, so that only an ACK triggers it. Export one capture with an
         ACK in it.
      5. The 1.5 Ω on J1 (8 A). Read CV 1 again, and export two or three captures. Then one with the
         trigger mode at Auto and no read running: VM and SVC_CS at the cutouts alone.
      6. The main track off, the load off.

      Expect, if VM is the way in: VM a few tenths of a volt higher in each cutout, and SVC_CS at 8 A
      falling below the decoder's idle after each cutout, splitting an ACK. If SVC_CS is clean at R112 and
      the reads still fail, it is the ADC's side, and the next step is a capture of the readings in the
      diagnostics build.

      **2026-11-24** (the user): `CS-C3-5b-1.csv` to `-5`. The scope triggered only at a fast setting:
      each capture is 1.7 ms at 83 ns, 0.2 V steps on CH1 and 40 mV on CH2, read here as 50 µs averages.
      1.7 ms is too short for a whole ACK, and none of the five holds a cutout (one every 7 ms or so).
      - 5b-1, nothing on J1: VM 12.03 V; SVC_CS 126-133 mV, the decoder idle (about 12 mA). It ends
        rising to 147 mV.
      - 5b-2 triggered when the main track's power came on: **SVC_CS rose with the 8 A** (the user). After
        it, 150-185 mV.
      - 5b-3 to 5b-5, 8 A: VM 11.65 V, 0.38 V under the no-load figure, so about 47 mΩ between the bench
        supply and C210. SVC_CS 165-190 mV before an ACK, then 225-240 mV in it (5b-4 from about 0.5 ms,
        5b-5 from about 1 ms; 5b-3 is all ACK).
      - So against TP206, SVC_CS sits 40-60 mV (about 4-5 mA) higher while the main track draws 8 A, and
        the ACK rises only 50-60 mV (about 5 mA) above that.
      - A new way in, if the ADC sees that shift too: each cutout stops the 8 A for about 430 µs and the
        shift goes with it. C113 stretches the dip. An ACK only about 66 mV over the baseline then drops
        under the threshold for longer than the 348 µs bridge, and is split.
- [x] **5c. The shift, at the ADC.** Long captures, no trigger. VM marks the cutouts: it rises about 0.38 V
      in each.
      1. VM 12 V, the 1.5 Ω on J1 (8 A), the main track on. Read any CV from JMRI once, so the programming
         track is powered (it stays on after a read).
      2. `CS-C1-1`'s setting (200 ms at 10 µs a sample), the trigger mode at Auto, Single. CH1, ×10, on
         C210 + at 5 V/div, **its clip off**: the scope's two clips are one node, so two clips on two
         grounds would short the very shift being measured. One clip, CH2's, sets the reference.
      3. **What the ADC converts:** CH2, ×10, its tip on R112 pad 1 (SVC_CS), its clip on the Pico's pin 33
         (AGND, the ADC's own ground, between GP27 and GP28). 500 mV/div. One capture.
      4. **Where the shift is:** CH2's tip on R112 pad 2 (GND), its clip on TP206. 500 mV/div. One capture.
      5. Step 3 again with nothing on J1, for the same readings at no load.
      6. The main track off, the load off.

      **2026-11-24** (the user): `CS-C3-5b-2b.csv` (step 3), `-3b` (step 4), `-4b` (step 5): 4 s each at
      200 µs a sample, averaged, 0.2 mV steps on CH2. And `-2a`: the main track switched on into 8 A,
      40 ms at 2 µs.
      - **At idle the ADC's input does not move with the 8 A.** SVC_CS against pin 33: 68.9 mV (65-71) at
        8 A (2b), 69.7 mV (68-71) with nothing on J1 (4b). Lined up on 2b's 545 cutouts (VM 11.65 V, 12.22 V
        in each, 7.2 ms apart), SVC_CS moves +0.8 mV in a cutout and −1.6 mV after it: about 0.2 mA.
      - VM rises 0.57 V in each cutout, above its no-load 12.09 V: the bench supply overshoots when the 8 A
        stops.
      - R112's ground against TP206 (3b): 3.7 mV, within ±10 mV, 8 mV lower in the cutouts. So R112 and
        TP206 are within about 10 mV of each other.
      - 2a, its clip on TP206 (the user): SVC_CS 68 mV before the main track's power came on, about 160 mV
        with the 8 A flowing, and back to 90-117 mV in each cutout (0.5 ms averages).
        - Against pin 33 it stays at 69 mV at 8 A (2b). So while the 8 A flows, the Pico's ground sits about
          90 mV above TP206, about 11 mΩ of ground between them, and SVC_CS rises with it.
        - The ADC converts against its own ground, so at idle it does not see the shift. Why SVC_CS follows
          the Pico's ground and not R112's (3b: within 10 mV of TP206) is not settled.
        - For the int_v2 layout either way: 90 mV of ground between the main driver and the Pico at 8 A.
      - None of these was taken during a read. 5b's higher levels were.
- [x] **5d. During a read, at the ADC.** 5c's set-up and setting (4 s at 200 µs a sample, Auto, Single),
      CH1 on C210 + with its clip off, CH2's tip on R112 pad 1 and its clip on pin 33.
      1. The 1.5 Ω on J1 (8 A). Press Single, then at once start a read of CV 1 in JMRI: the read takes
         about 2.5 s, inside the 4 s. Export it, and note whether the read failed.
      2. The same with nothing on J1.
      3. The main track off, the load off.

      This shows the ACKs as the ADC gets them: whether they reach 66 mV over the level before them, and
      whether the cutouts at 8 A split them.

      **2026-11-24** (the user): `CS-C3-5d.csv` and `-5d-1`, both at 8 A, 4 s each at 200 µs a sample (5d
      triggered on CH2 rising, 5d-1 at Auto). The capture with nothing on J1 was not taken. **The ACKs are
      only about as large as the threshold.**
      - 15 ACKs, each 6.0-6.2 ms long, 73-76 ms apart in groups of four. Each rises about 40 mV in its first
        200 µs (C113), 45-55 mV by 1 ms, and 60-75 mV after that, with about ±10 mV of ripple.
      - Over the level before each: a mean of 56-65 mV, 5.1-6.0 mA, against the detector's 6 mA (66 mV).
        10-63 % of the 200 µs averages clear 66 mV. With the detector's 348 µs bridge, the longest span
        that would count is 0.4-3.2 ms, never the 5 ms an ACK needs. The ADC's single 58 µs readings are
        noisier than these averages, but the margin is gone either way.
      - The cutouts are a lesser part: VM rises 0.6 V in each (11.65 → 12.25 V), and SVC_CS dips up to
        about 20 mV after some of them, not all.
      - So with this decoder, about 5.5 mA of ACK at 8 A against a 6 mA threshold. At 1.86 A and at no load
        VM is 0.3-0.4 V higher and the ACK a little larger, just enough. The threshold dates from v1C's
        sense (`dcc_user_config.h`: 1.1 mV per mA, an ACK of about 10 mA there). int_v1's R112 gives 10
        times the signal, 10.9 mV per mA, with the idle steady to about 1 mV in 200 µs averages. That
        leaves room for a lower threshold.
- [x] **5e. The fix, on the bench.** Changed 2026-11-24 (the user's go-ahead): the ACK threshold and the
      idle tracker's freeze band follow the board (`SVC_ACK_THRESHOLD_MA`, `SVC_ACK_FREEZE_MA` in
      `board_configs/CommandStationTrackHw.h`). They are 3 and 2 mA with R112's 24.3k, and 6 and 4 mA on
      v1C as before. `dcc_user_config.h` takes the threshold from there; the built library compares
      against 3. Load the new build by USB, then:
      1. **8 A:** the 1.5 Ω on J1, the main track on, the display on. From the Program page, read CV 1,
         2, 3, 4 and 8. Then the same from JMRI's programmer. Every read answers, with the values B5 had:
         CV 1 100, CV 2 3, CV 3 5 (written in B5), CV 4 3, CV 8 151. Meanwhile, no touches by themselves
         and no redraw errors (check 5's other half).
      2. **No load:** the same reads, and a write of a value a CV already has (CV 3 = 5). Not CV 8.
      3. **No false ACKs:** the locomotive off J2, the main track at 8 A. A read: "no locomotive
         detected", not a value.
      4. The main track off, the load off. Check 5 passes when 1-3 do.

      **2026-11-24, loading it** (the user, from the IDE): **the station booted with the main track on.**
      - The console: "StatusDisplay: initialized", then at once "Touchscreen: requesting main track power
        ON" and "Main track power ON (applied)". That is before the watchdog was armed, before WiFi and
        before LCC's login, whose Emergency Off then went out with the track already on. Nobody touched the
        panel. It still has its protective film, which the user suspects.
      - Not the ACK change: no macro from `BoardSettings.h` matches a name in the DCC library, and power
        is asked for only by the three sources that name themselves on the console.
      - What let it through: the shell's first `_poll_touch()` runs in the first `StatusDisplay_run()`,
        before the first page is even drawn. A sample there, whether stale from the controller's reset
        (gp14 resets the touch and the display together), the film, or a hand on the glass, counts as a
        touch-down, and the Status page's power button takes it. So a touch already present when the
        display starts is acted on. This is the "no touches by themselves" half of check 5, failing at
        boot, not under load.

      **2026-11-24** (the user): **5e passes, every step, and so does check 5.** At 8 A with the display on,
      every read from the Program page and from JMRI answered, and no touch came by itself meanwhile. The
      reads and the write at no load worked. With the locomotive off J2, a read reported no locomotive,
      not a value.
- [x] **5f. A touch already present at boot** (the finding above).

      **2026-11-24** (the user): most likely a scope lead on the glass. Tapping the screen with one of the
      leads switched the power on, a real touch, as a finger's would be. The guard is wanted anyway.

      **The guard** (2026-11-24, `src/StatusDisplay.cpp`, `_poll_touch()`): the panel's samples count only
      once a poll has seen the glass clear since the display started. So a finger, a lead or a stale first
      sample that is there at start-up must lift before anything acts. A browser's finger is not held back.
      A lead dropped on the glass while the station runs is still a touch: no firmware can tell it from a
      finger.

      Load the new build by USB, then:
      1. A finger (or the lead) on the Status page's power button, and console `reboot`, keeping it there
         through the boot: the console shows no "Touchscreen: requesting main track power ON", and the
         track stays off.
      2. Lift it, then tap the power button: the track comes on at once. Tap again: off.
      3. A plain `reboot` with nothing on the glass: the track off, and the first tap works.

      **2026-11-24** (the user): **5f passes**, all three steps. **C3 passes.**

### C4. WiFi

**Set up**
1. The console: `wifi ssid <name>`, `wifi pass <password>`, `wifi on` (or the Settings page's [Network
   Credentials]).

**Checks**
- [x] **1. Joins.** `wifi`: connected, an address. `net`: the link and lwIP's use.
      **2026-11-24**: passes on the boot log the user sent for C3-5e: "WiFi: connected, the LCC hub is at
      <address>:12021", JMRI's web server found by mDNS, and the roster and turnouts read over it. Checks 2-4
      ran over the same link.
- [x] **2. The antenna near the power stage.** From the PC, `ping -t <the station's address>`: no lost
      replies and times alike with the track off, and with the main track at 8 A (B8's load).
      **2026-11-24** (the user): passes. Track off: 284 sent, none lost, 3-102 ms, average 7 ms. Main track at
      8 A: 293 sent, none lost, 2-33 ms, average 7 ms. The 8 A changes nothing.
- [x] **3. The web page**: a setting saved; then a firmware update from the page while DCC runs. After its
      reboot the banner's CRC is the new image's. An image for it: `build/fw_test/int_v1_c4_upload.bin`
      (not in git). It is the same source as the IDE's load for C3-5f, compiled separately by
      arduino-cli, so its build time, and so its CRC, differ from the running image's.
      **2026-11-24** (the user): passes.
- [x] **4. JMRI's data**: the Status page's [Roster] reads the roster; the Turnouts page lists JMRI's LCC
      turnouts and throws one.
      **2026-11-24** (the user): passes. The boot log had 42 locomotives and 64 LCC turnouts read. **C4
      passes.**

### C5. Layout run

On the layout, with its own supply and JMRI:
- [x] Two locomotives from JMRI throttles at once, each with lights and functions.
- [x] `presence`: both listed. A POM read of CV 1 from JMRI's ops-mode programmer, each.
- [x] A quarter on the rails at the far end of the longest run: trips, and one press of the power button
      turns it on again.
- [x] The programming track from JMRI: a read and a write.

**2026-11-24** (the user): **C5 passes**, and with it the bring-up. The two locomotives ran fine.
- `presence`: 4501 (long) and 143 (long) both PRESENT. 4501 heard 1949 times, 121 of them after a packet
  for another address; 143 heard 27 times, none after another's. 12 events sent, none lost.
- **B9's loaded edge:** no decoder minded, on the layout's own supply. The ring was measured at 24 V;
  this ran at the layout's voltage, and nothing on the layout runs at 24 V.

Open, optional, from earlier parts: A3's hot plug of the layout's supply, A5's back-feed check, B2 5b,
and B6 checks 3-4.

### C6. Firmware upgrade: writes placed by their address (2026-11-26)

The upgrade's write path changed on 2026-11-26 (commit 15e31d1; `work_plan.md` Phase 9, "Writes placed by their
address"). Until then the station appended each write in the order it came. A write JMRI sent twice, or a
datagram short a CAN frame, shifted the rest of the image. The Booster found this on the layout (its
`int_v1_bringup.md`, C5d, image H). Now:
- each write goes in at its address;
- a resend of bytes already taken is answered OK and skipped;
- a hole or an overlap refuses the image;
- a `.uf2` or an `.elf` is refused;
- every ending prints the bytes received in order, their CRC-32 and the resends skipped.

This step checks that both paths, JMRI's and the web page's, still work, and that both refusals happen. JMRI
sends a write again only when its reply comes late or is lost, so neither a resend nor a hole can be made on
demand here. Steps 2 and 6 report the resend count. A misplaced write, should one come, refuses the image and
the console gives its address.

**The images**, in `build/fw_test/addr_2026-11-26/` (not in git). Two arduino-cli builds of commit 15e31d1, so
the upgrade is seen to change the image: their `built=` times and CRCs differ.
- **A**, to load by USB first: `A_int_v1.uf2`. Its `.bin` is `A_int_v1.bin`: 764812 bytes, CRC-32 `f6d82744`,
  built 10:35:25.
- **B**, to send through JMRI: `B_int_v1.bin`: 764812 bytes, CRC-32 `6da79e87`, built 12:03:14.
- **B's `.uf2`**, for the refusal in step 3: `B_int_v1.uf2`, 1530368 bytes. Twice the `.bin`, so twice as
  long to send. Its identity is split across two UF2 blocks (the Booster's H `.uf2` held its identity whole, by
  chance). So before 15e31d1 it was refused only as "missing its firmware identity". The format check comes
  first, so the `.uf2` line in step 3 shows the new check.
- **`B_elf_head.bin`**, for the refusal in step 4: B's `.bin` with its first four bytes set to 0x7F "ELF", as an
  `.elf` starts. Its identity is whole, so the page lets it through and only the station's check refuses it.
  The real `.elf` is 13.8 MB, more than LittleFS holds.

**Set up**
1. J6 at 12 V, the LCC cable to another node as in C2, USB to the PC for the console.
2. JMRI connected by WiFi, as in C2. The web page open on the PC.
3. The main track on, no load, so each upgrade's hold is seen to switch it off and back on.

**Steps**
1. [x] **Image A by USB**, as in B0: hold BOOTSEL, short J324's pads for a moment, release BOOTSEL, copy
   `A_int_v1.uf2` onto the drive. By USB this once: the firmware running now still appends writes as they come.
   - **Expected** at boot:
     - "Firmware: LCCFW1|Gamble|LCC Command Station|board=cs-int-v1|...|built=Nov 26 2026 10:35:25";
     - "image 764812 bytes, CRC-32 f6d82744";
     - "Firmware upgrade through LCC: offered (... KB free in LittleFS; this image is 746 KB)".
   - The serial port drops at each reboot. If the monitor misses the banner, `http://<the station's
     address>/info` has the same: `"crc":"f6d82744"`.
   - **Note** the KB free. "NOT offered" instead: stop and report the line.
   - **2026-11-26** (the user): passes. Every boot in the log: "offered (2030 KB free in LittleFS; this image
     is 746 KB)".
2. [x] **B through JMRI.** OpenLCB menu > Download Firmware, this node (05.01.01.01.94.FC), `B_int_v1.bin`,
   Download.
   - **Expected** on the console:
     - "Firmware upgrade from JMRI: started -- requesting main track power OFF", and the track goes off;
     - at the end, "Firmware upgrade: image received -- staging for reboot";
     - "  received 764812 bytes in order, CRC-32 6da79e87; writes sent again and skipped: k";
     - B's identity, then "Firmware upgrade: rebooting in 2 seconds...";
     - after the reboot, the banner with **CRC-32 6da79e87** and built 12:03:14.
   - The byte count and the CRC are the file's exactly. k is the number of writes JMRI sent twice: 0 on a quiet
     link. Any k is fine as long as the bytes and the CRC match.
   - JMRI says the download finished. Note how long it took.
   - **After it:** the node ID, a CDI setting and the WiFi network are as before.
   - **2026-11-26** (the user): passes. "received 764812 bytes in order, CRC-32 6da79e87; writes sent again and
     skipped: 0", B's identity, the reboot, and the banner with 6da79e87, built 12:03:14. The node ID, the
     settings and the network after it are as before. There was no "Main track power OFF" line: the track was
     off already. JMRI's time was not given.
3. [x] **The `.uf2` refusal: `B_int_v1.uf2` through JMRI.** The track on again first.
   - **Expected:**
     - "started -- requesting main track power OFF";
     - at the end, "Firmware upgrade: NOT applied -- the file is a .uf2 file (for the Pico's USB drive): send the
       .bin";
     - "  received 1530368 bytes in order, CRC-32 6b0db57f; writes sent again and skipped: k";
     - "Firmware upgrade: restoring main track power, not rebooting", and the track comes back on.
   - No reboot: `/info`'s `crc` is still 6da79e87.
   - Note what JMRI's window says at the end.
   - "the image did not arrive whole" instead, with no misplaced write: LittleFS filled up. Report it with step
     1's KB free.
   - **2026-11-26** (the user): passes. Its lines are not in the log the user sent.
4. [x] **The `.elf` refusal, from the web page.** In its Firmware update section, drop `B_elf_head.bin`.
   - The page shows the file's identity and "This file is for this station.": it checks only the identity.
   - [Upload and restart], and confirm. **Expected:**
     - the page: "Not updated: refused: the file is an .elf file (the debugger's): send the .bin";
     - the console: "Firmware upgrade from the web page: started -- requesting main track power OFF", then "Web:
       firmware upload from <the PC's address>";
     - "Firmware upgrade: NOT applied -- the file is an .elf file (the debugger's): send the .bin";
     - "  received 764812 bytes in order, CRC-32 d4490191; writes sent again and skipped: 0";
     - "Firmware upgrade: restoring main track power, not rebooting", and the track comes back on.
   - **2026-11-26** (the user): passes, with these lines exactly. The first two came in the order above; this
     step had them the other way round until the bench.
5. [x] **The web page's own upload, which now passes its offsets.** Drop `A_int_v1.bin`. The page says the file
   looks OLDER (A was built before B), and asks twice.
   1. Start it, and press [Cancel] about halfway. **Expected:**
      - the console: "Web: firmware upload cancelled (from <the PC's address>)", then "Firmware upgrade from the
        web page: abandoned -- restoring main track power";
      - "  received n bytes in order, CRC-32 ...; writes sent again and skipped: 0", n a multiple of 4096;
      - the track comes back on.
   2. Upload it again, to the end. **Expected:**
      - "Firmware upgrade: image received -- staging for reboot";
      - "  received 764812 bytes in order, CRC-32 f6d82744; writes sent again and skipped: 0";
      - the reboot, and the banner with `f6d82744`;
      - the page loads itself again: "Done: the station now runs ...; checksum f6d82744."
   - **2026-11-26** (the user): passes.
     - 5.1's lines are not in the log the user sent.
     - 5.2: "received 764812 bytes in order, CRC-32 f6d82744; writes sent again and skipped: 0", A's identity,
       then the reboot. The web path prints "Rebooting...", not JMRI's "rebooting in 2 seconds...".
     - After the reboot: the banner with f6d82744, built 10:35:25.
6. [x] **On the layout: B through JMRI again, a busy bus.** As step 2, with the layout running: locomotives
   moving, the Booster on the bus. **Expected** as in step 2. k above 0 means JMRI sent writes again and the
   station skipped them. Refused: report the lines, the misplaced write's or the bytes received.
   - **2026-11-26** (the user): passes.
     - Before it: the track on, the Booster on, and 143 (long) present.
     - The upgrade's hold switched off the track and the Booster.
     - A Clear Emergency Off came during the upgrade. The station sent Emergency Off again ("held off for a
       firmware upgrade"), and the track stayed off: the hold held, unasked.
     - Then "received 764812 bytes in order, CRC-32 6da79e87; writes sent again and skipped: 0", the reboot,
       and the banner with 6da79e87. The layout starts off after it, as at every boot.
7. [x] **Report** the console's lines from each step, JMRI's time for step 2, and k from steps 2 and 6.

**2026-11-26** (the user): **C6 passes.** Both paths work: JMRI's places its writes by address, and the web page's
passes its offsets. Both refusals happen, the `.uf2` and the `.elf`. k was 0 both times, on the bench and on the
layout. So neither a resend nor a misplaced write came, and those two paths are checked only by reading the code.

### C7. Layout Power (written 2026-11-28; passed 2026-11-28)

The Status page's first row has had two power buttons since 2026-11-25 (`work_plan.md`, "Layout Power on the
Status page"):
- **[Track Power]**, left: this district alone. It sends nothing on LCC (`CallbacksPower_district_toggle()`).
- **[Layout Power]**, right: JMRI's power button exactly. It sends Emergency Off or Clear Emergency Off, and shows
  the layout's state as JMRI sees it (`CallbacksPower_layout_toggle()`, `CallbacksPower_layout_is_on()`).

The Throttle page's power circle, in its top right corner, is the layout's, as [Layout Power] is. Each button
shows ON in green or OFF in red. While a button is off, the line under it says why:

| [Track Power], off | [Layout Power], off |
|---|---|
| "the layout's Emergency Off" | "off since start-up" |
| "switched off for this district only" | "switched off here" (this station's button or circle) |
| "short circuit" | "Emergency Off from LCC" (JMRI, a booster, any node) |
| "watchdog reset" | "short circuit here" |
| "firmware upgrade" | "watchdog reset here" |
| | "firmware upgrade" |
| | "rebooting" (for the quarter second before a planned reboot) |

**Passed 2026-11-28** (the user), every step as expected but one: in step 3.3, 143 resumed at its old speed
when the layout came back on, with Behavior After Power Returns at its default, "stay stopped". Since the
2026-09-25 re-vendor (`c4af137`), the library itself re-sends a train's Set Speed once the last emergency
clears (TrainControlS 6.2), and the station's "stay stopped" did nothing to stop it. So the setting had not
worked since then. Fixed 2026-11-28 in `CallbacksTrain_on_emergency_exited()` (`callbacks_train.cpp`): with
"stay stopped" it makes the train's Set Speed 0 before the library re-sends it. Step 3.5 re-checked it the
same day and passed. Step 7 also passed `work_plan.md` Phase 16's box "The same short with Trip Scope set to the
whole layout".

**Set up**, as the Booster's C6 (its `int_v1_bringup.md`):
1. The block split in two, both rails gapped: this station's J1 on one half, the Booster's J1 on the other,
   Booster Common between the two J1 pin 3s, each board on its own supply at the layout's voltage.
2. One LCC cable from a station jack to the Booster's J302. JMRI connected through the station's WiFi hub. USB
   to the PC for both consoles.
3. The settings at their defaults:
   - the station's Trip Scope "Switch off this district only", and Action After a Trip "Stay off";
   - the Booster's Follow Layout Emergency Off "Yes", and its On a Trip "This district only".
4. A locomotive (143) in this station's district, on a JMRI throttle. JMRI's power indicator in view, the
   station's Status page on its display.
5. A quarter for the shorts, as in C5.

**Steps**
1. [x] **Login.** On the station's console, `reboot`. **Expected** once it is back:
   - the console: "LCC: Emergency Off sent (the layout starts off; JMRI's power button or the display's
     [Layout Power] turns it on)";
   - both buttons red: [Layout Power] "off since start-up", [Track Power] "the layout's Emergency Off";
   - JMRI's indicator OFF within a few seconds of JMRI's link coming back. The console says "LCC: the layout's
     power said to the hub's new client: off";
   - the Booster off: its `k` says off, reason 4 (the layout's Emergency Off).
2. [x] **JMRI's button moves [Layout Power].**
   1. JMRI's power ON. **Expected:** "LCC Clear Emergency Off received -> requesting main track power ON", then
      "Main track power ON (applied)". Both buttons green within a second, and the Booster on.
   2. JMRI's power OFF. **Expected:** both red, [Layout Power] "Emergency Off from LCC", [Track Power] "the
      layout's Emergency Off". The Booster off.
3. [x] **[Layout Power] moves JMRI's button.**
   1. Tap [Layout Power]. **Expected:** "Touchscreen: [Layout Power] -> Clear Emergency Off (the whole layout ON)".
      JMRI's indicator ON, both buttons green, the Booster on.
   2. Run 143 from its JMRI throttle. Tap [Layout Power]. **Expected:** "Touchscreen: [Layout Power] -> Emergency
      Off (the whole layout OFF)". JMRI's indicator OFF, both buttons red, [Layout Power] "switched off here",
      the Booster off, 143 stopped.
   3. Tap [Layout Power] again. **Expected:** all back on, and 143 stays stopped until its throttle sends a new
      speed (Behavior After Power Returns at its default). **2026-11-28: 143 resumed at its old speed.** Fixed
      the same day (the result above), and 3.5 passed.
   4. **JMRI restarted with the layout on.** Quit JMRI and start it again. **Expected:** its indicator comes up
      ON. About 3 s after it joins the hub, the console says "LCC: the layout's power said to the hub's new
      client: on".
   5. [x] **Re-check of 3.3, on the firmware fixed 2026-11-28.** Passed 2026-11-28. The layout on, 143 running from its JMRI
      throttle.
      1. Tap [Layout Power] off, then on. **Expected:** "Train 143: emergency cleared, stays stopped until its
         throttle sends a new speed", and 143 stays stopped. JMRI's slider may still show the old speed, since
         JMRI is not told. Moving it starts 143.
      2. Set Behavior After Power Returns to "Resume at the speed the throttle last set" and write it. Repeat.
         **Expected:** "Train 143: emergency cleared, resuming at Set Speed", and 143 carries on at its speed.
      3. Again, but move the slider while the layout is off. **Expected:** "Train 143: Set Speed held, global
         Emergency Off active" while it is off, and 143 takes the new speed when the layout comes back on.
      4. Set Behavior After Power Returns back to "Stay stopped until the throttle sends a new speed" and write
         it.
4. [x] **[Track Power] sends nothing.** The layout on. Optionally, JMRI's LCC traffic monitor open.
   1. Tap [Track Power]. **Expected:** "This district: requesting main track power OFF (nothing sent on LCC)",
      then "Main track power OFF (applied)". [Track Power] red, "switched off for this district only".
      [Layout Power] stays green, JMRI's indicator stays ON, and the Booster stays on. The monitor shows no
      event 01.00.00.00.00.00.FF.FF or .FF.FE from the station.
   2. Tap [Track Power]. **Expected:** "This district: requesting main track power ON (nothing sent on LCC)",
      then green again.
   3. JMRI's power OFF, then tap [Track Power]. **Expected:** this track alone on: [Track Power] green,
      [Layout Power] red, JMRI's indicator OFF, the Booster off.
   4. JMRI's power ON: everything on.
5. [x] **The Throttle page's circle.** Open the Throttle page.
   1. The layout on: the circle green. Tap [Track Power] on the Status page, then back to the Throttle page: the
      circle **stays green**, though this track is off. [Track Power] on again.
   2. Tap the circle. **Expected:** as step 3.2: "Touchscreen: [Layout Power] -> Emergency Off (the whole layout
      OFF)", the circle red, JMRI's indicator OFF, the Booster off. On the Status page, [Layout Power] "switched
      off here".
   3. Tap the circle again: everything on, and the circle green.
6. [x] **A trip here, Trip Scope this district only.** The layout on.
   1. The quarter across this station's district's rails for a second. **Expected:** "Main track power OFF (short
      circuit; this district only, nothing sent on LCC)". [Track Power] red, "short circuit". [Layout Power] and
      JMRI's indicator stay ON, and the Booster runs on. (Leave [Layout Power] alone here: it is green, so a tap
      would switch the layout off.)
   2. The quarter off. Tap [Track Power]. **Expected:** "Short circuit hold lifted: power was asked for again",
      then "Main track power ON (applied)". [Track Power] green.
7. [x] **A trip here, Trip Scope the whole layout.** Set the station's Trip Scope to "Switch off the whole layout
   (send Emergency Off)" (the web page or JMRI) and write it. The layout on.
   1. The quarter for a second. **Expected:** "Main track power OFF (short circuit; the whole layout: Emergency
      Off)", then "LCC: Emergency Off sent (main track cut by a short circuit)". Both buttons red, [Layout Power]
      "short circuit here", [Track Power] "short circuit". JMRI's indicator OFF, and the Booster off (`k`: reason 4).
   2. The quarter off. One tap of [Layout Power]. **Expected:** "Touchscreen: [Layout Power] -> Clear Emergency
      Off (the whole layout ON)", "Short circuit hold lifted: power was asked for again", then "Main track power ON
      (applied)". Everything on, and JMRI's indicator ON.
   3. **With Retry.** Set Action After a Trip to "Retry automatically" (Retry Delay 5 s, Retry Count 3, the
      defaults) and write it. The quarter for a second, then off. **Expected:** the trip as in 7.1. About 5 s
      later "Main track power ON (retry after a short circuit)", then "LCC: Clear Emergency Off sent (power
      restored by a retry after a short circuit)". [Layout Power] turns green by itself, JMRI's indicator ON, and
      the Booster on.
   4. Set both back: Action After a Trip "Stay off", Trip Scope "Switch off this district only". Write them.
8. [x] **The Booster's own trip, On a Trip the whole layout.** Set the Booster's On a Trip to "The whole layout
   (sends Emergency Off)" and write it. The layout on.
   1. The quarter across the Booster's district for a second. **Expected** on the station: "LCC Emergency Off
      received -> requesting main track power OFF". [Layout Power] red, "Emergency Off from LCC". [Track Power]
      red, "the layout's Emergency Off". JMRI's indicator OFF. On the Boosters page, the Booster's row shows its
      trip.
   2. The quarter off. One tap of [Layout Power]. **Expected:** everything on, and the Booster's trip cleared (a
      Clear Emergency Off clears it, with Follow = Yes).
   3. Set the Booster's On a Trip back to "This district only" and write it.
9. [x] **The Booster's boot asks the layout's state.** The layout on. Switch the Booster's supply off for 5 s, then
   on. **Expected:** after its login it comes on by itself, since the station answers with the layout's state
   (its `k`: "the layout's power at boot: the layout was on: switched on").
   [Track Power] and [Layout Power] do not change. Then switch the layout off with [Layout Power] and repeat:
   the Booster stays off after its boot. [Layout Power] on again.
10. [x] **Watchdog reset.** The layout on. On the station's console, `wdt hang1`. **Expected:**
    - the station resets within about 3 s. Once it is back: "LCC: Emergency Off sent (main track held off after
      a watchdog reset)";
    - [Layout Power] red, "watchdog reset here". [Track Power] red, "watchdog reset";
    - JMRI's indicator OFF once its link is back, and the Booster off;
    - one tap of [Layout Power]: "Watchdog hold lifted: power was asked for again", then "Main track power ON
      (applied)". Everything on, and JMRI's indicator ON.
11. [x] **A browser's Screen tab.** On the station's console, `web screen touch`. In Firefox, open
    `http://<the station's address>/#screen`.
    1. Both buttons are drawn where the panel has them, with the same colors and lines.
    2. Tap [Layout Power] in the browser: the layout off, and JMRI's indicator OFF. Tap it again: on.
    3. Tap [Track Power] in the browser: this track alone off, and JMRI's indicator stays ON. Tap it again: on.
    4. `web screen view` (the default) afterwards.
12. [x] **Optional, at the next firmware upgrade through JMRI.** During the transfer:
    - [Layout Power] red, "firmware upgrade", and [Track Power] red, "firmware upgrade";
    - a tap of [Layout Power]: "Touchscreen: main track held off for a firmware upgrade -- [Layout Power]
      ignored", and nothing is sent;
    - a tap of [Track Power]: "This district: main track held off for a firmware upgrade -- On ignored".
13. [x] **Report** each step's console lines, and anything the buttons, the circle, JMRI's indicator or the Booster
    did that the step did not expect.

## Known before the bench

1. **USB alone powers only the Pico** (above).
2. **GP15 and D301** may read low with the pull-up on (B1). The other LED, blue on GP14, has a knee near 2.6 V.
   The Booster measured both pins at 1.91 V (2026-11-17): under the RP2350's 2.0 V for a sure high, though they
   read high there. Its D312 may not be blue.
3. **The hardware version** was "3.0" until B0 decided it: "int_v1" (2026-11-22).
4. **Alt v2's own open items that land here:** ±8.5 V and U1's chopping (C1), SP on this layout (B7), and
   checking D5/D6's copper against the settled figure (B8). The copper is the same as alt v2's, and this
   board ran hotter anyway (B8, 2026-11-23).
5. **There is no J307 on this board.** Neither the schematic nor the PCB has one (checked 2026-11-14). The
   order list counted one for the CS, but J307 is the Booster's only.
6. **Core 6.4.0, reviewed 2026-11-21** (`work_plan.md` Phase 14, "Core 6.4.0 checked"). The reaches under the
   core's WiFi classes hold (`callbacks_hub.cpp`, `src/net_diag.*`, `src/net_listen.*`): the network library,
   `WiFiClient`, `WiFiServer` and `CYW43shim` are unchanged. Five configurations build, int_v1 among them. Nothing
   on the DCC interrupt path calls into flash. WiFi has run on 6.4.0 since B1: the access point, the web page
   and its Screen tab (B2). C4 joins a network.
