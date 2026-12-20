/*
 * callbacks_watchdog.h -- hardware watchdog for LCC_RPiPico_CommandStation
 * (Phase 5c, 2026-09-21): resets the chip when either core stops running its loop, and makes the
 * station come back up with the main track off.
 *
 * ---- The hazard -------------------------------------------------------------------------
 * The DCC signal is made by a 58 us timer interrupt on Core 1. If Core 1's mainline (loop1: the
 * short circuit protection, the service-mode engine, the console) hangs, that interrupt keeps
 * repeating whatever packets the encoder last loaded -- possibly a speed packet -- so a
 * locomotive keeps running with nothing in charge and no short circuit protection. If Core 0's
 * mainline (LCC, CAN, EEPROM) hangs, nobody can reach the station over LCC any more: no
 * Emergency Off, no throttle. Either way the safe thing is to reset the chip. (A train node
 * already stops its own locomotive when its throttle's heartbeat is lost, but that is about the
 * throttle vanishing, not about the station itself hanging.)
 *
 * ---- How --------------------------------------------------------------------------------
 * The RP2350's watchdog counts down and resets the chip when it reaches zero. Each core counts
 * the turns of its own loop (a heartbeat). Core 1 feeds the watchdog -- at most every 100 ms --
 * only when Core 0's heartbeat has moved since the last feed; that Core 1 itself is running is
 * what executing the feeding code proves. So the chip is reset CS_WATCHDOG_TIMEOUT_MS
 * (BoardSettings.h, 3 s) after the last time both cores were seen running, and a core can be
 * away from its loop for a little under that without harm. The longest legitimate absences are
 * a USB serial write that blocks up to a second when the host stops reading (arduino-pico's
 * SerialUSB::write) and an EEPROM write of about 10 ms; nothing else in the sketch waits.
 * The watchdog is armed when both cores have started their loops, not before (setup() alone
 * takes over two seconds), and never disarmed.
 *
 * ---- What a reset does ------------------------------------------------------------------
 * Every pin goes back to an input, and the pull-downs on the drivers' inputs (MAIN_PHASE,
 * MAIN_ENABLE, MAIN_nSLEEP on the v1C board, command_station_design.md) keep the drivers asleep:
 * the track is dead the moment the chip resets. The station then boots as usual, with one
 * difference: after a watchdog reset the MAIN TRACK IS NOT POWERED and an Emergency Off is
 * announced on the LCC bus -- a trip in the sense of callbacks_power.h ("stay off"): the hold
 * lifts when the layout asks for power again, JMRI's power button. A hung station is a fault
 * somebody should look at before the layout is energised again, and coming straight back up
 * would turn a repeating hang into a track that flashes on and off. The programming track is
 * powered as always at boot: it carries no operating locomotive.
 *
 * A DELIBERATE reboot (rp2040.reboot(): Reset Control, the LCC reboot request, the node ID
 * provisioning) is not a watchdog reset. The SDK stamps its own watchdog timeouts in watchdog
 * scratch register 4 (watchdog_enable), and watchdog_enable_caused_reboot() tells them from
 * watchdog_reboot(), which clears it. A power-on, the reset button and an upload are not
 * watchdog resets either.
 *
 * ---- Which core -------------------------------------------------------------------------
 * Each core also watches the other's heartbeat, only to leave a note for the boot report: when
 * the other core has not moved for a third of the timeout, it writes "core N stalled" into
 * watchdog scratch register 0 (registers 0-3 are the application's, and survive the watchdog's
 * reset) and takes the note back if that core moves on again. No note after a watchdog reset
 * means the core that feeds the watchdog (Core 1) stopped itself, or both did.
 *
 * ---- Console (Core 1's serial console) --------------------------------------------------
 *   wdt          state: armed or not, time left, heartbeats, what the last reset was
 *   wdt hang1    stops Core 1's loop ON PURPOSE. The DCC tick keeps running -- a locomotive
 *                that was moving keeps moving -- which is the hazard itself; about three
 *                seconds later the watchdog resets the board and the main track stays off
 *   wdt hang0    stops Core 0's loop on purpose (LCC goes silent; the DCC signal and the
 *                console keep running until the reset)
 * These are the bench test of the whole feature, in every build: they do nothing unless typed.
 *
 * Not vendored/protected; this is CommandStation's own application code.
 */

#ifndef __CALLBACKS_WATCHDOG__
#define __CALLBACKS_WATCHDOG__

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    // Either core, from setup() / setup1() (before the loops start; both cores may ask, they read the
    // same registers and get the same answer): true when the previous reset was the watchdog timing
    // out. setup1() leaves the main track unpowered then, and callbacks_power registers the power
    // events as "off". The registers it reads are overwritten when the watchdog is armed, which
    // needs both loops to be running, so it always comes first.
    extern bool CallbacksWatchdog_boot_hold_off(void);

    // Core 0, once in setup() after the banner: says so loudly if the previous reset was the watchdog.
    extern void CallbacksWatchdog_print_boot_report(void);

    // Core 0: every loop() iteration, first thing. Counts the heartbeat and watches Core 1's.
    extern void CallbacksWatchdog_core0_tick(void);

    // Core 1: every loop1() iteration, first thing. Counts the heartbeat, arms and feeds the
    // watchdog while Core 0 keeps running, and watches Core 0's heartbeat.
    extern void CallbacksWatchdog_core1_tick(void);

    // Core 1 (serial console). `wdt`, and `wdt hang0|hang1`. Hanging Core 1 does not return.
    extern void CallbacksWatchdog_print_status(void);
    extern void CallbacksWatchdog_hang_core(uint8_t core);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_WATCHDOG__ */
