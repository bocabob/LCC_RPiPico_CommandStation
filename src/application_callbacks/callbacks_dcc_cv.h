/*
 * callbacks_dcc_cv.h -- LCC Memory Configuration space 0xF8 (DCC CV access) for
 * LCC_RPiPico_CommandStation. Phase 4 steps 4c and 4d (2026-09-20); see
 * railcom_lcc_reporting.md for the whole design and the sources.
 *
 *   command station node  ->  the DCC PROGRAMMING TRACK       (4c, service mode)
 *   a train node          ->  ops mode, POM over RailCom      (4d)
 *
 * The OpenLcbCLib change L1 (src/openlcb/openlcb_application_dcc_cv.*,
 * upstream_fixes/) serves space 0xF8 -- one CV per byte, address = CV number - 1
 * -- on every node, calls the hooks below, lets them answer later, and sends the
 * reply datagram. The hooks tell the two kinds of node apart by
 * openlcb_node_t::train_state.
 *
 * ---- What JMRI does, and what this answers -------------------------------------
 * PROGRAMMING TRACK. JMRI's global (service-mode) programmer sends Identify
 * Producers for the well-known event 09.00.99.FE.FF.FF.00.02 ("node is a DCC
 * programming track") when its connection starts, and takes whichever node answers
 * as its target. It also acts on a Producer Identified for that event that arrives
 * later, so a node that logs in after JMRI is found too. The command station node
 * registers as a producer of it (Valid) before its first login pass, so both orders
 * work. JMRI does not look at the status.
 * OPS MODE. JMRI's addressed programmer for a DCC address targets that address's
 * train node, whose node ID JMRI works out itself (06.01.00.00.xx.xx, the scheme
 * callbacks_train.cpp creates nodes for). A CV read or write is then a datagram to
 * that node, and the DCC address to program is the node's own.
 *
 * ---- How a request is served ---------------------------------------------------
 * The hooks run on Core 0 and must not wait, but a CV operation takes from 0.05 to
 * 5 s and is driven by the DCC engine on Core 1, so:
 *      Core 0 hook  -> posts the request -> returns "pending"
 *      Core 1       -> runs it -> posts the result
 *      Core 0 loop  -> OpenLcbApplicationDccCv_complete() -> the library replies
 * The hand-off is one request slot and one result slot, each a plain struct
 * published by bumping a byte counter that only the writing core touches (the same
 * idea as callbacks_presence's ring, sized for one operation at a time). ONE
 * operation at a time, service mode and POM alike: a second request while one is in
 * flight is answered "temporary error" at once. JMRI sends one at a time, and its
 * 3-second retry of a slow request never reaches the hook (the library absorbs an
 * identical outstanding request). CV 1..1024; anything else is "invalid arguments".
 *
 * ---- Programming track (service mode) ------------------------------------------
 * Direct byte mode only: it is the one mode JMRI's OpenLCB programmer offers
 * (DIRECTBYTEMODE), and the one the service-mode engine has been validated on.
 * Reads are 8 bit verifies and writes are write + verify, as in the serial
 * console's `read` / `write`.
 *
 * The programming track starts off (the user, 2026-10-30). Service mode is entered when the
 * first request arrives, which powers the track, and then left entered: being "in service
 * mode" while idle sends nothing. The console's `exit` (and the Status page's [Programming])
 * leaves it and turns the track off (2026-10-28; the .ino's _console_exit()). A request that
 * finds the track off, from the boot or an `exit`, waits a second after powering it for a
 * decoder to come alive, as after a short circuit's cut below.
 *
 * After a write to CV 8, whatever its result, the track goes off by itself (the user, 2026-11-05).
 * The bench's ESU decoder stops answering after any write to CV 8 until its power is cycled, and
 * everything after that read as "no locomotive detected". It stays on for 2 s first, in case the write
 * was a factory reset, then off for 1 s; the next request waits that out and powers it as above. The
 * console's own `write` does not come through here, so it does not do this.
 *
 * No decoder on the track. A direct-mode read completes NO_ACK when nothing answers (OpenDccCLib
 * #12, our fix, re-vendored 2026-09-25): that is answered "no locomotive detected" (0x2031), and a
 * SUCCESS with 0 means the CV really holds 0. A direct WRITE with no decoder still reports only
 * VERIFY_FAIL, so a write that fails to verify is followed by a read of CV 8, the manufacturer ID
 * (non-zero on every real decoder), to choose between "no locomotive" and "verify failed"
 * (0x2032). Reads used to need that probe too, before the library could say NO_ACK.
 *
 * A short circuit on the programming track (Phase 5, callbacks_protect.h) cuts its power
 * and is answered with OPENLCB_DCC_CV_ERROR_PROGRAMMING_SHORT (0x2035), which JMRI shows as
 * a short circuit, in place of whatever the ACK detection made of a shorted track. The
 * operation still runs on to its own end before the answer (the engine has no abort), a few
 * seconds at most. The next request from LCC powers the track again and waits a second for a
 * decoder to come alive before starting.
 *
 * Limits: a decoder that only supports paged or register mode reads as "no locomotive"; the
 * ACK needs a decoder drawing enough current, as the console's `read` does.
 *
 * ---- Ops mode (POM over RailCom) -----------------------------------------------
 * READ: a POM CV verify packet (value 0) is sent to the locomotive, twice back to
 * back; a RailCom decoder answers with the CV's real value in a Channel 2 POM
 * datagram (ID 0) in the next cutout, whether or not it matches -- the console's
 * `pom` command relies on the same thing. The RailCom decoder layer hands each such
 * datagram to CallbacksDccCv_on_pom_datagram(); the value for the locomotive being
 * waited on is the result. No answer within 350 ms: send again, up to four attempts
 * (about 1.4 s), then "no RailCom reply" (0x2033). OpenMRN does the same in about 2 s.
 * WRITE: the write packet goes out four times back to back (the standard wants a
 * POM write to reach the decoder at least twice; OpenMRN also sends four), then,
 * after 120 ms for the decoder to store it, the value is READ BACK the way a read
 * works. Same value: success. A different value: asked again up to three times (a
 * decoder may still be storing), then "write did not verify" (0x2032). No answer at
 * all: 0x2033, which JMRI's programmer counts as SUCCESS for a POM write -- it cannot
 * tell a decoder without RailCom from one that did not hear it, and a write to a
 * decoder's own address (CV 1, 17, 18, 29) leaves nothing at the old address to answer.
 * Confirming a write is a choice this station makes; most command stations do not, and
 * if a decoder's read-back legitimately differs from what was written, making
 * a mismatch non-fatal is one line (_pom_got_reply).
 * The main track has to be powered: with it off (LCC Emergency Off) the answer is
 * "programming disabled" (0x1021) at once, instead of waiting out the attempts.
 * What the RailCom layer cannot show: a bare ACK or NACK, a BUSY, and a garbled
 * reply all look like silence here (the library's Channel 2 decode drops anything
 * that is not a complete datagram), so 0x2034 "garbage response" is never produced.
 *
 * Not vendored/protected; this is CommandStation's own application code.
 */

#ifndef __CALLBACKS_DCC_CV__
#define __CALLBACKS_DCC_CV__

#include <stdbool.h>
#include <stdint.h>

#include "../openlcb/openlcb_types.h"
#include "callbacks_cv_activity.h"   // cv_result_reason_t, for the Program page
#include "../../BoardSettings.h"        // CS_COMPILE_DIAGNOSTICS: which of the declarations below exist

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    // Core 0. Call once, right after OpenLcbConfig_create_node() for the command
    // station's own node and before the first OpenLcbConfig_run(), so the
    // "is a programming track" event is announced with the node's login.
    extern void CallbacksDccCv_initialize(openlcb_node_t *command_station_node);

    // Core 0. Wire to openlcb_config_t's dcc_cv_read / dcc_cv_write.
    extern uint16_t CallbacksDccCv_read(openlcb_node_t *openlcb_node, uint32_t cv_address, uint8_t *value, uint16_t handle);
    extern uint16_t CallbacksDccCv_write(openlcb_node_t *openlcb_node, uint32_t cv_address, uint8_t value, uint16_t handle);

    // Core 0. Call every loop() iteration: hands the results Core 1 produced to the
    // library.
    extern void CallbacksDccCv_run(void);

    // ---- Core 0: the status display's Program page (Phase 13) ----------------------------------
    // The same engine and the same one-operation-at-a-time rule as the LCC path: the page's
    // operations are JMRI's operations, only the result goes to the page instead of the library.
    //
    // Starts one operation. pom false: the programming track (direct mode); true: ops mode on
    // the main track for the locomotive at dcc_address (read back over RailCom). cv is the CV
    // NUMBER, 1-1024. False if it did not start: another CV operation is running (JMRI's or the
    // page's own), or an argument is out of range.
    extern bool CallbacksDccCv_screen_start(bool pom, bool is_write, uint16_t cv, uint8_t value, uint16_t dcc_address, bool is_long);

    // True, once, when the page's operation has finished: how it went and, for a read, the
    // value. An operation the engine never answered ends as CV_RESULT_ERROR.
    extern bool CallbacksDccCv_screen_result(cv_result_reason_t *reason, uint8_t *value);

    // A CV operation is running, whoever started it.
    extern bool CallbacksDccCv_busy(void);

    // The page's own operation is running.
    extern bool CallbacksDccCv_screen_busy(void);

    // Core 1. Call every loop1() iteration: starts a posted request and advances a
    // POM operation (service-mode operations advance on the engine's own completion
    // callbacks). Cheap when there is nothing to do.
    extern void CallbacksDccCv_dcc_run(void);

    // Bench diagnostics, built only with CS_COMPILE_DIAGNOSTICS (BoardSettings.h): a normal build always uses
    // the strict rule below and sends the verify packet POM_READ_REPEATS times.
#if defined(CS_COMPILE_DIAGNOSTICS)

    // Core 1 (serial console `pomtrace`). Prints every POM verify this code sends and every POM
    // datagram the RailCom layer hands it, with the time, and whether it was taken as the answer.
    extern void CallbacksDccCv_set_pom_trace(bool on);

    // Core 1 (serial console `pomstrict`). On: a POM reply counts only if the cutout it came in followed one of
    // OUR read packets for the locomotive (decided from the packet bytes). Off: the old rule, the
    // library's address tag. An experiment for the bad ops-mode reads of 2026-09-21 (work_plan.md, Phase 5).
    extern void CallbacksDccCv_set_pom_strict(bool on);

    // Core 1 (serial console `pomrepeat`). How many times the POM verify packet is sent per attempt (1..16, default 2).
    // RCN-217 5.1.1 has the command station keep sending the same read command until the decoder answers.
    extern void CallbacksDccCv_set_pom_repeat(uint8_t n);

    // Core 1 (serial console `timing`). POM datagrams that arrive while no read is waiting, counted since the last
    // clear, against the cutouts completed in that time.
    extern void CallbacksDccCv_print_unasked(void);
    extern void CallbacksDccCv_clear_unasked(void);

#endif /* CS_COMPILE_DIAGNOSTICS */

    // Core 1, from the short circuit protection: it has just cut the programming track's
    // power. A service-mode operation that is running is answered with 0x2035 when it ends.
    extern void CallbacksDccCv_on_service_short(void);

    // Core 1. Register with RailcomDatagramDecoder_set_pom_callback() (when RailCom
    // is compiled in): every decoded Channel 2 POM datagram comes here.
    extern void CallbacksDccCv_on_pom_datagram(uint16_t address, uint8_t value);

    // Core 1, from callbacks_relay.cpp (2026-11-13): a POM datagram a booster's detector heard, with the
    // packet that booster paired its cutout with (without its check byte). Judged by the same strict rule
    // as a local reply: it counts only if that packet is OUR read packet for the locomotive being read.
    extern void CallbacksDccCv_on_relayed_pom(const uint8_t *packet, uint8_t packet_count, uint8_t value, uint64_t booster_node_id);

    // Core 1 (the serial console). Runs one POM read or write on the same code the
    // LCC path uses, printing the result instead of posting it. Returns false, and
    // says why, if it did not start.
    extern bool CallbacksDccCv_console_pom(bool is_write, uint16_t address, uint16_t cv, uint8_t value);

    // Serial console `cvstatus`: what has been asked, how it went, what is running.
    extern void CallbacksDccCv_print_status(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_DCC_CV__ */
