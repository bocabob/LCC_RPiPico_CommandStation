/*
 * StatusDisplay.h -- the Phase 7 status display for LCC_RPiPico_CommandStation.
 * See StatusDisplay.cpp's header comment for the design; see work_plan.md's Phase 7 section
 * for the research trail (why this hardware, why TFT_eSPI_RA8876, the touch-probe re-init
 * requirement, the resolution mix-up between Turntable's two display combos).
 *
 * Scope, decided 2026-09-22 (the user): "Status + a simple control or two" -- read-only track
 * power/RailCom/programming/locomotive-count status, plus one touch control (track power
 * on/off). Since 2026-09-26 (Phase 12) that is the Status page, one of several: the pages and
 * the page bar are described in StatusDisplay.cpp's header comment and src/display/display_ui.h.
 *
 * Gated by STATUS_DISPLAY_ENABLED (BoardSettings.h) -- see that flag's own comment for why a
 * board built without a display populated needs to disable this outright, not just rely on
 * graceful failure.
 *
 * Not vendored/protected; this is CommandStation's own application code (patterned on
 * LCC_RPiPico_Turntable's UserInterface.cpp -- its screens are turntable-specific and were not
 * reused, but its setupDisplay() init sequence, its dirty-driven redraw philosophy and its
 * hotspot touch model were).
 */

#ifndef __STATUS_DISPLAY__
#define __STATUS_DISPLAY__

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    // Core 0. Call once from setup(), AFTER LCC node creation/the Callbacks*_initialize() calls
    // -- see StatusDisplay.cpp's header comment for the sequencing reasoning and its real limit
    // (STATUS_DISPLAY_ENABLED is the actual safety net, not this ordering by itself).
    extern void StatusDisplay_setup(void);

    // Core 0. Call every loop() iteration: polls touch, redraws whatever status changed since
    // the last call. Cheap when nothing changed and a no-op entirely if setup() never completed
    // (STATUS_DISPLAY_ENABLED off, or no display answered: headless, 2026-10-02).
    extern void StatusDisplay_run(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __STATUS_DISPLAY__ */
