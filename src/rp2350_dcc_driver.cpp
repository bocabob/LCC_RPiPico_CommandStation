// rp2350_dcc_driver.cpp
//
// Reference: OpenDccCLib's own TI MSPM0G3507 driver
// (applications/ti_theia/mspm03507_launchpad/command_station/application_drivers/
// ti_driverlib_dcc_driver.c) — this file mirrors its contract, substituting
// RP2350/Pico SDK equivalents for the TI DriverLib calls. See that file's
// comments for the contract each function must fulfill; not repeated here.

// dcc/dcc_config.h (transitively, via dcc_types.h) is what actually defines
// DCC_COMPILE_RAILCOM from dcc_user_config.h -- it has to come before
// rp2350_dcc_driver.h below, whose extern "C" RailCom declarations are
// themselves guarded by that same macro. Getting this backwards doesn't
// error at compile time: the guarded function *definitions* further down
// this file still compile fine (dcc_config.h has been seen by the time the
// preprocessor reaches them), just without a preceding extern "C"
// declaration to anchor their linkage -- so they silently get ordinary
// C++ (name-mangled) linkage instead of C linkage, while every other
// translation unit that includes rp2350_dcc_driver.h after having already
// defined DCC_COMPILE_RAILCOM (the .ino does, via its own first include)
// sees the extern "C" declaration and expects a plain C symbol name.
// Two translation units disagreeing about a symbol's linkage is exactly
// what produced the "undefined reference" linker error this fixes
// (2026-08-27) -- reordering these two includes is the actual fix; a full
// clean rebuild alone does not touch it, since this isn't a caching issue.
#include "dcc/dcc_config.h"
#include "console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#include "rp2350_dcc_driver.h"
#include "../BoardSettings.h"

#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "hardware/adc.h"
#include "hardware/uart.h"
#include "hardware/timer.h"
#include "hardware/irq.h"
#include "hardware/pwm.h"
#include "pico/time.h"
#include "dcc/dcc_railcom_utilities.h"   // DccRailcomUtilities_decode_byte(): the `rcraw` printout

// Arduino-Pico core, needed for RAILCOM_UART (Serial2) — the rest of this
// file uses only the raw Pico SDK, but the RailCom UART is only exposed
// through Arduino-Pico's SerialUART wrapper (BoardSettings.h's
// RAILCOM_UART macro expands to Serial2).
#include <Arduino.h>

// --------------------------------------------
//  Nestable, cross-core-safe critical section (Phase 4 — see header comment)
// --------------------------------------------
// One hardware spinlock, claimed once in RP2350DccDriver_initialize(), gives
// mutual exclusion between cores. Each core also disables its own IRQs while
// holding it (a spinlock alone doesn't stop this core's own ISR from
// preempting mid-section) and tracks its own nesting depth/saved IRQ state,
// indexed by get_core_num() — so Core 0 and Core 1 each nest independently,
// and only the outermost lock()/unlock() call on a given core actually
// takes/releases the spinlock.
static spin_lock_t *_shared_spin_lock = NULL;
static volatile uint8_t  _lock_depth[NUM_CORES]      = {0};
static volatile uint32_t _saved_irq_state[NUM_CORES] = {0};

void RP2350DccDriver_lock_shared_resources(void) {

    uint core = get_core_num();
    if (_lock_depth[core] == 0) {
        _saved_irq_state[core] = spin_lock_blocking(_shared_spin_lock);
    }
    _lock_depth[core]++;
}

void RP2350DccDriver_unlock_shared_resources(void) {

    uint core = get_core_num();
    _lock_depth[core]--;
    if (_lock_depth[core] == 0) {
        spin_unlock(_shared_spin_lock, _saved_irq_state[core]);
    }
}

// --------------------------------------------
//  Timestamp
// --------------------------------------------
uint32_t RP2350DccDriver_get_timestamp_usec(void) {

    return time_us_32();
}

// --------------------------------------------
//  Two hardware alarms, one for the 58us tick and one for the RailCom cutout's one-shot steps,
//  each with its own interrupt handler in RAM (2026-09-26).
// --------------------------------------------
// Until 2026-09-26 both ran on an SDK alarm pool created from Core 1. The pool's interrupt
// handler is precompiled in the core's libpico.a and runs from flash, and so did everything it
// called. Flash is read through the XIP cache that both cores share, and the status display's
// flash traffic on Core 0 made the tick run long and the cutout start late (work_plan.md,
// Phase 10). Now the whole path runs from RAM:
//   - the two handlers below and every driver function they reach are __not_in_flash_func();
//   - the library functions they call are placed in RAM through DCC_ISR_FUNC (dcc_user_config.h,
//     OpenDccCLib's hook, upstream since our #17);
//   - the handlers program the timer's registers directly, because the SDK's hardware_alarm_*
//     functions are in flash as well.
// irq_set_exclusive_handler() writes the handler into the RAM vector table, so taking the
// interrupt fetches nothing from flash either.
//
// The raw-alarm attempt of Phase 1 failed because it never set the alarm's bit in the timer's own
// interrupt enable (timer_hw->inte), only at the NVIC; _dcc_alarms_ensure_created() does both.
// It runs from RP2350DccDriver_shared_timer_start(), which runs from Core 1's setup1(), so both
// interrupts are enabled on Core 1: the same core the alarm pool's interrupt was bound to.
//
// Both handlers keep the default priority, as the one pool interrupt had, so neither preempts
// the other; when both are due at once, the lower-numbered alarm (the tick, claimed first) runs
// first.
//
// An RP2350 alarm fires when the timer's low 32 bits EQUAL its target, so a target that has
// already passed when it is written would not fire until the counter wraps (71 minutes).
// _alarm_arm() forces the interrupt in that case, as the SDK's alarm pool does.
static bool     _dcc_alarms_ready = false;
static uint     _tick_alarm = 0;
static uint32_t _tick_mask = 0;
static uint32_t _tick_target = 0;         // when the tick that is armed now is due (time_us_32() domain)

#if defined(DCC_COMPILE_RAILCOM)
static uint     _rc_alarm = 0;
static uint32_t _rc_mask = 0;
#endif

// Arms `alarm` for `target`. If the target is already past (the previous step ran late), the alarm
// is still armed because it never matched: disarm it and force its interrupt instead.
static __force_inline void _alarm_arm(uint alarm, uint32_t mask, uint32_t target) {

    timer_hw->alarm[alarm] = target;      // writing the target arms the alarm

    if ((int32_t)(target - timer_hw->timerawl) <= 0 && (timer_hw->armed & mask)) {
        timer_hw->armed = mask;           // write 1 to disarm
        hw_set_bits(&timer_hw->intf, mask);
    }
}

// Disarms `alarm` and drops an interrupt of its that has not run yet.
static __force_inline void _alarm_disarm(uint32_t mask) {

    timer_hw->armed = mask;
    hw_clear_bits(&timer_hw->intf, mask);
    timer_hw->intr = mask;                // write 1 to clear
}

// At the top of a handler: false if this alarm's interrupt is not actually asserted (a stale NVIC
// pending bit after _alarm_disarm()), otherwise acknowledges it.
static __force_inline bool _alarm_take(uint32_t mask) {

    if (!(timer_hw->ints & mask)) {
        return false;
    }

    hw_clear_bits(&timer_hw->intf, mask);
    timer_hw->intr = mask;

    return true;
}

static void _dcc_tick_irq(void);
#if defined(DCC_COMPILE_RAILCOM)
static void _railcom_alarm_irq(void);
#endif

#if defined(CS_COMPILE_DIAGNOSTICS)
extern "C" void _dcc_tick_diag_stub(void);      // the late-tick recorder's way in, below
#define _DCC_TICK_HANDLER _dcc_tick_diag_stub
#else
#define _DCC_TICK_HANDLER _dcc_tick_irq
#endif

// Claims the alarms and installs the handlers, once, on the core that calls it (Core 1).
static void _dcc_alarms_ensure_created(void) {

    if (_dcc_alarms_ready) {
        return;
    }

    _tick_alarm = (uint)hardware_alarm_claim_unused(true);
    _tick_mask = 1u << _tick_alarm;
    irq_set_exclusive_handler(hardware_alarm_get_irq_num(_tick_alarm), _DCC_TICK_HANDLER);
    irq_set_enabled(hardware_alarm_get_irq_num(_tick_alarm), true);

#if defined(DCC_COMPILE_RAILCOM)
    _rc_alarm = (uint)hardware_alarm_claim_unused(true);
    _rc_mask = 1u << _rc_alarm;
    irq_set_exclusive_handler(hardware_alarm_get_irq_num(_rc_alarm), _railcom_alarm_irq);
    irq_set_enabled(hardware_alarm_get_irq_num(_rc_alarm), true);
    hw_set_bits(&timer_hw->inte, _rc_mask);   // stays enabled: the alarm is only armed during a cutout
#endif

    _dcc_alarms_ready = true;
}

// --------------------------------------------
//  Shared 58us fixed-period timer -> DccConfig_58us_timer_isr()
// --------------------------------------------
static bool _dcc_timer_active = false;
static uint16_t _dcc_period_usec = 58;

// How long before a tick is due its alarm fires (2026-11-01, alt_v2_bringup.md B9). An interrupt waits
// out whatever Core 1 is fetching from flash, 2-4 us at times, and the two halves of a '1' bit may differ
// by only 3 us (S-9.1's t1d), which an edge 2 us late in mid-bit already breaks. So the tick starts early
// and waits, in RAM, for the microsecond it is due: a delay up to this long no longer reaches the edge.
// It costs Core 1 this long out of every tick. A cutout's steps come 26, 80, 177, 193 and 454 us after the
// tick that arms it, so none of them falls in a wait.
#define DCC_TICK_EARLY_US 4

#if defined(CS_COMPILE_DIAGNOSTICS)

// --- Tick timing statistics (diagnostics, the console's `timing`) ------------------------
// Added 2026-09-21 while chasing bad ops-mode CV reads. Two things are measured for every
// tick: how long DccConfig_58us_timer_isr() ran, and how far the tick's START was from where
// the 58 us grid says it should be (that is the jitter on the DCC edges: NMRA allows a '1'
// half-bit 55-61 us). A long tick also delays the RailCom cutout's timer steps, which share
// this interrupt. All ISR-written; read by RP2350DccDriver_timing_print() with interrupts off.
static volatile uint32_t _t_ticks = 0;
static volatile uint32_t _t_dur_hist[6] = {0};     // run time: <10, <20, <30, <40, <58, >=58 us
static volatile uint32_t _t_dur_max = 0;
static volatile uint32_t _t_jit_hist[5] = {0};     // |start-to-start - period|: <=1, <=3, <=6, <=12, >12 us
static volatile int32_t  _t_jit_min = 0;
static volatile int32_t  _t_jit_max = 0;
static uint32_t _t_prev_entry = 0;

static __force_inline void _timing_note(uint32_t entry_us, uint32_t dur_us) {

    _t_ticks++;
    _t_dur_hist[dur_us < 10 ? 0 : dur_us < 20 ? 1 : dur_us < 30 ? 2 : dur_us < 40 ? 3 : dur_us < 58 ? 4 : 5]++;

    if (dur_us > _t_dur_max) {
        _t_dur_max = dur_us;
    }

    if (_t_prev_entry != 0) {

        int32_t dev = (int32_t)(entry_us - _t_prev_entry) - (int32_t)_dcc_period_usec;

        if (dev > -1000 && dev < 1000) {   // not the first tick after a (re)start

            int32_t a = dev < 0 ? -dev : dev;
            _t_jit_hist[a <= 1 ? 0 : a <= 3 ? 1 : a <= 6 ? 2 : a <= 12 ? 3 : 4]++;

            if (dev > _t_jit_max) {
                _t_jit_max = dev;
            }
            if (dev < _t_jit_min) {
                _t_jit_min = dev;
            }
        }
    }

    _t_prev_entry = entry_us;
}

#endif /* CS_COMPILE_DIAGNOSTICS */

static void __not_in_flash_func(_dcc_tick_irq)(void) {

    if (!_alarm_take(_tick_mask)) {
        return;
    }

    uint32_t due = _tick_target;

    // The next tick is due one period after this one was DUE, not after it ran, so the period
    // stays exact however long the tick takes (as the alarm pool's negative-delay repeating
    // timer did). Armed before the tick's work, so a tick that runs past the next deadline
    // leaves that interrupt pending instead of losing it.
    _tick_target += _dcc_period_usec;
    _alarm_arm(_tick_alarm, _tick_mask, _tick_target - DCC_TICK_EARLY_US);

    while ((int32_t)(timer_hw->timerawl - due) < 0) {
        tight_loop_contents();
    }

#if defined(CS_COMPILE_DIAGNOSTICS)
    uint32_t t0 = time_us_32();
    DccConfig_58us_timer_isr();
    _timing_note(t0, time_us_32() - t0);
#else
    DccConfig_58us_timer_isr();
#endif
}

#if defined(CS_COMPILE_DIAGNOSTICS)

// Late-tick recorder (2026-11-01, the late DCC edges, alt_v2_bringup.md B9). A tick that starts 1 us
// or more after it was due, past what DCC_TICK_EARLY_US covers, keeps how late it was and what Core 1
// was interrupted at: the exception frame's PC and LR. When interrupts were held off, that PC is just
// after they came back on. The stub passes the frame's address, since the C function's own prologue
// moves SP. `timing` prints them.
#define T_LATE_KEEP 32

typedef struct {
    uint32_t late_us;
    uint32_t pc;
    uint32_t lr;
} t_late_t;

static volatile uint32_t _t_late_count = 0;
static t_late_t _t_late[T_LATE_KEEP];

extern "C" void __not_in_flash_func(_dcc_tick_diag_c)(const uint32_t *frame) {

    int32_t late = (int32_t)(time_us_32() - _tick_target);

    if (late >= 1 && late < 1000) {
        t_late_t *entry = &_t_late[_t_late_count % T_LATE_KEEP];
        entry->late_us = (uint32_t)late;
        entry->lr = frame[5];
        entry->pc = frame[6];
        _t_late_count = _t_late_count + 1;
    }

    _dcc_tick_irq();
}

__asm__(
    ".pushsection .time_critical._dcc_tick_diag_stub, \"ax\", %progbits\n"
    ".align 2\n"
    ".thumb\n"
    ".global _dcc_tick_diag_stub\n"
    ".type _dcc_tick_diag_stub, %function\n"
    ".thumb_func\n"
    "_dcc_tick_diag_stub:\n"
    "    tst lr, #4\n"
    "    ite eq\n"
    "    mrseq r0, msp\n"
    "    mrsne r0, psp\n"
    "    b.w _dcc_tick_diag_c\n"
    ".size _dcc_tick_diag_stub, . - _dcc_tick_diag_stub\n"
    ".popsection\n"
);

#endif /* CS_COMPILE_DIAGNOSTICS */

void RP2350DccDriver_shared_timer_start(uint16_t period_usec) {

    RP2350DccDriver_shared_timer_stop();

    _dcc_alarms_ensure_created();

    _dcc_period_usec = period_usec;
    _tick_target = time_us_32() + period_usec;

    hw_set_bits(&timer_hw->inte, _tick_mask);
    _alarm_arm(_tick_alarm, _tick_mask, _tick_target - DCC_TICK_EARLY_US);

    _dcc_timer_active = true;
}

void RP2350DccDriver_shared_timer_stop(void) {

    if (_dcc_timer_active) {
        hw_clear_bits(&timer_hw->inte, _tick_mask);
        _alarm_disarm(_tick_mask);
        _dcc_timer_active = false;
    }
}

// --------------------------------------------
//  RailCom driver callbacks (Phase 3) — guarded together; see the header
//  comment on why this guard matters here (not just tidiness).
// --------------------------------------------
#if defined(DCC_COMPILE_RAILCOM)

// RailCom cutout one-shot timer -> DccConfig_railcom_oneshot_timer_isr()
// Genuine one-shot with an arbitrary period each call (the cutout state
// machine's DELAY/SETTLING/CH1/GAP/CH2 durations differ), on its own hardware
// alarm (_rc_alarm, above), whose interrupt runs on Core 1 like the tick's.
// This cutout timing is at least as sensitive to landing on Core 1 as the
// main tick: it's what the RCN-217 Table 1 windows (Channel 1/Gap/Channel 2)
// are measured from, and Phase 3's cutout-arming workaround already lives a
// few dozen microseconds from the edge (see work_plan.md/ISSUE_cutout_arming.md).
// The bytes of a main track packet, as the scheduler handed it to the encoder.
typedef struct {

    uint8_t b[6];
    uint8_t n;

} rc_pkt_t;

// The scheduler tells us (through dcc_config's on_packet_sent, wired in the .ino) each main track packet it
// hands to the encoder. The bit encoder releases a finished packet to the scheduler one tick BEFORE it arms
// the cutout (on the tick of the end bit's last edge), so by the arming the scheduler may already have
// dispatched the next one. A dispatch that recent is the next packet, and the cutout follows the one before
// it (2026-11-02: this used to assume the arming always came first. A slow loop1() made that nearly true;
// with USB input off Core 1 the scheduler nearly always wins, and a reply to a POM read's second
// transmission, which is when decoders answer, was thrown away as following an idle.)
// The scheduler loads idle packets without telling us, so "no dispatch since the last cutout was armed"
// means the packet that just ended was an idle.
// Every build needs this: the POM read's reply test (callbacks_dcc_cv.cpp) asks which packet a cutout followed.
#define RC_NEXT_DISPATCH_US 1000            // well over the one tick the race lasts, well under any packet's length
static rc_pkt_t _disp_latest;
static rc_pkt_t _disp_prev;
static volatile uint32_t _disp_us = 0;
static rc_pkt_t _rc_arm_pkt;
static volatile uint32_t _disp_seq = 0;
static uint32_t _rc_last_arm_seq = 0;
static bool _rc_arm_idle = false;
static rc_pkt_t _rc_cutout_pkt;                 // the packet the cutout in progress follows (taken from the arming when the cutout begins)
static bool _rc_cutout_idle = false;
static rc_pkt_t _rc_done_pkt;                   // the packet the most recently COMPLETED cutout followed
static bool _rc_done_idle = false;
static volatile bool _rc_in_oneshot = false;    // inside the one-shot callback: timer_start() is a chain step, not the arming

// What became of a cutout's bytes (see _rc_publish_frame()).
#define RC_VERDICT_GIVEN     0   // handed to the library
#define RC_VERDICT_EMPTY     2   // nothing was heard

#if defined(CS_COMPILE_DIAGNOSTICS)

// ---- RailCom capture diagnostics (2026-09-21), built only with CS_COMPILE_DIAGNOSTICS -------------------
// Added while chasing bad ops-mode CV reads (see work_plan.md, Phase 5). Everything here only OBSERVES: how
// late each step of the cutout's timer chain ran against when it was due (since 2026-09-25 each step is due at the
// previous step's deadline plus its duration, so these are not cumulative), what each UART drain collected, and the
// raw bytes of each cutout with what became of them. `rcraw arm` records the last 40 cutouts and `rcraw`
// prints them; `rcstats` and `timing` print the totals. The RailCom code reaches all of it through the _rcd_*
// hooks below, which are empty in a normal build.
#define RC_TRACE_MAX  40
#define RC_REC_BYTES  10        // raw bytes kept per cutout record (a decoder sends 2 + 6)

typedef struct {

    uint32_t seq;
    uint32_t t_done_us;                      // time_us_32() when the cutout completed
    uint16_t t_en1, t_dis1, t_en2, t_dis2;   // us after the bridge went to brake; 0xFFFF = did not happen
    int16_t  lat[5];                         // how late each timer step ran: DELAY, SETTLING, CH1, GAP, CH2
    uint8_t  n_disc1;                        // bytes dropped when the cutout began (what the receiver collected while the track was driven)
    uint8_t  n_dis1, n_dis2;                 // bytes the receiver held when Channel 1's / Channel 2's window closed
    uint8_t  count;                          // bytes of this cutout kept below (RC_REC_BYTES at most)
    uint8_t  n_ch1;                          // how many of them arrived in Channel 1's window (the rest in Channel 2's)
    uint8_t  verdict;                        // RC_VERDICT_*
    uint8_t  bytes[RC_REC_BYTES];
    rc_pkt_t pkt;                            // the packet this cutout followed (the one that had just ended)
    bool     pkt_idle;                       // ... which was an idle packet (the scheduler does not report those)

} rc_record_t;

static rc_record_t _rc_cur;                              // the cutout in progress (ISR only)
static rc_record_t _rc_trace[RC_TRACE_MAX];
static rc_record_t _rc_last;                             // the most recently completed cutout, whole (ISR writes, loop reads with interrupts off)

static volatile bool     _rc_armed = false;              // recording the last RC_TRACE_MAX cutouts
static volatile bool     _rc_frozen = false;             // stopped: `rcraw` prints what is held
static volatile uint32_t _rc_widx = 0;                   // records written since armed (a ring)
static uint32_t _rc_t0 = 0;                              // when begin_cutout ran
static uint32_t _rc_target = 0;                          // when the timer step that is armed now is due
static uint8_t  _rc_step = 0;                            // which step the next callback is: 0 = DELAY ... 4 = CH2
static int32_t  _rc_late = 0;                            // how late the step that is running started
static uint32_t _rc_seq = 0;
static volatile uint32_t _rc_cutouts = 0;                // cutouts completed
static volatile uint32_t _rc_unread = 0;                 // completed cutouts the library had not read when the next one completed
static volatile bool     _rc_waiting_read = false;
static volatile uint32_t _rc_done_us = 0;
static volatile uint32_t _rc_lag_max = 0;                // cutout complete -> the library's first read of it
static volatile uint32_t _rc_lag_over_3ms = 0;
static volatile uint32_t _rc_lag_over_6ms = 0;
static volatile uint32_t _rc_flushed_bytes = 0;          // unread bytes thrown away when the next cutout began
static volatile int32_t  _rc_lat_max[5] = {0, 0, 0, 0, 0};
static volatile uint32_t _rc_lat_over_10[5] = {0, 0, 0, 0, 0};

// Microseconds since begin_cutout(), saturated to what a record holds.
static __force_inline uint16_t _rcd_since_begin(void) {

    uint32_t dt = time_us_32() - _rc_t0;

    return (uint16_t)(dt > 0xFFFE ? 0xFFFE : dt);
}

// A step of the one-shot chain is armed: when it is due (its absolute deadline, time_us_32() domain).
// Called for the arming and for every chain step.
static __force_inline void _rcd_arm(uint32_t deadline_us) {

    _rc_target = deadline_us;
}

static __force_inline void _rcd_stop(void) {

    _rc_step = 0;
}

static __force_inline int16_t _rcd_clamp16(int32_t v) {

    return (int16_t)(v > 30000 ? 30000 : (v < -30000 ? -30000 : v));
}

// The one-shot callback, before and after the library's step runs. Steps 1-4 record their lateness BEFORE the
// library's step runs: step 4 completes the cutout (the second drain snapshots the record). Step 0 records
// AFTER, because it is the one that calls begin_cutout(), which starts this cutout's record.
static void __not_in_flash_func(_rcd_step_before)(void) {

    _rc_late = (int32_t)(time_us_32() - _rc_target);

    if (_rc_step > 0 && _rc_step < 5) {
        _rc_cur.lat[_rc_step] = _rcd_clamp16(_rc_late);
    }
}

static void __not_in_flash_func(_rcd_step_after)(void) {

    uint8_t step = _rc_step;

    if (step == 0) {
        _rc_cur.lat[0] = _rcd_clamp16(_rc_late);
    }

    if (step < 5) {

        if (_rc_late > _rc_lat_max[step]) {
            _rc_lat_max[step] = _rc_late;
        }
        if (_rc_late > 10) {
            _rc_lat_over_10[step]++;
        }
    }

    _rc_step = (step >= 4) ? 0 : (uint8_t)(step + 1);
}

// The bridge is about to be braked: start this cutout's record. Called last before the brake, so the time it
// stamps is the brake's.
static void __not_in_flash_func(_rcd_begin)(void) {

    // Zeroed word by word: memset() is in flash. volatile, or the compiler turns the loop back into a
    // memset() call.
    volatile uint32_t *w = (volatile uint32_t *)&_rc_cur;

    for (uint32_t i = 0; i < sizeof(_rc_cur) / 4; i++) {
        w[i] = 0;
    }

    _rc_cur.seq = ++_rc_seq;
    _rc_cur.pkt = _rc_cutout_pkt;
    _rc_cur.pkt_idle = _rc_cutout_idle;
    _rc_cur.t_en1 = _rc_cur.t_dis1 = _rc_cur.t_en2 = _rc_cur.t_dis2 = 0xFFFF;
    _rc_t0 = time_us_32();
}

static __force_inline void _rcd_dropped(uint8_t n) {

    _rc_cur.n_disc1 = n;
}

// A channel's window opens (call 1 = Channel 1's, 2 = Channel 2's).
static __force_inline void _rcd_window_open(uint8_t call) {

    if (call == 1) {
        _rc_cur.t_en1 = _rcd_since_begin();
    } else if (call == 2) {
        _rc_cur.t_en2 = _rcd_since_begin();
    }
}

// A channel's window closes and its bytes have been collected: `moved` of them.
static __force_inline void _rcd_window_close(uint8_t call, uint8_t moved) {

    if (call <= 1) {

        _rc_cur.t_dis1 = _rcd_since_begin();
        _rc_cur.n_dis1 = moved;

    } else {

        _rc_cur.t_dis2 = _rcd_since_begin();
        _rc_cur.n_dis2 = moved;
    }
}

// The whole frame is in hand: the raw bytes and what became of them.
static void __not_in_flash_func(_rcd_frame)(const uint8_t *bytes, uint8_t n, uint8_t n_ch1, uint8_t verdict) {

    uint8_t keep = n < RC_REC_BYTES ? n : RC_REC_BYTES;

    _rc_cur.n_ch1 = n_ch1;

    for (uint8_t i = 0; i < keep; i++) {
        _rc_cur.bytes[i] = bytes[i];
    }

    _rc_cur.count = keep;
    _rc_cur.verdict = verdict;
}

// The cutout is complete.
static void __not_in_flash_func(_rcd_complete)(void) {

    _rc_cutouts++;

    if (_rc_waiting_read) {
        _rc_unread++;              // the library never read the previous cutout
    }

    _rc_waiting_read = true;
    _rc_done_us = time_us_32();

    // Kept whole for the last cutout, so a POM datagram can be shown with the raw bytes it was decoded from
    // (`pomtrace`).
    _rc_last = _rc_cur;
    _rc_last.t_done_us = _rc_done_us;

    if (_rc_armed && !_rc_frozen) {

        _rc_trace[_rc_widx % RC_TRACE_MAX] = _rc_last;
        _rc_widx++;
    }
}

static __force_inline void _rcd_flushed(void) {

    _rc_flushed_bytes++;
}

// The library asks for a byte: the first ask since a cutout completed says how long it sat there. More than a
// cutout interval (~6 ms) and the next cutout's start throws it away unread.
static void _rcd_first_read(void) {

    if (!_rc_waiting_read) {
        return;
    }

    uint32_t lag = time_us_32() - _rc_done_us;

    _rc_waiting_read = false;

    if (lag > _rc_lag_max) {
        _rc_lag_max = lag;
    }
    if (lag > 3000) {
        _rc_lag_over_3ms++;
    }
    if (lag > 6000) {
        _rc_lag_over_6ms++;
    }
}

#else /* a normal build: the hooks do nothing */

static __force_inline void _rcd_arm(uint32_t deadline_us) { (void)deadline_us; }
static __force_inline void _rcd_stop(void) {}
static __force_inline void _rcd_step_before(void) {}
static __force_inline void _rcd_step_after(void) {}
static __force_inline void _rcd_begin(void) {}
static __force_inline void _rcd_dropped(uint8_t n) { (void)n; }
static __force_inline void _rcd_window_open(uint8_t call) { (void)call; }
static __force_inline void _rcd_window_close(uint8_t call, uint8_t moved) { (void)call; (void)moved; }
static __force_inline void _rcd_frame(const uint8_t *bytes, uint8_t n, uint8_t n_ch1, uint8_t verdict) { (void)bytes; (void)n; (void)n_ch1; (void)verdict; }
static __force_inline void _rcd_complete(void) {}
static __force_inline void _rcd_flushed(void) {}
static __force_inline void _rcd_first_read(void) {}

#endif /* CS_COMPILE_DIAGNOSTICS */

// The deadline of the step armed last (time_us_32() domain). The library arms each step of the cutout (DELAY,
// SETTLING, CH1, GAP, CH2) from the previous step's callback with that step's duration. Counted from "now",
// every callback's lateness was inherited by all the steps after it, and Channel 1's window closed 40-80 us
// late -- late enough to catch Channel 2's first byte (bench, 2026-09-25). So a chain step is due at the
// previous step's DEADLINE plus its duration: each window edge is then only as late as its own callback. The
// first step (the arming, at the packet's end bit) still counts from now.
static uint32_t _rc_deadline = 0;

static void __not_in_flash_func(_railcom_alarm_irq)(void) {

    if (!_alarm_take(_rc_mask)) {
        return;
    }

    _rcd_step_before();

    _rc_in_oneshot = true;
    DccConfig_railcom_oneshot_timer_isr();
    _rc_in_oneshot = false;

    _rcd_step_after();
}

void __not_in_flash_func(RP2350DccDriver_railcom_timer_start)(uint16_t period_usec) {

    if (!_dcc_alarms_ready) {
        return;   // cannot happen: the tick that arms a cutout runs only once the alarms exist
    }

    // A new arming drops anything left of a previous one; inside the one-shot handler the step that is
    // running has already been acknowledged, so this only disarms.
    _alarm_disarm(_rc_mask);

    if (!_rc_in_oneshot) {
        // Called from the tick interrupt at the packet's end bit: the arming of a cutout.
        bool next_dispatched = (time_us_32() - _disp_us) < RC_NEXT_DISPATCH_US;
        uint32_t seq = next_dispatched ? _disp_seq - 1u : _disp_seq;

        _rc_arm_pkt = next_dispatched ? _disp_prev : _disp_latest;
        _rc_arm_idle = (seq == _rc_last_arm_seq);
        _rc_last_arm_seq = seq;
    }

    if (_rc_in_oneshot) {
        _rc_deadline += period_usec;                  // a chain step: from the previous deadline
    } else {
        _rc_deadline = time_us_32() + period_usec;    // the arming: from now
    }

    _rcd_arm(_rc_deadline);

    // A deadline already past (a step that ran late) fires at once, as the alarm pool's fire_if_past did.
    _alarm_arm(_rc_alarm, _rc_mask, _rc_deadline);
}

void __not_in_flash_func(RP2350DccDriver_railcom_timer_stop)(void) {

    if (_dcc_alarms_ready) {
        _alarm_disarm(_rc_mask);
    }

    _rcd_stop();
}

// Defined further down, next to the ring buffer it operates on -- forward
// declared here so begin_cutout (which fires exactly once per cutout, at
// the DELAY->SETTLING transition below, before either channel's window
// opens) can flush anything the main loop left undrained from a previous
// cutout. Deliberately NOT called from rx_enable(): that fires TWICE per
// cutout (SETTLING->CH1 and GAP->CH2, see dcc_railcom_cutout.c's state
// machine) and flushing there destroyed Channel 1's own just-captured
// bytes the moment Channel 2's window opened a few hundred microseconds
// later in the SAME cutout -- confirmed on real hardware as a total loss
// of RailCom output, 2026-09-17, reverted same day.
static void _railcom_ring_flush_stale(void);

// Counts calls to rx_enable() within the current cutout: 1 = SETTLING->CH1,
// 2 = GAP->CH2. Since 2026-09-21 rx_enable() only timestamps: nothing is
// discarded at either window edge (see the RailCom UART reception comment
// below). Reset once per cutout in begin_cutout(), alongside the ring flush
// above.
static volatile uint8_t _railcom_rx_enable_calls = 0;

// Defined with the RailCom UART reception code below: empties the UART's
// receive FIFO and starts an empty frame. Called from begin_cutout().
static void _rc_frame_begin(void);

#if MAIN_CS_SHUNT_AMP
// DRV8701E boards (CS_TRACK_HW_ALT_V2): when the cutout in progress braked the main track
// (time_us_32(), never 0; 0 outside a cutout), and whether this cutout's reading of the shunt
// amplifier's offset has been taken. The current monitor takes it late in the brake
// (_main_offset_sample(), with the current monitor below).
static volatile uint32_t _cut_brake_us = 0;
static volatile bool _cut_offset_taken = false;
#endif

// Every board (2026-10-30): the cutouts' braked time, summed, for the driven share `mcur` shows.
static volatile uint32_t _brake_from_us = 0;
static volatile uint32_t _braked_us_total = 0;

// ---- RC_DIR (int_v2, 2026-11-13): which way each window's reply current ran through R4 ------------
//
// int_v2's detector has a second output, RC_DIR (RAILCOM_DIR_PIN, gp15): low while a reply's current
// runs from KIN to KOUT through R4, never low for current the other way (RC_DATA, behind RX, is low
// for either). Unlike RX it is not gated by MAIN_ENABLE, so it follows the track current all the
// while the track is driven, and only its edges inside the windows mean anything. A PWM slice counts
// its falling edges in hardware (as slice 2 counts nFAULT's chopping), from Channel 1's opening, and
// each drain takes the count since the one before: the edges behind exactly the bytes that drain
// collected, since the receiver also runs between the windows. Every byte starts with a falling
// edge (its start bit), so for a window with bytes:
//   - at least one edge per byte: current from KIN to KOUT;
//   - no edge: current from KOUT to KIN;
//   - some edges, fewer than bytes: mixed (two decoders facing opposite ways in Channel 1, a byte split
//     across a drain, or a stray edge), which reports as unknown.
// The slice starts on Core 0 after the Blue+Gold check, while Core 1's cutouts may already run: a
// cutout whose Channel 1 opened before that is not read.
#if defined(RAILCOM_DIR_PIN)

static_assert((RAILCOM_DIR_PIN & 1) == 1, "RAILCOM_DIR_PIN must be odd: a PWM slice counts edges on its B input only");

static uint _dir_slice = 0;
static volatile bool _dir_ready = false;        // Core 0 has started the slice
static bool _dir_valid = false;                 // this cutout's count started with the slice running
static uint16_t _dir_mark = 0;                  // the counter at Channel 1's opening, then at each drain
static uint8_t _dir_edges[2];                   // this cutout: RC_DIR's falling edges behind each drain's bytes...
static uint8_t _dir_bytes[2];                   // ...and how many bytes that drain collected
static volatile uint8_t _dir_done[2];           // the most recently completed cutout's readings (rc_dir_enum)
static volatile uint8_t _dir_done_edges[2];
static volatile uint8_t _dir_done_bytes[2];
static volatile uint32_t _dir_tally[2][4];      // readings per window since boot, by rc_dir_enum (`rcstats`)

#endif

// A cutout begins: nothing is counted for it until Channel 1 opens.
static inline void __not_in_flash_func(_dir_cutout_begins)(void) {
#if defined(RAILCOM_DIR_PIN)
    _dir_valid = false;
#endif
}

// Channel 1 opens, right after the receiver was emptied: count from here.
static inline void __not_in_flash_func(_dir_open)(void) {
#if defined(RAILCOM_DIR_PIN)
    _dir_valid = _dir_ready;
    _dir_mark = (uint16_t) pwm_hw->slice[_dir_slice].ctr;
    _dir_edges[0] = _dir_edges[1] = 0;
    _dir_bytes[0] = _dir_bytes[1] = 0;
#endif
}

// A drain (w 0: Channel 1's, 1: Channel 2's) collected `moved` bytes: the edges since the last mark are theirs.
static inline void __not_in_flash_func(_dir_drain)(uint8_t w, uint8_t moved) {
#if defined(RAILCOM_DIR_PIN)
    uint16_t now = (uint16_t) pwm_hw->slice[_dir_slice].ctr;
    uint16_t edges = (uint16_t) (now - _dir_mark);     // 16-bit wrap: a window has far fewer
    _dir_mark = now;
    _dir_edges[w] = edges > 255 ? 255 : (uint8_t) edges;
    _dir_bytes[w] = moved;
#else
    (void) w;
    (void) moved;
#endif
}

// The cutout is complete: its readings become the ones the loop reads.
static inline void __not_in_flash_func(_dir_complete)(void) {
#if defined(RAILCOM_DIR_PIN)
    for (uint8_t w = 0; w < 2; w++) {

        uint8_t v;

        if (!_dir_valid || _dir_bytes[w] == 0) {
            v = RC_DIR_NOT_READ;
        } else if (_dir_edges[w] == 0) {
            v = RC_DIR_KOUT_TO_KIN;
        } else if (_dir_edges[w] >= _dir_bytes[w]) {
            v = RC_DIR_KIN_TO_KOUT;
        } else {
            v = RC_DIR_MIXED;
        }

        _dir_done[w] = v;
        _dir_done_edges[w] = _dir_valid ? _dir_edges[w] : 0;
        _dir_done_bytes[w] = _dir_valid ? _dir_bytes[w] : 0;
        _dir_tally[w][v] = _dir_tally[w][v] + 1;
    }
#endif
}

void RP2350DccDriver_railcom_dir_initialize(void) {
#if defined(RAILCOM_DIR_PIN)
    _dir_slice = pwm_gpio_to_slice_num(RAILCOM_DIR_PIN);
    pwm_config c = pwm_get_default_config();     // wraps at 0xFFFF
    pwm_config_set_clkdiv_mode(&c, PWM_DIV_B_FALLING);
    pwm_config_set_clkdiv(&c, 1.0f);             // every edge counts
    pwm_init(_dir_slice, &c, false);
    pwm_set_chan_level(_dir_slice, PWM_CHAN_B, 0);
    gpio_disable_pulls(RAILCOM_DIR_PIN);         // R608 (10k) is the pull-up; the boot check had the pin's own on
    gpio_set_function(RAILCOM_DIR_PIN, GPIO_FUNC_PWM);
    pwm_set_counter(_dir_slice, 0);
    pwm_set_enabled(_dir_slice, true);
    __dmb();                                     // the slice is set up before Core 1 sees it is
    _dir_ready = true;
#endif
}

rc_dir_enum RP2350DccDriver_railcom_last_cutout_dir(dcc_railcom_channel_enum channel) {
#if defined(RAILCOM_DIR_PIN)
    return (rc_dir_enum) _dir_done[channel == DCC_RAILCOM_CH2 ? 1 : 0];
#else
    (void) channel;
    return RC_DIR_NOT_READ;
#endif
}

// --------------------------------------------
//  RailCom cutout: brake/restore the main track H-bridge (EN low = brake,
//  both outputs to GND — not high-Z; see the header comment)
// --------------------------------------------
void __not_in_flash_func(RP2350DccDriver_railcom_begin_cutout)(void) {

    // 2026-09-17: drop anything still sitting in the ring from a previous
    // cutout the main loop hadn't drained yet (plausibly delayed by this
    // file's own diagnostic Serial prints, slow relative to the ~8ms
    // between cutouts) -- once and only once per genuine new cutout, here,
    // not in rx_enable() (see the comment above _railcom_ring_flush_stale).
    // Without this, a previous cutout's leftover bytes stayed queued ahead
    // of this cutout's own, so _process_cutout()'s "first N bytes =
    // channel 1, rest = channel 2" positional split landed on a mix of two
    // different cutouts' content -- the same physical byte pair was seen
    // labeled Channel 1 in one cutout and Channel 2 in another.
    _railcom_ring_flush_stale();
    _railcom_rx_enable_calls = 0;
    _dir_cutout_begins();

    _rc_cutout_pkt = _rc_arm_pkt;       // the packet this cutout follows, as it was when the cutout was armed
    _rc_cutout_idle = _rc_arm_idle;

    _rcd_begin();                       // diagnostics only: starts this cutout's record and stamps the moment of the brake, below

    gpio_put(MAIN_ENABLE, 0);

    _brake_from_us = time_us_32();      // after the brake, so it cannot delay it

#if MAIN_CS_SHUNT_AMP
    _cut_brake_us = _brake_from_us | 1u;
    _cut_offset_taken = false;
#endif

    // Drop whatever the receiver collected while the track was being driven, and start an empty
    // frame. After the brake, so it cannot delay it; this is the only place bytes are discarded for
    // being early.
    _rc_frame_begin();

}

void __not_in_flash_func(RP2350DccDriver_railcom_end_cutout)(void) {

    gpio_put(MAIN_ENABLE, 1);

    _braked_us_total += time_us_32() - _brake_from_us;

#if MAIN_CS_SHUNT_AMP
    _cut_brake_us = 0;
#endif

}

// --------------------------------------------
//  RailCom UART reception
// --------------------------------------------
// 2026-09-21 -- REWRITTEN AGAIN, after the raw cutouts from the bench (`rcraw`, `pomtrace`: see
// CS_COMPILE_DIAGNOSTICS in BoardSettings.h) showed how the previous version lost the decoder's first
// Channel 1 byte in about half of all cutouts.
//
// What the raw bytes showed. A decoder sends its address as two Channel 1 bytes and then pads Channel 2 to six
// bytes (data, then ACK filler), so a cutout is normally eight bytes: "99 A5 | 5A AC AC 0F 0F 0F". About half
// arrived with the FIRST byte missing -- "A5 5A AC AC 0F 0F 0F". The library takes the first two bytes as
// Channel 1 and the rest as Channel 2, so it then read the tail of a DYN datagram ("5A AC AC" = speed 0) as a
// Channel 2 POM datagram of value 0: the bogus zeros in JMRI's CV reads. A real POM answer lost its first byte
// the same way and was decoded as nothing, or as a wrong value. Two things did it:
//   1. rx_enable() -- the Channel 1 window opening -- threw away every byte the UART had received so far ("noise
//      before the window"). That happens 26 us plus this interrupt's own latency after the packet's last edge,
//      plus the 54 us settling step, plus 5-15 us of timer lateness: within a few microseconds of the moment a
//      decoder's first byte is complete (80 us + 40 us). Some cutouts it ran before that, some after -- and
//      after meant the byte was eaten (the `noise` count in `rcraw`: 1, or 2 when both Channel 1 bytes went).
//   2. Every SerialUART call takes a mutex, and available() and read() each pump the hardware FIFO under a
//      second one: about 25 us per byte on the bench. A drain of four bytes ran for 100+ us inside the timer
//      interrupt, the window edges came 150-300 us late, the flush itself kept eating bytes that arrived
//      while it was still running -- and the 58 us DCC tick waited behind all of it (same alarm pool).
// So now: the UART is in polling mode (no interrupt, no software queue) and its hardware FIFO is read directly,
// a register read per byte; the FIFO is emptied in begin_cutout() and again when Channel 1's window opens
// (2026-11-02, see rx_enable()), both long before any decoder can have finished a byte; and the two drains only
// collect what has arrived.
//
// (2026-09-25, OpenDccCLib #16 re-vendored) The library no longer splits a cutout's bytes by count: uart_read
// returns each byte with the window it arrived in, and the library decodes each channel from its own bytes.
// The bytes the drain at the end of Channel 1's window collected are Channel 1's, the second drain's are
// Channel 2's. So a lost Channel 1 byte now only spoils Channel 1 and no longer shifts Channel 2 -- which is
// why the check this driver used to make (hand a frame over only if it started with a valid Channel 1
// datagram, 2026-09-21) is gone: it existed only because of the count split, and would now throw away good
// Channel 2 replies from decoders with the Channel 1 broadcast off.
//
// The library reads the bytes afterwards from the main loop (DccRailcomCommandStation_run), after the cutout
// completes. They are served to it from a local ring, single producer (the cutout timer interrupt) / single
// consumer (the main loop), each byte with its channel.
#define RAILCOM_RING_SIZE 32   // power of two; > DCC_RAILCOM_CH1_MAX_BYTES + CH2_MAX_BYTES

static volatile uint8_t  _railcom_ring[RAILCOM_RING_SIZE];
static volatile uint8_t  _railcom_ring_ch[RAILCOM_RING_SIZE];   // each byte's window: DCC_RAILCOM_CH1 / DCC_RAILCOM_CH2
static volatile uint8_t  _railcom_head = 0;   // ISR writes
static volatile uint8_t  _railcom_tail = 0;   // main loop reads
static volatile uint32_t _railcom_kept = 0;      // diagnostics: bytes kept from windows
static volatile uint32_t _railcom_discarded = 0; // diagnostics: bytes dropped outside windows

// Called once per cutout from begin_cutout(), before either channel's
// window opens -- see the comment at that forward declaration for why this
// must not run from rx_enable() instead (that fires twice per cutout, for
// Channel 1's window and then Channel 2's, and flushing on both destroys
// Channel 1's own bytes before they can be read).
//
// Known residual gap, not closed by this: if the main loop is still
// mid-read of a previous cutout's last byte at the exact instant this
// runs, that byte gets discarded out from under it -- head/tail here are
// lock-free by design (single-producer ISR / single-consumer main loop,
// see the comment block above), and closing this completely would need a
// real critical section around the read side too. Much narrower than the
// contamination window this fixes (any gap before draining even starts,
// not just mid-read), not eliminated.
static void __not_in_flash_func(_railcom_ring_flush_stale)(void) {

    while (_railcom_tail != _railcom_head) {
        _railcom_tail = (uint8_t)((_railcom_tail + 1u) & (RAILCOM_RING_SIZE - 1u));
        _railcom_kept--;
        _railcom_discarded++;
        _rcd_flushed();
    }

}

// The bytes of the cutout in progress, in the order they arrived. (A frame is at most 2 + 6 bytes; the rest is
// room for a decoder that says more.)
#define RC_FRAME_MAX 16
static uint8_t _fr_bytes[RC_FRAME_MAX];
static uint8_t _fr_n = 0;
static uint8_t _fr_ch1_n = 0;    // how many of _fr_bytes arrived in Channel 1's window (the first drain)
static uint32_t _fr_ch1_drain_us = 0;   // how long after the brake the first drain ran (151 us when on time)
#define RC_CH2_BYTE_EARLIEST_US 200     // a Channel 2 byte cannot be complete sooner after the brake (233 - 26, less a margin)

static bool              _rc_uart_ok = false;          // set at init: the UART we read is the one RAILCOM_UART configured

static volatile uint32_t _rc_frames_given = 0;
static volatile uint32_t _rc_ch1_over = 0;             // cutouts whose Channel 1 drain held more than Channel 1 can carry (see _rc_publish_frame)
static volatile uint32_t _rc_frames_empty = 0;
static volatile uint32_t _rc_uart_errors = 0;          // FIFO entries dropped for a break, framing or parity error

// One byte out of the UART's hardware receive FIFO, no SerialUART in between. An entry the UART flagged as a
// break, parity or framing error is skipped (SerialUART dropped those too). False when the FIFO is empty.
static bool __not_in_flash_func(_rc_fifo_pop)(uint8_t *out) {

    while (uart_is_readable(RAILCOM_UART_HW)) {

        uint32_t raw = uart_get_hw(RAILCOM_UART_HW)->dr;

        if (raw & 0x700u) {           // DR bits 10, 9, 8: break, parity, framing
            _rc_uart_errors++;
            continue;
        }

        *out = (uint8_t)raw;

        return true;
    }

    return false;
}

// Start of a cutout, right after the bridge braked: empty the receiver of whatever it collected while the track
// was being driven (not a reply) and start an empty frame. The only place bytes are thrown away for being
// early. It runs 26 us (plus this interrupt's latency) after the packet's last edge; the earliest a decoder's
// first Channel 1 byte can be complete is 120 us after that edge.
static void __not_in_flash_func(_rc_frame_begin)(void) {

    uint8_t dropped = 0;
    uint8_t junk;

    while (_rc_fifo_pop(&junk)) {
        dropped++;
        _railcom_discarded = _railcom_discarded + 1;
    }

    _rcd_dropped(dropped);
    _fr_n = 0;
    _fr_ch1_n = 0;
}

// The cutout's bytes are all in hand: hand them to the library, each tagged with the window it arrived in.
static void __not_in_flash_func(_rc_publish_frame)(void) {

    uint8_t n = _fr_n;
    uint8_t verdict;

    if (n == 0) {

        verdict = RC_VERDICT_EMPTY;
        _rc_frames_empty = _rc_frames_empty + 1;

    } else {

        verdict = RC_VERDICT_GIVEN;
        _rc_frames_given = _rc_frames_given + 1;

        // Channel 1 carries at most two bytes (S-9.3.2). The drain at the end of its window runs from a
        // timer interrupt; when that runs late (more than ~56 us past the window's close) it also collects
        // the first Channel 2 byte(s), which would then be tagged Channel 1 and shift Channel 2 -- a
        // POM reply "5A AC AC" read as "AC AC", i.e. a POM datagram of 0 (bench, 2026-09-25). So past the
        // second byte, a late drain's bytes belong to Channel 2. An on-time drain's stay Channel 1's: there
        // the extra bytes are what the detector gave ahead of the decoder's own, and moved into Channel 2
        // they made it 7 bytes, which the library refuses, and lost the POM reply (bench, 2026-11-02).
        if (_fr_ch1_n > DCC_RAILCOM_CH1_MAX_BYTES) {

            _rc_ch1_over = _rc_ch1_over + 1;

            if (_fr_ch1_drain_us >= RC_CH2_BYTE_EARLIEST_US) {
                _fr_ch1_n = DCC_RAILCOM_CH1_MAX_BYTES;
            }
        }

        for (uint8_t i = 0; i < n; i++) {

            uint8_t next = (uint8_t)((_railcom_head + 1u) & (RAILCOM_RING_SIZE - 1u));

            if (next == _railcom_tail) {
                break;                   // ring full: never overwrite unread data
            }

            _railcom_ring[_railcom_head] = _fr_bytes[i];
            _railcom_ring_ch[_railcom_head] = (uint8_t)(i < _fr_ch1_n ? DCC_RAILCOM_CH1 : DCC_RAILCOM_CH2);
            _railcom_head = next;
            _railcom_kept = _railcom_kept + 1;
        }
    }

    _rcd_frame(_fr_bytes, n, _fr_ch1_n, verdict);
}

// The second drain has run and the frame is published: the cutout is complete.
static void __not_in_flash_func(_rc_complete)(void) {

    _rc_done_pkt = _rc_cutout_pkt;
    _rc_done_idle = _rc_cutout_idle;
    _dir_complete();

    _rcd_complete();
}

void __not_in_flash_func(RP2350DccDriver_railcom_uart_rx_enable)(void) {

    // Called twice per cutout by the library: SETTLING->CH1 and GAP->CH2. The receiver is never gated -- it
    // runs from begin_cutout() to the last drain -- so all this records is when each window opened. It used to
    // discard the UART's contents here, which is what ate the decoder's first Channel 1 byte (see the comment
    // above the ring).
    _railcom_rx_enable_calls++;

    // But once more at Channel 1's opening (2026-11-02): with a loco drawing current RX is low all the while the
    // track is driven. The packet's last edge starts a frame, the brake ends the low about 32 us on, and the
    // receiver reads that as a byte, 0x80, on every cutout: ahead of a decoder's two, it made Channel 1 three
    // bytes and undecodable. It is complete well before this. A decoder's first byte cannot be complete for
    // another 40 us, and this step runs under 10 us late now that nothing here takes the old 25 us per byte.
    if (_railcom_rx_enable_calls == 1) {
        _rc_frame_begin();
        _dir_open();
    }

    _rcd_window_open(_railcom_rx_enable_calls);
}

void __not_in_flash_func(RP2350DccDriver_railcom_uart_rx_disable)(void) {

    // Called at the end of Channel 1's window and at the end of Channel 2's: collect whatever has arrived.
    uint8_t moved = 0;
    uint8_t b;

    while (_rc_fifo_pop(&b)) {

        if (_fr_n < RC_FRAME_MAX) {
            _fr_bytes[_fr_n++] = b;
        }

        moved++;
    }

    _dir_drain(_railcom_rx_enable_calls == 1 ? 0 : 1, moved);
    _rcd_window_close(_railcom_rx_enable_calls, moved);

    if (_railcom_rx_enable_calls == 1) {

        // The end of Channel 1's window: everything so far is Channel 1's.
        _fr_ch1_n = _fr_n;
        _fr_ch1_drain_us = time_us_32() - _brake_from_us;

    } else {

        // The end of Channel 2's window: the cutout is complete.
        _rc_publish_frame();
        _rc_complete();
    }
}

bool RP2350DccDriver_railcom_uart_read(uint8_t *byte, dcc_railcom_channel_enum *channel) {

    _rcd_first_read();

    if (_railcom_tail == _railcom_head) {
        return false;
    }

    *byte = _railcom_ring[_railcom_tail];
    *channel = (dcc_railcom_channel_enum)_railcom_ring_ch[_railcom_tail];
    _railcom_tail = (uint8_t)((_railcom_tail + 1u) & (RAILCOM_RING_SIZE - 1u));

    return true;

}


// Diagnostics: cumulative bytes kept (in-window) and discarded (out-of-window).
void RP2350DccDriver_railcom_uart_stats(uint32_t *kept, uint32_t *discarded) {

    if (kept)      *kept = _railcom_kept;
    if (discarded) *discarded = _railcom_discarded;

}

void RP2350DccDriver_note_dispatched(const uint8_t *data, uint8_t count) {

    rc_pkt_t p;

    p.n = count > 6 ? 6 : count;

    for (uint8_t i = 0; i < 6; i++) {
        p.b[i] = (i < p.n) ? data[i] : 0;
    }

    uint32_t irq = save_and_disable_interrupts();   // the tick interrupt reads this at every cutout's arming
    _disp_prev = _disp_latest;
    _disp_latest = p;
    _disp_seq++;
    _disp_us = time_us_32();
    restore_interrupts(irq);
}

uint8_t RP2350DccDriver_railcom_last_cutout_packet(uint8_t *out) {

    uint32_t irq = save_and_disable_interrupts();

    uint8_t n = _rc_done_idle ? 0 : _rc_done_pkt.n;

    for (uint8_t i = 0; i < 6; i++) {
        out[i] = _rc_done_pkt.b[i];
    }

    restore_interrupts(irq);

    return n;
}

#if defined(CS_COMPILE_DIAGNOSTICS)

void RP2350DccDriver_railcom_trace_arm(void) {

    _rc_armed = false;
    _rc_frozen = false;
    _rc_widx = 0;
    _rc_armed = true;   // records the last RC_TRACE_MAX cutouts until frozen
}

void RP2350DccDriver_railcom_trace_freeze(void) {

    if (_rc_armed) {
        _rc_frozen = true;
    }
}

uint32_t RP2350DccDriver_railcom_cutouts_completed(void) {

    return _rc_cutouts;
}


// One byte as "XX(dd)": its value and, in brackets, what the 4/8 code makes of it.
static void _rc_print_byte(uint8_t b) {

    if (b < 0x10) {
        Console.print('0');
    }
    Console.print(b, HEX);

    uint8_t d = DccRailcomUtilities_decode_byte(b);

    Console.print('(');

    if (d < 0x40) {
        if (d < 0x10) {
            Console.print('0');
        }
        Console.print(d, HEX);
    } else if (d == 0xFE) {
        Console.print(F("ACK"));
    } else if (d == 0xFD) {
        Console.print(F("NAK"));
    } else {
        Console.print(F("--"));
    }

    Console.print(F(") "));
}

// What the library's positional split makes of these bytes: the first two are Channel 1, the
// rest Channel 2, and Channel 2 stops at the first byte that is not a data code word.
static void _rc_print_decode(const rc_record_t *r) {

    Console.print(F("  => ch1 "));

    if (r->n_ch1 > 2) {

        Console.print(F("invalid"));

    } else if (r->n_ch1 == 2) {

        uint8_t a = DccRailcomUtilities_decode_byte(r->bytes[0]);
        uint8_t b = DccRailcomUtilities_decode_byte(r->bytes[1]);

        if (a < 0x40 && b < 0x40) {

            uint16_t c = (uint16_t)((a << 6) | b);
            Console.print(F("id="));
            Console.print((c >> 8) & 0x0F);
            Console.print(F(" data=0x"));
            Console.print(c & 0xFF, HEX);

        } else {

            Console.print(F("invalid"));
        }

    } else {

        Console.print(F("none"));
    }

    Console.print(F(", ch2 "));

    uint8_t vals[6];
    uint8_t nv = 0;

    for (uint8_t i = r->n_ch1; i < r->count && nv < 6; i++) {

        uint8_t d = DccRailcomUtilities_decode_byte(r->bytes[i]);

        if (d >= 0x40) {
            break;
        }

        vals[nv++] = d;
    }

    if (nv >= 2) {

        uint16_t c = (uint16_t)((vals[0] << 6) | vals[1]);
        Console.print(F("id="));
        Console.print((c >> 8) & 0x0F);
        Console.print(F(" data=0x"));
        Console.print(c & 0xFF, HEX);

    } else {

        Console.print(F("none"));
    }

    Console.println();
}

static void _rc_print_time(uint16_t t) {

    if (t == 0xFFFF) {
        Console.print(F("--"));
    } else {
        Console.print(F("+"));
        Console.print(t);
    }
}

// One cutout as a line. `ref_us` is the time the age is measured back from (the newest record's time); 0 = do
// not show an age.
static void _rc_print_record(const rc_record_t *r, uint32_t ref_us) {

    Console.print(F("#"));
    Console.print(r->seq);

    if (ref_us != 0) {
        Console.print(F(" -"));
        Console.print((uint32_t)(ref_us - r->t_done_us) / 1000.0f, 1);
        Console.print(F(" ms"));
    }

    Console.print(F("  en1 "));
    _rc_print_time(r->t_en1);
    Console.print(F(" dis1 "));
    _rc_print_time(r->t_dis1);
    Console.print(F(" en2 "));
    _rc_print_time(r->t_en2);
    Console.print(F(" dis2 "));
    _rc_print_time(r->t_dis2);
    Console.print(F("  late "));

    for (uint8_t k = 0; k < 5; k++) {
        Console.print(r->lat[k]);
        Console.print(k < 4 ? F(",") : F(""));
    }

    Console.print(F("  drains "));
    Console.print(r->n_dis1);
    Console.print(F("+"));
    Console.print(r->n_dis2);
    Console.print(F("  noise "));
    Console.print(r->n_disc1);
    Console.print(F("  after packet "));

    for (uint8_t k = 0; k < r->pkt.n && !r->pkt_idle; k++) {

        if (r->pkt.b[k] < 0x10) {
            Console.print('0');
        }
        Console.print(r->pkt.b[k], HEX);
        Console.print(' ');
    }

    // Label the ones that matter here: a POM read (verify) or write, or an idle packet.
    bool verify = false;
    bool write = false;

    for (uint8_t k = 1; k < 3 && k < r->pkt.n; k++) {

        if ((r->pkt.b[k] & 0xFC) == 0xE4) {
            verify = true;
        } else if ((r->pkt.b[k] & 0xFC) == 0xEC) {
            write = true;
        }
    }

    if (r->pkt_idle) {
        Console.print(F("[idle packet] "));
    } else if (verify) {
        Console.print(F("[POM VERIFY] "));
    } else if (write) {
        Console.print(F("[POM WRITE] "));
    }

    Console.print(F(" bytes: "));

    for (uint8_t k = 0; k < r->count; k++) {

        if (k == r->n_ch1 && k != 0) {
            Console.print(F("| "));
        }

        _rc_print_byte(r->bytes[k]);
    }

    if (r->count == 0) {
        Console.print(F("(none)"));
    }

    _rc_print_decode(r);
}

void RP2350DccDriver_railcom_print_last_cutout(void) {

    rc_record_t copy;

    uint32_t irq = save_and_disable_interrupts();
    copy = _rc_last;
    restore_interrupts(irq);

    Console.print(F("      the cutout it came in: "));
    _rc_print_record(&copy, 0);
}

void RP2350DccDriver_railcom_trace_print(void) {

    if (!_rc_armed) {
        Console.println(F("  not recording: 'rcraw arm' starts recording the last 40 RailCom cutouts; a POM read or write that finishes"));
        Console.println(F("  (or, with 'pomtrace on', the first POM datagram that nobody asked for) freezes the recording, and 'rcraw' prints what was held"));
        return;
    }

    _rc_frozen = true;   // stop recording so what is printed does not change under us

    uint32_t written = _rc_widx;
    uint32_t n = written < RC_TRACE_MAX ? written : RC_TRACE_MAX;

    if (n == 0) {
        Console.println(F("  armed, but no cutout has completed yet"));
        return;
    }

    uint32_t first = written - n;
    uint32_t last_us = _rc_trace[(written - 1) % RC_TRACE_MAX].t_done_us;

    Console.print(F("RailCom cutouts, the last "));
    Console.print(n);
    Console.println(F(" before the recording stopped (oldest first). Times in us after the bridge went to brake;"));
    Console.println(F("  nominal en1 +54, dis1 +151, en2 +167, dis2 +428. late = how late each timer step ran (DELAY, SETTLING, CH1, GAP, CH2)."));
    Console.println(F("  drains = bytes the receiver held when Channel 1's and Channel 2's windows closed; noise = bytes dropped when Channel 1's window opened."));
    Console.println(F("  bytes: XX(dd) = received byte and its 4/8 decode; '|' marks where Channel 1's window closed (bytes after it are Channel 2's)."));

    for (uint32_t i = first; i < written; i++) {

        _rc_print_record(&_rc_trace[i % RC_TRACE_MAX], last_us);
    }
}

#endif /* CS_COMPILE_DIAGNOSTICS */

void RP2350DccDriver_railcom_print_diag(void) {

    if (!_rc_uart_ok) {
        Console.println(F("  !! the UART that RAILCOM_UART_HW names is not enabled: it is not the one RAILCOM_UART configured, so no RailCom byte can arrive (BoardSettings.h)"));
    }

#if defined(CS_COMPILE_DIAGNOSTICS)

    Console.print(F("  cutouts completed "));
    Console.print(_rc_cutouts);
    Console.print(F(", overwritten before the library read them "));
    Console.print(_rc_unread);
    Console.print(F(", unread bytes thrown away by the next cutout "));
    Console.println(_rc_flushed_bytes);

    Console.print(F("  read lag (cutout complete -> library reads it): worst "));
    Console.print(_rc_lag_max);
    Console.print(F(" us, over 3 ms: "));
    Console.print(_rc_lag_over_3ms);
    Console.print(F(", over 6 ms: "));
    Console.println(_rc_lag_over_6ms);

#endif /* CS_COMPILE_DIAGNOSTICS */

    Console.print(F("  frames given to the library "));
    Console.print(_rc_frames_given);
    Console.print(F(", Channel 1 drain held more than 2 bytes "));
    Console.print(_rc_ch1_over);
    Console.print(F(", nothing heard "));
    Console.print(_rc_frames_empty);
    Console.print(F(";  UART entries dropped for break/framing errors "));
    Console.println(_rc_uart_errors);

#if defined(RAILCOM_DIR_PIN)

    Console.print(F("  RC_DIR (gp"));
    Console.print(RAILCOM_DIR_PIN);
    Console.print(F(")"));

    if (!_dir_ready) {
        Console.println(F(": not counting (RP2350DccDriver_railcom_dir_initialize() has not run)"));
    } else {
        Console.println(F(", windows with bytes since boot, and the last cutout's edges/bytes:"));
    }

    for (uint8_t w = 0; w < 2; w++) {

        Console.print(F("    Channel "));
        Console.print(w + 1);
        Console.print(F(": KIN->KOUT "));
        Console.print(_dir_tally[w][RC_DIR_KIN_TO_KOUT]);
        Console.print(F(", KOUT->KIN "));
        Console.print(_dir_tally[w][RC_DIR_KOUT_TO_KIN]);
        Console.print(F(", mixed "));
        Console.print(_dir_tally[w][RC_DIR_MIXED]);
        Console.print(F(";  last "));
        Console.print(_dir_done_edges[w]);
        Console.print('/');
        Console.println(_dir_done_bytes[w]);
    }

#endif

#if defined(CS_COMPILE_DIAGNOSTICS)

    static const char *const names[5] = {"DELAY", "SETTLING", "CH1", "GAP", "CH2"};

    Console.println(F("  timer steps that ran late (worst us / number more than 10 us late):"));

    for (uint8_t k = 0; k < 5; k++) {

        Console.print(F("    "));
        Console.print(names[k]);
        Console.print(F(": "));
        Console.print(_rc_lat_max[k]);
        Console.print(F(" / "));
        Console.println(_rc_lat_over_10[k]);
    }

#endif /* CS_COMPILE_DIAGNOSTICS */
}

#endif /* DCC_COMPILE_RAILCOM */

// --------------------------------------------
//  Main track
// --------------------------------------------
// Whether nSLEEP is high, as far as this driver has been told (Phase 5). The current monitor
// below reads it from the 58us ISR to know when a reading of the track's current means
// anything -- a bridge in sleep reads zero -- and Core 1's loop reads it through the API.
static volatile bool _main_powered = false;
static volatile bool _svc_powered  = false;

// A driver just woken is not ready (2026-10-28): after nSLEEP goes high the DRV8701E needs up to
// 1 ms (tWAKE) to bring up its AVDD and DVDD, which its shunt amplifier runs on, and holds nFAULT
// low meanwhile. The alt v2 bench saw it at every power-on: nFAULT low 3-4 readings, a peak up to
// 3.6 A with no load. So no main track reading (current, nFAULT, offset) until MAIN_WAKE_US after
// nSLEEP went high -- on every board, since the DRV8874 has a wake-up time of its own. Too short
// to matter to the trip time; the driver protects itself meanwhile.
//
// The wake time is latched once it has passed (2026-10-30). The comparison alone, signed on 32-bit
// microseconds, turned false again 2^31 us (35.8 minutes) after the power-on and stayed false for
// the next 35.8: no main track readings at all, so no protection, while the track ran (B8 bench:
// "no readings" at 8 A, the supply still delivering).
#define MAIN_WAKE_US           1500
static volatile uint32_t _main_ready_us = 0;    // time_us_32() from which the main track reads
static volatile bool     _main_awake = false;   // that time has passed since nSLEEP last went high

static __force_inline bool _main_ready(void) {

    if (!_main_powered) {
        return false;
    }

    if (!_main_awake) {
        if ((int32_t) (time_us_32() - _main_ready_us) < 0) {
            return false;   // still waking: checked only within the first 1.5 ms, long before any wrap
        }
        _main_awake = true;
    }

    return true;
}

void __not_in_flash_func(RP2350DccDriver_main_pin_toggle)(void) {

    gpio_xor_mask(1ul << MAIN_PHASE);
}

void RP2350DccDriver_main_track_power_set(bool enabled) {

    if (enabled && !_main_powered) {
        _main_awake = false;            // before _main_powered: the tick sees not-ready until the time passes
        _main_ready_us = time_us_32() + MAIN_WAKE_US;
    }

    gpio_put(MAIN_nSLEEP, enabled);
    _main_powered = enabled;
}

// --------------------------------------------
//  Service track — pins wired now (Phase 0 reserved them), not activated
//  until Phase 2 calls DccApplicationCommandStationServiceTrack_power_on().
// --------------------------------------------
void __not_in_flash_func(RP2350DccDriver_svc_pin_toggle)(void) {

    gpio_xor_mask(1ul << SVC_PHASE);
}

// The order matters on alt v2 (CS_HAS_VM_SENSE), where SVC_nSLEEP also switches GP28 between the
// service track's current sense (high) and the supply divider (low): _svc_powered is only ever true
// while the pin is high, so the 58 us tick never counts a supply reading as service current.
void RP2350DccDriver_svc_track_power_set(bool enabled) {

    if (enabled) {

        gpio_put(SVC_nSLEEP, true);
        _svc_powered = true;

    } else {

        _svc_powered = false;
        gpio_put(SVC_nSLEEP, false);

    }
}

bool RP2350DccDriver_svc_track_powered(void) {

    return _svc_powered;
}

// --------------------------------------------
//  Service track current sense (Phase 2 — programming track ACK detection)
// --------------------------------------------
// Conversion from ADC counts to approximate milliamps, derived from this
// board's actual DRV8874 IPROPI circuit (command_station_design.md /
// svc_track_wiring.md), not a generic/default value.
//
// Corrected 2026-08-25: the effective R_IPROPI is NOT the external 7.5k
// resistor alone -- the Pololu DRV8874 carrier has its own on-board 2.49k
// resistor from IPROPI/CS to GND (confirmed against the carrier's own
// published schematic, and against a real bench measurement: 7.5k || 2.49k
// measured as ~1871 ohm with the external resistor still installed, matching
// the parallel-combination math almost exactly). The external resistor has
// since been removed from the design entirely -- adding any resistor in
// parallel with the carrier's own 2.49k only lowers the effective value
// below 2.49k, which raises the trip current, never lowers it. 2.49k alone
// is the best (highest) effective R_IPROPI this carrier can give, so that's
// what the design now relies on:
//   V_IPROPI(mV) = I_load(mA) x A_IPROPI(450 uA/A) x R_IPROPI(2.49k ohm)
//                = I_load(mA) x 1.1205
//   => I_load(mA) = V_ADC(mV) / 1.1205
// RP2040/RP2350 ADC channel numbering is GPIO26=ADC0, GPIO27=ADC1,
// GPIO28=ADC2 — SVC_CS_PIN(28) is ADC2, computed as an offset so this stays
// correct if the pin ever moves.
//
// Since Phase 5 the mV-per-mA figure (SVC_CS_MV_PER_MA, 1.1205 for the v1C board as derived
// above) and its main-track counterpart come from board_configs/CommandStationTrackHw.h,
// which derives both from the R_IPROPI of the track driver hardware selected in
// BoardSettings.h -- so the alt board's different resistors need no change here.
#define SVC_CS_ADC_CHANNEL  (SVC_CS_PIN - 26)
#define MAIN_CS_ADC_CHANNEL (MAIN_CS_PIN - 26)
#define ADC_REF_MV 3300.0f
#define ADC_MAX_COUNTS 4096.0f

// One conversion on the selected input: the SDK's adc_read(), forced inline. The compiler emitted
// adc_read() as a function of its own in flash, called from the 58us tick (2026-09-26, see the
// comment above the hardware alarms).
static __force_inline uint16_t _adc_convert(void) {

    hw_set_bits(&adc_hw->cs, ADC_CS_START_ONCE_BITS);

    while (!(adc_hw->cs & ADC_CS_READY_BITS)) {
        tight_loop_contents();
    }

    return (uint16_t)adc_hw->result;
}

// Selects the ADC's input: the SDK's adc_select_input(), forced inline for the same reason. It
// was inlined while the tick had three calls; the alt v2 board's offset reading added two more,
// and opt=Small then emitted it as a function of its own in flash, reached from the RAM tick
// through a linker veneer (found 2026-09-28 by disassembling that build).
static __force_inline void _adc_select(uint input) {

    hw_write_masked(&adc_hw->cs, input << ADC_CS_AINSEL_LSB, ADC_CS_AINSEL_BITS);
}

// --- Baseline-relative ACK sensing (2026-09-16) ------------------------------
// The library (dcc_service_mode_common.c) compares whatever this function
// returns directly against USER_DEFINED_DCC_ACK_THRESHOLD_MA. Until now that
// was ABSOLUTE milliamps, which quietly depended on the DRV8874's low-current
// IPROPI offset: the datasheet specs +/-30mA of fixed offset error below
// 0.4A, per chip. The carrier used for all the 2026-08 bench work happened to
// read high enough that idle-plus-ACK cleared the 25mA threshold; the fresh
// carrier fitted to the v1C PCB reads ~5.5mA at idle (6.2mV at the CS pin),
// so idle + the real ~10mA ACK never reached 25mA and every bit read as
// "no ACK" (CV reads returned 0 with 20/20 votes, writes failed VERIFY).
//
// NMRA S-9.2.3 defines the ACK as an INCREASE above the decoder's quiescent
// current, so the fix is to return "mA above a tracked baseline" and let the
// threshold be a margin above that baseline. The library is untouched.
//
// Tracker (runs every 58us tick, from the shared timer ISR):
//  - baseline follows the sample slowly (tau ~ 60ms) while the sample sits
//    within SVC_BASELINE_FREEZE_MA of it, so idle drift is tracked;
//  - an excursion above that band freezes learning, so a 5-7ms ACK cannot
//    pull the baseline up mid-pulse;
//  - if the excursion outlasts SVC_BASELINE_HOLD_TICKS (well past the 7ms
//    ACK maximum) it is a genuine new operating point (decoder load switched
//    on, different decoder), and learning resumes at a fast rate so the
//    tracker cannot deadlock on a stale baseline.
// Service mode blanks the first command packets before opening the ACK
// window, which gives the tracker time to settle after power-on or a decoder
// swap before any sample matters.
// The band and the library's threshold are per board since 2026-11-24 (SVC_ACK_FREEZE_MA and
// SVC_ACK_THRESHOLD_MA, board_configs/CommandStationTrackHw.h): 4 and 6 mA on v1C, 2 and 3 mA on
// the boards with R112's 24.3k (int_v1_bringup.md C3-5d).
#define SVC_BASELINE_FREEZE_MA    SVC_ACK_FREEZE_MA   // excursions above baseline+this freeze learning
#define SVC_BASELINE_SLOW_ALPHA   (1.0f / 1024.0f)  // ~60ms at 58us/tick
#define SVC_BASELINE_FAST_ALPHA   (1.0f / 64.0f)    // ~3.7ms, relearn after a long excursion
#define SVC_BASELINE_HOLD_TICKS   207    // ~12ms: longer than any valid ACK (7ms max)

static float    _svc_baseline_ma  = -1.0f;  // <0 = not initialised yet
static uint16_t _svc_hold_ticks   = 0;

// --- Current monitor (Phase 5, 2026-09-21) -----------------------------------
// What the short circuit protection (callbacks_protect.*) measures with. The ISR gathers
// statistics of the two current-sense readings, and Core 1's loop takes them a window at
// a time (RP2350DccDriver_current_take_window) and decides what they mean. Gathering
// stays in this ISR, not in a second timer, because the RP2350 has ONE ADC that this
// function already drives every tick: a second user would need its own mutual exclusion
// with the service-mode ACK detection, and the ACK is only about 11 mV above idle.
//
// SERVICE track: every tick's reading, as it is taken below (peak, sum, count).
// MAIN track: one reading every MAIN_SAMPLE_EVERY_TICKS ticks (290 us), and only while the
// bridge is powered, ENABLE is high and no RailCom cutout is pending. IPROPI is the low-side FET current, so it means
// nothing while the bridge is asleep, and in the RailCom cutout (ENABLE low = brake) it
// carries the RailCom current source, not the track supply. (The DRV8701E board's sense resistor,
// under its low-side FETs, carries nothing at all while the bridge brakes: that is when its
// amplifier's offset is read, below.) The ADC's input is switched to
// the main channel, one conversion is thrown away to let the input settle (the source is
// 2.49k on v1C, with no filter capacitor on the main track), and the channel is switched back with
// another thrown-away conversion, so the service reading that follows in the same tick is
// as clean as on the ticks without a main reading -- the ACK detection must not see the
// main channel's level leaking into its next sample. Cost: three extra conversions of
// about 2 us each, on one tick in five, and none at all while the main track is off.
//
// Statistics are peak, sum and count of the raw 12-bit counts: the DRV8874 in a short
// holds the current at its own limit by chopping, so a single reading can land anywhere
// in the chopping cycle and the PEAK over a window is what shows the limit was reached.
// The nFAULT lines are read at the same moments (the driver asserts it for overcurrent
// above its own 6-10 A, overtemperature and undervoltage -- not for the chopping). They are
// half of the protection's rule: in a hard short the driver shuts down and retries every few
// ms instead of chopping, the reading almost never lands on a retry's microseconds, and
// nFAULT low in most of a window's readings is then the only sign of it (callbacks_protect.h).
//
// All accumulators are written by the ISR only and read-and-cleared by
// RP2350DccDriver_current_take_window() with interrupts off, on the same core.
//
// The period is ODD (2026-10-30; it was 4). A '0' half-bit is two ticks, and every bit an even number
// of them, so with an even period every reading in a '0' bit fell on the same parity: all just after
// an edge, or all in the middle of the half-bit. Which one was set at random by each start of the bit
// encoder -- every main track power-on, and every boot -- and the two read about 1 % apart (the alt
// v2 bench: `mcur` flipped between two states on a power off and on, the supply and the load
// unchanged, a meter on VM and on 3V3 steady). An odd period alternates the parity at every reading,
// so each window holds both halves and the result no longer depends on the power-on.
#define MAIN_SAMPLE_EVERY_TICKS  5

static volatile uint32_t _win_main_samples = 0;
static volatile uint32_t _win_main_sum = 0;
static volatile uint16_t _win_main_peak = 0;
static volatile uint32_t _win_main_fault_low = 0;
static volatile uint32_t _win_svc_samples = 0;
static volatile uint32_t _win_svc_sum = 0;
static volatile uint16_t _win_svc_peak = 0;
static volatile uint32_t _win_svc_fault_checks = 0;
static volatile uint32_t _win_svc_fault_low = 0;
static volatile uint32_t _win_vm_samples = 0;   // CS_HAS_VM_SENSE: GP28 on the supply divider
static volatile uint32_t _win_vm_sum = 0;
static uint32_t _win_start_us = 0;
static uint8_t  _win_tick = 0;

// ---- DRV8701E boards: the chopping, counted in hardware (2026-10-30) ----------------------
// SNSOUT shares MAIN_nFAULT and pulls it low on each of the driver's chops at its current limit.
// The readings above do not see that reliably: they are taken in the tick that flips the outputs,
// a few us after a DCC edge, and most of a packet is '1' bits, so most readings land just after
// an edge. In a short through a real bus the driver has only just started driving again there
// (SNSOUT high) and the bus's inductance is still turning the current round through zero. The
// bench (alt_v2_bringup.md B7, 2026-10-30) had a quarter at the end of 19 ft of 12 AWG chop for
// as long as it lay there, every time it was dropped on the running track: the readings showed
// about 3 A and the fault line low in under half of them, so nothing tripped.
// So PWM slice 2 counts the pin's falling edges (GP5 is its B input; only a B input can count):
// one per chop, none in normal running, one when the driver wakes. Nothing in the tick: Core 1
// reads the count when it takes a window. gpio_get() still reads the pin for the samples above.
// The slice's B output is off while it counts; its compare level is 0 all the same, so if it
// ever drove the pin it would drive it low (a trip), never high against the open drains.
#if MAIN_FAULT_CHOP_EDGES
static_assert((MAIN_nFAULT & 1) == 1, "MAIN_nFAULT must be a PWM B pin (an odd GPIO) to count the driver's chopping");

static uint16_t _fault_edges_last = 0;          // the counter at the previous window (Core 1)

static void _fault_edges_init(void) {

    uint slice = pwm_gpio_to_slice_num(MAIN_nFAULT);
    pwm_config c = pwm_get_default_config();    // wraps at 0xFFFF
    pwm_config_set_clkdiv_mode(&c, PWM_DIV_B_FALLING);
    pwm_config_set_clkdiv(&c, 1.0f);            // every edge counts
    pwm_init(slice, &c, false);
    pwm_set_chan_level(slice, PWM_CHAN_B, 0);
    gpio_set_function(MAIN_nFAULT, GPIO_FUNC_PWM);
    pwm_set_counter(slice, 0);
    _fault_edges_last = 0;
    pwm_set_enabled(slice, true);
}

// The edges since the previous call. 16-bit wrap: fine below 65536 edges between windows.
// From RAM: called with interrupts off (RP2350DccDriver_current_take_window()).
static uint32_t __not_in_flash_func(_fault_edges_take)(void) {

    uint16_t now = (uint16_t) pwm_get_counter(pwm_gpio_to_slice_num(MAIN_nFAULT));
    uint16_t n = (uint16_t) (now - _fault_edges_last);
    _fault_edges_last = now;
    return n;
}
#endif

// ---- DRV8701E boards: the shunt amplifier's offset (2026-09-28) ---------------------------
// On CS_TRACK_HW_ALT_V2 MAIN_CS is the DRV8701E's shunt amplifier: SO = VOFF + 20 V/V x the sense
// resistor's voltage, and VOFF (50 mV typical, up to 250 mV = 1.25 A of reading) has to come off
// every reading. It is measured where the current through the sense resistor is known to be zero:
// in the RailCom cutout the bridge brakes (EN low) and the braking current circles through the two
// low-side FETs without passing the sense resistor, so SO sits at VOFF. One reading per cutout,
// by the tick that lands MAIN_OFFSET_FROM_US..MAIN_OFFSET_UNTIL_US after the brake:
//   - MAIN_CS has settled by then (R209 2.2k / C211 22n, tau 48 us: 6 tau, 0.25 % of the current
//     before the cutout left);
//   - no cutout callback is due then: Channel 2's window opened 167 us after the brake and closes
//     428 us after it (the library's default timing, which the .ino uses), so the three
//     conversions (about 7 us) end more than 25 us before it, even after a step that ran late.
// That is the one exception to "no extra conversions while a cutout is pending" in
// _monitor_sample_main_and_faults(). Only one tick in MAIN_SAMPLE_EVERY_TICKS can take it, so about
// one cutout in three yields a reading -- dozens a second. Core 1 averages them
// (RP2350DccDriver_current_take_window) and RP2350DccDriver_main_current_ma() takes the result off.
#define MAIN_OFFSET_FROM_US    290
#define MAIN_OFFSET_UNTIL_US   390

static volatile uint32_t _win_main_off_samples = 0;
static volatile uint32_t _win_main_off_sum = 0;

#if MAIN_CS_SHUNT_AMP && defined(DCC_COMPILE_RAILCOM)

static_assert(DCC_RAILCOM_UART_RX_DELAY_US + DCC_RAILCOM_CH1_WINDOW_US + DCC_RAILCOM_CH1_CH2_GAP_US
              + DCC_RAILCOM_CH2_WINDOW_US >= MAIN_OFFSET_UNTIL_US + 30,
              "the offset reading must end well before Channel 2's window closes");

// ISR (the tick), in a cutout: the offset reading, if this is the moment for it.
static __force_inline void _main_offset_sample(void) {

    uint32_t brake_us = _cut_brake_us;

    if (brake_us == 0 || _cut_offset_taken || !_main_ready() || gpio_get(MAIN_ENABLE)) {
        return;
    }

    uint32_t since = time_us_32() - brake_us;

    if (since < MAIN_OFFSET_FROM_US || since > MAIN_OFFSET_UNTIL_US) {
        return;
    }

    _cut_offset_taken = true;

    _adc_select(MAIN_CS_ADC_CHANNEL);
    (void)_adc_convert();               // discarded: the input settles after the channel change
    uint16_t raw = _adc_convert();
    _adc_select(SVC_CS_ADC_CHANNEL);
    (void)_adc_convert();               // discarded: the service reading that follows sees its own channel settled

    _win_main_off_sum += raw;
    _win_main_off_samples++;
}

#else

static __force_inline void _main_offset_sample(void) {}

#endif

#if MAIN_CS_SHUNT_AMP

// The offset as Core 1 knows it, in ADC millivolts, and how many readings made it (0 = none yet:
// the datasheet's typical value is in use until the main track has run through a cutout).
// Core 1 only: RP2350DccDriver_current_take_window() updates it and
// RP2350DccDriver_main_current_ma() uses it, both from loop1().
#define MAIN_OFFSET_SLACK_MV   100              // a reading above the datasheet's VOFF max plus this is not an offset: dropped
#define MAIN_OFFSET_ALPHA      (1.0f / 16.0f)   // per window that brought readings (a window is ~5 ms)

static float    _main_off_mv = (float) MAIN_VOFF_TYP_MV;
static uint32_t _main_off_n = 0;
static uint32_t _main_off_dropped = 0;

static void _main_offset_update(uint32_t sum_raw, uint32_t n) {

    float mv = ((float) sum_raw / (float) n) * (ADC_REF_MV / ADC_MAX_COUNTS);

    if (mv > (float) (MAIN_VOFF_MAX_MV + MAIN_OFFSET_SLACK_MV)) {

        _main_off_dropped += n;
        return;

    }

    if (_main_off_n == 0) {
        _main_off_mv = mv;
    } else {
        _main_off_mv += (mv - _main_off_mv) * MAIN_OFFSET_ALPHA;
    }

    _main_off_n += n;
}

#endif /* MAIN_CS_SHUNT_AMP */

#if defined(CS_COMPILE_DIAGNOSTICS)

// `msample off` (console) turns the main track's readings off -- and with them the main
// track's short circuit protection, which then never sees a sample -- so the rest of the
// firmware can be compared with and without them. On at every boot.
static volatile bool _main_sampling = true;

// What the main track reading costs the tick (the ADC part only), for the console's `timing`.
static volatile uint32_t _t_sample_n = 0;
static volatile uint32_t _t_sample_sum = 0;
static volatile uint32_t _t_sample_max = 0;

static __force_inline bool _diag_main_sampling(void) {

    return _main_sampling;
}

static __force_inline uint32_t _diag_sample_begin(void) {

    return time_us_32();
}

static __force_inline void _diag_sample_end(uint32_t s0) {

    uint32_t cost = time_us_32() - s0;

    _t_sample_n++;
    _t_sample_sum += cost;

    if (cost > _t_sample_max) {
        _t_sample_max = cost;
    }
}

#else /* a normal build: the main track is always measured, and nothing times it */

static __force_inline bool _diag_main_sampling(void) {

    return true;
}

static __force_inline uint32_t _diag_sample_begin(void) {

    return 0;
}

static __force_inline void _diag_sample_end(uint32_t s0) {

    (void)s0;
}

#endif /* CS_COMPILE_DIAGNOSTICS */

// ISR, one tick in MAIN_SAMPLE_EVERY_TICKS, before the service reading.
static void __not_in_flash_func(_monitor_sample_main_and_faults)(void) {

    if (_svc_powered) {

        _win_svc_fault_checks++;

        if (!gpio_get(SVC_nFAULT)) {
            _win_svc_fault_low++;
        }
    }

#if defined(DCC_COMPILE_RAILCOM)
    // The RailCom cutout's timing is counted in single microseconds -- begin_cutout, the two
    // windows and end_cutout are one-shot callbacks that share this interrupt's alarm, so a tick
    // that runs long delays them -- and the cutout is armed one tick BEFORE it begins. No extra
    // conversions while any part of it is pending (state != IDLE); the cutout is the one part
    // of the packet cycle where a main track reading would mean nothing anyway. The exception:
    // on a DRV8701E board one reading of the shunt amplifier's offset, in the stretch of Channel
    // 2's window where no callback is due (see _main_offset_sample() above).
    if (DccConfig_railcom_cutout_is_active()) {
        _main_offset_sample();
        return;
    }
#endif

    if (_main_ready() && _diag_main_sampling() && gpio_get(MAIN_ENABLE)) {

        uint32_t s0 = _diag_sample_begin();

        _adc_select(MAIN_CS_ADC_CHANNEL);
        (void)_adc_convert();               // discarded: the input settles after the channel change
        uint16_t raw = _adc_convert();

        _win_main_samples++;
        _win_main_sum += raw;

        if (raw > _win_main_peak) {
            _win_main_peak = raw;
        }

        if (!gpio_get(MAIN_nFAULT)) {
            _win_main_fault_low++;
        }

        _adc_select(SVC_CS_ADC_CHANNEL);
        (void)_adc_convert();               // discarded: hands the service reading an input that has settled on its own channel

        _diag_sample_end(s0);
    }
}

uint16_t __not_in_flash_func(RP2350DccDriver_svc_current_sense_read)(void) {

    if (++_win_tick >= MAIN_SAMPLE_EVERY_TICKS) {
        _win_tick = 0;
        _monitor_sample_main_and_faults();
    }

    _adc_select(SVC_CS_ADC_CHANNEL);
    uint16_t raw = _adc_convert();

#if CS_HAS_VM_SENSE
    // Alt v2: while SVC_nSLEEP is low, U120 connects GP28 to the supply divider, not to the service
    // track's current sense. The pin's output latch says which (read directly: no call, this runs
    // from RAM). The ACK tracker is held at 0 mA meanwhile -- what a sleeping driver reads on the
    // other boards -- so it starts from the same place when the programming track powers up.
    if (!(sio_hw->gpio_out & (1ul << SVC_nSLEEP))) {

        _win_vm_samples++;
        _win_vm_sum += raw;
        _svc_baseline_ma = 0.0f;
        _svc_hold_ticks = 0;
        return 0;

    }
#endif

    if (_svc_powered) {

        _win_svc_samples++;
        _win_svc_sum += raw;

        if (raw > _win_svc_peak) {
            _win_svc_peak = raw;
        }
    }

    float mv = (float)raw * (ADC_REF_MV / ADC_MAX_COUNTS);
    float ma = mv / SVC_CS_MV_PER_MA;

    if (_svc_baseline_ma < 0.0f) {
        _svc_baseline_ma = ma;
        return 0;
    }

    float delta = ma - _svc_baseline_ma;

    if (delta < SVC_BASELINE_FREEZE_MA) {
        // Idle (or below baseline): track slowly.
        _svc_baseline_ma += (ma - _svc_baseline_ma) * SVC_BASELINE_SLOW_ALPHA;
        _svc_hold_ticks = 0;
    } else if (_svc_hold_ticks < SVC_BASELINE_HOLD_TICKS) {
        // Candidate ACK: hold the baseline still.
        _svc_hold_ticks++;
    } else {
        // Elevated far longer than an ACK can be: new operating point, relearn.
        _svc_baseline_ma += (ma - _svc_baseline_ma) * SVC_BASELINE_FAST_ALPHA;
    }

    if (delta < 0.0f) {
        delta = 0.0f;
    }
    if (delta > 65535.0f) {
        delta = 65535.0f;
    }

    return (uint16_t)(delta + 0.5f);
}

// Exposed for bench diagnostics only (not used by the library).
float RP2350DccDriver_svc_current_baseline_ma(void) {
    return _svc_baseline_ma < 0.0f ? 0.0f : _svc_baseline_ma;
}

void __not_in_flash_func(RP2350DccDriver_current_take_window)(rp2350_current_window_t *out) {

    // Interrupts off on this core, so the 58us ISR cannot add to the accumulators between
    // the copy and the clear. This is the same core the ISR runs on (Core 1); Core 0 never
    // calls this. From RAM: from flash, this section held a tick up 7-13 us every 5 ms when the
    // flash cache had lost it (alt_v2_bringup.md B9, 2026-11-01).
    uint32_t irq = save_and_disable_interrupts();

    out->main_samples = _win_main_samples;
    out->main_sum_raw = _win_main_sum;
    out->main_peak_raw = _win_main_peak;
    out->main_fault_low = _win_main_fault_low;
#if MAIN_FAULT_CHOP_EDGES
    out->main_fault_edges = _fault_edges_take();
#else
    out->main_fault_edges = 0;
#endif
    out->svc_samples = _win_svc_samples;
    out->svc_sum_raw = _win_svc_sum;
    out->svc_peak_raw = _win_svc_peak;
    out->svc_fault_checks = _win_svc_fault_checks;
    out->svc_fault_low = _win_svc_fault_low;
    out->main_off_samples = _win_main_off_samples;
    out->main_off_sum_raw = _win_main_off_sum;
    out->vm_samples = _win_vm_samples;
    out->vm_sum_raw = _win_vm_sum;

    _win_main_samples = 0;
    _win_main_sum = 0;
    _win_main_peak = 0;
    _win_main_fault_low = 0;
    _win_svc_samples = 0;
    _win_svc_sum = 0;
    _win_svc_peak = 0;
    _win_svc_fault_checks = 0;
    _win_svc_fault_low = 0;
    _win_main_off_samples = 0;
    _win_main_off_sum = 0;
    _win_vm_samples = 0;
    _win_vm_sum = 0;

    uint32_t now = time_us_32();
    out->window_us = now - _win_start_us;
    _win_start_us = now;

    restore_interrupts(irq);

#if MAIN_CS_SHUNT_AMP
    if (out->main_off_samples > 0) {
        _main_offset_update(out->main_off_sum_raw, out->main_off_samples);
    }
#endif
}

#if defined(CS_COMPILE_DIAGNOSTICS)

void RP2350DccDriver_set_main_sampling(bool on) {

    _main_sampling = on;
}

bool RP2350DccDriver_main_sampling(void) {

    return _main_sampling;
}

void RP2350DccDriver_timing_clear(void) {

    uint32_t irq = save_and_disable_interrupts();

    _t_ticks = 0;
    _t_late_count = 0;
    _t_dur_max = 0;
    _t_jit_min = 0;
    _t_jit_max = 0;
    _t_sample_n = 0;
    _t_sample_sum = 0;
    _t_sample_max = 0;

    for (uint8_t i = 0; i < 6; i++) {
        _t_dur_hist[i] = 0;
    }
    for (uint8_t i = 0; i < 5; i++) {
        _t_jit_hist[i] = 0;
    }

#if defined(DCC_COMPILE_RAILCOM)
    _rc_cutouts = 0;
    _rc_unread = 0;
    _rc_lag_max = 0;
    _rc_lag_over_3ms = 0;
    _rc_lag_over_6ms = 0;
    _rc_flushed_bytes = 0;

    for (uint8_t i = 0; i < 5; i++) {
        _rc_lat_max[i] = 0;
        _rc_lat_over_10[i] = 0;
    }
#endif

    restore_interrupts(irq);
}

void RP2350DccDriver_timing_print(void) {

    t_late_t late[T_LATE_KEEP];
    uint32_t late_irq = save_and_disable_interrupts();
    uint32_t late_count = _t_late_count;
    memcpy(late, _t_late, sizeof(late));
    restore_interrupts(late_irq);

    uint32_t irq = save_and_disable_interrupts();

    uint32_t ticks = _t_ticks;
    uint32_t dur_max = _t_dur_max;
    uint32_t dur[6];
    uint32_t jit[5];
    int32_t jit_min = _t_jit_min;
    int32_t jit_max = _t_jit_max;
    uint32_t sample_n = _t_sample_n;
    uint32_t sample_sum = _t_sample_sum;
    uint32_t sample_max = _t_sample_max;

    for (uint8_t i = 0; i < 6; i++) {
        dur[i] = _t_dur_hist[i];
    }
    for (uint8_t i = 0; i < 5; i++) {
        jit[i] = _t_jit_hist[i];
    }

    restore_interrupts(irq);

    Console.print(F("DCC tick interrupt, every "));
    Console.print(_dcc_period_usec);
    Console.print(F(" us: "));
    Console.print(ticks);
    Console.println(F(" ticks measured"));

    Console.print(F("  how long it ran (us), ticks in each range:  <10: "));
    Console.print(dur[0]);
    Console.print(F("   <20: "));
    Console.print(dur[1]);
    Console.print(F("   <30: "));
    Console.print(dur[2]);
    Console.print(F("   <40: "));
    Console.print(dur[3]);
    Console.print(F("   <58: "));
    Console.print(dur[4]);
    Console.print(F("   58 or more: "));
    Console.print(dur[5]);
    Console.print(F("   longest: "));
    Console.print(dur_max);
    Console.println(F(" us"));

    Console.print(F("  start of each tick vs the 58 us grid (DCC edge jitter, NMRA allows 3), ticks off by  <=1: "));
    Console.print(jit[0]);
    Console.print(F("   <=3: "));
    Console.print(jit[1]);
    Console.print(F("   <=6: "));
    Console.print(jit[2]);
    Console.print(F("   <=12: "));
    Console.print(jit[3]);
    Console.print(F("   more: "));
    Console.print(jit[4]);
    Console.print(F("   worst early "));
    Console.print(-jit_min);
    Console.print(F(" / late "));
    Console.print(jit_max);
    Console.println(F(" us"));

    Console.print(F("  main track current reading (part of the tick, only 1 tick in 5 and only while sampling is on: "));
    Console.print(_main_sampling ? F("ON") : F("OFF"));
    Console.print(F("): "));
    Console.print(sample_n);
    Console.print(F(" readings, average "));
    Console.print(sample_n ? (sample_sum * 10UL / sample_n) / 10.0f : 0.0f, 1);
    Console.print(F(" us, longest "));
    Console.print(sample_max);
    Console.println(F(" us"));

    uint32_t late_shown = late_count < T_LATE_KEEP ? late_count : T_LATE_KEEP;

    Console.print(F("  ticks 1 us or more late: "));
    Console.print(late_count);
    Console.print(F(", the last "));
    Console.print(late_shown);
    Console.print(F(" (for the addresses: this function is at 0x"));
    Console.print((uint32_t)&RP2350DccDriver_timing_print, HEX);
    Console.println(F("):"));

    for (uint32_t i = 0; i < late_shown; i++) {
        const t_late_t *entry = &late[(late_count - late_shown + i) % T_LATE_KEEP];
        Console.print(F("    "));
        Console.print(entry->late_us);
        Console.print(F(" us late, at 0x"));
        Console.print(entry->pc, HEX);
        Console.print(F(", lr 0x"));
        Console.println(entry->lr, HEX);
    }
}

#endif /* CS_COMPILE_DIAGNOSTICS */

static volatile uint16_t _main_cal = RP2350DCC_MAIN_CAL_ONE;   // see the header

bool RP2350DccDriver_set_main_current_cal(uint16_t per10k) {

    if (per10k == 0) {
        per10k = RP2350DCC_MAIN_CAL_ONE;
    }

    if (per10k < RP2350DCC_MAIN_CAL_MIN || per10k > RP2350DCC_MAIN_CAL_MAX) {
        return false;
    }

    _main_cal = per10k;
    return true;
}

uint16_t RP2350DccDriver_main_current_cal(void) {

    return _main_cal;
}

uint32_t RP2350DccDriver_main_braked_us(void) {

    return _braked_us_total;
}

uint32_t RP2350DccDriver_main_current_ma(uint16_t raw) {

    float mv = (float)raw * (ADC_REF_MV / ADC_MAX_COUNTS);

#if MAIN_CS_SHUNT_AMP
    mv -= _main_off_mv;             // the DRV8701E's amplifier offset, as measured in the cutouts

    if (mv <= 0.0f) {
        return 0;
    }
#endif

    // The gain only: the offset above is the sensor's, measured, not a tolerance. This hardware's
    // typical scaling (CommandStationTrackHw.h), then this board's own refinement (`mcal`).
    return (uint32_t)(mv * ((float) MAIN_CS_TYPICAL_PER10K / (float) RP2350DCC_MAIN_CAL_ONE)
                         * ((float) _main_cal / (float) RP2350DCC_MAIN_CAL_ONE) / MAIN_CS_MV_PER_MA + 0.5f);
}

bool RP2350DccDriver_main_cs_offset(float *mv_out, uint32_t *readings_out, uint32_t *dropped_out) {

#if MAIN_CS_SHUNT_AMP
    if (mv_out) {
        *mv_out = _main_off_mv;
    }
    if (readings_out) {
        *readings_out = _main_off_n;
    }
    if (dropped_out) {
        *dropped_out = _main_off_dropped;
    }

    return true;
#else
    (void)mv_out;
    (void)readings_out;
    (void)dropped_out;

    return false;
#endif
}

uint32_t RP2350DccDriver_svc_current_ma(uint16_t raw) {

    return (uint32_t)((float)raw * (ADC_REF_MV / ADC_MAX_COUNTS) / SVC_CS_MV_PER_MA + 0.5f);
}

uint32_t RP2350DccDriver_vm_mv(uint32_t sum_raw, uint32_t n) {

#if CS_HAS_VM_SENSE
    if (n == 0) {
        return 0;
    }

    float adc_mv = ((float)sum_raw / (float)n) * (ADC_REF_MV / ADC_MAX_COUNTS);

    return (uint32_t)(adc_mv * ((float)(VM_SENSE_R_TOP_OHMS + VM_SENSE_R_BOT_OHMS) / (float)VM_SENSE_R_BOT_OHMS) + 0.5f);
#else
    (void)sum_raw;
    (void)n;
    return 0;
#endif
}

// --------------------------------------------
//  One-time GPIO setup
// --------------------------------------------
void RP2350DccDriver_initialize(void) {

    // Main track: PHASE/ENABLE/nSLEEP outputs, nFAULT input with pull-up
    // (DRV8874 nFAULT is open-drain, active low).
    gpio_init(MAIN_PHASE);
    gpio_set_dir(MAIN_PHASE, GPIO_OUT);
    gpio_put(MAIN_PHASE, 0);

    gpio_init(MAIN_ENABLE);
    gpio_set_dir(MAIN_ENABLE, GPIO_OUT);
    gpio_put(MAIN_ENABLE, 1);  // bridge enabled; pulled low per-packet by
                               // RP2350DccDriver_railcom_begin_cutout() (Phase 3)

    gpio_init(MAIN_nSLEEP);
    gpio_set_dir(MAIN_nSLEEP, GPIO_OUT);
    gpio_put(MAIN_nSLEEP, 0);  // power off at boot — safe default

    gpio_init(MAIN_nFAULT);
    gpio_set_dir(MAIN_nFAULT, GPIO_IN);
    gpio_pull_up(MAIN_nFAULT);
#if MAIN_FAULT_CHOP_EDGES
    _fault_edges_init();               // the pin's function becomes PWM: its falling edges are counted
#endif

    // Service track: same shape, also idle (nSLEEP low) at boot.
    gpio_init(SVC_PHASE);
    gpio_set_dir(SVC_PHASE, GPIO_OUT);
    gpio_put(SVC_PHASE, 0);

    gpio_init(SVC_ENABLE);
    gpio_set_dir(SVC_ENABLE, GPIO_OUT);
    gpio_put(SVC_ENABLE, 1);

    gpio_init(SVC_nSLEEP);
    gpio_set_dir(SVC_nSLEEP, GPIO_OUT);
    gpio_put(SVC_nSLEEP, 0);

    gpio_init(SVC_nFAULT);
    gpio_set_dir(SVC_nFAULT, GPIO_IN);
    gpio_pull_up(SVC_nFAULT);

    // Current sense (ADC), both tracks. adc_init() powers up the ADC peripheral globally;
    // each channel then needs only its own adc_gpio_init(). The service channel is read every
    // 58us tick for the ACK detection, the main channel every fifth tick by the current
    // monitor (Phase 5) -- both from RP2350DccDriver_svc_current_sense_read().
    adc_init();
    adc_gpio_init(SVC_CS_PIN);
    adc_gpio_init(MAIN_CS_PIN);

    // No dedicated indicator LEDs — status shows on the future IO1 display
    // instead (see BoardSettings.h / pin_map_and_interfaces.md). Fault/power/
    // RailCom-activity state Phase 5 was going to drive onto LEDs now feeds
    // the display's status area when Phase 7 exists.

#if defined(DCC_COMPILE_RAILCOM)
    // RailCom UART (Phase 3): 250kbit/s per NMRA S-9.3.2 — see
    // command_station_design.md's RailCom detector front end section.
    // setRX() must come before begin() (Arduino-Pico's SerialUART pin-remap
    // convention, same pattern already used for SPI1 remapping elsewhere in
    // this node family — see pin_map_and_interfaces.md).
    // 2026-09-21: polling mode too, also before begin(): no UART interrupt, no software queue.
    // SerialUART only configures the pin and the peripheral here; the cutout code reads the
    // hardware receive FIFO directly (see the RailCom UART reception comment above the ring),
    // because SerialUART's own read path is far too slow to call from the cutout timer. The
    // receiver runs continuously and is emptied once per cutout, in begin_cutout().
    RAILCOM_UART.setPollingMode(true);
    RAILCOM_UART.setRX(RAILCOM_RX_PIN);
    RAILCOM_UART.begin(250000);

    // begin() enabled the UART behind RAILCOM_UART. If RAILCOM_UART_HW (BoardSettings.h) is not that
    // peripheral it is not enabled, nothing would ever arrive, and `rcstats` / `timing` say so.
    _rc_uart_ok = (uart_get_hw(RAILCOM_UART_HW)->cr & UART_UARTCR_UARTEN_BITS) != 0;

#endif /* DCC_COMPILE_RAILCOM */

    _dcc_timer_active = false;

    // Claimed once here rather than lazily: unlike the alarm pool above
    // (which naturally self-initializes on Core 1 the first time a timer
    // starts), lock()/unlock() have no equivalent "first use" moment to hang
    // this off, and Phase 4's Core 0 code should find the lock already fully
    // set up the moment it can possibly call it.
    _shared_spin_lock = spin_lock_init(spin_lock_claim_unused(true));
    for (uint core = 0; core < NUM_CORES; core++) {
        _lock_depth[core] = 0;
    }
}
