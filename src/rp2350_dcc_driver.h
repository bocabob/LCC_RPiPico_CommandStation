// rp2350_dcc_driver.h
//
// Hardware driver interface for OpenDccCLib on RP2350 (Pico2), Arduino-Pico core.
//
// Phase 1 scope: main track bit generation + power control only. No RailCom
// timer, no current-sense read yet — those land in Phase 3 and Phase 2/5
// respectively (see work_plan.md). Service track's base callbacks (power,
// pin toggle) ARE implemented here since the pins were reserved in Phase 0,
// but nothing in Phase 1 calls DccApplicationCommandStationServiceTrack_power_on()
// yet, so the service track output stays electrically idle.
//
// Architecture: single shared fixed-period (58us) timer drives
// DccConfig_58us_timer_isr(), which ticks both track's bit encoders — this
// matches OpenDccCLib's own reference implementation (TI MSPM0 example)
// rather than the per-half-bit variable-period timer suggested by reading
// dcc_application_command_station_main_track.h in isolation. See
// pin_map_and_interfaces.md for why.
//
// Timer implementation (since 2026-09-26): two hardware alarms claimed with
// hardware_alarm_claim_unused(), one for the 58us tick and one for the
// RailCom cutout's one-shot steps, each with its own interrupt handler in RAM
// (irq_set_exclusive_handler), and every function those handlers reach in RAM
// too -- the driver's through __not_in_flash_func(), the library's through
// DCC_ISR_FUNC (dcc_user_config.h; OpenDccCLib's hook, our #17). See the comment
// above the alarms in the .cpp.
//
// History. Until 2026-09-26 both timers ran on an SDK alarm pool created with
// alarm_pool_create_with_unused_hardware_alarm() from Core 1's setup1(). Its
// interrupt handler is precompiled in libpico.a and runs from flash, which
// Core 1 shares with Core 0 through the XIP cache; the status display's flash
// traffic slowed the tick and made the cutout start late (work_plan.md,
// Phase 10). Before the pool, two other setups were tried and root-caused
// (Phase 1 and Phase 4 -- see git history and work_plan.md; traced through
// the Pico SDK source, not guessed): the SDK's "default" pool binds its IRQ
// to Core 0, which runs the C-runtime startup, whatever core later adds the
// timer; and the first raw hardware-alarm attempt enabled the IRQ at the NVIC
// (irq_set_enabled) but never at the timer peripheral (timer_hw->inte). The
// alarms now set both.
//
// Initialized from Core 1 (see pin_map_and_interfaces.md's dual-core split):
// RP2040/RP2350 IRQ enable state is per core, and the alarms are set up from
// RP2350DccDriver_shared_timer_start(), which runs from Core 1's setup1(), so
// both interrupts run on Core 1.

#ifndef __RP2350_DCC_DRIVER__
#define __RP2350_DCC_DRIVER__

#include <stdbool.h>
#include <stdint.h>

#include "../BoardSettings.h"   // CS_COMPILE_DIAGNOSTICS: which of the declarations below exist
#include "dcc/dcc_types.h"      // dcc_railcom_channel_enum (uart_read tags each byte with its window)

#ifdef __cplusplus
extern "C" {
#endif

// One-time hardware setup (GPIO directions/initial states). Call once from
// Core 1's setup1(), before DccConfig_initialize(). Also where the lock
// below's spinlock is claimed -- see its own comment for why that matters.
extern void RP2350DccDriver_initialize(void);

// LATENT HAZARD, not yet a live bug (2026-09-19): Arduino-Pico's main.cpp
// calls multicore_launch_core1() and then Core 0's setup() immediately,
// with no barrier between them -- Core 0's setup() and Core 1's setup1()
// genuinely race. Core 0 has no code yet, so nothing calls lock() before
// RP2350DccDriver_initialize() (Core 1) claims the spinlock below. Once
// Phase 4 steps 2-4 add real Core 0 setup() code, it must not call
// lock()/unlock() before that -- either sequence Core 0's own init to wait
// on a "Core 1 ready" flag, or move the DCC driver's initialize() earlier
// (e.g. before multicore_launch_core1(), from Core 0, since claiming/
// initializing a spinlock is itself core-agnostic).
//
// Nestable, cross-core-safe critical section (Phase 4) — a claimed hardware
// spinlock for mutual exclusion between cores, plus this-core IRQ disable
// (a spinlock alone doesn't stop this core's own ISR from preempting
// mid-section, and the shared timer's ISR above — genuinely on Core 1 now,
// see above — touches the same scheduler state Core 0's future LCC/CAN
// handlers will). Nesting depth and saved IRQ state are tracked per core, so
// each core's own nested lock()/unlock() pairs are independent of the
// other's.
//
// LIMIT (found 2026-09-20): mutual exclusion holds only between code that
// takes THIS lock. OpenDccCLib takes it in the RailCom decoder alone -- the
// scheduler (DccConfig_run() -> DccScheduler_run()), the bit encoder and the
// 58us ISR never do -- so from Core 0 it does not exclude any of them. Core 0
// code that has to change encoder/timer state (e.g. main track power on/off)
// must hand the request to Core 1 instead; see callbacks_power.h, and
// work_plan.md's "Known gap" item for the scheduler-insert side of this.
extern void RP2350DccDriver_lock_shared_resources(void);
extern void RP2350DccDriver_unlock_shared_resources(void);

// Free-running microsecond timestamp. RP2350 has a dedicated 1MHz hardware
// counter for this (time_us_32()) — no software tick-counting needed, unlike
// the TI reference this driver is patterned after.
extern uint32_t RP2350DccDriver_get_timestamp_usec(void);

// Shared fixed-period timer (58us) — drives DccConfig_58us_timer_isr(), which
// ticks both track's bit encoders via the SDK's alarm-pool API, on an
// explicit Core-1-bound pool (see the header comment above). Safe to call
// again to change the period.
extern void RP2350DccDriver_shared_timer_start(uint16_t period_usec);
extern void RP2350DccDriver_shared_timer_stop(void);

// Toggle the main/service track DCC signal GPIO pin. Called from ISR context
// by the bit encoder's tick_isr — must be fast.
extern void RP2350DccDriver_main_pin_toggle(void);
extern void RP2350DccDriver_svc_pin_toggle(void);

// Enable/disable track power (H-bridge nSLEEP). enabled=true means power on.
extern void RP2350DccDriver_main_track_power_set(bool enabled);
extern void RP2350DccDriver_svc_track_power_set(bool enabled);

// Service track current sense: approximate milliamps ABOVE a tracked idle
// baseline (changed 2026-09-16 — was absolute mA). src/dcc/dcc_service_mode_common.c
// compares the returned value directly against USER_DEFINED_DCC_ACK_THRESHOLD_MA
// for ACK pulse-width discrimination, so that threshold is now a margin above
// the decoder's quiescent current, which is how S-9.2.3 defines an ACK in the
// first place. Absolute mA was never safe: the DRV8874's IPROPI has a per-chip
// fixed offset of up to +/-30mA at low currents, and swapping carriers on the
// v1C PCB moved the idle reading from "clears 25mA with an ACK" to "never
// does". See the tracker notes above the implementation in the .cpp.
// Reads SVC_CS_PIN (gp28, ADC2) at 1.1205 mV/mA (450uA/A x the Pololu
// carrier's on-board 2.49k). Called from inside DccConfig_58us_timer_isr() —
// see dcc_config.c — so it has to complete well within the 58us tick budget;
// RP2350's ADC conversion is roughly 2us and the tracker is a few float ops.
extern uint16_t RP2350DccDriver_svc_current_sense_read(void);

// Current tracked idle baseline, in mA — bench diagnostics only.
extern float RP2350DccDriver_svc_current_baseline_ma(void);

// True while the service track's bridge is powered (nSLEEP high), as far as
// RP2350DccDriver_svc_track_power_set() has been told. The short circuit protection
// (callbacks_protect.*) cuts and restores the programming track through that function and
// needs to know which it is.
extern bool RP2350DccDriver_svc_track_powered(void);

// ---- Current monitor (Phase 5, 2026-09-21) --------------------------------------------
// The statistics the short circuit protection is built on, gathered by the 58us ISR
// (inside RP2350DccDriver_svc_current_sense_read(), which already reads the ADC every tick
// -- see the comment above _monitor_sample_main_and_faults in the .cpp for how, and why
// there). Values are the ADC's raw 12-bit counts; convert with the two functions below.
// nFAULT is the DRV8874's fault line (overcurrent above its own 6-10 A, overtemperature,
// undervoltage; NOT the current chopping at its ITRIP limit). On the DRV8701E board it is that
// driver's nFAULT and its SNSOUT together, so there it DOES go low while the driver chops.
typedef struct {

    uint32_t window_us;          // how long ago the previous window was taken, measured

    // Main track: readings taken while the bridge was powered and ENABLE was high (so not in
    // a RailCom cutout), one every fifth 58us tick.
    uint32_t main_samples;
    uint32_t main_sum_raw;
    uint16_t main_peak_raw;
    uint32_t main_fault_low;     // of those samples, how many found nFAULT asserted

    // DRV8701E boards (MAIN_FAULT_CHOP_EDGES): the fault line's falling edges in this window,
    // counted in hardware, not sampled: one per chop of the driver at its current limit. Always
    // zero on the DRV8874 boards.
    uint32_t main_fault_edges;

    // Service track: a reading every tick while the bridge is powered.
    uint32_t svc_samples;
    uint32_t svc_sum_raw;
    uint16_t svc_peak_raw;
    uint32_t svc_fault_checks;   // nFAULT looks (one per fifth tick, while powered)
    uint32_t svc_fault_low;      // of those, how many found it asserted

    // DRV8701E boards (CS_TRACK_HW_ALT_V2): readings of the shunt amplifier's offset, taken late
    // in RailCom cutouts while the bridge brakes. Always zero on the DRV8874 boards. Already
    // folded into the offset RP2350DccDriver_main_current_ma() uses by the time the call returns.
    uint32_t main_off_samples;
    uint32_t main_off_sum_raw;

    // CS_HAS_VM_SENSE boards (alt v2): GP28's readings while SVC_nSLEEP was low, which U120 routes
    // to the supply divider (VM_SENSE) instead of the service track's current sense. Always zero on
    // the other boards. Convert with RP2350DccDriver_vm_mv().
    uint32_t vm_samples;
    uint32_t vm_sum_raw;

} rp2350_current_window_t;

// The supply voltage (VM) in millivolts from a window's VM_SENSE readings. 0 when n is 0 or the
// board has no VM_SENSE (CS_HAS_VM_SENSE, board_configs/CommandStationTrackHw.h).
extern uint32_t RP2350DccDriver_vm_mv(uint32_t sum_raw, uint32_t n);

// Copies out the statistics gathered since the previous call and starts a new window.
// Core 1, from loop1() only: it holds this core's interrupts off for a few microseconds.
extern void RP2350DccDriver_current_take_window(rp2350_current_window_t *out);

#if defined(CS_COMPILE_DIAGNOSTICS)

// Turns the main track's current readings off/on (the console's `msample`). Off also blinds the
// main track's short circuit protection. Default on. For telling what the readings cost.
extern void RP2350DccDriver_set_main_sampling(bool on);
extern bool RP2350DccDriver_main_sampling(void);

// Tick timing statistics (the console's `timing`): how long the 58 us interrupt runs, how far
// each tick's start is from the 58 us grid, what the main track reading costs, and (with
// RailCom) the RailCom capture totals. Clear starts them afresh.
extern void RP2350DccDriver_timing_print(void);
extern void RP2350DccDriver_timing_clear(void);

#endif /* CS_COMPILE_DIAGNOSTICS: the two groups above exist only in a diagnostics build (BoardSettings.h) */

// Raw ADC counts to milliamps of load current, for the main / the service track (the
// mV-per-mA of the track driver hardware selected in BoardSettings.h). Absolute, unlike
// svc_current_sense_read() above: no baseline is removed. On a DRV8701E board the main track's
// shunt-amplifier offset is taken off first (it is part of the sensor, not of the current).
// Core 1 (the offset estimate lives there).
extern uint32_t RP2350DccDriver_main_current_ma(uint16_t raw);
extern uint32_t RP2350DccDriver_svc_current_ma(uint16_t raw);

// The main track's current refinement (2026-10-30), parts per ten thousand: every main-track
// reading in mA is multiplied by it, on top of the hardware's typical scaling
// (MAIN_CS_TYPICAL_PER10K, CommandStationTrackHw.h), so that the display, `mcur`, JMRI's meter and
// the trip current are real amps on this board. It corrects this board's own spread (the DRV8701E's
// gain is 18-22 V/V, the DRV8874's IPROPI +-6 %), which a compile-time constant cannot. 10000 = none.
// The setter takes 0 (none) or RP2350DCC_MAIN_CAL_MIN..MAX and returns false otherwise. Any core:
// one aligned 16-bit word. Stored in the EEPROM's protected region (node_identity.h), loaded by
// Core 0 at boot.
#define RP2350DCC_MAIN_CAL_ONE   10000
#define RP2350DCC_MAIN_CAL_MIN   8000
#define RP2350DCC_MAIN_CAL_MAX   12000
extern bool RP2350DccDriver_set_main_current_cal(uint16_t per10k);
extern uint16_t RP2350DccDriver_main_current_cal(void);

// The time the main track has spent braked in RailCom cutouts since boot, in us (wraps; take
// differences). The rest of the time it is driven, so a supply's DC current is the load current
// times the driven share, plus what the station draws with no load. Core 1.
extern uint32_t RP2350DccDriver_main_braked_us(void);

// DRV8701E boards: the main track's shunt-amplifier offset in use (mV), how many cutout readings
// it came from (0 = none yet: the datasheet's typical value) and how many readings were dropped as
// implausible. False, with nothing written, on the DRV8874 boards. Core 1 (the console's `mcur`).
extern bool RP2350DccDriver_main_cs_offset(float *mv_out, uint32_t *readings_out, uint32_t *dropped_out);

// RailCom driver callbacks (Phase 3) — guarded together, matching the rest
// of this codebase's convention for RailCom-only code. Not just tidiness:
// RP2350DccDriver_railcom_timer_start/_stop's ISR calls
// DccConfig_railcom_oneshot_timer_isr(), whose own declaration in
// dcc_config.h is itself guarded behind DCC_COMPILE_RAILCOM -- leaving
// these unguarded broke the build the moment RailCom was turned back off
// for an A/B test (2026-08-27), since the declaration disappeared out
// from under an unconditional caller.
#if defined(DCC_COMPILE_RAILCOM)

// RailCom cutout one-shot timer — drives OpenDccCLib's cutout state
// machine (dcc_railcom_cutout.c) through its DELAY/SETTLING/CH1/GAP/CH2
// sequence. Separate from the shared 58us timer above: this one is a
// genuine one-shot with an arbitrary, per-call period (26/54/97/16/261us —
// see dcc_defines.h), not a fixed repeating tick, so it has a hardware alarm
// of its own. Its handler calls DccConfig_railcom_oneshot_timer_isr(), as
// the tick's handler (_dcc_tick_irq) calls DccConfig_58us_timer_isr().
extern void RP2350DccDriver_railcom_timer_start(uint16_t period_usec);
extern void RP2350DccDriver_railcom_timer_stop(void);

// Begin/end the RailCom cutout window on the main track H-bridge
// (MAIN_ENABLE, BoardSettings.h). Pulling EN low in PH/EN mode puts the
// DRV8874 in BRAKE — both low-side MOSFETs on, both outputs driven to GND —
// NOT high-Z (earlier comments here and in command_station_design.md said
// high-Z; corrected 2026-09-13 against DRV8874 datasheet SLVSF66A Table 3).
// Brake is the right behavior: RCN-217 §2.1 requires the cutout device to
// disconnect the rails from the supply AND short them together, which is
// what gives the decoder's RailCom current source its return path.
extern void RP2350DccDriver_railcom_begin_cutout(void);
extern void RP2350DccDriver_railcom_end_cutout(void);

// The library's two window hooks for RailCom UART reception (RAILCOM_UART/Serial2, gp27,
// BoardSettings.h), each called twice per cutout (Channel 1's window, Channel 2's). The UART is
// initialized once at 250kbaud in RP2350DccDriver_initialize(), in polling mode, and left running:
// its hardware receive FIFO is read directly (SerialUART's own read path is far too slow for the
// cutout timer). Since 2026-09-21 the FIFO is emptied once per cutout, in begin_cutout(); enable
// only timestamps; disable collects what has arrived, and after the second one the whole frame is
// checked and handed to the library (see the comment above the ring in the .cpp).
extern void RP2350DccDriver_railcom_uart_rx_enable(void);
extern void RP2350DccDriver_railcom_uart_rx_disable(void);

// Read one byte from the RailCom UART if available. Returns true and writes *byte, and in *channel
// the window it arrived in (DCC_RAILCOM_CH1 / DCC_RAILCOM_CH2), if a byte was waiting; false otherwise.
//
// The library reads all of a cutout's bytes afterwards from the main loop, from a local ring the
// second window hook fills. See the comment block above the ring in the .cpp.
extern bool RP2350DccDriver_railcom_uart_read(uint8_t *byte, dcc_railcom_channel_enum *channel);

// Cumulative bytes given to the library / bytes discarded (dropped when a cutout began). The
// console's `rcstats`.
extern void RP2350DccDriver_railcom_uart_stats(uint32_t *kept, uint32_t *discarded);

// Wired to dcc_config's on_packet_sent (in the .ino): each main track packet the scheduler hands to the
// encoder, so a cutout can be tied to the packet it followed. The POM read's reply test needs this in
// every build. Loop context.
extern void RP2350DccDriver_note_dispatched(const uint8_t *data, uint8_t count);

// The packet the most recently completed cutout followed: copies its bytes to out[6] and returns how
// many are valid (0 if it was an idle packet or nothing is known). Unlike the library's address tag for
// a cutout's datagrams (which is the address of the NEXT packet the scheduler dispatched, and stale
// after an idle), this is exact. Loop context, while that cutout's datagrams are being handled.
extern uint8_t RP2350DccDriver_railcom_last_cutout_packet(uint8_t *out);

// int_v2's RC_DIR (RAILCOM_DIR_PIN, BoardSettings.h; 2026-11-13): which way a reply's current ran
// through R4 in a RailCom window. The detector's RC_DIR output is low while it runs from KIN to KOUT,
// never for current the other way, so the window's falling edges on it tell the two apart (see the
// comment above _dir_open() in the .cpp). Which of the two a loco facing a given way gives depends
// on how the track is wired to KIN/KOUT: callbacks_presence.cpp maps them to West and East.
typedef enum {

    RC_DIR_NOT_READ = 0,    // no RC_DIR on this board, not counting yet, or the window held no byte
    RC_DIR_KIN_TO_KOUT,     // at least one falling edge per byte: current from KIN to KOUT
    RC_DIR_KOUT_TO_KIN,     // bytes, and RC_DIR never fell: current from KOUT to KIN
    RC_DIR_MIXED            // some edges, fewer than bytes: two decoders facing opposite ways, or a stray edge

} rc_dir_enum;

// Core 0, setup(), right after the Blue+Gold check (gp15 is the Gold button until then): starts the
// PWM slice that counts RC_DIR's falling edges. Does nothing on a board without RAILCOM_DIR_PIN.
extern void RP2350DccDriver_railcom_dir_initialize(void);

// The reading for one window of the most recently completed cutout. Loop context, while that cutout's
// datagrams are being handled, as RP2350DccDriver_railcom_last_cutout_packet(). RC_DIR_NOT_READ on a
// board without RAILCOM_DIR_PIN.
extern rc_dir_enum RP2350DccDriver_railcom_last_cutout_dir(dcc_railcom_channel_enum channel);

// The console's `rcstats` shows this: the frame counts (given to the library / rejected / nothing
// heard), the UART's error entries, and a warning if RAILCOM_UART_HW is not the UART RAILCOM_UART
// configured. A diagnostics build adds the cutout totals, the read lag and the timer step lateness.
extern void RP2350DccDriver_railcom_print_diag(void);

#if defined(CS_COMPILE_DIAGNOSTICS)

// Diagnostics (2026-09-21): the console's `rcraw arm` records the last 40 RailCom cutouts as they
// happen -- when each step of the timer chain really ran, what each UART drain moved, the raw
// bytes. A POM read/write that finishes freezes the recording (callbacks_dcc_cv), or `rcraw`
// does, and `rcraw` prints what is held. cutouts_completed numbers the cutouts, to match a trace
// to a log.
extern void RP2350DccDriver_railcom_trace_arm(void);
extern void RP2350DccDriver_railcom_trace_freeze(void);
extern void RP2350DccDriver_railcom_trace_print(void);

// One line about the most recently completed cutout (raw bytes, decode, timer lateness, the packet it followed),
// for `pomtrace` to show next to each POM datagram. Loop context, while that cutout is being processed.
extern void RP2350DccDriver_railcom_print_last_cutout(void);
extern uint32_t RP2350DccDriver_railcom_cutouts_completed(void);

#endif /* CS_COMPILE_DIAGNOSTICS */

#endif /* DCC_COMPILE_RAILCOM */

#ifdef __cplusplus
}
#endif

#endif /* __RP2350_DCC_DRIVER__ */
