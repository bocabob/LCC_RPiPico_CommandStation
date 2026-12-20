/*
 * callbacks_cv_activity.cpp -- see callbacks_cv_activity.h.
 */

#include "callbacks_cv_activity.h"

#include "Arduino.h"

#define DISPLAY_HOLD_OFF_MS   250   // display stays quiet this long after an operation ends
#define DISPLAY_WAIT_MAX_MS   100   // a starting operation waits at most this long for a redraw to finish

// ---- Service-track operation in flight (written on Core 1, read on Core 0) -----------------
static volatile bool     _busy = false;
static volatile uint32_t _end_ms = 0;

// Core 1 only.
static dcc_service_mode_task_on_complete_callback_t _user_complete = NULL;
static dcc_service_mode_task_on_detect_callback_t   _user_detect = NULL;
static uint32_t _started = 0;       // operations started through here
static uint32_t _ended = 0;         // ... and finished (the library called back)
static uint16_t _pending_cv = 0;
static bool     _pending_is_write = false;
static uint8_t  _pending_value = 0;

// ---- The display's side (written on Core 0, read on Core 1) --------------------------------
static volatile bool _display_active = false;

// ---- Last result (written on Core 1, read on Core 0) ---------------------------------------
static cv_last_result_t  _last;
static volatile uint32_t _last_seq = 0;   // odd while being written; generation = _last_seq / 2

// =============================================================================================
// Core 1 -- the wrappers
// =============================================================================================

// Claims the service track for an operation. False: one started through here is still running.
static bool _begin(uint16_t cv, bool is_write, uint8_t value) {

    if (_busy) {

        return false;

    }

    _pending_cv = cv;
    _pending_is_write = is_write;
    _pending_value = value;
    _started++;

    _busy = true;
    __sync_synchronize();   // raise our flag before looking at the display's (see the header)

    uint32_t t0 = millis();

    while (_display_active && (millis() - t0) < DISPLAY_WAIT_MAX_MS) {

        tight_loop_contents();

    }

    return true;
}

static void _end(void) {

    _ended = _started;
    _end_ms = millis();
    __sync_synchronize();   // the hold-off must start from this operation's end, not an older one
    _busy = false;
}

// The library refused to start it. The callback may already have run (detect can complete
// synchronously), in which case _end() has done this.
static bool _after(bool started) {

    if (!started && _ended != _started) {

        _ended = _started;
        _busy = false;

    }

    return started;
}

// Frees the track before calling the owner's callback, which may start the next operation.
static void _on_complete(dcc_service_mode_result_enum result, uint8_t value) {

    dcc_service_mode_task_on_complete_callback_t callback = _user_complete;

    _end();

    if (callback) {

        callback(result, value);

    }
}

static void _on_detect(dcc_service_mode_result_enum result, uint8_t supported_modes) {

    dcc_service_mode_task_on_detect_callback_t callback = _user_detect;

    _end();

    if (callback) {

        callback(result, supported_modes);

    }
}

bool CallbacksCvActivity_direct_read_cv(uint16_t cv, dcc_service_mode_task_on_complete_callback_t on_complete, dcc_service_mode_task_on_progress_callback_t on_progress) {

    if (!_begin(cv, false, 0)) {

        return false;

    }

    _user_complete = on_complete;

    return _after(DccApplicationCommandStationServiceTrack_direct_read_cv(cv, &_on_complete, on_progress));
}

bool CallbacksCvActivity_direct_write_cv(uint16_t cv, uint8_t value, dcc_service_mode_task_on_complete_callback_t on_complete, dcc_service_mode_task_on_progress_callback_t on_progress) {

    if (!_begin(cv, true, value)) {

        return false;

    }

    _user_complete = on_complete;

    return _after(DccApplicationCommandStationServiceTrack_direct_write_cv(cv, value, &_on_complete, on_progress));
}

bool CallbacksCvActivity_paged_read_cv(uint16_t cv, dcc_service_mode_task_on_complete_callback_t on_complete, dcc_service_mode_task_on_progress_callback_t on_progress) {

    if (!_begin(cv, false, 0)) {

        return false;

    }

    _user_complete = on_complete;

    return _after(DccApplicationCommandStationServiceTrack_paged_read_cv(cv, &_on_complete, on_progress));
}

bool CallbacksCvActivity_paged_write_cv(uint16_t cv, uint8_t value, dcc_service_mode_task_on_complete_callback_t on_complete, dcc_service_mode_task_on_progress_callback_t on_progress) {

    if (!_begin(cv, true, value)) {

        return false;

    }

    _user_complete = on_complete;

    return _after(DccApplicationCommandStationServiceTrack_paged_write_cv(cv, value, &_on_complete, on_progress));
}

bool CallbacksCvActivity_register_read_cv(uint16_t cv, dcc_decoder_type_enum decoder_type, dcc_service_mode_task_on_complete_callback_t on_complete, dcc_service_mode_task_on_progress_callback_t on_progress) {

    if (!_begin(cv, false, 0)) {

        return false;

    }

    _user_complete = on_complete;

    return _after(DccApplicationCommandStationServiceTrack_register_read_cv(cv, decoder_type, &_on_complete, on_progress));
}

bool CallbacksCvActivity_register_write_cv(uint16_t cv, uint8_t value, dcc_decoder_type_enum decoder_type, dcc_service_mode_task_on_complete_callback_t on_complete, dcc_service_mode_task_on_progress_callback_t on_progress) {

    if (!_begin(cv, true, value)) {

        return false;

    }

    _user_complete = on_complete;

    return _after(DccApplicationCommandStationServiceTrack_register_write_cv(cv, value, decoder_type, &_on_complete, on_progress));
}

bool CallbacksCvActivity_detect_mode(dcc_service_mode_task_on_detect_callback_t on_detect) {

    if (!_begin(0, false, 0)) {

        return false;

    }

    _user_detect = on_detect;

    return _after(DccApplicationCommandStationServiceTrack_detect_mode(&_on_detect));
}

// =============================================================================================
// Core 1 -- recording a result
// =============================================================================================

void CallbacksCvActivity_record(bool pom, uint16_t address, bool is_write, uint16_t cv, uint8_t value, cv_result_reason_t reason) {

    _last_seq = _last_seq + 1;   // odd: a reader that sees this retries
    __sync_synchronize();

    _last.pom = pom;
    _last.address = address;
    _last.is_write = is_write;
    _last.cv = cv;
    _last.value = value;
    _last.reason = reason;
    _last.at_ms = millis();

    __sync_synchronize();
    _last_seq = _last_seq + 1;   // even again: stable
}

void CallbacksCvActivity_record_service_result(dcc_service_mode_result_enum result, uint8_t value) {

    cv_result_reason_t reason;

    switch (result) {

        case DCC_SERVICE_MODE_SUCCESS:      reason = CV_RESULT_OK;             break;
        case DCC_SERVICE_MODE_NO_ACK:       reason = CV_RESULT_NO_ACK;         break;
        case DCC_SERVICE_MODE_VERIFY_FAIL:  reason = CV_RESULT_VERIFY_FAILED;  break;
        case DCC_SERVICE_MODE_BUSY:         reason = CV_RESULT_BUSY;           break;
        default:                            reason = CV_RESULT_ERROR;          break;

    }

    CallbacksCvActivity_record(false, 0, _pending_is_write, _pending_cv, _pending_is_write ? _pending_value : value, reason);
}

// =============================================================================================
// Core 0 -- the display
// =============================================================================================

bool CallbacksCvActivity_display_enter(void) {

    _display_active = true;
    __sync_synchronize();   // raise our flag before looking at the service track's (see the header)

    if (_busy || (millis() - _end_ms) < DISPLAY_HOLD_OFF_MS) {

        _display_active = false;

        return false;

    }

    return true;
}

void CallbacksCvActivity_display_leave(void) {

    __sync_synchronize();   // everything drawn before the flag drops
    _display_active = false;
}

bool CallbacksCvActivity_operation_running(void) {

    return _busy;
}

bool CallbacksCvActivity_last_result(cv_last_result_t *out, uint32_t *generation) {

    uint32_t s1;
    uint32_t s2;

    do {

        s1 = _last_seq;
        __sync_synchronize();
        *out = _last;
        __sync_synchronize();
        s2 = _last_seq;

    } while ((s1 & 1u) || s1 != s2);

    *generation = s1 / 2;

    return s1 != 0;
}
