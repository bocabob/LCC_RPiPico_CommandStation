// LCC_RPiPico_CommandStation.ino
//
// Phase 1/2 (work_plan.md): DCC generation, plus real CV read/write over a
// serial debug console (Phase 2's functional goal, svc_track_wiring.md
// checklist item 4) — no LCC/CAN yet (Phase 4), no display (Phase 7), so
// there's no real UI to trigger service mode operations through. This
// sketch's serial command interface (see _process_serial_service_mode_
// commands() below) is a deliberate stand-in for that, until Phase 4 wires
// real commands in from JMRI/DecoderPro over LCC — throwaway/debug, not
// meant to survive into the real product, but a genuine functional test in
// the meantime, not just a bring-up placeholder.
//
// Dual-core split (pin_map_and_interfaces.md): Core 1 owns all DCC timing —
// driver init, the shared 58us timer/ISR (confirmed genuinely Core-1-bound,
// Phase 4 step 1, see rp2350_dcc_driver.h), the DccConfig_run() loop, AND the
// serial command interface below. Core 0 now runs the LCC/CAN stack (Phase 4
// step 2: CAN transport + node; step 5: real configuration memory, CDI and
// node ID in the I2C EEPROM — see src/config/).
// RP2350DccDriver_lock_shared_resources/unlock was upgraded to a real
// cross-core-safe primitive in step 1 specifically so this pairing is safe;
// it was single-core-safe-only before that. Both cores touch `Serial` (Core
// 0's LCC/CAN logging, Core 1's command echo/results) — a minor cosmetic
// risk of interleaved output, not a correctness issue, acceptable for a
// debug-only console.
//
// Storage rule that follows from that split (Phase 4 step 5): the I2C EEPROM
// (config memory, node ID) belongs to Core 0 alone. Core 1 must not block on
// it or share Wire1, so the console commands that need storage (`N`/`Y` node
// ID provisioning, `cfgdefaults`, `factoryreset`, `reboot`, `trainsclear`) only
// set a request flag and Core 0's ConfigMemHelper_run() does the work.
//
// The display's Settings page (2026-10-05) runs console commands by typing them
// (ConsoleOut_type()): they arrive here like a line typed on USB.
//
// Service track's current_sense_read is wired in already (Phase 2), and
// power_on() is called at boot for bench bring-up (2026-08-20) — separate
// from, and not a substitute for, actually entering service mode (see the
// serial commands below for that).

#include "dcc_user_config.h"
#include "src/console_out.h"   // Console: the serial console, wherever it goes (Phase 14)
#include "BoardSettings.h"
#include "src/rp2350_dcc_driver.h"
#include "src/dcc/dcc_config.h"
#include "src/railcom_datagram_decoder.h"
#include "src/dcc/dcc_application_command_station_main_track.h"
#include "src/dcc/dcc_application_command_station_service_track.h"
#include "src/dcc/dcc_application_command_station_packet.h"

// Phase 4 step 2 (2026-09-19): LCC/CAN stack (Core 0 — see the dual-core
// split note above, now stale in its "Core 0 stays a placeholder" and
// "single-core-safe only" claims; both changed this step, see
// rp2350_dcc_driver.h).
#include "openlcb_user_config.h"
#include "src/openlcb/openlcb_config.h"
#include "src/drivers/canbus/can_config.h"
#include "src/pico/rpi_pico_can_drivers.h"
#include "src/pico/rpi_pico_drivers.h"
#include "src/StatusDisplay.h"  // status display + track-power touch control (Phase 7, 2026-09-22)
#include "src/config/config_mem_helper.h"  // Phase 4 step 5 (2026-09-20): configuration memory / CDI backing, remembered locomotives
#include "src/config/node_identity.h"      // Phase 4 step 5: node ID in the protected EEPROM region
#include "src/application_callbacks/callbacks_can.h"
#include "src/application_callbacks/callbacks_olcb.h"
#include "src/application_callbacks/callbacks_config_mem.h"
#include "src/application_callbacks/callbacks_train.h"  // Phase 4 step 3 (2026-09-19)
#include "src/application_callbacks/callbacks_power.h"  // LCC Emergency Off / Clear Emergency Off -> main track power (2026-09-20)
#include "src/application_callbacks/callbacks_presence.h"  // RailCom presence -> LCC DCC Detection events (Phase 4 step 4a, 2026-09-20)
#include "src/application_callbacks/callbacks_relay.h"     // boosters' POM replies over LCC (4e, 2026-11-13)
#include "src/application_callbacks/callbacks_boosters.h"  // the boosters' status and controls (Phase 16)
#include "src/application_callbacks/callbacks_dcc_cv_stub.h"  // BENCH STUB (fake data) for LCC space 0xF8 CV access on TRAIN nodes until POM exists (Phase 4 steps 4b/4d)
#include "src/application_callbacks/callbacks_dcc_cv.h"  // LCC memory space 0xF8: the command station node as a DCC programming track (Phase 4 step 4c, 2026-09-20)
#include "src/application_callbacks/callbacks_cv_activity.h"  // every service-track operation starts here: keeps the status display off its buses during ACK detection; last CV result (2026-09-23)
#include "src/application_callbacks/callbacks_protect.h"  // short circuit protection + track current monitor (Phase 5, 2026-09-21)
#include "src/application_callbacks/callbacks_meters.h"   // track current / voltage -> JMRI's meter window (Phase 11, 2026-09-24)
#include "src/jmri/jmri_link.h"                         // JMRI's roster read into RAM over WiFi (Phase 15)
#include "src/application_callbacks/callbacks_turnouts.h" // the Turnouts page's LCC side: send and follow turnout events (Phase 15c)
#include "src/application_callbacks/callbacks_clock.h"    // the layout's fast clock on the Status page (2026-10-02)
#include "src/application_callbacks/callbacks_accessory.h" // DCC gateway: LCC accessory events -> DCC accessory packets (Phase 10, 2026-09-24)
#include "src/application_callbacks/callbacks_accy_map.h"  // the Accessory Map: any LCC event -> a DCC accessory (Phase 19b)
#include "src/application_callbacks/callbacks_hub.h"       // the LCC hub over USB (Phase 14)
#include "src/application_callbacks/callbacks_web.h"       // the station's own web page: its CDI without JMRI (Phase 17b)
#include "src/application_callbacks/callbacks_throttle.h"  // the status display's throttle: this node as a Traction controller (Phase 12)
#include "src/application_callbacks/callbacks_firmware.h"  // LCC Firmware Upgrade Protocol, space 0xEF (Phase 9, 2026-09-22)
#include "src/firmware_identity.h"                         // this image's identity marker and CRC-32 (Phase 17d)
#include "src/net_diag.h"                                  // the console's `net`: lwIP's memory in use (2026-10-14)
#include "src/application_callbacks/callbacks_watchdog.h"  // hardware watchdog: a core that stops running resets the board (Phase 5c, 2026-09-21)

// ============================================================================
// DCC library configuration — function pointer wiring.
// Pattern mirrors OpenDccCLib's own TI MSPM0 reference (command_station.c).
// ============================================================================

// RailCom detector hardware (Phase 3) — main track only, per
// command_station_design.md's single global Channel 2 detector.
// on_railcom_datagram_result prints to Serial (Core 1's console, same as
// the service-mode command interface below) — nothing downstream (LCC
// traction reporting, a display) exists to consume this yet, but real
// byte-level validation against a transmitting decoder needs *some* way
// to see what got decoded, so a print stands in until Phase 4/7. Both
// channels decode correctly (confirmed on hardware 2026-09-19, once the
// 4/8 code table in dcc_railcom_utilities.c was fixed), so the raw header
// below is gated behind the `rcverbose` toggle (off by default) instead of
// always printing — it fires on essentially every cutout during ordinary
// loco traffic, which is pure noise once the decode itself is trusted.
// RailcomDatagramDecoder_print() is still called unconditionally: it
// maintains the per-address cache that `rcread`/`pom` depend on regardless
// of this setting, and gates its own (separate) verbose output internally.
#if defined(DCC_COMPILE_RAILCOM)
static void _on_railcom_datagram(uint16_t address, uint8_t channel, const dcc_railcom_datagram_t *datagram) {
    if (RailcomDatagramDecoder_get_verbose()) {
        Console.print(F("[RailCom] addr="));
        Console.print(address);
        Console.print(F(" ch"));
        Console.print(channel == DCC_RAILCOM_CH1 ? 1 : 2);
        Console.print(F(" id="));
        Console.print(datagram->datagram_id);
        Console.print(F(" result="));
        Console.print((int)datagram->result);   // dcc_railcom_result_enum: 0 OK, 1 ACK, 2 NACK, 3+ decode errors
        Console.print(F(" data="));
        for (uint8_t i = 0; i < datagram->count; i++) {
            if (datagram->data[i] < 0x10) {
                Console.print('0');
            }
            Console.print(datagram->data[i], HEX);
            Console.print(' ');
        }
        Console.println();
    }
    RailcomDatagramDecoder_print(address, channel, datagram);

    // Only the addressed decoder answers in Channel 2, so a good reply there is a sighting of that loco,
    // however many others are on the track (callbacks_presence.h).
    if (channel == DCC_RAILCOM_CH2 && (datagram->result == DCC_RAILCOM_RESULT_OK || datagram->result == DCC_RAILCOM_RESULT_ACK
                                       || datagram->result == DCC_RAILCOM_RESULT_NACK)) {
        uint8_t packet[6];
        uint8_t count = RP2350DccDriver_railcom_last_cutout_packet(packet);

        CallbacksPresence_on_channel2_reply(packet, count);
    }
}

static const dcc_railcom_hw_t main_track_railcom = {
    .begin_railcom_cutout       = &RP2350DccDriver_railcom_begin_cutout,
    .end_railcom_cutout         = &RP2350DccDriver_railcom_end_cutout,
    .uart_rx_enable             = &RP2350DccDriver_railcom_uart_rx_enable,
    .uart_rx_disable            = &RP2350DccDriver_railcom_uart_rx_disable,
    .uart_read                  = &RP2350DccDriver_railcom_uart_read,
    .on_railcom_datagram_result = &_on_railcom_datagram,
};
#endif

#if defined(DCC_COMPILE_RAILCOM)
// Called by the scheduler (loop context) for every packet it hands to an encoder, both tracks. Only
// the main track's matter to the RailCom cutouts (the POM read's reply test asks which packet a cutout
// followed); service track packets carry the longer preamble.
static void _on_packet_dispatched(const dcc_packet_t *packet) {
    if (packet->preamble_bits >= 20) {
        return;
    }
    RP2350DccDriver_note_dispatched(packet->data, packet->byte_count);
}
#endif

// The library has one consumed-event callback. The power events (callbacks_power.h) and the
// DCC gateway's accessory events (callbacks_accessory.h) both come through it; each module
// ignores event IDs that are not its own.
static void _on_consumed_event_pcer(openlcb_node_t *openlcb_node, uint16_t index, event_id_t *event_id, event_payload_t *payload) {
    CallbacksPower_on_consumed_event_pcer(openlcb_node, index, event_id, payload);
    CallbacksAccessory_on_consumed_event_pcer(openlcb_node, index, event_id, payload);
}

// And one for every PC Event Report, registered or not: the Turnouts page follows JMRI's turnouts
// (Phase 15c), the Accessory Map acts on its lines' events (Phase 19b).
static void _on_pc_event_report(openlcb_node_t *openlcb_node, event_id_t *event_id) {
    CallbacksTurnouts_on_pc_event_report(openlcb_node, event_id);
    CallbacksAccyMap_on_pc_event_report(openlcb_node, event_id);
}

// And one for every PC Event Report with payload: boosters' POM replies (4e), their status records and
// meter reports (Phase 16). Each module takes only its own event IDs.
static void _on_pc_event_report_with_payload(openlcb_node_t *openlcb_node, event_id_t *event_id, uint16_t count, event_payload_t *payload) {
    CallbacksRelay_on_pc_event_report_with_payload(openlcb_node, event_id, count, payload);
    CallbacksBoosters_on_pc_event_report_with_payload(openlcb_node, event_id, count, payload);
}

// The library's main-track power_on() would also power the track. Here it only starts the DCC stream
// (setup1()), which runs for as long as the station runs: the main track's on and off are MAIN_nSLEEP
// alone, in callbacks_power.cpp (2026-11-02; callbacks_power.h says why).
static void _main_track_power_not_from_library(bool enabled) {

    (void) enabled;
}

static const dcc_config_t dcc_config = {

    .lock_shared_resources   = &RP2350DccDriver_lock_shared_resources,
    .unlock_shared_resources = &RP2350DccDriver_unlock_shared_resources,
    .get_timestamp_usec      = &RP2350DccDriver_get_timestamp_usec,

    // Shared fixed-period timer (58us) drives both main and service track
    // bit encoders via DccConfig_58us_timer_isr().
    .shared_timer_start = &RP2350DccDriver_shared_timer_start,
    .shared_timer_stop  = &RP2350DccDriver_shared_timer_stop,

    // RailCom cutout timer — a genuine one-shot (arbitrary period each
    // call), separate from the shared 58us tick above. See
    // rp2350_dcc_driver.h for why this needs its own SDK alarm rather than
    // reusing the repeating timer.
#if defined(DCC_COMPILE_RAILCOM)
    .railcom_timer_start = &RP2350DccDriver_railcom_timer_start,
    .railcom_timer_stop  = &RP2350DccDriver_railcom_timer_stop,

    // 2026-09-23: back to the plain library default. The +DCC_ONE_BIT_HALF_PERIOD_US
    // workaround (see upstream_fixes/ISSUE_cutout_arming.md and upstream_fixes/README.md
    // U8) compensated for _tick_handle_end_bit() arming the cutout from the MIDDLE of
    // the packet end bit instead of its last edge. Jim Kueneman fixed the root cause
    // upstream (github.com/JimKueneman/OpenDccCLib PR #4, re-vendored into
    // dcc_bit_encoder.c/.h the same day): the arm is now deferred one tick, to the tick
    // whose pin toggle IS the end bit's last edge. Getting this wrong is a repeat of the
    // exact bug U8 describes -- with PR #4's fix live, the old +58us workaround would
    // put the cutout ~84us after the real last edge, outside the S-9.3.2 26-32us window.
    .railcom_cutout_start_delay_us = DCC_RAILCOM_CUTOUT_START_DELAY_US,
#endif

    // Main track.
    .main_track = {
        .pin_toggle         = &RP2350DccDriver_main_pin_toggle,
        .track_power_set    = &_main_track_power_not_from_library,
        .current_sense_read = NULL,  // Phase 2/5
#if defined(DCC_COMPILE_RAILCOM)
        .railcom            = &main_track_railcom,
#endif
    },

    // Service track — pins wired (Phase 0), driver callbacks present,
    // power_on() now called below for bench bring-up.
    .service_track = {
        .pin_toggle         = &RP2350DccDriver_svc_pin_toggle,
        .track_power_set    = &RP2350DccDriver_svc_track_power_set,
        .current_sense_read = &RP2350DccDriver_svc_current_sense_read,
#if defined(DCC_COMPILE_RAILCOM)
        .railcom            = NULL,
#endif
    },

#if defined(DCC_COMPILE_RAILCOM)
    .on_packet_sent = &_on_packet_dispatched,   // tells the driver which packet each RailCom cutout followed (the POM read's reply test)
#else
    .on_packet_sent = NULL,
#endif
};

// ============================================================================
// Serial debug command interface — service track CV read/write (Phase 2's
// functional goal). Runs on Core 1 (see header comment for why). Deliberately
// simple line-based commands, not a real protocol:
//
//   enter                    — enter service mode (do this first); also powers
//                              the programming track after a short circuit
//   exit                     — exit service mode: the programming track off
//                              (not during an operation)
//   detect                   — probe decoder for supported service modes, once
//                              a direct-mode read of CV 8 has answered
//   detect full              — the same without that first read
//   read <cv>                — direct mode: read CV
//   write <cv> <value>       — direct mode: write CV (verified)
//   readp <cv>               — paged mode: read CV
//   writep <cv> <value>      — paged mode: write CV (verified)
//   readr <cv> [type]        — register mode: read CV (type 0=mobile,
//                              1=accessory; default 0)
//   writer <cv> <value> [type] — register mode: write CV (verified)
//   help                     — print this list
// ============================================================================

static void _print_service_mode_result(dcc_service_mode_result_enum result) {
    switch (result) {
        case DCC_SERVICE_MODE_SUCCESS:              Console.print(F("SUCCESS")); break;
        case DCC_SERVICE_MODE_NO_ACK:                Console.print(F("NO_ACK")); break;
        case DCC_SERVICE_MODE_VERIFY_FAIL:           Console.print(F("VERIFY_FAIL")); break;
        case DCC_SERVICE_MODE_BUSY:                  Console.print(F("BUSY")); break;
        case DCC_SERVICE_MODE_ERROR:                 Console.print(F("ERROR")); break;
        default:                                     Console.print(F("UNKNOWN")); break;
    }
}

static void _on_task_complete(dcc_service_mode_result_enum result, uint8_t value) {
    CallbacksCvActivity_record_service_result(result, value);
    Console.print(F("  -> "));
    _print_service_mode_result(result);
    Console.print(F(", value="));
    Console.print(value);
    Console.print(F(" (0x"));
    Console.print(value, HEX);
    Console.println(F(")"));
}

static void _on_task_progress(dcc_task_phase_enum phase, uint8_t current_step, uint8_t estimated_steps) {
    Console.print(F("  ... "));
    switch (phase) {
        case DCC_TASK_PHASE_READ:   Console.print(F("read"));   break;
        case DCC_TASK_PHASE_WRITE:  Console.print(F("write"));  break;
        case DCC_TASK_PHASE_VERIFY: Console.print(F("verify")); break;
        default:                    Console.print(F("?"));      break;
    }
    Console.print(F(" step "));
    Console.print(current_step);
    Console.print(F("/"));
    Console.println(estimated_steps);
}

// read1x <cv> <N> — repeat a direct-mode CV read N times and report a
// majority vote. Added 2026-08-30: the underlying per-bit ACK detection is
// working but marginal (occasional single-bit noise flips one bit of the
// byte), and DccServiceModeTaskDirect_read_cv() has no internal retry of
// its own (each of the 8 bit-verifies is a single, un-repeated shot) — this
// adds redundancy at the application layer instead of touching the library.
// Progress callback is deliberately NULL (suppresses per-step spam across
// up to DCC_READ1X_MAX_N repeats).
#define DCC_READ1X_MAX_N 50

static bool _read1x_active = false;
static uint16_t _read1x_cv = 0;
static uint8_t _read1x_total = 0;
static uint8_t _read1x_remaining = 0;
static uint16_t _read1x_tally[256];
static uint8_t _read1x_no_ack_count = 0;

static void _read1x_start_next(void);

static void _read1x_on_complete(dcc_service_mode_result_enum result, uint8_t value) {

    if (result == DCC_SERVICE_MODE_SUCCESS) {
        _read1x_tally[value]++;
    } else {
        _read1x_no_ack_count++;
    }

    _read1x_remaining--;

    if (_read1x_remaining == 0) {

        Console.print(F("  -> read1x cv="));
        Console.print(_read1x_cv);
        Console.print(F(", "));
        Console.print(_read1x_total);
        Console.println(F(" attempts:"));

        uint16_t best_count = 0;
        int best_value = -1;
        for (int v = 0; v < 256; v++) {
            if (_read1x_tally[v] == 0) {
                continue;
            }
            Console.print(F("     value="));
            Console.print(v);
            Console.print(F(" (0x"));
            if (v < 0x10) {
                Console.print('0');
            }
            Console.print(v, HEX);
            Console.print(F("): "));
            Console.print(_read1x_tally[v]);
            Console.println(F(" votes"));
            if (_read1x_tally[v] > best_count) {
                best_count = _read1x_tally[v];
                best_value = v;
            }
        }
        if (_read1x_no_ack_count > 0) {
            Console.print(F("     no-ack/error: "));
            Console.println(_read1x_no_ack_count);
        }

        if (best_value >= 0) {
            Console.print(F("  -> majority value = "));
            Console.print(best_value);
            Console.print(F(" (0x"));
            if (best_value < 0x10) {
                Console.print('0');
            }
            Console.print(best_value, HEX);
            Console.print(F(") with "));
            Console.print(best_count);
            Console.print(F("/"));
            Console.print(_read1x_total);
            Console.println(F(" votes"));
        } else {
            Console.println(F("  -> no successful reads at all"));
        }

        CallbacksCvActivity_record(false, 0, false, _read1x_cv, best_value >= 0 ? (uint8_t)best_value : 0,
                                   best_value >= 0 ? CV_RESULT_OK : CV_RESULT_NO_ACK);

        _read1x_active = false;

    } else {

        _read1x_start_next();

    }

}

static void _read1x_start_next(void) {

    if (!CallbacksCvActivity_direct_read_cv(_read1x_cv, &_read1x_on_complete, NULL)) {
        Console.println(F("  -> read1x FAILED to start a read (busy?) -- aborting remaining attempts"));
        _read1x_active = false;
    }

}

// write1x <cv> <value> <N> — retry a direct-mode CV write (with verify) up
// to N times, stopping at the first SUCCESS. Added 2026-08-30, same
// motivation as read1x: the write's internal verify step is a single,
// un-repeated ACK check, so a real write can occasionally get misreported
// as VERIFY_FAIL by the same per-bit noise that affects reads. Unlike
// read1x's majority vote, the target value here is already known, so
// retry-until-success is the right shape, not a tally -- writing the same
// value again is harmless if an earlier attempt actually did succeed.
#define DCC_WRITE1X_MAX_N 20

static bool _write1x_active = false;
static uint16_t _write1x_cv = 0;
static uint8_t _write1x_value = 0;
static uint8_t _write1x_remaining = 0;
static uint8_t _write1x_attempt = 0;

static void _write1x_start_next(void);

static void _write1x_on_complete(dcc_service_mode_result_enum result, uint8_t value) {

    if (result == DCC_SERVICE_MODE_SUCCESS) {
        Console.print(F("  -> write1x cv="));
        Console.print(_write1x_cv);
        Console.print(F(" value="));
        Console.print(_write1x_value);
        Console.print(F(" SUCCESS on attempt "));
        Console.print(_write1x_attempt);
        Console.print(F("/"));
        Console.println(_write1x_remaining + _write1x_attempt - 1);
        CallbacksCvActivity_record(false, 0, true, _write1x_cv, _write1x_value, CV_RESULT_OK);
        _write1x_active = false;
        return;
    }

    _write1x_remaining--;

    if (_write1x_remaining == 0) {
        Console.print(F("  -> write1x cv="));
        Console.print(_write1x_cv);
        Console.print(F(" value="));
        Console.print(_write1x_value);
        Console.print(F(" FAILED after "));
        Console.print(_write1x_attempt);
        Console.print(F(" attempts, last result: "));
        _print_service_mode_result(result);
        Console.println();
        CallbacksCvActivity_record_service_result(result, value);
        _write1x_active = false;
    } else {
        _write1x_start_next();
    }

}

static void _write1x_start_next(void) {

    _write1x_attempt++;
    if (!CallbacksCvActivity_direct_write_cv(_write1x_cv, _write1x_value, &_write1x_on_complete, NULL)) {
        Console.println(F("  -> write1x FAILED to start a write (busy?) -- aborting remaining attempts"));
        _write1x_active = false;
    }

}

static void _on_detect_complete(dcc_service_mode_result_enum result, uint8_t supported_modes) {
    Console.print(F("  -> "));
    _print_service_mode_result(result);
    Console.print(F(", supported: "));
    if (supported_modes == 0) {
        Console.print(F("none"));
    } else {
        bool first = true;
        if (supported_modes & DCC_SERVICE_MODE_SUPPORTED_DIRECT)   { Console.print(F("direct"));   first = false; }
        if (supported_modes & DCC_SERVICE_MODE_SUPPORTED_PAGED)    { Console.print(first ? F("paged")    : F(", paged"));    first = false; }
        if (supported_modes & DCC_SERVICE_MODE_SUPPORTED_REGISTER) { Console.print(first ? F("register") : F(", register")); first = false; }
        if (supported_modes & DCC_SERVICE_MODE_SUPPORTED_ADDRESS)  { Console.print(first ? F("address")  : F(", address"));  first = false; }
    }
    Console.println();
}

// `detect` reads CV 8 in direct mode first (2026-10-28). With no decoder answering, the library's
// detect goes on to scan paged mode 0-255, register mode 0-255 and address-only mode 1-127, every
// unanswered probe four times: many minutes, with the display kept off its bus the whole time
// (callbacks_cv_activity.h). So the full detect starts only once a decoder has answered, from this
// callback (the read has freed the track before calling back). `detect full` skips the read, for a
// decoder without direct mode.
static void _on_detect_probe_complete(dcc_service_mode_result_enum result, uint8_t value) {
    if (result != DCC_SERVICE_MODE_SUCCESS) {
        Console.print(F("  -> no decoder answers in direct mode ("));
        _print_service_mode_result(result);
        Console.println(F("), so detect stops here; 'detect full' tries paged, register and address-only mode too"));
        return;
    }
    Console.print(F("  -> a decoder answers, CV 8 = "));
    Console.print(value);
    Console.println(F("; now finding its modes, which can take a minute or more"));
    if (!CallbacksCvActivity_detect_mode(&_on_detect_complete)) {
        Console.println(F("  -> FAILED to start the detect (busy?)"));
    }
}

// `enter` and `exit` (2026-10-28; also the Status page's [Programming] button, which types them). The
// library's shared DCC timer is counted per start, not per track: every enter_service_mode() starts
// it once more and every exit_service_mode() stops it once, entered or not, and the 58 us tick (the
// main track's signal, every current reading) stops when the count reaches 0. So every exit here
// follows an enter: `exit` while not entered but powered (as the boot left it until 2026-10-30)
// enters first; not entered and off (as the boot leaves it now) it does nothing. `enter` leaves the
// library alone while entered. The boot's power_on() is never undone,
// so the count never reaches 0 from here and the tick keeps running. `exit` waits out an operation
// (the service-mode core ignores an exit during one, but the library still stops the track's signal
// and power), and forgets a short circuit's cut, so that a later restore (`prot svc on`) does not
// power a track whose signal is stopped: DC. `enter` powers a track a short circuit cut, as the next
// LCC request would. Both start or stop the encoder the tick reads: under Core 1's lock, as in
// callbacks_dcc_cv.cpp's _ensure_service_mode().
// `mcal`'s currents (2026-10-30): mA ("7000"), or A with a point ("7.000"). -1 if it is neither.
static int32_t _console_current_ma(const String &s) {
    if (s.indexOf('.') >= 0) {
        float a = s.toFloat();
        return (a >= 0.0f && a < 100.0f) ? (int32_t) (a * 1000.0f + 0.5f) : -1;
    }
    for (unsigned int i = 0; i < s.length(); i++) {
        if (!isDigit(s[i])) {
            return -1;
        }
    }
    return s.length() ? (int32_t) s.toInt() : -1;
}

static void _console_enter(void) {
    bool entered = DccApplicationCommandStationServiceTrack_is_service_mode_active();
    if (!entered) {
        RP2350DccDriver_lock_shared_resources();
        bool ok = DccApplicationCommandStationServiceTrack_enter_service_mode();
        RP2350DccDriver_unlock_shared_resources();
        if (!ok) {
            Console.println(F("  -> FAILED (busy?)"));
            return;
        }
    }
    CallbacksProtect_service_restore();     // nothing unless a short circuit cut the track
    Console.println(entered ? F("  -> already in service mode") : F("  -> entered service mode"));
}

static void _console_exit(void) {
    bool entered = DccApplicationCommandStationServiceTrack_is_service_mode_active();
    if (!entered && !RP2350DccDriver_svc_track_powered()) {
        Console.println(F("  -> not in service mode, and the programming track is off already"));
        return;
    }
    if (CallbacksCvActivity_operation_running()) {
        Console.println(F("  -> not now: a programming track operation is running"));
        return;
    }
    RP2350DccDriver_lock_shared_resources();
    if (!entered) {
        DccApplicationCommandStationServiceTrack_enter_service_mode();   // the start the exit below stops
    }
    DccApplicationCommandStationServiceTrack_exit_service_mode();
    RP2350DccDriver_unlock_shared_resources();
    CallbacksProtect_service_forget_cut();
    Console.println(F("  -> exited service mode, the programming track off"));
}

#if defined(CS_COMPILE_DIAGNOSTICS)

// How long loop1() takes per iteration (start to start), for the console's `timing`. The RailCom
// bytes of a cutout are read from here, and the next cutout (about 6 ms later) throws away
// what has not been read -- so a loop1 that is ever slow costs replies. Added 2026-09-21.
static uint32_t _loop1_last_us = 0;
static uint32_t _loop1_iterations = 0;
static uint32_t _loop1_max_gap_us = 0;
static uint32_t _loop1_over_2ms = 0;
static uint32_t _loop1_over_6ms = 0;

static void _loop1_stats_clear(void) {
    _loop1_iterations = 0;
    _loop1_max_gap_us = 0;
    _loop1_over_2ms = 0;
    _loop1_over_6ms = 0;
}

static void _loop1_stats_print(void) {
    Console.print(F("loop1: "));
    Console.print(_loop1_iterations);
    Console.print(F(" iterations, longest "));
    Console.print(_loop1_max_gap_us);
    Console.print(F(" us, over 2 ms: "));
    Console.print(_loop1_over_2ms);
    Console.print(F(", over 6 ms: "));
    Console.println(_loop1_over_6ms);
}

#endif /* CS_COMPILE_DIAGNOSTICS */

static void _print_service_mode_help(void) {
    Console.println(F("Commands:"));
    Console.println(F("  enter                        - enter service mode (do this first); also powers"));
    Console.println(F("                                 the programming track after a short circuit"));
    Console.println(F("  exit                         - exit service mode: the programming track off"));
    Console.println(F("                                 (not during an operation)"));
    Console.println(F("  detect                       - probe decoder for supported modes, after a"));
    Console.println(F("                                 direct-mode read of CV 8 has answered"));
    Console.println(F("  detect full                  - the same without that read (with no decoder"));
    Console.println(F("                                 answering: many minutes, the display waiting)"));
    Console.println(F("  read <cv>                    - direct mode: read CV"));
    Console.println(F("  read1x <cv> <N>               - direct mode: read CV N times (max 50),"));
    Console.println(F("                                  report majority-vote value"));
    Console.println(F("  write <cv> <value>           - direct mode: write CV (verified)"));
    Console.println(F("  write1x <cv> <value> <N>      - direct mode: write CV, retry up to N"));
    Console.println(F("                                  times (max 20) until verify succeeds"));
    Console.println(F("  readp <cv>                   - paged mode: read CV"));
    Console.println(F("  writep <cv> <value>          - paged mode: write CV (verified)"));
    Console.println(F("  readr <cv> [type]            - register mode: read CV (0=mobile,1=accessory)"));
    Console.println(F("  writer <cv> <value> [type]   - register mode: write CV (verified)"));
    Console.println(F("  loco <address>               - main track: address a short-address loco"));
    Console.println(F("                                  (speed 0, fwd) and keep re-sending it, so"));
    Console.println(F("                                  RailCom Ch1 (ADR) has something to reply to"));
    Console.println(F("  locostop <address>           - stop re-sending the loco <address> above"));
    Console.println(F("  pom <address> <cv> <value>   - main track: POM CV verify (one-shot); a"));
    Console.println(F("                                  RailCom-aware decoder replies with the CV's"));
    Console.println(F("                                  real value on Channel 2 regardless of match"));
#if defined(DCC_COMPILE_RAILCOM)
    Console.println(F("  rcstats                      - RailCom UART bytes kept (in-window) / discarded"));
    Console.println(F("  rcread <address>              - print latest known RailCom read set for address"));
    Console.println(F("  rcverbose                    - toggle live per-cutout RailCom printing (off by default)"));
    Console.println(F("  presence                     - LCC presence events: addresses tracked, last heard, counters"));
    Console.println(F("  pexit <ms>                   - how long an address may go unheard before its exit event (200-60000)"));
    Console.println(F("  relay                        - boosters' POM replies relayed over LCC (<booster ID>.B0.10): counts"));
#endif
#if defined(DCC_COMPILE_RAILCOM)
    Console.println(F("  pomread <address> <cv>       - LCC ops-mode code path: POM read of a loco's CV over RailCom,"));
    Console.println(F("                                  with the retries JMRI's read gets; prints the result + time"));
    Console.println(F("  pomwrite <address> <cv> <value> - same for a write (sent 4x, then read back to confirm)"));
#endif
    Console.println(F("  cvstatus                     - LCC CV access (JMRI programmer): requests, results, what is running"));
    Console.println(F("  boosters                     - this station's main track and every booster: state, readings, trips"));
    Console.println(F("  booster <n> on|off|reset|ask - control one (n as boosters lists; 0 is this station's main track,"));
    Console.println(F("                                 which sends nothing on LCC); ask: a lost or missing one, again"));
    Console.println(F("  boosters forget              - empty the remembered list (those reporting are listed again)"));
#if defined(CS_COMPILE_DIAGNOSTICS)

    Console.println(F("  timing [clear]               - how long the 58 us DCC tick runs, its jitter, loop1 pace, RailCom read lag and timer lateness"));
    Console.println(F("  msample on | off             - main track current readings on/off (off = main track not measured, no short protection)"));
    Console.println(F("  rcraw arm   then   rcraw     - record the last 40 RailCom cutouts (raw bytes, timer lateness); a POM read/write"));
    Console.println(F("                                  freezes the recording; 'rcraw' prints it"));
#if defined(DCC_COMPILE_RAILCOM)
#endif
    Console.println(F("  pomtrace on | off            - print every POM verify sent and every POM datagram seen, with times"));
    Console.println(F("  pomstrict on | off           - POM reply counts only if its cutout followed OUR read packet (on = default; off = the old address-tag rule)"));
    Console.println(F("  pomrepeat <n>                - send the POM verify packet n times per attempt, 1-16 (experiment; 2 = original)"));

#endif /* CS_COMPILE_DIAGNOSTICS */

    Console.println(F("  mcur                         - track current, peak / average over the last second, both tracks"));
    Console.println(F("  mcur on | off                - the same as one line every second"));
    Console.println(F("  mcal | mcal <loaded> <no load> | mcal clear - main track current: show | refine from the track"));
    Console.println(F("                               supply's current with the load and without | back to the typical"));
    Console.println(F("  prot                         - short circuit protection: rule, state, trips"));
    Console.println(F("  prot on | off                - main track: protect | monitor only (not kept across a reboot)"));
    Console.println(F("  prot svc on | off            - programming track: protect (and power it again if a short cut it) | monitor only"));
    Console.println(F("  meters                       - JMRI track meter reports: settings, last report, count"));
    Console.println(F("  meters trace on | off        - show the reports' CAN frames in the Tx trace"));
    Console.println(F("  roster                       - JMRI's roster as read over WiFi (Pico 2 W build)"));
    Console.println(F("  roster reload                - read JMRI's roster again now"));
    Console.println(F("  roster test                  - the roster reader's self test (replaces the roster)"));
    Console.println(F("  turnouts                     - JMRI's LCC turnouts as read over WiFi, with their states"));
    Console.println(F("  turnouts test                - the turnout reader's self test (replaces the list)"));
    Console.println(F("  clock                        - the layout's fast clock, as reported"));
    Console.println(F("  usb hub | usb console        - the USB port's role (stored): JMRI's LCC hub, or this console"));
#if defined(PICO_CYW43_SUPPORTED)
    Console.println(F("  wifi                         - WiFi: its mode, the network, whether there is a password, the link"));
    Console.println(F("  wifi on | wifi off | wifi ap - WiFi on (joins the network; with none named, the access point),"));
    Console.println(F("                                  off, or the station's own access point (stored, applied at once)"));
    Console.println(F("  wifi ssid <name>             - the network to join: the rest of the line, spaces and all; nothing clears it"));
    Console.println(F("  wifi pass <password>         - its password, 8-63 characters; nothing = an open network"));
    Console.println(F("                                  (the name and password are applied 3 s after the last WiFi change)"));
    Console.println(F("  web                          - the station's web page: its setting, counts, each connection with its TCP state"));
    Console.println(F("  web open | settings | closed - the Web Page setting (stored, applied at once): everything, including a"));
    Console.println(F("                                  firmware update; settings only; or no page at all"));
    Console.println(F("  web screen view | touch | off - the Web Screen setting (stored, applied at once): the display on the"));
    Console.println(F("                                  web page to watch only, to watch and touch, or not at all"));
    Console.println(F("  net | net reset              - lwIP's memory: TCP connections, segments, buffers, heaps, now and at most;"));
    Console.println(F("                                  each TCP connection; reset starts the peaks again"));
    Console.println(F("  net protect on | off         - TEST: whether JMRI's hub connections keep the highest priority (on at boot)"));
#endif
    Console.println(F("  accy                         - DCC gateway: settings and counters"));
    Console.println(F("  accy <n>                     - accessory n's LCC event IDs (closed / thrown)"));
    Console.println(F("  accy <n> c | t               - send accessory n closed / thrown directly (bench)"));
    Console.println(F("  accy x <address> <aspect>    - send an extended accessory (signal aspect) packet directly, and print its event;"));
    Console.println(F("                                  address = the packet address 0-2047 (4 = NMRA user address 1)"));
    Console.println(F("  accy map                     - the Accessory Map: the lines in use, their events and last states"));
    Console.println(F("  accy map <line> a | b        - send line 1-64's value A (closed / aspect A) or B (thrown / aspect B),"));
    Console.println(F("                                  and its event, as the Turnouts page does"));
    Console.println(F("  wdt                          - watchdog: armed?, time left, heartbeats of both cores, what the last reset was"));
    Console.println(F("  wdt hang1 | hang0            - TEST: stop core 1's | core 0's loop on purpose; the board must reset in about 3 s"));
    Console.println(F("  eestress <s> | eestress off  - TEST: write the EEPROM nonstop for s seconds (1-300) outside configuration"));
    Console.println(F("                                  memory; run read1x 1 20 meanwhile to see whether it disturbs ACKs"));
    Console.println(F("                                  and come back with the main track OFF (JMRI's power button switches it on)"));
    Console.println(F("  cfg                          - node ID, EEPROM state, settings, remembered locomotives"));
    Console.println(F("  cfgdefaults                  - settings back to defaults; keeps the node name, remembered locomotives, WiFi, USB port, web page, detector ID"));
    Console.println(F("  factoryreset                 - everything back to defaults (not the node ID), then reboot"));
    Console.println(F("  reboot                       - restart the command station (the main track comes back OFF)"));
    Console.println(F("  trains                       - the train nodes: address, speed, which throttle holds each"));
    Console.println(F("  trains release               - release all: every locomotive stopped and no longer refreshed (throttles keep them)"));
    Console.println(F("  trainsclear                  - empty the remembered-locomotive list (takes effect at next boot)"));
    Console.println(F("  N<12 hex digits>  then  Y    - provision the node ID in the EEPROM, e.g. N05.01.01.01.94.02 or"));
    Console.println(F("                                  N050101019402, then Y (reboots)"));
    Console.println(F("  help                         - this list"));
}

#if defined(PICO_CYW43_SUPPORTED)
// The rest of a console line after its first n words and the one space after them, as typed: a
// `wifi ssid` / `wifi pass` value, which may hold spaces (the tokens split on them). The line has
// been trimmed, so a value cannot end with a space.
static String _console_rest(const String &line, uint8_t n) {

    int i = 0;
    int len = (int)line.length();

    for (uint8_t w = 0; w < n; w++) {
        while (i < len && line[i] == ' ') {
            i++;
        }
        while (i < len && line[i] != ' ') {
            i++;
        }
    }

    if (i < len) {
        i++;   // the one space after the last word
    }

    return line.substring(i);
}
#endif

static void _process_serial_service_mode_commands(void) {

    static String line;

    while (Console.available() > 0) {
        char c = (char)Console.read();
        if (c == '\n' || c == '\r') {
            line.trim();
            if (line.length() > 0) {

                // Tokenize on spaces — small, fixed number of tokens expected.
                String tokens[4];
                uint8_t token_count = 0;
                int start = 0;
                while (start < (int)line.length() && token_count < 4) {
                    int space = line.indexOf(' ', start);
                    if (space == -1) {
                        tokens[token_count++] = line.substring(start);
                        break;
                    }
                    if (space > start) {
                        tokens[token_count++] = line.substring(start, space);
                    }
                    start = space + 1;
                }

                Console.print(F("> "));
                Console.println(line);

                // Node ID provisioning: `N` and the ID's 12 hex digits, then `Y` to confirm. The
                // digits may be split by dots, colons, dashes or spaces, as JMRI shows the ID:
                // N05.01.01.01.94.1A, N 050101019402. Anything else typed in between cancels it --
                // a stale half-finished provisioning must not be confirmable later by a stray Y.
                // A line is an N line when all after its N is digits and those separators, or when
                // its first word is N alone or N and 12 more (a mistyped ID then gets the usage
                // line); `net` is not one.
                uint64_t provision_id = 0;
                int provision_digits = 0;
                bool provision_bad = false;
                bool is_provision_start = false;
                if (line[0] == 'N' || line[0] == 'n') {
                    for (int i = 1; i < (int)line.length(); i++) {
                        const char c = line[i];
                        if (c >= '0' && c <= '9') {
                            provision_id = (provision_id << 4) | (uint64_t)(c - '0');
                        } else if ((c | 0x20) >= 'a' && (c | 0x20) <= 'f') {
                            provision_id = (provision_id << 4) | (uint64_t)((c | 0x20) - 'a' + 10);
                        } else {
                            provision_bad = provision_bad || !(c == '.' || c == ':' || c == '-' || c == ' ');
                            continue;
                        }
                        provision_digits++;
                    }
                    is_provision_start = (!provision_bad && provision_digits > 0) ||
                                         tokens[0].length() == 1 || tokens[0].length() == 13;
                }
                bool is_provision_confirm = (tokens[0] == "Y" || tokens[0] == "y");

                if (NodeIdentity_provision_pending() && !is_provision_start && !is_provision_confirm) {
                    NodeIdentity_cancel_provision();
                    Console.println(F("  (the pending node ID change was cancelled)"));
                }

                if (is_provision_start) {
                    if (provision_bad || provision_digits != 12 || provision_id == 0) {
                        Console.println(F("  usage: N<12 hex digits>, e.g. N05.01.01.01.94.02 or N050101019402"));
                    } else {
                        NodeIdentity_begin_provision(provision_id);
                        char shown[18];
                        snprintf(shown, sizeof(shown), "%02X.%02X.%02X.%02X.%02X.%02X",
                                 (unsigned)(provision_id >> 40) & 0xFF, (unsigned)(provision_id >> 32) & 0xFF,
                                 (unsigned)(provision_id >> 24) & 0xFF, (unsigned)(provision_id >> 16) & 0xFF,
                                 (unsigned)(provision_id >> 8) & 0xFF, (unsigned)provision_id & 0xFF);
                        Console.print(F("  confirm with 'Y' to write node ID "));
                        Console.println(shown);
                    }

                } else if (is_provision_confirm) {
                    if (NodeIdentity_provision_pending()) {
                        // The EEPROM is Core 0's: it does the write, and reboots on success.
                        ConfigMemHelper_request_provision_confirm();
                        Console.println(F("  -> handed to Core 0, which writes the node ID and reboots"));
                    } else {
                        Console.println(F("  nothing to confirm -- send N<12 hex digits> first"));
                    }

                } else if (tokens[0] == "cfg") {
                    ConfigMemHelper_print_status();

                } else if (tokens[0] == "cfgdefaults") {
                    ConfigMemHelper_request_defaults();
                    Console.println(F("  -> handed to Core 0 (resets the settings; it lists what it keeps when done)"));

                } else if (tokens[0] == "factoryreset") {
                    ConfigMemHelper_request_factory_reset();
                    Console.println(F("  -> handed to Core 0 (resets everything but the node ID, then reboots)"));

                } else if (tokens[0] == "reboot") {
                    ConfigMemHelper_request_reboot();

                } else if (tokens[0] == "trains") {
                    if (token_count == 1) {
                        CallbacksTrain_print_status();
                    } else if (token_count == 2 && tokens[1] == "release") {
                        CallbacksTrain_request_release_all();
                        Console.println(F("  -> handed to Core 0"));
                    } else {
                        Console.println(F("  usage: trains | trains release"));
                    }

                } else if (tokens[0] == "trainsclear") {
                    ConfigMemHelper_request_trains_clear();
                    Console.println(F("  -> handed to Core 0 (train nodes that already exist stay until the next reboot)"));

                } else if (tokens[0] == "help") {
                    _print_service_mode_help();

                } else if (tokens[0] == "enter") {
                    _console_enter();

                } else if (tokens[0] == "exit") {
                    _console_exit();

                } else if (tokens[0] == "detect") {
                    bool started;
                    if (token_count >= 2 && tokens[1] == "full") {
                        Console.println(F("  detecting every mode; with no decoder answering this takes many minutes, the display waiting meanwhile"));
                        started = CallbacksCvActivity_detect_mode(&_on_detect_complete);
                    } else {
                        Console.println(F("  detect: a direct-mode read of CV 8 first (a few seconds), then the modes, which can take a minute or more"));
                        started = CallbacksCvActivity_direct_read_cv(8, &_on_detect_probe_complete, NULL);
                    }
                    if (!started) {
                        Console.println(F("  -> FAILED to start (not in service mode, or busy)"));
                    }

                } else if (tokens[0] == "read" && token_count >= 2) {
                    uint16_t cv = (uint16_t)tokens[1].toInt();
                    if (!CallbacksCvActivity_direct_read_cv(cv, &_on_task_complete, &_on_task_progress)) {
                        Console.println(F("  -> FAILED to start (not in service mode, or busy)"));
                    }

                } else if (tokens[0] == "read1x" && token_count >= 3) {
                    if (_read1x_active) {
                        Console.println(F("  -> FAILED (read1x already running)"));
                    } else {
                        uint16_t cv = (uint16_t)tokens[1].toInt();
                        int n = tokens[2].toInt();
                        if (n < 1) {
                            n = 1;
                        } else if (n > DCC_READ1X_MAX_N) {
                            n = DCC_READ1X_MAX_N;
                        }
                        _read1x_cv = cv;
                        _read1x_total = (uint8_t)n;
                        _read1x_remaining = (uint8_t)n;
                        _read1x_no_ack_count = 0;
                        memset(_read1x_tally, 0, sizeof(_read1x_tally));
                        _read1x_active = true;
                        _read1x_start_next();
                    }

                } else if (tokens[0] == "write" && token_count >= 3) {
                    uint16_t cv = (uint16_t)tokens[1].toInt();
                    uint8_t value = (uint8_t)tokens[2].toInt();
                    if (!CallbacksCvActivity_direct_write_cv(cv, value, &_on_task_complete, &_on_task_progress)) {
                        Console.println(F("  -> FAILED to start (not in service mode, or busy)"));
                    }

                } else if (tokens[0] == "write1x" && token_count >= 4) {
                    if (_write1x_active) {
                        Console.println(F("  -> FAILED (write1x already running)"));
                    } else {
                        uint16_t cv = (uint16_t)tokens[1].toInt();
                        uint8_t value = (uint8_t)tokens[2].toInt();
                        int n = tokens[3].toInt();
                        if (n < 1) {
                            n = 1;
                        } else if (n > DCC_WRITE1X_MAX_N) {
                            n = DCC_WRITE1X_MAX_N;
                        }
                        _write1x_cv = cv;
                        _write1x_value = value;
                        _write1x_remaining = (uint8_t)n;
                        _write1x_attempt = 0;
                        _write1x_active = true;
                        _write1x_start_next();
                    }

                } else if (tokens[0] == "readp" && token_count >= 2) {
                    uint16_t cv = (uint16_t)tokens[1].toInt();
                    if (!CallbacksCvActivity_paged_read_cv(cv, &_on_task_complete, &_on_task_progress)) {
                        Console.println(F("  -> FAILED to start (not in service mode, or busy)"));
                    }

                } else if (tokens[0] == "writep" && token_count >= 3) {
                    uint16_t cv = (uint16_t)tokens[1].toInt();
                    uint8_t value = (uint8_t)tokens[2].toInt();
                    if (!CallbacksCvActivity_paged_write_cv(cv, value, &_on_task_complete, &_on_task_progress)) {
                        Console.println(F("  -> FAILED to start (not in service mode, or busy)"));
                    }

                } else if (tokens[0] == "readr" && token_count >= 2) {
                    uint16_t cv = (uint16_t)tokens[1].toInt();
                    dcc_decoder_type_enum type = (token_count >= 3 && tokens[2].toInt() == 1) ? DCC_DECODER_TYPE_ACCESSORY : DCC_DECODER_TYPE_MOBILE;
                    if (!CallbacksCvActivity_register_read_cv(cv, type, &_on_task_complete, &_on_task_progress)) {
                        Console.println(F("  -> FAILED to start (not in service mode, or busy)"));
                    }

                } else if (tokens[0] == "writer" && token_count >= 3) {
                    uint16_t cv = (uint16_t)tokens[1].toInt();
                    uint8_t value = (uint8_t)tokens[2].toInt();
                    dcc_decoder_type_enum type = (token_count >= 4 && tokens[3].toInt() == 1) ? DCC_DECODER_TYPE_ACCESSORY : DCC_DECODER_TYPE_MOBILE;
                    if (!CallbacksCvActivity_register_write_cv(cv, value, type, &_on_task_complete, &_on_task_progress)) {
                        Console.println(F("  -> FAILED to start (not in service mode, or busy)"));
                    }

                } else if (tokens[0] == "loco" && token_count >= 2) {
                    dcc_address_t address = (dcc_address_t)tokens[1].toInt();
                    dcc_packet_t packet;
                    bool ok = DccApplicationCommandStationPacket_load_speed_128(&packet, address, DCC_ADDRESS_SHORT, 0, true)
                            && DccApplicationCommandStationMainTrack_add_to_auto_refresh(&packet, address, DCC_TAG_SPEED, DCC_PRIORITY_SPEED);

                    // Also turn on FL (headlight) -- 2026-08-27: added so
                    // there's something *observable* confirming the decoder
                    // is genuinely receiving and correctly recognizing our
                    // packets as addressed to it, independent of RailCom.
                    // Speed 0 alone gives no visual confirmation at all.
                    dcc_packet_t func_packet;
                    ok = ok && DccApplicationCommandStationPacket_load_func_group_1(&func_packet, address, DCC_ADDRESS_SHORT, 0x10)
                            && DccApplicationCommandStationMainTrack_add_to_auto_refresh(&func_packet, address, DCC_TAG_FUNC_GROUP_1, DCC_PRIORITY_FUNCTION);

                    if (ok) {
                        Console.print(F("  -> addressing loco "));
                        Console.print(address);
                        Console.println(F(" (speed 0, fwd, headlight on), added to auto-refresh"));
                    } else {
                        Console.println(F("  -> FAILED (bad address, or no free scheduler slot)"));
                    }

                } else if (tokens[0] == "pom" && token_count >= 4) {
                    // POM CV verify (long form, NMRA S-9.2.1) -- there's no
                    // separate "read" instruction. A RailCom Channel 2 -aware
                    // decoder echoes the CV's real value via a POM datagram
                    // in reply to a verify regardless of whether <value>
                    // matched, so this is the standard way to "read" a CV on
                    // the main track -- check the result with 'rcread'.
                    dcc_address_t address = (dcc_address_t)tokens[1].toInt();
                    uint16_t cv = (uint16_t)tokens[2].toInt();
                    uint8_t value = (uint8_t)tokens[3].toInt();
#if defined(DCC_COMPILE_RAILCOM)
                    // Clear any earlier cached reply before sending, so a
                    // subsequent 'rcread' can't redisplay a stale value from
                    // an unrelated earlier pom call as if it were fresh.
                    RailcomDatagramDecoder_clear_pom(address);
#endif
                    dcc_packet_t packet;
                    bool ok = DccApplicationCommandStationPacket_load_cv_verify_pom(&packet, address, DCC_ADDRESS_SHORT, cv, value)
                            && DccApplicationCommandStationMainTrack_send_packet(&packet, address, DCC_TAG_CV, DCC_PRIORITY_CV);
                    if (ok) {
                        Console.println(F("  -> POM CV verify sent, check 'rcread <address>' for the reply"));
                    } else {
                        Console.println(F("  -> FAILED (bad address/cv, or no free scheduler slot)"));
                    }

#if defined(DCC_COMPILE_RAILCOM)
                } else if (tokens[0] == "rcstats") {
                    uint32_t kept, discarded;
                    RP2350DccDriver_railcom_uart_stats(&kept, &discarded);
                    Console.print(F("  RailCom UART: kept="));
                    Console.print(kept);
                    Console.print(F(" discarded="));
                    Console.println(discarded);
                    RP2350DccDriver_railcom_print_diag();

                } else if (tokens[0] == "rcread" && token_count >= 2) {
                    uint16_t address = (uint16_t)tokens[1].toInt();
                    RailcomDatagramDecoder_print_read_set(address);

                } else if (tokens[0] == "rcverbose") {
                    bool new_state = !RailcomDatagramDecoder_get_verbose();
                    RailcomDatagramDecoder_set_verbose(new_state);
                    Console.print(F("  RailCom live-stream printing: "));
                    Console.println(new_state ? F("ON") : F("OFF (default) -- rcread/rcstats still work"));

                } else if (tokens[0] == "presence") {
                    CallbacksPresence_print_status();

                } else if (tokens[0] == "relay") {
                    CallbacksRelay_print_status();

                } else if (tokens[0] == "pexit" && token_count >= 2) {
                    uint32_t used = CallbacksPresence_set_exit_timeout_ms((uint32_t)tokens[1].toInt());
                    Console.print(F("  presence exit timeout: "));
                    Console.print(used);
                    Console.println(F(" ms"));
#endif
#if defined(DCC_COMPILE_RAILCOM)
                } else if (tokens[0] == "pomread" && token_count >= 3) {
                    // The same code JMRI's ops-mode programmer reaches through LCC, without
                    // LCC: handy for telling a RailCom/decoder problem from an LCC one.
                    CallbacksDccCv_console_pom(false, (uint16_t)tokens[1].toInt(), (uint16_t)tokens[2].toInt(), 0);

                } else if (tokens[0] == "pomwrite" && token_count >= 4) {
                    CallbacksDccCv_console_pom(true, (uint16_t)tokens[1].toInt(), (uint16_t)tokens[2].toInt(), (uint8_t)tokens[3].toInt());
#endif

                } else if (tokens[0] == "cvstatus") {
                    CallbacksDccCv_print_status();

#if defined(CS_COMPILE_DIAGNOSTICS)

                } else if (tokens[0] == "timing") {
                    if (token_count >= 2 && tokens[1] == "clear") {
                        RP2350DccDriver_timing_clear();
                        CallbacksDccCv_clear_unasked();
                        _loop1_stats_clear();
                        Console.println(F("  timing statistics cleared"));
                    } else {
                        RP2350DccDriver_timing_print();
                        _loop1_stats_print();
#if defined(DCC_COMPILE_RAILCOM)
                        Console.println(F("RailCom capture:"));
                        RP2350DccDriver_railcom_print_diag();
                        CallbacksDccCv_print_unasked();
#endif
                    }

                } else if (tokens[0] == "msample") {
                    if (token_count >= 2 && (tokens[1] == "on" || tokens[1] == "off")) {
                        RP2350DccDriver_set_main_sampling(tokens[1] == "on");
                    }
                    Console.print(F("  main track current sampling: "));
                    Console.println(RP2350DccDriver_main_sampling() ? F("ON") : F("OFF (the main track is not measured, so its short circuit protection cannot trip)"));

                } else if (tokens[0] == "pomstrict") {
                    if (token_count >= 2 && (tokens[1] == "on" || tokens[1] == "off")) {
                        CallbacksDccCv_set_pom_strict(tokens[1] == "on");
                    } else {
                        Console.println(F("  usage: pomstrict on | pomstrict off"));
                    }

                } else if (tokens[0] == "pomrepeat") {
                    if (token_count >= 2) {
                        CallbacksDccCv_set_pom_repeat((uint8_t)tokens[1].toInt());
                    } else {
                        Console.println(F("  usage: pomrepeat <1-16>"));
                    }

                } else if (tokens[0] == "pomtrace") {
                    if (token_count >= 2 && (tokens[1] == "on" || tokens[1] == "off")) {
                        CallbacksDccCv_set_pom_trace(tokens[1] == "on");
                    } else {
                        Console.println(F("  usage: pomtrace on | pomtrace off"));
                    }

#if defined(DCC_COMPILE_RAILCOM)
                } else if (tokens[0] == "rcraw") {
                    if (token_count >= 2 && tokens[1] == "arm") {
                        RP2350DccDriver_railcom_trace_arm();
                        Console.println(F("  recording the last 40 RailCom cutouts; do ONE pomread/pomwrite, then 'rcraw' prints them"));
                    } else {
                        RP2350DccDriver_railcom_trace_print();
                    }

#endif

#endif /* CS_COMPILE_DIAGNOSTICS */

                } else if (tokens[0] == "mcur") {
                    if (token_count == 1) {
                        CallbacksProtect_print_current();
                    } else if (tokens[1] == "on") {
                        CallbacksProtect_set_live(true);
                    } else if (tokens[1] == "off") {
                        CallbacksProtect_set_live(false);
                    } else {
                        Console.println(F("  usage: mcur | mcur on | mcur off"));
                    }

                } else if (tokens[0] == "mcal") {
                    if (token_count == 1) {
                        CallbacksProtect_print_calibration();
                    } else if (token_count == 2 && tokens[1] == "clear") {
                        CallbacksProtect_calibrate_clear();
                    } else if (token_count == 3 && _console_current_ma(tokens[1]) > 0 && _console_current_ma(tokens[2]) >= 0) {
                        CallbacksProtect_calibrate((uint32_t) _console_current_ma(tokens[1]), (uint32_t) _console_current_ma(tokens[2]));
                    } else {
                        Console.println(F("  usage: mcal | mcal <supply current, loaded> <supply current, no load> | mcal clear"));
                        Console.println(F("         (mA, or A with a point: mcal 7000 270, mcal 7.000 0.270)"));
                    }

                } else if (tokens[0] == "prot") {
                    if (token_count == 1) {
                        CallbacksProtect_print_status();
                    } else if (token_count == 2 && tokens[1] == "on") {
                        CallbacksProtect_set_main_enabled(true);
                    } else if (token_count == 2 && tokens[1] == "off") {
                        CallbacksProtect_set_main_enabled(false);
                    } else if (token_count == 3 && tokens[1] == "svc" && (tokens[2] == "on" || tokens[2] == "off")) {
                        CallbacksProtect_set_service_enabled(tokens[2] == "on");
                    } else {
                        Console.println(F("  usage: prot | prot on | prot off | prot svc on | prot svc off"));
                    }

                } else if (tokens[0] == "clock") {
                    CallbacksClock_print_status();

                } else if (tokens[0] == "usb") {
                    if (token_count == 2 && (tokens[1] == "hub" || tokens[1] == "console")) {
                        CallbacksHub_request_usb(tokens[1] == "hub");
                    } else {
                        Console.println(F("  usage: usb hub | usb console"));
                    }

#if defined(PICO_CYW43_SUPPORTED)
                } else if (tokens[0] == "wifi") {
                    // Phase 17a. Checked here, stored and applied by Core 0 (the EEPROM is Core 0's).
                    if (token_count == 1) {
                        ConfigMemHelper_request_wifi_print();
                    } else if (token_count == 2 && (tokens[1] == "on" || tokens[1] == "off" || tokens[1] == "ap")) {
                        ConfigMemHelper_request_wifi_mode(tokens[1] == "on" ? CSCFG_WIFI_ON : tokens[1] == "ap" ? CSCFG_WIFI_AP : CSCFG_WIFI_OFF);
                    } else if (tokens[1] == "ssid") {
                        String ssid = _console_rest(line, 2);
                        if (ConfigMemHelper_wifi_ssid_valid(ssid.c_str())) {
                            ConfigMemHelper_request_wifi_ssid(ssid.c_str());
                        } else {
                            Console.println(F("  a network name is 32 printable characters at most"));
                        }
                    } else if (tokens[1] == "pass") {
                        String password = _console_rest(line, 2);
                        if (ConfigMemHelper_wifi_password_valid(password.c_str())) {
                            ConfigMemHelper_request_wifi_password(password.c_str());
                        } else {
                            Console.println(F("  a password is 8 to 63 printable characters, or nothing for an open network"));
                        }
                    } else {
                        Console.println(F("  usage: wifi | wifi on | wifi off | wifi ap | wifi ssid <name> | wifi pass <password>"));
                    }

                } else if (tokens[0] == "web") {
                    if (token_count == 1) {
                        CallbacksWeb_request_print();  // Phase 17b: printed by Core 0, which owns the connections
                    } else if (token_count == 2 && (tokens[1] == "open" || tokens[1] == "settings" || tokens[1] == "closed")) {
                        // Phase 17d: stored and applied by Core 0
                        ConfigMemHelper_request_web_mode(tokens[1] == "open" ? CSCFG_WEB_OPEN
                                                         : tokens[1] == "settings" ? CSCFG_WEB_SETTINGS : CSCFG_WEB_CLOSED);
                    } else if (token_count == 3 && tokens[1] == "screen"
                               && (tokens[2] == "view" || tokens[2] == "touch" || tokens[2] == "off")) {
                        // Phase 20b: stored by Core 0; the web server follows it at the next request
                        ConfigMemHelper_request_web_screen(tokens[2] == "view" ? CSCFG_SCREEN_VIEW
                                                           : tokens[2] == "touch" ? CSCFG_SCREEN_TOUCH : CSCFG_SCREEN_OFF);
                    } else {
                        Console.println(F("  usage: web | web open | web settings | web closed | web screen view | touch | off"));
                    }

                } else if (tokens[0] == "net") {
                    // 2026-10-14: printed and cleared by Core 0, which owns lwIP.
                    if (token_count == 1) {
                        NetDiag_request_print();
                    } else if (token_count == 2 && tokens[1] == "reset") {
                        NetDiag_request_reset();
                    } else if (token_count == 3 && tokens[1] == "protect" && (tokens[2] == "on" || tokens[2] == "off")) {
                        CallbacksHub_set_protect(tokens[2] == "on");
                        Console.println(tokens[2] == "on" ? F("  JMRI's hub connections: protected")
                                                          : F("  JMRI's hub connections: NOT protected until `net protect on` or a reboot (bench only)"));
                    } else {
                        Console.println(F("  usage: net | net reset | net protect on | net protect off"));
                    }
#endif

                } else if (tokens[0] == "turnouts") {
                    if (token_count == 1) {
                        JmriLink_request_turnouts_print();
                    } else if (token_count == 2 && tokens[1] == "test") {
                        JmriLink_request_turnouts_self_test();
                    } else {
                        Console.println(F("  usage: turnouts | turnouts test   (roster reload reads them again)"));
                    }

                } else if (tokens[0] == "roster") {
                    if (token_count == 1) {
                        JmriLink_request_print();
                    } else if (token_count == 2 && tokens[1] == "reload") {
                        JmriLink_request_reload();
                    } else if (token_count == 2 && tokens[1] == "test") {
                        JmriLink_request_self_test();
                    } else {
                        Console.println(F("  usage: roster | roster reload | roster test"));
                    }

                } else if (tokens[0] == "boosters") {
                    if (token_count == 1) {
                        CallbacksBoosters_request_print();
                    } else if (token_count == 2 && tokens[1] == "forget") {
                        ConfigMemHelper_request_boosters_forget();
                    } else {
                        Console.println(F("  usage: boosters | boosters forget"));
                    }

                } else if (tokens[0] == "booster") {
                    long n = (token_count == 3) ? tokens[1].toInt() : -1;
                    booster_cmd_t cmd = (booster_cmd_t)0;
                    if (token_count == 3) {
                        if (tokens[2] == "on") cmd = BOOSTER_CMD_ON;
                        else if (tokens[2] == "off") cmd = BOOSTER_CMD_OFF;
                        else if (tokens[2] == "reset") cmd = BOOSTER_CMD_RESET;
                        else if (tokens[2] == "ask") cmd = BOOSTER_CMD_ASK;
                    }
                    if (cmd != 0 && n >= 0 && n <= BOOSTERS_MAX && (n > 0 || tokens[1] == "0")) {
                        CallbacksBoosters_request((uint8_t)n, cmd);
                    } else {
                        Console.println(F("  usage: booster <n> on|off|reset|ask  (n as `boosters` lists them; 0 is this station's main track)"));
                    }

                } else if (tokens[0] == "meters") {
                    if (token_count == 1) {
                        CallbacksMeters_print_status();
                    } else if (token_count == 3 && tokens[1] == "trace" && (tokens[2] == "on" || tokens[2] == "off")) {
                        CallbacksMeters_set_trace(tokens[2] == "on");
                    } else {
                        Console.println(F("  usage: meters | meters trace on | meters trace off"));
                    }

                } else if (tokens[0] == "accy") {
                    if (token_count == 1) {
                        CallbacksAccessory_print_status();
                    } else if (token_count == 2 && tokens[1] == "map") {
                        CallbacksAccyMap_print_lines();
                    } else if (token_count == 4 && tokens[1] == "map" && (tokens[3] == "a" || tokens[3] == "b")
                               && tokens[2].toInt() >= 1 && tokens[2].toInt() <= CSCFG_MAP_LINES) {
                        CallbacksAccyMap_request_command((uint8_t)(tokens[2].toInt() - 1), tokens[3] == "b");
                    } else if (token_count == 4 && tokens[1] == "x") {
                        CallbacksAccessory_console_extended((uint16_t)tokens[2].toInt(), (uint8_t)tokens[3].toInt());
                    } else if (token_count == 2) {
                        CallbacksAccessory_print_events((uint16_t)tokens[1].toInt());
                    } else if (token_count == 3 && (tokens[2] == "c" || tokens[2] == "t")) {
                        CallbacksAccessory_console_command((uint16_t)tokens[1].toInt(), tokens[2] == "c");
                    } else {
                        Console.println(F("  usage: accy | accy <n> | accy <n> c | accy <n> t | accy x <address> <aspect> | accy map | accy map <line> a|b"));
                    }

                } else if (tokens[0] == "eestress") {
                    // Bench, 2026-10-14: does EEPROM traffic disturb the programming track's ACK
                    // measurement? Core 0 does the writing (the EEPROM is Core 0's).
                    if (token_count == 2 && tokens[1] == "off") {
                        ConfigMemHelper_request_eeprom_stress(0);
                    } else if (token_count == 2 && tokens[1].toInt() > 0) {
                        ConfigMemHelper_request_eeprom_stress((uint16_t)min(tokens[1].toInt(), 300L));
                    } else {
                        Console.println(F("  usage: eestress <seconds 1-300> | eestress off"));
                    }

                } else if (tokens[0] == "wdt") {
                    if (token_count == 1) {
                        CallbacksWatchdog_print_status();
                    } else if (token_count == 2 && tokens[1] == "hang1") {
                        CallbacksWatchdog_hang_core(1);   // does not return
                    } else if (token_count == 2 && tokens[1] == "hang0") {
                        CallbacksWatchdog_hang_core(0);
                    } else {
                        Console.println(F("  usage: wdt | wdt hang1 | wdt hang0"));
                    }

                } else if (tokens[0] == "locostop" && token_count >= 2) {
                    dcc_address_t address = (dcc_address_t)tokens[1].toInt();
                    DccApplicationCommandStationMainTrack_remove_from_auto_refresh(address);
                    Console.print(F("  -> stopped re-sending loco "));
                    Console.println(address);

                } else {
                    Console.println(F("  unrecognized command, type 'help'"));
                }
            }
            line = "";
        } else {
            line += c;
        }
    }
}

// ============================================================================
// Core 0 — LCC/CAN stack (Phase 4 step 2; configuration memory, CDI and node ID: step 5)
// ============================================================================

// Node ID (Phase 4 step 5): the ID provisioned in the protected EEPROM region
// (src/config/node_identity.*, LCC_NODE_STANDARD.md §7.1) when there is one --
// send `N<12 hex digits>` then `Y` on the serial console to set it. This
// constant is only the FALLBACK for a board that has not been provisioned (or
// whose EEPROM does not answer): the boot log says which one was used, and a
// bench full of unprovisioned boards would all claim the same ID, so give each
// its own before relying on this.
//
// 05:01:01:01:94 is Bob Gamble's assigned OpenLCB ID prefix (see the other
// nodes' own NODE_ID_DEFAULT); trailing byte 0x01 is a placeholder pending
// confirmation -- every other node has already claimed a distinct byte
// (Turntable 0x19, Roundhouse 0x36, Clock_Lights 0x00, PixelLights 0xFF,
// Booster 0x50), so 0x01 doesn't collide with any of them.
//
// CAUTION: these are all the same physical v3.0 board. An EEPROM last
// programmed by ANOTHER node's firmware carries THAT node's provisioned ID, and
// this firmware will adopt it -- check the ID in the boot log before putting a
// re-used board on a live bus.
#define NODE_ID_DEFAULT 0x050101019401

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"

static const can_config_t can_config = {
    .transmit_raw_can_frame  = &RPiPicoCanDriver_transmit_raw_can_frame,
    .is_tx_buffer_clear      = &RPiPicoCanDriver_is_can_tx_buffer_clear,
    .lock_shared_resources   = &RPiPicoDrivers_lock_shared_resources,
    .unlock_shared_resources = &RPiPicoDrivers_unlock_shared_resources,
    .on_rx                   = &CallbacksCan_on_rx,
    .on_tx                   = &CallbacksCan_on_tx,
    .on_alias_change         = &CallbacksCan_on_alias_change,
};

static const openlcb_config_t openlcb_config = {
    .lock_shared_resources   = &RPiPicoDrivers_lock_shared_resources,
    .unlock_shared_resources = &RPiPicoDrivers_unlock_shared_resources,
    // Node-aware wrappers around the EEPROM driver (src/config/config_mem_helper.h):
    // only the command station node has configuration memory, not the train nodes.
    .config_mem_read         = &ConfigMemHelper_config_mem_read,
    .config_mem_write        = &ConfigMemHelper_config_mem_write,
    .reboot                  = &RPiPicoDrivers_reboot,
    .factory_reset           = &CallbacksConfigMem_factory_reset,

    // Phase 4 steps 4b/4c (2026-09-20) -- CV access, LCC memory space 0xF8. The
    // command station node is the DCC programming track: these run its requests
    // on the service-mode engine (see callbacks_dcc_cv.h). Requests for a TRAIN
    // node (ops mode / POM) are step 4d and go to the FAKE bench stub until then
    // (callbacks_dcc_cv_stub.h). Declared right after the memory-configuration
    // fields in openlcb_config.h (before on_100ms_timer), so it belongs exactly
    // here for C++ designator order.
    .dcc_cv_read             = &CallbacksDccCv_read,
    .dcc_cv_write            = &CallbacksDccCv_write,

    // Phase 9 (2026-09-22) -- LCC Firmware Upgrade Protocol, space 0xEF. See
    // src/application_callbacks/callbacks_firmware.h. cleanup_before_handoff is left unset
    // (optional, NULL-guarded by the library): the "handoff" here is arduino-pico's own OTA
    // Bootloader stage taking over on reboot, not an explicit jump this application performs.
    // Declared between dcc_cv_write and on_100ms_timer in openlcb_config.h, so it belongs
    // exactly here for C++ designator order.
    .freeze                  = &Callbacks_freeze,
    .unfreeze                = &Callbacks_unfreeze,
    .firmware_write          = &Callbacks_write_firmware,

    // Phase 16: a Verified Node ID tells a missing booster on the bus from one that is not. Declared
    // between firmware_write and on_100ms_timer in openlcb_config.h, so it belongs here.
    .on_verified_node_id     = &CallbacksBoosters_on_verified_node_id,

    .on_100ms_timer          = &CallbacksOlcb_on_100ms_timer,

    // 2026-09-20 -- JMRI's power button produces Emergency Off / Clear
    // Emergency Off; this is what actually switches the main track. See
    // src/application_callbacks/callbacks_power.h. Declared between
    // on_100ms_timer and the on_train_* fields in openlcb_config.h, so it
    // belongs exactly here for C++ designator order.
    .on_consumed_event_pcer  = &_on_consumed_event_pcer,
    .on_pc_event_report      = &_on_pc_event_report,   // every PCER, registered or not: turnout states (15c), the Accessory Map (19b)
    .on_pc_event_report_with_payload = &_on_pc_event_report_with_payload,   // every PCER with payload: boosters' POM replies (4e), status and meters (16)

    // Phase 4 step 3 (2026-09-19) -- LCC Traction Protocol <-> OpenDccCLib
    // scheduler bridge. See src/application_callbacks/callbacks_train.h's
    // own header comment for why only the receive-side (train) callbacks
    // are wired, not the throttle-side ones OpenLcbApplicationTrain.h also
    // offers.
    //
    // Field order below must match openlcb_config_t's own declaration order
    // in src/openlcb/openlcb_config.h -- unlike C, C++ designated
    // initializers must appear in declaration order, and this struct is
    // compiled as C++ (.ino). Verified directly against the header, not
    // just re-typed from memory, after getting this wrong once already.
    .on_train_speed_changed              = &CallbacksTrain_on_speed_changed,
    .on_train_function_changed           = &CallbacksTrain_on_function_changed,
    .on_train_emergency_entered          = &CallbacksTrain_on_emergency_entered,
    .on_train_emergency_exited           = &CallbacksTrain_on_emergency_exited,
    .on_train_controller_assigned        = &CallbacksTrain_on_controller_assigned,
    .on_train_controller_released        = &CallbacksTrain_on_controller_released,
    .on_train_listener_changed           = &CallbacksTrain_on_listener_changed,
    .on_train_heartbeat_timeout          = &CallbacksTrain_on_heartbeat_timeout,
    .on_train_controller_assign_request  = &CallbacksTrain_on_controller_assign_request,
    .on_train_controller_changed_request = &CallbacksTrain_on_controller_changed_request,
    .on_train_search_matched             = &CallbacksTrain_on_search_matched,
    .on_train_search_no_match_with_allocate = &CallbacksTrain_on_search_no_match_with_allocate,
};

#pragma GCC diagnostic pop

// Factory reset button gesture (LCC_NODE_STANDARD.md §7.2): Blue + Gold held together for 2 s at
// boot. Only on a board whose buttons are real buttons (CS_HAS_RESET_BUTTONS, BoardSettings.h: the
// integrated board, gp14/gp15); on the v3.0 board their pins are MAIN_nFAULT and SVC_CS and the
// gesture is left out. Runs first thing in setup(), before the display takes gp14 (DISPLAY_RST).
// It only detects the gesture: the reset needs the EEPROM, so setup() does it right after
// ConfigMemHelper_initialize(), with the console's `factoryreset` function. True = reset.
static bool _check_factory_reset_gesture(void) {

#if defined(CS_HAS_RESET_BUTTONS)

    pinMode(BLUE_BUTTON_PIN, INPUT_PULLUP);
    pinMode(GOLD_BUTTON_PIN, INPUT_PULLUP);

    if (digitalRead(BLUE_BUTTON_PIN) != LOW || digitalRead(GOLD_BUTTON_PIN) != LOW) {

        return false;   // not held -- normal boot

    }

    Console.println(F("Blue+Gold held at boot -- hold 2 s to reset everything but the node ID (release to cancel)..."));

    uint32_t start_ms = millis();

    while (digitalRead(BLUE_BUTTON_PIN) == LOW && digitalRead(GOLD_BUTTON_PIN) == LOW) {

        if (millis() - start_ms >= 2000) {

            Console.println(F("  -> factory reset requested; it is done once the configuration memory is up"));
            return true;

        }

        delay(20);

    }

    Console.println(F("  -> released early, factory reset cancelled"));

#endif

    return false;
}

void setup() {

    Serial.begin(115200);
    delay(2000);  // give the USB CDC port time to enumerate before printing

    Console.println();
    Console.println(F("LCC_RPiPico_CommandStation -- DCC command station with RailCom, and an LCC node"));
    Console.println(F("Configuration memory (CDI, settings, remembered locomotives) and the node ID live in the I2C EEPROM -- see below."));
    Console.println(F("Main track: OFF at boot -- JMRI's power button or the display's turns it on."));
    Console.println(F("Programming track: OFF at boot -- the first programming request powers it."));
    Console.println(F("Type 'help' for service-mode CV read/write commands (Core 1's serial console)."));
    Console.println(F("LCC CV access (memory space 0xF8): this node is the DCC programming track for JMRI's"));
    Console.println(F("service-mode programmer (direct mode, service track); a train node's 0xF8 is JMRI's"));
    Console.println(F("ops-mode programmer (POM over RailCom, main track) -- 'cvstatus' shows what it has done."));
#if DCC_CV_BENCH_STUB
    Console.println(F("*** ...EXCEPT that DCC_CV_BENCH_STUB is 1: a TRAIN node's 0xF8 answers FAKE values,"));
    Console.println(F("*** nothing is read from or written to any decoder. See callbacks_dcc_cv_stub.h."));
#endif
#if defined(CS_COMPILE_DIAGNOSTICS)
    Console.println(F("*** DIAGNOSTICS BUILD (CS_COMPILE_DIAGNOSTICS in BoardSettings.h): 'timing', 'msample', 'rcraw',"));
    Console.println(F("*** 'pomtrace', 'pomstrict' and 'pomrepeat' are available and the 58 us DCC tick is being timed."));
    Console.println(F("*** 'msample off' switches the main track short circuit protection blind. Not for normal use."));
#endif
    // Phase 17d: what this image is. Its CRC-32 is that of the .bin from the same build, however it
    // was loaded; working it out here (some 50 ms) keeps it off the web page's first request.
    {
        char crc_text[12];
        snprintf(crc_text, sizeof(crc_text), "%08lx", (unsigned long)FirmwareIdentity_image_crc());
        Console.print(F("Firmware: "));
        Console.println(FirmwareIdentity_marker);
        Console.print(F("  image "));
        Console.print(FirmwareIdentity_image_size());
        Console.print(F(" bytes, CRC-32 "));
        Console.println(crc_text);
    }
    Console.println();

    // Says so, loudly, if the previous reset was the watchdog (the main track then stays off).
    CallbacksWatchdog_print_boot_report();

    // Blue + Gold held at boot (the integrated board only) -- before anything else touches their
    // pins. The watchdog is not armed yet (it waits for both loops), so the 2 s hold is safe.
    bool factory_reset_gesture = _check_factory_reset_gesture();

#if defined(DCC_COMPILE_RAILCOM)
    // int_v2: gp15 has been the Gold button until now; from here it is RC_DIR, the RailCom detector's
    // direction output (BoardSettings.h, RAILCOM_DIR_PIN). Does nothing on the other boards.
    RP2350DccDriver_railcom_dir_initialize();
#endif

    RPiPicoCanDriver_initialize();
    RPiPicoDriver_initialize();

    CanConfig_initialize(&can_config);
    OpenLcbConfig_initialize(&openlcb_config);

    CallbacksOlcb_initialize();

    // The node ID comes from the protected EEPROM region if this board has been provisioned,
    // else the compiled-in fallback (which is loud about it, per LCC_NODE_STANDARD.md §7.1).
    uint64_t node_id = NodeIdentity_read();
    bool provisioned = (node_id != 0);

    if (!provisioned) {
        Console.println(F("*** Node identity not provisioned in the EEPROM's protected region ***"));
        Console.println(F("Using the built-in NODE_ID_DEFAULT for this boot. Provision a permanent ID with 'N<12 hex digits>' then 'Y'."));
        node_id = NODE_ID_DEFAULT;
    }

    NodeIdentity_set_boot_state(node_id, provisioned);

    // The main track's current refinement for this board, kept with the node ID (rp2350_dcc_driver.h,
    // `mcal`), on top of the hardware's typical scaling.
    uint16_t main_cal = NodeIdentity_read_main_current_cal();
    if (main_cal != 0) {
        if (RP2350DccDriver_set_main_current_cal(main_cal)) {
            Console.print(F("Main track current refined for this board ('mcal'): x"));
            Console.println((float) main_cal / (float) RP2350DCC_MAIN_CAL_ONE, 4);
        } else {
            Console.println(F("*** The main track current refinement in the EEPROM is out of range: ignored"));
        }
    }

    Console.println(F("Creating LCC node..."));
    // Firmware upgrade through LCC is advertised only if LittleFS can take a new image
    // (callbacks_firmware.h); otherwise the node goes without it.
    openlcb_node_t *command_station_node = OpenLcbConfig_create_node(node_id, CallbacksFirmware_node_parameters(&OpenLcbUserConfig_node_parameters));

    // The LCC hub's links (USB, and WiFi on a Pico 2 W build) -- before the USB setting is applied below.
    CallbacksHub_initialize(command_station_node);

    // The web page's configuration memory is this node's (Phase 17b; it starts with WiFi).
    CallbacksWeb_initialize(command_station_node);

    // Loads the settings and the remembered-locomotive list from the EEPROM (or writes the
    // defaults if it is blank or laid out by another firmware). Everything below that reads a
    // setting comes after this, and so does the first OpenLcbConfig_run().
    ConfigMemHelper_initialize(command_station_node);

    // The factory reset the button gesture asked for (above): the console's `factoryreset`, done
    // here now that the EEPROM is up, so nothing below reads the old settings and no reboot is needed.
    if (factory_reset_gesture) {

        Console.println(ConfigMemHelper_reset_and_write_default()
                        ? F("Factory reset done: everything back to defaults (the node ID is kept)")
                        : F("*** Factory reset FAILED -- the EEPROM did not take the write; running on compiled-in defaults, nothing will be saved"));

    }

    // The console has been held in RAM since boot (console_out.h): now that the settings are
    // known, USB is either the console again (everything printed so far is replayed there) or the
    // LCC hub for JMRI, and then the console stays on the display (callbacks_hub.h).
    CallbacksHub_set_usb(ConfigMemHelper_usb_hub());

    ConfigMemHelper_print_status();

    // Register the power events on this node before its first login pass, so
    // they are announced with the rest of its identity.
    CallbacksPower_initialize(command_station_node);

    // Same for the "this node is a DCC programming track" event, which is how
    // JMRI's service-mode programmer finds it.
    CallbacksDccCv_initialize(command_station_node);

#if defined(DCC_COMPILE_RAILCOM)
    // Declare the DCC Detection event range on this node before its first login
    // pass, so it is announced with the rest of its identity.
    CallbacksPresence_initialize(command_station_node);
#endif

    // The JMRI meter report event, likewise before the first login pass -- see callbacks_meters.h.
    CallbacksMeters_initialize(command_station_node);

    // The Turnouts page sends and follows LCC turnout events as this node (Phase 15c).
    CallbacksTurnouts_initialize(command_station_node);

    // The layout's fast clock, as a Broadcast Time consumer -- before the first login pass, since it
    // registers the clock's event ranges (callbacks_clock.h).
    CallbacksClock_initialize(command_station_node);

    // The DCC gateway's two accessory event ranges, likewise -- see callbacks_accessory.h.
    CallbacksAccessory_initialize(command_station_node);

    // The Accessory Map listens and reports as this node (Phase 19b, callbacks_accy_map.h).
    CallbacksAccyMap_initialize(command_station_node);
    CallbacksRelay_initialize(command_station_node);   // boosters' POM replies: the station node's copy only
    CallbacksBoosters_initialize(command_station_node);   // the boosters' status records and controls (Phase 16)

    // The status display's throttle drives the local train nodes as this node -- see callbacks_throttle.h.
    CallbacksThrottle_initialize(command_station_node);

    // Re-create the train nodes of the locomotives remembered in the EEPROM, so the alias
    // JMRI has cached for a throttle that is still open survives a reboot -- see
    // callbacks_train.cpp.
    CallbacksTrain_create_boot_nodes();

#if defined(STATUS_DISPLAY_ENABLED)
    // Last thing in setup(), deliberately: the node's own identity/events are already fully
    // registered above, so if this hangs (see STATUS_DISPLAY_ENABLED's own comment in
    // BoardSettings.h for why it can), as little as possible was skipped first. Does NOT fully
    // protect loop() from being reached -- see that same comment.
    StatusDisplay_setup();
#endif
}

void loop() {

    // Heartbeat for the watchdog (callbacks_watchdog.h), first thing.
    CallbacksWatchdog_core0_tick();

    ConsoleOut_usb_poll();      // what USB brought, for the console on Core 1 (console_out.h)

    RPiPicoCanDriver_process_receive();

    // The LCC hub (Phase 14): JMRI's frames from USB onto the bus and to this station's nodes.
    CallbacksHub_run();

    OpenLcbConfig_run();

    // Sends the Emergency Off / Clear Emergency Off Core 1 queued when the short circuit
    // protection cut the main track or a retry restored it -- see callbacks_power.h.
    CallbacksPower_run();

    // Carries out what Core 1's serial console asked of the EEPROM (node ID provisioning,
    // config reset, clearing the locomotive list) -- the EEPROM is Core 0's alone.
    ConfigMemHelper_run();

    // Hands the service-mode results Core 1 produced to the library, which sends
    // the CV reply datagrams -- see callbacks_dcc_cv.h for why it is a hand-off.
    CallbacksDccCv_run();

    // BENCH STUB (fake data, train nodes only): completes the deferred 0xF8 CV requests that are due.
    CallbacksDccCvStub_run();

    // Restores main track power on its own if a firmware upgrade session goes quiet without a
    // real Unfreeze -- see callbacks_firmware.h (bench-confirmed 2026-09-22: without this, the
    // hold never lifts on its own).
    CallbacksFirmware_run();

#if defined(DCC_COMPILE_RAILCOM)
    // Sends the presence events Core 1's RailCom tracker queued -- see
    // callbacks_presence.h for why it is a hand-off and not a direct call.
    CallbacksPresence_run();
#endif

    // Sends the track current / voltage report to JMRI's meter window when it is due.
    CallbacksMeters_run();

    // Sends a Train Search reply for a node created by an allocate search, once it has logged in.
    CallbacksTrain_run();

    // The status display's throttle: advances its selection and sends its pending commands.
    CallbacksThrottle_run();

    // Phase 15: reads JMRI's roster over WiFi once a JMRI is connected, and the console's roster requests.
    JmriLink_run();

    // Phase 17b: the station's web page (Pico 2 W build), served without waiting on any client.
    CallbacksWeb_run();

    // The console's `net` (2026-10-14): lwIP's pools sampled for their peaks while WiFi is up.
    NetDiag_run();

    // Phase 15c: sends the Turnouts page's queued turnout events.
    CallbacksTurnouts_run();

    // Phase 19b: the Accessory Map's own reports, its refresh, and the console's `accy map` requests.
    CallbacksAccyMap_run();

    // The fast clock's startup query and the Status page's Start/Stop.
    CallbacksClock_run();

    // Phase 16: the boosters' table (lost, missing, asking), the controls to send, the console's requests.
    CallbacksBoosters_run();

#if defined(STATUS_DISPLAY_ENABLED)
    // Polls touch, redraws whatever status changed -- see StatusDisplay.h.
    StatusDisplay_run();
#endif
}

// ============================================================================
// Core 1 — all DCC timing-critical work
// ============================================================================

void setup1() {

    RP2350DccDriver_initialize();
    DccConfig_initialize(&dcc_config);

#if defined(DCC_COMPILE_RAILCOM)
    // Every reconstructed RailCom decoder address goes to the LCC presence tracker.
    RailcomDatagramDecoder_set_address_callback(&CallbacksPresence_on_address_confirmed);

    // Every decoded Channel 2 POM datagram (a decoder's answer to a POM CV read) goes to
    // the LCC CV access code, which is waiting for one after a JMRI ops-mode read/write.
    RailcomDatagramDecoder_set_pom_callback(&CallbacksDccCv_on_pom_datagram);
#endif

    // The main track starts OFF (the user, 2026-10-02): JMRI's power button, the display's, or any
    // node's Clear Emergency Off turns it on (callbacks_power.*), and Core 0 announces Emergency Off
    // at login so JMRI shows it off. After a watchdog reset it is also held off until the layout
    // asks for power again (callbacks_watchdog.h and callbacks_power.h say why).
    if (CallbacksWatchdog_boot_hold_off()) {

        CallbacksPower_hold_off_after_watchdog();

    }

    // Service track. power_on() starts the library's shared DCC timer, the start that is never undone
    // (`enter` / `exit` above say why), and the service track's encoder. The programming track itself
    // starts OFF (the user, 2026-10-30): power_on() also powers it, so its bridge is put back to sleep
    // at once. The first programming request from LCC or the display powers it (enter_service_mode()),
    // and callbacks_dcc_cv waits a second for a decoder to wake before asking it anything; the
    // console's `enter` and the Status page's [Programming] power it too. Meanwhile GP28 reads the
    // supply on the alt v2 board (CS_HAS_VM_SENSE), which it can only do while this track is off.
    DccApplicationCommandStationServiceTrack_power_on();
    RP2350DccDriver_svc_track_power_set(false);

    // The main track's DCC stream, from here on, with the track off as well as on (2026-11-02): the
    // LCC cable's repeater follows the same two pins, so a booster keeps its DCC and its cutouts.
    // Interrupts off because the tick already runs, as in callbacks_power.cpp.
    RP2350DccDriver_lock_shared_resources();
    DccApplicationCommandStationMainTrack_power_on();
    RP2350DccDriver_unlock_shared_resources();

    // Short circuit protection and the current monitor (Phase 5): the tick runs, so start the
    // first measurement window now (both tracks are off; each is measured while powered). Runs on the compiled-in settings until Core 0
    // has loaded the configuration from the EEPROM (callbacks_protect.h).
    CallbacksProtect_initialize();
}

void loop1() {

    static uint32_t last_100ms = 0;

    // Heartbeat for the watchdog, and the feeding of it while Core 0 keeps running
    // (callbacks_watchdog.h), first thing.
    CallbacksWatchdog_core1_tick();

#if defined(CS_COMPILE_DIAGNOSTICS)

    {
        uint32_t now_us = micros();

        if (_loop1_last_us != 0) {
            uint32_t gap = now_us - _loop1_last_us;
            _loop1_iterations++;
            if (gap > _loop1_max_gap_us) {
                _loop1_max_gap_us = gap;
            }
            if (gap > 2000) {
                _loop1_over_2ms++;
            }
            if (gap > 6000) {
                _loop1_over_6ms++;
            }
        }

        _loop1_last_us = now_us;
    }

#endif /* CS_COMPILE_DIAGNOSTICS */

    // Core 0's LCC callbacks only REQUEST a main track power change; it is
    // applied here, on the core that owns the DCC encoder/timer state (see
    // callbacks_power.h).
    CallbacksPower_apply_requested_state();

    // Judges the track currents (main and programming) and cuts the power on a short circuit;
    // see callbacks_protect.h. After the line above, so a power-on request that lifts a
    // trip's hold is applied first.
    CallbacksProtect_run();

    // Starts a CV read/write JMRI asked for on the programming track; the rest is
    // driven by the service-mode engine's completion callbacks (callbacks_dcc_cv.h).
    CallbacksDccCv_dcc_run();

#if defined(DCC_COMPILE_RAILCOM)
    CallbacksPresence_tick();   // ages out RailCom addresses that stopped answering
    CallbacksRelay_run();       // POM replies relayed by boosters, into the ops-mode programmer (4e)
#endif

    // The speed/function/e-stop updates Core 0's train callbacks queued: applied here, on
    // the core that runs the scheduler, just before it runs (callbacks_train.h).
    CallbacksTrain_dcc_run();

    // The DCC gateway's accessory commands and their off packets (callbacks_accessory.h).
    CallbacksAccessory_dcc_run();

    DccConfig_run();

    uint32_t now = millis();
    if (now - last_100ms >= 100) {
        last_100ms += 100;
        DccConfig_100ms_timer_tick();
    }

    // Serial debug command interface (see the comment block above the dcc_config
    // struct) -- has to run on this core, not Core 0's loop(), since it calls
    // directly into the same Core-1-owned DCC state DccConfig_run() drives.
    _process_serial_service_mode_commands();
}
