/*
 * callbacks_protect.cpp -- short circuit protection and the current monitor's console
 * output. See callbacks_protect.h for the rule, the states and the reasons for them.
 * Everything here runs on Core 1 (loop1 and its serial console), except
 * CallbacksProtect_apply_settings(), which Core 0's configuration memory calls.
 */

#include "callbacks_protect.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#include "Arduino.h"

#include "../../BoardSettings.h"           // CS_TRACK_HW_*, MAIN_TRIP_*, SVC_TRIP_*
#include "../config/config_mem_layout.h"   // CSCFG_SHORT_*, defaults
#include "../rp2350_dcc_driver.h"
#include "../config/config_mem_helper.h"   // `mcal`: Core 0 stores the calibration
#include "callbacks_power.h"
#include "callbacks_dcc_cv.h"

static_assert(MAIN_TRIP_MAX_MA <= 0xFFFF, "the trip current is held in 16 bits");

#define PROTECT_WINDOW_US        5000UL                       // how often a window of readings is taken and judged
#define PROTECT_CREDIT_MAX_US    (2UL * PROTECT_WINDOW_US)    // a stalled loop1() must not count as a long time over the limit
#define DISPLAY_PERIOD_MS        1000UL                       // the period `mcur` reports over

// A window in which the driver's nFAULT line was low for at least this share of the readings counts as
// over the limit, whatever the current readings say: in a hard short the DRV8874 does not chop at its
// limit, it shuts itself down (nFAULT low) and tries again a few ms later, and a reading taken every
// 232 us almost never lands on the microseconds of each try. (Measured 2026-09-21: nFAULT low in
// 90-96 % of the readings, average current 17-28 mA, and the peak rule alone never tripped.)
#define PROTECT_FAULT_PERCENT    50UL

// DRV8701E boards (MAIN_FAULT_CHOP_EDGES): a window in which the fault line fell at least this many
// times counts as over the limit too. Each fall is one chop at the driver's own current limit; a
// short it holds there chops thousands of times a second, which the samples above can miss
// altogether (rp2350_dcc_driver.cpp, "the chopping"). Normal running has none, a driver waking
// from sleep one.
#define PROTECT_CHOP_EDGES       16UL

// `mcal <mA>` (2026-10-30) takes the last second's average, and needs at least this much of it: a
// count of the ADC is about 4 mA, so this keeps a calibration's resolution better than 0.5 %.
#define MCAL_MIN_MA              1000UL

// ---- Settings: Core 0 writes, Core 1 reads ---------------------------------------------------
// One aligned word each and none depends on another, so a read that lands between two of
// Core 0's writes sees a mix of old and new that is still a valid rule for one window.
static volatile uint8_t  _set_action = CSCFG_SHORT_STAY_OFF;
static volatile uint16_t _set_trip_ma = CSCFG_TRIP_CURRENT_DEFAULT_MA;
static volatile uint16_t _set_trip_ms = CSCFG_TRIP_TIME_DEFAULT_MS;
static volatile uint8_t  _set_retry_count = CSCFG_RETRY_COUNT_DEFAULT;
static volatile uint16_t _set_retry_delay_s = CSCFG_RETRY_DELAY_DEFAULT_S;

void CallbacksProtect_apply_settings(uint8_t action, uint16_t trip_current_ma, uint16_t trip_time_ms, uint8_t retry_count, uint16_t retry_delay_s) {

    if (trip_current_ma > MAIN_TRIP_MAX_MA) {

        trip_current_ma = (uint16_t) MAIN_TRIP_MAX_MA;   // the hardware's limit wins over whatever the image says

    }

    _set_action = action;
    _set_trip_ma = trip_current_ma;
    _set_trip_ms = trip_time_ms;
    _set_retry_count = retry_count;
    _set_retry_delay_s = retry_delay_s;
}

// ---- Core 1 state ----------------------------------------------------------------------------

typedef enum {

    PROT_IDLE,        // nothing pending
    PROT_WAITING,     // tripped; a retry is due at _retry_at_ms
    PROT_RETRIED,     // a retry restored the power; watching it stay up
    PROT_HELD_OFF     // tripped; staying off until the layout asks for power again

} prot_state_t;

static bool _main_enabled = true;               // false = `prot off`: measure and report, cut nothing
static bool _svc_enabled = true;
static prot_state_t _state = PROT_IDLE;
static uint8_t _retries_used = 0;               // retries made since the count last started over
static uint32_t _retry_at_ms = 0;
static uint32_t _retried_at_ms = 0;

static uint32_t _main_over_us = 0;              // how long the main track has been over its limit (leaky, see _over_limit)
static uint32_t _svc_over_us = 0;
static bool _svc_cut = false;                   // a short cut the programming track's power

static uint32_t _last_take_us = 0;

static uint32_t _main_trips = 0;
static uint32_t _svc_trips = 0;
static uint32_t _main_would_trip = 0;           // over the rule while `prot off`
static uint32_t _svc_would_trip = 0;
static uint32_t _would_trip_print_ms = 0;
static bool _have_trip = false;
static uint32_t _last_trip_ms = 0;
static uint32_t _last_trip_peak_ma = 0;
static uint32_t _last_trip_avg_ma = 0;
static uint32_t _last_trip_fault_pct = 0;
static uint32_t _last_trip_edges = 0;           // the fault line's falls in the window that tripped (DRV8701E boards)

// The period `mcur` reports over: accumulated from the windows, published once a second.
static uint32_t _disp_since_ms = 0;
static uint32_t _disp_since_us = 0;             // the same moment, for the driven share
static uint32_t _disp_braked_from_us = 0;       // RP2350DccDriver_main_braked_us() then
static uint16_t _disp_main_peak_raw = 0;
static uint16_t _disp_svc_peak_raw = 0;
static uint32_t _disp_main_sum = 0;
static uint32_t _disp_main_n = 0;
static uint32_t _disp_svc_sum = 0;
static uint32_t _disp_svc_n = 0;
static uint32_t _disp_main_fault = 0;
static uint32_t _disp_main_edges = 0;
static uint32_t _disp_svc_fault = 0;

static bool _last_valid = false;
static uint8_t _blind_periods = 0;              // seconds in a row the powered main track gave no readings (2 at most)
static bool _blind_said = false;                // the "no readings while on" warning has been printed for this spell
static uint32_t _last_main_peak_ma = 0;
static uint32_t _last_main_avg_ma = 0;
static uint32_t _last_main_n = 0;
static uint32_t _last_main_fault = 0;
static uint32_t _last_main_edges = 0;
static uint32_t _last_svc_peak_ma = 0;
static uint32_t _last_svc_avg_ma = 0;
static uint32_t _last_svc_n = 0;
static uint32_t _last_svc_fault = 0;
static uint32_t _last_driven_per10k = 0;        // the share of the last second the main track was driven, not braked
static uint32_t _max_main_ma = 0;               // highest one-second peak since boot
static uint32_t _max_svc_ma = 0;
static bool _live = false;

// Supply voltage (CS_HAS_VM_SENSE boards, work_plan.md Phase 11b): averaged over the same one-second
// period, published for Core 0 as one aligned word plus a flag. While the programming track is
// powered no VM readings arrive and the last value stays.
static uint32_t _disp_vm_sum = 0;
static uint32_t _disp_vm_n = 0;
static volatile uint32_t _last_vm_mv = 0;
static volatile bool _vm_valid = false;
static uint32_t _vm_at_ms = 0;                  // when _last_vm_mv was last measured

// ---- The rule ----------------------------------------------------------------------------------

// The leaky counter of how long a track has been over its limit. A window over the limit adds its
// length; a window under it takes half its length off, never below zero. So a short that the
// chopping shows in only some windows still adds up (it needs to be over more than a third of
// the time), while a surge that fades away -- capacitors charging at power-on -- does not. True
// when the counter has reached `limit_us`.
static bool _over_limit(uint32_t *over_us, bool over, uint32_t window_us, uint32_t limit_us) {

    uint32_t credit = (window_us > PROTECT_CREDIT_MAX_US) ? PROTECT_CREDIT_MAX_US : window_us;

    if (over) {

        *over_us += credit;

    } else {

        uint32_t decay = credit / 2;
        *over_us = (*over_us > decay) ? (*over_us - decay) : 0;

    }

    return *over_us >= limit_us;
}

// The share of a window's readings (in percent) at which the driver's nFAULT line was low.
static uint32_t _fault_percent(uint32_t low, uint32_t readings) {

    return readings ? (low * 100UL) / readings : 0;
}

// A window's currents, the one the trip current is judged on first (MAIN_TRIP_ON_AVERAGE,
// CommandStationTrackHw.h): "8830 mA peak (average 8109 mA)" or "8109 mA average (peak 8830 mA)".
static void _print_window_currents(uint32_t peak_ma, uint32_t avg_ma) {

#if MAIN_TRIP_ON_AVERAGE
    Console.print(avg_ma);
    Console.print(F(" mA average (peak "));
    Console.print(peak_ma);
#else
    Console.print(peak_ma);
    Console.print(F(" mA peak (average "));
    Console.print(avg_ma);
#endif

    Console.print(F(" mA)"));
}

static void _reset_retry_state(const __FlashStringHelper *why) {

    _retries_used = 0;
    _state = PROT_IDLE;
    _main_over_us = 0;

    Console.print(F("Short circuit protection: "));
    Console.println(why);
}

static void _trip_main(uint32_t peak_ma, uint32_t avg_ma, uint32_t fault_pct, uint32_t edges, uint32_t window_us, uint32_t now_ms) {

    CallbacksPower_short_circuit_trip();

    _main_trips++;
    _have_trip = true;
    _last_trip_ms = now_ms;
    _last_trip_peak_ma = peak_ma;
    _last_trip_avg_ma = avg_ma;
    _last_trip_fault_pct = fault_pct;
    _last_trip_edges = edges;

    Console.print(F("*** MAIN TRACK SHORT CIRCUIT: "));
    _print_window_currents(peak_ma, avg_ma);
    Console.print(F(", "));

    if (fault_pct >= PROTECT_FAULT_PERCENT) {

        Console.print(F("the driver's fault output low in "));
        Console.print(fault_pct);
        Console.print(F("% of the readings, for "));
        Console.print(_set_trip_ms);
        Console.println(F(" ms -- power cut"));
        Console.println(F("    " MAIN_FAULT_LINE_NOTE));

    } else if (edges >= PROTECT_CHOP_EDGES) {

        Console.print(F("the driver holding the current at its own limit (its fault line fell "));
        Console.print(edges);
        Console.print(F(" times in "));
        Console.print((window_us + 500UL) / 1000UL);
        Console.print(F(" ms), for "));
        Console.print(_set_trip_ms);
        Console.println(F(" ms -- power cut"));
        Console.println(F("    (the current shown is low: the driver brakes between chops, and most readings come just after DCC edges)"));

    } else {

        Console.print(F("over the "));
        Console.print(_set_trip_ma);
        Console.print(F(" mA limit for "));
        Console.print(_set_trip_ms);
        Console.println(F(" ms -- power cut"));

    }

    uint8_t retry_count = _set_retry_count;

    if (_set_action == CSCFG_SHORT_RETRY && _retries_used < retry_count) {

        _state = PROT_WAITING;
        _retry_at_ms = now_ms + (uint32_t) _set_retry_delay_s * 1000UL;

        Console.print(F("    retry "));
        Console.print(_retries_used + 1);
        Console.print(F(" of "));
        Console.print(retry_count);
        Console.print(F(" in "));
        Console.print(_set_retry_delay_s);
        Console.println(F(" s"));

    } else {

        _state = PROT_HELD_OFF;

        if (_set_action == CSCFG_SHORT_RETRY) {

            Console.print(F("    gave up after "));
            Console.print(_retries_used);
            Console.println(F(" retries"));

        }

        Console.println(F("    power stays OFF until it is switched on again (the display's power button or JMRI's, a Clear Emergency Off,"));
        Console.println(F("    or [On] or [Reset] for this district on the Boosters page)"));

    }
}

static void _trip_service(uint32_t peak_ma, uint32_t fault_pct, uint32_t now_ms) {

    RP2350DccDriver_svc_track_power_set(false);
    _svc_cut = true;
    _svc_trips++;
    _svc_over_us = 0;

    Console.print(F("*** PROGRAMMING TRACK SHORT CIRCUIT: "));
    Console.print(peak_ma);
    Console.print(F(" mA peak, "));

    if (fault_pct >= PROTECT_FAULT_PERCENT) {

        Console.print(F("the driver's fault output low in "));
        Console.print(fault_pct);
        Console.print(F("% of the readings, for "));
        Console.print((uint32_t) SVC_TRIP_TIME_MS);
        Console.println(F(" ms -- programming track power cut"));
        Console.println(F("    (in a hard short the driver shuts itself down and tries again every few ms; it also reports overheating and a track supply that is too low)"));

    } else {

        Console.print(F("over the "));
        Console.print((uint32_t) SVC_TRIP_MA);
        Console.print(F(" mA limit for "));
        Console.print((uint32_t) SVC_TRIP_TIME_MS);
        Console.println(F(" ms -- programming track power cut"));

    }

    Console.println(F("    it is switched on again by the next programming request from LCC, or with 'prot svc on'"));

    (void) now_ms;

    CallbacksDccCv_on_service_short();
}

static void _evaluate_main(const rp2350_current_window_t *w, uint32_t now_ms) {

    if (!CallbacksPower_main_track_is_on()) {

        _main_over_us = 0;
        return;

    }

    if (w->main_samples == 0 && w->main_fault_edges < PROTECT_CHOP_EDGES) {

        return;   // nothing was measurable in this window (the bridge only just powered, or only cutouts)

    }

    // The chop count is hardware, so it is judged even in a window without readings (2026-10-30).
    uint32_t peak_ma = RP2350DccDriver_main_current_ma(w->main_peak_raw);
    uint32_t avg_ma = w->main_samples ? RP2350DccDriver_main_current_ma((uint16_t) (w->main_sum_raw / w->main_samples)) : 0;
    uint32_t fault_pct = _fault_percent(w->main_fault_low, w->main_samples);
#if MAIN_TRIP_ON_AVERAGE
    bool over_current = (w->main_samples > 0) && (avg_ma >= _set_trip_ma);   // CommandStationTrackHw.h says why
#else
    bool over_current = (peak_ma >= _set_trip_ma);
#endif
    bool over = over_current || (fault_pct >= PROTECT_FAULT_PERCENT) || (w->main_fault_edges >= PROTECT_CHOP_EDGES);

    if (!_over_limit(&_main_over_us, over, w->window_us, (uint32_t) _set_trip_ms * 1000UL)) {

        return;

    }

    _main_over_us = 0;

    if (_main_enabled) {

        _trip_main(peak_ma, avg_ma, fault_pct, w->main_fault_edges, w->window_us, now_ms);
        return;

    }

    _main_would_trip++;

    if (now_ms - _would_trip_print_ms >= 1000UL) {

        _would_trip_print_ms = now_ms;
        Console.print(F("(main track protection is OFF: this would have tripped, "));
        _print_window_currents(peak_ma, avg_ma);
        Console.print(F(", driver fault output low in "));
        Console.print(fault_pct);
        Console.print(F("% of the readings"));

#if MAIN_FAULT_CHOP_EDGES
        Console.print(F(", its fault line fell "));
        Console.print(w->main_fault_edges);
        Console.print(F(" times in the last window"));
#endif

        Console.println(F(")"));

    }
}

static void _evaluate_service(const rp2350_current_window_t *w, uint32_t now_ms) {

    if (!RP2350DccDriver_svc_track_powered()) {

        _svc_over_us = 0;
        return;

    }

    if (w->svc_samples == 0) {

        return;

    }

    uint32_t peak_ma = RP2350DccDriver_svc_current_ma(w->svc_peak_raw);
    uint32_t fault_pct = _fault_percent(w->svc_fault_low, w->svc_fault_checks);
    bool over = (peak_ma >= (uint32_t) SVC_TRIP_MA) || (fault_pct >= PROTECT_FAULT_PERCENT);

    if (!_over_limit(&_svc_over_us, over, w->window_us, (uint32_t) SVC_TRIP_TIME_MS * 1000UL)) {

        return;

    }

    if (_svc_enabled) {

        _trip_service(peak_ma, fault_pct, now_ms);
        return;

    }

    _svc_over_us = 0;
    _svc_would_trip++;

    if (now_ms - _would_trip_print_ms >= 1000UL) {

        _would_trip_print_ms = now_ms;
        Console.print(F("(programming track protection is OFF: this would have tripped, "));
        Console.print(peak_ma);
        Console.print(F(" mA peak, driver fault output low in "));
        Console.print(fault_pct);
        Console.println(F("% of the readings)"));

    }
}

// The retry timing and the bookkeeping that follows the layout's own power requests. Cheap; runs
// on every call, not once a window.
static void _run_state(uint32_t now_ms) {

    switch (_state) {

        case PROT_IDLE:

            break;

        case PROT_WAITING:

            if (!CallbacksPower_short_circuit_latched()) {

                _reset_retry_state(F("the layout switched power on again itself -- the retry count starts over"));
                break;

            }

            if ((int32_t) (now_ms - _retry_at_ms) < 0) {

                break;

            }

            if (_set_action != CSCFG_SHORT_RETRY) {

                _state = PROT_HELD_OFF;
                Console.println(F("Short circuit protection: retry cancelled -- the action was changed to stay off"));
                break;

            }

            if (CallbacksPower_short_circuit_restore()) {

                _retries_used++;
                _retried_at_ms = now_ms;
                _main_over_us = 0;
                _state = PROT_RETRIED;

                Console.print(F("Short circuit protection: retry "));
                Console.print(_retries_used);
                Console.print(F(" of "));
                Console.print(_set_retry_count);
                Console.println(F(" -- power restored"));

            } else if (!CallbacksPower_short_circuit_latched()) {

                _reset_retry_state(F("the layout switched power on again itself -- the retry count starts over"));

            } else {

                _state = PROT_HELD_OFF;
                Console.println(F("Short circuit protection: not retrying -- the layout has power switched off"));

            }

            break;

        case PROT_HELD_OFF:

            if (!CallbacksPower_short_circuit_latched()) {

                _reset_retry_state(F("the layout switched power on again -- the retry count starts over"));

            }

            break;

        case PROT_RETRIED:

            if (!CallbacksPower_main_track_is_on()) {

                _reset_retry_state(F("power was switched off from the layout -- the retry count starts over"));
                break;

            }

            if (now_ms - _retried_at_ms >= CALLBACKS_PROTECT_STABLE_MS) {

                _retries_used = 0;
                _state = PROT_IDLE;
                Console.println(F("Short circuit protection: the track has stayed powered -- the retry count starts over"));

            }

            break;

    }
}

// ---- The current display (`mcur`) ------------------------------------------------------------

static void _print_calibration_line(void) {

    uint16_t cal = RP2350DccDriver_main_current_cal();

    Console.print(F("    main track current: this hardware's typical scaling x"));
    Console.print((float) MAIN_CS_TYPICAL_PER10K / (float) RP2350DCC_MAIN_CAL_ONE, 4);

    if (cal == RP2350DCC_MAIN_CAL_ONE) {

        Console.println(F(", no refinement for this board ('mcal')"));

    } else {

        Console.print(F(", refined for this board x"));
        Console.print((float) cal / (float) RP2350DCC_MAIN_CAL_ONE, 4);
        Console.println(F(" ('mcal')"));

    }
}

static void _print_live_line(void) {

    Console.print(F("I main "));

    if (!CallbacksPower_main_track_is_on()) {

        Console.print(F("off"));

    } else if (_last_main_n == 0) {

        Console.print(F("--"));

    } else {

        Console.print(_last_main_peak_ma);
        Console.print(F(" pk / "));
        Console.print(_last_main_avg_ma);
        Console.print(F(" avg mA"));

    }

    Console.print(F("   prog "));

    if (!RP2350DccDriver_svc_track_powered()) {

        Console.print(F("off"));

    } else {

        Console.print(_last_svc_peak_ma);
        Console.print(F(" pk / "));
        Console.print(_last_svc_avg_ma);
        Console.print(F(" avg mA"));

    }

    Console.print(F("   over limit "));
    Console.print(_main_over_us / 1000UL);
    Console.print(F(" of "));
    Console.print(_set_trip_ms);
    Console.print(F(" ms   nFAULT low: main "));
    Console.print(_last_main_fault);
    Console.print(F(", prog "));
    Console.print(_last_svc_fault);

#if MAIN_FAULT_CHOP_EDGES
    Console.print(F("   main chops "));
    Console.print(_last_main_edges);
#endif

#if CS_HAS_VM_SENSE
    uint32_t supply_mv, track_mv;

    if (CallbacksProtect_voltages_mv(&supply_mv, &track_mv)) {

        Console.print(F("   supply "));
        Console.print((float) supply_mv / 1000.0f, 1);
        Console.print(F(" V, track ~"));
        Console.print((float) track_mv / 1000.0f, 1);
        Console.print(F(" V"));

    }
#endif

    Console.println();
}

static void _accumulate_display(const rp2350_current_window_t *w, uint32_t now_ms) {

    if (w->main_peak_raw > _disp_main_peak_raw) {

        _disp_main_peak_raw = w->main_peak_raw;

    }

    if (w->svc_peak_raw > _disp_svc_peak_raw) {

        _disp_svc_peak_raw = w->svc_peak_raw;

    }

    _disp_main_sum += w->main_sum_raw;
    _disp_main_n += w->main_samples;
    _disp_svc_sum += w->svc_sum_raw;
    _disp_svc_n += w->svc_samples;
    _disp_main_fault += w->main_fault_low;
    _disp_main_edges += w->main_fault_edges;
    _disp_svc_fault += w->svc_fault_low;
    _disp_vm_sum += w->vm_sum_raw;
    _disp_vm_n += w->vm_samples;

    if (now_ms - _disp_since_ms < DISPLAY_PERIOD_MS) {

        return;

    }

    if (_disp_vm_n > 0) {

        _last_vm_mv = RP2350DccDriver_vm_mv(_disp_vm_sum, _disp_vm_n);
        _vm_valid = true;
        _vm_at_ms = now_ms;

    }

    _disp_vm_sum = 0;
    _disp_vm_n = 0;

    // A powered main track with no readings cannot be protected by the current or the sampled fault
    // line (2026-10-30: 35.8 minutes after a power-on it read nothing, a timer comparison since
    // fixed). Two whole seconds in a row, so a power-on at the very end of one does not count; said
    // once each time it starts, so it is not missed again.
    bool blind = CallbacksPower_main_track_is_on() && _disp_main_n == 0;
#if defined(CS_COMPILE_DIAGNOSTICS)
    blind = blind && RP2350DccDriver_main_sampling();   // `msample off` stops them on purpose
#endif

    _blind_periods = blind ? (uint8_t) (_blind_periods < 2 ? _blind_periods + 1 : 2) : 0;

    if (_blind_periods == 2 && !_blind_said) {

        Console.println(F("*** Current monitor: the main track is on but has given no readings for 2 s -- its short circuit protection cannot see the current"));
        _blind_said = true;

    }

    if (_blind_periods == 0) {

        _blind_said = false;

    }

    _last_main_n = _disp_main_n;
    _last_main_peak_ma = RP2350DccDriver_main_current_ma(_disp_main_peak_raw);
    _last_main_avg_ma = _disp_main_n ? RP2350DccDriver_main_current_ma((uint16_t) (_disp_main_sum / _disp_main_n)) : 0;
    _last_main_fault = _disp_main_fault;
    _last_main_edges = _disp_main_edges;

    // How much of the second the main track was driven: a supply's current is the load's times this,
    // plus the station's own (for checking `mcal` against a supply's reading).
    uint32_t now_us = RP2350DccDriver_get_timestamp_usec();
    uint32_t braked_us = RP2350DccDriver_main_braked_us();
    uint32_t period_us = now_us - _disp_since_us;
    uint32_t braked_in_us = braked_us - _disp_braked_from_us;
    _last_driven_per10k = (period_us > braked_in_us) ? (uint32_t) (((uint64_t) (period_us - braked_in_us) * 10000ULL) / period_us) : 0;
    _disp_since_us = now_us;
    _disp_braked_from_us = braked_us;

    _last_svc_n = _disp_svc_n;
    _last_svc_peak_ma = RP2350DccDriver_svc_current_ma(_disp_svc_peak_raw);
    _last_svc_avg_ma = _disp_svc_n ? RP2350DccDriver_svc_current_ma((uint16_t) (_disp_svc_sum / _disp_svc_n)) : 0;
    _last_svc_fault = _disp_svc_fault;
    _last_valid = true;

    if (_last_main_peak_ma > _max_main_ma) {

        _max_main_ma = _last_main_peak_ma;

    }

    if (_last_svc_peak_ma > _max_svc_ma) {

        _max_svc_ma = _last_svc_peak_ma;

    }

    _disp_main_peak_raw = 0;
    _disp_svc_peak_raw = 0;
    _disp_main_sum = 0;
    _disp_main_n = 0;
    _disp_svc_sum = 0;
    _disp_svc_n = 0;
    _disp_main_fault = 0;
    _disp_main_edges = 0;
    _disp_svc_fault = 0;
    _disp_since_ms = now_ms;

    if (_live) {

        _print_live_line();

    }
}

// ---- Core 1: entry points ------------------------------------------------------------------------

void CallbacksProtect_initialize(void) {

    rp2350_current_window_t discard;

    RP2350DccDriver_current_take_window(&discard);   // start the first window now, not at power-up
    _last_take_us = RP2350DccDriver_get_timestamp_usec();
    _disp_since_ms = millis();
    _disp_since_us = _last_take_us;
    _disp_braked_from_us = RP2350DccDriver_main_braked_us();
}

void CallbacksProtect_run(void) {

    uint32_t now_ms = millis();

    _run_state(now_ms);

    uint32_t now_us = RP2350DccDriver_get_timestamp_usec();

    if ((uint32_t) (now_us - _last_take_us) < PROTECT_WINDOW_US) {

        return;

    }

    _last_take_us = now_us;

    rp2350_current_window_t w;
    RP2350DccDriver_current_take_window(&w);

    _accumulate_display(&w, now_ms);
    _evaluate_main(&w, now_ms);
    _evaluate_service(&w, now_ms);
}

bool CallbacksProtect_service_track_is_cut(void) {

    return _svc_cut;
}

void CallbacksProtect_service_restore(void) {

    if (!_svc_cut) {

        return;

    }

    _svc_cut = false;
    _svc_over_us = 0;
    RP2350DccDriver_svc_track_power_set(true);

    Console.println(F("Programming track power ON again"));
}

void CallbacksProtect_service_forget_cut(void) {

    _svc_cut = false;
    _svc_over_us = 0;
}

void CallbacksProtect_set_main_enabled(bool enabled) {

    _main_enabled = enabled;
    _main_over_us = 0;

    if (enabled) {

        Console.println(F("  main track short circuit protection ON"));

    } else {

        Console.println(F("  *** main track short circuit protection is OFF -- readings are still taken and shown, but a short circuit will NOT cut the power"));
        Console.println(F("      (until 'prot on' or the next reboot; the driver still limits the current itself)"));

    }
}

void CallbacksProtect_set_service_enabled(bool enabled) {

    _svc_enabled = enabled;
    _svc_over_us = 0;

    if (enabled) {

        Console.println(F("  programming track short circuit protection ON"));
        CallbacksProtect_service_restore();

    } else {

        Console.println(F("  *** programming track short circuit protection is OFF -- a short there will NOT cut its power"));

    }
}

void CallbacksProtect_set_live(bool on) {

    _live = on;

    Console.println(on ? F("  live current line every second: ON ('mcur off' to stop)") : F("  live current line: OFF"));
}

void CallbacksProtect_print_calibration(void) {

    _print_calibration_line();
    Console.println(F("  mcal <loaded> <no load>   the track supply's current, as its own meter shows it: with a steady"));
    Console.println(F("               load on the main track now, and with the main track on and nothing on it, at the same"));
    Console.println(F("               voltage. In mA (7000 270) or in A with a point (7.000 0.270). The station takes off"));
    Console.println(F("               the no-load current and the RailCom cutouts' share itself, and refines its readings to"));
    Console.println(F("               match from then on (display, mcur, JMRI's meter, the trip current). Kept in the EEPROM's"));
    Console.println(F("               protected region (cfgdefaults and factoryreset leave it). The load: at least 1000 mA."));
    Console.println(F("  mcal clear   back to this hardware's typical scaling"));
}

void CallbacksProtect_calibrate(uint32_t loaded_ma, uint32_t no_load_ma) {

    if (!CallbacksPower_main_track_is_on() || !_last_valid || _last_main_n == 0 || _last_driven_per10k == 0) {

        Console.println(F("  mcal: the main track has to be on and reading, with the load on it"));
        return;

    }

    uint32_t read_ma = _last_main_avg_ma;

    // The supply delivers the load's current only while the track is driven, and the station's own
    // current all the time.
    uint32_t real_ma = (loaded_ma > no_load_ma)
                       ? (uint32_t) (((uint64_t) (loaded_ma - no_load_ma) * 10000ULL + _last_driven_per10k / 2) / _last_driven_per10k)
                       : 0;

    Console.print(F("  the load's current: ("));
    Console.print(loaded_ma);
    Console.print(F(" - "));
    Console.print(no_load_ma);
    Console.print(F(") mA / "));
    Console.print((float) _last_driven_per10k / 100.0f, 2);
    Console.print(F(" % driven = "));
    Console.print(real_ma);
    Console.print(F(" mA; the last second read "));
    Console.print(read_ma);
    Console.println(F(" mA"));

    if (read_ma < MCAL_MIN_MA || real_ma < MCAL_MIN_MA) {

        Console.print(F("  mcal: needs a load of at least "));
        Console.print(MCAL_MIN_MA);
        Console.println(F(" mA, read and real"));
        return;

    }

    uint16_t old_cal = RP2350DccDriver_main_current_cal();
    uint32_t cal = (uint32_t) (((uint64_t) old_cal * real_ma + read_ma / 2) / read_ma);

    if (cal < RP2350DCC_MAIN_CAL_MIN || cal > RP2350DCC_MAIN_CAL_MAX) {

        Console.print(F("  mcal: that would scale the readings by x"));
        Console.print((float) cal / (float) RP2350DCC_MAIN_CAL_ONE, 4);
        Console.println(F(", outside 0.8-1.2 -- not taken (a board's spread is a few %: check the two currents)"));
        return;

    }

    RP2350DccDriver_set_main_current_cal((uint16_t) cal);
    ConfigMemHelper_request_main_current_cal((uint16_t) cal);

    Console.print(F("  main track current refined for this board: x"));
    Console.print((float) cal / (float) RP2350DCC_MAIN_CAL_ONE, 4);
    Console.print(F(" (was x"));
    Console.print((float) old_cal / (float) RP2350DCC_MAIN_CAL_ONE, 4);
    Console.print(F(", on top of this hardware's typical x"));
    Console.print((float) MAIN_CS_TYPICAL_PER10K / (float) RP2350DCC_MAIN_CAL_ONE, 4);
    Console.print(F("): it reads "));
    Console.print(real_ma);
    Console.println(F(" mA from now on"));
}

void CallbacksProtect_calibrate_clear(void) {

    RP2350DccDriver_set_main_current_cal(0);
    ConfigMemHelper_request_main_current_cal(0);
    Console.println(F("  main track current: back to this hardware's typical scaling"));
}

bool CallbacksProtect_last_main_trip(uint32_t *trips_out, uint32_t *at_ms_out, uint32_t *peak_ma_out) {

    *trips_out = _main_trips;

    if (!_have_trip) {
        return false;
    }

    *at_ms_out = _last_trip_ms;
    *peak_ma_out = _last_trip_peak_ma;
    return true;
}

bool CallbacksProtect_main_current_ma(uint32_t *peak_ma_out, uint32_t *avg_ma_out) {

    if (!_last_valid) {
        return false;
    }

    if (peak_ma_out) {
        *peak_ma_out = _last_main_peak_ma;
    }
    if (avg_ma_out) {
        *avg_ma_out = _last_main_avg_ma;
    }

    return true;
}

bool CallbacksProtect_voltages_mv(uint32_t *supply_mv_out, uint32_t *track_mv_out) {

#if CS_HAS_VM_SENSE
    if (!_vm_valid) {
        return false;
    }

    uint32_t supply_mv = _last_vm_mv;
    uint32_t track_mv = 0;

    if (CallbacksPower_main_track_is_on()) {

        uint32_t drop_mv = (_last_main_avg_ma * (uint32_t) TRACK_DROP_MOHM) / 1000UL + (uint32_t) TRACK_DIODE_MV;
        track_mv = (supply_mv > drop_mv) ? supply_mv - drop_mv : 0;

    }

    if (supply_mv_out) {
        *supply_mv_out = supply_mv;
    }
    if (track_mv_out) {
        *track_mv_out = track_mv;
    }

    return true;
#else
    (void) supply_mv_out;
    (void) track_mv_out;
    return false;
#endif
}

void CallbacksProtect_print_current(void) {

#if CS_HAS_VM_SENSE
    uint32_t supply_mv, track_mv;

    Console.print(F("Supply (VM): "));

    if (!CallbacksProtect_voltages_mv(&supply_mv, &track_mv)) {

        Console.println(F("no reading yet"));

    } else {

        Console.print((float) supply_mv / 1000.0f, 2);
        Console.print(F(" V, measured "));
        Console.print((millis() - _vm_at_ms) / 1000UL);
        Console.print(F(" s ago (held while the programming track is powered). Track voltage estimate: "));

        if (CallbacksPower_main_track_is_on()) {

            Console.print((float) track_mv / 1000.0f, 2);
            Console.print(F(" V (VM - "));
            Console.print((uint32_t) TRACK_DROP_MOHM);
            Console.print(F(" mOhm x I - "));
            Console.print((uint32_t) TRACK_DIODE_MV);
            Console.println(F(" mV)"));

        } else {

            Console.println(F("0 V, main track off"));

        }

    }
#endif

    Console.println(F("Track current, peak / average over the last second (absolute, from the drivers' current sense):"));

    if (!_last_valid) {

        Console.println(F("  no complete second measured yet"));
        return;

    }

    Console.print(F("  main track:        "));

    if (!CallbacksPower_main_track_is_on()) {

        Console.print(F("power off"));

    } else if (_last_main_n == 0) {

        Console.print(F("no readings"));

    } else {

        Console.print(_last_main_peak_ma);
        Console.print(F(" / "));
        Console.print(_last_main_avg_ma);
        Console.print(F(" mA  ("));
        Console.print(_last_main_n);
        Console.print(F(" readings)"));

    }

    Console.print(F("   nFAULT low "));
    Console.print(_last_main_fault);

#if MAIN_FAULT_CHOP_EDGES
    Console.print(F("   chops "));
    Console.print(_last_main_edges);
#endif

    Console.print(F("   highest second since boot "));
    Console.print(_max_main_ma);
    Console.println(F(" mA"));

    float off_mv;
    uint32_t off_n, off_dropped;

    if (RP2350DccDriver_main_cs_offset(&off_mv, &off_n, &off_dropped)) {

        Console.print(F("    sense amplifier offset taken off: "));
        Console.print(off_mv, 1);

        if (off_n == 0) {

            Console.print(F(" mV (the datasheet's typical value: no cutout measured yet)"));

        } else {

            Console.print(F(" mV, from "));
            Console.print(off_n);
            Console.print(F(" readings in RailCom cutouts"));

            if (off_dropped > 0) {

                Console.print(F(" ("));
                Console.print(off_dropped);
                Console.print(F(" dropped as implausible)"));

            }

        }

        Console.println();

    }

    _print_calibration_line();

    if (CallbacksPower_main_track_is_on()) {

        Console.print(F("    driven "));
        Console.print((float) _last_driven_per10k / 100.0f, 2);
        Console.println(F(" % of that second, braked the rest (RailCom cutouts): a supply's current is the load's times that, plus the station's own"));

    }

    Console.print(F("  programming track: "));

    if (!RP2350DccDriver_svc_track_powered()) {

        Console.print(F("power off"));

    } else {

        Console.print(_last_svc_peak_ma);
        Console.print(F(" / "));
        Console.print(_last_svc_avg_ma);
        Console.print(F(" mA  ("));
        Console.print(_last_svc_n);
        Console.print(F(" readings)"));

    }

    Console.print(F("   nFAULT low "));
    Console.print(_last_svc_fault);
    Console.print(F("   highest second since boot "));
    Console.print(_max_svc_ma);
    Console.println(F(" mA"));

    Console.print(F("  main track limit: "));
    Console.print(_set_trip_ma);
#if MAIN_TRIP_ON_AVERAGE
    Console.print(F(" mA (each 5 ms window's average) for "));
#else
    Console.print(F(" mA (each 5 ms window's peak) for "));
#endif
    Console.print(_set_trip_ms);
    Console.print(F(" ms; over it for "));
    Console.print(_main_over_us / 1000UL);
    Console.println(F(" ms now"));
}

static const __FlashStringHelper *_state_text(void) {

    switch (_state) {

        case PROT_IDLE:      return F("idle");
        case PROT_WAITING:   return F("tripped, waiting to retry");
        case PROT_RETRIED:   return F("retried, watching it stay up");
        default:             return F("tripped, staying off");

    }
}

void CallbacksProtect_print_status(void) {

    Console.print(F("Short circuit protection -- track drivers: "));
    Console.println(F(CS_TRACK_HW_NAME));

#if defined(CS_COMPILE_DIAGNOSTICS)

    if (!RP2350DccDriver_main_sampling()) {

        Console.println(F("  *** main track current sampling is switched OFF ('msample on'): the main track is NOT being measured, so nothing can trip it"));

    }

#endif /* CS_COMPILE_DIAGNOSTICS */

    Console.print(F("  main track: protection "));
    Console.print(_main_enabled ? F("ON") : F("OFF (monitor only)"));
    Console.print(F(", power "));

    if (CallbacksPower_main_track_is_on()) {

        Console.println(F("ON"));

    } else if (CallbacksPower_short_circuit_latched()) {

        Console.println(CallbacksPower_held_by_watchdog() ? F("OFF, held off after a watchdog reset")
                       : CallbacksPower_held_for_firmware_upgrade() ? F("OFF, held off for a firmware upgrade")
                                                                     : F("OFF, held off by a short circuit trip"));

    } else {

        Console.println(CallbacksPower_off_by_district() ? F("OFF (switched off for this district only)")
                                                         : F("OFF (switched off with the layout: Emergency Off)"));

    }

#if MAIN_TRIP_ON_AVERAGE
    Console.print(F("    rule: a 5 ms window's average over "));
#else
    Console.print(F("    rule: a 5 ms window's peak over "));
#endif
    Console.print(_set_trip_ma);
    Console.print(F(" mA, or the driver's fault output low for half the readings, "));

#if MAIN_FAULT_CHOP_EDGES
    Console.print(F("or the driver chopping at its limit ("));
    Console.print(PROTECT_CHOP_EDGES);
    Console.print(F(" falls of its fault line in a window), "));
#endif

    Console.print(F("for "));
    Console.print(_set_trip_ms);
    Console.print(F(" ms (driver limits at "));
    Console.print((uint32_t) (((uint64_t) MAIN_ITRIP_MA * MAIN_CS_TYPICAL_PER10K * RP2350DccDriver_main_current_cal())
                              / ((uint64_t) RP2350DCC_MAIN_CAL_ONE * RP2350DCC_MAIN_CAL_ONE)));   // as the scaled readings put it
    Console.print(F(" mA, highest allowed setting "));
    Console.print((uint32_t) MAIN_TRIP_MAX_MA);
    Console.println(F(" mA)"));
    _print_calibration_line();

    Console.print(F("    after a trip: "));

    if (_set_action == CSCFG_SHORT_RETRY) {

        Console.print(F("retry up to "));
        Console.print(_set_retry_count);
        Console.print(F(" times in a row, "));
        Console.print(_set_retry_delay_s);
        Console.println(F(" s apart"));

    } else {

        Console.println(F("stay off until power is switched on again"));

    }

    Console.print(F("    state: "));
    Console.print(_state_text());

    if (_state == PROT_WAITING) {

        int32_t left = (int32_t) (_retry_at_ms - millis());

        Console.print(F(" (retry "));
        Console.print(_retries_used + 1);
        Console.print(F(" in "));
        Console.print(left > 0 ? (left + 999) / 1000 : 0);
        Console.print(F(" s)"));

    } else if (_state == PROT_RETRIED) {

        Console.print(F(" (retry "));
        Console.print(_retries_used);
        Console.print(F(" of "));
        Console.print(_set_retry_count);
        Console.print(F(" in use)"));

    }

    Console.println();

    Console.print(F("    trips since boot: "));
    Console.print(_main_trips);

    if (_have_trip) {

        Console.print(F("; last one "));
        Console.print((millis() - _last_trip_ms) / 1000UL);
        Console.print(F(" s ago, "));
        Console.print(_last_trip_peak_ma);
        Console.print(F(" mA peak, "));
        Console.print(_last_trip_avg_ma);
        Console.print(F(" mA average"));

        if (_last_trip_fault_pct > 0) {

            Console.print(F(", driver fault output low in "));
            Console.print(_last_trip_fault_pct);
            Console.print(F("%"));

        }

        if (_last_trip_edges > 0) {

            Console.print(F(", its fault line fell "));
            Console.print(_last_trip_edges);
            Console.print(F(" times in the last window"));

        }

    }

    Console.println();

    if (_main_would_trip > 0) {

        Console.print(F("    would have tripped while protection was off: "));
        Console.println(_main_would_trip);

    }

    Console.print(F("  programming track: protection "));
    Console.print(_svc_enabled ? F("ON") : F("OFF (monitor only)"));
    Console.print(F(", power "));
    Console.println(RP2350DccDriver_svc_track_powered() ? F("ON") : (_svc_cut ? F("OFF, cut by a short circuit") : F("OFF")));

    Console.print(F("    rule: over "));
    Console.print((uint32_t) SVC_TRIP_MA);
    Console.print(F(" mA, or the driver's fault output low for half the readings, for "));
    Console.print((uint32_t) SVC_TRIP_TIME_MS);
    Console.print(F(" ms (driver limits at "));
    Console.print((uint32_t) SVC_ITRIP_MA);
    Console.println(F(" mA); fixed, not a setting"));

    Console.print(F("    trips since boot: "));
    Console.print(_svc_trips);

    if (_svc_would_trip > 0) {

        Console.print(F(", would have tripped while protection was off: "));
        Console.print(_svc_would_trip);

    }

    Console.println();

    if (CallbacksPower_announcements_dropped() > 0) {

        Console.print(F("  LCC announcements that did not fit the queue: "));
        Console.println(CallbacksPower_announcements_dropped());

    }
}
