/*
 * callbacks_cv_activity.h -- keeps the status display off its buses while the programming
 * track is measuring an ACK, and holds the last CV result for the display to show.
 *
 * ---- Why (bench, 2026-09-23) ---------------------------------------------------------------
 * With the status display running, programming-track reads came back as noise (read1x 1 20:
 * seven different values, 5/20 majority). Display compiled out: 20/20. Display initialized but
 * StatusDisplay_run() doing nothing (no touch polling, no redraws): 20/20. So it is the display's
 * live SPI/I2C traffic on Core 0 -- not the panel being powered -- that corrupts the service
 * track's ACK detection (a ~10 mA pulse, about 11 mV at the ADC). It arrived with Phase 7, after
 * the programming track was last confirmed good. Whether the touch polling or the redraws is the
 * culprit was not split out; this stops both.
 *
 * ---- The rule ------------------------------------------------------------------------------
 * The display does not touch its buses while a service-track operation is running, nor for
 * DISPLAY_HOLD_OFF_MS after one ends (read1x/write1x, the LCC path's CV 8 probe and JMRI's
 * back-to-back reads all start the next operation within that window). One exception since
 * 2026-12-18: the touch panel is still read, a few bytes over I2C every 50 ms, and a touch is kept
 * for the page until the display resumes (StatusDisplay.cpp, _poll_touch_held()). Without it the
 * Program page's Stop answered about one tap in ten during Read all (int_v2_bringup.md B5). The
 * evidence below never split the touch polling from the redraws, and the EEPROM's own I2C traffic
 * proved harmless since, so the redraws are the likelier culprit. Bench, 2026-12-18 (int_v2_bringup.md
 * B5 check 7): `read1x 1 20` 20/20 with a finger on the glass, the main track off and at 6.9 A, at
 * int_v2's 3 mA threshold. Every service-track
 * operation in this project is started through the wrappers below instead of the library's
 * DccApplicationCommandStationServiceTrack_* functions directly; the vendored library has no
 * public "busy" query and is not changed for one.
 *
 * EEPROM writes (Wire1, on the board) do not need the rule: `read1x 1 20` stayed 20/20 with the
 * console's `eestress` writing a page on every Core 0 pass (bench, 2026-10-14). So the I2C bus as
 * such was not what corrupted ACKs; the display's redraws over its cable remain the likelier part.
 *
 * The start of an operation is a race: Core 0 may already be in the middle of a redraw when
 * Core 1 starts one. So both sides raise their own flag and then look at the other's
 * (CallbacksCvActivity_display_enter() on Core 0, the wrappers on Core 1): the display backs
 * off if an operation is running, and a starting operation waits (at most
 * DISPLAY_WAIT_MAX_MS) for a redraw already under way to finish. The first ACK window is
 * several packets after the start anyway; this closes the gap rather than betting on it.
 *
 * ---- Last result ---------------------------------------------------------------------------
 * The display's "Programming" row shows the last CV result, not "in progress" (it cannot draw
 * during an operation, by the rule above). Written on Core 1 by whoever knows the real outcome:
 * callbacks_dcc_cv.cpp's _finish() for LCC (programming track and POM -- so its internal CV 8
 * probe never shows) and the serial console's own completions. Read on Core 0 through a
 * sequence counter (one writer core).
 *
 * Not vendored/protected; this is CommandStation's own application code.
 */

#ifndef __CALLBACKS_CV_ACTIVITY__
#define __CALLBACKS_CV_ACTIVITY__

#include <stdbool.h>
#include <stdint.h>

#include "../../dcc_user_config.h"                              // DCC_COMPILE_* -- before the DCC headers
#include "../dcc/dcc_application_command_station_service_track.h"

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    typedef enum {

        CV_RESULT_OK = 0,
        CV_RESULT_NO_LOCO,          // nothing answered on the programming track
        CV_RESULT_NO_ACK,           // the engine's NO_ACK (console)
        CV_RESULT_VERIFY_FAILED,
        CV_RESULT_NO_RAILCOM,       // POM: no reply
        CV_RESULT_POWER_OFF,        // POM: main track off
        CV_RESULT_SHORT,            // short circuit on the programming track
        CV_RESULT_BUSY,
        CV_RESULT_ERROR

    } cv_result_reason_t;

    typedef struct {

        bool     pom;               // false: the programming track; true: ops mode on the main track
        uint16_t address;           // POM: the locomotive
        bool     is_write;
        uint16_t cv;
        uint8_t  value;             // read: the value read; write: the value written
        cv_result_reason_t reason;
        uint32_t at_ms;             // millis() when it was recorded

    } cv_last_result_t;

    // ---- Core 1: start a service-track operation (same arguments and return value as the
    // library function of the same name). Returns false without calling the library if one
    // started through here is still running.
    extern bool CallbacksCvActivity_direct_read_cv(uint16_t cv, dcc_service_mode_task_on_complete_callback_t on_complete, dcc_service_mode_task_on_progress_callback_t on_progress);
    extern bool CallbacksCvActivity_direct_write_cv(uint16_t cv, uint8_t value, dcc_service_mode_task_on_complete_callback_t on_complete, dcc_service_mode_task_on_progress_callback_t on_progress);
    extern bool CallbacksCvActivity_paged_read_cv(uint16_t cv, dcc_service_mode_task_on_complete_callback_t on_complete, dcc_service_mode_task_on_progress_callback_t on_progress);
    extern bool CallbacksCvActivity_paged_write_cv(uint16_t cv, uint8_t value, dcc_service_mode_task_on_complete_callback_t on_complete, dcc_service_mode_task_on_progress_callback_t on_progress);
    extern bool CallbacksCvActivity_register_read_cv(uint16_t cv, dcc_decoder_type_enum decoder_type, dcc_service_mode_task_on_complete_callback_t on_complete, dcc_service_mode_task_on_progress_callback_t on_progress);
    extern bool CallbacksCvActivity_register_write_cv(uint16_t cv, uint8_t value, dcc_decoder_type_enum decoder_type, dcc_service_mode_task_on_complete_callback_t on_complete, dcc_service_mode_task_on_progress_callback_t on_progress);
    extern bool CallbacksCvActivity_detect_mode(dcc_service_mode_task_on_detect_callback_t on_detect);

    // ---- Core 1: record a finished CV operation for the display.
    extern void CallbacksCvActivity_record(bool pom, uint16_t address, bool is_write, uint16_t cv, uint8_t value, cv_result_reason_t reason);

    // Core 1, from a console completion callback: records the operation most recently started
    // through the wrappers above (programming track) with the engine's result.
    extern void CallbacksCvActivity_record_service_result(dcc_service_mode_result_enum result, uint8_t value);

    // ---- Core 0: the status display.
    // Call before touching the display's buses. False: stay off them this pass. True: go ahead,
    // and call CallbacksCvActivity_display_leave() when done.
    extern bool CallbacksCvActivity_display_enter(void);
    extern void CallbacksCvActivity_display_leave(void);

    // Core 0, read only (the console's `eestress`, 2026-10-14): whether a service-track operation
    // started through the wrappers above is running now. Unlike _display_enter(), raises no flag.
    extern bool CallbacksCvActivity_operation_running(void);

    // Copies the last recorded result. False if nothing has been recorded since boot.
    // *generation changes every time a new result is recorded.
    extern bool CallbacksCvActivity_last_result(cv_last_result_t *out, uint32_t *generation);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_CV_ACTIVITY__ */
