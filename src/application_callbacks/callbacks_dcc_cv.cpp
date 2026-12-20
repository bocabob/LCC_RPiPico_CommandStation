/*
 * callbacks_dcc_cv.cpp -- LCC memory space 0xF8 <-> the DCC engine: the command
 * station node as a DCC programming track (service mode, step 4c) and a train
 * node's ops-mode CV access (POM over RailCom, step 4d). See callbacks_dcc_cv.h
 * for the design, the JMRI dialogue and the limits.
 */

#include "callbacks_dcc_cv.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#include "Arduino.h"
#include <string.h>

#include "../../dcc_user_config.h"                     // DCC_COMPILE_* -- before the DCC headers
#include "../../openlcb_user_config.h"                 // OPENLCB_COMPILE_DCC_CV -- before the library headers
#include "../openlcb/openlcb_application.h"
#include "../openlcb/openlcb_application_dcc_cv.h"
#include "../openlcb/openlcb_application_train.h"
#include "../openlcb/openlcb_defines.h"

#include "callbacks_dcc_cv_stub.h"                     // DCC_CV_BENCH_STUB: fake train-node answers, off by default
#include "callbacks_cv_activity.h"                     // service-track operations go through here (the display stays quiet), last result
#include "callbacks_power.h"                           // is the main track powered
#include "callbacks_protect.h"                         // a short circuit cut the programming track (Phase 5)
#include "../rp2350_dcc_driver.h"
#include "../dcc/dcc_application_command_station_service_track.h"
#include "../dcc/dcc_application_command_station_main_track.h"
#include "../dcc/dcc_application_command_station_packet.h"

#if !defined(OPENLCB_COMPILE_DCC_CV)
#error "callbacks_dcc_cv needs OPENLCB_COMPILE_DCC_CV turned on in openlcb_user_config.h"
#endif

// What this build can do. The service-mode tasks serve the command station node
// (the programming track); POM needs the RailCom receiver, for the answer.
#if defined(DCC_COMPILE_COMMAND_STATION) && defined(DCC_COMPILE_SERVICE_MODE_TASK_DIRECT)
#define CV_HAVE_SERVICE  1
#else
#define CV_HAVE_SERVICE  0
#endif

#if defined(DCC_COMPILE_COMMAND_STATION) && defined(DCC_COMPILE_RAILCOM)
#define CV_HAVE_POM      1
#else
#define CV_HAVE_POM      0
#endif

// "Node is a DCC programming track": what JMRI's global programmer asks for with
// Identify Producers, and treats any node that produces it as the programming track.
#define EVENT_ID_IS_DCC_PROGRAMMING_TRACK  0x090099FEFFFF0002ULL

#define EVENT_INDEX_NOT_REGISTERED  0xFFFF     // OpenLcbApplication_register_*_eventid's "array full" return
#define CV_ADDRESS_LAST             1023       // CV 1024: direct mode and the POM long form address 10 bits
#define PROBE_CV                    8          // service mode: manufacturer ID, non-zero on every real decoder
#define ABANDON_AFTER_MS            20000      // far past the library's own 8 s timeout: something is wedged
#define SERVICE_RESTORE_SETTLE_MS   1000       // after the programming track was off (a short circuit's cut, the boot, `exit`): wait this long for a decoder to come alive once it is powered
#define CV8_POWER_GRACE_MS          2000       // after a write to CV 8 (callbacks_dcc_cv.h): the track stays on this long, for a decoder's reset to finish ...
#define CV8_POWER_OFF_MS            1000       // ... then off this long. With the settle and the next operation, within the library's 8 s

// POM timing. A decoder answers a POM read in the cutout after the packet (or
// the one after that), so 350 ms per attempt is generous; OpenMRN waits 500 ms
// and gives a read about 2 s in all. A write is sent four times back to back
// (the standard wants it to reach the decoder at least twice; OpenMRN also sends
// four), then read back to confirm it.
#define POM_REPLY_WAIT_MS       350            // per attempt
#define POM_READ_ATTEMPTS       4              // 4 x 350 ms = 1.4 s to conclude "no RailCom reply"
#define POM_WRITE_ATTEMPTS      3              // read-back attempts after a write
#define POM_WRITE_SETTLE_MS     120            // let the decoder store the value before reading it back
#define POM_MISMATCH_RETRY_MS   100            // the read-back differed: the decoder may still be storing it, ask again
#define POM_READ_REPEATS        2              // transmissions of the verify packet
#define POM_WRITE_REPEATS       4              // transmissions of the write packet
#define POM_SEND_RETRY_MS       200            // no free scheduler slot: keep trying this long

typedef enum {

    CV_KIND_SERVICE = 0,   // the command station node: the programming track
    CV_KIND_POM = 1        // a train node: ops mode

} cv_kind_t;

// ---- Core 0 -> Core 1: the request slot ------------------------------------
// The fields are plain; a change of _req_seq (written by Core 0 only) publishes
// them, and Core 1 records what it has taken in _req_taken (Core 1 only).
static uint8_t  _req_kind = CV_KIND_SERVICE;
static bool     _req_is_write = false;
static uint16_t _req_cv = 0;                   // the CV NUMBER, 1..1024 (not the LCC address)
static uint8_t  _req_value = 0;
static uint16_t _req_address = 0;              // POM: the locomotive's DCC address
static bool     _req_long = false;             // POM: a long (extended) address
static volatile uint8_t _req_seq = 0;
static uint8_t  _req_taken = 0;

// ---- Core 1 -> Core 0: the result slot -------------------------------------
static uint16_t _res_code = 0;                 // S_OK or an OpenLCB error code
static uint8_t  _res_value = 0;
static uint8_t  _res_id = 0;                   // the _req_seq of the request this answers
static volatile uint8_t _res_seq = 0;          // written by Core 1 only
static uint8_t  _res_taken = 0;                // written by Core 0 only

// ---- Core 0 state -----------------------------------------------------------
static openlcb_node_t *_node = NULL;           // the command station node (the programming track)
static uint16_t _producer_index = EVENT_INDEX_NOT_REGISTERED;
static bool     _active = false;               // one operation in flight (either kind)
static uint16_t _active_handle = 0;
static bool     _active_screen = false;        // the operation running is the Program page's, not an LCC request

// The Program page's finished operation, waiting for CallbacksDccCv_screen_result() (Core 0 only).
static bool     _screen_done = false;
static cv_result_reason_t _screen_reason = CV_RESULT_OK;
static uint8_t  _screen_value = 0;
static uint8_t  _active_id = 0;
static uint8_t  _active_kind = CV_KIND_SERVICE;
static bool     _active_is_write = false;
static uint16_t _active_cv = 0;
static uint16_t _active_address = 0;
static uint32_t _active_since_ms = 0;
static uint32_t _n_reads = 0;                  // service mode
static uint32_t _n_writes = 0;
static uint32_t _n_pom_reads = 0;
static uint32_t _n_pom_writes = 0;
static uint32_t _n_rejected_busy = 0;
static uint32_t _n_rejected_range = 0;
static uint32_t _n_late = 0;                   // result arrived after the library had timed the request out
static uint32_t _n_stale = 0;                  // result for an operation the watchdog had already abandoned
static uint32_t _n_abandoned = 0;

// ---- Core 1 state -------------------------------------------------------------
typedef enum {

    CV_PHASE_IDLE,
    CV_PHASE_SETTLE,    // service mode: the programming track was off (a short circuit's cut, the boot, `exit`) and has just been powered; waiting for the decoder to come alive
    CV_PHASE_MAIN,      // service mode: the requested read/write is running
    CV_PHASE_PROBE      // service mode: the follow-up read of CV 8 is running

} cv_phase_t;

typedef enum {

    POM_IDLE,
    POM_WRITE_SEND,     // about to send the write packet
    POM_DELAY,          // waiting for _pom_deadline_ms, then send the verify packet
    POM_VERIFY_SEND,    // about to send the verify packet
    POM_WAIT_REPLY      // verify sent: waiting for the decoder's POM datagram

} pom_phase_t;

static cv_phase_t  _phase = CV_PHASE_IDLE;
static pom_phase_t _pom_phase = POM_IDLE;
static uint8_t  _c1_kind = CV_KIND_SERVICE;
static bool     _c1_is_write = false;
static uint16_t _c1_cv = 0;
static uint8_t  _c1_value = 0;
static uint16_t _c1_address = 0;
static bool     _c1_long = false;
static uint8_t  _c1_id = 0;
static bool     _c1_from_console = false;      // started by the serial console: print, do not post a result
static uint32_t _c1_started_ms = 0;
static uint32_t _n_ok = 0;
static uint32_t _n_no_loco = 0;
static uint32_t _n_verify_failed = 0;
static uint32_t _n_no_railcom = 0;
static uint32_t _n_disabled = 0;
static uint32_t _n_engine_busy = 0;
static uint32_t _n_other = 0;
static uint32_t _n_probes = 0;
static uint32_t _n_short = 0;                  // operations answered "short circuit on the programming track"
#if defined(CS_COMPILE_DIAGNOSTICS)

// Bench diagnostics (2026-09-21), built only with CS_COMPILE_DIAGNOSTICS in BoardSettings.h. A normal build
// always uses the strict reply rule and POM_READ_REPEATS.
static bool     _pom_trace = false;            // `pomtrace on`: print each verify sent and each POM datagram seen, with times
static bool     _pom_strict = true;            // a reply counts only if its cutout followed OUR read packet (`pomstrict off`: the old address-tag rule)
static uint8_t  _pom_read_repeats = POM_READ_REPEATS;   // `pomrepeat n`: transmissions of the verify packet per attempt
static uint32_t _pom_unasked = 0;              // POM datagrams that arrived while no read was waiting (counted always; `timing` shows them)
static uint32_t _pom_unasked_odd = 0;          // ... of them, in odd-numbered cutouts

#define POM_READ_REPEAT_COUNT  _pom_read_repeats

#else

#define POM_READ_REPEAT_COUNT  POM_READ_REPEATS

#endif /* CS_COMPILE_DIAGNOSTICS */

static bool     _svc_short_seen = false;       // a short circuit cut the programming track while this service operation was running
static uint32_t _settle_until_ms = 0;          // CV_PHASE_SETTLE ends here

// After a write to CV 8: the track's power cycle, which the next request waits out.
typedef enum { AFTER_CV8_NONE, AFTER_CV8_GRACE, AFTER_CV8_OFF } after_cv8_enum;
static after_cv8_enum _after_cv8 = AFTER_CV8_NONE;
static uint32_t _after_cv8_until_ms = 0;       // this stage ends here

// POM working state (Core 1 only; the RailCom callback below runs in the same context)
static bool     _pom_waiting = false;          // a verify packet is out: a POM datagram from _c1_address is the answer
static uint32_t _pom_relayed = 0;              // POM datagrams a booster relayed (callbacks_relay.h)...
static uint32_t _pom_relayed_taken = 0;        // ...taken as the answer
static bool     _pom_have_reply = false;
static uint8_t  _pom_reply = 0;
static uint8_t  _pom_attempt = 0;
static uint8_t  _pom_max_attempts = 0;
static bool     _pom_mismatch = false;         // a read-back came back with a different value
static uint32_t _pom_deadline_ms = 0;
static uint32_t _pom_phase_started_ms = 0;

// =============================================================================
// Core 1 -- common
// =============================================================================

static bool _engine_idle(void) {

    return _phase == CV_PHASE_IDLE && _pom_phase == POM_IDLE;
}

static const __FlashStringHelper *_describe(uint16_t code) {

    switch (code) {

        case OPENLCB_DCC_CV_ERROR_NO_LOCO:              return F("no locomotive detected");
        case OPENLCB_DCC_CV_ERROR_VERIFY_FAILED:        return F("write did not verify");
        case OPENLCB_DCC_CV_ERROR_NO_RAILCOM:           return F("no RailCom reply");
        case OPENLCB_DCC_CV_ERROR_PROGRAMMING_DISABLED: return F("main track power is off");
        case OPENLCB_DCC_CV_ERROR_PROGRAMMING_SHORT:    return F("short circuit on the programming track");
        case ERROR_TEMPORARY_BUFFER_UNAVAILABLE:        return F("engine busy");
        default:                                        return F("engine error");

    }
}

static void _print_operation(void) {

    Console.print(_c1_from_console ? F("Console") : F("LCC CV"));
    Console.print(_c1_kind == CV_KIND_POM ? F(" POM ") : F(" "));
    Console.print(_c1_is_write ? F("write") : F("read"));
    Console.print(F(" CV "));
    Console.print(_c1_cv);

    if (_c1_kind == CV_KIND_POM) {

        Console.print(F(" (loco "));
        Console.print(_c1_address);
        Console.print(_c1_long ? F("L)") : F("S)"));

    }
}

// Publishes the outcome to Core 0 (unless the console asked) and frees the engine
// for the next request.
// What the display calls a result code (both the Status page's "Programming" row and the Program page).
static cv_result_reason_t _reason_for(uint16_t code) {

    switch (code) {

        case S_OK:                                        return CV_RESULT_OK;
        case OPENLCB_DCC_CV_ERROR_NO_LOCO:                return CV_RESULT_NO_LOCO;
        case OPENLCB_DCC_CV_ERROR_VERIFY_FAILED:          return CV_RESULT_VERIFY_FAILED;
        case OPENLCB_DCC_CV_ERROR_NO_RAILCOM:             return CV_RESULT_NO_RAILCOM;
        case OPENLCB_DCC_CV_ERROR_PROGRAMMING_DISABLED:   return CV_RESULT_POWER_OFF;
        case OPENLCB_DCC_CV_ERROR_PROGRAMMING_SHORT:      return CV_RESULT_SHORT;
        case ERROR_TEMPORARY_BUFFER_UNAVAILABLE:          return CV_RESULT_BUSY;
        default:                                          return CV_RESULT_ERROR;

    }
}

static void _finish(uint16_t code, uint8_t value) {

    // A short circuit that cut the programming track while this operation ran (callbacks_protect.h):
    // whatever the ACK detection made of a shorted, then dead, track -- a read of 255, "no
    // decoder", a failed verify -- is not the answer. This is.
    if (_svc_short_seen && _c1_kind == CV_KIND_SERVICE) {

        code = OPENLCB_DCC_CV_ERROR_PROGRAMMING_SHORT;
        value = 0;

    }

    _svc_short_seen = false;

    switch (code) {

        case S_OK:                                        _n_ok++;              break;
        case OPENLCB_DCC_CV_ERROR_NO_LOCO:                _n_no_loco++;         break;
        case OPENLCB_DCC_CV_ERROR_VERIFY_FAILED:          _n_verify_failed++;   break;
        case OPENLCB_DCC_CV_ERROR_NO_RAILCOM:             _n_no_railcom++;      break;
        case OPENLCB_DCC_CV_ERROR_PROGRAMMING_DISABLED:   _n_disabled++;        break;
        case OPENLCB_DCC_CV_ERROR_PROGRAMMING_SHORT:      _n_short++;           break;
        case ERROR_TEMPORARY_BUFFER_UNAVAILABLE:          _n_engine_busy++;     break;
        default:                                          _n_other++;           break;

    }

#if CV_HAVE_POM && defined(CS_COMPILE_DIAGNOSTICS)
    if (_c1_kind == CV_KIND_POM) {

        RP2350DccDriver_railcom_trace_freeze();   // `rcraw` then shows the cutouts around this operation

    }
#endif

    cv_result_reason_t reason = _reason_for(code);

    CallbacksCvActivity_record(_c1_kind == CV_KIND_POM, _c1_address, _c1_is_write, _c1_cv, _c1_is_write ? _c1_value : value, reason);

    _print_operation();

    if (code == S_OK) {

        Console.print(_c1_is_write ? F(" = ") : F(" -> "));
        Console.print(_c1_is_write ? _c1_value : value);
        Console.print(F(" (0x"));
        Console.print(_c1_is_write ? _c1_value : value, HEX);
        Console.print(F(")"));

    } else {

        Console.print(F(" FAILED 0x"));
        Console.print(code, HEX);
        Console.print(F(" "));
        Console.print(_describe(code));

    }

    Console.print(F(", "));
    Console.print(millis() - _c1_started_ms);
    Console.println(F(" ms"));

    _pom_waiting = false;
    _pom_phase = POM_IDLE;
    _phase = CV_PHASE_IDLE;

    if (_c1_from_console) {

        return;

    }

    _res_code = code;
    _res_value = value;
    _res_id = _c1_id;
    __sync_synchronize();   // the result's fields must be visible before the counter that publishes them
    _res_seq = (uint8_t)(_res_seq + 1);
}

// =============================================================================
// Core 1 -- service mode (the programming track)
// =============================================================================

#if CV_HAVE_SERVICE

// The code for an engine result that is neither success nor one of the two the
// callers below decide on their own.
static uint16_t _failure_code(dcc_service_mode_result_enum result) {

    switch (result) {

        case DCC_SERVICE_MODE_VERIFY_FAIL:  return OPENLCB_DCC_CV_ERROR_VERIFY_FAILED;
        case DCC_SERVICE_MODE_NO_ACK:       return OPENLCB_DCC_CV_ERROR_NO_LOCO;
        case DCC_SERVICE_MODE_BUSY:         return ERROR_TEMPORARY_BUFFER_UNAVAILABLE;
        default:                            return ERROR_TEMPORARY_TRANSFER_ERROR;

    }
}

// Service mode stays entered once it has been, except after a write to CV 8 (see
// callbacks_dcc_cv.h for both). enter_service_mode() restarts the service track's
// encoder, whose state the 58us tick reads, so it is taken under Core 1's lock
// like callbacks_power's encoder start/stop.
static bool _ensure_service_mode(void) {

    if (DccApplicationCommandStationServiceTrack_is_service_mode_active()) {

        return true;

    }

    RP2350DccDriver_lock_shared_resources();
    bool entered = DccApplicationCommandStationServiceTrack_enter_service_mode();
    RP2350DccDriver_unlock_shared_resources();

    return entered;
}

static void _on_main_complete(dcc_service_mode_result_enum result, uint8_t value);
static void _on_probe_complete(dcc_service_mode_result_enum result, uint8_t value);

// Reads CV 8 to find out whether a decoder answers at all. Runs from inside the
// completion callback of the operation that raised the doubt, which the engine
// allows (its task is idle again before it calls back).
static void _start_probe(void) {

    _n_probes++;
    _phase = CV_PHASE_PROBE;

    if (!CallbacksCvActivity_direct_read_cv(PROBE_CV, &_on_probe_complete, NULL)) {

        _finish(ERROR_TEMPORARY_BUFFER_UNAVAILABLE, 0);   // could not check: do not guess "no locomotive"

    }
}

static void _on_main_complete(dcc_service_mode_result_enum result, uint8_t value) {

    if (_svc_short_seen) {

        _finish(OPENLCB_DCC_CV_ERROR_PROGRAMMING_SHORT, 0);   // no point probing a track that has been cut

        return;

    }

    if (_c1_is_write && _c1_cv == PROBE_CV) {

        _after_cv8 = AFTER_CV8_GRACE;
        _after_cv8_until_ms = millis() + CV8_POWER_GRACE_MS;

    }

    if (!_c1_is_write) {

        // Since OpenDccCLib #12 (re-vendored 2026-09-25) a direct read with no decoder on the track
        // completes NO_ACK (-> "no locomotive"), and SUCCESS with 0 means the CV really holds 0 -- so
        // a read no longer needs the CV 8 probe that told those apart. A write still does: a direct
        // write with no decoder reports only VERIFY_FAIL.
        if (result != DCC_SERVICE_MODE_SUCCESS) {

            _finish(_failure_code(result), 0);

        } else {

            _finish(S_OK, value);

        }

        return;

    }

    if (result == DCC_SERVICE_MODE_SUCCESS) {

        _finish(S_OK, 0);

    } else if (result == DCC_SERVICE_MODE_VERIFY_FAIL || result == DCC_SERVICE_MODE_NO_ACK) {

        if (_c1_cv == PROBE_CV) {

            _finish(OPENLCB_DCC_CV_ERROR_VERIFY_FAILED, 0);

        } else {

            _start_probe();                               // verify failed: decoder gone, or just unhappy?

        }

    } else {

        _finish(_failure_code(result), 0);

    }
}

static void _on_probe_complete(dcc_service_mode_result_enum result, uint8_t value) {

    // Only a write that failed to verify gets here (see _on_main_complete).
    bool decoder_present = (result == DCC_SERVICE_MODE_SUCCESS && value != 0);

    _finish(decoder_present ? OPENLCB_DCC_CV_ERROR_VERIFY_FAILED : OPENLCB_DCC_CV_ERROR_NO_LOCO, 0);
}

// Hands the requested read/write to the service-mode engine.
static void _begin_service_operation(void) {

    _phase = CV_PHASE_MAIN;

    bool started = _c1_is_write
            ? CallbacksCvActivity_direct_write_cv(_c1_cv, _c1_value, &_on_main_complete, NULL)
            : CallbacksCvActivity_direct_read_cv(_c1_cv, &_on_main_complete, NULL);

    if (!started) {

        _finish(ERROR_TEMPORARY_BUFFER_UNAVAILABLE, 0);   // engine occupied (the serial console's own read/write) or CV out of range

    }
}

static void _start_service(void) {

    _svc_short_seen = false;

    // Off until now (as at boot, since 2026-10-30, or after the console's `exit`): entering powers it,
    // and a decoder needs the same moment to come alive as after a short circuit's cut.
    bool was_off = !RP2350DccDriver_svc_track_powered() && !CallbacksProtect_service_track_is_cut();

    if (!_ensure_service_mode()) {

        _finish(ERROR_TEMPORARY_BUFFER_UNAVAILABLE, 0);

        return;

    }

    if (was_off) {

        _settle_until_ms = millis() + SERVICE_RESTORE_SETTLE_MS;
        _phase = CV_PHASE_SETTLE;

        return;

    }

    if (CallbacksProtect_service_track_is_cut()) {

        // An earlier short circuit cut the programming track. Power it again -- if the short is
        // still there it trips again within the protection's trip time and this request answers
        // "short circuit" -- and give a decoder a moment to come alive before asking it anything.
        CallbacksProtect_service_restore();

        _settle_until_ms = millis() + SERVICE_RESTORE_SETTLE_MS;
        _phase = CV_PHASE_SETTLE;

        return;

    }

    _begin_service_operation();
}

// After a write to CV 8 (see callbacks_dcc_cv.h). True while the next request has to wait. The track
// goes off as with the console's `exit`: the exit follows the enter this operation ran under, and a
// short circuit's cut is forgotten. The next request then finds it off and powers it, in _start_service().
static bool _after_cv8_run(void) {

    if (_after_cv8 == AFTER_CV8_NONE) {

        return false;

    }

    if ((int32_t) (millis() - _after_cv8_until_ms) < 0 || CallbacksCvActivity_operation_running()) {

        return true;

    }

    if (_after_cv8 == AFTER_CV8_OFF) {

        _after_cv8 = AFTER_CV8_NONE;

        return false;

    }

    if (DccApplicationCommandStationServiceTrack_is_service_mode_active()) {

        RP2350DccDriver_lock_shared_resources();
        DccApplicationCommandStationServiceTrack_exit_service_mode();
        RP2350DccDriver_unlock_shared_resources();
        CallbacksProtect_service_forget_cut();

        Console.println(F("LCC CV: programming track off after a write to CV 8, to cycle the decoder's power; the next request powers it"));

    }

    _after_cv8 = AFTER_CV8_OFF;
    _after_cv8_until_ms = millis() + CV8_POWER_OFF_MS;

    return true;
}

#else /* no service-mode direct tasks in this build */

static void _start_service(void) {

    _finish(ERROR_PERMANENT_NOT_IMPLEMENTED_COMMAND_UNKNOWN, 0);
}

static bool _after_cv8_run(void) {

    return false;
}

#endif /* CV_HAVE_SERVICE */

// =============================================================================
// Core 1 -- POM (a train node: ops mode, the answer comes back on RailCom)
// =============================================================================

#if CV_HAVE_POM

typedef enum {

    POM_SEND_OK,        // handed to the scheduler
    POM_SEND_NO_SLOT,   // the scheduler had no free slot: try again shortly
    POM_SEND_BAD        // the packet could not be built (bad address or CV)

} pom_send_result_t;

static void _pom_enter(pom_phase_t phase) {

    _pom_phase = phase;
    _pom_phase_started_ms = millis();
}

// The verify packet is a POM CV verify with value 0: a RailCom decoder answers it
// with the CV's real value on Channel 2 whether or not that matches (the console's
// `pom` command relies on the same thing, checked on hardware with an ESU decoder).
static pom_send_result_t _pom_send(bool write) {

    dcc_packet_t packet;
    memset(&packet, 0, sizeof(packet));

    dcc_address_type_enum kind = _c1_long ? DCC_ADDRESS_LONG : DCC_ADDRESS_SHORT;

    bool built = write
            ? DccApplicationCommandStationPacket_load_cv_write_pom(&packet, _c1_address, kind, _c1_cv, _c1_value)
            : DccApplicationCommandStationPacket_load_cv_verify_pom(&packet, _c1_address, kind, _c1_cv, 0);

    if (!built) {

        return POM_SEND_BAD;

    }

    // A one-shot's repeat_count is its number of transmissions; the scheduler
    // sends them back to back, ahead of the refresh packets.
    packet.repeat_count = write ? POM_WRITE_REPEATS : POM_READ_REPEAT_COUNT;

    bool queued = DccApplicationCommandStationMainTrack_send_packet(&packet, _c1_address, DCC_TAG_CV, DCC_PRIORITY_CV);

#if defined(CS_COMPILE_DIAGNOSTICS)

    if (queued && _pom_trace) {

        Console.print(F("  [pom] queued "));
        Console.print(write ? F("write") : F("verify"));
        Console.print(F(" packet, x"));
        Console.print(packet.repeat_count);
        Console.print(F(": "));

        for (uint8_t i = 0; i < packet.byte_count; i++) {

            if (packet.data[i] < 0x10) {
                Console.print('0');
            }
            Console.print(packet.data[i], HEX);
            Console.print(' ');

        }

        Console.println();

    }

#endif /* CS_COMPILE_DIAGNOSTICS */

    return queued ? POM_SEND_OK : POM_SEND_NO_SLOT;
}

// POM needs a powered track: this main track, or a booster's district, whose replies come back
// relayed (4e, Phase 16). With none on, no packet reaches a decoder and nothing can answer, so say so
// at once instead of waiting out the attempts and blaming RailCom.
static bool _pom_main_ok(void) {

    if (!CallbacksPower_any_district_on()) {

        _finish(OPENLCB_DCC_CV_ERROR_PROGRAMMING_DISABLED, 0);

        return false;

    }

    return true;
}

static void _pom_start(void) {

    if (!_pom_main_ok()) {

        return;

    }

    _pom_mismatch = false;

    if (_c1_is_write) {

        _pom_enter(POM_WRITE_SEND);

    } else {

        _pom_attempt = 0;
        _pom_max_attempts = POM_READ_ATTEMPTS;
        _pom_enter(POM_VERIFY_SEND);

    }
}

// A POM datagram arrived for the address being waited on.
static void _pom_got_reply(uint8_t value) {

    if (!_c1_is_write) {

        _finish(S_OK, value);

        return;

    }

    if (value == _c1_value) {

        _finish(S_OK, 0);

        return;

    }

    // Read back a different value: the decoder may still be storing it, so ask again
    // a little later before calling it a failure.
    _pom_mismatch = true;
    _pom_attempt++;

    if (_pom_attempt < _pom_max_attempts) {

        _pom_deadline_ms = millis() + POM_MISMATCH_RETRY_MS;
        _pom_enter(POM_DELAY);

    } else {

        _finish(OPENLCB_DCC_CV_ERROR_VERIFY_FAILED, 0);

    }
}

static bool _pom_expired(uint32_t now) {

    return (int32_t) (now - _pom_deadline_ms) >= 0;
}

static void _pom_tick(void) {

    uint32_t now = millis();

    switch (_pom_phase) {

        case POM_WRITE_SEND: {

            if (!_pom_main_ok()) {

                return;

            }

            pom_send_result_t sent = _pom_send(true);

            if (sent == POM_SEND_OK) {

                _pom_attempt = 0;
                _pom_max_attempts = POM_WRITE_ATTEMPTS;
                _pom_deadline_ms = now + POM_WRITE_SETTLE_MS;
                _pom_enter(POM_DELAY);

            } else if (sent == POM_SEND_BAD) {

                _finish(ERROR_PERMANENT_INVALID_ARGUMENTS, 0);

            } else if (now - _pom_phase_started_ms > POM_SEND_RETRY_MS) {

                _finish(ERROR_TEMPORARY_BUFFER_UNAVAILABLE, 0);

            }

            break;
        }

        case POM_DELAY:

            if (_pom_expired(now)) {

                _pom_enter(POM_VERIFY_SEND);

            }

            break;

        case POM_VERIFY_SEND: {

            if (!_pom_main_ok()) {

                return;

            }

            _pom_have_reply = false;
            _pom_waiting = true;    // before the packet can go out, so no answer can slip past

            pom_send_result_t sent = _pom_send(false);

            if (sent == POM_SEND_OK) {

#if defined(CS_COMPILE_DIAGNOSTICS)

                if (_pom_trace) {

                    Console.print(F("  [pom "));
                    Console.print(millis());
                    Console.print(F(" ms, after cutout #"));
                    Console.print(RP2350DccDriver_railcom_cutouts_completed());
                    Console.print(F("] verify of CV "));
                    Console.print(_c1_cv);
                    Console.print(F(" sent to address "));
                    Console.print(_c1_address);
                    Console.print(F(", attempt "));
                    Console.println(_pom_attempt + 1);

                }

#endif /* CS_COMPILE_DIAGNOSTICS */

                _pom_deadline_ms = now + POM_REPLY_WAIT_MS;
                _pom_enter(POM_WAIT_REPLY);

            } else {

                _pom_waiting = false;

                if (sent == POM_SEND_BAD) {

                    _finish(ERROR_PERMANENT_INVALID_ARGUMENTS, 0);

                } else if (now - _pom_phase_started_ms > POM_SEND_RETRY_MS) {

                    _finish(ERROR_TEMPORARY_BUFFER_UNAVAILABLE, 0);

                }
            }

            break;
        }

        case POM_WAIT_REPLY:

            if (_pom_have_reply) {

                _pom_waiting = false;
                _pom_got_reply(_pom_reply);

            } else if (_pom_expired(now)) {

                _pom_waiting = false;
                _pom_attempt++;

                if (_pom_attempt < _pom_max_attempts) {

                    _pom_enter(POM_VERIFY_SEND);

                } else {

                    // A decoder that answered with the wrong value at least once is a failed
                    // write; silence throughout is "no RailCom reply" (JMRI counts that as
                    // success for a write, and as "no acknowledge" for a read).
                    _finish(_pom_mismatch ? OPENLCB_DCC_CV_ERROR_VERIFY_FAILED : OPENLCB_DCC_CV_ERROR_NO_RAILCOM, 0);

                }
            }

            break;

        case POM_IDLE:
        default:

            break;

    }
}

// True if these packet bytes are a POM read (verify) packet addressed to the locomotive being read. Only
// the first three bytes are judged, so the check byte may be there or not (a booster relays without it).
static bool _packet_is_our_read(const uint8_t *b, uint8_t n) {

    if (_c1_long) {

        return n >= 5 && b[0] == (uint8_t) (0xC0 | ((_c1_address >> 8) & 0x3F)) && b[1] == (uint8_t) (_c1_address & 0xFF)
                && (b[2] & 0xFC) == 0xE4;

    }

    return n >= 4 && b[0] == (uint8_t) _c1_address && (b[1] & 0xFC) == 0xE4;
}

// True if the cutout whose datagrams are being handled followed a POM read (verify) packet addressed to
// the locomotive being read -- the packet bytes themselves, not the library's address tag.
static bool _last_cutout_followed_our_read(void) {

    uint8_t b[6];
    uint8_t n = RP2350DccDriver_railcom_last_cutout_packet(b);

    return _packet_is_our_read(b, n);
}

void CallbacksDccCv_on_relayed_pom(const uint8_t *packet, uint8_t packet_count, uint8_t value, uint64_t booster_node_id) {

    // The booster paired its cutout with its packet exactly (its track_power.cpp), so the same rule holds.
    bool follows = _packet_is_our_read(packet, packet_count);
    bool taken = _pom_waiting && follows;

    _pom_relayed++;

#if defined(CS_COMPILE_DIAGNOSTICS)

    if (_pom_trace) {

        Console.print(F("  [pom "));
        Console.print(millis());
        Console.print(F(" ms] RELAYED by booster "));
        for (int i = 5; i >= 0; i--) {
            uint8_t id_byte = (uint8_t) (booster_node_id >> (i * 8));
            if (id_byte < 0x10) {
                Console.print('0');
            }
            Console.print(id_byte, HEX);
            if (i > 0) {
                Console.print('.');
            }
        }
        Console.print(F(" (its cutout followed "));
        Console.print(follows ? F("OUR read packet") : F("another packet"));
        Console.print(F("): value "));
        Console.print(value);
        Console.println(taken ? F(" -> taken as the answer")
                             : (!_pom_waiting ? F(" -> ignored (no read is waiting)")
                                              : F(" -> ignored (its cutout did not follow our read packet)")));
    }

#else

    (void) booster_node_id;

#endif /* CS_COMPILE_DIAGNOSTICS */

    if (taken) {

        _pom_relayed_taken++;
        _pom_reply = value;
        _pom_have_reply = true;

    }
}

void CallbacksDccCv_on_pom_datagram(uint16_t address, uint8_t value) {

    // A reply counts only if the cutout it came in followed OUR read packet for this locomotive -- decided from the
    // packet bytes, not from the library's address tag (which is the address of the NEXT packet sent).
    bool follows = _last_cutout_followed_our_read();

#if defined(CS_COMPILE_DIAGNOSTICS)

    bool taken = _pom_waiting && (_pom_strict ? follows : (address == _c1_address));

    if (!_pom_waiting) {

        _pom_unasked++;

        if (RP2350DccDriver_railcom_cutouts_completed() & 1u) {
            _pom_unasked_odd++;
        }
    }

    if (_pom_trace) {

        Console.print(F("  [pom "));
        Console.print(millis());
        Console.print(F(" ms, cutout #"));
        Console.print(RP2350DccDriver_railcom_cutouts_completed());
        Console.print(F("] POM datagram tagged address "));
        Console.print(address);
        Console.print(F(" (cutout followed "));
        Console.print(follows ? F("OUR read packet") : F("another packet or an idle"));
        Console.print(F("): value "));
        Console.print(value);
        Console.println(taken ? F(" -> taken as the answer")
                             : (!_pom_waiting ? F(" -> ignored (no read is waiting)")
                                              : (_pom_strict ? F(" -> ignored (its cutout did not follow our read packet)")
                                                             : F(" -> ignored (the read waiting is for another address)"))));

        RP2350DccDriver_railcom_print_last_cutout();

        if (!_pom_waiting) {

            // A POM datagram nobody asked for: if `rcraw arm` is recording, stop it here so `rcraw` shows the
            // forty cutouts leading up to this one.
            RP2350DccDriver_railcom_trace_freeze();

        }

    }

#else

    (void) address;    // a normal build ignores the library's address tag: the packet bytes decide

    bool taken = _pom_waiting && follows;

#endif /* CS_COMPILE_DIAGNOSTICS */

    if (taken) {

        _pom_reply = value;
        _pom_have_reply = true;

    }
}

bool CallbacksDccCv_console_pom(bool is_write, uint16_t address, uint16_t cv, uint8_t value) {

    if (!_engine_idle()) {

        Console.println(F("  -> a CV operation is already running"));

        return false;

    }

    if (address < 1 || address > 10239 || cv < 1 || cv > 1024) {

        Console.println(F("  -> bad address (1-10239) or CV (1-1024)"));

        return false;

    }

    _c1_kind = CV_KIND_POM;
    _c1_is_write = is_write;
    _c1_cv = cv;
    _c1_value = value;
    _c1_address = address;
    _c1_long = (address > 127);
    _c1_from_console = true;
    _c1_id = 0;
    _c1_started_ms = millis();

    _pom_start();

    return true;
}

#else /* no RailCom in this build: POM cannot get an answer */

static void _pom_tick(void) {
}

static void _pom_start(void) {

    _finish(ERROR_PERMANENT_NOT_IMPLEMENTED_COMMAND_UNKNOWN, 0);
}

void CallbacksDccCv_on_pom_datagram(uint16_t address, uint8_t value) {

    (void) address;
    (void) value;
}

bool CallbacksDccCv_console_pom(bool is_write, uint16_t address, uint16_t cv, uint8_t value) {

    (void) is_write;
    (void) address;
    (void) cv;
    (void) value;

    Console.println(F("  -> POM needs DCC_COMPILE_RAILCOM"));

    return false;
}

#endif /* CV_HAVE_POM */

#if defined(CS_COMPILE_DIAGNOSTICS)

#if CV_HAVE_POM

void CallbacksDccCv_print_unasked(void) {

    uint32_t cutouts = RP2350DccDriver_railcom_cutouts_completed();

    Console.print(F("POM datagrams that came while no read was waiting: "));
    Console.print(_pom_unasked);
    Console.print(F(" in "));
    Console.print(cutouts);
    Console.print(F(" cutouts ("));
    Console.print(cutouts ? (100.0f * _pom_unasked / cutouts) : 0.0f, 2);
    Console.print(F(" %), "));
    Console.print(_pom_unasked_odd);
    Console.println(F(" of them in odd-numbered cutouts"));
}

#else

void CallbacksDccCv_print_unasked(void) {
}

#endif

void CallbacksDccCv_clear_unasked(void) {

    _pom_unasked = 0;
    _pom_unasked_odd = 0;
}

void CallbacksDccCv_set_pom_repeat(uint8_t n) {

    if (n < 1) {
        n = 1;
    } else if (n > 16) {
        n = 16;
    }

    _pom_read_repeats = n;

    Console.print(F("  POM read: the verify packet is sent "));
    Console.print(n);
    Console.println(F(" times per attempt (2 is the original)"));
}

void CallbacksDccCv_set_pom_strict(bool on) {

    _pom_strict = on;

    Console.println(on ? F("  POM strict ON: a POM reply counts only if its cutout followed OUR read packet (judged from the packet bytes, not the library's address tag)")
                      : F("  POM strict OFF: a POM reply counts if the library tagged it with the address being read (the old rule: the tag is the address of the NEXT packet sent, so it is wrong whenever another loco's packet comes between)"));
}

void CallbacksDccCv_set_pom_trace(bool on) {

    _pom_trace = on;

    Console.println(on ? F("  POM trace ON: each POM verify sent and each POM datagram seen is printed with its time ('pomtrace off' to stop)")
                      : F("  POM trace OFF"));
}

#endif /* CS_COMPILE_DIAGNOSTICS */

void CallbacksDccCv_on_service_short(void) {

    // Only a service-mode operation that is running cares. The track being cut while nothing runs,
    // or while the serial console is driving the engine, is reported by the protection itself.
    if (_phase != CV_PHASE_IDLE && _c1_kind == CV_KIND_SERVICE) {

        _svc_short_seen = true;

    }
}

void CallbacksDccCv_dcc_run(void) {

    if (_pom_phase != POM_IDLE) {

        _pom_tick();

        return;

    }

    if (_phase == CV_PHASE_SETTLE) {

        if ((int32_t) (millis() - _settle_until_ms) >= 0) {

            if (_svc_short_seen) {

                _finish(OPENLCB_DCC_CV_ERROR_PROGRAMMING_SHORT, 0);   // shorted again the moment it was powered

            } else {

                _begin_service_operation();

            }

        }

        return;

    }

    if (_after_cv8_run()) {

        return;

    }

    uint8_t seq = _req_seq;

    if (seq == _req_taken || !_engine_idle()) {

        return;

    }

    __sync_synchronize();   // do not read the request's fields before having seen the counter that published them

    _c1_kind = _req_kind;
    _c1_is_write = _req_is_write;
    _c1_cv = _req_cv;
    _c1_value = _req_value;
    _c1_address = _req_address;
    _c1_long = _req_long;
    _c1_id = seq;
    _c1_from_console = false;
    _c1_started_ms = millis();
    _req_taken = seq;

    _print_operation();
    if (_c1_is_write) {

        Console.print(F(" = "));
        Console.print(_c1_value);

    }
    Console.println(_c1_kind == CV_KIND_POM ? F(" requested -> main track (POM)") : F(" requested -> programming track"));

    if (_c1_kind == CV_KIND_POM) {

        _pom_start();

    } else {

        _start_service();

    }
}

// =============================================================================
// Core 0 -- LCC side
// =============================================================================

void CallbacksDccCv_initialize(openlcb_node_t *command_station_node) {

    _node = command_station_node;

    if (!_node) {

        Console.println(F("CallbacksDccCv_initialize: no node -- LCC programming track NOT active"));

        return;

    }

    _producer_index = OpenLcbApplication_register_producer_eventid(_node, EVENT_ID_IS_DCC_PROGRAMMING_TRACK, EVENT_STATUS_SET);

    if (_producer_index == EVENT_INDEX_NOT_REGISTERED) {

        Console.println(F("CallbacksDccCv_initialize: event registration FAILED (list full?) -- JMRI will not find a programming track"));

    }
}

// Hands a request to Core 1 and returns "pending"; the answer comes back through
// CallbacksDccCv_run(). Refuses (temporary error) while one is already in flight.
static uint16_t _submit(cv_kind_t kind, bool is_write, uint32_t cv_address, uint8_t value, uint16_t address, bool is_long, uint16_t handle) {

    if ((kind == CV_KIND_SERVICE && !CV_HAVE_SERVICE) || (kind == CV_KIND_POM && !CV_HAVE_POM)) {

        return ERROR_PERMANENT_NOT_IMPLEMENTED_COMMAND_UNKNOWN;

    }

    if (cv_address > CV_ADDRESS_LAST) {

        _n_rejected_range++;

        return ERROR_PERMANENT_INVALID_ARGUMENTS;

    }

    if (_active) {

        _n_rejected_busy++;
        Console.println(F("LCC CV request refused: a CV operation is already running"));

        return ERROR_TEMPORARY_BUFFER_UNAVAILABLE;

    }

    _req_kind = (uint8_t) kind;
    _req_is_write = is_write;
    _req_cv = (uint16_t) (cv_address + 1);
    _req_value = value;
    _req_address = address;
    _req_long = is_long;

    _active = true;
    _active_screen = false;
    _active_handle = handle;
    _active_kind = (uint8_t) kind;
    _active_is_write = is_write;
    _active_cv = _req_cv;
    _active_address = address;
    _active_since_ms = millis();
    _active_id = (uint8_t) (_req_seq + 1);

    if (kind == CV_KIND_POM) {

        if (is_write) {

            _n_pom_writes++;

        } else {

            _n_pom_reads++;

        }

    } else if (is_write) {

        _n_writes++;

    } else {

        _n_reads++;

    }

    __sync_synchronize();   // the request's fields must be visible before the counter that publishes them
    _req_seq = _active_id;

    return OPENLCB_DCC_CV_RESULT_PENDING;
}

// A train node's request: ops mode. The locomotive is the node's own DCC address.
static uint16_t _submit_pom(openlcb_node_t *openlcb_node, bool is_write, uint32_t cv_address, uint8_t value, uint16_t handle) {

    uint16_t address = OpenLcbApplicationTrain_get_dcc_address(openlcb_node);

    if (address == 0) {

        return ERROR_PERMANENT_INVALID_ARGUMENTS;

    }

    return _submit(CV_KIND_POM, is_write, cv_address, value, address, OpenLcbApplicationTrain_is_long_address(openlcb_node), handle);
}

// ---- The Program page (see the header) ----------------------------------------------------

bool CallbacksDccCv_screen_start(bool pom, bool is_write, uint16_t cv, uint8_t value, uint16_t dcc_address, bool is_long) {

    if (cv == 0 || _active || (pom && dcc_address == 0)) {
        return false;
    }

    _screen_done = false;

    if (_submit(pom ? CV_KIND_POM : CV_KIND_SERVICE, is_write, (uint32_t)(cv - 1), value, pom ? dcc_address : 0, pom && is_long, 0) != OPENLCB_DCC_CV_RESULT_PENDING) {
        return false;
    }

    _active_screen = true;   // after _submit(), which marks every request as an LCC one

    return true;
}

bool CallbacksDccCv_screen_result(cv_result_reason_t *reason, uint8_t *value) {

    if (!_screen_done) {
        return false;
    }

    _screen_done = false;
    *reason = _screen_reason;
    *value = _screen_value;

    return true;
}

bool CallbacksDccCv_busy(void) {

    return _active;
}

bool CallbacksDccCv_screen_busy(void) {

    return _active && _active_screen;
}

uint16_t CallbacksDccCv_read(openlcb_node_t *openlcb_node, uint32_t cv_address, uint8_t *value, uint16_t handle) {

    (void) value;   // both kinds answer later, through complete(); only the fake stub can answer at once

    if (openlcb_node->train_state) {

#if DCC_CV_BENCH_STUB
        return CallbacksDccCvStub_read(openlcb_node, cv_address, value, handle);   // fake answers, for exercising the library
#else
        return _submit_pom(openlcb_node, false, cv_address, 0, handle);
#endif

    }

    return _submit(CV_KIND_SERVICE, false, cv_address, 0, 0, false, handle);
}

uint16_t CallbacksDccCv_write(openlcb_node_t *openlcb_node, uint32_t cv_address, uint8_t value, uint16_t handle) {

    if (openlcb_node->train_state) {

#if DCC_CV_BENCH_STUB
        return CallbacksDccCvStub_write(openlcb_node, cv_address, value, handle);
#else
        return _submit_pom(openlcb_node, true, cv_address, value, handle);
#endif

    }

    return _submit(CV_KIND_SERVICE, true, cv_address, value, 0, false, handle);
}

void CallbacksDccCv_run(void) {

    uint8_t seq = _res_seq;

    if (seq != _res_taken) {

        __sync_synchronize();   // do not read the result's fields before having seen the counter that published them

        uint16_t code = _res_code;
        uint8_t value = _res_value;
        uint8_t id = _res_id;

        _res_taken = seq;

        if (_active && id == _active_id && _active_screen) {

            _screen_reason = _reason_for(code);
            _screen_value = value;
            _screen_done = true;
            _active = false;

        } else if (_active && id == _active_id) {

            if (!OpenLcbApplicationDccCv_complete(_active_handle, code, value)) {

                _n_late++;   // the library had already answered "timed out"
                Console.println(F("LCC CV result arrived after the library had timed the request out -- dropped"));

            }

            _active = false;

        } else {

            _n_stale++;

        }
    }

    if (_active && (millis() - _active_since_ms) > ABANDON_AFTER_MS) {

        _n_abandoned++;

        if (_active_screen) {
            _screen_reason = CV_RESULT_ERROR;
            _screen_value = 0;
            _screen_done = true;
        }

        _active = false;   // a result that still turns up for it is dropped by the id check above
        Console.println(F("LCC CV operation abandoned: no result from the DCC engine -- accepting new requests"));

    }
}

void CallbacksDccCv_print_status(void) {

    Console.println(F("LCC CV access (memory space 0xF8):"));

    Console.print(F("  'is a DCC programming track' event: "));
    Console.println(_producer_index == EVENT_INDEX_NOT_REGISTERED ? F("NOT registered") : F("registered (Valid)"));

    Console.print(F("  ops mode (train nodes): "));
#if DCC_CV_BENCH_STUB
    Console.println(F("FAKE bench stub is on (DCC_CV_BENCH_STUB 1) -- no POM is sent"));
#else
    Console.println(CV_HAVE_POM ? F("POM over RailCom") : F("not available (needs DCC_COMPILE_RAILCOM)"));
#endif

    Console.print(F("  requests: programming track reads="));
    Console.print(_n_reads);
    Console.print(F(" writes="));
    Console.print(_n_writes);
    Console.print(F(", POM reads="));
    Console.print(_n_pom_reads);
    Console.print(F(" writes="));
    Console.println(_n_pom_writes);

    Console.print(F("  POM replies relayed by boosters: "));
    Console.print(_pom_relayed);
    Console.print(F(", taken as the answer "));
    Console.print(_pom_relayed_taken);
    Console.println(F(" (`relay` has the relay's own counts)"));

    Console.print(F("  refused: busy="));
    Console.print(_n_rejected_busy);
    Console.print(F(" out-of-range="));
    Console.println(_n_rejected_range);

    Console.print(F("  results: ok="));
    Console.print(_n_ok);
    Console.print(F(" no-loco="));
    Console.print(_n_no_loco);
    Console.print(F(" verify-failed="));
    Console.print(_n_verify_failed);
    Console.print(F(" no-railcom="));
    Console.print(_n_no_railcom);
    Console.print(F(" prog-track-short="));
    Console.print(_n_short);
    Console.print(F(" power-off="));
    Console.print(_n_disabled);
    Console.print(F(" engine-busy="));
    Console.print(_n_engine_busy);
    Console.print(F(" other="));
    Console.print(_n_other);
    Console.print(F("  (CV 8 probes: "));
    Console.print(_n_probes);
    Console.println(F(")"));

    Console.print(F("  late results dropped="));
    Console.print(_n_late);
    Console.print(F(" stale="));
    Console.print(_n_stale);
    Console.print(F(" abandoned="));
    Console.println(_n_abandoned);

    if (_active) {

        Console.print(F("  in flight: "));
        Console.print(_active_kind == CV_KIND_POM ? F("POM ") : F(""));
        Console.print(_active_is_write ? F("write") : F("read"));
        Console.print(F(" CV "));
        Console.print(_active_cv);
        if (_active_kind == CV_KIND_POM) {

            Console.print(F(" (loco "));
            Console.print(_active_address);
            Console.print(F(")"));

        }
        Console.print(F(", "));
        Console.print(millis() - _active_since_ms);
        Console.println(F(" ms"));

    } else {

        Console.println(F("  in flight: none"));

    }
}
