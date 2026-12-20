/** @file dcc_user_config.h
 *  @brief User-editable project configuration for OpenDccCLib — this node.
 *
 *  Adapted from OpenDccCLib's templates/typical/dcc_user_config.h. Command
 *  station role on; RailCom is still off (Phase 3 will turn it on). Service
 *  track's base driver callbacks (power, pin toggle) are wired in
 *  rp2350_dcc_driver.cpp since the pins were already reserved in Phase 0, and
 *  as of 2026-08-20 the .ino now calls
 *  DccApplicationCommandStationServiceTrack_power_on() at boot too (bench
 *  bring-up, same as main track) — power_on() isn't gated by any of the
 *  DCC_COMPILE_SERVICE_MODE_* flags below, those only guard the CV
 *  read/write task functions, not basic idle-packet transmission.
 *
 *  DIRECT/PAGED/REGISTER service mode + task flags turned on 2026-08-26 for
 *  real-decoder CV read/write validation (svc_track_wiring.md checklist item
 *  4) — driven by a serial debug command interface in the .ino (Core 1),
 *  not real UI/LCC yet. ADDRESS mode left off — not needed for this
 *  validation pass, easy to add later the same way.
 *
 *  RailCom turned on 2026-08-26 (Phase 3) — the opto-isolated detector front
 *  end is built and validated on real hardware through the RP2350's UART RX
 *  pin (see work_plan.md/svc_track_wiring.md's Phase 3 entries), and the
 *  cutout-timing driver callbacks are now wired in rp2350_dcc_driver.cpp/the
 *  .ino. Still open: actual byte-level decode against a real RailCom
 *  decoder hasn't been validated yet — this only turns the mechanism on.
 *
 *  Re-enabled 2026-08-30 after being temporarily off for the second A/B
 *  test below. Root cause of the service-track ACK regression that
 *  prompted that test is now found and fixed: a partially-degraded DRV8874
 *  carrier (see project memory) — RailCom was never involved. Both A/B
 *  tests were negative, as this comment predicted once the theory was
 *  actually confirmed unrelated.
 */

#ifndef __DCC_USER_CONFIG__
#define __DCC_USER_CONFIG__

// =============================================================================
// Role Selection
// =============================================================================

#define DCC_COMPILE_COMMAND_STATION
// #define DCC_COMPILE_DECODER          // not applicable — command-station-only node, see architecture_decisions.md

// RailCom — turned on 2026-08-26 (Phase 3): the opto-isolated detector
// (command_station_design.md) is wired and validated on real hardware, and
// the cutout timer driver callbacks are wired in rp2350_dcc_driver.cpp.
// RESOLVED 2026-08-30: RailCom was never the cause of the service-track ACK
// regression that prompted two A/B tests here. Real causes (four of them --
// DRV8874 carrier degradation from the reflash cycle, zero CS filtering,
// an ACK threshold/dropout-tolerance tuned for a signal 6x too large, and
// no retry redundancy in the read/write task logic) are all found and
// fixed -- see work_plan.md's Phase 2 "ACK regression" entry for the full
// story. Back on for good.
#define DCC_COMPILE_RAILCOM

// =============================================================================
// Service Mode Selection — off for Phase 1, turn on in Phase 2.
// =============================================================================

#define DCC_COMPILE_SERVICE_MODE_DIRECT
#define DCC_COMPILE_SERVICE_MODE_PAGED
#define DCC_COMPILE_SERVICE_MODE_REGISTER
// #define DCC_COMPILE_SERVICE_MODE_ADDRESS

// =============================================================================
// Service Mode Task Selection — off for Phase 1, turn on in Phase 2.
// =============================================================================

#define DCC_COMPILE_SERVICE_MODE_TASK_DIRECT
#define DCC_COMPILE_SERVICE_MODE_TASK_PAGED
#define DCC_COMPILE_SERVICE_MODE_TASK_REGISTER
// #define DCC_COMPILE_SERVICE_MODE_TASK_ADDRESS
#define DCC_COMPILE_SERVICE_MODE_TASK_DETECT

// =============================================================================
// Command Station Buffer & Pool Sizes
// =============================================================================

#ifdef DCC_COMPILE_COMMAND_STATION

/** @brief Max concurrent active packets in the scheduler.
 *
 *  Phase 6 (2026-09-22): raised 16 -> 200 alongside USER_DEFINED_TRAIN_NODE_COUNT going to
 *  32 (openlcb_user_config.h). A locomotive can hold up to SIX auto-refresh slots at once,
 *  not one: DCC_TAG_SPEED plus one per function group actually touched (F0-F4, F5-F8,
 *  F9-F12, F13-F20, F21-F28 -- callbacks_train.cpp), so the worst case (every one of 32
 *  locomotives using every function group) is 192, not 32. The other 8 are headroom for
 *  one-shot packets sharing this same slot array (POM verifies, CV read/write) -- normally
 *  only one or two are ever in flight, since callbacks_dcc_cv.cpp runs one service/POM
 *  operation at a time. Slots are cheap (~24 bytes each; ~4.7 KB total), so sized for the
 *  worst case rather than a guess at typical function usage. */
#define USER_DEFINED_DCC_SCHEDULER_SLOT_COUNT    200

/** @brief Ops-mode preamble bits the CS transmits. RailCom: >= 16 required
 *  (S-9.3.2), 18 recommended for post-cutout relock margin. Non-RailCom: >= 14.
 *  Set to 18 now even though RailCom is off for Phase 1, so this doesn't need
 *  revisiting when Phase 3 turns RailCom on. */
#define USER_DEFINED_DCC_PREAMBLE_BITS_OPS       18

/** @brief Max locos with auto-refresh */
#define USER_DEFINED_DCC_MAX_LOCOS                8

/** @brief RailCom receive ring buffer depth (inert until DCC_COMPILE_RAILCOM) */
#define USER_DEFINED_DCC_RAILCOM_BUFFER_DEPTH     4

/** @brief Number of retries for service mode operations (inert until Phase 2) */
#define USER_DEFINED_DCC_SERVICE_MODE_RETRIES     3

/** @brief ACK detection threshold in milliamps (inert until Phase 2 wires
 *  current_sense_read on the service track) */
// RESOLVED 2026-08-30: this decoder/circuit's real ACK signal is only
// ~10mA above baseline (confirmed by direct scope capture -- a genuine
// sustained ~5-5.6ms plateau, not the ~60mA NMRA-nominal figure everyone
// assumed), so the original 60mA default never had a chance. 60 -> 40 -> 30
// -> 25 (this value) -- low enough to engage with the real signal, still
// above the idle noise floor. Combined with a 0.68uF filter cap at
// SVC_CS_PIN (see rp2350_dcc_driver.cpp) and the dropout tolerance below,
// single-shot reads are non-zero every time and exact-correct roughly half
// the time -- not fully reliable on its own, which is why the .ino's
// read1x/write1x commands add majority-vote/retry redundancy on top. See
// work_plan.md's Phase 2 "ACK regression" entry for the full story.
//
// 2026-09-16: the value is now a MARGIN ABOVE THE TRACKED IDLE BASELINE, not
// absolute mA -- RP2350DccDriver_svc_current_sense_read() subtracts a slowly
// tracked baseline before the library compares (see rp2350_dcc_driver.cpp).
// Reason: the 25mA absolute figure only worked because of the first carrier's
// IPROPI offset; a fresh carrier on the v1C PCB idles at ~5.5mA, so idle + the
// real ~10mA ACK never reached 25 and every CV read came back 0. The ACK is
// ~10mA above idle on this decoder; 6mA leaves margin below it and sits above
// the filtered noise floor. Tune 5..8 if reads get flaky again; 25 -> 6.
//
// 2026-11-24: per board, from board_configs/CommandStationTrackHw.h (SVC_ACK_THRESHOLD_MA): 6 mA on
// v1C, 3 mA on the boards with R112's 24.3k, which gives ten times the signal. With int_v1's main
// track at 8 A the bench decoder's ACK was only 5.1-6.0 mA over the idle, and 6 mA lost every read
// (int_v1_bringup.md C3-5d). BoardSettings.h and what it includes are preprocessor lines only, so the
// library's C files can include it.
#include "BoardSettings.h"
#define USER_DEFINED_DCC_ACK_THRESHOLD_MA        SVC_ACK_THRESHOLD_MA

/** @brief ACK minimum pulse duration in microseconds */
#define USER_DEFINED_DCC_ACK_MIN_DURATION_US   5000

/** @brief ACK maximum pulse duration in microseconds */
#define USER_DEFINED_DCC_ACK_MAX_DURATION_US   7000

/** @brief Bridge brief current-sense dropouts during an ACK. ~116us = 2
 *  samples at the 58us shared-timer tick period. */
// TEMP DIAGNOSTIC (2026-08-30): 116 -> 232 (~4 samples) confirmed working --
// 6/6 read attempts returned non-zero, 3/6 landed exactly on the known-good
// CV1 value (100). The 2 wrong results each differed from 100 by exactly
// one bit -- consistent with one marginal bit-test occasionally still
// getting reset by a dropout longer than 232us. Pushing further, 232 -> 348
// (~6 samples), still well clear of MIN_DURATION (5000us) and MAX_DURATION
// (7000us), to chase full read-to-read reliability.
#define USER_DEFINED_DCC_ACK_DROPOUT_TOLERANCE_US 348

#endif /* DCC_COMPILE_COMMAND_STATION */

// =============================================================================
// Interrupt code placement (2026-09-26; OpenDccCLib's DCC_ISR_FUNC hook, upstream since our #17)
// =============================================================================
// The library functions the 58 us tick and the RailCom cutout steps run go to RAM. From flash
// they share the XIP cache with Core 0, and the status display's flash traffic slowed the tick
// and made the cutout start late (work_plan.md, Phase 10). This is what the Pico SDK's
// __not_in_flash_func() expands to; written out because the library's .c files do not include
// the SDK's headers. The driver's own interrupt code (src/rp2350_dcc_driver.cpp) uses
// __not_in_flash_func() itself.
#define DCC_ISR_FUNC(func_name) __attribute__((section(".time_critical." #func_name))) func_name

#endif /* __DCC_USER_CONFIG__ */
