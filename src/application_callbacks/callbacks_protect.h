/*
 * callbacks_protect.h -- short circuit protection for LCC_RPiPico_CommandStation
 * (Phase 5, 2026-09-21): watches the current the main track and the programming track
 * draw, cuts the power when it stays too high, tells the layout, and -- if the CDI says
 * so -- tries again. Also the current monitor behind the console's `mcur`.
 *
 * ---- What is measured, and by whom ------------------------------------------------------
 * Both tracks' DRV8874 drivers give a current-sense output (IPROPI: 450 uA per amp into
 * R_IPROPI, board_configs/CommandStationTrackHw.h); on the alt v2 board the main track's is a
 * DRV8701E's shunt amplifier instead (see (3) below). The 58us DCC ISR reads the programming
 * track's every tick, for the service-mode ACK detection, and since this phase the main
 * track's every fifth tick too (fourth until 2026-10-30), and keeps peak/sum/count statistics
 * (rp2350_dcc_driver.h, "Current monitor"). This module takes them a window (about 5 ms) at
 * a time from loop1() and decides. It runs on CORE 1 like everything that touches the DCC
 * engine; the only thing Core 0 does is hand it the settings.
 *
 * A short shows in one of two ways, and the rule watches for both.
 *
 * (1) The DRV8874 (IMODE grounded) holds the current at its own limit ITRIP (2.94 A on the
 * v1C board's main track, 300 mA on its programming track) by chopping, so a reading can
 * land anywhere in the chopping cycle: the rule takes the PEAK of each window, not the
 * average. Whether the peak of about 20 readings per window reliably reaches the trip
 * current in a chopping short is still to be measured on the bench (a resistive load of a
 * few ohms, `mcur` shows peak and average per second); the trip current is a CDI setting
 * for that reason.
 *
 * (2) In a HARD short (a coin across the rails) the current passes the driver's own
 * overcurrent limit (6-10 A) before the chopper can act, and the driver does not chop: it
 * shuts its outputs off, pulls nFAULT low, and tries again about every 2 ms. First bench
 * short, 2026-09-21: nFAULT low in 90-96 % of the readings, average current 17-28 mA, and
 * the peak rule alone never accumulated, because a reading every 232 us almost never lands
 * on the few microseconds of each try. (JMRI's power button did not change and power came
 * back the moment the coin was removed -- that was the driver's own retrying, the firmware
 * had not tripped.) So a window in which nFAULT was low for at least half of the readings
 * counts as over the limit too.
 *
 * (3) The alt v2 board (CS_TRACK_HW_ALT_V2, 2026-09-28) drives the main track with a DRV8701E
 * and external FETs, which chops at its limit (~11 A) with a 25 us brake each time. During a
 * brake no current passes its sense resistor, so the readings of a short the driver is holding
 * stay LOW -- the peak rule cannot see it. That board wires the driver's SNSOUT (low while it
 * chops) onto the nFAULT line; a hard short there also pulls nFAULT (VDS/VSP overcurrent, 3 ms
 * retries), which the nFAULT half of the rule sees as for the DRV8874. Sampling the line does
 * NOT see sustained chopping: the bench (2026-10-30, a quarter at the end of 19 ft of bus) found
 * the samples, taken just after DCC edges, mostly high while the driver chopped, and nothing
 * tripped. So on that board the line's falling edges are counted in hardware, one per chop
 * (rp2350_dcc_driver.cpp, "the chopping"), and a window with PROTECT_CHOP_EDGES of them or more
 * is over the limit. Brief chopping -- locomotive capacitors charging at power-on -- fades from
 * the leaky counter as before. Its readings carry the amplifier's offset, which the driver
 * measures in every RailCom cutout and takes off (rp2350_dcc_driver.cpp).
 *
 * ---- Main track -------------------------------------------------------------------------
 * Trip rule: a window is OVER when its peak (alt v2: its average, MAIN_TRIP_ON_AVERAGE in
 * CommandStationTrackHw.h) is at or above the TRIP CURRENT, or the driver's
 * nFAULT was low for half of it, or (DRV8701E boards) its fault line fell PROTECT_CHOP_EDGES
 * times or more; the rule trips when that has lasted the TRIP TIME. The readings are calibrated
 * per board (`mcal`, 2026-10-30), so the trip current is real amps. Windows
 * over the limit add their length to a counter; windows under it take half their length
 * off (it never goes below zero), so the chopping's gaps do not reset a real short, while
 * a brief surge -- the capacitors of locomotives charging when power comes on -- fades away
 * without tripping. Trip time reached: the track is cut (callbacks_power's trip: power off
 * on this core, a hold that keeps the layout's "power on" request from putting it straight
 * back, and an Emergency Off announced on the LCC bus, so JMRI's power button follows and
 * the train nodes stop as for any Emergency Off).
 *
 * What happens next is the ACTION AFTER A TRIP (CDI, default STAY OFF):
 *   STAY OFF  the power stays off until the layout asks for it again: JMRI's power button
 *             (a Clear Emergency Off consumed after the trip lifts the hold).
 *   RETRY     after the RETRY DELAY the power is switched on again (and Clear Emergency Off
 *             announced). If it trips again that is another retry, up to the RETRY COUNT in
 *             a row; then it stays off as above. The count starts over once the track has
 *             stayed powered for CALLBACKS_PROTECT_STABLE_MS after a retry, or when the
 *             layout switches power on itself. A retry never overrides the layout: if
 *             Emergency Off arrived while waiting, the power stays off.
 * The four numbers are CDI settings (config_mem_layout.h, "Short Circuit Protection");
 * the driver hardware fixes the highest trip current (MAIN_TRIP_MAX_MA), which is why the
 * 5 A alt board is a hardware selection in BoardSettings.h and not a code change.
 *
 * nFAULT as a trip source had one feared risk: the DRV8874 also asserts it for VM undervoltage
 * (4.3-4.6 V) and thermal shutdown, so a board with only the USB cable connected (no track
 * supply) could have tripped at every boot. Bench item 8 (2026-09-21) checked it: with only
 * USB connected (VM at 0 V) nothing trips. A supply that is present but too low was not
 * tried; the message says the DRIVER reported the fault, and names the causes, so it is not
 * mistaken for a short. (The fear is why nFAULT was first left out of the rule, before the
 * hard-short measurement above showed the current alone cannot see that case.)
 *
 * NOT a fast cut. The driver limits the current by itself at ITRIP the whole time (and shuts
 * down and retries above 6-10 A); this rule only decides, after the trip time, to stop
 * trying. The RailCom sense resistor R4 cannot cook meanwhile: the antiparallel diodes
 * D3/D4 across it clamp it (command_station_design.md).
 *
 * ---- Programming track ------------------------------------------------------------------
 * Fixed limits (CommandStationTrackHw.h: SVC_TRIP_MA, SVC_TRIP_TIME_MS), same rule (the
 * nFAULT half of it included, since the same hard short can hiccup this driver too). A short
 * cuts the programming track's power (its nSLEEP) and tells callbacks_dcc_cv, which answers
 * the CV request that was running with OPENLCB_DCC_CV_ERROR_PROGRAMMING_SHORT (0x2035) --
 * JMRI's programmer shows it as a short circuit -- instead of whatever garbage the ACK
 * detection made of a shorted track. The track stays cut until the next programming request
 * from LCC starts (callbacks_dcc_cv restores it and waits a moment for the decoder to come
 * up) or the console says `prot svc on`. No LCC event is sent for it: the programming track
 * is not part of the layout's power.
 *
 * ---- Console ----------------------------------------------------------------------------
 *   prot                 settings, state, trip history
 *   prot off | on        main track: monitor only (nothing is cut) | protect again. NOT kept
 *                        across a reboot: it is a bench aid for calibrating with `mcur`.
 *   prot svc on | off    programming track: protect again (and restore its power if it was
 *                        cut) | monitor only
 *   mcur                 current now: peak / average of the last second, both tracks
 *   mcur on | off        the same as one line every second, until `mcur off`
 *   mcal | mcal <loaded> <no load> | mcal clear
 *                        the main track's current refinement: show | from the track supply's
 *                        current with the load and without, stored | back to the typical scaling
 *
 * Not vendored/protected; this is CommandStation's own application code.
 */

#ifndef __CALLBACKS_PROTECT__
#define __CALLBACKS_PROTECT__

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

// After a retry, the track has to stay powered this long for the retry count to start over.
// (CDI.xml's Retry Count description says 30 seconds: change both together.)
#define CALLBACKS_PROTECT_STABLE_MS  30000

    // Core 0 (config memory: at boot and after every CDI write to the segment). The values are
    // already inside the CDI's ranges; the trip current is clamped to the hardware's anyway.
    // Each value is one aligned word and none depends on another, so Core 1 needs no lock.
    // Core 1 runs on the compiled-in defaults until Core 0 has loaded the EEPROM (about two
    // seconds after boot, behind the USB CDC delay in setup()).
    extern void CallbacksProtect_apply_settings(uint8_t action, uint16_t trip_current_ma, uint16_t trip_time_ms, uint8_t retry_count, uint16_t retry_delay_s);

    // Core 1, once, in setup1() after both tracks are powered.
    extern void CallbacksProtect_initialize(void);

    // Core 1, every loop1() iteration: takes a window of readings every ~5 ms, decides, and
    // runs the retry timing. Cheap in between.
    extern void CallbacksProtect_run(void);

    // Core 1 (the Status page reads it on Core 0 for display). True while a short circuit has cut
    // the programming track's power.
    extern bool CallbacksProtect_service_track_is_cut(void);

    // Core 1. Switches the programming track's power back on if a short circuit cut it (and
    // starts its trip counter afresh). Nothing if it is not cut.
    extern void CallbacksProtect_service_restore(void);

    // Core 1. Forgets a short circuit's cut without powering the track (2026-10-28): the console's
    // `exit` has stopped the track's signal since, and a restore then would put DC on it.
    extern void CallbacksProtect_service_forget_cut(void);

    // Core 1 (serial console). `prot`, `prot on|off`, `prot svc on|off`, `mcur`, `mcur on|off`.
    extern void CallbacksProtect_print_status(void);
    extern void CallbacksProtect_set_main_enabled(bool enabled);
    extern void CallbacksProtect_set_service_enabled(bool enabled);
    extern void CallbacksProtect_print_current(void);
    extern void CallbacksProtect_set_live(bool on);

    // Core 1 (serial console): `mcal`, `mcal <loaded> <no load>`, `mcal clear` (2026-10-30). The
    // main track's current refinement (rp2350_dcc_driver.h), from the track supply's own current
    // with the load and without: the station takes off the no-load current and divides by the
    // last second's driven share itself. Applied at once, stored by Core 0.
    extern void CallbacksProtect_print_calibration(void);
    extern void CallbacksProtect_calibrate(uint32_t loaded_ma, uint32_t no_load_ma);
    extern void CallbacksProtect_calibrate_clear(void);

    // Core 0 or 1 (read-only, no locking -- same tolerance for a torn read as the rest of this
    // project's status accessors; at worst one window stale, never garbage, on this platform's
    // aligned uint32_t reads). For the status display (StatusDisplay.h, Phase 7): the main
    // track's peak/average current over the last complete one-second window. False (both
    // out-params untouched) if no complete window has been measured yet.
    extern bool CallbacksProtect_main_current_ma(uint32_t *peak_ma_out, uint32_t *avg_ma_out);

    // Any core, same rules as above. Boards with a supply measurement (CS_HAS_VM_SENSE, alt v2):
    // the supply voltage VM over the last one-second period in which it was read (it is not read
    // while the programming track is powered, so it holds then), and the main track's voltage
    // estimated from it: VM - I x TRACK_DROP_MOHM - TRACK_DIODE_MV, or 0 while the main track is
    // off. False (out-params untouched) on other boards, or before the first reading.
    extern bool CallbacksProtect_voltages_mv(uint32_t *supply_mv_out, uint32_t *track_mv_out);

    // Any core, same rules as above (Phase 16, the Boosters page's row for this station): the main track's
    // trips since boot and, if there was one, the last: when (millis()) and its peak current. False when
    // there has been none.
    extern bool CallbacksProtect_last_main_trip(uint32_t *trips_out, uint32_t *at_ms_out, uint32_t *peak_ma_out);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_PROTECT__ */
