/*
 * CommandStationTrackHw.h -- what the track drivers' CURRENT SENSE looks like on the
 * board this firmware runs on. Phase 5 (2026-09-21), for LCC_RPiPico_CommandStation.
 *
 * The node board (v3.0) is the same for every variant; what differs is the daughter
 * board carrying the track drivers. The main track has one of two kinds of current sense.
 *
 * A DRV8874 (v1C, alt 3 A, alt 5 A): IPROPI, set by two numbers per driver:
 *   R_IPROPI  the resistor from the driver's IPROPI/CS pin to GND. The DRV8874 outputs
 *             A_IPROPI = 450 uA per amp of load current (datasheet SLVSF66A, typical) into
 *             it, so the ADC sees   V = I x 450e-6 x R_IPROPI.
 *   VREF      the voltage on the driver's VREF pin. It sets the driver's OWN current limit
 *             (its chopping point):   ITRIP = VREF / (450e-6 x R_IPROPI).
 *
 * A DRV8701E gate driver with four external FETs (alt v2, 2026-09-28): a low-side sense
 * resistor and the driver's shunt amplifier:
 *   SO = VOFF + 20 V/V x R_SENSE x I      (gain 18-22 V/V; datasheet SLVSCX5B)
 *   VOFF      the amplifier's offset, 50 mV typical and up to 250 mV. The firmware measures it
 *             in every RailCom cutout -- the bridge brakes then, and the braking current circles
 *             through the low-side FETs, not the sense resistor -- and takes it off every reading
 *             (rp2350_dcc_driver.cpp, "the shunt amplifier's offset").
 *   VREF      the driver chops when SO reaches VREF. On this board VREF is divided from IOREF,
 *             the same 3.3 V the ADC measures against, so in the firmware's own units the
 *             chopping point is (VREF - VOFF) / (20 x R_SENSE) whatever the amplifier's real
 *             gain and the rail's real voltage: the comparator and the ADC watch the same SO.
 *             (In amps it is 9.5-13.7 A; that spread is where those two tolerances go.)
 *   nFAULT    SNSOUT, low while the driver chops, shares the nFAULT line (both open drain).
 *             While the driver chops, each 25 us brake takes the current off the sense resistor,
 *             so MAIN_CS alone would show a short the driver holds at its limit as a small
 *             current. The line's falling edges are counted in hardware instead, one per chop
 *             (MAIN_FAULT_CHOP_EDGES below; since 2026-10-30): sampling the line misses the
 *             chopping, as the bench found (rp2350_dcc_driver.cpp, "the chopping").
 *
 * Everything the firmware needs follows from those: how to turn an ADC count back into
 * milliamps, where the driver limits the current by itself (ITRIP), and therefore how high
 * a software trip current can sensibly be set. What a kind of board typically reads against the
 * real current is MAIN_CS_TYPICAL_PER10K below; one board's own spread (the gain, A_IPROPI) is
 * measured and stored as its refinement (2026-10-30; `mcal`, rp2350_dcc_driver.h). Both scale the
 * readings. ITRIP in real amps moves with them (the driver's
 * comparator watches the same signal): the 10 % margin below covers IPROPI's 6 %, and on alt v2 a
 * setting that ends up above a board's real ITRIP is still tripped by the chop count. The firmware's trip current is a CDI setting
 * (config_mem_layout.h, "Short Circuit Protection") and its range is this board's: the CDI's
 * <max> and <default> are MAIN_TRIP_MAX_MA and MAIN_TRIP_DEFAULT_MA below, written out as
 * plain numbers in CDI.xml and config_mem_layout.h because a CDI cannot compute them.
 * config_mem_helper.cpp static_asserts that those numbers agree with the hardware selected
 * here, so switching to another board stops the build until they say what that board can do
 * -- which is also why these are compile-time constants and not settings.
 *
 * SELECT ONE in BoardSettings.h:
 *
 *   CS_TRACK_HW_V1C     RPiPico_CommandStation_daugher_v1C, the board that is built today.
 *                       Pololu DRV8874 carriers; their on-board 2.49k is R_IPROPI. The main
 *                       track leaves VREF unconnected, so the carrier's own 10k ties it to
 *                       nSLEEP (about 3.3 V while awake): ITRIP = 2.94 A, against the
 *                       carrier's 2.1 A continuous rating. The service track has VREF from a
 *                       75k/1k divider (336 mV): ITRIP = 300 mA. (command_station_design.md)
 *   CS_TRACK_HW_ALT_3A  RPiPico_CS_alt as designed 2026-09-13 (KiCad project, memory note):
 *                       on-board DRV8874s, VREF = 3.3 V on all three, main R111 = 2k43
 *                       (3.0 A), service R112 = 24k3 (302 mA). Not built yet.
 *   CS_TRACK_HW_ALT_5A  the alt board with DCC-EX's 5 A main-track driver: R_IPROPI = 1k43
 *                       gives ITRIP = 5.13 A, the hardware backstop, with the software trip
 *                       below it. Not designed or built yet; the value is DCC-EX's
 *                       EX-MotorShield8874's (see rpipico_cs_alt_board memory) and is to be
 *                       CONFIRMED against the real schematic when that board exists.
 *   CS_TRACK_HW_ALT_V2  RPiPico_CS_alt_v2 (KiCad project, 2026-09-28): a DRV8701E and four
 *                       CSD18532Q5B on the main track, 8 A continuous. R201 = 10 mOhm, VREF =
 *                       2.40 V (R202 3.74k / R203 10k from IOREF): the chopping point reads
 *                       10.76-11.76 A after the offset is taken off. The service track keeps its
 *                       DRV8874, as on the alt board (R112 24k3, 302 mA). Built 2026-10-27.
 *
 * The variants use the same pins (MAIN_CS on IO3 pin 1 = gp26, SVC_CS on IO3 pin 5 = gp28,
 * MAIN_nFAULT on IO2 pin 10), so nothing else changes between them.
 *
 * Not vendored/protected; this is CommandStation's own configuration.
 */

#ifndef __COMMAND_STATION_TRACK_HW__
#define __COMMAND_STATION_TRACK_HW__

#if !defined(CS_TRACK_HW_V1C) && !defined(CS_TRACK_HW_ALT_3A) && !defined(CS_TRACK_HW_ALT_5A) && !defined(CS_TRACK_HW_ALT_V2)
#error "Select the track driver hardware in BoardSettings.h: CS_TRACK_HW_V1C, CS_TRACK_HW_ALT_3A, CS_TRACK_HW_ALT_5A or CS_TRACK_HW_ALT_V2"
#endif

#if defined(CS_TRACK_HW_V1C)

#define CS_TRACK_HW_NAME         "v1C (Pololu DRV8874 carriers)"
#define MAIN_CS_R_IPROPI_OHMS    2490     // Pololu carrier's on-board resistor
#define MAIN_VREF_MV             3300     // VREF pin unconnected: the carrier's 10k to nSLEEP (3.3 V awake)
#define SVC_CS_R_IPROPI_OHMS     2490
#define SVC_VREF_MV              336      // 75.0k / 1.00k divider, in parallel with the carrier's 10k

#elif defined(CS_TRACK_HW_ALT_3A)

#define CS_TRACK_HW_NAME         "alt board, 3 A main track"
#define MAIN_CS_R_IPROPI_OHMS    2430     // R111
#define MAIN_VREF_MV             3300
#define SVC_CS_R_IPROPI_OHMS     24300    // R112
#define SVC_VREF_MV              3300

#elif defined(CS_TRACK_HW_ALT_5A)

#define CS_TRACK_HW_NAME         "alt board, 5 A main track"
#define MAIN_CS_R_IPROPI_OHMS    1430     // 1k43, DCC-EX's value: ITRIP 5.13 A (to be confirmed on the real board)
#define MAIN_VREF_MV             3300
#define SVC_CS_R_IPROPI_OHMS     24300
#define SVC_VREF_MV              3300

#elif defined(CS_TRACK_HW_ALT_V2)

#define CS_TRACK_HW_NAME         "alt v2 board, DRV8701E main track (8 A)"
#define MAIN_CS_SHUNT_AMP        1
#define MAIN_SENSE_MOHM          10       // R201, Bourns CRA2512-FZ-R010ELF
#define MAIN_SENSE_GAIN          20       // DRV8701E shunt amplifier, V/V (18-22)
#define MAIN_VREF_MV             2402     // R202 3.74k / R203 10k from IOREF (3.3 V)
#define MAIN_VOFF_TYP_MV         50       // DRV8701E SO offset: typical, used until the first measurement ...
#define MAIN_VOFF_MAX_MV         250      // ... and the most the datasheet allows
#define MAIN_FAULT_CHOP_EDGES    1        // SNSOUT on MAIN_nFAULT: its falling edges count the chops
#define MAIN_TRIP_ON_AVERAGE     1        // the trip current is judged on each window's average (below)
#define MAIN_CS_TYPICAL_PER10K   9670     // what this hardware reads against the real current (below)
#define SVC_CS_R_IPROPI_OHMS     24300    // R112, as on the alt board
#define SVC_VREF_MV              3300

// Supply voltage (2026-09-30, work_plan.md Phase 11b). IO2/IO3 have no free pin, so GP28 is shared:
// U120 (TS5A63157, controlled by SVC_nSLEEP) connects it to SVC_CS while the programming track is
// powered and to VM_SENSE = VM x R121 / (R120 + R121) otherwise. The firmware reads VM from the
// ticks where SVC_nSLEEP is low (rp2350_dcc_driver.cpp) and holds the last value while programming.
#define CS_HAS_VM_SENSE          1
#define VM_SENSE_R_TOP_OHMS      100000   // R120
#define VM_SENSE_R_BOT_OHMS      9100     // R121: 39.6 V full scale
// Track voltage = VM - I x TRACK_DROP_MOHM - TRACK_DIODE_MV, an estimate: the current path through
// two CSD18532Q5B (2 x 2.5 mOhm) and R201 (10 mOhm), and one SS10P4 of the RailCom detector (D5/D6)
// in series with one rail at about 0.45 V.
#define TRACK_DROP_MOHM          15
#define TRACK_DIODE_MV           450

#endif

#ifndef MAIN_CS_SHUNT_AMP
#define MAIN_CS_SHUNT_AMP        0        // the DRV8874 boards: IPROPI, no offset to take off
#endif
#ifndef MAIN_FAULT_CHOP_EDGES
#define MAIN_FAULT_CHOP_EDGES    0        // the DRV8874 boards: nFAULT does not show the chopping
#endif

// Which reading of a 5 ms window the trip current is compared with (2026-10-30). The DRV8874 boards:
// its PEAK, since while the driver chops at its own limit a reading lands anywhere in the chopping.
// Alt v2: its AVERAGE, since the chop count sees the driver's limit by itself, and the peak ran
// 170-450 mA over the average at 8 A (B8), which made the trip current trip a few hundred mA early.
// With the calibration (rp2350_dcc_driver.h, `mcal`), a steady load then trips at the trip current.
#ifndef MAIN_TRIP_ON_AVERAGE
#define MAIN_TRIP_ON_AVERAGE     0
#endif

// The main track's current scaling as this hardware really reads (2026-10-30), parts per ten
// thousand of the datasheet's: every reading is multiplied by it, so an uncalibrated board of this
// kind already reads about right, and a board's own `mcal` (rp2350_dcc_driver.h) only refines it.
// Alt v2: the datasheet's scaling read about 3.4 % high on the first card, with each of the two
// DRV8701Es it has had (x0.9709 and x0.9633, against a supply's current; alt_v2_bringup.md B8b,
// 2026-10-31). This is their mean, and takes it off. int_v1 has the same parts. The DRV8874
// boards: not measured, the datasheet's.
// A board's stored refinement is relative to this value: after changing it, a board calibrated
// before reads off by the change until `mcal` again.
#ifndef MAIN_CS_TYPICAL_PER10K
#define MAIN_CS_TYPICAL_PER10K   10000
#endif

#ifndef CS_HAS_VM_SENSE
#define CS_HAS_VM_SENSE          0        // no supply measurement: JMRI's voltage meter shows the CDI value
#endif

// The programming track's ACK detection (2026-11-24). THRESHOLD: how far over the tracked idle
// current a reading must be to count toward an ACK (dcc_user_config.h hands it to the library).
// FREEZE: readings this far over the idle stop the idle being tracked
// (rp2350_dcc_driver.cpp, "Baseline-relative ACK sensing"); it stays under the threshold, so an
// ACK's first part does not pull the idle up. Both follow the sense's gain:
//   - v1C's 2.49k gives 1.1 mV per mA at the ADC, and the bench decoder's ACK was about 10 mA: 6 mA.
//   - R112's 24.3k gives 10.9 mV per mA. With int_v1's main track at 8 A, the same decoder's ACK was
//     only 5.1-6.0 mA over the idle, and no read worked (int_v1_bringup.md C3-5d). Its idle was
//     steady to about 1 mV: 3 mA (33 mV) is about half the ACK and far over the noise.
#if SVC_CS_R_IPROPI_OHMS >= 10000
#define SVC_ACK_THRESHOLD_MA     3
#define SVC_ACK_FREEZE_MA        2.0f
#else
#define SVC_ACK_THRESHOLD_MA     6
#define SVC_ACK_FREEZE_MA        4.0f
#endif

// ---- Derived: nothing below is a per-board choice ---------------------------------------

#define IPROPI_UA_PER_A          450      // DRV8874 A_IPROPI, typical

#if MAIN_CS_SHUNT_AMP

// Millivolts at the ADC per milliamp of load current, once the offset is taken off:
// gain x R_SENSE (20 x 10 mOhm = 0.2).
#define MAIN_CS_MV_PER_MA        ((float) (MAIN_SENSE_GAIN) * (MAIN_SENSE_MOHM) / 1000.0f)

// Where the driver chops, as the firmware reads it (see the top of this file), with the highest
// offset the datasheet allows. 64-bit maths as below.
#define MAIN_ITRIP_MA            ((int32_t) (((int64_t) ((MAIN_VREF_MV) - (MAIN_VOFF_MAX_MV)) * 1000LL) / ((int64_t) (MAIN_SENSE_GAIN) * (MAIN_SENSE_MOHM))))

#else

// Millivolts at the ADC per milliamp of load current: R_IPROPI x 450 uA/A.
#define MAIN_CS_MV_PER_MA        ((float) (MAIN_CS_R_IPROPI_OHMS) * (IPROPI_UA_PER_A) / 1000000.0f)

// Where the driver limits the current by itself (its chopping point), in mA. Integer maths in
// 64 bits: VREF(mV) x 1e6 does not fit in 32.
#define MAIN_ITRIP_MA            ((int32_t) (((int64_t) (MAIN_VREF_MV) * 1000000LL) / ((int64_t) (MAIN_CS_R_IPROPI_OHMS) * (IPROPI_UA_PER_A))))

#endif

#define SVC_CS_MV_PER_MA         ((float) (SVC_CS_R_IPROPI_OHMS)  * (IPROPI_UA_PER_A) / 1000000.0f)
#define SVC_ITRIP_MA             ((int32_t) (((int64_t) (SVC_VREF_MV)  * 1000000LL) / ((int64_t) (SVC_CS_R_IPROPI_OHMS)  * (IPROPI_UA_PER_A))))

// The highest trip current the firmware will accept for the main track: 90 % of what the driver
// limits by itself. A trip level at or above ITRIP could never be reached -- the driver would be
// chopping there instead -- and the sensor's own tolerance (+-6 % for IPROPI; the divider and the
// offset measurement for the DRV8701E) is why it is not closer than 10 %.
#define MAIN_TRIP_MAX_MA         ((MAIN_ITRIP_MA * 90) / 100)

// The factory default: about 82 % of ITRIP, rounded down to 50 mA (v1C: 2400 mA, 5 A hardware:
// 4200 mA, alt v2: 8800 mA). Above the continuous rating, clear of the driver's own limit.
#define MAIN_TRIP_DEFAULT_MA     ((((MAIN_ITRIP_MA * 82) / 100) / 50) * 50)

// What the trip message says about the driver's fault line (callbacks_protect.cpp).
#if MAIN_CS_SHUNT_AMP
#define MAIN_FAULT_LINE_NOTE     "(on this board the fault line also goes low while the driver holds the current at its own limit; in a hard short the driver shuts itself down and tries again every 3 ms; it also reports overheating and a track supply that is too low)"
#else
#define MAIN_FAULT_LINE_NOTE     "(in a hard short the driver shuts itself down and tries again every few ms; it also reports overheating and a track supply that is too low)"
#endif

// Programming track: fixed, not CDI settings. The driver limits it to about 300 mA on every
// variant (decoder protection). A short holds it there by chopping, and the programming
// channel's reading is smoothed (C7 on the v1C board), so a short reads somewhere between
// half of that limit and all of it: trip at 70 % of it, 210 mA. That is well above what a
// decoder on the programming track draws (a few tens of mA at rest; the service-mode ACK is
// 60 mA on top for 6 ms, far shorter than the trip time). The time gives a decoder placed on
// live rails room to charge its capacitors first.
#define SVC_TRIP_MA              ((SVC_ITRIP_MA * 70) / 100)
#define SVC_TRIP_TIME_MS         150

#endif /* __COMMAND_STATION_TRACK_HW__ */
