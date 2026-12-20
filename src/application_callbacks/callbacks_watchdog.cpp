/*
 * callbacks_watchdog.cpp -- hardware watchdog and the boot report of a watchdog reset.
 * See callbacks_watchdog.h for the design and the reasons for it.
 */

#include "callbacks_watchdog.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#include "Arduino.h"

#include <hardware/timer.h>
#include <hardware/watchdog.h>
#include <hardware/structs/watchdog.h>

#include "../../BoardSettings.h"   // CS_WATCHDOG_TIMEOUT_MS

static_assert(CS_WATCHDOG_TIMEOUT_MS == 0 || (CS_WATCHDOG_TIMEOUT_MS >= 1500 && CS_WATCHDOG_TIMEOUT_MS <= 8000),
              "CS_WATCHDOG_TIMEOUT_MS: 0 (no watchdog) or 1500-8000 ms -- a USB serial write can stall a core for a second, and 8 s is the longest the RP2040 family allows");

#define WD_CHECK_PERIOD_US   25000UL                                            // how often each core looks at the other's heartbeat
#define WD_FEED_PERIOD_US    100000UL                                           // the feeding core feeds no more often than this
#define WD_NOTE_AFTER_US     ((uint32_t) CS_WATCHDOG_TIMEOUT_MS * 1000UL / 3UL) // a core away this long is noted as stalled

// Watchdog scratch register 0 holds the note "a core stalled" (registers 0-3 are the application's and
// survive the watchdog's reset; the SDK keeps 4-7). The upper half is a magic number, so a register that
// holds anything else -- a power-on, an old image -- never reads as a note.
#define WD_NOTE_MAGIC        0xC5570000UL
#define WD_NOTE_MAGIC_MASK   0xFFFF0000UL
#define WD_NOTE_CORE0        0x1UL      // Core 0 had stopped (Core 1 writes this)
#define WD_NOTE_CORE1        0x2UL      // Core 1 had stopped (Core 0 writes this)

// ---- The heartbeats: each core writes its own, and only that one ---------------------------------
static volatile uint32_t _hb0 = 0;
static volatile uint32_t _hb1 = 0;

static volatile bool _hang0_requested = false;   // Core 1's console asks, Core 0's loop obeys

// ---- The previous reset ------------------------------------------------------------------------
// Worked out from registers that nothing changes until the watchdog is armed (which needs both cores to be
// past setup), so both cores can do it independently, as the first thing they do, and get the same answer.
static volatile bool _boot_done = false;
static bool _boot_timeout = false;        // the watchdog timed out (not a deliberate reboot, not a power-on)
static uint8_t _boot_note_mask = 0;       // WD_NOTE_* bits the note held; 0 = no note

static void _boot_evaluate(void) {

    if (_boot_done) {

        return;

    }

    uint32_t note = watchdog_hw->scratch[0];

    _boot_timeout = watchdog_caused_reboot() && watchdog_enable_caused_reboot();
    _boot_note_mask = ((note & WD_NOTE_MAGIC_MASK) == WD_NOTE_MAGIC) ? (uint8_t) (note & (WD_NOTE_CORE0 | WD_NOTE_CORE1)) : 0;
    _boot_done = true;
}

bool CallbacksWatchdog_boot_hold_off(void) {

    _boot_evaluate();

    return _boot_timeout;
}

void CallbacksWatchdog_print_boot_report(void) {

    _boot_evaluate();

    if (!_boot_timeout) {

        return;

    }

    Console.println(F("*** THE PREVIOUS RESET WAS THE WATCHDOG: a core stopped running its loop for longer than the watchdog allows."));

    if (_boot_note_mask & WD_NOTE_CORE1) {

        Console.println(F("    Core 1 (the DCC engine, the short circuit protection and this console) had stopped."));

    }

    if (_boot_note_mask & WD_NOTE_CORE0) {

        Console.println(F("    Core 0 (LCC, CAN and the EEPROM) had stopped."));

    }

    if (_boot_note_mask == 0) {

        Console.println(F("    No note was left about which core, so the one that feeds the watchdog (Core 1) stopped itself, or both did."));

    }

    Console.println(F("    The reset put the track drivers to sleep. The MAIN TRACK STAYS OFF and an Emergency Off is announced on the LCC bus:"));
    Console.println(F("    switch power on again from JMRI when you have looked into it. The programming track is powered as usual."));
    Console.println();
}

#if CS_WATCHDOG_TIMEOUT_MS > 0

// ---- Core 1: feeds the watchdog while Core 0 keeps running ---------------------------------------
static volatile bool _armed = false;
static volatile uint32_t _last_feed_us = 0;
static volatile uint32_t _c0_last_progress_us = 0;   // Core 1's view of Core 0 (the status shows it)
static uint32_t _c1_last_check_us = 0;
static uint32_t _c1_seen_hb0 = 0;
static bool _c1_noted = false;                       // this core has written "core 0 stalled"

// ---- Core 0: only watches Core 1's heartbeat, for the note --------------------------------------
static uint32_t _c0_last_check_us = 0;
static uint32_t _c0_seen_hb1 = 0;
static uint32_t _c1_last_progress_us = 0;
static bool _c0_noted = false;                       // this core has written "core 1 stalled"

static void _arm(void) {

    // The previous reset's traces must be read before this overwrites them (watchdog_enable stamps
    // scratch register 4), and the note is taken away so the next reset does not read this one's.
    _boot_evaluate();
    watchdog_hw->scratch[0] = 0;

    watchdog_enable(CS_WATCHDOG_TIMEOUT_MS, true);
    _armed = true;

    Console.print(F("Watchdog armed: both cores' loops are running; the board resets if either stays away for "));
    Console.print((uint32_t) CS_WATCHDOG_TIMEOUT_MS);
    Console.println(F(" ms ('wdt' shows its state)"));
}

#endif /* CS_WATCHDOG_TIMEOUT_MS > 0 */

void CallbacksWatchdog_core0_tick(void) {

    _hb0++;

    if (_hang0_requested) {

        for (;;) {

            tight_loop_contents();   // `wdt hang0`: this core's loop stops here, on purpose

        }

    }

#if CS_WATCHDOG_TIMEOUT_MS > 0

    uint32_t now = time_us_32();

    if ((uint32_t) (now - _c0_last_check_us) < WD_CHECK_PERIOD_US) {

        return;

    }

    _c0_last_check_us = now;

    uint32_t h1 = _hb1;

    if (h1 == 0) {

        return;   // Core 1 has not reached its loop yet

    }

    if (h1 != _c0_seen_hb1) {

        _c0_seen_hb1 = h1;
        _c1_last_progress_us = now;

        if (_c0_noted) {

            hw_clear_bits(&watchdog_hw->scratch[0], WD_NOTE_CORE1);   // it moved on: take the note back
            _c0_noted = false;

        }

        return;

    }

    if (!_c0_noted && (uint32_t) (now - _c1_last_progress_us) >= WD_NOTE_AFTER_US) {

        hw_set_bits(&watchdog_hw->scratch[0], WD_NOTE_MAGIC | WD_NOTE_CORE1);
        _c0_noted = true;

    }

#endif /* CS_WATCHDOG_TIMEOUT_MS > 0 */
}

void CallbacksWatchdog_core1_tick(void) {

    _hb1++;

#if CS_WATCHDOG_TIMEOUT_MS > 0

    uint32_t now = time_us_32();

    if ((uint32_t) (now - _c1_last_check_us) < WD_CHECK_PERIOD_US) {

        return;

    }

    _c1_last_check_us = now;

    uint32_t h0 = _hb0;

    if (h0 == 0) {

        return;   // Core 0 is still in setup(): nothing to judge, nothing to arm yet

    }

    if (h0 != _c1_seen_hb0) {

        // Core 0 has run its loop since the last look, and this core is running: feed.
        _c1_seen_hb0 = h0;
        _c0_last_progress_us = now;

        if (_c1_noted) {

            hw_clear_bits(&watchdog_hw->scratch[0], WD_NOTE_CORE0);   // it moved on: take the note back
            _c1_noted = false;

        }

        if (!_armed) {

            _arm();
            _last_feed_us = now;

        } else if ((uint32_t) (now - _last_feed_us) >= WD_FEED_PERIOD_US) {

            watchdog_update();
            _last_feed_us = now;

        }

        return;

    }

    // Core 0 has not moved since the last look, so the watchdog is NOT fed. Once it has been away for a
    // while, leave a note saying which core it was: the reset will come in the time that is left.
    if (!_c1_noted && (uint32_t) (now - _c0_last_progress_us) >= WD_NOTE_AFTER_US) {

        hw_set_bits(&watchdog_hw->scratch[0], WD_NOTE_MAGIC | WD_NOTE_CORE0);
        _c1_noted = true;

    }

#endif /* CS_WATCHDOG_TIMEOUT_MS > 0 */
}

void CallbacksWatchdog_print_status(void) {

    _boot_evaluate();

    Console.print(F("Watchdog: "));

#if CS_WATCHDOG_TIMEOUT_MS > 0

    Console.print(_armed ? F("armed") : F("not armed yet (it waits for both cores' loops to run)"));
    Console.print(F(", timeout "));
    Console.print((uint32_t) CS_WATCHDOG_TIMEOUT_MS);
    Console.print(F(" ms"));

    if (_armed) {

        Console.print(F("; "));
        Console.print(watchdog_get_time_remaining_ms());
        Console.print(F(" ms left before a reset if nothing feeds it (fed about every 100 ms, so 2900-3000 is right)"));

    }

    Console.println();

#else

    Console.println(F("OFF (CS_WATCHDOG_TIMEOUT_MS is 0 in BoardSettings.h)"));

#endif

    Console.print(F("  heartbeats (turns of each core's loop): core 0 "));
    Console.print(_hb0);
    Console.print(F(", core 1 "));
    Console.println(_hb1);

#if CS_WATCHDOG_TIMEOUT_MS > 0

    if (_armed) {

        uint32_t now = time_us_32();

        Console.print(F("  last feed "));
        Console.print((uint32_t) (now - _last_feed_us) / 1000UL);
        Console.print(F(" ms ago; core 0 last seen running "));
        Console.print((uint32_t) (now - _c0_last_progress_us) / 1000UL);
        Console.println(F(" ms ago"));

    }

#endif

    Console.print(F("  previous reset: "));

    if (_boot_timeout) {

        Console.print(F("THE WATCHDOG"));

        if (_boot_note_mask & WD_NOTE_CORE1) {

            Console.print(F(" (core 1 had stopped)"));

        } else if (_boot_note_mask & WD_NOTE_CORE0) {

            Console.print(F(" (core 0 had stopped)"));

        } else {

            Console.print(F(" (no note: the feeding core, core 1, stopped itself, or both did)"));

        }

        Console.println(F("; the main track was held off until the layout asked for power"));

    } else {

        Console.println(F("not the watchdog (a power-on, the reset button, an upload or a deliberate reboot)"));

    }

    Console.println(F("  'wdt hang1' / 'wdt hang0' stop a core's loop on purpose, to test all this: the board should reset within about the timeout"));
    Console.println(F("  and come back with the main track OFF (JMRI's power button switches it on again)"));
}

void CallbacksWatchdog_hang_core(uint8_t core) {

    if (core == 0) {

        Console.println(F("  Core 0's loop stops now: LCC, CAN and the EEPROM go silent; the DCC signal and this console keep running."));
        Console.println(F("  The watchdog should reset the board within about its timeout."));
        _hang0_requested = true;

        return;

    }

    Console.println(F("  Core 1's loop stops NOW: the DCC tick keeps repeating the last packets (a locomotive that is moving keeps moving),"));
    Console.println(F("  the short circuit protection and this console stop. The watchdog should reset the board within about its timeout;"));
    Console.println(F("  the main track then stays OFF and an Emergency Off is announced."));
    Console.flush();

    for (;;) {

        tight_loop_contents();   // this core's loop stops here, on purpose

    }
}
