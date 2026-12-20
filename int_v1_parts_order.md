# Parts order: one RPiPico_CS_int_v1 and one RPiPico_Booster_int_v1

2026-11-02, updated 2026-11-03 to the Mouser project `IntV1_Project_Nov03_0849AM.xls`. Need is exact, for one of
each board, from the netlists KiCad exported on 2026-11-02; Order is what the project buys. What you
have comes from `parts order notes.docx` (2026-10-11), which covers the CS only. I cannot see your Mouser
account, so count section 3. I would add a spare DRV8701E, since alt v2 lost one to a probe slip. The same list
for Mouser's BOM tool, section 1 only, with the Order quantities, is `int_v1_parts_order.csv`.

## 1. Buy

| Need | Order | Part | Mouser | Maker | What | CS | Booster | Note |
|---|---|---|---|---|---|---|---|---|
| 3 | 10 | LMR33630BDDA | 595-LMR33630BDDA | TI | 5 V and injection regulators, 1.4 MHz | U401 U402 | U401 | See section 2 |
| 1 | 10 | SRN6045TA-100M | 652-SRN6045TA-100M | Bourns | 10 uH, for the injection supply | L402 |  | Chosen: fits the footprint; distributors list 4.6 A saturation, 3.2 A rms |
| 2 | 20 | BLM31PG121SN1L | 81-BLM31PG121SN1L | Murata | ferrite, 1206, 120 ohm, 3.5 A | FB401 | FB401 | Chosen: the sheet asks for 3 A |
| 2 | 20 | CC1206KKX5R8BB226 | 603-CC206KKX5R8BB226 | YAGEO | 22 uF 25 V X5R 1206 | C411 C412 |  | On the 12/15 V output. Your 16 V parts do for C405/C406. See section 2 |
| 1 | 10 | SSA34-E3/61T | Check: 625-SSA34-E3 | Vishay | Schottky, 40 V 3 A, SMA, blocks back-feed | D401 |  | **Not SS34-E3/57T, which does not fit.** See section 2 |
| 2 | 50 | RC2512FK-072R2L | 603-RC2512FK-072R2L | YAGEO | 2.2 ohm 1 W 2512, repeater | R7 R8 |  |  |
| 5 | 50 | RT1206FRE074K7L | 603-RT1206FRE074K7L | YAGEO | 4.7 k 1206 | R316 R317 | R316 R317 R506 |  |
| 2 | 100 | RT1206FRE0724K9L | 603-RT1206FRE0724K9L | YAGEO | 24.9 k 1 % 1206, 5 V feedback | R402 | R402 |  |
| 1 | 100 | RT1206FRE079K09L | 603-RT1206FRE079K09L | YAGEO | 9.09 k 1 % 1206, injection feedback | R404 |  |  |
| 1 | 100 | RT1206FRE0740K2L | 603-RT1206FRE0740K2L | YAGEO | 40.2 k 1 % 1206, injection feedback | R405 |  |  |
| 2 | 50 | NUP2105LT1G | 863-NUP2105LT1G | onsemi | CAN ESD protection | D313 | D313 |  |
| 1 | 10 | FFC3B07-40-T | 640-FFC3B07-40-T | GCT | 40-pin display connector | J311 |  |  |
| 1 | 10 | ISO1044BDR | 595-ISO1044BDR | TI | isolated CAN transceiver |  | IC303 |  |
| 1 | 5 | MEE1S0509SC | 580-MEE1S0509SC | Murata | isolated 5 V to 9 V DC-DC |  | PS301 |  |
| 1 | 25 | L78L05ABUTR | 511-L78L05ABU | ST | 5 V, for the CAN side |  | IC306 | A third one; U5 on each board is under Count |
| 2 | 20 | 6N137S-TA1 | 859-6N137STA1 | Lite-On | input optocoupler, gull-wing |  | U501 U502 | The NB1B DIP-8 parts do not fit |
| 2 | 100 | SN74LVC1G08DBVR | 595-SN74LVC1G08DBVR | TI | AND gate |  | U503 U506 | Also fits IC1 on each board, under Count. See section 2 |
| 1 | 25 | SN74LVC1G14DBVRE4 | 595-SN74LVC1G14DBVE4 | TI | Schmitt inverter |  | U504 | See section 2 |
| 1 | 10 | 74LVC1G123DCTRE4 | 595-74LVC1G123DCTRE4 | TI | edge watchdog monostable |  | U505 | See section 2 |
| 1 | 5 | DS18B20Z+ | 700-DS18B20Z | Analog Devices | temperature sensor, SOIC-8 |  | U507 | The NB1B TO-92 parts do not fit. See section 2 |
| 1 | 50 | BAT54WS_R1_00001 | 241-BAT54WS_R1_00001 | Panjit | Schottky, SOD-323, EN hold |  | D501 | See section 2 |
| 1 | 50 | AC2512FK-071KL | 603-AC2512FK-071KL | YAGEO | 1 k 1 W 2512, input resistor |  | R501 | The NB1B through-hole 1 W parts do not fit. See section 2 |
| 1 | 100 | RT0805FRE0724KL | 603-RT0805FRE0724KL | YAGEO | 24 k 1 % 0805, watchdog timing |  | R505 | See section 2 |
| 1 | 50 | CL31B105KBHNNNE | 187-CL31B105KBHNNNE | Samsung | 1 uF 50 V X7R 1206, watchdog timing |  | C506 | No part number on the sheet: my pick, check it |
| 1 | 50 | CC1206JRNPO9BN471 | 603-C1206JRNPO9BN471 | YAGEO | 470 pF C0G 1206, EN hold |  | C505 |  |

## 2. Decided since the notes

- **D401:** Vishay SSA34-E3/61T (40 V, 3 A, SMA). This list first said SS34-E3/57T, which is the larger SMC package
  (DO-214AB) and does not fit the board's `D_SMA`. The 2026-11-03 project file still has that part, so change the
  line there. A 2012 Mouser catalog gives 625-SSA34-E3, so check that number. Diodes Inc's B340A-13-F is the same rating
  and package.
- **U507:** the DS18B20Z+ stays on this build. It is expensive ($6.14) and going end-of-life (your check, 2026-11-03;
  I found no Analog Devices notice). The TMP1826 is the pick to weigh at the 0805 spin: about half the price, the same
  1-Wire commands, a different footprint, not tried on a bench.
- **Changed for the Mouser order, 2026-11-03:** none of these changes the boards. The sheets' part-number fields and
  the Booster's `bom.md` still name the first column.

| Was | Now | Why it fits |
|---|---|---|
| LMR33630BDDAR | LMR33630BDDA | The same part, in a tube of 75 instead of a reel |
| CL31A226KAHNNNE | CC1206KKX5R8BB226 | 22 uF 25 V X5R 1206 |
| 74LVC1G08GV,125 | SN74LVC1G08DBVR | The same pins, in SOT-23-5 |
| 74LVC1G14GV,125 | SN74LVC1G14DBVRE4 | The same pins; its threshold gives the EN hold about 1.5-2.1 us with R504 at 4.7 k (3.2-4.5 us with the old 10 k) |
| SN74LVC1G123DCTR | 74LVC1G123DCTRE4 | `E4` marks the lead-free finish; the same DCT package |
| BAT54WS-7-F | BAT54WS_R1_00001 | Panjit, 30 V 0.2 A, SOD-323 |
| RC2512FK-071KL | AC2512FK-071KL | The automotive version, still 1 k 1 W 2512 |
| RT0805FRE1324KL | RT0805FRE0724KL | The same resistor on a 7-inch reel |


- **L402:** Bourns SRN6045TA-100M. The sheet's footprint is its own, and distributors list 4.6 A saturation against
  the 2 A needed. I did not get Bourns' own datasheet.
- **FB401:** Murata BLM31PG121SN1L, 120 ohm, 3.5 A, 20 milliohm, on both boards.
- **C302:** your Nichicon UCV1V471MNL1GS is 8 mm by 10 mm, so it fits CP_Elec_8x10.5. Both boards need one.
- **IC303 on the CS:** the MCP2562FD, as the value says. The part-number fields are empty now.
- **IC305, both boards:** a 24LC256 EEPROM, as on every board so far, and the sheets say so since 2026-11-02. FRAM has
  only been tried on the nodes and costs too much here. The pinout is the same, and the firmware expects a 24LC256.
  It must be the narrow /SN package: /SM is 208 mil and does not fit.
- **J201 is gone from both boards** (2026-11-02), with R205 and R206: R204, 33k, goes straight from U201's IDRIVE to GND.
- **R7/R8:** the sheet's fields already say RC2512FK-072R2L. Its Mouser field is empty.
- **The NB1B parts** that arrived for the old design were listed as through-hole (DIP-8 6N137, TO-92 DS18B20, 1 W
  axial resistors, P6KE33CA). None of those fits this Booster, whose footprints are SMD. Its SMBJ33CA are under Count.
- **R504 on the Booster is 4.7 k** (2026-11-12; it was 10 k): YAGEO RT0805FRE074K7L, Mouser 603-RT0805FRE074K7L. The
  shorter hold brings the cutout's start to about 28-30 µs. It is not in the 2026-11-03 order, and the 4.7 k already
  bought (RT1206FRE074K7L) is 1206, while R504's pads are 0805. Buy one 0805 with the next order; for the first build,
  a 1206 soldered across the 0805 pads by hand will do.

## 3. Count against what you have

Alt v2 used one set of the power stage and the RailCom detector from your 3 October order (282302419). These
are totals for both boards, so compare them with what is left. Anything short goes on the order.

| Need | Value | Footprint | Part number on the sheet | CS | Booster |
|---|---|---|---|---|---|
| 2 | ABM-40MHZ | ABM3 | ABM3-40.000MHZ-B2-T | Y301 | Y301 |
| 2 | M7 | D_SMA | LCSC C22448047 | D309 | D309 |
| 8 | US1M | D_SMA | US1M-M3/5AT | D7 D8 D9 D10 | D7 D8 D9 D10 |
| 4 | SMBJ33CA | D_SMB | SMBJ33CA/TR13 | D3 D4 | D3 D4 |
| 2 | 10V Zener | D_SOD-323 | MM3Z10B | D1 | D1 |
| 2 | 0ZCG0050AF2C | FUSC4632X70N | 0ZCG0050AF2C | F301 F302 |  |
| 2 | DRV8874PWPR | HTSSOP-16-1EP_4.4x5mm_P0.65mm_EP3. | DRV8874PWPR | U1 U105 |  |
| 1 | EH_B3B-EH-A | JST_EH_B3B-EH-A_1x03_P2.50mm_Verti | The Booster's only: the CS board has no J307 (checked 2026-11-14) |  | J307 |
| 2 | L78L05ABUTR | L78L05ABUTR | L78L05ABUTR | U5 | U5 |
| 2 | L79L05ACUTR | L79L05ACUTR | L79L05ACUTR | U4 | U4 |
| 4 | MTJ-880X1 | MTJ880X1 | MTJ-880X1 | J301 J302 | J301 J302 |
| 1 | MC 1,5/ 2-G-3,5 | PhoenixContact_MC_1,5_2-G-3.5_1x02 | LCSC C409115 | J2 |  |
| 2 | MSTBA_2,5_2-G-5,08 | PhoenixContact_MSTBA_2,5_2-G-5,08_ |  | J6 | J6 |
| 2 | MSTBA 2,5/ 3-G-5,08 | PhoenixContact_MSTBA_2,5_3-G-5,08_ | 1757255 | J1 | J1 |
| 2 | Raspberry Pi Pico 2 W | RPi_Pico_SMD_TH_RF_Keepout | The Booster's is a plain Pico 2 (2026-11-14: no radio used) | RPiPico301 | RPiPico301 |
| 2 | SLW8645872ARAND | SLW8645872ARAND |  | J312 | J312 |
| 2 | MCP2518FD | SOIC-14_3.9x8.7mm_P1.27mm | MCP2518FDT-E/SL | IC302 | IC302 |
| 2 | ISO6720BDR | SOIC-8_3.9x4.9mm_P1.27mm | ISO6720BDR | U7 | U7 |
| 1 | MCP2562FD | SOIC-8_3.9x4.9mm_P1.27mm | MCP2562FDT-E/SN: you have 35 | IC303 |  |
| 2 | TPS54228DR | SOIC127P600X170-9N | TPS54228DDAR | IC301 | IC301 |
| 2 | 24LC256 | SOIC127P600X175-8N | 24LC256T-I/SN. Narrow SOIC-8 only (/SN, not /SM) | IC305 | IC305 |
| 2 | LM393BIDR | SOIC127P600X175-8N | LM393BIDR | U6 | U6 |
| 2 | BAT54S | SOT-23 | SBAT54SLT1G | D202 | D202 |
| 1 | SN74LVC1G3157DBVR | SOT-23-6 | SN74LVC1G3157DBVR | U120 |  |
| 2 | 74LVC1G08GV,125 | SOT95P275X110-5N | 74LVC1G08GV,125 | IC1 | IC1 |
| 2 | DMG2305UX-7 | SOT96P240X115-3N | DMG2305UX-7 | Q301 | Q301 |
| 6 | 1P1T_XKB_TS-1187A | SW_Push_1P1T_XKB_TS-1187A | TS11-674-43-BK-160-RA-D | SW301 SW302 SW303 | SW301 SW302 SW303 |
| 8 | CSD18532Q5B | TDSON-8-1 | CSD18532Q5B | Q201 Q202 Q203 Q204 | Q201 Q202 Q203 Q204 |
| 2 | IPD90P04P4-05 | TO-252-2 | IPD90P04P405ATMA2 | Q1 | Q1 |
| 4 | SS10P4-M3/86A | TO-277A | SS10P4-M3/86A | D5 D6 | D5 D6 |
| 2 | DRV8701ERGER | VQFN-24-1EP_4x4mm_P0.5mm_EP2.45x2. | DRV8701ERGER | U201 | U201 |
| 2 | 220u 50V | CP_Elec_10x10.5 | A786MW227M1HLAV011 | C210 | C210 |
| 4 | 100u 35V | CP_Elec_8x10.5 | A768KE107M1VLAE036 | C1 C2 | C1 C2 |
| 2 | 470uF 35V | CP_Elec_8x10.5 | UCV1V471MNL1GS: you have it, 8 x 10 mm, fits | C302 | C302 |
| 6 | 100n 16V | C_0805_2012Metric | 885012207045 | C8 C9 C104 C108 C207 | C207 |
| 6 | 100n 50V | C_0805_2012Metric | CL21B104KBCNFNC | C12 C106 C201 C204 | C201 C204 |
| 2 | 10nF | C_0805_2012Metric | 0805N103J160CT | C113 C114 |  |
| 4 | 1u 10V | C_0805_2012Metric | CL21B105KPFNNNE | C205 C206 | C205 C206 |
| 2 | 1u 25V | C_0805_2012Metric | GRM219R71E105MA88J | C203 | C203 |
| 2 | 22n 50V | C_0805_2012Metric | CL21B223KBANNNC | C11 C110 |  |
| 2 | 22nF | C_0805_2012Metric | 885012207041 | C211 | C211 |
| 8 | 22uF | C_0805_2012Metric | CL21A226MOQNNNE | C4 C5 C6 C7 | C4 C5 C6 C7 |
| 31 | 100nF | C_1206_3216Metric | SH31B104K160CT | C15 C16 C17 C18 C19 C20 C120 C121 C303 C306 C315 C319 | C15 C16 C17 C18 C19 C20 C120 C303 C306 C309 C315 C319 C501 C502 C503 C504 C507 C508 C509 |
| 3 | 100nF 16V | C_1206_3216Metric |  | C404 C410 | C404 |
| 3 | 100nF 50V | C_1206_3216Metric |  | C402 C408 | C402 |
| 2 | 10nF | C_1206_3216Metric | LCSC C1710 | C322 | C322 |
| 17 | 10u 50V | C_1206_3216Metric | C3216X5R1H106M160AB | C3 C10 C13 C14 C105 C202 C208 C209 C401 C407 | C3 C13 C14 C202 C208 C209 C401 |
| 2 | 10uF | C_1206_3216Metric | CL31A106KBHNNNE |  | C307 C308 |
| 1 | 10uF 25V | C_1206_3216Metric |  | C413 |  |
| 2 | 1uF | C_1206_3216Metric | LCSC C28323 | C318 | C318 |
| 3 | 1uF 16V | C_1206_3216Metric |  | C403 C409 | C403 |
| 4 | 22pF | C_1206_3216Metric | LCSC C1804 | C313 C314 | C313 C314 |
| 8 | 22uF | C_1206_3216Metric | LCSC C45783 | C304 C305 C311 C312 | C304 C305 C311 C312 |
| 4 | 22uF 25V | C_1206_3216Metric |  | C405 C406 | C405 C406 |
| 2 | 4.7uF | C_1206_3216Metric | LCSC C1779 | C316 | C316 |
| 2 | LED_Green | LED_0805_2012Metric | LTST-C171GKT | D2 | D2 |
| 6 | LED_Yellow | LED_0805_2012Metric | LTST-C171YKT | D101 D102 D103 D104 | D101 D102 |
| 2 | RED | LED_0805_2012Metric | LTST-C171KRKT | D201 | D201 |
| 2 | LED_Blue | LED_1206_3216Metric | LCSC C2297 | D312 | D312 |
| 5 | LED_Green | LED_1206_3216Metric | LCSC C2297 | D304 D307 D308 | D307 D308 |
| 2 | LED_Yellow | LED_1206_3216Metric | LCSC C2297 | D301 | D301 |
| 2 | 3.3uH | L_1210_3225Metric | 1277AS-H-3R3M=P2 | L301 | L301 |
| 2 | 4.7uH 3.1A | L_1210_3225Metric | 1277AS-H-4R7M=P2, bought for the old 5 V regulator | L401 | L401 |
| 1 | Inject LCC | PinHeader_1x02_P2.54mm_Vertical |  | J303 |  |
| 1 | 12V/15V | PinHeader_1x03_P2.54mm_Vertical |  | J401 |  |
| 1 | I2C display | PinHeader_1x04_P2.54mm_Vertical |  |  | J311 |
| 15 | 10K | R_0805_2012Metric | RT0805FRE1310KL | R2 R3 R6 R11 R15 R16 R17 R18 R107 R108 | R2 R3 R6 R15 R107 |
| 2 | 10K 1% | R_0805_2012Metric | RT0805FRE1310KL | R203 | R203 |
| 4 | 10R | R_0805_2012Metric | RT0805FRE1310RL | R212 R213 | R212 R213 |
| 1 | 15k4 | R_0805_2012Metric | RT0805FRE0715K4L | R113 |  |
| 4 | 1K | R_0805_2012Metric | RT0805FRD071KL | R208 | R208 R502 R503 |
| 2 | 2.2K | R_0805_2012Metric | RT0805FRE132K2L | R209 | R209 |
| 1 | 24k3 | R_0805_2012Metric | RT0805FRE0724K3L | R112 |  |
| 2 | 3.74k 1% | R_0805_2012Metric | RT0805FRE073K74L | R202 | R202 |
| 2 | 33K | R_0805_2012Metric | RT0805DRE0733KL | R204 | R204 |
| 1 | 4.7K | R_0805_2012Metric | RT0805FRE074K7L |  | R504 (since 2026-11-12, section 2) |
| 5 | 47K | R_0805_2012Metric | RT0805FRE0747KL | R1 R110 R207 | R1 R207 |
| 7 | 100K 1% | R_1206_3216Metric | RT1206DRD07100KL | R9 R10 R401 R403 | R9 R10 R401 |
| 2 | 100k | R_1206_3216Metric | RT1206DRD07100KL | R120 | R120 |
| 10 | 10K | R_1206_3216Metric | RT1206FRE0710KL | R21 R22 R309 R313 R314 | R21 R22 R309 R313 R314 |
| 4 | 120R, 1% | R_1206_3216Metric | RT1206FRD07120RL | R23 R24 | R23 R24 |
| 14 | 1K | R_1206_3216Metric | RT1206FRD071KL | R5 R306 R307 R310 R312 R318 R319 | R5 R306 R307 R310 R312 R318 R319 |
| 2 | 22.1K | R_1206_3216Metric | LCSC C865310 | R304 | R304 |
| 1 | 3K | R_1206_3216Metric | LCSC C17661 | R305 |  |
| 2 | 6k8 | R_1206_3216Metric | LCSC C17772 | R315 | R315 |
| 2 | 73.2K | R_1206_3216Metric | LCSC C2849334 | R303 | R303 |
| 2 | 9.1K | R_1206_3216Metric | RT1206FRE079K1L | R121 | R121 |
| 2 | 10m 3W 1% | R_2512_6332Metric | CRA2512-FZ-R010ELF | R201 | R201 |
| 2 | 1.8R, 2W | R_Radial_Power_L12.0mm_W8.0mm_P5.0 | PNP300JR-73-1R8 | R4 | R4 |

## 4. Not on the BOM

These are marked out of the BOM, or are the other half of a connector. Phoenix numbers are from memory except
J1's, so check them.

| Qty | What | For |
|---|---|---|
| 2 | 1x2 2.54 mm header | J327 (MasterPower), each board: a shunt or a switch, since it powers the logic |
| 3 | 2.54 mm shunts | J327 on each board, J303 on the CS. J401 stays open for 12 V, or takes one more for 15 V |
| 2 | Phoenix MSTB 2,5/3-ST-5,08 (1754478, Mouser 651-1754478) | J1 plugs |
| 2 | Phoenix MSTB 2,5/2-ST-5,08 (1757019) | J6 plugs |
| 1 | Phoenix MC 1,5/2-ST-3,5 (1840366) | J2 plug, the programming track |
| 8 | M3 standoffs | H1-H4, each board |
| 1 | 40-way FFC cable | J311 to the display: the one on your adapter, if it reaches |

J6 has no part number on either sheet: it is Phoenix MSTBA 2,5/2-G-5,08, 1757242 from memory. J2's LCSC field
repeats J1's (C409115), which matters only for the JLC spin.

Solder jumper to remember: J316 (NVM Power Sel) ships open, and IC305 and its pull-ups R313/R314 hang off it. Bridge
it to +3V3 on both boards, or the station has no configuration memory.

## 5. PCBs

- Both boards: 4 layers, the same stack-up as alt v2 (1 oz outer). The CS is 171.5 x 99.2 mm. The Booster is 145 x 99 mm:
  the user redid its layout to remove wasted space and cut cost, with no effect on parts, and ordered that PCB.
- Bare boards, for a hand build. `jlcpcb/` holds a BOM and placement file, but those are for the 0805 spin.
- First, on both boards: Update PCB from Schematic (J201, R205 and R206 go), put R204 next to
  U201's IDRIVE pin, and clear the old IDRIVE track. Then rerun `silkscreenvalues.py`, since values are on the
  silkscreen, and regenerate the gerbers: the ones in `jlcpcb/` are all out of date now.
- C113, the CS's 10 nF ACK filter, is on the ordered board and is fitted. This list used to say it went with the
  update; the schematic and the PCB both have it (checked 2026-11-14).
