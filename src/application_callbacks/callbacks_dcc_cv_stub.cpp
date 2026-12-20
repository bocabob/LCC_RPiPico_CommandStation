/*
 * callbacks_dcc_cv_stub.cpp -- BENCH STUB for LCC space 0xF8. Fake data, nothing
 * reaches a decoder. See callbacks_dcc_cv_stub.h for what it is and how to use it.
 */

#include "callbacks_dcc_cv_stub.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#include "../openlcb/openlcb_defines.h"                // error codes, for both branches below

#if DCC_CV_BENCH_STUB

#include <string.h>

#include "Arduino.h"

#include "../openlcb/openlcb_application_dcc_cv.h"

// The CV numbers that select a behaviour (CV number, i.e. hook address + 1).
#define STUB_CV_SYNC_OK          1000
#define STUB_CV_SYNC_NO_LOCO     1001
#define STUB_CV_LATE_NO_RAILCOM  1002
#define STUB_CV_NEVER            1003
#define STUB_CV_SLOW_OK          1004
#define STUB_CV_COMPLETE_IN_HOOK 1005

#define STUB_DELAY_MS       300
#define STUB_SLOW_DELAY_MS  4000
#define STUB_DEFAULT_VALUE  0xA5   // what an unwritten CV reads as: obviously not a real decoder's

#define STUB_CV_COUNT       1024   // CV 1..1024

typedef struct {

    bool used;
    uint16_t handle;
    uint16_t result;
    uint8_t value;
    uint32_t due_ms;

} stub_deferred_t;

static stub_deferred_t _deferred[USER_DEFINED_DCC_CV_PENDING_COUNT];
static uint8_t _shadow[STUB_CV_COUNT];
static bool _shadow_ready = false;

static void _init_shadow(void) {

    if (!_shadow_ready) {

        memset(_shadow, STUB_DEFAULT_VALUE, sizeof(_shadow));
        _shadow_ready = true;

    }

}

static void _print_target(openlcb_node_t *node) {

    if (node->train_state) {

        Console.print(F("train "));
        Console.print(node->train_state->dcc_address);
        Console.print(node->train_state->is_long_address ? F("L") : F("S"));

    } else {

        Console.print(F("command station"));

    }

}

// Remember that `handle` is to be completed with (result, value) after delay_ms.
static bool _defer(uint16_t handle, uint32_t delay_ms, uint16_t result, uint8_t value) {

    for (uint8_t i = 0; i < USER_DEFINED_DCC_CV_PENDING_COUNT; i++) {

        if (!_deferred[i].used) {

            _deferred[i].used = true;
            _deferred[i].handle = handle;
            _deferred[i].result = result;
            _deferred[i].value = value;
            _deferred[i].due_ms = millis() + delay_ms;

            return true;

        }

    }

    return false;

}

static void _print_request(const __FlashStringHelper *verb, openlcb_node_t *node, uint32_t cv, uint16_t handle) {

    Console.print(F("DCC CV STUB (FAKE, nothing sent to a decoder): "));
    Console.print(verb);
    Console.print(F(" CV "));
    Console.print(cv);
    Console.print(F(" on "));
    _print_target(node);
    Console.print(F(" handle 0x"));
    Console.print(handle, HEX);
    Console.print(F(" -> "));

}

uint16_t CallbacksDccCvStub_read(openlcb_node_t *openlcb_node, uint32_t cv_address, uint8_t *value, uint16_t handle) {

    uint32_t cv = cv_address + 1;

    _init_shadow();
    _print_request(F("read"), openlcb_node, cv, handle);

    if (cv > STUB_CV_COUNT) {

        Console.println(F("rejected, CV out of range"));
        return ERROR_PERMANENT_INVALID_ARGUMENTS;

    }

    switch (cv) {

        case STUB_CV_SYNC_OK:

            *value = 0x5A;
            Console.println(F("answered at once, 0x5A"));
            return S_OK;

        case STUB_CV_SYNC_NO_LOCO:

            Console.println(F("failed at once, 0x2031 no loco"));
            return OPENLCB_DCC_CV_ERROR_NO_LOCO;

        case STUB_CV_LATE_NO_RAILCOM:

            Console.println(F("will fail in 300 ms, 0x2033 no RailCom"));
            _defer(handle, STUB_DELAY_MS, OPENLCB_DCC_CV_ERROR_NO_RAILCOM, 0);
            return OPENLCB_DCC_CV_RESULT_PENDING;

        case STUB_CV_NEVER:

            Console.println(F("never completed; the library should answer 0x2011 after 8 s"));
            return OPENLCB_DCC_CV_RESULT_PENDING;

        case STUB_CV_SLOW_OK:

            Console.println(F("will answer in 4 s, 0x44"));
            _defer(handle, STUB_SLOW_DELAY_MS, S_OK, 0x44);
            return OPENLCB_DCC_CV_RESULT_PENDING;

        case STUB_CV_COMPLETE_IN_HOOK:

            Console.println(F("completed from inside the hook, 0x77, then pending"));
            OpenLcbApplicationDccCv_complete(handle, S_OK, 0x77);
            return OPENLCB_DCC_CV_RESULT_PENDING;

        default:

            Console.print(F("will answer in 300 ms, 0x"));
            Console.println(_shadow[cv_address], HEX);
            _defer(handle, STUB_DELAY_MS, S_OK, _shadow[cv_address]);
            return OPENLCB_DCC_CV_RESULT_PENDING;

    }

}

uint16_t CallbacksDccCvStub_write(openlcb_node_t *openlcb_node, uint32_t cv_address, uint8_t value, uint16_t handle) {

    uint32_t cv = cv_address + 1;

    _init_shadow();
    _print_request(F("write"), openlcb_node, cv, handle);

    if (cv > STUB_CV_COUNT) {

        Console.println(F("rejected, CV out of range"));
        return ERROR_PERMANENT_INVALID_ARGUMENTS;

    }

    Console.print(F("value "));
    Console.print(value);
    Console.print(F(": "));

    switch (cv) {

        case STUB_CV_SYNC_OK:

            Console.println(F("answered at once, OK (not stored)"));
            return S_OK;

        case STUB_CV_SYNC_NO_LOCO:

            Console.println(F("failed at once, 0x2031 no loco"));
            return OPENLCB_DCC_CV_ERROR_NO_LOCO;

        case STUB_CV_LATE_NO_RAILCOM:

            Console.println(F("will fail in 300 ms, 0x2033 no RailCom (JMRI counts that as OK for a POM write)"));
            _defer(handle, STUB_DELAY_MS, OPENLCB_DCC_CV_ERROR_NO_RAILCOM, 0);
            return OPENLCB_DCC_CV_RESULT_PENDING;

        case STUB_CV_NEVER:

            Console.println(F("never completed; the library should answer 0x2011 after 8 s"));
            return OPENLCB_DCC_CV_RESULT_PENDING;

        case STUB_CV_SLOW_OK:

            Console.println(F("will answer OK in 4 s (not stored)"));
            _defer(handle, STUB_SLOW_DELAY_MS, S_OK, 0);
            return OPENLCB_DCC_CV_RESULT_PENDING;

        case STUB_CV_COMPLETE_IN_HOOK:

            Console.println(F("completed from inside the hook, OK, then pending (not stored)"));
            OpenLcbApplicationDccCv_complete(handle, S_OK, 0);
            return OPENLCB_DCC_CV_RESULT_PENDING;

        default:

            Console.println(F("will answer OK in 300 ms (stored in RAM only)"));
            _shadow[cv_address] = value;
            _defer(handle, STUB_DELAY_MS, S_OK, 0);
            return OPENLCB_DCC_CV_RESULT_PENDING;

    }

}

void CallbacksDccCvStub_run(void) {

    uint32_t now = millis();

    for (uint8_t i = 0; i < USER_DEFINED_DCC_CV_PENDING_COUNT; i++) {

        if (_deferred[i].used && (int32_t) (now - _deferred[i].due_ms) >= 0) {

            _deferred[i].used = false;

            bool accepted = OpenLcbApplicationDccCv_complete(_deferred[i].handle, _deferred[i].result, _deferred[i].value);

            Console.print(F("DCC CV STUB (FAKE): completing handle 0x"));
            Console.print(_deferred[i].handle, HEX);
            Console.print(F(" result 0x"));
            Console.print(_deferred[i].result, HEX);
            Console.print(F(" value 0x"));
            Console.print(_deferred[i].value, HEX);
            Console.println(accepted ? F(" -> library took it") : F(" -> library refused it (stale handle: it had already timed out)"));

        }

    }

}

#else /* DCC_CV_BENCH_STUB == 0 */

// Stub compiled out: the symbols still exist so the .ino needs no #if around calls.
uint16_t CallbacksDccCvStub_read(openlcb_node_t *, uint32_t, uint8_t *, uint16_t) { return ERROR_PERMANENT_NOT_IMPLEMENTED_COMMAND_UNKNOWN; }
uint16_t CallbacksDccCvStub_write(openlcb_node_t *, uint32_t, uint8_t, uint16_t) { return ERROR_PERMANENT_NOT_IMPLEMENTED_COMMAND_UNKNOWN; }
void CallbacksDccCvStub_run(void) {}

#endif /* DCC_CV_BENCH_STUB */
