/*
 * callbacks_firmware.h -- LCC Firmware Upgrade Protocol (Memory Configuration space 0xEF) for
 * LCC_RPiPico_CommandStation. Phase 9 (2026-09-22); see work_plan.md for the research trail.
 *
 * JMRI's OpenLCB menu has a "Download Firmware" tool that already speaks this protocol: Freeze
 * the firmware space, a run of Write (datagram or Stream) to it, Unfreeze. This file is the
 * node side of that conversation -- ported from LCC_RPiPico_Turntable's callbacks.cpp
 * (Callbacks_freeze/_unfreeze/_write_firmware), same mechanism: stage the incoming bytes as a
 * file on a LittleFS partition, then hand the file to arduino-pico's own PicoOTA library, which
 * reboots into its own OTA Bootloader stage (built into this core for RP2350, confirmed at
 * %LOCALAPPDATA%\Arduino15\packages\rp2040\hardware\rp2040\6.1.0\ota\memmap_ota_rp2350.ld) to
 * actually verify and flash the image, before this application's own code -- and its 58us DCC
 * ISR -- exists again. Turntable never needed to think about that ISR; this node does.
 *
 * The one real adaptation from Turntable's version: Freeze additionally requests the main track
 * OFF (and, on an aborted upgrade, Unfreeze requests it back on) through callbacks_power.h's
 * request/apply mechanism, never by calling the DCC library directly from here -- this callback
 * runs on Core 0, and only Core 1 may touch DCC scheduler/timer state (see callbacks_power.h's
 * block comment for why). This does not, by itself, guarantee the track is off before the first
 * firmware byte arrives; it relies on Core 1's loop1() (sub-millisecond per iteration) winning
 * the race against JMRI's own round trip to receive the Freeze reply and send the first Write --
 * bench-confirm this ordering (a console log with timestamps) before trusting it on the layout.
 *
 * Requires OPENLCB_COMPILE_FIRMWARE (openlcb_user_config.h) and a board flash layout with a
 * LittleFS partition -- Arduino IDE Tools > Flash Size > "4MB (Sketch: 2MB, FS: 2MB)" for the
 * Pico 2, the same split LCC_RPiPico_Turntable's sketch.yaml uses. Without it, LittleFS.begin()
 * fails harmlessly (Callbacks_freeze logs it and does not accept the upgrade) -- but the main
 * track OFF request above has already fired by that point (see below).
 *
 * Bench-confirmed 2026-09-22 (real hardware, exactly the missing-LittleFS-partition case above):
 * if a Freeze never reaches a real Unfreeze -- JMRI going quiet after a Write Reply Fail rather
 * than explicitly unfreezing, in this case -- the main track stays held off with no other way to
 * lift it (HOLD_BY_FIRMWARE_UPGRADE deliberately does not lift on an ordinary Clear Emergency
 * Off, see callbacks_power.h) until the station is rebooted. CallbacksFirmware_run() (Core 0,
 * call every loop()) is the fix: a 30s no-activity timeout that restores main track power itself
 * if a session goes quiet, the same recovery Callbacks_unfreeze's own failure path performs, just
 * self-triggered instead of waiting for a datagram that may never come.
 *
 * Not vendored/protected; this is CommandStation's own application code (adapted from
 * LCC_RPiPico_Turntable's callbacks.cpp -- same project family, not third-party).
 */

#ifndef __CALLBACKS_FIRMWARE__
#define __CALLBACKS_FIRMWARE__

#include "../openlcb/openlcb_types.h"
#include "../firmware_identity.h"

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    // ---- The upgrade session (Phase 17d) -------------------------------------------------------
    // One at a time, from JMRI's Download Firmware (the callbacks below) or from the web page
    // (callbacks_web.cpp). Core 0. begin(): holds the main track off and opens the staging file;
    // false if the other source's session is running, or LittleFS will not take the file (the
    // track is given back). From the source whose session runs, it starts the image again (the
    // track stays off). append(): bytes of the image at `address` (2026-11-26): JMRI's write
    // address, the web page's offset in the file. The first append's address is the image's byte
    // 0; an append at the next byte is stored and scanned for the identity marker
    // (firmware_identity.h); one wholly within the bytes already taken (a write sent again, its
    // reply lost) returns true and is skipped; anything else (a hole or an overlap) returns false,
    // and so does every append after it, so the image is refused. False also if not stored.
    // commit(): if the image arrived whole, is not a .uf2 or an .elf, and its identity is this
    // station's, stages it with PicoOTA and returns true -- the caller reboots; otherwise says why,
    // gives the track back and returns false. abort(): ends it, track back. A session with no
    // activity for 30 s is ended by CallbacksFirmware_run(). Every ending prints the bytes taken in
    // order, their CRC-32 and the writes sent again and skipped.
    typedef enum { FIRMWARE_SOURCE_NONE, FIRMWARE_SOURCE_LCC, FIRMWARE_SOURCE_WEB } firmware_source_t;

    extern bool CallbacksFirmware_session_begin(firmware_source_t source);
    extern bool CallbacksFirmware_session_append(uint32_t address, const uint8_t *data, uint32_t len);
    extern bool CallbacksFirmware_session_commit(void);
    extern void CallbacksFirmware_session_abort(void);
    extern firmware_source_t CallbacksFirmware_session_source(void);
    extern uint32_t CallbacksFirmware_session_bytes(void);
    extern uint32_t CallbacksFirmware_session_crc(void);   // the CRC-32 of the bytes so far

    // The identity found in the session's image so far (*marker NULL until a marker has arrived),
    // and whether it is this station's.
    extern firmware_id_result_t CallbacksFirmware_session_check(const char **marker);

    // What the session's file is if PicoOTA cannot flash it as an image ("a .uf2 file ...", "an
    // .elf file ..."), else NULL; the commit refuses such a file.
    extern const char *CallbacksFirmware_session_format_problem(void);

    // What the boot-time check (CallbacksFirmware_node_parameters()) found: whether the upgrade is
    // offered, and the room LittleFS has for an image, in bytes.
    extern bool CallbacksFirmware_offered(void);
    extern uint32_t CallbacksFirmware_room(void);

    // Core 0. Wire to openlcb_config_t's freeze / unfreeze / firmware_write.
    extern void Callbacks_freeze(openlcb_statemachine_info_t *statemachine_info, config_mem_operations_request_info_t *config_mem_operations_request_info);
    extern void Callbacks_unfreeze(openlcb_statemachine_info_t *statemachine_info, config_mem_operations_request_info_t *config_mem_operations_request_info);
    extern void Callbacks_write_firmware(openlcb_statemachine_info_t *statemachine_info, config_mem_write_request_info_t *config_mem_write_request_info, write_result_t write_result);

    // Core 0. Call every loop() iteration: restores main track power on its own if a firmware
    // upgrade session goes quiet without ever reaching a real Unfreeze. Cheap when nothing is in
    // progress.
    extern void CallbacksFirmware_run(void);

    // Core 0, setup(), before the command station node is created (the user's idea, 2026-10-13):
    // the parameters to create it with. Firmware upgrade is offered only when the upgrade can
    // work: LittleFS mounts, and has room for a new image (this one's size and a quarter more).
    // Then `full` comes back as it is. Otherwise a RAM copy of it without PSI_FIRMWARE_UPGRADE in
    // its Protocol Support reply and without address space 0xEF, so JMRI is not offered an
    // upgrade the station would fail partway. Says on the console which, and why.
    extern const node_parameters_t *CallbacksFirmware_node_parameters(const node_parameters_t *full);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_FIRMWARE__ */
