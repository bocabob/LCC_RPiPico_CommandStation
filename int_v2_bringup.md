# int_v2 bring-up (RPiPico_CS_int_v2)

The integrated command station's second spin. KiCad project `RPiPico_CS_int_v2`, in the repository
`LCC_RPiPico_CommandStation_Board`: its README describes the board, and its CHANGELOG has every change since
int_v1 and why. **Built by JLCPCB, arrived 2026-12-16**. The user has fitted the hand-mounted parts and the
jumpers. Drafted 2026-12-16 from the netlist as committed (dfc23f1, the JLCPCB files of 2026-12-04).

This list follows `int_v1_bringup.md`'s order, and every step is written out here in full: nothing in it
needs int_v1's list. Where int_v1 measured something, its figure is given for comparison, as "(int_v1: …)".
What this board is the first to test:
- **the RailCom detector read at ground level** (U601, IC601, R601-R608), and RC_DIR on gp15. Nothing like
  it has been built before: int_v1's B6 step 4, which would have checked the idea, was optional and not
  run;
- **F1/F2**, the repeater's PTCs (C1);
- **the new layout**: four layers, the Pico on headers on the back, and D5/D6's copper (KOUT's about
  twice int_v1's, KIN's about half, B8);
- **the parts JLC placed**: Y301 (a 3225 crystal with 18 pF), C210 (a SamYoung electrolytic in place of
  the KEMET polymer), the 0805 capacitors on VM and on the regulators (C414-C417), FB401 in 0805, J311
  (XFCN), SW301-SW303 (XKB) and Q401 (AO3400A);
- **the fan header** J402;
- **the EEPROM on +3V3** with no J316, and **gp15 without its LED**, with R608 10k.

The order:
- **Part A**, no firmware, the Pico held in reset;
- **Part B**, the firmware;
- **Part C**, what only the integrated board can check.

Each step says what to expect and when to stop.

## Before anything

- **KIN, KOUT and MAIN_OUT1 are bridge outputs, not grounds.** They swing between 0 V and VM at every DCC
  edge. With USB to the PC, GND is earthed, and so is a mains scope's clip.
  - v2 has no floating ground: the detector runs on GND and +3V3, so U601, IC601 and R601-R608 can be
    probed against GND like any logic part.
  - KIN is D6's large pad (its cathode), D5's anode pads, and R4's lead that is not on J1 pin 2. KOUT is
    J1 pin 2, D5's large pad, and R4's other lead. MAIN_OUT1 is TP201 and J1 pin 1.
  - **Scope clips go on GND only:** TP206, J1 pin 3 or J6 pin 2. On the others, tips only.
  - **ALT_L and ALT_H are bridge outputs too** (U1): RJ45 pins 4 and 5, R11's pads, D3, D4, and F1's and
    F2's pads.
- **U201 was lost once to a probe** (alt v2, B7). Hold the board down as well as the probe, tie the J6
  and J1 leads to the bench, and lift the probe and turn the track off before changing anything.
- **A current-limited bench supply** for every first power-up. VM stays at 24 V or less: C1 and C2 are
  35 V parts.
- **USB alone runs only the Pico.** Its pin 36 (3V3) is not connected: +3V3 comes from IC301, so without
  J6 and J327 there is no CAN, EEPROM or display. Power J6 first.
- Nothing on J1, J2, the RJ45 jacks, J311 or J402 until a step says so. The J303, J327 and J401 shunts off.
- **Four test points are gone** (removed when the board was redrawn). Where to probe instead:

  | Signal | int_v1 | int_v2 |
  |---|---|---|
  | KIN | TP202 | D6's large pad, or R4's lead that is not on J1 pin 2 |
  | MAIN_CS (U201's SO, through R209) | TP203 | GP26: Pico pin 31, or R209's pad on C211's side |
  | SNSOUT / nFAULT | TP204 | GP5: Pico pin 7, or D201's cathode |
  | RC_DIR | (TP601, planned) | GP15: Pico pin 20 |
  | RX, the detector into the UART | GP27, Pico pin 32 | GP27, Pico pin 32 (IC601 pin 4) |
  | RC_DATA, before the OR gate | none | R607's pad on U601's side (IC601 pin 1) |

  The Pico sits on the back. Its pins come through to the front, each labelled on the silkscreen, so
  probe them there. TP201 (MAIN_OUT1), TP205 (VREF) and TP206 (GND) remain.
- **Scope captures** (the Hantek 6022BE on OpenHantek6022). Each capture is one Single acquisition of
  **20,000 samples per channel, and the CSV holds all of them**, both channels. OpenHantek6022 chooses the
  sample rate so that **the screen shows 10,000 of them**, so **the CSV covers twice what the screen shows**:
  the 10 divisions on screen, and as much again that it searched to find the trigger (its user manual:
  "The effective sample size used for display, calculations and export is always 20 kS"). At 1 ms/div the
  screen shows 10 ms and the CSV holds 20 ms, as `CS2-B2-2.csv` did.

  | Time/div | The screen shows | The CSV holds | One sample every | Here for |
  |---|---|---|---|---|
  | **5 µs/div**, or any faster setting | 50 µs | 1.33 ms (1.67 ms) | 67 ns (83 ns) | edges, exact half-bits, SP |
  | **200 µs/div** | 2 ms | 4 ms | 0.2 µs | a RailCom reply, its bits resolved |
  | **1 ms/div** | 10 ms | 20 ms | 1 µs | the timing and two or three cutouts |
  | **5 ms/div** | 50 ms | 100 ms | 5 µs | RX over about 14 cutouts |
  | **10 ms/div** | 100 ms | 200 ms | 10 µs | the repeater's long record, about 28 cutouts |
  | **500 ms/div** | 5 s | 10 s | 0.5 ms | a held short and the PTCs' trip |

  - At 50 µs/div and faster the screen would need more than the scope's top rate with two channels
    (15 MS/s), so the rate stops there and the CSV stops shrinking at 1.33 ms: 200 ns/div and 5 µs/div give
    the same file, with rising and falling edges in it. B2's edge captures of 2026-12-18 came at 12 MS/s
    instead (1.67 ms at 83 ns): either serves.
  - The top right of the trace window shows the sample rate in use. If it differs from the table, the
    Samplerate in the Horizontal dock was set by hand; I read the real spacing from the file either way.
  - Below 10 MS/s the scope samples faster and averages (the manual's oversampling), so an edge shows as one
    sample part way between the rails. That still places it to well under a sample.
  - The CSV's second time value is one sample's spacing: 6.7E-08 is 67 ns, 2E-07 is 0.2 µs, 1E-06 is 1 µs.
  - Trigger mode **Single**: the scope takes one record when the trigger comes, then stops for the export.
    Each step names the source, the slope and the level.
  - Probes and the channel setting both at ×10. **5 V/div** for the track at 12 V (±25 V, steps of 0.2 V);
    **2 V/div** for 3.3 V logic (clips at ±10 V); **10 V/div** at 24 V (5 V/div clips at about 24.3 V).
  - Name the files after the step, `CS2-B2-2.csv` and so on (int_v1's were `CS-…`), in `Documents\Sandboxing`
    as before.
- If an item fails, stop there and report it: each step assumes the ones before it passed.

## Part A: no firmware

### A1. Look (unpowered): passed 2026-12-17

JLC placed most parts. What they could get wrong, and what was fitted by hand:

- [x] **The electrolytics' polarity.** JLC's placement preview could have turned them by 180° (the board
      README's "Ordering from JLCPCB"). Each + must sit at the outline's chamfered end:
  - C1, C2 and C210: + on the VM pad, on the right;
  - C302: + on D309's pad, on the left.

  A reversed one on VM fails at the first power-up, so if one is wrong, change it before A3.
- [x] **J311**, the display connector (XFCN F1001-B-40-25T-R): square on its pads, every pin wetted, no
      bridges. The plugin placed it 0.2 mm from JLC's origin. The actuator slides.
- [x] **Under a magnifier:** U201 (VQFN-24) and U1, U105 (0.65 mm pitch), IC302, and the SOT-23-5/6 parts
      (IC601, U120): no bridges, each lead on its pad. Y301, the 3225 crystal, flat on its four pads. FB401
      soldered at both ends: on int_v1 it was open, and A1's look passed it (A3 found it).
- [x] **Orientation:** D1 (cathode on VM); D5 and D6 (the large pad is the cathode: D5's on KOUT, D6's on
      KIN); D309 and D401 (band toward C302, and toward INJ_OUT); D402 (cathode on FAN+, J402 pin 1);
      D601-D603, D202 and the LEDs; Q1 (tab = drain = VTRACK); U1, U105, U201, U601, IC301-IC303, IC305,
      IC601 and U120, pin 1.
- [x] **The parts fitted by hand:**
  - J6 (the supply: pin 1 VTRACK +, pin 2 GND), J303, J312, J401, J402 (pin 1 +);
  - R4, 1.8 Ω through-hole, lying flat at 7 mm;
  - the Pico 2 W on its headers on the back, pin 1 where the silkscreen says;
  - J327 (MasterPower) and, optional but useful for A4's short and B0's reset, J324.
- [x] **Not fitted:** R210/C212, R211/C213 (the snubbers) and C214. **Fitted:** R204 33k, R212 and R213
      10 Ω, R7 and R8 2.2 Ω (2512), F1 and F2 (1812, next to R7/R8), R11 10k, R608 10k.
- [x] **Not on this board, by design:** D301/R318 and D312/R319 (the Gold and Blue button LEDs, removed for
      RC_DIR), TP202-TP204 and TP601, and J316: the EEPROM is on +3V3 now, so there is nothing to bridge.
- [x] **Solder jumpers**, as drawn:
  - bridged in copper: JP101 (1-2), JP301, JP302, JP303, JP304, JP305 (Gold to gp15), JP310 (Blue to gp14);
  - open: JP2 (Q1 in circuit), JP306-JP309 (IC305's address and write protect);
  - **JP334 open, and JP335 open.** On this board they would put the backlight or the touch interrupt on
    gp15, with RC_DIR.
- [x] Shunts: J327, J303 and J401 off.

### A2. Meter (unpowered): passed 2026-12-17

| Between | Expect | Otherwise |
|---|---|---|
| J6.1 – J6.2 | climbs (bulk capacitors charging) | a short on VTRACK/VM |
| +5V (J312 pin 1) – TP206 | kilohms or more | under 100 Ω: a short on 5 V |
| +3V3 (J312 pin 3) – TP206 | kilohms or more | under 100 Ω: a short on 3.3 V |
| INJ_OUT (J303 pin 1) – TP206 | about 110 kΩ (R403, R404), climbing | a short on the injection side |
| J402 pin 1 (FAN+) – TP206 | as +5V (through FB402) | |
| Diode test, red on TP206, black on TP201 | about 0.5 V: Q202's body diode | 0 V: Q202 shorted, or a bridge |
| Red on TP201, black on VM (C210 +) | about 0.5 V: Q201 | |
| Red on TP206, black on KIN (D6's large pad) | about 0.5 V: Q204 | |
| Red on KIN, black on VM | about 0.5 V: Q203 | |
| Each of those four reversed | 2.3-2.8 V on alt v2: not open, since the other FET's body diode conducts | under about 0.3 V: a leaky or shorted FET |
| KIN (D6's large pad) – J1.2 | about 1.8 Ω (R4) | |
| R3, R6, R15 pad 1 – TP206 | 8-10 kΩ (R15 reads about 9.1 kΩ: R406 and R407, the fan's gate, are across it) | |
| R16, R17, R18 pad 1 – TP206 | 8-10 kΩ | |
| JP101's middle pad – TP206 | 0 Ω | PMODE not low |
| RJ45 pin 4 – pin 5 | about 10 kΩ (R11) | |
| R7's pad on F1's side – RJ45 pin 4; R8's pad on F2's side – pin 5 | under about 2 Ω (F1, F2 cold) | open: a PTC not soldered |
| RJ45 pins 3, 6, 7 – TP206 | 0 Ω (JP304, JP301) | |
| RJ45 pin 8 – J303 pin 2, each jack | under an ohm or two (F301, F302) | |

On the supply rows read the meter's first figure, not where it settles (a short reads near
0 Ω at once and stays there). On the low rows short the leads first and take that off.

### A3. VM alone, J327 off: passed 2026-12-17

The logic has no power, so U201 and U105 sleep. U402 runs: it is on VM directly.

- [x] 12.0 V into J6, limit 50 mA. The capacitors take about a quarter of a second, then a few mA. Over
      10 mA: switch off and find it. D2 lit.
- [x] VM at C210 +: 12.0 V, a few millivolts under J6.1. About 0.5 V under means Q1 is off.
- [x] Q1's gate: about 10 V below VM.
- [x] VM_SENSE (C120): under its 1.00 V (int_v1 read 0.57 V: the divider clamped into the unpowered 3.3 V
      rail). int_v2 read 568 mV (2026-12-17).
- [x] J327 pin 1: 11.3-11.7 V. Near 0 V: FB401 or D309 open, or D309 backwards. J327 pin 2 and +5V: 0 V.
- [x] ALT_L and ALT_H (R11's pads): 0 V.
- [x] INJ_OUT (J303 pin 1): at 12 V it follows the supply, about 11.5 V. J303 pin 2: 0 V, D304 off.
- [x] VM 15 V: INJ_OUT 12.0 V (11.8-12.2).
- [x] J401's shunt on 1-2, VM 24 V: INJ_OUT 14.5 V, never over 14.98 V. Shunt off: 12 V at once.
- [x] Optional, 12 V reversed, limit 50 mA: no current (Q1). Passed 2026-12-17.

### A4. The logic on: passed 2026-12-17

The Pico stays in reset: short J324's pads (RUN to GND). VM 12 V, limit 200 mA.

The Pico in reset pulls its pins down, about 50 kΩ near 3 V (measured on int_v1). Some readings below are that
pull-down against a pull-up.

- [x] Shunt on J327. A few tens of mA. Over 200 mA: switch off, then ramp VM up slowly from 0 and see
      which supply the load comes on with (U401 starts near 4.1 V, IC301 near 4.6 V).
- [x] +5V (J312 pin 1): 5.02 V (4.93-5.11).
- [x] +3V3 (J312 pin 3): 3.3 V (3.2-3.4). IC305's pin 8 (the EEPROM's supply, no J316 now): 3.3 V.
- [x] VSYS (Pico pin 39): about 5 V.
- [x] **GP5 (Pico pin 7): about 2.7 V, D201 off.** This differs from int_v1, which read 1.7 V with D201
      glowing faintly: R207 is 10k now (47k on int_v1). Near 0 V with D201 fully lit: U201 reports a
      fault. Stop.
- [x] **The detector with the main track asleep (new).** U201 sleeps, so nothing holds KIN and KOUT near
      ground. The detector's bias resistors (R603, R606: 680k from +3V3) may then lift both comparator
      inputs to about 3.3 V, which is above the LM393B's input range, so its outputs are not defined.
      At boot the station reads the Gold button on gp15 while the track sleeps like this, so read:
  1. KIN (D6's large pad) against TP206: note it. A few volts means it floats on the bias.
  2. **GP15 (Pico pin 20): about 2.7 V** (R608 against the Pico's pull-down): RC_DIR off, as wanted.
  3. **GP27 (Pico pin 32): 3.3 V.** GP21 is low (R6), so IC601 passes RC_DATA: high, as wanted.

  **If GP15 or GP27 is near 0 V, stop and report the three figures.** A low GP15 here means B1's gesture
  would read Gold as held, so **Blue alone at boot would reset the settings**. A low GP27 would put a
  break into the UART in every cutout while the track is off. To see whether a pull-down on KIN cures it,
  hold a 100 kΩ from KIN (D6's large pad) to TP206 and read GP15 and GP27 again: KIN should fall to about
  0.7 V, and both should go high. The firmware could then brake the bridge while it reads the buttons, and
  the next spin could add the resistor.

  **Read 2026-12-17:** KIN 492.8 mV, GP15 2.98 V, GP27 3.283 V. KIN does not float up on the bias, the
  comparator inputs sit well inside the LM393B's range, and both outputs are high. No pull-down needed;
  B1 still repeats the gesture test with the firmware running.
- [x] A fan on J402 (5 V, pin 1 +): it stays still. GP22 is low (R15), and R407 holds Q401 off.
- [x] VM 24 V: the same +5V and +3V3. U401 and IC301 stay cool to a finger.
- [x] VM back to 12 V. Take J327 off and on with VM up: +5V follows.

### A5. Injection, under load: passed 2026-12-17

U402 as on int_v1, now with the 0805 capacitors and C415 on its output. J327 off is fine. The
power resistors are the aluminium-clad 6 Ω ones, used briefly. VM limit 1.5 A.

- [x] VM 15 V, 12 Ω (two 6 Ω in series) from J303 pin 1 to TP206: INJ_OUT holds 12.0 V at 1 A.
- [x] VM 24 V, J401 on 1-2, 18 Ω (three 6 Ω, about 0.8 A): INJ_OUT holds 14.5 V. A few minutes: U402,
      L402 and D401 warm, not hot. Shunt off afterwards.
- [x] Shunt on J303, an RJ45 breakout, 24 Ω (four 6 Ω) from pin 8 to pin 7, one jack, then the other:
      12 V, 0.5 A, D304 lit. Shunt off afterwards.
- [ ] Optional, the back-feed: a second supply, 12 V limit 50 mA, into J303 pin 2 with J303's shunt on and
      VM off: VM stays at 0 V (D401).

### A6. Static drive by hand: passed 2026-12-17

Every driver at DC, current-limited, before the firmware drives them at DCC speed.

Set-up:
- J324 still shorted. Each control line is low through its pull-down; a wire from +3V3 (J312 pin 3)
  takes it high.
- VM 12 V, limit 0.5 A.
- 47 Ω 5 W across J1.1-J1.2, or four strings of four 1/4 W 47 Ω in parallel.

Main track (U201):

| Step | R15 pad 1, nSLEEP | R6 pad 1, EN | R3 pad 1, PH | Expect |
|---|---|---|---|---|
| 1 | low | low | low | TP205 (VREF) 2.40 V. D201 off |
| 2 | high | low | low | After 1 ms, brake: 0 V on J1. DVDD (C206) 3.0-3.5 V; AVDD (C205) 4.4-5.2 V; VCP (C203 at U201 pin 2) 20.5-22.5 V. D201 off. GP26 (Pico pin 31) = VOFF, 0-250 mV (int_v1 44 mV, alt v2's two 49 and 60 mV). A fan on J402 runs (GP22 high) |
| 3 | high | high | low | Reverse: TP201 ≈ 0, KIN ≈ VM. One of D101/D102 lit. 0.25 A. GP26 about 51 mV above step 2. GP27 3.3 V (EN high) |
| 4 | high | high | high | Forward: TP201 ≈ VM, KIN ≈ 0. The other LED. GP27 3.3 V |
| 5 | high | low | either | Brake again: 0 V on J1 |
| 6 | low | either | either | Asleep: J1 floats. D201 off. The fan stops |

- [x] Steps 1-6 as in the table. D201 bright, GP5 near 0 V, at any step means a fault: stop.
- [x] In steps 3 and 4, R11's pads show about ±12 V too, with EN high, whatever nSLEEP does: U1 follows.
      In step 5, both 0 V.
- [x] Programming track (U105), about 94-100 Ω across J2, R18 pad 1 (nSLEEP) and R17 pad 1 (EN) high: J2
      shows ±VM as R16 pad 1 (PH) goes low and high; about 120-128 mA.
- [x] U120, read at Pico pin 34 (GP28):
  - R18 pad 1 low: VM_SENSE, about 0.75 V (1.00 V by the divider, less the Pico's pull-down in reset);
  - R18 pad 1 high, R17 high, the 94-100 Ω on J2 carrying current: SVC_CS, about 0.6-0.7 V at C113 and at
    pin 34 alike (int_v1: 0.635 V).

A6 (above) passed 2026-12-17.

**A6b. The detector, static (new): checks 1-4 passed 2026-12-17.** The bridge brakes, so KIN is held at GND by Q204, and a small current
pushed through R4 should trip one comparator or the other. You need one AA cell, a 150 Ω and a 470 Ω
(1/4 W), and a meter on its 200 mV range.

Set-up: as step 2 above (nSLEEP high, EN low, PH low: the brake), **with the 47 Ω off J1**. The current
then goes only through R4. KIN is at GND, and KOUT is J1 pin 2.

- [x] **1. Idle.** KIN and KOUT both 0 V. GP27 (Pico pin 32) 3.3 V; GP15 (Pico pin 20) about 3.0 V (A4 read
      2.98 V; "about 2.7 V" below means this figure).
- [x] **2. KOUT to KIN.** The cell's + through the 150 Ω to J1 pin 2, its − on TP206: about 10 mA through R4,
      from KOUT to KIN. Across R4 (meter + on J1 pin 2, − on D6's large pad): about +18 mV.
      **GP27 near 0 V** (RC_DATA low). **GP15 stays about 2.7 V** (RC_DIR does not respond to this direction).
- [x] **3. KIN to KOUT.** The cell turned round: + on TP206, − through the 150 Ω to J1 pin 2. About −18 mV
      across R4. **GP15 near 0 V** (RC_DIR low), and **GP27 near 0 V** too: D603 pulls RC_DATA low with
      RC_DIR. RC_DATA itself (R607's pad on U601's side) about 0.3-0.4 V, D603's drop.
- [x] **4. Under the threshold.** The 470 Ω in place of the 150 Ω, the cell each way round in turn: about
      3.3 mA, about ±6 mV across R4. GP27 and GP15 both stay high.
- [ ] **5. Optional, the threshold itself.** The 150 Ω and a 1 kΩ pot in series, set to its highest at first.
      Turn it down slowly, watching GP27, and read the mV across R4 at the moment GP27 falls. Then the cell
      the other way round, watching GP15. Expected about 10.6 mV each way (5.9 mA in R4): the bias current
      through R602 and R605. The comparator's offset moves it a few mV either way.
- [ ] Remove the cell, the wires and J324's short.

The two directions map onto RC_DIR as the firmware assumes: low for current from KIN to KOUT, high the
other way (`rp2350_dcc_driver.h`, `rc_dir_enum`). Checks 2 and 3 confirmed it on the board (2026-12-17).

## Part B: the firmware

### B0. Build and load: passed 2026-12-17

The repo selected int_v1 until this step. The switch is three edits. The
first two were made 2026-12-17, `check_cdi.py` passed, and arduino-cli built it: 741,856 bytes, no
warnings, the marker below.

- [x] `BoardSettings.h`: comment out `CS_BOARD_INT_V1` and uncomment `CS_BOARD_INT_V2` (`CS_TRACK_HW_ALT_V2`
      stays).
- [x] `CDI.xml`: `<hardwareVersion>int_v2</hardwareVersion>`, then `py tools/check_cdi.py --fix-array`.
- [x] Build: Pico 2 W, Flash Size "4MB (Sketch: 2MB, FS: 2MB)". The banner's marker says
      `board=cs-int-v2|chip=pico2w|track=altv2|hw=int_v2`.
- [x] **Load it over USB, J6 powered.** A new Pico shows up as the RP2350 drive by itself. Otherwise hold
      BOOTSEL, short J324's pads for a moment, release BOOTSEL, and copy the `.uf2` onto the drive.
- [x] No other node on CAN yet, so the boot ends with "CAN: nothing has left for ... ms (no other node on
      the bus?)" and runs on.
- [x] The EEPROM is new, so everything starts at its default: trip current 8800 mA; WiFi On with no
      network, so the access point `lcc-cs-xxxxxx` comes up. **Provision a node ID of its own**, not int_v1's
      05.01.01.01.94.FC: `N<12 hex digits>`, then `Y`.

  **2026-12-17:** the banner's marker `board=cs-int-v2|chip=pico2w|track=altv2|hw=int_v2|sw=20.1`, image
  769,564 bytes, CRC-32 b0f86b80. Node ID **05.01.01.01.94.FD**, provisioned; alias 0x5B5. EEPROM layout
  marker 0xC1, trip 8800 mA, access point `lcc-cs-0194fd` at 192.168.42.1, LittleFS 2040 KB free (the
  upgrade offered). The display answered nothing, so it ran headless.

**From here the repo builds for int_v2.** An image for one board is refused by the other (the identity
marker), so updating int_v1 again means the same three edits back. The two stations must never be on the
same LCC bus together.

### B1. First boot, both tracks off: passed 2026-12-18

VM 12 V, limit 1 A. USB to the PC.

- [x] The boot banner, and `prot`: "alt v2 board, DRV8701E main track (8 A)". D201 off; GP5 (Pico pin 7)
      3.3 V.
- [x] Trip Current to 2400 mA until B7 (on the web page: access point `lcc-cs-xxxxxx`, password
      `lccstation`, `http://192.168.42.1`).
- [x] Reboot: the setting and the node ID stayed. That is the EEPROM on +3V3 working.
- [x] TP205 2.40 V. `mcur`: main 0 mA, the offset still the typical 50 mV, the supply read at once and within
      1 % of a meter on C210 +.
- [x] **`rcstats`, the track off**, twice, a minute apart:
  - the line "RC_DIR (gp15), windows with bytes since boot": RC_DIR is counting (not "not counting");
  - "UART entries dropped for break/framing errors" does not grow. The DCC stream runs with the track off,
    so a cutout opens the gate every 7 ms or so: if RC_DATA sat low with the track asleep (A4), every one
    would add a break.
- [x] GP15 (Pico pin 20), with the track off: 3.3 V. The firmware takes the pin's own pull-up off after the
      button check, so this is R608 alone.

  **2026-12-18:** `prot` as above, trip 2400 mA kept over a reboot. `mcur`: supply 11.89 V against 11.96 V at
  the source (0.6 % under), offset 50.0 mV (no cutout measured yet). `rcstats` a minute apart: "nothing
  heard" 104,797 then 113,331 (about one cutout per 7 ms), no break or framing errors, RC_DIR counting, no
  windows with bytes. GP15 3.28 V.

- [x] **The factory reset gesture.** The firmware reads the buttons about 2 s after power-up and wants them
      held 2 s more, so hold for 5 s from power-up, the console open.
  - **Blue alone, 5 s: a normal boot.** On this board it matters most: if RC_DIR held gp15 low (A4), this
    would reset the settings.
  - Gold alone, 5 s: a normal boot.
  - Both, 5 s: "Blue+Gold held at boot", then "factory reset requested": settings back to defaults, node ID
    kept. Set Trip Current to 2400 again.
  - Both, released before 2 s: "released early, factory reset cancelled".
  - With a meter on Pico pin 20 during the boot, Gold pressed reads about 0.35 V: R310 (1k) against R608
    and the pin's pull-up. No LED shows the buttons now; D301 and D312 are gone.

### B2. Main track on, no load: passed 2026-12-18

**Set up**
1. VM 12 V at J6, limit 1 A. Nothing on J1 or J2.
2. Scope probes switched to ×10, and both channels set to ×10. Compensate each probe on the scope's
   calibrator output first: turn the probe's trimmer until the square wave has flat tops, not rounded or
   peaked ones.
3. Hook points for the probes. TP201 and TP206 are bare pads, so a probe hook slides off them. Either:
   - J1's plug with a 2 cm stub of solid wire in each of its three screws, the ends bent into hooks and kept
     apart (pin 1 touching pin 3 is a short on the track). Pin 1 is MAIN_OUT1, pin 2 KOUT, pin 3 GND; or
   - a resistor-lead tail soldered upright on TP201 (MAIN_OUT1) and on TP206 (GND).
4. CH1 on J1 pin 1, CH2 on J1 pin 2, **both ground clips on J1 pin 3**. DC coupling, 5 V/div. The math
   channel set to CH1 − CH2: that is the track voltage.
5. A 5 V fan on J402 (pin 1 +).
6. The main track goes on with the console's `booster 0 on` (booster 0 is this board's own track), or the
   Status page's [Track Power]; `booster 0 off` turns it off.

**Checks**
- [x] **1. LEDs and the fan.** D101 and D102 both lit, D201 off. **The fan runs.** `booster 0 off`: it
      stops; `booster 0 on`: it runs again. **Passed 2026-12-18**, with the 7" display on J311 and running,
      and WiFi joined to the network with JMRI connected (ahead of C3 and C4, to manage the tests).
- [x] **2. Timing.** **1 ms/div**, 5 V/div both, Single, trigger on CH1 falling through 6 V. Export
      `CS2-B2-2.csv`: 20 ms at 1 µs a sample, two or three cutouts. Expected on CH1 − CH2: ±12 V; '1' halves
      57.8-58.2 µs, '0' halves 115-117 µs, the two halves of each '1' within 3 µs of each other; the cutout a
      flat 0 V from 26-32 µs after the last edge to 454-488 µs after it (int_v1: 27.1-29.2 µs and
      455.6-458.0 µs).

      **2026-12-18: passes** (`CS2-B2-2.csv`: 20 ms at 1 µs a sample, at 1 ms/div; 269 edges, three
      cutouts 7.43 ms apart).
      - CH1 − CH2 +12.33 / −12.05 V.
      - '1' halves 57.92-58.52 µs (mean 58.009), the two halves of a '1' within 0.57 µs; '0' halves
        115.91-116.15 µs (mean 116.017). At 1 µs a sample an edge is placed from the averaged sample on it;
        check 3's 83 ns records give the halves exactly (57.93-58.07 µs).
      - The cutouts: both pins at 0 V, within −0.14 to +0.09 V counting the samples at their ends, from
        28.5-28.8 µs after the last edge to 455.5-455.8 µs. The next edge at 463.6-463.9 µs (int_v1:
        27.1-29.2, 455.6-458.0 and 463.0-464.3 µs).
- [x] **3. Edges.** **5 µs/div**, 5 V/div both, Single, trigger on CH1 rising through 6 V. Export
      `CS2-B2-3a.csv`: 1.33 ms at 67 ns, about 20 edges, rising and falling both, so no second capture for
      the falling ones. Then once more, `CS2-B2-3b.csv`, in case a cutout took part of the first. Expected:
      −80 % to +80 % in about 0.5 µs (int_v1: 0.52-0.60 µs), one zero crossing, each channel between about
      −0.3 V and VM + 0.9 V. Ringing more than that belongs to this layout: note it.

      **2026-12-18: passes** (`CS2-B2a.csv`, `CS2-B2b.csv`; 1.67 ms each at 83 ns, 0.2 V steps, 48 edges).
      - −80 % to +80 %: rising 0.47-0.53 µs, falling 0.48-0.51 µs (int_v1: 0.52-0.60 µs). Each edge crosses
        zero once.
      - CH1 − CH2 +12.43 / −12.01 V. CH1 −0.27 to 12.45 V, CH2 −0.18 to 12.15 V against levels of −0.07 /
        12.25 V and 0.03 / 11.94 V: one ADC step (0.2 V) past each level, the same as int_v1, so no ringing to
        see.
      - Check 2's half-bits, at this resolution: '1' halves 57.93-58.07 µs (mean 58.005), adjacent halves of a
        '1' within 0.14 µs; '0' halves 115.98-116.05 µs. They pass. Neither record holds a cutout, so check 2's
        cutout timing still needs its 1 ms/div capture.
- [x] **4. `mcur`**, a second after the track goes on:
      - the main track's average (the second figure) near 0 mA, its peak under about 100 mA;
      - "nFAULT low 0", "chops 0";
      - "sense amplifier offset taken off": 0-250 mV "from N readings in RailCom cutouts" (int_v1: 44 mV).
        `mcur` again a few seconds later: N has grown.

      **2026-12-18: passes.** Main 20 / 0 and 38 / 0 mA (peak / average), 3234 readings a second, "nFAULT low
      0", "chops 0", the highest second since boot 54 mA. Offset 62.9 mV from 54,959 cutout readings, then
      55,610 (int_v1: 44 mV). VM 11.88 V, the track estimated at 11.43 V, driven 94.21 % of the second.
- [x] **5. Power-ons.** `mcur on` prints a line every second. `booster 0 off`, then `booster 0 on`, four
      times, a few seconds apart. Every line "nFAULT low: main 0". "main chops" 0, except 4-5 in the second
      of each power-on and 1 in each power-off: the driver waking and going to sleep, far under the 16 in one
      5 ms window a trip needs (int_v1 the same). `mcur off`.

      **2026-12-18: passes.** Six power-ons and six power-offs from [Track Power]: "nFAULT low: main 0" in every
      line; "main chops" 1 in the second of each power-on and 1 in each power-off, 0 otherwise (int_v1: 4-5 at
      a power-on). Peaks 8-52 mA, averages 0-2 mA.
- [x] **6. RX on the scope (new).** CH1 on GP27 (Pico pin 32), 2 V/div; CH2 on J1 pin 1, 5 V/div; both clips
      on J1 pin 3. **5 ms/div**, Single, trigger on CH2 falling through 6 V. Nothing on J1. Export
      `CS2-B2-6.csv`: 100 ms at 5 µs, about 14 cutouts. Expect GP27 high all the while the track is driven
      (IC601 holds it high), and high through each cutout (nothing draws current, so no reply). int_v1's GP27
      sat low while the track was driven with a load, with a blip at every edge; v2's gate removes that.
      A short low right at the brake's start, before Channel 1 opens, is the false byte the firmware
      already drops: note it if it shows.

      **2026-12-18: passes** (`CS2-B2-6.csv`: 100 ms at 5 µs, at 5 ms/div; 14 cutouts, 6.96-7.20 ms apart,
      430-435 µs long on J1 pin 1). GP27 3.296-3.299 V in every sample, in the cutouts and out of them: no
      low at all, so no false byte at the brakes either. J1 pin 1 −0.14 to 12.03 V.
- [x] `booster 0 off`.

### B3. Supply voltage reading: passed 2026-12-18

**Set up**
1. Both tracks off, nothing on J1 or J2. Supply limit 1 A.
2. A meter on C210 + against TP206.

**Checks**
- [x] **1. 12 V.** `mcur`'s first line, "Supply (VM): … V, measured 0 s ago", within 1 % of the meter
      (0.12 V). int_v1 read 0.7-0.9 % high.
- [x] **2. 15 V**, then **24 V**: the same, within 0.15 V and 0.24 V.
- [x] **3. Held while programming.** VM back to 12 V. `enter` (the programming track on, nothing on it).
      `mcur` twice, a few seconds apart: "measured N s ago (held while the programming track is powered)",
      N growing. `exit`, wait 2 s, `mcur`: "measured 0 s ago" again.

**2026-12-18** (the user): **B3 passes.** Meter on C210 + against `mcur`:

| Meter | `mcur` | Difference |
|---|---|---|
| 11.96 V | 11.88 V | −0.08 V, −0.67 % |
| 14.98 V | 14.89 V | −0.09 V, −0.60 % |
| 23.98 V | 23.85 V | −0.13 V, −0.54 % |

This board reads 0.5-0.7 % low, where int_v1 read 0.7-0.9 % high: about 0.4 % of gain and 0.03 V of offset,
within the divider's 1 % resistors and the ADC's reference. After `enter` the 11.88 V was held,
"measured 28 s ago", then 35 s and 40 s, the programming track on at 0 mA; after `exit`, "measured 0 s ago"
again.

### B4. The current reading and `mcal`: passed 2026-12-18

The calibration lives in the EEPROM's protected region, so this new board starts with no refinement:
`mcal` says x1.0000 until check 5.

**Set up**
1. The four 6 Ω power resistors (the aluminium-clad ones). Short the meter's leads and note what it reads,
   then meter each resistor and take that off. Label each with its value.
2. `prot`: the limit is 2400 mA (B1 set it). If it says 8800, set Trip Current to 2400 on the web page.
3. VM 12 V, limit 3 A. Nothing on J1. `booster 0 on`.

**Checks**
- [x] **1. No load.** Note the supply's current with all its digits: the no-load current. And `mcur`'s
      main line.
- [x] **2. 12 Ω** (two 6 Ω in series) across J1 pins 1-2. After a few seconds note three things: the
      supply's current, `mcur`'s main average (the second figure), and `mcur`'s "driven NN.NN %". The load's
      current is the supply's current less the no-load current, divided by the driven share; `mcur` should
      be within about 3 % of it, 10 % at worst (int_v1: 4.9 % low).
- [x] **3. 6 Ω** (one): the same (int_v1: 3.7 % low).

      **2026-12-18** (the user), VM 12 V at the supply, trip 2400 mA, the 7" display on and JMRI connected over
      WiFi. Each load's current is the supply's current less the no-load 0.306 A, divided by the share
      driven:

      | Load | Supply | VM read | Driven | `mcur` peak / average | Load's current | `mcur` against it |
      |---|---|---|---|---|---|---|
      | none | 0.306 A | 11.88 V | 94.17 % | 30 / 0 mA | 0 | |
      | 12 Ω | 1.193 A | 11.78 V | 94.21 % | 936 / 881 mA | 941.5 mA | 6.4 % low |
      | 6 Ω | 2.047 A | 11.68 V | 94.21 % | 1821 / 1735 mA | 1848.0 mA | 6.1 % low |

      - Both within the amplifier's 10 %, outside the about 3 % expected; `mcal` (5) corrects it.
      - The two points fit **a gain of 0.9421 with −6 mA of offset**: a gain error alone, the offset within
        what the no-load figure's wander allows (int_v1's fitted 0.976 with 24 mA). So `mcal` should store
        **about x1.062** at any load. Against the datasheet's scaling the chip reads 2.7 % low (x1.027 on it:
        the amplifier's gain and the shunt together act as about 19.5 V/V in its 18-22). int_v1's chip was
        x0.9929 on it, alt v2's two x0.9709 and x0.9633.
      - The no-load 0.306 A is with the main track on; with it off the station draws 0.258 A (the user). The
        48 mA between is mostly J402's 5 V fan, which runs with MAIN_nSLEEP (about 0.1 A at 5 V, near 50 mA
        from 12 V through U401), and the driver's own. It runs at every load, so the track-on figure is the
        one to take off, here and in `mcal`. The 0.258 A against int_v1's 0.045 A (track on, no display) is
        mostly the 7" panel's backlight; WiFi's traffic moves it, and each 10 mA moves a 12 Ω load's current by
        about 1 %.
      - The station's track voltage estimate over the nominal loads: 11.32 V / 12.0 Ω = 943 mA, 11.20 V /
        6.0 Ω = 1867 mA, within 0.2 % and 1 % of the supply's figures (the estimate's drops are typical
        values, and a warm resistor rises).
      - Offset 63.1 mV with no load (2607 cutout readings), 63.8 mV at 12 Ω, 64.4 mV at 6 Ω (1.3 mV, about
        6.5 mA, tracked as it warms). "nFAULT low 0, chops 0" throughout.
- [x] **4. Set up for the calibration.** `booster 0 off`. Trip Current to 8800 mA on the web page. Supply
      limit 10 A. The load: all four 6 Ω in parallel (1.5 Ω, about 8 A at 12 V, 24 W in each), on the plate
      with its fan running.
- [x] **5. `mcal`.** `booster 0 on` at 12 V. Wait about 3 minutes: the load's current falls slowly as it
      warms. Note the supply's current with all its digits, then at once type `mcal <that> <the no-load
      current>`, in A with a point (`mcal 7.912 0.306`) or in mA. The no-load current is check 1's: **the main
      track on**, nothing on J1, with the display and J402's fan running as they are now (0.306 A on
      2026-12-18, not the 0.258 A with the track off). It prints the load's current it worked out, its own
      reading, and the refinement: **about x1.062**, from checks 2-3 (int_v1: x1.0268), and "stored".
      `booster 0 off`.

      **2026-12-18** (the user): Trip Current 8800 mA, the 1.5 Ω load on the plate. Before `mcal`, `mcur`:
      VM 11.27 V, 6825 / 6517 mA, driven 94.18 %, offset 75.0 mV (8279 cutout readings), "nFAULT low 0, chops
      0". `mcal 6.785 0.306`: "(6785 - 306) mA / 94.21 % driven = 6877 mA; the last second read 6506 mA",
      **refined for this board x1.0570**, stored in the protected region.
      - The reading was 5.4 % low at 6.9 A; checks 2-3's fit predicted x1.062, 0.5 % from it. The shunt
        warming at 6.9 A (about 0.5 W in R_SENSE) would raise its reading by that much, and the station's own
        draw rises a little as VM falls (about 14 mA more at 11.27 V), which works the other way.
      - Against the datasheet's scaling this chip is x1.0222 (0.9670 × 1.0570); int_v1's x0.9929, alt v2's
        two x0.9709 and x0.9633. The typical x0.9670 stays: four chips span 0.963-1.022 around it.
      - The load drew 6.9 A, not 8 A, as on int_v1: VM fell to 11.27 V at the board (the supply's leads), and
        the estimate's 10.73 V over 1.5 Ω would be 7.15 A, less as the resistors warm.
      - The offset rose to 75.0 mV with the driver warm (64.4 mV at 6 Ω); the cutouts track it.
- [x] **6. Kept.** `reboot`: the banner says "Main track current refined for this board ('mcal'): x…", the
      same figure. `cfgdefaults`, then `mcal`: still the same. (`cfgdefaults` keeps WiFi, but puts Trip
      Current back to 8800 mA, which B7-B9 use.)

      **2026-12-18** (the user): x1.0570 after `reboot`, and after `cfgdefaults`. **B4 passes.**

### B5. Programming track: passed 2026-12-18

The ACK threshold is 3 mA on this board (`SVC_ACK_THRESHOLD_MA`, set by R112's 24.3k). On int_v1 the reads
failed with the main track at 8 A until it went from 6 mA to 3 mA: 8 A put about 90 mV of ground between U201
and the Pico. Checks 5 and 6 test that on this layout, with the fan running too.

**Set up**
1. VM 12 V, limit 1 A. The main track off. Nothing on J1.
2. The 47 Ω strings from A6 (four 1/4 W 47 Ω in series make one string of 188 Ω): two strings in parallel
   make 94 Ω, four make 47 Ω.

**Checks**
- [x] **1. A decoder.** A locomotive on a short track on J2. `enter`, then:
      - `read 1`: its address, in 1-3 s;
      - `read 8`: its manufacturer (151 for ESU);
      - `write <cv> <value>` of a value it already has (CV 1, or CV 3 as read), in about a quarter of a
        second. **Not CV 8**: on ESU decoders a write there resets the decoder, which then stays silent until
        its power is cycled;
      - `exit`, and the locomotive off J2.
- [x] **2. 94 Ω** (two strings) on J2. `enter`, `mcur`: the programming track 115-141 mA (12 V / 94 Ω is
      128 mA). `exit`.

      **2026-12-18** (the user): 1 passes. 2: `mcur` 118 / 118 mA at VM 11.89 V (int_v1: 119 / 118 mA at
      12.09 V, the same strings, which measured 94-100 Ω in int_v1's A6). "highest second since boot 296 mA"
      by then, from the decoder's power-ons in check 1 (int_v1: 299 mA), a moment well short of the 150 ms
      trip. The main track's offset back at the datasheet's 50.0 mV: it is measured only while the main track
      runs.
- [x] **3. 47 Ω** (four strings, about 255 mA). `enter`: within a second, "*** PROGRAMMING TRACK SHORT
      CIRCUIT: … mA peak, over the 210 mA limit for 150 ms -- programming track power cut". `exit`.
- [x] **4. A short**: a wire across J2. `enter`: "*** PROGRAMMING TRACK SHORT CIRCUIT: … the driver's fault
      output low in …% of the readings, for 150 ms -- programming track power cut". `exit`, the wire off.

      **2026-12-18** (the user): 3: "238 mA peak, over the 210 mA limit for 150 ms -- programming track power
      cut" (int_v1: 286 mA). 4: "91 mA peak, the driver's fault output low in 100% of the readings, for 150 ms
      -- programming track power cut" (int_v1: 113 mA, 100 %). The second `enter`, still in service mode,
      switched the track on again for check 4, as the first trip's message says.
- [x] **5. At 8 A, with the fan.** VM 12 V, limit 10 A, Trip Current 8800 mA. The 1.5 Ω load (B4) across J1
      pins 1-2, on the plate with its fan; the 5 V fan on J402. `booster 0 on`: the J402 fan runs. The
      locomotive back on J2. On the display's Program page, read CV 1, 2, 3, 4 and 8: every read answers.
- [x] **6. No false ACK.** The locomotive off J2, the main track still at 8 A: a read on the Program page says
      "no locomotive detected".

      **2026-12-18** (the user): 5 and 6 pass. With the main track at about 6.9 A and the J402 fan running,
      the Program page read every CV (the user used Read all), and with the locomotive off J2 a read said
      "no locomotive detected". The 3 mA threshold holds on this board.

      **Found: the Program page's Stop does not answer during Read all.** Not this board's fault; the page
      has always worked this way (Phase 13 never tried Stop in the middle of a batch). While a CV is read, the
      display stays off its buses, touch polling included, and for 250 ms after (`callbacks_cv_activity.h`).
      Between two CVs of a batch the page then starts the next one on its next pass, so the touch panel is
      read **once per CV**, about every 1.5 s. A tap of 0.1-0.2 s lands only if it is on the glass at that
      moment, roughly one tap in ten; a finger held on Stop for 2 s does land. Write changes is the same.
      **Changed 2026-12-18** (`StatusDisplay.cpp`, `_poll_touch_held()`): the panel is still read during a
      CV's read, I2C only, and a touch-down is kept and handed to the page when the display resumes (dropped
      if older than 5 s). Nothing is drawn meanwhile. Check 7 passed with it.
- [x] `booster 0 off`, the load off.
- [x] **7. Stop answers a tap, and the ACKs do not mind the touch panel being read** (new, 2026-12-18). The
      2026-09-23 bench finding that put the display off its buses during a read never told the touch
      polling from the redraws, and this board's threshold is 3 mA, half of what it was then. So `read1x`
      first, with a finger resting on the glass (a touch sends more bytes per reading than none).
      - **a. Load the image.** `build/int_v2/LCC_RPiPico_CommandStation.ino.bin` (769,740 bytes, CRC-32
        640d97ea; in the repo, not in git) through the station's web page: `http://192.168.10.125/`,
        Settings tab, **Firmware update**, drop the `.bin` on it. The page loads itself again after the
        reboot. Or the `.uf2` beside it over USB as in B0. The boot banner's CRC says 640d97ea.
      - **b. Main track off.** The locomotive on J2, the display on the Program page. A finger resting on the
        table's column titles (CV, Name, Value, State: a touch there does nothing). `enter`, then `read1x 1
        20` (about 30 s): "majority value = <its address> … with 20/20", and no "no-ack/error" line. Stay
        in service mode for c.
      - **c. At 6.9 A.** Supply limit 10 A; the 1.5 Ω load across J1 pins 1-2 on the plate with its fan, the
        5 V fan on J402. `booster 0 on`. The finger on the column titles again, `read1x 1 20`: 20/20 as in b.
        `exit`, `booster 0 off`.
      - **d. Stop.** The finger off the glass. Read all, and once two or three CVs have been read, one
        ordinary tap on Stop: within about 2 s the button says Read all again and the batch ends after the
        CV it was on. Twice more, tapping at different moments. (Write changes stops by the same button and
        the same code.)
      - **e. The other pages.** The display on the Console page. `enter`, then type `read 1` and at once tap
        the page bar's Throttle tab: the Throttle page comes up when the read ends, 1-3 s later, not
        before. A tap is kept at most 5 s, so one made early in a long `read1x` is dropped, as meant. `exit`.
      - If b or c gives less than 20/20, say so: then the touch panel stays unread during a read again, and
        Stop gets a pause between a batch's CVs instead.

      **2026-12-18** (the user): **passes.** The image loaded, CRC-32 640d97ea. `read1x 1 20` gave 20/20 with
      a finger on the glass, with the main track off and at 6.9 A. Stop answered an ordinary tap each time.
      So reading the touch panel during a read does not disturb the ACKs at the 3 mA threshold: the
      2026-09-23 corruption was the redraws.

### B6. RailCom: passed 2026-12-19

The detector is new, so this step has more checks than int_v1's.

**Set up**
1. VM 12 V, limit 1 A. A short piece of track on J1 (pins 1 and 2 in its plug).
2. A RailCom locomotive whose address you know (143, long, in the examples below), acquired on a throttle
   (the display's, or JMRI's), so the station sends it packets.
3. `booster 0 on`.

**Checks**
- [x] **1. One locomotive.** `presence` lists its address within a few seconds; `rcread 143`: "confirmed
      address: 143"; `pomread 143 1` answers in about 30 ms (27-42). Ten `pomread`s: every one answered.
- [x] **2. Two locomotives**, both acquired on throttles. Every decoder answers in Channel 1 after a packet
      for any locomotive, so two collide there, and each is seen by its Channel 2 replies, which follow only
      packets for it; a locomotive no throttle holds is not seen while another is on the track. `presence`
      lists both, and a minute later both are still there, "heard" counts grown. Lift one off: it leaves
      within 5 s, the other stays.

      **2026-12-18** (the user): **1 and 2 pass**, with 2378 (long) and then 143 (long).
      - 1: `presence` "2378L PRESENT, facing East … heard 1041x, 0 of them after a packet for a different
        address"; `rcread 2378` "confirmed address: 2378"; `pomread 2378 1` → 3 in 32 ms.
      - 2: with 143 added (the display's throttle moved from 2378 to 143), both PRESENT: 2378L facing East,
        heard 3023x then 3334x; 143L facing West, heard 40x then 221x; none of either after a packet for
        another address. 2378 stayed in sight after the display's throttle let it go, since the station
        still refreshes a train node it has. The LCC event for 143: `0A.01.01.01.94.FD.40.8F`, the detector
        ID, then 01 (West) in the top two bits and 143.
      - **RC_DIR's first readings on hardware:** both directions came out, one locomotive each way, and each
        stayed steady. Which is West on the layout is check 7's.

**2026-12-18, U402 burned.** While setting up check 3, the metal tip of a scope probe's ground clip touched
U402 (the LMR33630B buck that makes the LCC injection's 12/15 V from VM) with VM on, and U402 failed with a
small flame. The scope was off and not connected, so no current went through it or the PC: the tip bridged
U402's own pins. Whichever two it met, a switching regulator's pins shorted together with 12 V on it can burn
it.

U402 feeds INJ_OUT alone (J303 pin 1, then through J303's shunt to the LCC cable's pin 8). U401, the logic's
5 V, takes VM through FB401 and D309 on its own, so with U402 gone the station runs as before, without LCC
power injection.

**Recovery** (VM off throughout until R4):
- [x] **R1. Look.** U402, the board under and around it (C407-C412, C415, L402, R403-R405, D401), for
      charring. A flame can leave carbon on the board, and carbon conducts. Note anything scorched.
- [ ] **R2. Meter, U402 still on.** Not done: U402 was already off. Read the first figure (a short reads
      near 0 Ω at once):
      - VM (C210 +) – TP206: climbs, as in A2. Near 0 Ω: U402 has shorted VM; take it off first (R3).
      - L402's pad toward U402 – TP206, and – C210 +: neither near 0 Ω. Near 0 Ω to C210 +: the high-side
        switch is shorted, which would put VM straight onto INJ_OUT (and onto the LCC cable with J303's
        shunt on).
      - INJ_OUT (J303 pin 1) – TP206: about 110 kΩ (R403, R404), climbing.
      - +5V (J312 pin 1) and +3V3 (J312 pin 3) – TP206: kilohms or more.
- [x] **R3. Take U402 off** whatever R2 says: it has burned, and a part that has flamed can short later.
      Hot air (it has a thermal pad underneath). Clean the pads, then meter between U402's pads, and from
      each to TP206 and to C210 +: megohms, apart from the pads that are joined on the board (VIN to C407,
      the ground pads to TP206). Under about 100 kΩ where there should be nothing: carbon; scrape and clean
      it, and meter again.
- [x] **R4. Power on without U402.** J303's shunt off, nothing on the LCC jacks. 12 V into J6, limit 50 mA,
      as in A3: a quarter of a second of charging, then a few mA (U402 no longer draws). INJ_OUT: 0 V. Then
      J327 on, limit 200 mA: +5V 5.02 V, +3V3 3.3 V, as in A4. The station boots: the banner's CRC
      640d97ea, the display and WiFi up.
- [ ] **R5. The scope.** Not needed: it was off and not connected, so no current went through it.
- [x] **R6. A new U402** (LMR33630BDDA, TI; U401 is the same part). Once fitted: A3's injection rows
      (INJ_OUT about 11.5 V at VM 12 V; 12.0 V at VM 15 V; 14.5 V at 24 V with J401 on 1-2) and A5 (12 V
      at 1 A into 12 Ω at VM 15 V; 14.5 V into 18 Ω at 24 V, U402 warm, not hot).

Without U402 only C2 check 4 (injection) waits for R6. Everything else runs as written; until then a node on
the cable with no supply of its own needs another LCC power injector.

**2026-12-18** (the user): U402 was already off when the steps above were written. R1, R3 and R4 done: the
station comes up fine without U402. A new U402 is to be fitted (R6).

**2026-12-19** (the user): **R6 done**, a new U402 fitted, and it works. The recovery is closed; C2 check 4
(injection) runs as written.

**From here on, probing:** clips and probes placed with VM off; both ground clips on GND before any power,
and a probe not in use off the board, never hanging near it. Supply limit 1 A for every check that does not
need more.
- [x] **3. RX on the scope.** One locomotive, acquired. CH1 on GP27 (Pico pin 32), 2 V/div; CH2 on J1 pin 1,
      5 V/div; both clips on J1 pin 3. **200 µs/div**, Single, **trigger on CH1 falling through 1.5 V**: on
      this board GP27 falls only in a cutout (and, with a locomotive drawing current, for a few µs at its
      start), so the scope waits for one. Press Single, then type `pomread 143
      1` a few times until it triggers. Export `CS2-B6-3.csv` (4 ms at 0.2 µs: the reply that triggered it,
      about 20 samples to each of its 4 µs bits). Expect
      GP27 high while the track is driven, and the reply as low pulses inside a cutout (the flat stretch on
      CH2).

      **2026-12-19** (the user): **passes.** `CS2-B6-3a.csv`: the first cutouts after the track came on, no
      reply in the cutout yet. `CS2-B6-3b.csv`: locomotive 143 replying. Both 4 ms at 0.2 µs.
      - **The reply** (3b), decoded from GP27 as the UART reads it, timed from the packet's end bit's edge
        (the cutout began 28.1 µs after it and lasted 436.0 µs):
        | Byte | At | 4/8 | |
        |---|---|---|---|
        | 0x93, 0xB1 | 86.0, 125.8 µs | 10, 15 | Channel 1: ID 2, adr_low 0x8F (143's low byte) |
        | 0x5A, 0xAC, 0xAC | 194.7-274.3 µs | 28, 0, 0 | Channel 2: DYN, subindex 0 (speed), value 0 |
        | 0x0F ×3 | 314.1-393.7 µs | ACK | filler |

        The same pattern as the 2026-09 records ("99 A5 \| 5A AC AC 0F 0F 0F", another address). Channel 1
        starts in its window (S-9.3.2: from 80 µs), Channel 2 at 194.7 µs (from 193 µs), and the last byte
        ends at about 432 µs, inside the cutout. Bytes 39.8 µs apart: the decoder sends 0.45 % fast. GP27
        stays at 3.3 V all the while the track is driven, and goes down to −0.03 V for the bits.
      - **A dip at every brake, with a locomotive on the track** (3a and 3b alike): GP27 low for 3.6-5.0 µs,
        from 3.4-3.5 µs before J1 pin 1 falls into the cutout. GP21 (MAIN_ENABLE) opens IC601 at once, but the
        DRV8701E and the FETs take about 3.5 µs to brake the bridge, and the locomotive's current, which holds
        RC_DATA low all the while the track is driven, still flows; it dies about 1.5 µs after the rails meet
        GND. The UART reads it as a byte, 0xFF (not a 4/8 code), complete about 38 µs after the brake. The
        firmware empties the receiver when Channel 1's window opens, 54 µs after the brake, so it never
        reaches the decoder (`RP2350DccDriver_railcom_uart_rx_enable()`). On int_v1 the same thing was a
        0x80 from the packet's last edge; the gate shortened it, but cannot hide the driver's delay. With
        nothing drawing current (B2 check 6) there is no dip.
      - So the trigger on GP27 falling catches the next cutout's brake, not only a reply: the record then
        holds that whole cutout, with whatever the locomotive sends in it. A cutout after an idle packet
        carries nothing (4b's first capture), so look at the screen before exporting: GP27 must pulse in the
        flat stretch; if not, press Single again.
      - **Every low bit comes out about 1.4 µs long:** a 4 µs low bit reads 5.29-5.48 µs, a 4 µs high bit
        between two lows 2.50-2.68 µs (2, 3 and 4 bits alike: 9.3, 12.9-13.4, 17.2 µs low). The UART samples
        each bit 2 µs after its start, timed from the start bit's fall, so a high bit after a low one is read
        with about 0.6 µs to spare (less up to 0.25 µs of the UART's own sampling step). This decoder runs
        fast, which only adds to that. One running about 1 % slow would use it up by a byte's last bits. Most
        of the stretch is likely the comparator inputs' 22 kΩ × 22 pF filter (R601/R602 with C601/C602): the
        input falls from a reply's 40-60 mV to the 10.3 mV threshold in about 1.6 time constants, 0.8 µs, but
        rises past it in a fraction of that. Check 4b shows KOUT itself, which tells how much is the
        decoder's own current and how much the detector. Check 6's `rcstats` counts any errors over a minute.
- [x] **4. The ground-level idea** (the board CHANGELOG's open item; never measured before). For both parts:
      CH1's probe switched to **×1** and the channel set to ×1, **20 mV/div**, its clip on J1 pin 3 (never on
      KIN). Outside the cutout the trace runs off the screen; only the cutout matters. Single.
  - **a. KIN stays at GND in the cutout.** CH1 tip on KIN (D6's large pad). CH2 on J1 pin 1 at 5 V/div (×10)
    to mark the cutouts; **1 ms/div**, trigger on CH2 falling through 6 V. Export `CS2-B6-4a.csv` (20 ms at
    1 µs, two or three cutouts). Expected: KIN within a
    few mV of 0 V through each cutout.

    **2026-12-19** (the user): **passes.** `CS2-B6-4a.csv`, three cutouts of 435-436 µs, 7.4 ms apart: KIN
    between −2.8 and +1.6 mV from 10 µs in to 10 µs before each end, its 40 µs means −0.3 to −1.5 mV. The
    low-side FET holds the bridge side of R4 at ground through the cutout, as the ground-level idea needs.
  - **b. A reply's size across R4.** With KIN at GND, KOUT alone shows R4's voltage. CH1 tip on J1 pin 2
    (KOUT). CH2 on GP27 at 2 V/div (×10), to mark the replies; **200 µs/div**, Single, trigger on CH2 falling
    through 1.5 V: it triggers at the next cutout's brake (check 3), and the record holds that cutout's
    replies. Export `CS2-B6-4b.csv` (4 ms at 0.2 µs). Expected: where GP27 shows a reply, KOUT
    steps about 43-61 mV (24-34 mA in R4's 1.8 Ω) on its bits, against the detector's ±10.6 mV threshold.

    **2026-12-19** (the user): `CS2-B6-4b.csv` caught a cutout with **no reply** in it (it followed an idle
    packet, most likely), so the step is still to measure: `CS2-B6-4b2.csv`, the same settings, with GP27
    pulsing in the cutout on screen before the export. What the first capture shows:
    - In the empty cutout KOUT stays between −2.8 and +3.2 mV (10 µs means −1.4 to 0 mV): the noise
      at the detector's input is a quarter of its 10.3 mV threshold, and GP27 stays high throughout.
    - In the half-bit before the cutout, with KIN driven low, KOUT reads +13 to +21 mV: the decoder's
      7-12 mA through R4 while the track is driven, which holds RC_DATA low then (IC601 hides it).
    - At the brake KOUT swings to −10.8 mV and back within a few µs, and GP27 dips for 3.8 µs, as in check 3.

    `CS2-B6-4b2.csv` (the user, 2026-12-19) holds a reply: GP27 pulsing through both channels, ending in
    the ACK fillers (a 1-bit low, then a 4-bit low, per byte).
    - **The detector adds the stretch, not the decoder.** KOUT's 4-bit pulses last 15.86-16.03 µs, exactly
      4 bits; GP27's last 17.29-17.33 µs. GP27 falls 0.63-0.80 µs after KOUT rises, and rises 2.00-2.11 µs
      after KOUT falls: 1.3-1.4 µs of stretch, as check 3 measured on every low. Likely the comparator
      inputs' 22 kΩ × 22 pF filter (from a reply of about 80 mV, about 1 µs to decay to the 10.6 mV
      threshold, under 0.1 µs to rise past it) and the LM393B's slower low-to-high output.
    - The step read about 8 mV, which the comparators' 10.6 mV threshold ruled out: CH1's probe switch had
      gone back to ×10 with the channel at ×1 (the user), so the levels are a tenth. The timing stands. 4a
      and the first 4b were taken at ×1 and stand as recorded.

    `CS2-B6-4b3.csv` (the user, 2026-12-19), the probe truly at ×1. **4b passes:**
    - **The step: 48.4 mV, 26.9 mA in R4** (KOUT +45.2 to +53.2 mV on the bits, mean +49.0; +0.5 mV between
      them), inside the 43-61 mV expected and 4.6 times the detector's 10.6 mV threshold. Before Channel 1
      the cutout is quiet at −2.8 to +3.2 mV; in the half-bit before it, with KIN driven low, the decoder's
      own 8-12 mA (+15 to +21 mV).
    - **The decoder's current is clean:** pulses of 3.89-4.00, 7.97, 11.96 and 15.84-15.96 µs for 1-4 bits,
      edges 0.2-0.4 µs from 10 to 90 %, a single-sample overshoot to 57-77 mV at the start of some pulses.
    - **The detector's delays:** GP27 falls 0.62-0.77 µs after KOUT crosses half its step, and rises
      2.03-2.16 µs after it falls back: every low 1.4 µs long, as check 3 found. With this 48 mV reply the
      22 kΩ × 22 pF filter accounts for about 0.6 µs of it (0.73 µs to decay to the threshold against
      0.12 µs to rise past it); the other 0.8 µs is the LM393B, whose open-collector output is slower going
      high through R607's 4.7k. This decoder keeps 0.6 µs at the UART's mid-bit sample (check 3). Nothing
      to change unless a decoder shows errors; if one does: C601/C602 at 10 pF and a faster comparator on a
      next spin, or the RailCom UART set about 1 % slow in firmware, which gives slow decoders the margin.
  - Both probes back to ×10 afterwards.
- [x] **5. RC_DIR on the scope.** CH1 on GP15 (Pico pin 20), CH2 on GP27 (Pico pin 32), both 2 V/div, clips
      on J1 pin 3. **200 µs/div**, Single, trigger on CH2 falling through 1.5 V: it triggers at the next
      cutout's brake (check 3), and the record holds that cutout's replies. Export `CS2-B6-5a.csv` (4 ms at
      0.2 µs). Then turn the locomotive round on the track and do it again,
      `CS2-B6-5b.csv`. Facing one way, GP15 pulses low with GP27's reply bits; facing the other way, GP15
      stays high while GP27 pulses. Outside the cutouts GP15 means nothing: it is not gated as RX is, and it
      may toggle with the track. Only its edges inside a cutout count.

  **2026-12-19** (the user): **passes.** One locomotive, turned round between the two captures; each record
  holds a full reply, 22 low bits on GP27 after the brake's dip.
  - `CS2-B6-5b.csv`: **GP15 follows every reply bit.** It falls within ±0.02 µs of GP27 and rises 0-0.06 µs
    after it, on all 22 (the two comparators share a package, the filter and R4, so they share the 1.4 µs
    stretch of check 4b too). Current from KIN to KOUT: the firmware calls this facing West.
  - `CS2-B6-5a.csv`: **GP15 stays high through the whole reply**, 2.94-3.54 V, 3.3 V at the middle of every
    GP27 low. Current from KOUT to KIN: facing East.
  - Neither brake moves GP15 (GP27's dip is the driven current's, which runs the way that keeps RC_DIR high).
  - Outside the cutouts GP15 dips low for 1.4-1.6 µs at the track's edges of one polarity (116-232 µs apart,
    multiples of 58 µs): the rails' reversal charging the locomotive's input capacitance through R4. One
    falls at the drive's return after each cutout, after Channel 2's drain, so no window counts it (the
    count runs from Channel 1's opening to Channel 2's drain). Check 6's tallies show whether any window ever
    picks one up.
  - GP15's high level is 3.29 V, its pins' pull-ups off; single samples to 3.5 V at the track's edges are
    pick-up on the probe.
- [x] **6. `rcstats`**, after a minute with one locomotive facing one way: the RC_DIR line counts most of
      Channel 2's windows under one direction ("KIN->KOUT" or "KOUT->KIN"), few "mixed". Turn it round, a
      minute, `rcstats` again: the other direction grows. Note both, and the "UART entries dropped" count.

  **2026-12-19** (the user): **passes.** 143 alone on the track, facing West, then turned round (`presence`:
  "143L left", then "143L entered" with `…94.FD.80.8F`, East).

  | | First `rcstats` | Second | Change |
  |---|---|---|---|
  | KIN->KOUT (West), each channel | 394 | 443 | +49, before the turn |
  | KOUT->KIN (East), each channel | 5128 | 5293 | +165, after it |
  | mixed | 0 | 0 | 0 |
  | Frames given to the library | 5522 | 5736 | +214 |
  | UART entries dropped (break/framing) | 0 | 0 | 0 |
  | Bytes kept | 44176 | 45888 | +1712, 8.0 per frame |

  - Every frame since boot read one direction, in both channels; **none mixed**. The 1.4-1.6 µs dips at the
    track's edges (check 5) never landed in a window.
  - **No framing errors** in 5736 frames (45,888 bytes): with this decoder the detector's 1.4 µs stretch
    (checks 3 and 4b) costs nothing.
  - Discarded rose by 12,862 in about 14,000 cutouts: the brake's byte (check 3), dropped at Channel 1's
    opening in about nine cutouts in ten while the locomotive draws current.
- [x] **7. West and East.** `presence` shows "facing West" or "facing East". Which is which depends on which
      rail J1 pin 2 (KOUT) is wired to. **The rule for now** (the user, 2026-12-19): **J1 pin 2 to the rail
      on your right as you look West.** It becomes a CDI selection later, so each layout can have its own
      (`work_plan.md`, "RailCom Detector: which way is West, a CDI setting").
      1. On the bench track no rewiring is needed: look along the track from one end and then the other.
         The way you look when J1 pin 2's rail is on your right is West.
      2. Stand the locomotive with its front (the end its forward headlight lights) pointing West. `presence`:
         it should say "facing West".
      3. Turn it round: "facing East".

      If step 2 says East, swap the two defines at the top of `callbacks_presence.cpp`
      (`PRESENCE_ORIENTATION_KIN_TO_KOUT`, `PRESENCE_ORIENTATION_KOUT_TO_KIN`), rebuild, load it, and repeat
      2 and 3. JMRI sees the orientation in the DCC Detection events: `…94.FD.40.8F` West, `…94.FD.80.8F`
      East, for 143.

  **2026-12-19** (the user): **backward** on the first image. 143 facing West read "facing East"
  (`…94.FD.80.8F`), turned round "facing West" (`…40.8F`); each turn sent "left", then "entered". So under
  the rule a loco facing West sends its reply's current from KOUT to KIN. The two defines swapped
  (`KIN_TO_KOUT` East, `KOUT_TO_KIN` West), and the image rebuilt (742,040 bytes, no warnings; `.bin` CRC-32 `19cec1e4`): steps 2 and 3 again on it.

  So in checks 2, 5 and 6 above, "West" and "East" are the first image's names. Under the rule: checks 2
  and 5b's 143 (KIN to KOUT) was facing East and 2378 facing West, and in check 6 the 49 windows came before
  the turn with 143 facing East, the 165 after it with 143 facing West.

  **2026-12-19, passes** on the new image (the user: "West and East correct now"). 143 facing West:
  "entered" `…94.FD.40.8F`, `presence` "facing West"; turned round: "left" `…00.8F`, "entered" `…80.8F`,
  "facing East". Every reading since boot (34x, 49x) with none after a packet for another address.
- [x] **8. The track off.** The locomotive still on the track. `booster 0 off`, then at once `rcstats`; a
      minute later `rcstats` again. Between the two: "kept", "frames given to the library", the RC_DIR
      counts and "UART entries dropped" do not change, while "nothing heard" keeps growing: the DCC stream
      and its cutouts run on for the LCC cable with the main track off, and the receiver is read in every
      cutout, so this is what a sleeping bridge with a floating track gives (A4: KIN 0.49 V, both
      comparator outputs high). `presence` a few
      seconds after `booster 0 off`: 143 is gone (its exit after the 5 s timeout), and the console shows
      "143L left". Then `booster 0 on`: it enters again within a second or two.

  **2026-12-19** (the user): **passes.**

  | | Right after `booster 0 off` | A minute later |
  |---|---|---|
  | kept / discarded | 2384 / 17760 | 2384 / 17760 |
  | frames given to the library | 298 | 298 |
  | nothing heard | 37532 | 45932 (+8400 cutouts, about a minute of them) |
  | RC_DIR, each channel | KIN->KOUT 212, KOUT->KIN 86, mixed 0 | the same |
  | UART entries dropped | 0 | 0 |

  - 8400 cutouts with the bridge asleep and the locomotive on the track: not one byte, not even the brake's
    (discarded did not move: with no current there is no dip).
  - "143L left" came at once, before the first `rcstats`, not after the 5 s timeout: the tracker drops what
    it holds when the main track goes off (`presence`: "nothing tracked (the main track is off)").
  - `booster 0 on`: "143L entered" `…94.FD.80.8F`, facing East, as it stood after check 7.

### B7. Short circuits: passed 2026-12-19

**Set up**
1. The bench supply at 12 V, its limit 10 A, a 15 A fuse in its + lead. (A supply that folds back at a low
   limit hides what the driver does.)
2. Trip Current 8800 mA, Trip Time 30 ms (the default). `prot` shows both.
3. The bus: a two-conductor cable of the layout's gauge and length (19 ft of 12 AWG), in a loose loop, not on
   a spool. J1 pins 1-2 at one end, a piece of track at the other. A quarter, to drop across the rails.
4. The board and its J6 and J1 leads tied down to the bench (see "Before anything").
5. CH1 on J1 pin 1 (the track). CH2 on pin 4 of an RJ45 breakout plugged into one jack (ALT_L, the LCC
   cable's DCC). Both clips on J1 pin 3 (GND), put on with VM off. Both probes ×10, 5 V/div, 1 ms/div,
   **Normal** (the scope keeps re-triggering, so the screen shows the latest), trigger on CH1 rising
   through 6 V. Nothing to export: watch that CH2 keeps its DCC when CH1 goes flat.
6. The 5 V fan on J402.

**Checks**
- [x] **1. A derailment.** `booster 0 on`. Drop the quarter across the rails at the far end. Within about
      30 ms the track goes off, D201 lit until then. The console: "*** MAIN TRACK SHORT CIRCUIT: … the
      driver holding the current at its own limit (its fault line fell N times in 5 ms) … -- power cut",
      N about 140-175 (int_v1: 142-155). CH2 carries DCC throughout. **The fan stops** with the track. Lift
      the quarter; `booster 0 on`: "Short circuit hold lifted", the track and the fan on. Three times.

  **2026-12-19** (the user): **passes**, three trips at the far end of the 19 ft bus:

  | Trip | Fault line fell (in 5 ms) | Average | Peak | Held |
  |---|---|---|---|---|
  | 1 | 159 | 1861 mA | 2051 mA | 30 ms |
  | 2 | 158 | 1948 mA | 2195 mA | 30 ms |
  | 3 | 173 | 2004 mA | 2218 mA | 30 ms |

  Every one "this district only, nothing sent on LCC" (Trip Scope at its default), and every `booster 0 on`
  lifted the hold at once: "Short circuit hold lifted", "the retry count starts over". The chop counts are
  inside 140-175, a little above int_v1's 142-155. The amps are low, as the message says: the driver brakes
  between chops, and most readings come just after DCC edges.
- [x] **2. Turned on into it.** The quarter left on the rails, `booster 0 on`: the same trip. Three times.

  **2026-12-19** (the user): **passes**, the quarter left on the rails:

  | Trip | Fault line fell (in 5 ms) | Average | Peak | Held |
  |---|---|---|---|---|
  | 1 | 139 | 2346 mA | 2622 mA | 30 ms |
  | 2 | 152 | 2474 mA | 2622 mA | 30 ms |
  | 3 | 156 | 2515 mA | 2655 mA | 30 ms |

  Each cut at 30 ms, this district only; each `booster 0 on` lifted the hold and tripped again. The first
  count, 139, is at the range's bottom edge. The averages are higher than check 1's, likely the quarter
  lying flat across the rails from the start rather than dropped on them.
- [x] **3. SP**, the voltage on U201's sense pin during the short. Track off, and VM off while the probes
      go on (U402's lesson, after B6 check 2).
      - CH1: a ×10 probe in a holder, with its **ground spring, not the clip**. Tip on R212's pad on U201's
        side, spring on R201's GND pad. R201's GND pad is 4-7 mm from U201's pins: hold the board and the
        probe down.
      - CH2 on GP5 (Pico pin 7, or D201's cathode), clip on J1 pin 3.
      - CH1 at 200 mV/div (steps of 40 mV, the finest this scope has with a ×10 probe), CH2 at 5 V/div.
        **5 µs/div**, Single, trigger on CH2 falling through 1.5 V.
      - `booster 0 on`, then drop the quarter at the far end. Three times, exporting each (`CS2-B7-3a.csv`,
        `-3b`, `-3c`; 1.33 ms at 67 ns). Expected: CH1's lowest sample above −0.5 V, TI's limit (int_v1:
        −0.03 V). Track off and the probe lifted before anything is changed.

  **2026-12-19** (the user): **passes.** Each record holds 1.333 ms at 66.7 ns, with chops on GP5:

  | | SP lowest | SP highest | Chops in the record | GP5 low |
  |---|---|---|---|---|
  | 3a | −68 mV | +52 mV | 11 | 4.2-24.5 µs |
  | 3b | −68 mV | +52 mV | 17 | 24.4 µs each, 35 µs apart |
  | 3c | −68 mV | +52 mV | 4 | 7.7-24.4 µs |

  - SP's samples fall on four levels, −68, −28, +12 and +52 mV: the scope's 40 mV steps. The lowest, −68 mV,
    is a few samples each time, at the chops. It means somewhere around −50 to −90 mV: a sixth of TI's
    −0.5 V limit or less. int_v1 read −0.03 V, one step higher.
  - 3b shows the chop cycle cleanly: GP5 low 24.4 µs (the driver's fixed off time), then about 10 µs on,
    35 µs a cycle: about 143 in 5 ms, as checks 1 and 2 counted.
- [x] **4. A dead short at J1.** A short heavy wire across J1 pins 1-2 in the plug. `booster 0 on`: the
      track goes off within 30 ms, the console "… the driver's fault output low in …%" or the fault-line
      count. Remove the wire. VM off, then the four diode checks of A2, each about 0.5 V: red on TP206 and
      black on TP201; red on TP201 and black on C210 +; red on TP206 and black on KIN (D6's large pad); red on
      KIN and black on C210 +.

  **2026-12-19** (the user): **passes.** "*** MAIN TRACK SHORT CIRCUIT: 749 mA average (peak 1919 mA), the
  driver's fault output low in 100% of the readings, for 30 ms -- power cut", this district only. A hard
  short: the driver shuts itself down and retries rather than chopping, so the trip is on its fault line,
  not the current. The four diode checks pass (the user).
- [x] **5. No reboot.** Through 1-4 the console shows no boot banner. After every trip, one `booster 0 on`
      turns the track on.

  **2026-12-19: passes.** No banner after any trip in checks 1-4, and each of the nine trips of checks 1 and
  2 was lifted by one `booster 0 on`. The WiFi lines in check 4's log came before its trip, so not from it.
- [x] **6. The layout's supply.** The same shorts on the supply the layout will use, at 15 V.
      1. VM off. The bench supply's leads off J6; the layout's 15 V supply on, + to J6 pin 1, − to J6 pin 2.
         The scope as in the set-up (CH1 J1 pin 1, CH2 the RJ45 breakout's pin 4, clips on J1 pin 3).
      2. VM on. `mcur`: the supply reading about 15 V.
      3. Check 1 again, three times: `booster 0 on`, drop the quarter at the far end of the bus. Each trip
         within 30 ms, the fault line falling about 140-175 times in 5 ms; CH2 keeps its DCC; lift the
         quarter and `booster 0 on` turns the track on.
      4. Check 2 again, three times: the quarter left on the rails, `booster 0 on`: the same trip each time.
      5. Check 4 again, once: the heavy wire across J1 pins 1-2, `booster 0 on`: the trip within 30 ms, "the
         driver's fault output low in …%". Remove the wire. VM off, and the four diode checks of check 4.
      6. Through all of it, no boot banner.

  **2026-12-19** (the user), the layout's supply, `mcur` 14.89 V:

  | Check | Trips | Fault line | Average | Peak |
  |---|---|---|---|---|
  | 1 and 2 (six trips) | 30 ms each | fell 158, 159, 159, 173, 167, 172 times in 5 ms | 1832-1993 mA | 2108-2260 mA |
  | 4 (the wire at J1) | 30 ms | low in 93% of the readings | 1179 mA | 2422 mA |

  Every trip this district only, every hold lifted by one `booster 0 on`, no boot banner. The chop counts
  match 12 V's (139-173). The four diode checks after the wire pass (the user). **Passes.**

### B8. 8 A for 40 minutes: passed 2026-12-19

Run as int_v1's was, so the two boards' figures compare. v2's copper at D5 and D6 differs: KOUT (D5's tab) has
about twice int_v1's area, KIN (D6's tab) about half.

int_v1 was taped flat to a mat. int_v2 cannot be: its Pico is mounted underneath, so it stands on its
standoffs. To compare with int_v1, the hot area's back gets the insulation int_v1's mat gave it: a pad
of foam taped to the back of the board under the bridge (the user, 2026-12-19). The Pico is at the other
end, so it stays clear. The board in its case will have air under it and the fan, so it runs cooler than
this.

**Set up**
1. The board on its standoffs, tied down so the leads cannot pull it over. Foam taped flat against its
   back, under D5, D6, the four FETs, U201 and R201, and clear of the Pico.
   - **Non-conductive foam only:** packing foam, not the black or pink anti-static kind, which conducts and
     would short the through-hole pins on the back.
   - It must not melt at 80-100 °C: after the run, look for a dent or a shine where it touched.
   - Note the room's temperature. The load's plate and its fan (item 3) to one side, blowing away from the
     board, so only the room's air reaches it.
2. The bench supply, limit 10 A, the 15 A fuse in its + lead (after B7 check 6, VM off and the layout's
   supply off J6 first). Trip Current 8800 mA.
3. The 1.5 Ω load (four 6 Ω in parallel) across J1 pins 1-2, on the plate with its fan running. **No fan
   on J402 for this first run.**
4. The thermocouple bead on D5's large pad (its cathode), with thermal paste, taped, under a wad of paper
   towel for a slight pressure. Leave it there: a bead held by hand reads its contact more than the part.
5. `booster 0 on`, then raise VM until `mcur`'s main average reads about 8000 mA (near 13.5 V). Note the
   time: the minutes below count from here.

**2026-12-19, the run** (the user): the room 69 °F (20.6 °C) by its thermostat; foam under the bridge.

| Minutes | Main average | D5 | Notes |
|---|---|---|---|
| 0 | 8000 mA | 24 °C | started |
| 5 | | 71 °C | |
| 10 | 8053 mA | 73 °C | nFAULT low 0, chops 0 |
| 13 | | 73 °C | two readings alike, taken as settled (check 2); it was not, below |

Check 3, a minute on each part (int_v1's figure in brackets):

| Part | int_v2 | int_v1 |
|---|---|---|
| D5 (KOUT) | 73 °C at 13 minutes, **83 °C** at the end | 80 °C |
| D6 (KIN) | **90 °C** | 77 °C |
| The four FETs | 68, 58, 60, 59 °C | up to 56 °C |
| U201 | 58 °C | 55 °C |
| R201 | 70 °C | 66 °C |
| FB401 | 48 °C | not taken |
| U401 | 37 °C | not taken |
| IC301 | 37 °C | not taken |
| Q1 | 51 °C | not taken |
| J1 | 42 °C | not taken |
| J6 | 50 °C | not taken |
| F1/F2 | 32 °C | not taken |
| The board, in the hot area | 65 °C | 53 °C |
| D6 again, after the others | 83 °C | |

| Minutes | Main average | D5 | Notes |
|---|---|---|---|
| 37 | 8098 mA | | `mcur` still reads (check 4) |
| end | | 83 °C | the bead back on D5 (the user) |

- **D5 did not settle at 13 minutes.** It went on to 83 °C as the board around it warmed (the board 65 °C):
  two readings alike 3 minutes apart did not show a creep that slow. Next time, take D5 every 5 minutes to
  the end, and call it settled only when it has not moved for 10.
- **D5 and D6 end alike, 83 °C each**, with D6 read once at 90 °C on the way. The bead's contact varies by
  several degrees from one placing to the next, so these readings cannot show whether KIN's halved copper
  makes D6 hotter than D5. Against int_v1 (80 and 77 °C, on a mat) both read 3-6 °C higher, under a foam
  that may hold more heat in.
- 83-90 °C is under this check's 100 °C stop, and far under the SS10P4's 150 °C junction limit (about 2 W
  each at 8 A: half the time each at about 0.5 V; the junction a few °C above the pad).
- The fan run (check 5) and the case are what decide.
- The board itself reads 12 °C above int_v1's, as the FETs do, while U201 and R201 read only 3-4 °C
  above: most likely the foam holding the hot area's back in more than the mat did.
- J6, the supply's plug (a Phoenix MSTBA 2,5/2-G-5,08 header, 12 A), carries the supply's 8-9 A at 50 °C,
  partly the board's heat: well inside its rating. F1/F2 carry nothing here and stay at 32 °C.

**Checks**
- [x] **1. Steady.** `mcur` every 5 minutes: the average near 8000 mA, "nFAULT low 0", "chops 0". Note the
      time, `mcur`'s main line, the offset and D5's temperature each time.
- [x] **2. D5 settles.** Every 2-3 minutes until two readings agree within 1-2 °C (int_v1: 80 °C, about 25
      minutes in). **Above 100 °C: `booster 0 off` and stop.**
- [x] **3. The rest.** Once D5 has settled, tape the bead to each for a minute, in turn, and note it: D6, the
      four FETs, U201, R201, then FB401, U401, IC301, Q1, J1, J6, F1/F2 (they should be cold), and the board
      in the hot area. int_v1: D6 77 °C, FETs up to 56 °C, U201 55 °C, R201 66 °C, board 53 °C.
- [x] **4. Past 36 minutes**: `mcur` still reads (not "no readings").
- [x] `booster 0 off`.
- [x] **5. Optional, with the fan** (the user chose to run it, 2026-12-19). It shows what the cover's lid
      fan buys, and where to put it: the cover's fan placement has waited on an 8 A fan test.
      1. Everything as in the run without the fan: the foam under the bridge, the load's fan blowing away,
         the bead on D5's large pad under its paper towel. The bead stays on D5 until D5 has settled.
      2. The 40 mm fan plugged into J402, held flat **13 mm above D5 and D6, centred between them, blowing
         down** (where the cover's lid fan would be), fixed in place, not by hand. J402 runs only while the
         main track is on.
      3. `booster 0 on`, VM up until `mcur`'s main average reads about 8000 mA. Note the time. (D5 still warm
         from the last run only shortens the wait.)
      4. D5 every 5 minutes, with `mcur`'s main line. Settled when it has not moved more than 1-2 °C in 10
         minutes.
      5. Then 2-3 minutes each, not 1: D6, the four FETs, U201, R201, the board in the hot area. Then back on
         D5 for 3 minutes.
      6. Optional, 5b: the fan moved 12-13 mm toward the LCC jacks' edge, the cover's other position, which
         uncovers D101/D102/D201. D5 again until settled, then D6.
      7. `booster 0 off`.

  **2026-12-19, the fan run** (the user): the fan 13 mm above D5/D6, blowing down; the foam left on.

  | Minutes | Main average | D5 | D6 | Notes |
  |---|---|---|---|---|
  | 0 | 8077 mA | | | started |
  | 5 | | 49 °C | 49 °C | settling |
  | 10 | 8068 mA | 57 °C | | still rising |
  | 15 | 8067 mA | 51 °C | 53 °C | D5 below the 10-minute reading: the bead's contact |
  | 20 | 8077 mA | 51 °C | 52 °C | |
  | 25 | 8093 mA | 52 °C | 52 °C | settled: within 1 °C from 15 to 25 minutes |

  | Part | With the fan | Without (this board) |
  |---|---|---|
  | D5, D6 | 52, 52 °C | 83, 83-90 °C |
  | The four FETs | 30-33 °C | 58-68 °C |
  | U201 | 29 °C | 58 °C |
  | R201 | 35 °C | 70 °C |
  | The board, in the hot area | 31 °C | 65 °C |
  | D5, 3 minutes at the end | 50 °C | |

  **5a passes.** The fan centred over D5/D6 takes them from the low 80s to about 51 °C at 8 A, and every
  part around the bridge to within 15 °C of the room. For the cover: a 40 mm fan over D5/D6 is ample.
  5b, the fan moved toward the LCC jacks: skipped (the user, 2026-12-19).

### B9. 24 V: passed 2026-12-19

What is new: **C210 is an electrolytic** (SamYoung, about 250 mΩ ESR) where int_v1 had the KEMET polymer,
so the derailment checks watch VM again.

**Set up**
1. The bench supply at **24 V, never more** (C1 and C2 are 35 V parts). Its limit 10 A, the 15 A fuse in its
   + lead. Trip Current 8800 mA, Trip Time 30 ms: `prot` shows both.
2. Scope probes at ×10. CH1 on J1 pin 1, CH2 on J1 pin 2, both clips on J1 pin 3: on short stiff wire
   stubs, bent into hooks, screwed into J1's plug beside each lead. Put them on, and move them, with VM off.
   DC, **10 V/div** (5 V/div clips at about 24.3 V); one step is then about 0.4 V. Math CH1 − CH2.
3. At hand: one 6 Ω on the plate with its fan; the bus and the quarter (B7). B8's foam and fan can come off:
   nothing here runs long enough to heat the board.

**Checks**
- [x] **1. No load, the edges.** Nothing on J1 but the probes. `booster 0 on`. **5 µs/div** (1.33 ms at
      67 ns, rising and falling edges both), Single, trigger on CH1 rising through 12 V. Two captures,
      `CS2-B9-1a.csv` and `-1b`. Expected: −80 % to +80 % in about 0.5-0.6 µs (int_v1: 0.51-0.60 µs), one
      zero crossing, each rail between about −1 V and 25 V against GND. `booster 0 off`.

  **2026-12-19** (the user): **passes.** Both records 1.667 ms at 83 ns (the 12 MS/s rate); 1b holds a
  cutout (428 µs, CH1 − CH2 within ±1.1 V of zero, braked).

  | | 1a | 1b |
  |---|---|---|
  | Edges | 29, 58 µs apart | 23 |
  | Rising, −80 % to +80 % | 0.40-0.46 µs | 0.41-0.50 µs; 0.72-0.75 µs for the first after the cutout |
  | Falling, +80 % to −80 % | 0.41-0.44 µs | 0.41-0.46 µs |
  | Zero crossings per edge | 1 each | 1 each |
  | Past the level, within 5 µs | 0-0.81 V | 0-0.40 V |
  | CH1, CH2 against GND | −0.48 to 25.38 V, −0.39 to 24.66 V | the same |

  - Faster than int_v1's 0.51-0.60 µs, and clean: one crossing, under 1 V past the level.
  - The first rising edge after the cutout is the slow one, 0.72-0.75 µs, 7 µs after the drive returns
    (one sample is 83 ns): most likely the high side's gate drive after 428 µs braked. Still well inside a
    bit's tolerance.
  - The rails read up to 25.4 V on a 24 V supply: the scope reads about 4 % high at 10 V/div (B3's meter
    put the supply at 23.98 V), and the steps are 0.4 V.
- [x] **2. 6 Ω.** The 6 Ω across J1 pins 1-2, the probes still on. About 4 A and 96 W in the load: a minute
      or two at a time. `booster 0 on`. `mcur`: the average about 3900 mA, "nFAULT low 0, chops 0". Two
      captures as in check 1, `CS2-B9-2a.csv` and `-2b`. Expected: each rail between about −1.5 V and 26 V.
      int_v1 saw each edge float and ring at about 2.4 MHz for about 1 µs here, crossing zero 5-7 times; note
      whether v2's layout does the same. `booster 0 off`, the load off.

  **2026-12-19** (the user): `CS2-B9-2a.csv` and `-2b` (1.667 ms at 83 ns; 2a holds a cutout, 430 µs).
  **v2's layout does the same as int_v1's.**
  - Every edge swings to the new level in 0.46-0.52 µs, falls back to near zero at once, and rings: 5 or 7
    zero crossings over 0.9-1.3 µs, then settles to the level within about another 0.5 µs. The ring's
    half-periods are 2-3 samples (0.17 µs median), so its frequency reads 2.4-3 MHz at this sample rate:
    int_v1's 2.4 MHz, as far as this scope can tell.
  - The first edge after the cutout rings less (one swing to 8 V) and reaches its level about 2 µs after
    leaving the old one.
  - CH1 −0.88 to 25.38 V, CH2 −0.79 to 24.26 V against GND: inside −1.5 to 26 V.
  - `mcur`: 3779 mA average (peak 3960), "nFAULT low 0, chops 0"; VM 23.60 V under the load, the track
    estimated at 23.09 V, which into 6 Ω is 3.85 A. **Passes.**

  The snubbers R210/C212 and R211/C213 stay unfitted, as on int_v1, where the ring left one short dip at the
  bus's far end and no decoder minded it on the layout; 6b shows the far end here if wanted, and the layout
  runs at 15 V.
- [x] **3. A derailment, with VM watched.** The bus on J1 pins 1-2. Move CH1: tip on C210 +, clip on J1 pin
      3. 10 V/div, DC, 10 µs/div, **Normal**, trigger on CH1 rising through 27 V. `booster 0 on`, then drop
      the quarter at the far end: a trip on the count (int_v1: 159-160 falls in 5 ms). If the scope
      triggers, export it: **VM's peak must stay under 35 V.** No trigger: VM stayed under 27 V. Lift the
      quarter, `booster 0 on`. Three times.

  **2026-12-19** (the user): **passes.** Three trips on the count, 158-160 falls in 5 ms (int_v1: 159-160),
  and the scope never triggered: VM stayed under 27 V each time, with C210 the electrolytic.
- [x] **4. Turned on into it.** The quarter left on, `booster 0 on`: the same trip and the same watch on VM.
      Three times. Then lift the quarter.

  **2026-12-19** (the user): **passes.** Three trips at 157-160 falls in 5 ms, and no trigger: VM under 27 V.
- [x] **5. SP at 24 V**, set up as B7's check 3 (the spring-ground probe on R212, CH2 on GP5, 200 mV/div and
      5 V/div, 5 µs/div, Single, trigger on CH2 falling through 1.5 V; written out below). `booster 0 on`,
      drop the quarter.
      Three times, exported (`CS2-B9-5a.csv` to `-5c`). Lowest sample above −0.5 V (int_v1: −0.03 to −0.07 V).
      - VM off while the probes go on. CH1: a ×10 probe in a holder, with its **ground spring, not the clip**:
        tip on R212's pad on U201's side, spring on R201's GND pad (4-7 mm from U201's pins: hold the board
        and the probe down). CH2 on GP5 (Pico pin 7, or D201's cathode), ×10, clip on J1 pin 3.
      - Track off and the probe lifted before anything is changed.

  **2026-12-19** (the user): **passes.** 1.667 ms at 83 ns each, the chops on GP5 throughout:

  | | SP lowest | SP highest | Chops in the record | Cycle (median) |
  |---|---|---|---|---|
  | 5a | −68 mV (10 samples) | +52 mV | 40 | 28.0 µs |
  | 5b | −28 mV | +52 mV | 36 | 30.3 µs |
  | 5c | −28 mV | +52 mV | 58 | 30.0 µs |

  The same 40 mV levels as at 12 V (B7 check 3), at most one step lower than int_v1's −0.03 to −0.07 V:
  well inside −0.5 V. GP5 is low for the driver's 24.4 µs off time each cycle; the on time is shorter
  than at 12 V (cycles of 28-30 µs against 35 µs), as the current climbs back to the limit faster.
- [ ] **6. Optional, the bus with nothing at its far end.** The quarter off. CH1 and CH2 back on J1 pins 1
      and 2, clips on J1 pin 3, 10 V/div. `booster 0 on`. Two captures as in check 1 (`CS2-B9-6a.csv`,
      `-6b`): how far CH1 − CH2 rings past its level and for how long; a second zero crossing at an edge is a
      finding (int_v1: one crossing, no ring). `booster 0 off`.
- [ ] **6b. Optional, the 6 Ω at the bus's far end**, as a decoder there sees it. The probes at the far end:
      CH1 on the rail from J1 pin 1, CH2 on the other, both clips on a wire run back from J1 pin 3. A minute
      or two. `booster 0 on`, the same two captures (`CS2-B9-6b-1.csv`, `-2`): the zero crossings per edge
      and the dip back toward the old side (int_v1: one short dip, at most 1.3 V past zero). `booster 0 off`,
      the load off. The layout runs at 15 V, so 6 and 6b are for the record.

  **2026-12-19: 6 and 6b skipped** (the user). The loaded ring at J1 matches int_v1's (check 2), whose far
  end showed one short dip that no decoder minded, and the layout runs at 15 V.
- [x] **7. No reboot** through all of it, and each trip cleared by one `booster 0 on`.

  **2026-12-19** (the user): **passes**, no boot banner through B9, and every trip cleared by one
  `booster 0 on`.

## Part C: what only this board can check

### C1. The repeater, with F1/F2 (Phase 8): passed 2026-12-20

**Set up**
1. VM 12 V, limit 1 A. The main track off: the jacks carry DCC whether it is on or off.
2. An RJ45 breakout in one jack. ALT_L is pin 4, ALT_H pin 5. Both are bridge outputs (U1): tips only.
3. CH1 on pin 4, CH2 on pin 5, both clips on GND (TP206 or J1 pin 3), put on with VM off (after B9, the
   supply back down from 24 V to 12 V). Both probes ×10, 5 V/div. Math CH1 − CH2.
4. A 100 Ω load for pins 4-5: two of B5's 47 Ω strings in parallel (94 Ω).

**Checks**
- [x] **1. No load.** A long record, **10 ms/div** (200 ms at 10 µs a sample), Single, trigger on CH1 falling
      through 6 V, `CS2-C1-1.csv`: ±12 V, some 28 cutouts. Then **5 µs/div** (1.33 ms at 67 ns), Single,
      trigger on CH1 rising through 6 V, `CS2-C1-1a.csv`: '1' halves 57.8-58.2 µs, '0' halves 115-117 µs.

  **2026-12-19** (the user): **passes.**
  - `CS2-C1-1.csv` (200 ms at 10 µs): CH1 − CH2 at +12.33 / −12.06 V; **27 cutouts**, 420-440 µs each, from
    about 40 µs to 460-480 µs after the last edge (to the nearest 10 µs: the main track's, B6 check 3, runs
    28-464 µs). '1' halves 56-60 µs and '0' halves 114-118 µs, as closely as 10 µs samples can time a
    0.3 µs edge.
  - `CS2-C1-1a.csv` (1.33 ms at 67 ns) caught the end of a cutout and the preamble after it: 17 edges,
    **'1' halves 57.83-58.17 µs**, edges 0.27-0.33 µs from −80 % to +80 %, levels +12.43 / −12.01 V. In the
    cutout both pins within −0.18 to +0.13 V of GND (braked). No '0' bit in it: the long record's stand.
- [x] **2. Into 100 Ω**, the load across pins 4-5, the probes still on. A long record as in check 1,
      `CS2-C1-2a.csv`: about ±11.2 V at 12 V (int_v1: +11.58 / −11.21 V; F1 and F2 add about 1.6 Ω to the
      loop). Then at the lowest VM the layout will use, `CS2-C1-2b.csv`: S-9.1.2 asks at least ±8.5 V, which
      now needs VM of 9.0 V or more with the PTCs cold (int_v1 read 8.60 / 8.28 V at about 9 V without them).

  **2026-12-19** (the user): **passes at 12 V**; at 9 V one half is 0.12 V short of S-9.1.2.

  | | VM | CH1 − CH2 | ALT_L high | ALT_H high | int_v1, no PTCs |
  |---|---|---|---|---|---|
  | 2a | 12 V | +11.62 / −11.22 V | 11.85 V | 11.55 V | +11.58 / −11.21 V |
  | 2b | 9 V | +8.63 / −8.38 V | 8.84 V | 8.66 V | +8.60 / −8.28 V at about 9 V |

  - F1 and F2 change nothing this scope can see: both halves within 0.1 V of int_v1's at each VM.
  - At 9 V the + half meets ±8.5 V and the − half misses it by 0.12 V, as int_v1's did by 0.22 V. Both halves
    reach 8.5 V from about 9.2 V of VM. CH1 reads about 0.3 V higher than CH2 at 12 V (B9: this scope reads
    a few % high), so the true figures may be a little lower: call the floor 9.5 V.
  - It does not bear on the layout: it runs at 15 V, and C2's injection needs 15 V too (at 12 V U402 runs
    out of headroom).
  - **2026-12-20, from check 4's recovery (`CS2-C1-4c.csv`, the channels swapped):** the difference between
    the halves is the scope's, not the pins'. CH1 reads about 3 % above CH2, and the pins are within 0.05 V
    of each other. At 9 V both pins are near 8.5 V, and if CH2 is the truer channel (B9: about 1 % high),
    both are a little under it. The 9.5 V floor stands.
- [x] **3. The cutout at the jack**, in the same captures: each pin within about 0.05 V of GND, from about
      27 µs to 455 µs after the last edge.

  **2026-12-19:** **passes**, from checks 1 and 2's long records (10 µs samples, interpolated through half
  the level):

  | | Cutouts | From (after the last edge) | To | Pins inside |
  |---|---|---|---|---|
  | 1, no load, 12 V | 27 | 25.3-29.4 µs | 453.8-469.3 µs | −0.18 to +0.13 V (1a) |
  | 2a, 100 Ω, 12 V | 27 | 26.4-29.4 µs | 454.8-469.2 µs | −0.10 to +0.01 V |
  | 2b, 100 Ω, 9 V | 26 | 25.2-29.4 µs | 454.2-469.3 µs | −0.07 to +0.03 V |

  Braked under load as without it: both pins within 0.1 V of GND under the load, which is int_v1's 0.05 V
  as closely as this scope reads at 5 V/div. The end varies by 15 µs with where the next bit's first edge
  falls.
- [x] **4. A held short at the jack: F1/F2 trip.** This is what the PTCs are for. On int_v1 a short here was
      never held: R7 and R8 took about 2.7 W each against their 1 W.
  1. VM 12 V, the 100 Ω off, the main track off. A thermocouple bead on R7.
  2. CH1 on R7's pad on U1's side, CH2 on RJ45 pin 4 (ALT_L), both clips on TP206, 5 V/div. A long record
     long enough for the whole hold: **500 ms/div** (10 s at 0.5 ms a sample), Single, trigger on CH2 falling
     through 6 V. At this rate the scope averages each point over its 0.5 ms, so the DCC shows only as its
     average: about 5.7 V on each pin at 12 V, with or without a load. The short lowers it (U1's off-time
     holds both pins low), and the trip brings it back (corrected 2026-12-20, after 4a: this said the
     average falls away at the trip).
  3. Press Single, then a wire across the breakout's pins 4-5. **Hold it for up to 10 s**, then lift it.
     Export `CS2-C1-4a.csv`. Expect U1 to chop at first (int_v1: pulses of 5-6 V across R7, about 21 % of
     the time), then F1 or F2 to trip within seconds. Only one trips: it stops the loop's current, and both
     pins then follow the side still connected, so the average returns to its normal level (this said ALT_L
     falls to near 0 V: it does not, with the wire across the pins). Note R7's highest temperature. **R7
     over 100 °C, or no trip after 10 s: lift the wire.**
  4. **The same at 24 V**, `CS2-C1-4b.csv`. Expect a faster trip, well under a second (the CHANGELOG: 1.4 A
     RMS in the PTCs, 3.5 times their trip current, against 2.1 times at 9 V).
     - VM off. Set the supply to 24 V, then VM on. The probes stay where they are, at **10 V/div**.
     - **500 ms/div**, Single, trigger on CH2 falling through **12 V**. The normal average at 24 V is about
       11.3 V, and the chopping's never reaches 12 V, so a trigger comes only from normal DCC or the trip.
     - Press Single, **count three, then the wire**: the trigger should come before the touch, so the record
       holds the touch, the chopping and the trip, and the trip's time can be read. Hold the wire for up to
       10 s. **R7 over 100 °C, or no trip after 10 s: lift the wire.**
  5. **The recovery, once, after both shorts.** VM off, back to 12 V. Move CH1 to pin 5 (ALT_H), keeping its
     clip on TP206, and put the 100 Ω across pins 4-5. VM on, and wait a minute for the PTC to cool. Then a
     long record as in check 1, at 5 V/div: **10 ms/div** (200 ms at 10 µs), Single, trigger on CH2 falling
     through 6 V, `CS2-C1-4c.csv`. Expected about check 2a's +11.62 / −11.22 V (CH2 − CH1 now, since the
     channels are swapped). The console shows no boot banner after either short.

  **2026-12-20** (the user): **4a, at 12 V, passes.** R7 reached **30 °C**.

  | `CS2-C1-4a.csv` (10 s at 0.5 ms) | CH1, U1's side of R7 | CH2, pin 4 |
  |---|---|---|
  | 0-0.5 s | 2.6-2.9 V | 2.5-2.9 V |
  | 0.5-1.0 s | rising to 4.2 V | rising to 4.3 V |
  | 0.96-1.06 s | rising to 5.8 V | rising to 5.7 V |
  | 1.06-10 s, to the record's end | 5.78-5.80 V | 5.64-5.71 V |

  - The record opens with the short already on: U1 chopping, and the average less than half its normal
    level. It rises for a second as the PTC warms and passes less current, so U1 drives for more of the
    time. From **0.96 s it climbs to the normal level in about 0.1 s: the trip.** It stays there to the
    record's end, about 9 s more with the wire still on.
  - Why a trip, and not the current settling just under U1's limit: U1 stops chopping below about 0.48 A
    (the CHANGELOG's 476 mA), which is still above the PTC's 0.4 A trip current. A PTC does not settle
    there; it goes on heating until it switches, and a climb over 0.1 s is the switch. Tripped, it passes
    about 65 mA at 12 V (its 0.8 W over VM). R7's 30 °C agrees: about 10 mW in it after the trip.
  - The touch is not in the record, so the hold before the trip was a second or more. The trigger came at
    the trip, the first crossing of 6 V after the chopping began.
  - CH1 − CH2 averages +0.1 V throughout, which is the two channels' own calibration difference (B9: CH1
    reads about 3 % high, CH2 1 %). An average cannot show the drop across R7 and F1, because the DCC's
    two halves cancel in it. Which PTC tripped does not show either, and does not matter.

  **2026-12-20** (the user): **4b, at 24 V, passes.** The trip came **0.36 s** after the touch, and R7
  again reached **30 °C**.

  | `CS2-C1-4b.csv` (10 s at 0.5 ms) | CH1, U1's side of R7 | CH2, pin 4 |
  |---|---|---|
  | 0-2.15 s, before the touch | 11.89-11.92 V | 11.61-11.64 V |
  | 2.15 s, the touch | 2.8 V within 10 ms | 2.6 V within 10 ms |
  | 2.16-2.49 s, U1 chopping | rising to 5.0 V | rising to 4.8 V |
  | 2.49-2.53 s | climbs to the normal level in about 40 ms: **the trip** | |
  | 2.75-10 s, to the record's end | 11.88-11.92 V | 11.52-11.61 V |

  - Counting three first worked: the trigger came from the normal DCC, so the touch is in the record.
  - At the touch the average falls to 23 % of its normal level, about int_v1's 21 % at 12 V without
    PTCs, and rises to 41 % as the PTC warms. At 12 V (4a) it ran 44 % to 76 %. Then the switch, in
    under half 4a's second or more: well under a second, as the CHANGELOG expected, since 24 V drives
    more current through the cold PTC.
  - With the wire still on, the average stays at the level it had before the touch for the 7.5 s that
    follow: tripped, the PTC passes about 30 mA at 24 V.

  **2026-12-20** (the user): **the recovery passes, and with it check 4.** No boot banner after either
  short.
  - `CS2-C1-4c.csv` (200 ms at 10 µs, 12 V, 100 Ω, CH1 now on ALT_H): CH1 − CH2 at **+11.57 / −11.27 V**,
    against check 2a's +11.62 / −11.22 V. 27 cutouts of 420-430 µs, both pins within −0.12 to +0.07 V of GND
    in them.
  - **Swapping the channels shows check 2's 0.4 V between the halves is the scope's.** The higher half
    stayed with CH1, not with a pin: ALT_L reads 11.62 V on CH1 and 11.27 V on CH2, ALT_H 11.57 V on CH1
    and 11.22 V on CH2. So CH1 reads about 0.35 V (3 %) above CH2, and the two pins are within 0.05 V of
    each other.
- [x] **5. The bleed.** VM off: a meter across pins 4-5, about 10 kΩ (R11).
      **2026-12-20** (the user): **9.98 kΩ**, as int_v1's.
- [x] **6. The label** on the silkscreen by J301: "Full Scale Power Station Interface / about 200 mA,
      externally powered / LCC pin 5 ALT_H = A, pin 4 ALT_L = B", legible.
      **2026-12-20** (the user): legible. **C1 passes.**

### C2. LCC: passed 2026-12-20

**Set up**
1. An LCC cable from one jack to another node, the bus terminated at both ends. int_v1 off the bus: the two
   stations must never share one.
2. VM 12 V. JMRI on the PC by WiFi (USB on the bench only).

**Checks**
- [x] **1. JMRI sees the node.** SNIP "Gamble", "LCC Command Station", hardware version **"int_v2"**. Its CDI
      opens.
- [x] **2. A setting both ways.** Change one in JMRI and save: the web page shows it. Change one on the web
      page: JMRI reads it back.
- [x] **3. JMRI's programmer** (service mode), a locomotive on J2: read CV 1 and CV 8, write a value it
      already has. With the main track off, then on.
- [x] **4. Injection.** **VM 15 V** (at 12 V U402 runs out of headroom: int_v1 read 11.62 V). Shunt on J303:
      12 V (11.8-12.2) on pin 8 of both jacks against pin 7, D304 lit, and a node with no supply of its own
      powered from the cable. VM 24 V and J401 on 1-2: 14.5 V. J401 off, J303 off, VM back to 12 V.
- [x] **5. Under load.** The 1.5 Ω at 8 A for a few minutes while JMRI reads the CDI. No "CAN: nothing has
      left for … ms" line (the driver's report when no node acknowledges its frames), no boot banner, and
      JMRI's CDI read finishes without a timeout. This is the first CAN run on Y301, the 3225 crystal with
      18 pF capacitors.

  **2026-12-20** (the user): **C2 passes**, all five checks, each as written above. Check 5 was the first CAN
  run on Y301 under load, and the bus ran without a fault.
  - Check 4's readings at pin 8: **11.64 V** at the 12 V setting, then **14.59 V and 14.60 V** with J401 on
    1-2 at VM 24 V (14.5 V expected; A3 read 14.5 V on the first U402).
  - **11.64 V is under 11.8-12.2.** It is int_v1's 11.62 V almost exactly, and that was read at VM 12 V, with
    U402 out of headroom. On this board A3 read 11.5 V at VM 12 V and 12.0 V at VM 15 V, on the first U402.
    The 15 V setting reads right on the new U402, so its reference is not low. **VM was 12 V** (the user):
    U402 out of headroom, as on int_v1, not a fault.
  - The 12 V setting on the new U402 at VM 15 V, which A3 and A5 read only on the first one: **12.15 V** at
    pin 8 against pin 7 (11.8-12.2; the first U402 read 12.0 V at INJ_OUT). Check 4 is complete.

### C3. Display: passed 2026-12-20

The 7" panel has been on J311 and running since 2026-12-18. To change panels: VM off, slide J311's actuator
open, change the flat cable with its contacts facing the same way as the 7"'s, slide the actuator closed.
J312 to the panel's supply. JP334 stays open.

- [x] **1. The 7" panel.** The pages draw, touch works. Upright with the cable on the right (as the 7-inch
      case holds it). If a panel's backlight stays dark: VM off, bridge JP334 **1-2** (never 2-3: that is
      gp15, RC_DIR).
- [x] **2. The 10.1" panel**: the same.
- [x] **3. Reset.** The panel starts at every boot and after `reboot`. There is no LED on GP14 now: Pico pin
      19 reads 3.3 V once booted.
- [x] **4. Headless.** VM off, the flat cable out, VM on: the station gives up on the panel after about 3 s
      and runs on (console, LCC, the web page's Screen tab). Cable back in, VM off first.
- [x] **5. No interference.** The display on, the main track at 8 A (the 1.5 Ω), CV reads from the Program
      page: every read answers, no touches by themselves, no redraw errors (B5's check 5, now with the panel
      watched).
- [x] **6. A touch at boot.** The panel takes no touch until it has seen the glass clear, so a finger held
      from boot does nothing. A finger on the Status page's [Track Power] through a `reboot`: the track stays
      off. Lift, tap: on. Tap: off.

  **2026-12-20** (the user): **C3 passes**, all six checks as written: both panels draw and take touch,
  the panel starts at every boot and after `reboot`, the station runs on headless, no false reads or touches
  at 8 A, and a finger held through a `reboot` leaves the track off.

### C4. WiFi: passed 2026-12-20

- [x] **1. Joins** (`wifi ssid`, `wifi pass`, `wifi on`, or the Settings page): `wifi` connected, an address;
      `net` shows the link. The Pico's antenna sits in the board's keep-out on the back.
- [x] **2. Near the power stage.** From the PC, `ping -t <the station's address>`: no lost replies, times
      alike with the track off and with the main track at 8 A (int_v1: none lost either way, average 7 ms).

  **2026-12-20** (the user): **check 1 passes** (`wifi off`, `wifi on`: connected again, an address, `net`
  shows the link).

  Check 2, first runs, `ping -n 100` each:

  | | Lost | Median | Mean | 90 % under | Max |
  |---|---|---|---|---|---|
  | Track off | 0 | 5 ms | 9.3 ms | 24 ms | 69 ms (887 ms on the first ping, left out) |
  | Track off, pings 2-50 | 0 | 4 ms | 5.9 ms | 11 ms | 28 ms |
  | Track off, pings 51-100 | 0 | 7.5 ms | 12.6 ms | 28 ms | 69 ms |
  | Main track at 8 A | **2** | 14 ms | 17.1 ms | 37 ms | 124 ms |

  - The two lost came together, pings 10 and 13, with 124 ms and 104 ms between them, then none in the 87
    that followed.
  - The track-off run's second half was twice as slow as its first with nothing changed on the board, so the
    network's own load moves these figures as much as the track might. The first ping's 887 ms is the
    address lookup or the WiFi chip waking, at the start of any run.
  - Not decided by one run each: repeated longer, 8 A first and then off.

  Check 2, repeated, `ping -n 200` each, 8 A first:

  | | Lost | Mean | Max |
  |---|---|---|---|
  | Main track at 8 A | 4 (the first two, then pings 113 and 130) | 16 ms | 125 ms |
  | Track off, right after | 1 (ping 157) | 14 ms | 75 ms |

  **Check 2 passes:** replies were lost with the track off too, so the losses are the network's.
  - The first two at 8 A are the start of a run, as the first run's 887 ms first reply was (the address
    lookup or the WiFi chip waking). Leaving out each run's start, the two 8 A runs lost 4 of 298 and the two
    track-off runs 1 of 299. With counts this small that difference is within chance.
  - Each loss at 8 A was followed by a reply of about 100-125 ms, the one with the track off by 41 ms.
  - Mean times 14-17 ms either way today, against int_v1's 7 ms. Today's network was slower with the track
    off too (the first run's halves: 5.9 ms and 12.6 ms).
  - C5 runs JMRI over WiFi on the layout for longer, with the track loaded, and will show whether a link
    that loses one ping in a hundred matters to it.
- [x] **3. The web page**: a setting saved; a firmware update from the page while DCC runs. It needs an int_v2
      image built apart from the running one, so that its CRC differs (in `build/fw_test/`, not in git; ask
      for one). After its reboot the banner's CRC is the new image's.
      Made 2026-12-20: `build/fw_test/int_v2_c4_upload.bin`, the running source rebuilt for a new build time,
      742,040 bytes, **CRC ec32b14a** (the running image is 19cec1e4).
      **2026-12-20** (the user): **passes.** A setting saved and kept through a reload; the update taken from
      the page with the main track on, and after its reboot the banner's CRC is **ec32b14a**.
- [x] **4. A wrong image refused.** An int_v1 image through the web page's update: refused, naming another
      board. The station runs on, unchanged. The image: `build/fw_test/int_v1_c4_upload.bin` (int_v1's own C4
      image, board=cs-int-v1).
      **2026-12-20** (the user): **passes.** The page refused it, naming cs-int-v1; the station ran on, on
      ec32b14a.
- [x] **5. JMRI's data**: the Status page's [Roster] reads the roster; the Turnouts page lists JMRI's LCC
      turnouts and throws one.
      **2026-12-20** (the user): **passes.** The roster read, and a turnout thrown from the Turnouts page.
- [x] **6. JMRI's Download Firmware** with an int_v2 image: it takes, and the banner's CRC is the new one's.
      The image: `build/int_v2/LCC_RPiPico_CommandStation.ino.bin`, the image from before check 3, so the
      station ends on **CRC 19cec1e4** again.
      **2026-12-20** (the user): **passes.** After its reboot the banner's CRC is **19cec1e4**, the image
      from before check 3. **C4 passes.**

### C5. Layout run: passed 2026-12-20

**Set up**
1. On the layout, with its own supply and JMRI. int_v1 off the bus.
2. **Two districts.** One block split in two with **both rails gapped** between the halves. This station's J1
   feeds one half, the Booster's J1 the other. **Each board's J1 pin 1 goes to the same rail**, pin 2 to the
   other. No locomotive on the gap yet.
3. **Booster Common:** a wire as heavy as the track feeders, from this station's J1 pin 3 to the Booster's J1
   pin 3.
4. **The supplies.** Each board on its own supply at the layout's track voltage, the two **within about 1 V**
   of each other: a locomotive on the gap joins them.
5. **One LCC cable** from one of this station's jacks to the Booster's J302, a terminator plug in the
   Booster's J301, the bus's other end terminated as usual.
6. Power up this station first, then the Booster. Turn the layout on (JMRI's power button, or [Layout Power]).

**Checks**
- [x] **1. Two locomotives** from JMRI throttles at once, each with lights and functions.
- [x] **2. `presence`**: both listed, each with its orientation, which agrees with the way it faces. A POM
      read of CV 1 from JMRI's ops-mode programmer, each.
- [x] **3. The Booster reads this station's DCC through F1/F2.** On the Booster's console, `s` three times:
      valid packets rising, **bad 0**, its cutouts paired with their packets, none unpaired. On this station's
      console, `boosters`: the Booster listed, present, on.
- [x] **4. Across the gap.** A locomotive driven slowly across the gap both ways: no stutter, no trip on
      either side (the two districts in phase).
- [x] **5. A short.** A quarter on the rails at the far end of the longest run in this station's district:
      trips, the fan stops, and one press of [Track Power] (or `booster 0 on`) turns it on again, the fan
      with it.
- [x] **6. The programming track** from JMRI: a read and a write.
- [x] **7. Layout Power.** The Status page's first row: [Track Power] on the left is this district alone and
      sends nothing on LCC; [Layout Power] on the right is JMRI's power button exactly.
  1. JMRI's power ON: both buttons green within a second, and the Booster on. JMRI's power OFF: both red,
     [Layout Power] "Emergency Off from LCC", and the Booster off.
  2. Tap [Layout Power]: JMRI's indicator ON, both buttons green, the Booster on. Run a locomotive from its
     JMRI throttle, then tap [Layout Power]: JMRI's indicator OFF, both red, [Layout Power] "switched off
     here", the Booster off, the locomotive stopped.
  3. Tap [Layout Power] again: all back on, and the locomotive stays stopped until its throttle sends a new
     speed (Behavior After Power Returns at its default, "stay stopped").
  4. Tap [Track Power]: this track off, [Track Power] red "switched off for this district only", while
     [Layout Power] stays green, JMRI's indicator stays ON and the Booster stays on. Tap it again: on.

  **2026-12-20** (the user): **C5 passes**, all seven checks as written above, with the Booster's int_v1 as
  the second district:
  - two locomotives from JMRI at once;
  - `presence` with each one's orientation, and a POM read of each;
  - the Booster reading this station's packets through F1/F2 with none bad, its cutouts paired;
  - no stutter or trip across the gap;
  - a short in this district tripping it and stopping the fan, with one press back on;
  - the programming track from JMRI;
  - Layout Power and Track Power each doing what they should.

  Which rail J1 pin 2 is on in the layout was not stated.

  **The int_v2 bring-up passes, 2026-12-20.** Optional checks not run: A5's back-feed, A6 check 5 (the
  threshold itself), B8 5b (the fan off-centre) and B9 checks 6 and 6b (the bus with nothing at its far end,
  and the 6 Ω there).

## Known before the bench

1. **USB alone powers only the Pico** (above).
2. **The detector with the track asleep** (A4). Nothing holds KIN near GND while U201 sleeps, as at boot.
   If the bias resistors lift the comparator inputs above the LM393B's range, RC_DIR's level on gp15 is
   undefined. A low one would make Blue alone a factory reset. A4 measures it before any firmware runs,
   and B1 repeats the gesture test. If it shows, there are two cures: the firmware brakes the bridge
   while it reads the buttons, and a pull-down on KIN for the next spin.
   **A4 (2026-12-17): it does not show.** KIN read 0.49 V with the track asleep, and RC_DIR and RC_DATA
   were both high. B1 repeats the gesture test with the firmware running.
3. **RC_DIR's West and East** are a guess in `callbacks_presence.cpp`, to be set in B6 check 7. They also
   need a wiring rule for J1 on the layout.
4. **The firmware's int_v2 build** compiles (2026-12-16, core 6.5.0). It has never run: its RC_DIR code
   (2026-11-13) was written before any board existed. The repo selects int_v2 since B0 (2026-12-17).
5. **GP5 reads about 2.7 V in reset**, not int_v1's 1.7 V, and D201 does not glow: R207 is 10k now.
6. **No LED on Blue or Gold, and none on GP14**: D301 and D312 are gone. The buttons are read only on the
   console (B1).
7. **C210 is an electrolytic** in JLC's build (B9 checks 3-4). The KEMET polymer stays the hand-build part.
8. **`mcal`'s refinement belongs to the board**: this one starts at x1.0000 until B4.
9. **The fan** runs from GP22 (MAIN_nSLEEP) through R406. No firmware is involved, and the main track's
   timing does not change.
