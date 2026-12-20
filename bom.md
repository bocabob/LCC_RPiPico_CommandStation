# Bill of Materials — Breadboard Prototype

> **2026-09-24:** the service track (Phase 2) and the RailCom detector (Phase 3)
> have since been built and validated; only the repeater (Phase 8) below is
> still unbuilt. The text below is the original order as written.

Electronic components only (no connectors/wire) for the subsystems that are
designed but not yet built: the **repeater** (Phase 8, the current focus),
plus **service track** (Phase 2) and the **RailCom detector** (Phase 3)
bundled in since they're the same board and also unbuilt — one Mouser order
covers all three. Main track (Phase 1) is already built; not included.

Default package is through-hole for breadboard ease. Where SMD is the only
practical option, or as a later-PCB alternative, package is 1206 (passives)
or SOT-23 (small ICs/transistors) per your preference. Quantities include a
small spare margin — cheap parts get more slack than ICs.

## Repeater (Phase 8) — primary target for this build

| Part | Value/Type | Package | Qty | Notes |
|---|---|---|---|---|
| DRV8874 driver | Pololu #4035 "DRV8874 Single Brushed DC Motor Driver Carrier" | Breakout board | 1 | **Buy from pololu.com, not Mouser** — same part as main/service track's breakout, not confirmed stocked on Mouser. |
| VREF divider — top | 11.0kΩ, 1% | THT axial (SMD alt: 1206) | 2 | **Corrected 2026-08-25 twice** — first to 5.23kΩ, then to 11.0kΩ once a second on-board resistor (10kΩ, `VREF` to `nSLEEP`) was found acting as an unaccounted-for parallel top resistor; was 2.32kΩ originally. Sets VREF ≈0.529V off 3.3V with R_bottom (11kΩ ∥ the carrier's own 10kΩ ≈5.24kΩ effective), targeting ≈473mA trip through the carrier's on-board 2.49kΩ `IPROPI` resistor (see `command_station_design.md`). No longer the same divider as service track's — each channel needs its own now. |
| VREF divider — bottom | 1.00kΩ, 1% | THT axial (SMD alt: 1206) | 2 | |
| Series resistor | 2.2Ω, 1W | THT axial (boards: 2512) | 4 | 2 needed (one per line: `ALT_L`, `ALT_H`) + 2 spare. **Decided 2026-10-10** (was 47Ω here; the schematics had 100Ω 2512 from 2026-09-13; `RPiPico_CS_int_v1` has 2.2Ω since 2026-10-10; alt v2 stays 100Ω as built, superseded by int_v1). Small so the output meets S-9.1.2's ±8.5V into 100Ω; the DRV8874's ≈475mA limit protects against shorts. A sustained dead short puts about a quarter of VM, in watts, into each (≈3W at 12V, 5.5W at 24V), not the ≈0.5W written here before 2026-11-12; the fix is open (`command_station_design.md`, "Output protection"). |
| Bleed resistor, across `ALT_L`–`ALT_H` | 10kΩ | THT axial (boards: 0805) | 2 | 1 needed + 1 spare. **Added 2026-10-10**: S-9.1.2 §2.1.1, the lines must not float with respect to each other when the station is off. In `RPiPico_CS_int_v1` as R11 (0805) since 2026-10-10; not on alt v2, which stays as built. |
| TVS diode, bidirectional | P6KE33CA (33V standoff, 600W) | THT DO-15 (SMD alt: SMBJ33CA, SMB) | 4 | 2 needed (one per line) + 2 spare. **Have** — `P6KE33CA-AT/B` in your Mouser history (15-Aug-26) is this part; the "Unid" in that order's abbreviated CSV description was a false alarm (2026-08-21 check) — Littelfuse's own datasheet confirms 28.2V standoff / 45.7V clamp on that exact part number, matching the order record, and genuinely bidirectional (the `CA` suffix is the standard bidirectional designator across this whole part family). |

## Service track (Phase 2) — breadboarded and partially bench-verified 2026-08-25

| Part | Value/Type | Package | Qty | Notes |
|---|---|---|---|---|
| DRV8874 driver | Pololu #4035 | Breakout board | 1 | Same sourcing note as above — pololu.com. |
| VREF divider — top | 75.0kΩ, 1% | THT axial (SMD alt: 1206) | 2 | **Corrected 2026-08-25 twice** — first to 8.87kΩ, then to 75.0kΩ once a second on-board resistor (10kΩ, `VREF` to `nSLEEP`) was found acting as an unaccounted-for parallel top resistor; was 2.32kΩ originally. Sets VREF ≈0.336V off 3.3V with R_bottom below (75kΩ ∥ the carrier's own 10kΩ ≈8.82kΩ effective), targeting ≈300mA trip through the carrier's on-board 2.49kΩ `IPROPI` resistor (see `command_station_design.md`) — no longer the same divider as the repeater's, which now needs its own separate divider at a different value (11.0kΩ/1kΩ, ≈473mA) for the same reason. |
| VREF divider — bottom | 1.00kΩ, 1% | THT axial (SMD alt: 1206) | 2 | |

**No `R_IPROPI` row** — the design originally called for a 7.5kΩ resistor here, but the Pololu carrier already has its own 2.49kΩ resistor from `IPROPI`/`CS` to GND on-board; adding one externally only makes the current limit trip *higher*, not lower. Leave this position unpopulated.

## RailCom detector front end (Phase 3) — fully specified, not yet built

| Part | Value/Type | Package | Qty | Notes |
|---|---|---|---|---|
| Sense resistor R1 | 1.5Ω, 3W (flame-proof/wirewound) | THT axial | 2 | 1 needed + 1 spare — power rating matters, don't substitute a small one. |
| Schottky diode pair D1/D2 | 1N5822, 3A, 40V | THT DO-201AD (SMD alt: SS34, DO-214AB) | 4 | 2 needed (antiparallel across R1) + 2 spare. **Corrected from `1N5819`** — that part is actually 1A-continuous (whole 1N5817/18/19 family is), not 3A; that's why Mouser doesn't list a "3A 1N5819." `1N5822` is the genuinely 3A-continuous part in the same family. |
| Tap resistor R2 | 1kΩ, 1/4W | THT axial (SMD alt: 1206) | 2 | |
| Window comparator | LM339 (quad comparator) | THT DIP-14 (SMD alt: SOIC-14) | 2 | 1 needed + 1 spare — DIP is genuinely easier to breadboard for this one. |
| Reference divider — R_a | 100kΩ, 1% | THT axial (SMD alt: 1206) | 4 | **Two separate 2-resistor dividers, not one 3-resistor chain** (corrected 2026-08 against the real MTB-RC schematic) — one per comparator, mirror image: `+5V-100k-REF+-200R-GND` and `GND-200R-REF--100k--5V`. 1 per divider, no spare (cheap enough to reorder if needed). Qty bumped 2→4 (2026-08-23): the occupancy add-on below reuses this same 100kΩ value for its own R11/R12 (fixed legs of its pot-based divider). |
| Reference divider — R_b | 200Ω, 1% | THT axial (SMD alt: 1206) | 2 | Paired with R_a above, one per divider. Not used by the occupancy add-on below — its variable leg is RV1 (a pot), not a fixed R_b. |
| Optocoupler | 6N137, high-speed | THT DIP-8 (SMD alt: SOIC-8) | 2 | 1 needed + 1 spare — isolation boundary, don't skimp on spares here. **Only used by the original RailCom channel (U4)** — the occupancy add-on below uses a different, cheaper opto (see that section). **`RPiPico_CS_alt_v2` uses a TI ISO6720BDR digital isolator (SOIC-8) instead**, with a 74LVC1G08 AND in place of the 1G00 NAND and no inverter, 470 Ω or 330 Ω (2026-09-30, see `command_station_design.md`). |
| Series resistor (comparator → opto LED) | 470Ω, 1/4W | THT axial (SMD alt: 1206) | 3 | Qty bumped 2→3 (2026-08-23): the occupancy add-on's R9 reuses this same value. |
| Pull-up resistor (opto output → 3.3V) | 330Ω, 1/4W | THT axial (SMD alt: 1206) | 3 | Qty bumped 2→3 (2026-08-23): the occupancy add-on's R10 reuses this same value. |
| Rectifier diode pair | 1N4007 | THT DO-41 | 4 | 2 needed + 2 spare — self-generated 5V rail off the track-referenced side. **Have** — 1000 on hand (Amazon, not Mouser, so it didn't show up in the compiled Mouser order history check on 2026-08-21). |
| Linear regulator | L7805CV (5V, TO-220) | THT TO-220 | 2 | 1 needed + 1 spare. Low current draw expected (comparator + one opto LED) — no heatsink needed for bench testing, add one if it runs warm. **Have** — 10 remaining (Amazon, not Mouser, so it didn't show up in the compiled Mouser order history check on 2026-08-21). |
| Negative linear regulator | L79L05ACUTR (-5V, SOT-89) — **or** L79L05ACZ (bag) / L79L05ACZ-TR (tape & reel) for a THT TO-92 equivalent, same L79L family | SMD SOT-89-3 (or THT TO-92) | 2 | 1 needed + 1 spare. **Missing from the original Mouser order** (2026-08-20) — `command_station_design.md` calls this out as part of the confirmed split ±5V comparator supply (MTB-RC's own U5), but it was never added here. Same low-current reasoning as the L7805CV above. **TO-92 pinout confirmed from ST's own datasheet (DocID2511): Pin 1 = GND, Pin 2 = VIN, Pin 3 = VOUT (bottom view) — different order than the L7805CV above, don't assume they match.** **Real incident, 2026-08-26: "(bottom view)" is easy to get backwards on a TO-92** — the diagram is drawn as seen looking up through the leads, which mirrors left-right relative to looking at the flat/branded face from the front. Getting this backwards swaps pins 1 and 3 (GND and VOUT) while the middle pin (VIN) is unaffected — that's exactly what happened on the bench: the chip's real output pin ended up externally forced to GND_ANALOG's potential (through whatever the wiring meant for "GND" actually connected to), putting nearly the full VIN-to-GND differential across the chip's internal pass transistor continuously. Symptom was a near-zero reading at the "VOUT" position (actually the chip's real GND leg) plus the chip itself running hot enough to burn a finger on an unheatsinked TO-92 — a working input rail and a correct-on-paper pin *assignment* aren't enough; double-check the physical orientation against the "bottom view" note specifically before trusting it. A second, independently-fresh chip reproduced the identical symptom, which is what pointed at orientation rather than a bad part. |

## RailCom detector occupancy add-on (2026-08-23) — RailCommDetector_v1C only

A separate, continuously-monitoring occupancy comparator, not a RailCom
detector — reuses R1's sense tap and U3's two spare LM339 units (pins
8/9/10/11/13/14, previously unused), so most of the front end above is
shared. Only genuinely new part types below; the 470Ω/330Ω/100kΩ resistors
it also needs are already covered by the bumped quantities above.

| Part | Value/Type | Package | Qty | Notes |
|---|---|---|---|---|
| Sensitivity pot RV1 | Dual-gang linear potentiometer, 1kΩ | THT (panel-mount or PCB pot, TBD at layout) | 1 | Two independent gangs sharing one shaft — replaces R_b's role on both dividers at once, so one knob adjusts the whole window's width without shifting its center (a single 3-terminal pot used as a rheostat would shift the center instead — worked through with the user before choosing this part). 1kΩ chosen so the wiper covers ~0–49.5mV off the 100kΩ series legs, comfortably above R1's ~1.5mV/mA scaling for a nominal ~1mA occupancy target — bench-tune the actual value on real hardware. |
| Occupancy opto U5 | Wurth 140814241110 (WL-OCPT, 4-pin phototransistor optocoupler) | THT DIP-4 (SMD alt: none confirmed yet — KiCad symbol/footprint sourced from Wurth 140816140110, same family, same as Booster's own convention) | 1 | **Deliberately not 6N137** — occupancy is a slow-changing level, not a 10Mbps signal, so 6N137's speed is wasted here. Same part Booster already uses for its shutdown/alarm optos (U11 in `RPiPico_Booster_daugher_v1B.kicad_sch`) — reusing it avoids introducing a new part number into the project's BOM. |

## General contingency (useful across all three above)

| Part | Value/Type | Package | Qty | Notes |
|---|---|---|---|---|
| Ceramic bypass cap | 100nF | THT disc (SMD alt: 1206) | 15 | General decoupling near every IC/regulator — cheap, always useful. |
| Electrolytic cap | 10µF, 25V | THT radial | 5 | Regulator input/output bulk decoupling. |
| Electrolytic cap | 100µF, 25V | THT radial | 3 | Regulator input bulk decoupling if the 5V rail looks noisy on scope. |

## Not included: booster components

See `LCC_RPiPico_Booster/bom.md` for the companion node's parts list.

## Open item

Nothing here for the booster's DCC input. Since 2026-10-10 the booster is
built on this station's alt v2 power stage, and its input stage is two
6N137s with anti-parallel LEDs (`LCC_RPiPico_Booster`'s
`booster_node_design.md` §5); its parts come from that design and its KiCad
project, not from this BOM. The booster's own `bom.md` is now its NB1B
prototype list.
