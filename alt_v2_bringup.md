# Alt v2 bring-up (RPiPico_CS_alt_v2)

The alt v2 daughter card (KiCad `RPiPico_CS_alt_v2`; its README has the design and the numbers)
was built 2026-10-27. This is the order to test it in:
- **Part A**, the card alone on a bench supply, with no Node board and no firmware;
- **Part B**, the card on the v3.0 Node board with the `CS_TRACK_HW_ALT_V2` firmware.

Each step says what to expect and when to stop. The part numbers and nets are from the schematic's
netlist (exported 2026-10-27); the driver's figures are from the DRV8701 datasheet (SLVSCX5B).

## Before anything: probes, supplies, J3

- **GND_ANALOG is not ground.** It is KIN (TP202), the bridge's second output. The RailCom detector
  (U4, U5, U6, IC1, and U7 pins 1-4) floats on it and swings ±VM against GND. With USB to the PC,
  GND is earthed through the PC, and so is a mains scope's ground clip. A clip on TP202, on KOUT,
  on TP201 or anywhere in the detector shorts a bridge output to ground.
  - Scope ground clips go on GND only: TP206, J1 pin 3 or J6 pin 2.
  - Track voltage: CH1 on TP201 (MAIN_OUT1), CH2 on J1 pin 2 (KOUT), math CH1 − CH2.
  - The detector's supplies: a battery meter, black lead on TP202.
- **A current-limited bench supply** for every first power-up.
  - VM stays at 24 V or less: C1 and C2 are 35 V parts.
  - VM must not rise faster than 2 V/µs (DRV8701 absolute maximum); A3 checks the real supply.
- **J3 (the repeater tap) stays unconnected.** U1's nSLEEP is tied to +3V3, so U1 drives J3
  whenever the card has 3.3 V (see "The repeater (J3)" at the end).
- Nothing on J1 or J2 until a step says so.

## Part A: the card alone

Passed 2026-10-27.

### A1. Look (unpowered)

- [x] U201 (VQFN-24, 0.5 mm pitch): pin 1 mark, every pin wetted, no bridges. Its exposed pad
      cannot be seen; B8's thermal check is the test of it.
- [x] Polarity and orientation:
  - C1, C2, C210;
  - D1, cathode on VM;
  - D5 and D6, cathode = the large pad: D5's on KOUT, D6's on KIN;
  - D7-D10, D202, the LEDs;
  - Q1, tab = drain = VTRACK;
  - U1 and U105 pin 1;
  - U4 (79L05) and U5 (78L05): their SOT-89 pinouts differ;
  - U6, U7, IC1, U120.
- [x] U7 is an ISO6720**B**DR (output high while unpowered), not the F version.
- [x] Jumpers:
  - J201 on 3-4: 200 k, 25 mA, about 280 ns edges;
  - JP101 bridged 1-2: PMODE to GND, PH/EN mode for U1 and U105;
  - JP2 open: Q1 in circuit.
- [x] R212 and R213 (10 Ω) fitted. R210, R211, C212, C213 (snubbers) and C214 not fitted.

### A2. Meter (unpowered)

| Between | Expect | Otherwise |
|---|---|---|
| J6.1 – J6.2 | climbs (bulk capacitors charging) | a short on VTRACK/VM |
| J4.6 (+3V3) – J4.5 (GND) | kilohms or more | under 100 Ω: a short on 3.3 V |
| Diode test, red on TP206 (GND), black on TP201 | about 0.5 V: Q202's body diode | 0 V: Q202 shorted, or a bridge |
| Red on TP201, black on VM (C210 +) | about 0.5 V: Q201 | |
| Red on TP206, black on TP202 | about 0.5 V: Q204 | |
| Red on TP202, black on VM | about 0.5 V: Q203 | |
| Each of those four reversed | well above 0.5 V, near the meter's open reading: 2.3-2.8 V on this card (2026-10-30). Not open: the other FET of the half-bridge conducts through its body diode, in series with the VM rail's capacitors and loads | under about 0.3 V: a leaky or shorted FET |
| TP202 (KIN) – J1.2 (KOUT) | about 1.8 Ω (R4) | |
| JP101's middle pad – GND | 0 Ω | PMODE not low |
| J4.7, J4.8, J4.9 – GND | 8-10 kΩ (R3, R6, R15 with the drivers' own pull-downs) | |
| J4.10 – J4.6 | about 47 kΩ (R207) | |

### A3. VM alone

Off the Node board, the pull-downs hold U201 and U105 asleep, and U1 has no +3V3 for its nSLEEP.

- [x] 12.0 V into J6 (pin 1 +), limit 50 mA. About 1.3 mA flows: D2 through R2, the VM divider,
      and the sleep currents. Over 5 mA: switch off and find it. D2 lit.
- [x] VM at C210 +: 12.0 V.
- [x] From J6.1 to C210 +: a few millivolts. About 0.5 V means Q1 is off and the current runs through
      its body diode: check D1, R1 and Q1's pins.
- [x] Q1's gate: about 10 V below VM (D1).
- [x] VM_SENSE (C120, U120 pin 3): VM × 9.1/109.1, so 1.00 V at 12 V.
- [x] J3: 0 V.
- [x] Optional: 12 V reversed, limit 50 mA. No current (Q1).
- [x] The supply the layout will use, plugged in hot: VM's rise at C210 on the scope stays under 2 V/µs.

### A4. Static drive by hand

Every driver at DC, current-limited, before the firmware drives them at DCC speed.

Set-up:
- 3.3 V (a bench supply, or any Pico's 3V3 pin) into J4.6 (+) and J4.5 (−).
- Each control line is low through its pull-down; a wire from J4.6 takes it high.
- VM 12 V, limit 0.5 A.
- 47 Ω 5 W across J1.1-J1.2 (255 mA). Or from 1/4 W 47 Ω resistors: strings of four in series
  (3 V and 0.19 W each at 12 V, whatever the number of strings), four strings in parallel for 47 Ω.
  Not two in series: 6 V and 0.77 W each.

Main track (U201):

| Step | J4.9 nSLEEP | J4.8 EN | J4.7 PH | Expect |
|---|---|---|---|---|
| 1 | low | low | low | TP205 (VREF) 2.40 V. D201 off. VM current a few mA higher: U1 wakes |
| 2 | high | low | low | After 1 ms, brake: 0 V on J1. DVDD (C206) 3.0-3.5 V; AVDD (C205) 4.4-5.2 V; VCP (C203 at U201 pin 2) 20.5-22.5 V. D201 off. TP203 (MAIN_CS) = the amplifier's offset VOFF, 0-250 mV: write it down |
| 3 | high | high | low | Reverse: TP201 ≈ 0, KIN ≈ VM. One of D101/D102 lit. 0.25 A from the supply. TP203 ≈ VOFF + 0.2 V/A × I, about 51 mV above step 2. NEG5V_ANALOG (C18) −5 V against TP202 |
| 4 | high | high | high | Forward: TP201 ≈ VM, KIN ≈ 0. The other LED. 5V_ANALOG (C17) +5 V against TP202 |
| 5 | high | low | either | Brake again: 0 V on J1 |
| 6 | low | either | either | Asleep: J1 floats. D201 off |

- [x] Steps 1-6 as in the table. D201 lit at any step means the driver reports a fault (undervoltage,
      charge pump, overcurrent, overtemperature): stop.
- [x] In steps 3 and 4, J3 shows ±12 V too (U1 follows EN and PH): expected.
- [x] Programming track (U105), 100 Ω across J2 (or two of the four-resistor strings in parallel,
      94 Ω), with J4.3 (SVC_nSLEEP) and J4.2 (SVC_ENABLE) high: J2 shows ±VM as J4.1 (SVC_PHASE)
      goes low and high; 120 mA (128 mA with 94 Ω). Not the 47 Ω load: 255 mA is close to U105's chop point, 302 mA.
- [x] U120: J5.5 (GP28_ADC) reads VM_SENSE (1.00 V) with J4.3 low, and SVC_CS with it high
      (24.3 k × 450 µA/A: about 1.31 V at 120 mA, 1.40 V at 128 mA).

## Part B: on the Node board, with the alt v2 firmware

### B0. Build and load

- [x] Switch the build to alt v2:
  1. `BoardSettings.h`: comment out `CS_TRACK_HW_V1C`, uncomment `CS_TRACK_HW_ALT_V2`.
  2. `src/config/config_mem_layout.h`: `CSCFG_TRIP_CURRENT_MAX_MA` 9684, `_DEFAULT_MA` 8800.
     `CDI.xml`, Trip Current: `<max>9684</max>`, `<default>8800</default>`.
  3. `py tools/check_cdi.py --fix-array`.
  4. Build: Pico 2 W, Flash Size "4MB (Sketch: 2MB, FS: 2MB)".
  (Done in the repo 2026-10-27, after Part A: `check_cdi.py` passes; Pico 2 W 692,496 bytes and
  Pico 2 348,300 bytes compile clean, their markers say `track=altv2`; no function in RAM calls
  into flash. `work_plan.md` Phase 5, "Alt v2 provision".)
- [x] **Load it over USB.** The station's firmware update (JMRI or the web page) refuses an image
      whose identity marker names other track hardware, so going from the v1C image to alt v2,
      and back, takes USB.
- [x] The Node board's EEPROM keeps its settings. Its trip current (2400 mA from v1C) is inside
      alt v2's range, so it stays: a cautious start. The alt v2 default, 8800 mA, comes only from a
      CDI write or `cfgdefaults`. Leave it at 2400 until B7.
      (Both done by B7's first item, which tripped at the 2400 mA setting; ticked 2026-10-31.)

### B1. First boot, main track off

VM 12 V, limit 0.5 A. USB to the PC. The main track is off at boot; the programming track is on.

- [x] `prot` names "alt v2 board, DRV8701E main track (8 A)", and the trip current is the
      EEPROM's.
- [x] D201 off. `prot` shows no fault readings.
- [x] TP205 (VREF) 2.40 V. The firmware assumes 2402 mV.
- [x] J2 shows DCC: the programming track is powered.
- [x] `mcur`: main 0 mA. The offset is still the typical 50 mV, since it is measured only in
      RailCom cutouts. "Supply (VM): no reading yet" (see "Known before the bench", 1).

### B2. Main track on, no load

The display's power button or JMRI's.

- [x] D201 stays off. D101 and D102 both lit.
- [x] Track voltage (CH1 − CH2): ±VM, '1' bits 58/58 µs, '0' bits 116 µs. In the RailCom cutout,
      0 V (brake), starting 26-32 µs after the packet's end bit and ending 454-488 µs after it
      (S-9.3.2).
      **2026-10-28** (10 ms at 0.5 µs, `b2b scope data.csv`): the edges sit on a 58.00 µs grid,
      '0' halves 116 µs; the cutout starts 27.4 µs and ends 455.3 µs after the end bit (the
      library's windows add up to 454 µs, so it ends near the low limit by design). 130 of 135
      edges within 3 µs of the grid; 5 came 3.4-6.0 µs late, worst halves 64.7/51.4 µs (S-9.1
      wants 55-61 µs). The pin toggles at the tick interrupt's entry, so that is Core 1 interrupt
      latency, not the card; 2026-09-26 measured 99.7 % within 3 µs (`work_plan.md` Phase 10,
      "RailCom window timing regression"). Found and fixed 2026-11-01 (B9, the half-bit item).
      The capture's levels are off (each edge overshoots 15 % and settles over about 100 µs, and the
      brake reads +0.5 V and +2.8 V): the probes' compensation and the scope's offsets.
      Again with the probes compensated (`B2b data 2.csv`, 4 ms at 0.2 µs): flat at 0.0 V and
      12.2 V, no overshoot to see at that rate, cutout 454.9 µs from the end bit's edge. The same
      late edges: 3 of 57, worst halves 64.0/52.7 µs.
- [x] TP201 against GND: edges about 280 ns (J201 on 3-4). Note any overshoot and ringing.
      **2026-10-28** (J1.1 against J1.3, 30 MS/s, 0.4 V steps, `B2b data 4.csv`, J201 on 3-4, no
      load, 12.3 V swing): rise 10-90 % 215-239 ns, fall 212-221 ns (20-80 %: 125 / 145-151 ns).
      Each rise starts with a foot, about 200 ns creeping to 1.6 V above the low level: the dead
      time, the output floating, before the high side turns on. No overshoot above the high
      level and nothing below the low one at 0.4 V resolution; no ringing to see at 30 MS/s.
      How: compensate the ×10 probe on the scope's calibrator square first (flat tops). One
      channel, tip on J1.1 (MAIN_OUT1, the same node as TP201), ground on J1.3 with the shortest
      lead you have. DC, 2 V/div, 200 ns/div, the fastest sample rate (20 MS/s or more), trigger
      on the rising edge at 6 V, Normal or Single. 10-90 % is 1.2 V to 10.8 V at VM 12 V. Then
      the falling edge. Overshoot: the peak above VM and below 0 V, and how long the ringing lasts.
- [x] `mcur` within a second: the offset taken off is between 0 and 250 mV, from a growing count of
      readings, and the idle current reads near 0 mA.
      **2026-10-28:** offset 49.1 mV from 315,250 cutout readings; main 61 / 1 mA. But "highest
      second since boot 3608 mA" with no load, after five power-ons from the display. Likely
      cause: the main track is read as soon as MAIN_nSLEEP goes high, while the DRV8701E needs
      up to 1 ms (tWAKE) to bring up AVDD and its amplifier, so SO is not yet a reading. Too
      short to trip (30 ms), but it shows in `mcur` and JMRI's meter. Check: `mcur on`, then
      power on and off a few times; the second of each power-on should show the jump.
      **Confirmed 2026-10-28:** in each of 4 power-ons, the second it happened in counted nFAULT
      low 3-4 times (main readings come every 232 µs, so about 1 ms: tWAKE), never otherwise;
      peaks that second 629 / 88 / 89 / 153 mA, then 41-82 mA. Fixed the same day: no main
      track reading (current, nFAULT, offset) until 1.5 ms after MAIN_nSLEEP goes high
      (`MAIN_WAKE_US`, `rp2350_dcc_driver.cpp`).
- [x] With the fix loaded (USB): `mcur on`, power on and off a few times. The power-on seconds
      count no nFAULT low and peak like the seconds around them.
      **2026-10-28:** seven power-ons, nFAULT low 0 every second; the power-on seconds peaked
      52-78 mA, the steady seconds after 57-70 mA. Also seen: the programming track's peak is
      1 mA with the main track off and 8-13 mA with it on (averages 0), so the main bridge's
      switching shows on SVC_CS. Small against an ACK's 60 mA; worth remembering in B5.
- [x] Battery meter, black lead on TP202: 5V_ANALOG (C17) +5 V, NEG5V_ANALOG (C18) −5 V.
- [x] J5.2 (RAILCOM_RX) idles at 3.3 V.

### B3. Supply voltage reading (Phase 11b)

It reads only while the programming track is off, and only while the main track runs. Main track on:

- [x] Console `exit` (programming track off). After 2 s, `mcur`'s supply is within 1 % of a meter
      on C210 +. `meters` names the measured source.
- [x] The same at 15 V and 24 V (or the highest the layout will use).
      **Passed 2026-10-28 after the rework below:** a 24 V source shows 23.5 V on the Status page.
      With the main track on, that row is the track estimate, VM − 15 mΩ × I − 0.45 V, so at no
      load VM read 23.9-24.0 V.
      **Failed 2026-10-28 at 24 V:** supplies of 12 V, 15 V and 24 V read 11.91 V, 14.9 V and
      21.3 V. The first two are within 1 %, the third is 11 % low.
      - Not the card's design or the firmware, whose scaling is a straight line. The cause is the
        Node board: GP28 also carries the Gold button's LED, **D1, through R18 to GND**. The
        schematic has 560 Ω there; this board has a higher value, for a dimmer LED. That changes
        little: at tens of µA the resistor drops little, and the LED's own knee sets the voltage.
      - At 24 V the divider (an 8.3 kΩ source) would put 2.00 V on the pin, where D1 starts to
        conduct. The 21.3 V read is 1.78 V on the pin, about 27 µA into D1.
      - Under about 1.5 V on the pin (VM 18 V) D1 draws next to nothing, so 12 V and 15 V read
        right.
      - v1C never showed it: its programming track sense stays under 0.4 V.
      - It matters more in B5: see the note there.

      Check (24 V, programming track off, main on): C120 (VM_SENSE) meters about 1.78 V, not
      VM × 9.1/109.1. D1 may glow faintly in a dim room.
- [x] Take **R18 and R19** off the Node board (the user's decision, done 2026-10-28). Neither button has
      a function on this node.
      - R18 is D1's resistor, on GP28.
      - R19 is the Blue button's LED's, D12, on GP5 = MAIN_nFAULT. It loads GP5 the same way, against
        R207's 47 kΩ pull-up, and could hold nFAULT's high near 1.8 V. That is under the 2 V or so
        the RP2350 needs to be sure of a high, though it read high in B2.

      Then 24 V again: within 1 % of the meter.
- [x] TP204 (MAIN_nFAULT) against GND, main track on, no fault: 3.3 V. **2026-10-28:** 3.3 V.
- [x] `enter` (programming track on again): `mcur` says the value is held.
      **2026-10-28:** `meters` names the readings measured; after `enter` the 14.9 V stays. With
      both tracks off there is no reading at all (the tick stops), as expected.

### B4. The current reading

Resistive loads across J1, power resistors (1 A at 12 V is 12 W). Supply limit 3 A. Read the
current with no load first and subtract it. Stay under the 2400 mA trip that carried over: 3 A
trips after 30 ms (that is B7).

The four 100 W resistors measured 6.0, 6.0, 6.1 and 6.2 Ω (2026-10-29, leads zeroed; the meter
takes a few seconds to settle). Label each with its value and use that for R.

- [x] A load for about 1 A, then about 2 A (12 V: two 6 Ω in series, 12 Ω; then one 6 Ω; meter
      each resistor first, leads zeroed). `mcur`'s **average** matches the current the load
      carries while the track is driven. Expect within ±10 %: the amplifier's gain is 18-22 V/V.
      Write down the ratio. The comparison has to allow for three things (corrected 2026-10-30;
      this line used to compare the peak with VM / R):
      - The peak is the highest single reading of about 4000 a second: the average plus the
        reading's noise. Compare the average.
      - The firmware reads the main track only while it is driven (ENABLE high, no cutout
        pending), so the average leaves the cutouts out. The supply's DC current includes their
        zero and reads about 5 % lower (4045-4061 readings a second, of the 4310 that one per
        232 µs allows).
      - The load gets less than VM: one of the RailCom detector's Schottkys (D5/D6, 0.3-0.45 V)
        in series with one rail, the two FETs and R201 (15 mΩ), and the leads.

      So the driven current is (the supply's current − its no-load current) / 0.95, or the
      scope's flat level across the load (CH1 − CH2, as in B2) / R.
      **2026-10-30**, VM 11.93-11.94 V throughout (no sag at 2 A), offset 48.5-49.3 mV from the
      cutouts (B2: 49.1):
      - no load: 58 / 0 mA (peak / average);
      - 12.0 Ω (the two 6.0 Ω): 1130 / 1029 mA;
      - 6.0 Ω: 2164 / 2027 mA.

      The peaks run 100-140 mA over the averages (58 mA with no load): the noise grows with the
      current, which matters at 8 A (B8).

      **Passed 2026-10-30** with the supply's readings, at 12 V, taken again with the same loads:
      - 0.245 A with both tracks off (the display, two nodes, the card);
      - 0.270 A with the main track on and no load;
      - 12.0 Ω: 1.205 A, `mcur` 1024 mA. Driven current (1.205 − 0.270) / 0.95 = 984 mA: **ratio 1.04**;
      - 6.0 Ω: 2.090 A, `mcur` 2015 mA. Driven (2.090 − 0.270) / 0.95 = 1916 mA: **ratio 1.05**.

      The reading runs about 5 % high, inside the amplifier's 18-22 V/V (21 V/V is 1.05). No
      correction: the trip current errs on the safe side, and JMRI's meter reads 5 % high. The
      supply's meter and the 0.95 hold this to about ±3 %, and they do not settle the drop to the
      load: they put it at 0.13 V at 1 A and 0.44 V at 2 A, which cannot both be right. The scope
      across the load would (the track estimate's fixed 0.45 V, still unchecked).

### B5. Programming track

**R18 off the Node board first (B3).** With it on:
- While the programming track is on, U120 puts SVC_CS on GP28, so D1 loads it too.
- SVC_CS is 10.9 mV/mA from a 24.3 kΩ source, and D1 holds it under about 1.9 V. The reading
  cannot pass roughly 170 mA, whatever flows.
- So neither the firmware's 210 mA trip nor U105's own 301 mA chopping can act. U105 chops when
  IPROPI reaches VREF, 3.3 V.
- A dead short is still caught, by U105's overcurrent shutdown and the nFAULT half of the rule. An
  overload below that is not limited.
- ACKs are not affected: up to about 120 mA, SVC_CS is 1.3 V at most, where D1 draws nanoamps.

**C113 68 nF → 10 nF first (found 2026-10-28).** With R112 it filters SVC_CS with τ = 1.65 ms,
which stretches an ACK out of the library's 4.93-6.96 ms window. The bench decoder's 10 mA ACK
lasted 4.93 ms over the threshold, the very edge (`B5 data 2.csv`), so reads came back NO_ACK. A
60 mA ACK would last about 10 ms and be rejected as over-current. 10 nF gives v1C's 0.24 ms
(`work_plan.md`, "To-do and findings, 2026-10-28"). **Done on the board 2026-10-28, and reads
work.** The alt v2 schematic still shows 68 nF.

B5 passed 2026-10-28, after both changes above (the user).

- [x] A decoder on J2: `enter`, then `read 1`, `read 8`, a `write`. ACKs read with U120 now in the
      path.
- [x] The same from JMRI's programmer (service mode).
- [x] At 12 V only, A4's strings of four 47 Ω on J2. Each resistor then dissipates 0.19 W.
      - Two strings (94 Ω, about 128 mA): `mcur`'s programming track reads it within ±10 %.
      - Four strings (47 Ω, about 255 mA): over the 210 mA trip, under U105's 301 mA chopping.
        After 150 ms the console reports it and the track is cut.
      **2026-10-28:** "237 mA peak, over the 210 mA limit for 150 ms -- programming track power
      cut". 255 mA was nominal; the supply was 11.9 V, plus the resistors' tolerance. Then an LCC
      read with the resistors still on J2 switched the track on again and ended "no locomotive
      detected", as it should.
- [x] A short on J2: the console reports a programming track short circuit and the track is cut.
      **2026-10-28:** "78 mA peak, the driver's fault output low in 100% of the readings, for
      150 ms". U105 shuts itself down and retries, so the current reading hardly sees the short;
      the nFAULT half of the rule cut it, as designed.

### B6. RailCom

B6 passed 2026-10-28 (the user).

- [x] A RailCom locomotive on the main: `presence` lists it; `rcread <address>`;
      `pomread <address> 1`.
- [x] Scope J5.2 (logic side, ground on GND): pulses inside the cutouts.

### B7. Short circuits

Use the supply the layout will use, at 12 V first. A current-limited bench supply folds back and
hides what the driver does.

A supply good for 10 A or more, with a 15 A fuse in its + lead, for B7 and B8.

The supplies at hand (2026-10-30): the bench supply (10 A, its limit set to 10 A), and the
layout's Mean Well HDR-150-15 (track, 15 V) and HDR-100-12. From Mean Well's datasheets
(HDR-150-SPEC and HDR-100-SPEC, 2026-10-09):
- HDR-150-15: 9.5 A at 230 VAC, **8.55 A at 115 VAC**. Overload at 105-135 % of the rated
  power, about 9.0-11.5 A on US mains: constant current limiting, then hiccup (off and
  retrying) once the output falls under 50 %, 7.5 V. Adjusts 13.5-18 V, so no 12 V.
- HDR-100-12: 7.1 A, overload at 102-110 % (7.2-7.8 A), the same two modes. That is under the
  8800 mA trip: the software trip below, nothing else in B7 or B8.

The bench supply and the HDR-150-15 both limit at or just under the DRV8701E's chopping point (10.76-11.76 A as read,
about 10.2-11.2 A real after B4's 5 %). So in the far-end short the supply may hold the current
before the driver chops. The current half of the rule trips then (9 A real reads 9.5 A, over
8800), not the fault line, and that is a finding, not a fault. The bench supply's CC indicator
shows when it limits. Power everything from the supply under test, as on the bench now (the
display, the nodes, the card): int_v1 runs its logic from the track supply too, so whether the
station trips cleanly or the supply's sag reboots it is what this shows. After a reboot the main
track comes back off (since 2026-10-02). The fuse stays: neither supply reaches 15 A, but it
guards the wiring if a supply fails.

Order: all three below on the bench supply at 12 V; then both shorts again on the HDR-150-15 at
15 V, the layout's own supply and voltage. B8 stays on the bench supply: the HDR-150-15 would
run at its 8.55 A rating for 15 minutes.

- [x] Software trip at the carried-over 2400 mA: a load of about 3 A (12 V: 4 Ω, one 6 Ω in
      parallel with two in series). It trips after the Trip Time
      (30 ms default) by the current rule. Main track off, JMRI shows it off, the console names the
      cause.
      **Passed 2026-10-30** (bench supply, 12 V, the load on at power-on): "3091 mA peak (average
      2882 mA), over the 2400 mA limit for 30 ms -- power cut", Emergency Off sent on LCC, the
      power stays off. nFAULT low 0: the current rule alone, as it should be at 3 A. The reading
      agrees with B4: about 4.05 Ω at 11.4-11.8 V is 2.8-2.9 A, which reads 5 % high. Offset
      48.0 mV.
- [x] Trip current to 8800 mA (JMRI's CDI or the web page). Dead short at the far end of a real bus
      (the DCC "quarter test"). A real bus is the track power wiring as the layout has it: the
      longest run the station feeds, its gauge, through the feeders to the rails, shorted where
      that run ends. On the bench, a two-conductor cable of the same gauge and length will do. Not
      two single wires: on a spool, a lone wire is a coil with far more inductance than a run.
      With the short applied while the track runs (a derailment), and with the track turned on
      into it:
  - the trip comes after the Trip Time, from the fault-line half of the rule if the driver chops,
    or from the current half if the supply held the current first, and the message names which;
  - TP204 (MAIN_nFAULT) low on the scope, and D201 lit, while the driver chops or retries;
  - SP at U201's side of R212, with a short ground spring on R201's GND pad: it must not ring
    below −1 V (TI: −0.5 V continuous, −1 V for 10 µs). Fit C214 only if the driver chops
    falsely.

  **Failed 2026-10-30** (bench supply, 12 V, 19 ft of 12 AWG speaker wire to a power block on the
  layout, a quarter on the rails, the track turned on into it). Most times it tripped. A couple
  of times it did not: the track current showed about 3 A, TP204 switched on and off fast and
  D201 stayed lit, until the power was turned off by hand. That is the driver chopping at its
  limit, so SNSOUT pulls the fault line low on every chop, and the firmware missed it.
  - The likely reason: both halves of the rule read in the 58 µs tick, a few µs after it flips
    the outputs (`dcc_config.c`'s tick toggles first, then the service sample, which takes the
    main reading one tick in four). Most of a packet is '1' bits, so most readings come just after
    a DCC edge. There the bus's inductance is still turning the current round through zero, and
    the driver has just started driving again, so SNSOUT is high. The readings then show a small
    current and a high fault line, while the driver chops through the rest of each half-bit. The
    3 A shown is that reading; the real current is likely several times more.
  - The times it tripped were probably the driver's own overcurrent shutdown instead (the fault
    line held low for 3 ms between retries), which the readings cannot miss.
  - int_v1 has the same driver with SNSOUT on the same line, so the same gap. Until it is fixed,
    do not leave alt v2 on the layout unattended.
  - Dropping the quarter on the running track (a derailment): chopped 3 times of 3, and the
    quarter heated.
  - **Fixed 2026-10-30, on the board the same day (USB):** the fault line's falling edges are
    counted in hardware (PWM slice 2's counter; GP5 is its B input, which can count edges), one
    per chop. 16 or more in a 5 ms window counts as over the limit (`work_plan.md`, "To-do and
    findings, 2026-10-30"). The same build starts with the programming track off (the user).
  - **The HDR-150-15 at 15 V, 2026-10-30** (VM 15.08 V; the same cable, power block and
    quarter; everything powered from it): two shorts, both tripped on the count, "its fault line
    fell 174 times in 5 ms", and the station kept running: no reboot, so the supply did not
    hiccup. The readings meanwhile showed only 1.5-2.0 A. Chopping draws from the supply only in
    each chop's short drive phase, which keeps its average well under the supply's limit.
  - SP on the scope: passed 2026-10-31 with the new U201 (below, after the U201 loss).
  - **The item passed 2026-10-31:** since the fix, both ways of applying the quarter (dropped on
    the running track, and the track turned on into it) trip on the count (the user).
  - **2026-10-31: U201 lost while probing SP.** The ground was a homemade spring on R201's GND
    pad (the bought ones not here yet), the probe in a holder. The card was not held down: while the
    load was being changed, a tug on the J6 leads moved it under the probe, and the user is fairly
    sure the spring's copper wire touched U201. Since then every power-on trips at
    once, with nothing on J1: "0 mA average (peak 11 mA), the driver's fault output low in 100% of
    the readings". D201 flashes until the trip.
    - A2's diode checks on all four FETs, each gate to its source, and VM, DVDD and AVDD to GND:
      all as expected (the user). So U201 itself holds a fault while awake.
    - On U201's edge toward R201, pins 16, 17 and 18 (GND, GH1, MAIN_OUT1) sit side by side at
      0.5 mm. A ground across 16-17 shorts the high-side gate drive, which the charge pump feeds.
    - Which part of U201 failed was not measured: the fix is the same either way (the user).
    - [x] Replace U201. Then A4's main-track steps 1-6 again, off the Node board: step 2 checks
      DVDD, AVDD and VCP. **2026-10-31: U201 replaced, steps 1-6 all pass (the user).**
    - [x] On the Node board, B2: no load, `mcur` "67 / 12 mA, nFAULT low 0, chops 0", offset
      60.3 mV (the old chip 48.0 mV), driven 94.14 %. **2026-10-31.**
    - [x] B8b's `mcal` (the refinement was the old chip's): `mcal 6992 271` → 7139 mA real, 7195 read,
      x1.0087 (was x1.0166), stored. **2026-10-31.**
    - [x] A quarter here: "the driver holding the current at its own limit (its fault line fell 172
      times in 5 ms)", 2171 mA average shown, power cut after 30 ms. As with the old chip
      (146-174). **2026-10-31.**
    - Next time: hold the card down too, not only the probe, and tie the J6 and J1 leads to the
      bench so a tug pulls on the tie. Lift the probe off and turn the track off before anything on
      the bench is changed. R201's GND pad is only 4-7 mm from U201's pins 9-19.
  - **SP on the scope, passed 2026-10-31** (the new U201, J201 on 3-4; `sp1.csv`-`sp5.csv`, each
    1.67 ms at 83 ns, CH1 SP at R212 pad 2 with the spring on R201 pad 2; 40 mV steps, the scope's
    most sensitive range with a ×10 probe). SP's lowest sample in every capture is −0.07 V, about
    −0.05 V from its level in the brake: nowhere near −0.5 V. Each capture holds about 25-115
    edges at varied sample phases (the chops follow no grid, and DCC's edges move with the
    interrupt's jitter). The scope is rated 20 MHz, so a −1 V spike 5 ns long would read about
    −0.4 V for some 20 ns, and some sample would land on it.
    - With the load (`sp1`, `sp2`; CH2 on TP201): SP flat within one step through every DCC edge.
    - The quarter at the end of the bus (`sp3` with CH2 on TP201; `sp5` with CH2 on TP204; `sp4`
      is the same file as `sp3`): SNSOUT low about 24 µs at a time (the driver's fixed 25 µs off
      time), driving about 8 µs between, 12-13 µs for the first after a DCC edge. That is about 160
      chops per 5 ms, as the count found (146-174). SP climbs to its top step in each drive and
      falls to the brake level in each off time, as it should: the brake takes the current off
      R201. The 40 mV steps cannot place the chop point closer than that.
    - The edges at J201 3-4 are about 280 ns. At B9's faster settings (5-6, or no jumper: 45-70 ns)
      the current in R201 changes 4-6 times faster, so look at SP again at the setting B9 picks.
      int_v1: the same parts, with 33k fitted in place of J201 since 2026-11-02, but its own layout
      around R201, so SP is looked at again at its bring-up.

- [x] With that build (USB):
  - [x] At boot: the Status page's Programming row says off, `mcur` reads the supply at once, and
    TP204 idles at 3.3 V. **2026-10-30:** "Supply (VM): 11.94 V, measured 0 s ago" right after
    boot, programming track "power off", main "nFAULT low 0, chops 0".
  - [x] Main track on, no load, then the 6 Ω load: `mcur` shows "nFAULT low 0" and "chops 0", and
    `mcur on` keeps them at 0 through a few power-ons. **2026-10-30:** no load 66 / 2 mA, the 6 Ω
    load 2089 / 1960 and, after a power-off and on, 2084 / 1984 mA: "nFAULT low 0, chops 0" each
    time.
  - [x] The quarter both ways (turned on into it, dropped on the running track), several times
    each: every one trips after the Trip Time, and the message says "the driver holding the
    current at its own limit" (or names the fault line, for the driver's own shutdown).
    **2026-10-30** (bench supply, 12 V, the same 19 ft of 12 AWG and power block): every short
    tripped. The three in the log all came from the count: "the driver holding the current at its
    own limit (its fault line fell 146-169 times in 5 ms)", against the 16 needed. That is about
    30,000 chops a second, about 33 µs each with the 25 µs brake. The readings meanwhile showed
    2.9-3.4 A peak and 2.6-2.7 A average, which is why the sampled rule never saw it.
  - [x] A CV read from JMRI right after boot: the programming track powers, a second's wait, and
    the read works. **2026-10-30:** CV 8 → 151 in 2733 ms (the second's wait included), then
    CV 7, writes of CV 31 and 32, and reads of CV 261-264, all answered.
  - [x] After a trip, one touch on the red power button turns the track on. **Found 2026-10-30:**
    the first touch asked for OFF and only the second for ON (the last request was still ON).
    Fixed the same day (`CallbacksPower_touch_toggle()`). **Passed the same day** after the J1
    short below: one touch, "Short circuit hold lifted", power on.
- [x] Dead short at J1 itself: the driver shuts down within 4.5 µs and retries every 3 ms, the fault
      line trips the station. Afterwards, A2's diode checks again on all four FETs.
      **2026-10-30** (bench supply, 12 V, after the 6 Ω load): tripped after the Trip Time on the
      fault line, "13593 mA peak (average 6544 mA), the driver's fault output low in 95% of the
      readings". The trip passes. That average does not fit a driver shut down 95 % of the time:
      it looks like chopping at J1 too, with SNSOUT low nearly throughout, and peaks past the chop
      point within the driver's blanking time (no bus inductance to slow the rise). TP204 on the
      scope during the short would tell (chopping: fast switching; shutdown: lows of 3 ms).
      **The HDR-150-15 at 15 V, the same day:** tripped the same way, "12251 mA peak (average
      6293 mA), the driver's fault output low in 100% of the readings", and the station kept
      running (no reboot: the supply did not hiccup).
      **Diode checks afterwards, the same day:** all four forward about 0.5 V, as in A2. Reversed
      2.3 V on two and 2.8 V on the other two: not open, as A2's row said, but that row was wrong
      (corrected): reversed, the meter sees the half-bridge's other FET's body diode in series with
      the VM rail. No FET is shorted or leaky, which would read near 0 V both ways.
      Then a run with the 6 Ω load passed (the user, 2026-10-30): the bridge drives as before.

### B8. 8 A for 15 minutes

The load is 1.5 Ω (four 6 Ω in parallel; 1.52 Ω as measured): 97 W at 8 A, 24 W per resistor,
on the plate with the fan running. 8 A means while the track is driven, and the supply reads about
5 % under that (the cutouts, B4): set it by its current reading, about 7.9 A on its display (7.6 A
over the 0.270 A it draws with the main track on and no load). `mcur`'s average then reads about
8.4-8.6 A (5-7 % high: B4, and the steady reading below). With the Schottky, the card and the leads that is about 12.8 V. The card's heat follows
the current, not VM. Switching adds only a few tenths of a watt at 24 V, so 12-13 V is enough.

- [x] Watch `mcur` as the current comes up. B4 read 5 % high, with peaks 100-140 mA over the
      average at 1-2 A and growing with the current, so at 8 A the peaks may reach the 8800 mA trip. A trip there is a finding
      about the default (int_v1 has the same amplifier), not a fault: note the peak and the
      average, then use 9684 mA (the highest) for the rest of B8.
      **Tripped 2026-10-30** on the way up, at 13.5 V and 7.6 A on the supply's display: "8830 mA
      peak (average 8109 mA), over the 8800 mA limit for 30 ms". (7.6 − 0.27) / 0.95 is 7.7 A
      real, so the average reads 5 % high, as in B4, and the peaks run another 720 mA over it.
      - Then steady (12.65 V and 7.35 A on the supply, 7.45 A real): `mcur` 8128 / 7955 mA, VM
        12.61 V at the card. The average reads 6.7 % high, and the peak only 173 mA over it, so
        the 720 mA in the window that tripped was a transient of that moment (the voltage being
        raised, or the power-on), not steady noise.
      - So the 8800 mA default trips an 8 A board at about 8.07 A when steady (6.7 % of gain and
        2 % of peak), and below 8 A on a transient like the one above. At 7.9 A on the supply
        (8.03 A real) the peak would read about 8760 mA, 40 mA under the trip.
      - The current rule takes each window's peak because on a DRV8874 a reading can land
        anywhere in the chopping. On alt v2 the chop count now sees the chopping, so the current
        half could take each window's average instead: then the trip current is the current.
        For decision after B8 (int_v1 has the same amplifier).
      - The drops, from the steady reading: 40 mV from the supply to the card (12.65 to 12.61 V),
        and 1.28 V from VM to the load (7.45 A into 1.52 Ω is 11.33 V): the Schottky, the FETs and
        R201 (about 0.6 V together), the rest J1, the load's leads and the resistors warming.
      - The amplifier's offset read 57.3 mV afterwards (48-50 before), likely as U201 warmed. It
        is measured in every cutout and taken off, so that needs nothing.
- [x] Thermal picture, trip current 8800 mA (or 9684 mA, above). Expected heat: D5/D6 about 1.8 W each (the hottest),
      R201 0.64 W, Q1 about 0.3 W, each FET about 0.2 W. Check J1 and J6 too.
      **Started 2026-10-30** at 9684 mA: 13.65 V and 7.9 A on the supply (8.03 A real), `mcur`
      8795 / 8610 mA (7.2 % high, the peak 185 mA over), VM 13.63 V, "nFAULT low 0, chops 0". The
      offset taken off has risen with the heat: 50 mV cold, 57-58 after the ramp, 62.4 now.
      - 5 min: 8782 / 8612 mA, offset 62.8 mV. 13 min: 8784 / 8562 mA (the load warming), offset
        64.8 mV, VM 13.64 V. "nFAULT low 0, chops 0" throughout.
      - Thermocouple, 13-15 min: D5/D6 44 °C (the hottest, as expected), the other parts about
        37 °C, U201 39 °C, the board at J1 40 °C and at J6 38 °C.
      - 20 min: 8794 / 8564 mA, offset 65.3 mV (0.5 mV in the last 7 minutes, against 2 mV in
        the 8 before: the card has nearly settled), the highest second since boot 8913 mA,
        "nFAULT low 0, chops 0".
      - D5/D6 at 20 min: 57 and 59 °C, against 44 °C at 13 min. Not settled: either still
        climbing about 2 °C a minute, or the thermocouple sat differently. Going on, the probe in
        one place (the large cathode pad), every 2-3 minutes, until two readings agree within
        1-2 °C. They have about 1.8 W each and little other cooling, so 80-100 °C at the end
        would not be a surprise; stop above 100 °C. Their reverse voltage is only the other's
        forward drop, so their leakage cannot run away.
      - **Then `mcur` said "no readings"** while the supply still delivered 7.9 A: the display
        showed 0 mA. Not a short from the thermocouple: a firmware bug. The wake-up gate
        (`MAIN_WAKE_US`, 2026-10-28) compared the time signed on 32-bit microseconds, which turns
        false 2^31 µs (35.8 minutes) after the power-on and stays false for the next 35.8. All of
        the main track's readings stopped, and with them every half of the trip rule (the chop
        count was skipped too, in a window without readings). Every board had it since 78f6588.
        **Fixed the same day:** the wake time is latched once passed; the chop count is judged
        even without readings; and the console warns when a powered main track gives no readings
        for 2 s. Both builds clean, the tick still free of flash calls. **Passed on the board in
        the rerun below:** still reading at 38 minutes.
      - **B8 to be run again** with that build (the user), from cold, the thermocouple in one place,
        and past 36 minutes so the fix is seen: `mcur` still reads after that.
      - **Rerun, 2026-10-30 evening**, the fixed build, from cold, the probe on D5/D6's cathode
        pad. Before the power-on: both tracks off (the programming track from boot), VM 13.59 V
        (read from boot, since that track starts off), the trip 9684 mA, the offset still the
        datasheet's 50.0 mV (no cutout yet). The 35.8 minutes count from this main-track power-on.
        D5/D6 42 °C after 1 minute; then D5 65 °C and D6 55 °C; then both about 45 °C. The probe
        held by hand reads by its contact more than by the part, so none of these (nor the first
        run's) is the diodes' temperature yet: tape the bead to the cathode pad and leave it there.
        Held on until the meter settles: 12 min, D5 49 °C, D6 46 °C; 19 min, D5 51 °C, D6 49 °C;
        27 min, D5 54 °C, D6 51 °C. A slow, steady climb (about 0.35 °C a minute), not yet level:
        likely the whole board and its surroundings warming, not the diodes alone. 38 min, D5
        51 °C, D6 49 °C. **Settled:** D5 51-54 °C and D6 49-51 °C from 19 to 38 minutes at 8.07 A
        real, D5 2-3 °C over D6 throughout (its smaller copper), far under the 100 °C stop.
      - **The fix, 38 min:** 8937 / 8486 mA (4044 readings), "nFAULT low 0, chops 0", the highest
        second since boot 9115 mA, VM 13.52 V, offset 65.1 mV. Past the 35.8 minutes the readings
        go on, and never paused: the cutouts' offset readings went from 88463 at 20 minutes to
        165539 at 38, 71 a second, as before (74 a second over the first 20 minutes). The peak
        stays about 450 mA over the average in this run.
      - 1 hour: 8945 / 8490 mA (4039 readings), "nFAULT low 0, chops 0", the highest second still
        9115 mA, VM 13.52 V, offset 66.0 mV from 251265 cutout readings. Well inside the span the
        old code was blind for (35.8 to 71.6 minutes), and the current as steady as at 38 minutes.
      - **B8 passed 2026-10-30.** The current rule, decided the same evening (the user): the
        setting is to match the real current, on the trip and on the display. Built the same
        evening, B8b below.
      - 20 min: 8934 / 8467 mA (4035 readings), VM 13.52 V, offset 64.4 mV (65.3 at 20 min in the
        first run), "nFAULT low 0, chops 0", the highest second since boot 9081 mA (600 mA under
        the trip). The peak runs 467 mA over the average here, against 173-185 mA steady in the
        first run: one second's single highest reading, so watch whether it stays. Either way it is
        more weight for judging alt v2's current on the window average (above).
        The supply: 13.65 V, 7.923-7.947 A, so (7.935 − 0.27) / 0.95 = 8.07 A real, and the
        average reads 4.9 % high (B4 5 %, the first run 6.6-7.2 %). The spread is within the 0.95's
        own uncertainty: the cutouts' share depends on the packets being sent, and 2 % more or less
        of it moves the result by 2 %. So "5-7 % high" stands.
        VM reads 130 mV under the supply here, against 20 mV in the first run at the same setting:
        about 15 mΩ more between the supply and the card, worth feeling the supply's terminals for.
      - Which one should run hotter: their heat leaves through the large cathode pad (TO-277A,
        SS10P4). D5's is on KOUT, a 161 mm² zone it shares with J1; D6's is on GND_ANALOG, a
        1440 mm² zone (the zone outlines, all four layers; the fill is somewhat less). The current
        is the same (each carries the full current on its own half of each bit), so D5 should be
        the hotter one, and it is the one to tape the probe to. int_v1 has the same diodes: check
        its layout against this once B8 gives a settled number.
- [x] U201 stays near ambient. If it warms, suspect its exposed pad or a gate fault.
      **2026-10-30:** 39 °C at 13-15 min with the board round it at 37-40 °C: it follows the
      board's heat from the FETs and J1, no heat of its own.

### B8b. Calibration, and the trip current in real amps

Built 2026-10-30, after B8. The changes:
- **Real amps without calibrating, refined per board.** The datasheet's scaling read about 4.5 %
  high on this card. That is what this hardware reads, so it is now in the code
  (`MAIN_CS_TYPICAL_PER10K` 9550 for alt v2, 9670 since 2026-10-31 from two chips, `CommandStationTrackHw.h`; int_v1 has the same parts),
  and an uncalibrated board reads about right. One board's own spread (the DRV8701E's gain is
  18-22 V/V) is a refinement on top, measured with `mcal` and kept in the EEPROM's protected
  region (+13, Node Standard Rev 29), so `cfgdefaults` and `factoryreset` leave it. Both scale the
  display, `mcur`, JMRI's meter and the trip current. `mcal` shows them; `mcal clear` goes back to
  the typical scaling.
- **`mcal <loaded> <no load>` takes the track supply's own current**, with the load and with the
  main track on and nothing on it, in mA (`mcal 7000 270`) or in A with a point
  (`mcal 7.000 0.270`). The station takes off the no-load current and divides by the share of the
  last second the track was driven itself (the rest is braked in the RailCom cutouts), and prints
  the working. (The user, 2026-10-30: nobody should have to do that arithmetic. The first form took
  a real current and left it to them, and the first try went wrong on it, below.)
- **Alt v2 trips on each 5 ms window's average**, not its peak (`MAIN_TRIP_ON_AVERAGE`). The chop
  count already sees the driver's own limit, and the peak ran 170-450 mA over the average at 8 A.
  The DRV8874 boards keep the peak.
- **The main reading every 5th tick**, not every 4th: found and fixed on the first try (below).

- [x] Load the build. `prot` says "rule: a 5 ms window's average over 9684 mA" (or the setting).
      `mcur` has a "driven NN.NN %" line. (The first build, 2026-10-30.)
- [x] Load the build with the typical scaling. `mcal` says "typical scaling x0.9550", and the
      refinement the board holds (x0.8957 from the first try, which `mcal` rescales from: no need
      to clear it).
- [x] No-load current: the main track on, the load disconnected, the supply at the voltage you will
      calibrate at. Note the supply's current: 270 mA at 12 V. (271 mA, 2026-10-31.)
- [x] With the 1.5 Ω load, steady, a few minutes in (the load warms and its current falls slowly):
      the supply's current with all its digits, then at once `mcal <that> <the no-load current>`.
      It prints the load's current it worked out, the reading, and the refinement (expected within
      about 1 % of x1.0000 against the typical scaling), and Core 0 says it is stored.
      **2026-10-31:** x1.0166 with the first U201, x1.0087 with the second (B7, and below).
- [x] The next `mcur` reads the load's real current. The display and JMRI's meter say the same.
      **2026-10-31:** after the quarter and a few power toggles, 7156 mA average against the 7139 mA
      calibrated (0.2 %, the load warming). Offset 68.2 mV by then (60.3 mV cold). The display and
      JMRI's meter not reported.
- [x] Reboot: the boot banner says "Main track current refined for this board ('mcal'): x…", and
      `mcal` the same. `cfgdefaults` leaves it (`mcal` after). **2026-10-31:** the banner says
      x1.0087, and `mcur` after `cfgdefaults` still does.
- [x] The trip in real amps: set Trip Current to 7000 mA (JMRI or the web page), the 1.5 Ω load,
      and raise the supply slowly from about 10 V. It should trip with the supply near
      0.27 A + 7.0 A × the driven share (about 6.86 A at 94.2 %), and the trip message's average near
      7000 mA. Then the Trip Current back to 8800 (the default) or what you want on the layout.
      **Passed 2026-10-31** (the new U201, x1.0087): "7013 mA average (peak 7191 mA), over the
      7000 mA limit for 30 ms". The supply read 11.66 V and 6.790 A at the trip (the user, while it
      was rising), so the load drew (6.790 − 0.271) / 94.13 % = 6.93 A. The display showed about
      6.90 A and JMRI's meter matched it. So the readings are right, and the trip comes about 1 %
      under the setting. Each 5 ms window averages only about 16 readings, so its average scatters.
      Windows over the limit count in full and windows under it take off half, so a load just under
      the limit puts enough windows over it to trip. That errs on the safe side.
- [x] Afterwards: the refinement this card needs goes into `MAIN_CS_TYPICAL_PER10K` (the typical
      scaling times it), so the next board starts from this card's measurement.
      **Done 2026-10-31: 9670**, the two chips' mean (below). On the board the same day, with `mcal`
      again (next item).
- [x] Load the 9670 build. `mcal` says "typical scaling x0.9670" and still x1.0087: about 1.3 %
      high until the next step. Then the 1.5 Ω load and `mcal <loaded> <no load>` as above. The new
      refinement should come out near x0.9962 (this chip's x0.9633 against 9670).
      The boot banner's first lines and `cfgdefaults`' message are corrected in this build too.
      **2026-10-31:** `mcal 6992 271` → 7136 mA real, 7251 read (1.6 % high on the old refinement),
      x0.9927 (was x1.0087). That puts this chip at x0.9599 against the datasheet, 0.35 % under its
      earlier x0.9633. The supply figures are the same as the earlier `mcal`'s, read fresh both
      times (the user). The supply's current flickers, and both times the user entered the top of its
      range, watched for several minutes. The station compares that with its own one-second
      average, so the refinement can come out up to half the flicker high: about 0.1-0.2 % here.
      That reads a little high and trips a little early, the safe side. So the 0.35 % between the
      runs is that judgement plus the card's warm-up (the offset moved 8 mV), not a fault.
      **2026-10-31:** `prot` showed "refined for this board x1.0166" before U201 was lost (B7). That
      belonged to the old U201's amplifier (gain 18-22 V/V). After the replacement, `mcal` again,
      and fold it in only then: two chips say more about the typical than one.
      **The new U201, the same day:** `mcal 6992 271` (12 V, the 1.5 Ω load) gave x1.0087. So against
      the datasheet's scaling the two chips read x0.9709 and x0.9633, 0.8 % apart, and the 9550
      typical is about 1.3 % low on both. Their mean, 9670, is the value to fold in. A stored
      refinement is relative to the typical, so a board calibrated before the change reads off by
      the change afterwards (this one: 1.3 % high) until `mcal` again (or `mcal clear`: 0.4 % high).
      To do after this card's remaining B7/B8b checks, so one reload and one `mcal` cover it.
- **First try, 2026-10-30 late:** the build loaded and `prot`/`mcur` as above, driven 94.14-94.22 %.
  - The supply at 12.0 V and 7.0 A throughout, I0 270 mA (the user). VM 11.98 V, with 7511 mA read
    uncalibrated: the 13.52 V of B8's hour was at 13.65 V.
  - `mcal 6730` gave x0.8957: 6730 is 7.000 − 0.270, not yet divided by the driven share. The real
    current is 6730 / 0.9414 = 7149 mA: x0.9514 against that second's 7514 mA. To redo.
  - After the reboot the factor loaded (the banner). VM read 11.88 V (11.97 before) and the current
    1.2 % lower, with the supply and the load unchanged. Both readings moving together points at the
    ADC's reference, the Pico's 3.3 V rail, shifting about 1 % between boots. The calibration does
    not touch VM. To check: the Pico's 3V3 (pin 36) with a meter, before and after a reboot. If it
    moves, a calibration is good to about 1 %, and int_v1 should consider a reference on ADC_VREF.
  - **Then a track power off and on alone** moved them back: VM 11.88 → 11.98 V, the current
    6656 → 6744 mA, the supply unchanged. So the readings have two states, about 1 % apart, and
    switch at a reboot or a power toggle:
    - VM under the supply: 20 mV (B8's first run, 13.65 V), 130 mV (the rerun), 20 / 120 / 20 mV
      tonight (12.0 V).
    - The rerun read VM 60 mV low even before the power-on (13.59 V, about 0.25 A), which leads
      cannot drop. And the rerun's supply gave slightly more current than the first run's, not
      less, while VM read 110 mV lower.

    So it is the measurement, not the power. The current reading moves with it: 4.3 % high in the
    rerun against 6.2 % in the first run, with the measured share. Candidates: the ADC reference
    (the Pico's 3V3), or a ground offset between the card and the Pico. To find out: a meter across
    J6 (VM at the card) and on the Pico's 3V3 (pin 36 to pin 38), in each state; toggle the track
    power until `mcur`'s VM flips. Calibrate again only once that is known.
  - **Measured (the user):** neither J6 nor the Pico's 3V3 moves between the two states. So it
    is how the readings are taken. The cause: a track power-off stops the DCC bit encoder and a
    power-on starts it again (`DccApplicationCommandStationMainTrack_power_on()`), at whatever
    tick. The main reading came every 4th tick, from a counter that runs on regardless. Every bit
    is an even number of ticks and a '0' half-bit is two, so after each start the readings during
    '0' bits all fell either just after an edge or all mid-half-bit: two states, chosen at random
    by each power-on and each boot. (VM moves with it: its reading in the main-reading ticks comes
    about 6 µs later than in the others.)
  - **Fixed the same night:** the main reading is taken every 5th tick. An odd period alternates
    the parity at every reading, so each window holds both halves equally, whatever the power-on.
    Both builds clean, the tick still free of flash calls. Not on the board yet.
- [x] With that build: the supply fixed, toggle the track power off and on 8-10 times, an `mcur`
      after each. VM and the current should no longer jump between two levels about 1 % apart
      (a few tenths of a % is the load and the supply's own drift). **2026-10-30, the user: "seems
      to work".** Then the calibration as above, with `mcal <loaded> <no load>`: it rescales from
      the factor in use, so the x0.8957 does not need clearing first.

### B9. Against the v1C board (the README's bench plan)

On the same layout wiring:
- [x] At each J201 setting, at no load and at 8 A, at the far end of a real bus: edge time,
      overshoot, ringing, and S-9.1's slope and half-bit timing. VM off before moving the jumper.
      Fit the snubbers (R210/C212, R211/C213; start at 2.2 Ω, 2.2 nF) only if the bench shows ringing.
      Seen at 3-4 with a load (B7's `sp1`, `sp2`, every edge): TP201 crosses fast, 0.4-0.6 V past
      the rail (the body diode), then 0.7 µs later bounces to 5-9 V, mid-supply, for 0.1-0.2 µs.
      Once the diode's current dies out the output floats until the incoming FET turns on: B2's
      no-load "foot", now later. A decoder sees the rail-to-rail voltage, so look at CH1 on J1.1,
      CH2 on J1.2, both grounds on J1.3, and the math CH1 − CH2, to see how far the bounce dips.
      The faster settings should shorten it.
      The scope is a Hantek 6022BE with OpenHantek6022, rated 20 MHz. Its records are 20,000 samples,
      with no memory depth to set: 30 MS/s with CH1 alone, 15 MS/s with both channels or CH2 alone.
      What it draws between samples is interpolation, so the CSV is all the data there is, and a
      faster timebase or a screenshot adds nothing. A half-bit is a whole number of samples at these
      rates, so only the interrupt's jitter and each new save move the sample phase. Lining up a
      record's edges gives a finer picture than one edge, up to the scope's bandwidth, and a second
      save adds more.
      With a ×10 probe use 5 V/div (±25 V, 0.2 V steps): 2 V/div clips at ±10 V.
      Wiring: 19 ft of 12 AWG in a loose loop, far end on a terminal strip beside the card, scope
      grounds on a wire from J1.3. VM by the bench supply. Sweeps at RBW 600 kHz, attenuation auto,
      Max Hold about 20 scans (tinySA-App, 1-350 MHz).
      **J201 3-4, no load, 2026-11-01** (VM 11.94 V, far end open; `j34_noload_rails.csv`, 83 ns):
      - Rails ±12.0-12.2 V, one zero crossing per edge. Through ±4 V, 28-52 V/µs (S-9.1: 2.5).
      - The rail going up moves first, 200-300 ns before the rail going down, so each transition
        has a step near 0 V (both rails high) for 150-200 ns: about 440 ns from −11 to +11.5 V.
      - Each rail rings about ±1 V against GND at about 7 MHz for about 1 µs (13.06 V and −1.08 V at
        worst), in phase on both, so across the rails it is only about 0.4 V over the level.
      - '1' halves 56.4-59.5 µs, '0' halves 115.2-117.3 µs; one pair 3.1 µs apart (S-9.1: 3), the
        open late-edge item (B2).
      - Sweeps: the station with the track off is no higher than the room, about −90 dBm at both
        spots. With the track on, 1 cm over the FETs and R201 (`j34_noload_fets_b`): about −82 dBm
        from 2 to 10 MHz, −84 to 20 MHz, −87 to 30 MHz, −86 at 30-50 MHz, near the floor above. At
        the cable spot (`j34_noload_end`, supply left at 14.5 V): the floor, apart from the narrow
        peaks below.
        `_a`, apparently taken with CH2's probe still on ×1, read 1-2 dB higher.
      - Also with the track on, not from the edges: narrow peaks at 53.1, 106.3, 159.6, 212.4, 265.3
        and 318.9 MHz (−76 to −85 dBm), the same in both sweeps. Too narrow for the bridge's edges;
        perhaps a clock inside a chip that only runs with the track on (U201, U7's detector side).
        Not located. At 8 A they sit about 0.4 % lower (about 52.9 MHz), as a free-running clock in
        a warmer chip would.
      **J201 3-4, 8 A, 2026-11-01** (VM 14.52 V, `mcur` 8438 / 7963 mA, "nFAULT low 0, chops 0";
      `j34_8A_rails.csv`, 83 ns; `j34_8A_timing.csv`, 20 ms at 1 µs):
      - At the load +13.0 / −12.6 V. One zero crossing per edge, and nothing goes backwards by more
        than 0.6 V across the rails, so the bounce B7 saw on TP201 does not show here.
      - The edge is the bus's, not the driver's: a step of about 9 V in under 1 µs, then the rest
        with a time constant of about 3 µs (about 5 µH of cable and load into 1.6 Ω). Through ±4 V,
        3.9-4.3 V/µs, against no load's 28-52 (S-9.1: 2.5). J201 cannot change this. The slope goes
        as V² / (I × L): about 2.7 V/µs at 12 V and 8 A on this bus, and a longer bus with all the
        load at its end would fall under 2.5. Any 8 A driver would do the same.
      - The high rail kicks to 18.9 V against GND (16.6 V on the other rail) for up to 250 ns at each
        switching, when the other rail flips first: on both rails together, not across them.
      - **Half-bits fail S-9.1.** 12 of 253 edges came 2.8-10.3 µs late, at no regular spacing. '1'
        halves 47.6-68.3 µs: 19 of 170 outside 55-61 µs, 8 outside the decoders' 52-64 µs. '0' halves
        110.3-121.4 µs. Not the card or the load: at no load the same day (`j34_noload_timing.csv`,
        the supply left at 14.5 V, 20 ms) 19 of 267 came late, worst 21.8 µs: '1' halves 35.7-79.8 µs,
        23 of 198 outside 55-61 µs, 12 outside 52-64 µs. B2's capture of 2026-10-28 had 5 of 136,
        worst 6.6 µs. This is B2's open late-edge item (Core 1's interrupt latency), and it needs its
        own fix. So about 93 % of edges are within 3 µs now, against the firmware's own 99.7 % on
        2026-09-26 (`work_plan.md` Phase 10; measured differently).
        **Found, 2026-11-01** (a diagnostics build's `timing`, with a new late-tick recorder: how late,
        and the address Core 1 was interrupted at). The tick itself runs 15 µs at most; it starts
        late. 3.5 % of ticks start 3 µs or more late, worst 33 µs, on the Status and Throttle pages
        alike. Most point at `tud_task_ext`, just after its queue read's critical section: Core 1's
        console polled `Serial.available()` on every pass of `loop1`, and SerialUSB's calls run
        `tud_task()`, from flash, with interrupts off for that read. Next,
        `RP2350DccDriver_current_take_window()` (7-13 µs, every 5 ms: interrupts off, from flash).
        **Fix:** USB input is read on Core 0 (`ConsoleOut_usb_poll()`) into the
        queue the display's typed lines use, and that function runs from RAM. Printing from Core 1
        still reaches `tud_task()`, while it prints.
        **On the board, 2026-11-01** (the same diagnostics build, Status page, 14 s): tick to tick
        within 3 µs 241235 of 241275, 99.98 % (94.97 % before); ticks 3 µs or more late 114, 0.05 %
        (3.5 %); worst 18 µs (33). Of the last 32 recorded, 26 are 3-4 µs at unrelated flash addresses
        around `loop1`: the interrupt waiting out a flash fetch, nothing holding it off. The last 6,
        3-18 µs, are in `__wrap__realloc_r`, `free` and `tud_task_ext`: the console taking in the
        `timing` line itself (String work, interrupts off in the core's malloc lock). So a typed command
        can still spoil a packet or two; left as it is. RailCom's timer steps: worst 5 µs late, none
        over 10 (GAP 11, CH2 8 before). Not moved, so not from the lateness: "Channel 1 drain ran late"
        in 15.4 % of cutouts (16.9 %; CH1's own step was at worst 5 µs late, so the label overstates
        it; cause not looked at, POM reads pass), and the UART's dropped entries, 0.76 per tick (0.86).
        **Scope, the same build, no load** (`fix_noload_timing.csv`, 400 ms, 5157 edges): '1' halves
        55.6-60.5 µs, all 3848 inside 55-61; '0' halves 113.4-118.7 µs. At this timebase OpenHantek
        averages over each 20 µs point, so an edge's position is read from its point's level; a crossing
        between points would give 37 false outliers here. The level method gives the old capture's
        counts exactly (`j34_noload_timing.csv`: 23 outside 55-61, 12 outside 52-64). The last edge
        before each cutout and the first after it are left out: no settled level beyond them.
        **Normal build, J201 1-2, 400 ms** (`fix_normal_noload.csv`, `fix_normal_8A.csv`), against S-9.1
        table 2.1 (`../OpenDccCLib/documentation/specs/`, Apr 30, 2025), which has three limits for what
        a station transmits:
        - t1, a '1' half 55-61 µs. No load: 3824 halves, 54.2-61.7 µs, 2 outside, from one edge 3.7 µs
          late. 8 A: 3825, 55.0-60.7 µs, 1 outside, at the limit, just after a cutout. None outside the
          decoders' 52-64.
        - t0, a '0' half at least 95 µs: 113.1-118.9 µs.
        - t1d, the two halves of a '1' bit within 3 µs (decoders: Tr1d, 6 µs), not checked here before:
          8 of 1459 bits over 3 at no load, 8 of 1459 at 8 A, 0.55 % (`j34_noload_timing.csv`, before the
          fix: 17 of 81). Nearly all are 3-4 µs; the worst is 7.6 µs, that late edge, the only one over
          6. An edge late in mid-bit counts twice, so 2 µs late is enough, and the scope's noise adds to
          these. What is left is the 2-4 µs the flash fetches cost.
        **Early tick:** the alarm fires 4 µs before each tick is due
        (`DCC_TICK_EARLY_US`) and the tick waits in RAM for its microsecond, so a delay up to that long
        no longer reaches the edge. It costs Core 1 about 7 % of its time. A cutout's steps come 26, 80,
        177, 193 and 454 µs after the tick that arms it, so none falls in a wait. `timing`'s late list
        now counts ticks 1 µs or more late: those the early start did not cover.
        On the board, 2026-11-01 (diagnostics build, 11 s): 190660 of 190669 ticks within 1 µs of the
        last one + 58, none at 2-3 µs (3 % before). 6 ticks late, 3-15 µs, all in `_commit` and the core's
        memory functions: the console printing `timing clear`'s answer and taking in the next line.
        RailCom's steps: worst 3 µs late. That run was on the 6 Ω load, so no decoder could answer (no
        frames since boot, and one dropped UART entry per cutout, against about 30 with a loco on the
        track, which is where those entries come from).
        **Normal build with the early tick, 2026-11-01** (J201 1-2, 400 ms; `early_noload.csv`,
        `early_8A.csv`). All three of S-9.1's limits pass, at no load and at 8 A:
        - t1: '1' halves 57.8-58.2 µs, both (3785 and 3752 halves).
        - t0: '0' halves 115.9-116.2 µs and 115.8-116.1 µs.
        - t1d: the two halves of a '1' bit within 0.3 µs, both (1413 and 1404 bits).
        So the level method's own noise is about 0.2 µs at most, and the spread above was real.
        RailCom on the track, a loco at address 3: `presence` PRESENT, heard 407x; `pomread 3 1` read 3 in
        27 ms. A typed command can still make a few edges late (up to 15-18 µs seen).
      - Sweeps at the FET spot: −68 dBm at 2-10 MHz, −72 to 20 MHz, −75 to 30 MHz, −78 at 30-50 MHz,
        −86 at 50-88 MHz, the floor above: about 13 dB over no load. Two holds back to back agree
        within 1 dB in every band, so about 20 scans is enough. At the cable spot (`j34_8A_end`):
        −82 dBm at 2-5 MHz, −84 to 10 MHz, −87 to 20 MHz, small peaks near 13 and 26 MHz, the floor
        above 30 MHz.
      **J201 1-2, 2026-11-01** (no load VM 11.95 V; 8 A VM 14.44 V, `mcur` 8495 / 8100 mA; "nFAULT
      low 0, chops 0" both; `j12_*`):
      - No load: −80 % to +80 % across the rails 0.48-0.58 µs (3-4: 0.35-0.50), through ±4 V
        48-62 V/µs, one zero crossing per edge. The ringing against GND is far smaller: −0.27 to
        12.86 V (3-4: −1.08 to 13.06 V). The rail going up still leads by about 250 ns.
      - 8 A: the edge is the same as at 3-4, as it should be: 3.9-4.2 V/µs, 6.5-6.8 µs. The kick
        against GND is lower: 16.5 V (3-4: 18.9 V).
      - Sweeps against 3-4. No load, FET spot: 1-3 dB lower up to 20 MHz, about 1 dB higher at
        20-50 MHz. 8 A, FET spot: the same at 2-5 MHz, about 2 dB lower at 5-20 MHz, 3-4 dB lower at
        20-50 MHz. 8 A, cable spot: 3-4 dB lower up to 20 MHz, the peaks near 13 and 26 MHz 5 dB lower.
      - `mcur`'s no-load peak read 1510 mA in one second (average 14 mA; 3-4: 72 mA). It did not come
        back at the next setting (71 mA, read a few seconds after power-on), so likely a power-on
        inside that second.
      **No jumper, 2026-11-01** (no load VM 11.95 V; 8 A VM 14.46 V, `mcur` 8475 / 7721 mA; "nFAULT
      low 0, chops 0" both; `jhz_*`):
      - No load: −80 % to +80 % across the rails 0.10-0.20 µs, and now the open bus rings, with a
        period of about 150 ns for about 1 µs: up to 9.6 V over the level, 21.7 V across the rails at
        VM 12 V. Each rail swings −12.4 to +20.1 V against GND. No second zero crossing at an edge
        (the cutouts' noise crosses zero, so count edges only). If that scales with VM, it is about
        43 V across the rails at int_v1's 24 V, on a lightly loaded bus.
      - 8 A: the load damps it across the rails (the level + 0.2 V; 3.8-4.2 V/µs, as before), with
        backward steps up to 3 V. Each rail −6.1 to +22.4 V against GND.
      - Sweeps against 3-4. No load, FET spot: 5 dB higher at 5-10 MHz, 9 dB at 10-20 MHz, 12-14 dB
        at 20-50 MHz. 8 A, FET spot: 9 dB higher at 2-5 MHz, 2 dB at 5-20 MHz, 4-7 dB at 20-88 MHz.
        8 A, cable spot: 3 dB higher at 2-5 MHz and 20-30 MHz. No load, cable spot: still the floor.
      - So the fast settings cost a lot and buy nothing: S-9.1's slope is met by far at the slow ones,
        and at the bus's 8 A nothing helps. 5-6 is faster still and was not run (it would also need
        SP looked at again); no snubbers are needed at the slow settings.
      **Picked: J201 on 1-2 (the user, 2026-11-01)**, up to 4 dB quieter than 3-4 at 8 A, with less
      ringing on the rails. Its slower edges only make SP easier, so B7's SP check is not repeated.
      Still to check at 1-2, since B7 and B8 ran at 3-4:
      - [x] 15 minutes at 8 A: the FETs, D5/D6 and U201 with the thermocouple, against B8's figures
            (D5/D6 44 °C, the other parts about 37 °C, U201 39 °C), and `mcur` still "chops 0".
            **2026-11-01:** D5 42 °C, D6 41 °C, the FETs 34 °C, U201 36 °C, all under B8's at 3-4,
            so the slower edges' extra switching loss does not show. `mcur`: VM 14.40 V, 8480 / 8085 mA,
            "nFAULT low 0, chops 0", offset 77.9 mV.
      - [x] A quarter at the far end, dropped on the running track and with the track turned on into
            it: both trip on the count.
            **2026-11-01** (the cable on the layout's power block, the layout's supply): two shorts,
            each "its fault line fell 159 times in 5 ms" (2037 and 1983 mA average shown), power cut
            after 30 ms, Emergency Off sent.
- [x] RailCom reads in the district.
      **By 2026-11-01** (J201 on 3-4): a locomotive on the track ran, and RailCom saw it and reported
      its address (the user). To repeat at the J201 setting this section picks.
      **2026-11-01, J201 on 1-2, on the layout** (no capture at the rails: the scope does not reach):
      2378 (long) shows only after the throttle commands it, then enters and leaves again and again:
      "last heard 1289 ms ago, heard 49x, 34 of them after a packet for a different address".
      Not the card: once a command has been sent the library's refresh pacing sends that slot only
      every 60-120 packet cycles (0.4-0.8 s), an address takes two of those (ADR1, then ADR2), and the
      presence timeout was 2 s. **Passed at 1-2:** with `pexit 5000` the exits stopped (events sent
      stayed at 28), with 102 more sightings in a minute, the loco stopped. `pomread 2378 1` answered
      five of five (28-734 ms). With `loco 5` commanded, 2378 was still heard, 10 ms before the
      reading. The default is 5 s since (2026-11-01); a board keeps its stored value until a CDI
      write or `cfgdefaults`.
- [x] Emissions with a near-field loop probe, against v1C: dropped (the user, 2026-11-01). v1C uses a
      different driver, so the comparison would say nothing about this one.
      Alt v2's own sweeps, 2026-11-01, kept for reference (the 6 Ω load,
      VM about 12 V, J201 on 1-2, RBW 600 kHz, attenuation auto, Max Hold about 20 scans). 1 cm over
      the FETs and R201 (`j12_6ohm_fets`): −73 dBm at 2-5 MHz, −78 to 10 MHz, −80 to 20 MHz, −81 to
      30 MHz, −82 at 30-50 MHz, the floor above 50 MHz. At the cable spot (`j12_6ohm_end`): −86 dBm at
      2-5 MHz, the floor above.

### B10. Layout run

- [x] As Phase 6: JMRI throttles, two locomotives together, RailCom, POM.

### B11. Again on the final firmware

Added 2026-11-02. On the firmware with the late-edge fix and the early tick (B9), only these have
run: the S-9.1 captures at no load and 8 A, RailCom presence, and one POM read. The tick takes the
readings behind both the trip and the programming track's ACK, and the early tick costs Core 1 about
7 % of its time. Passing is expected; nothing has measured it. The normal build, J201 on 1-2:

- [x] Layout run: JMRI throttles, two locomotives together, RailCom, POM. B10's box dates from
      2026-10-29, before B7-B9.
      **2026-11-02** (normal build, core 6.3.2, CRC-32 017e8c8b; the user): passed, 143 and 2378 together on
      JMRI throttles. POM from JMRI on 143 with both held: reads 382, 384, 379 and 35 ms, writes 854 and 504 ms,
      all answered and read back (so most reads took a second attempt; console reads with no throttle held
      took 28 and 29 ms). With the main track off a read ends at once, "0x1021 main track power is off".
- [x] A quarter at the far end, dropped on the running track and with the track turned on into it:
      both trip on the count, as in B9 ("its fault line fell 159 times in 5 ms", power cut after
      30 ms, Emergency Off sent). B9's two shorts came before the fix.
      **2026-11-02** (core 6.3.2, the stream running on): both on the count, 30 ms, power cut, Emergency Off
      sent. Dropped on the running track: 175 falls in 5 ms (2552 mA average shown). Turned on into it:
      158 falls (2670 mA).
- [x] Presence with two locos (a Channel 2 reply counts as a sighting since 2026-11-02): 2378 and 143 on the
      track, the main track on, no throttle needed, since remembered locomotives are in the refresh cycle
      from boot. `presence` lists both as PRESENT and they stay. Loco 3 (remembered, not on the track) does
      not show. Take 143 off: it leaves within the exit timeout, and 2378 stays.
      **2026-11-02** (the user): passed. Both entered right after the first power-on with no throttle, 143 left
      and came back with the loco, and with the track power off both left and on again both entered.
- [x] A CV read and a write from JMRI on the programming track, a decoder on J2 (B5, and B7's read
      right after boot), with the main track off and with it on: the main track's stream runs behind
      both since 2026-11-02.
      **2026-11-02** (normal build; the user). Main track on: CV 8 → 151, CV 7 → 255, CV 31 = 0 and CV 32 = 255
      written, CV 261-264 → 174, 0, 0, 1, CV 1 → 100, 101 written and read back, 100 restored. Main track off:
      CV 1 → 100, 101 written and read back, 100 restored. Reads 1.0-2.8 s, writes about 220 ms.

Optional, to close what B9 left:

- [x] The edges next to a cutout. B9's 400 ms analysis leaves out the last edge before each cutout
      and the first after it (no settled level beyond them). A few 20 ms records (1 µs points) at
      no load cover them.
      **2026-11-02**, from the repeater's records below instead (J3 follows the same two pins; 0.5 µs
      points, two cutouts, no 8 A): the 8 halves before each end bit's edge 57.9-58.1 µs, the two after
      the cutout's first edge 57.9-58.1 µs, and that edge on the 58 µs grid.
- [x] A diagnostics build, a loco on the track, `timing`: "Channel 1 drain ran late" was about 15 % of
      cutouts (cause not looked at; POM reads pass), and no diagnostics run has had a loco on the
      track since the early tick. See whether it moved.
      **2026-11-02:** it was not lateness. The 15 % came from counters since boot over cutouts since
      `timing clear`: the true share was 4.9 % of frames, the cutouts after a loco's packets, where 0x80 and
      the decoders' two bytes made three. See the power on/off box. The counter now reads "held more than
      2 bytes".

## The repeater (J3), Phase 8

J3 is a 2-pin header: pin 1 ALT_L, pin 2 ALT_H. R7 and R8 are 100 Ω as built and there is no bleed
resistor; 2.2 Ω fits their 2512 pads, and a 10 k can go across J3 (`work_plan.md` Phase 8 has the
bench items). One thing to look at there: U1 is always awake, and the firmware holds MAIN_ENABLE
high while the main track is off, so J3 carries DC (±VM through R7/R8) whenever the main track is
off: at boot, after Emergency Off, after a trip. `RPiPico_CS_int_v1` is wired the same way.

Not run yet beyond A4's static check, and this card is the only place to try it before int_v1 is built
(added 2026-11-02). These run on the card as built, 100 Ω and no bleed, since no 2.2 Ω parts are on
hand (the user, 2026-11-02). The cutout and the DC carry over to int_v1: 2.2 Ω is the same path with
less in it. VM 12 V. Probes: CH1 on J3 pin 1, CH2 on J3 pin 2, math CH1 − CH2. Both pins are bridge
outputs, so the clips go on GND only, never on J3.

- [x] Main track on, nothing on J3: ±VM. With 100 Ω across J3 (A4's 94 Ω will do): about ±4 V, VM/3.
      **2026-11-02** (VM 12.2 V; `rep_noload.csv`, `rep_94R.csv`, 10 ms at 0.5 µs): ±12.2 V; into 94 Ω
      ±3.8-3.95 V (VM × 94/294 is 3.9 V), the pins settled near 4.1 and 8.0 V against GND. '1' halves
      57.8-58.2 µs, '0' halves 115.9-116.2 µs.
- [x] The cutout on J3: both pins near 0 V against GND, which tells a brake from a float, starting
      26-32 µs after the packet's end bit and ending 454-488 µs after it, as on the rails in B2. So far
      the cutout has been seen only at a DRV8874's own outputs (2026-08-26), not through R7/R8 and
      the TVS.
      **2026-11-02:** a brake, no load and into 94 Ω (one cutout in each record): each pin within 0.03 V
      of GND on average, under 0.2 V at any point. It starts 26.6 and 26.7 µs and ends 454.8 and
      455.3 µs after the end bit (B2 on the rails: 27.4 and 455.3 µs). The next edge is at 464.1-464.2 µs,
      8 × 58: the bits run on behind the brake, so the fourth '1' bit's last 9 µs come out after it
      ends, in the polarity that half had. The same 9.0 µs on the rails (`B2b data 2.csv`). S-9.3.2's end
      limit of 454 µs allows it, and its figure runs the cutout over four '1' bits.
- [x] A dead short at J3, main track on: about 60 mA, too little for U1 to chop, and 0.36 W in each of
      R7/R8. Stay at 12 V: at 24 V they would take 1.44 W each. The main track and the station carry on.
      **2026-11-02** (the user): no effect on the main track or the station.
- [x] Main track off (boot, Emergency Off, a trip): measure the DC on J3 with the 100 Ω on and with
      nothing on. Note what it would mean for a booster on the cable.
      **2026-11-02** (`rep_off.csv`, `rep_off_94R.csv`): steady, no edges, 12.2 V across J3 with nothing
      on it and 3.9 V into 94 Ω (the pins 8.0 and 4.1 V). To a booster that is a stuck input
      (`booster_node_design.md` §6): its bridge holds DC on its track until its edge watchdog cuts it,
      21-29 ms (S-9.1.2 allows 30), and its firmware reports "no DCC input". From the booster's design:
      its watchdog is not bench-checked yet. Its input carries no more than in DCC, where one LED is
      always lit too.
      **So every booster goes off with the station's main track, whatever LCC does. That is against the
      user's decision of 2026-10-10** (`work_plan.md` Phase 16: a trip affects only its own district by
      default). The hardware does its part: U1 stays awake and follows MAIN_PHASE whatever MAIN_nSLEEP
      does. The firmware stopped it: `_apply_power()` called the library's `power_off()`, which stops the
      bit encoder. A firmware matter, so int_v1 needs no change. Fixed 2026-11-02, below.

**The stream runs on with the main track off (firmware of 2026-11-02, `work_plan.md` Phase 16).** The DCC
stream starts at boot and runs for as long as the station runs, and the main track's on and off are
MAIN_nSLEEP alone. So J3 carries DCC and its cutouts at boot, after a trip and through an Emergency Off. A
hung or rebooting station still leaves DC, which is what a booster's watchdog is for. Load it over USB, then:

- [x] Main track off, from boot: J3 as in `rep_noload` (a 10 ms CSV at 0.5 µs: edges on the 58 µs grid, a
      cutout at the same timing), and nothing on the rails (`mcur` 0 mA, D101 and D102 off).
      **2026-11-02** (`rep_noload2.csv`, core 6.3.2): `mcur` "power off", track voltage estimate 0 V. J3
      ±12.3 V: '1' halves 57.8-58.2 µs, '0' halves 115.9-116.2 µs, two cutouts from 27.1 and 27.5 to 454.9 and
      455.4 µs after the end bit, each pin within 0.05 V of GND, the next edge at 464.0 µs.
- [x] Power on and off a few times from the display: the rails come and go, J3 never stops. At each power-on
      `mcur` as in B2 ("nFAULT low 0", no odd peak). A loco runs after power on, and `presence` and `pomread`
      work.
      **2026-11-02 (core 6.3.2).** Power is fine: JMRI's button and the display, "nFAULT low 0,
      chops 0" throughout. A power-on second's peak read 1271 mA at an average of 0, as B9's 1510 mA did at
      J201 1-2. But 2378 (long) entered `presence` twice and left each time, 5 s on, and four POM reads of CV 1
      from LCC ended "0x2033 no RailCom reply" (1.4 s each). `pomread 2378 1` answered five of five on
      2026-11-01.
      **Not the stream, and not the phase.** With 2378 and 143 on the track, one of
      27 attempts on 2378 answered and two of 9 on 143, and turning 2378 around changed nothing. The firmware
      from before the stream (c2c1967, the display's throttle, JMRI not connected) fails the same way: over
      six power-ons, the first among them, 10 of 64 attempts answered, one or two in each power-on, so no
      power-on is better than another. Every answer on record comes about 27-34 ms into its attempt
      (34, 381-385, 730-733, 1082-1084 ms), which is the cutout after the read's SECOND transmission. B9's
      move of USB input off Core 1 made `loop1()` fast enough that the
      scheduler dispatches the next packet in the tick before the cutout is armed. The reply test then took
      the cutout after that second transmission for one following an idle, and threw the answer away; an
      answer got through only when something held `loop1()` up (a pass averages 39 µs, against the 58 µs
      window). Fixed in `RP2350DccDriver_railcom_timer_start()` (a dispatch under 1 ms old is the next packet).
      **That was real but not the main cause** (`pomtrace` on that fix, 5 reads, 17 attempts): 4 answers taken,
      2 ignored because they came after one of the loco's own later packets, and 11 with no POM datagram
      at all. The trace shows why. Channel 1 reads as junk on nearly every cutout, idle ones too ("80 C4",
      "80 E0", `rcverbose` result 3, invalid codeword). A reply is taken only with "drains 2+6". After the
      loco's own packets Channel 2 comes back result 6, too many bytes, and its window holds only 6: the
      firmware was moving Channel 1's extra bytes into Channel 2, assuming its drain had run late, though the
      drains were on time. The same extra-byte share (4.9 % of frames) was there on 2026-11-01. Fixed: an
      on-time drain's bytes stay Channel 1's (`_rc_publish_frame()`).
      **POM passed with that fix, 2026-11-02:** 2378 and 143 on the track, 6 reads of CV 1, all answered on
      the first attempt, 30-42 ms, all 3, at "drains 3+6". Two more answers came unasked after the loco's
      own later packets (ignored). `rcraw`: the answer is in the cutout after the read's second transmission,
      the first one getting a DYN datagram. On the normal build afterwards, with both locos: 28 and 29 ms.
      **Presence passed with one loco, 2026-11-02.** `RC_test.csv` (J5.2 and J3, 100 ms, 14 idle cutouts): RX
      is low all the while the track is driven, with a loco drawing current, and goes high 5-10 µs after the
      brake, then stays high to the cutout's end. So the last edge starts a frame and the brake ends it about
      32 µs on: the receiver read 0x80 on every cutout (`rcraw`: every idle cutout "drains 1+0, 80"). Dropped
      since, at Channel 1's opening (`rx_enable()`): idle cutouts now "drains 0+0, noise 1". After a packet for
      ANY loco there were two more bytes, garbage with both locos on the track ("F9 F6", "DF 40"), none after
      idles. With 143 off the track they read as they should, in turn, even after packets for other
      addresses: "9C 95" (ADR1) and "95 93" (ADR2). 2378 entered `presence` and stayed, heard 317x then 391x;
      two POM reads answered in 30-32 ms. So with two locos the decoders collide in Channel 1, as S-9.3.2 says
      they will (an address in Channel 1 works only with the decoder alone on the detector's section). Why
      2378 got about 100 sightings a minute on 2026-11-01 with both on the track (the user) is not explained.
      So a Channel 2 reply now counts as a sighting as well (the user, 2026-11-02; B11's box, passed). A loco
      has run on this firmware in B11's layout run.
- [x] A trip (B11's quarter): the main track off and held, and J3 still carrying DCC. A CSV after the trip.
      **2026-11-02** (`rep_noload3.csv`, after a trip): the main track off and held. J3 ±12.3 V: '1' halves
      57.8-58.2 µs, '0' halves 115.9-116.1 µs, a cutout from 27.7 to 455.6 µs after the end bit, each pin
      within 0.05 V of GND, the next edge at 463.9 µs. The same phase at the cutout as `rep_noload2`, a reboot
      and several power-ons earlier.
- [x] The same image again through the web page, with this firmware running. Flash writes stop Core 1 for
      moments, now with the stream and its cutouts running: the upload finishes, the CRC matches at the
      reboot, and J3 comes back.
      **2026-11-02** (the user): the update worked as expected. J3's DCC was abnormal during the upload, flat
      during the reboot, and normal again after. Expected: the flash writes stop the stream for moments, and
      the upgrade announces Emergency Off first, so boosters that follow it are already off.

These cannot run at 100 Ω, so they wait for int_v1's 2.2 Ω (`work_plan.md` Phase 8): ±8.5 V or more into
100 Ω (the load sees VM/3 here, ±8 V even at 24 V), and U1 chopping at about 475 mA in a dead short
(two 100 Ω hold a short far below that).

Against the Booster's input stage: waits for the Booster (`work_plan.md` Phase 8).

## Known before the bench

1. **The supply voltage is measured only while the programming track is off.** U120 puts GP28 on
   VM_SENSE only while SVC_nSLEEP is low. The firmware powered the programming track at boot and
   kept it powered, so in normal running `mcur` said "no reading yet". The reading comes from the
   58 µs tick, which keeps running since 2026-10-28 (`exit` never undoes the boot's start). Since
   2026-10-30 the programming track starts off (the user), so the supply is read from boot until
   the first programming request or `enter`.
2. **J3 carries DC while the main track is off** (above; measured 2026-11-02).
3. **Settings carry over** from the Node board's EEPROM (B0).
4. **USB** for the first alt v2 image and for going back (B0).
