/*
 * callbacks_firmware.cpp -- see callbacks_firmware.h for the overall design and, in particular,
 * for why the main track is cut through callbacks_power.h's request/apply mechanism rather than
 * called directly from here. Ported from LCC_RPiPico_Turntable's callbacks.cpp
 * (Callbacks_freeze/_unfreeze/_write_firmware) -- same LittleFS + PicoOTA mechanism, same
 * function shapes, so it stays easy to compare the two side by side.
 */

#include "callbacks_firmware.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#include "Arduino.h"

#include <PicoOTA.h>
#include <LittleFS.h>

#include "../openlcb/openlcb_application.h"
#include "../openlcb/openlcb_defines.h"   // CONFIG_MEM_SPACE_FIRMWARE
#include "callbacks_power.h"
#include "../firmware_identity.h"   // the image's identity, checked before it may replace this one (Phase 17d)

// The upgrade stages the new image in LittleFS, which exists only when the board's flash is split
// as Tools > Flash Size > "4MB (Sketch: 2MB, FS: 2MB)". The core hands that split to every compile
// as FS_START / FS_END (platform.txt); the 2 MB choice makes them exactly 2 MB apart. The Arduino
// IDE keeps the setting per sketch on its own and has lost it before (2026-09-22, below; again
// 2026-10-13), and sketch.yaml does not set it there: only arduino-cli reads that file. So a build
// without the filesystem stops here rather than failing at the first upgrade on the bench.
#if !defined(FS_START) || !defined(FS_END)
#error "No flash layout from the core (FS_START/FS_END): build for the Raspberry Pi Pico 2 or Pico 2 W with the Arduino-Pico core"
#elif (FS_END - FS_START) < (2 * 1024 * 1024)
#error "Tools > Flash Size must be \"4MB (Sketch: 2MB, FS: 2MB)\": firmware upgrade through LCC stores the new image in that 2 MB filesystem"
#endif

static const char _FIRMWARE_IMAGE_FILENAME[] = "firmware.bin";

// The end of this image in flash (the linker's memmap; declared the way the SDK's own files do);
// the image starts at XIP_BASE.
extern "C" char __flash_binary_end;

// The parameters without firmware upgrade, when it cannot be offered (CallbacksFirmware_node_parameters()).
static node_parameters_t _parameters_without_upgrade;

// What the boot-time check found: whether the upgrade is offered, and LittleFS's room for an image.
static bool _offered = false;
static uint32_t _room = 0;

const node_parameters_t *CallbacksFirmware_node_parameters(const node_parameters_t *full) {

    uint32_t image = (uint32_t)((uintptr_t)&__flash_binary_end - XIP_BASE);
    uint32_t needed = image + image / 4;      // a new image may be somewhat larger than this one
    uint32_t available = 0;
    bool mounted = LittleFS.begin();          // formats a blank filesystem the first time (the track is off at boot)

    if (mounted) {

        FSInfo info;

        if (LittleFS.info(info)) {
            available = (uint32_t)(info.totalBytes - info.usedBytes);
        }

        // A staged image left from an earlier upgrade is removed when the next one starts.
        File old = LittleFS.open(_FIRMWARE_IMAGE_FILENAME, "r");
        if (old) {
            available += (uint32_t)old.size();
            old.close();
        }

        LittleFS.end();
    }

    _room = available;
    _offered = mounted && available >= needed;

    if (_offered) {

        Console.print(F("Firmware upgrade through LCC: offered ("));
        Console.print(available / 1024);
        Console.print(F(" KB free in LittleFS; this image is "));
        Console.print(image / 1024);
        Console.println(F(" KB)"));
        return full;
    }

    if (!mounted) {
        Console.println(F("*** Firmware upgrade through LCC: NOT offered -- LittleFS did not mount (Tools > Flash Size?)"));
    } else {
        Console.print(F("*** Firmware upgrade through LCC: NOT offered -- "));
        Console.print(available / 1024);
        Console.print(F(" KB free in LittleFS, an image needs about "));
        Console.print(needed / 1024);
        Console.println(F(" KB"));
    }

    _parameters_without_upgrade = *full;
    _parameters_without_upgrade.protocol_support &= ~(uint64_t)PSI_FIRMWARE_UPGRADE;
    _parameters_without_upgrade.address_space_firmware.present = false;

    return &_parameters_without_upgrade;
}

// ---- The upgrade session (Phase 9; shared with the web page since Phase 17d) -------------------
// One session at a time, from JMRI (the LCC callbacks below) or from the web page
// (callbacks_web.cpp): begin, append the image's bytes, each at its address, then commit or abort.

// Bench-confirmed 2026-09-22 (the user, real hardware): a Freeze whose upgrade never completes
// (here, because the Arduino IDE's Flash Size setting had silently reverted, so LittleFS.begin()
// failed) leaves the main track held off with no way to lift it except a full reboot --
// HOLD_BY_FIRMWARE_UPGRADE (callbacks_power.cpp) deliberately does not lift on an ordinary Clear
// Emergency Off, and nothing else was watching for JMRI simply going quiet instead of sending a
// proper Unfreeze. This timeout is the safety net: CallbacksFirmware_run() (Core 0, every
// loop()) ends a session itself if no activity has been seen for this long, from either source.
#define FIRMWARE_UPGRADE_INACTIVITY_TIMEOUT_MS  30000UL

static firmware_source_t _source = FIRMWARE_SOURCE_NONE;   // who runs the session; NONE: no session
static File _image_file;
static uint32_t _bytes_written = 0;
static bool _firmware_image_valid = false;
static uint32_t _last_activity_ms = 0;      // millis() at the start, refreshed by every append
static firmware_scan_t _scan;               // the image's identity marker, looked for as it arrives
static uint32_t _crc = 0;                   // the image's CRC-32 so far (firmware_identity.h)

static openlcb_node_t *_upgrade_node = NULL;   // LCC: so the session's end can clear firmware_upgrade_active
static bool _init_complete_pending = false;   // LCC: the Initialization Complete after Freeze still has to go out

// Each write is placed by its address (2026-11-26, as the Booster's booster_firmware.cpp). Until
// then the writes were appended in the order they came, address unread. A write JMRI sends twice
// (its reply lost on a busy bus) then went in twice, and a datagram short a CAN frame (datagram
// frames carry no length, so the library cannot tell) went in short; either shifts everything
// after it. Inside the identity marker the image is refused (the Booster's image H on the layout,
// "missing its firmware identity" with its marker intact); anywhere else a garbled image with its
// marker intact would pass the check and be flashed. Now the first write's address is the image's
// byte 0 (JMRI starts at 0; the web page's first piece is at offset 0), a write at the next byte
// is appended, a write wholly within the bytes already taken is answered OK and skipped (counted),
// and anything else -- a hole or an overlap -- fails, as does the rest of the session.
static bool _have_base = false;             // the first write's address is known
static uint32_t _base = 0;                  // ... and is the image's byte 0
static uint32_t _resends = 0;               // writes of bytes already taken: answered OK, not written again
static bool _misplaced = false;             // a write was neither the next byte nor a resend
static uint32_t _misplaced_address = 0;     // the first such write's address
static uint32_t _misplaced_len = 0;         // ... its length
static uint32_t _misplaced_expected = 0;    // ... and the address that was next

// The image's first bytes, for its format (2026-11-26, as the Booster's). PicoOTA's loader writes
// the staged file to flash as it is (a .bin, or one gzipped). A .uf2 or an .elf holds the identity
// marker too (the Booster's image H as a .uf2 passed the scan); flashed, either leaves a station
// that does not run until it is loaded by USB.
static uint8_t _head[4];

static const __FlashStringHelper *_source_name(firmware_source_t source) {

    return (source == FIRMWARE_SOURCE_WEB) ? F("the web page") : F("JMRI");
}

// What the file is, if it is not an image PicoOTA can flash (NULL while fewer than 4 bytes are in).
static const char *_format_problem(void) {

    if (_bytes_written < sizeof(_head)) {
        return NULL;
    }

    if (_head[0] == 'U' && _head[1] == 'F' && _head[2] == '2' && _head[3] == '\n') {
        return "a .uf2 file (for the Pico's USB drive): send the .bin";
    }

    if (_head[0] == 0x7F && _head[1] == 'E' && _head[2] == 'L' && _head[3] == 'F') {
        return "an .elf file (the debugger's): send the .bin";
    }

    return NULL;
}

// Every ending says what arrived: the bytes taken in order, their CRC-32 (the boot banner's, after
// the reboot, for the same image), and the writes sent again and skipped.
static void _print_received(void) {

    char crc_text[12];
    snprintf(crc_text, sizeof(crc_text), "%08lx", (unsigned long)_crc);

    Console.print(F("  received "));
    Console.print(_bytes_written);
    Console.print(F(" bytes in order, CRC-32 "));
    Console.print(crc_text);
    Console.print(F("; writes sent again and skipped: "));
    Console.println(_resends);
}

// Ends the session without an image: the staged file closed, the main track given back.
static void _session_end(void) {

    if (_image_file) {
        _image_file.close();
    }

    LittleFS.end();

    if (_upgrade_node) {
        _upgrade_node->state.firmware_upgrade_active = false;
        _upgrade_node = NULL;
    }

    _source = FIRMWARE_SOURCE_NONE;
    _firmware_image_valid = false;
    _init_complete_pending = false;

    // Request only -- see callbacks_power.h. Lifts exactly the hold the session's start requested.
    CallbacksPower_request_restore_after_firmware_upgrade();
}

bool CallbacksFirmware_session_begin(firmware_source_t source) {

    if (_source != FIRMWARE_SOURCE_NONE && _source != source) {
        Console.print(F("Firmware upgrade from "));
        Console.print(_source_name(source));
        Console.print(F(": refused -- an upgrade from "));
        Console.print(_source_name(_source));
        Console.println(F(" is running"));
        return false;
    }

    if (_source == source) {

        // The same source starting over (a second Freeze, or the page starting the file again):
        // the image starts again, and the main track stays held off.
        Console.print(F("Firmware upgrade from "));
        Console.print(_source_name(source));
        Console.println(F(": started again; the image so far is dropped"));
        _print_received();

        if (_image_file) {
            _image_file.close();
        }

    } else {

        Console.print(F("Firmware upgrade from "));
        Console.print(_source_name(source));
        Console.println(F(": started -- requesting main track power OFF"));

        // Request only -- callbacks_power.h's CallbacksPower_apply_requested_state() (Core 1) does
        // the actual DCC/track work. Fired first so the request is in flight for the whole
        // transfer: each flash erase while the image is written stops Core 1 for its length.
        CallbacksPower_request_off_for_firmware_upgrade();
    }

    _source = source;
    _last_activity_ms = millis();
    _bytes_written = 0;
    _firmware_image_valid = true;           // corrected to false on any write failure
    FirmwareIdentity_scan_begin(&_scan);
    _crc = 0;
    _have_base = false;
    _resends = 0;
    _misplaced = false;

    if (!LittleFS.begin()) {
        Console.println(F("Firmware upgrade: LittleFS.begin() FAILED -- no filesystem partition? "
                          "(Arduino IDE Tools > Flash Size needs an FS region, e.g. \"4MB (Sketch: 2MB, FS: 2MB)\")"));
        _session_end();
        return false;
    }

    if (LittleFS.exists(_FIRMWARE_IMAGE_FILENAME)) {
        LittleFS.remove(_FIRMWARE_IMAGE_FILENAME);
    }

    _image_file = LittleFS.open(_FIRMWARE_IMAGE_FILENAME, "a");

    if (!_image_file) {
        Console.println(F("Firmware upgrade: failed to open the staging file"));
        _session_end();
        return false;
    }

    return true;
}

bool CallbacksFirmware_session_append(uint32_t address, const uint8_t *data, uint32_t len) {

    // Any attempt, successful or not, is the source still talking to us (CallbacksFirmware_run()).
    _last_activity_ms = millis();

    if (_source == FIRMWARE_SOURCE_NONE || !_image_file) {
        return false;
    }

    if (!_firmware_image_valid) {
        return false;                       // after a misplaced or failed write, nothing more is taken
    }

    if (!_have_base) {

        _have_base = true;
        _base = address;

        if (address != 0) {
            Console.print(F("Firmware upgrade: the image starts at address "));
            Console.println(address);
        }
    }

    uint32_t next = _base + _bytes_written;  // the address of the image's next byte

    if (address != next) {

        // Wholly within the bytes already taken: the sender did not hear the reply and sent it again.
        if (address >= _base && address < next && len <= next - address) {
            _resends++;
            return true;
        }

        // A hole or an overlap: the image cannot be put together. JMRI is told the write failed.
        _misplaced = true;
        _misplaced_address = address;
        _misplaced_len = len;
        _misplaced_expected = next;
        _firmware_image_valid = false;

        Console.print(F("Firmware upgrade: a write of "));
        Console.print(len);
        Console.print(F(" bytes at address "));
        Console.print(address);
        Console.print(F(", where address "));
        Console.print(next);
        Console.println(F(" was next -- refusing the rest of this upgrade"));
        return false;
    }

    for (uint32_t i = 0; i < len && _bytes_written + i < sizeof(_head); i++) {
        _head[_bytes_written + i] = data[i];
    }

    if (_image_file.write(data, len) != len) {
        _firmware_image_valid = false;
        return false;
    }

    _bytes_written += len;
    FirmwareIdentity_scan(&_scan, data, len);
    _crc = FirmwareIdentity_crc32(_crc, data, len);
    return true;
}

const char *CallbacksFirmware_session_format_problem(void) {

    return _format_problem();
}

firmware_id_result_t CallbacksFirmware_session_check(const char **marker) {

    if (marker) {
        *marker = _scan.found ? _scan.text : NULL;
    }

    return FirmwareIdentity_check(_scan.found ? _scan.text : NULL);
}

bool CallbacksFirmware_session_commit(void) {

    if (_source == FIRMWARE_SOURCE_NONE) {
        return false;
    }

    if (_image_file) {
        _image_file.close();
    }

    const char *marker = NULL;
    firmware_id_result_t id = CallbacksFirmware_session_check(&marker);
    const char *format = _format_problem();

    // Zero bytes is never a real image (Freeze-then-immediate-Unfreeze, e.g. a cancelled upload).
    if (!_firmware_image_valid || _bytes_written == 0 || id != FIRMWARE_ID_OK || format) {

        Console.print(F("Firmware upgrade: NOT applied -- "));

        if (format && _firmware_image_valid) {
            Console.print(F("the file is "));
            Console.println(format);
        } else if (!_firmware_image_valid || _bytes_written == 0) {
            Console.println(F("the image did not arrive whole"));
            if (_misplaced) {
                Console.print(F("  the first misplaced write: "));
                Console.print(_misplaced_len);
                Console.print(F(" bytes at address "));
                Console.print(_misplaced_address);
                Console.print(F(", where address "));
                Console.print(_misplaced_expected);
                Console.println(F(" was next"));
            }
        } else {
            Console.print(F("the image is "));
            Console.println(FirmwareIdentity_result_text(id));
            if (marker) {
                Console.print(F("  its identity: "));
                Console.println(marker);
                Console.print(F("  this station: "));
                Console.println(FirmwareIdentity_marker);
            }
        }

        _print_received();

        if (LittleFS.exists(_FIRMWARE_IMAGE_FILENAME)) {
            LittleFS.remove(_FIRMWARE_IMAGE_FILENAME);
        }

        Console.println(F("Firmware upgrade: restoring main track power, not rebooting"));
        _session_end();
        return false;
    }

    Console.println(F("Firmware upgrade: image received -- staging for reboot"));
    _print_received();
    Console.print(F("  "));
    Console.println(marker);

    // Tell the OTA library this is the new firmware image; its own OTA Bootloader stage (built for
    // RP2350 in this installed core -- see callbacks_firmware.h) flashes it on the next boot,
    // before this application exists again.
    picoOTA.begin();
    picoOTA.addFile(_FIRMWARE_IMAGE_FILENAME);
    picoOTA.commit();

    LittleFS.end();

    // No restore request: a staged upgrade reboots instead of resuming, and the reboot lands in a
    // fresh boot sequence either way (the new image's own setup1(), or -- if the image fails
    // verification -- the OTA Bootloader falling back to this same image, which powers the track
    // the same way it always does at boot).
    if (_upgrade_node) {
        _upgrade_node->state.firmware_upgrade_active = false;
        _upgrade_node = NULL;
    }
    _source = FIRMWARE_SOURCE_NONE;

    return true;
}

void CallbacksFirmware_session_abort(void) {

    if (_source == FIRMWARE_SOURCE_NONE) {
        return;
    }

    Console.print(F("Firmware upgrade from "));
    Console.print(_source_name(_source));
    Console.println(F(": abandoned -- restoring main track power"));
    _print_received();
    _session_end();
}

uint32_t CallbacksFirmware_session_crc(void) {

    return _crc;
}

firmware_source_t CallbacksFirmware_session_source(void) {

    return _source;
}

uint32_t CallbacksFirmware_session_bytes(void) {

    return _bytes_written;
}

bool CallbacksFirmware_offered(void) {

    return _offered;
}

uint32_t CallbacksFirmware_room(void) {

    return _room;
}

// ---- JMRI's Download Firmware: the LCC callbacks ---------------------------------------------

void Callbacks_freeze(openlcb_statemachine_info_t *statemachine_info, config_mem_operations_request_info_t *config_mem_operations_request_info) {

    // Freeze is a generic per-node hook, not specific to the firmware space -- make sure this
    // is actually our one freeze-capable space before touching anything (matches Turntable).
    if (config_mem_operations_request_info->space_info->address_space != CONFIG_MEM_SPACE_FIRMWARE) {
        return;
    }

    if (!CallbacksFirmware_session_begin(FIRMWARE_SOURCE_LCC)) {
        return;                              // the writes that follow fail (no session)
    }

    _upgrade_node = statemachine_info->openlcb_node;

    // Allows the node to reply that it is in Firmware Upgrade Mode if asked (SNIP/PIP).
    statemachine_info->openlcb_node->state.firmware_upgrade_active = true;

    // Per the spec, tell the configuration tool we are ready to receive the data. If the library
    // cannot take it right now, CallbacksFirmware_run() retries it (2026-09-26: it used to be one try).
    _init_complete_pending = !OpenLcbApplication_send_initialization_event(statemachine_info->openlcb_node);
}

void Callbacks_write_firmware(openlcb_statemachine_info_t *statemachine_info, config_mem_write_request_info_t *config_mem_write_request_info, write_result_t write_result) {

    // Placed by its address: a write sent again is answered OK and skipped, a hole or an overlap
    // fails (CallbacksFirmware_session_append()).
    bool success = (_source == FIRMWARE_SOURCE_LCC)
                   && CallbacksFirmware_session_append(config_mem_write_request_info->address,
                                                       config_mem_write_request_info->write_buffer[0],
                                                       config_mem_write_request_info->bytes);

    // The library loads the Write Reply OK/Fail datagram from this.
    write_result(statemachine_info, config_mem_write_request_info, success);
}

void Callbacks_unfreeze(openlcb_statemachine_info_t *statemachine_info, config_mem_operations_request_info_t *config_mem_operations_request_info) {

    (void)statemachine_info;

    if (config_mem_operations_request_info->space_info->address_space != CONFIG_MEM_SPACE_FIRMWARE) {
        return;
    }

    if (_source != FIRMWARE_SOURCE_LCC) {
        return;                              // no JMRI session (it was refused, or has ended)
    }

    // The same identity check as the web page's (Phase 17d): an image not for this station is
    // refused here instead of flashed.
    if (CallbacksFirmware_session_commit()) {
        Console.println(F("Firmware upgrade: rebooting in 2 seconds..."));
        delay(2000);
        rp2040.reboot();
    }
}

void CallbacksFirmware_run(void) {

    if (_source == FIRMWARE_SOURCE_NONE) {
        _init_complete_pending = false;
        return;
    }

    // LCC: "ready to receive" after Freeze, if the first try was refused.
    if (_init_complete_pending && _upgrade_node && OpenLcbApplication_send_initialization_event(_upgrade_node)) {
        _init_complete_pending = false;
    }

    if (millis() - _last_activity_ms < FIRMWARE_UPGRADE_INACTIVITY_TIMEOUT_MS) {
        return;
    }

    Console.print(F("Firmware upgrade from "));
    Console.print(_source_name(_source));
    Console.println(F(": no activity for 30 s -- treating as abandoned, restoring main track power"));
    _print_received();
    _session_end();
}
