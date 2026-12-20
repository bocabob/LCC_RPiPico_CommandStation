/*
 * callbacks_olcb.cpp -- OpenLCB lifecycle callback implementations for LCC_RPiPico_CommandStation.
 *
 * Phase 4 step 2 (2026-09-19): adapted from OpenLcbCLib's own BasicNode example. Both
 * callbacks were intentionally near-empty -- no display/LED status surface to drive yet
 * (Phase 7), and nothing needed 100ms-tick-driven housekeeping.
 * Phase 4 step 5 (2026-09-20): the 100ms tick now drives the deferred EEPROM write-back of
 * the remembered-locomotive list (LCC_NODE_STANDARD.md §7, "Deferred writes"). It is called
 * from OpenLcbConfig_run() on Core 0, in loop() context -- not from the timer interrupt --
 * so doing I2C there is fine.
 */

#include "callbacks_olcb.h"

#include "../config/config_mem_helper.h"

void CallbacksOlcb_initialize(void) {

    // Nothing to initialize yet.
}

void CallbacksOlcb_on_100ms_timer(void) {

    ConfigMemHelper_on_100ms_timer();
}
