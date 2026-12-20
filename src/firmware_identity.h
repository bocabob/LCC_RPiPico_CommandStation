/*
 * firmware_identity.h -- what a firmware image is, written into the image itself (Phase 17d,
 * 2026-10-13), so a new image can be checked before it replaces this one.
 *
 * Every build carries one marker string, FirmwareIdentity_marker[]:
 *
 *   LCCFW1|Gamble|LCC Command Station|board=node-v3.0|chip=pico2w|track=v1c|hw=3.0|sw=20.1|built=Oct 13 2026 10:11:12
 *
 * the tag and its format version, the manufacturer and model (the SNIP fields, defined here so the
 * SNIP block, CDI.xml's <identification> and the marker all say the same: check_cdi.py checks
 * them), then key=value fields: the board selection (BoardSettings.h), the chip (a Pico 2 W build
 * has WiFi), the track driver hardware (board_configs/CommandStationTrackHw.h), the versions, and
 * when it was built.
 *
 * An image being received (from JMRI's Download Firmware or from the web page) is scanned as its
 * bytes arrive; the first well-formed marker in it is the image's identity. Before the image may
 * replace this one, its manufacturer, model, board, chip and track hardware must match this
 * firmware's: a plain Pico 2 image on a Pico 2 W would lose WiFi, and an image for other track
 * hardware would read the track current on the wrong scale. The versions may differ either way.
 *
 * The web page finds the same marker in a .bin file in the browser, to show what the file is.
 *
 * The marker's build time is when this file was last compiled: the IDE reuses a compiled file that
 * has not changed, so an image can carry an older time than its build, and two different images the
 * same one. What tells images apart exactly is the image's CRC-32 (the user, 2026-10-13):
 * FirmwareIdentity_image_crc() over the running image, against the same CRC of a .bin, which the
 * web page works out in the browser. It is the same however the image was loaded (a .uf2 on the
 * USB drive, the web page, JMRI): the image is the flash from XIP_BASE to the linker's
 * __flash_binary_end, which is exactly what the .bin holds, what a .uf2's blocks hold, and what the
 * OTA loader writes back (bench files of 2026-10-13: the .uf2's blocks equal the .bin, CRC and all).
 *
 * Not vendored; CommandStation's own application code.
 */

#ifndef __FIRMWARE_IDENTITY__
#define __FIRMWARE_IDENTITY__

#include <stdbool.h>
#include <stdint.h>

#include "../StandardVersion.h"              // LCC_NODE_STANDARD_REVISION_STR (§7.3)

// The SNIP manufacturer and model, and the patch the software version adds to the standard's
// revision (LCC_NODE_STANDARD.md §7.3). openlcb_user_config.c's SNIP block uses these.
#define CS_SNIP_MANUFACTURER      "Gamble"
#define CS_SNIP_MODEL             "LCC Command Station"
#define CS_SOFTWARE_PATCH         "1"
#define CS_SOFTWARE_VERSION_STR   LCC_NODE_STANDARD_REVISION_STR "." CS_SOFTWARE_PATCH

#define FIRMWARE_MARKER_MAX       160        // the longest marker accepted, its 0 included

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

    // This firmware's marker (see above). Kept in the image because the code below reads it.
    extern const char FirmwareIdentity_marker[];

    // A scan of an image's bytes for its marker, fed piece by piece in order.
    typedef struct {

        uint8_t matched;                     // bytes of the tag matched so far
        bool capturing;                      // inside a marker, after its tag
        uint8_t len;
        char text[FIRMWARE_MARKER_MAX];      // the marker found (0-terminated) once found is true
        bool found;

    } firmware_scan_t;

    extern void FirmwareIdentity_scan_begin(firmware_scan_t *scan);
    extern void FirmwareIdentity_scan(firmware_scan_t *scan, const uint8_t *data, uint32_t len);

    typedef enum {

        FIRMWARE_ID_NONE,                    // no marker: not an image of this family
        FIRMWARE_ID_OK,                      // for this station
        FIRMWARE_ID_OTHER_PRODUCT,           // another manufacturer or model
        FIRMWARE_ID_OTHER_BOARD,
        FIRMWARE_ID_OTHER_CHIP,              // a plain Pico 2 image on a Pico 2 W, or the reverse
        FIRMWARE_ID_OTHER_TRACK              // built for other track driver hardware

    } firmware_id_result_t;

    // Whether a marker (from a scan; NULL or "" for none) is for this station.
    extern firmware_id_result_t FirmwareIdentity_check(const char *marker);

    // The result in words, for the console and the web page's replies.
    extern const char *FirmwareIdentity_result_text(firmware_id_result_t result);

    // CRC-32, the IEEE one zlib uses (Python's zlib.crc32, the web page's crc32()), fed piece by
    // piece in order: crc = 0 to start, then crc = FirmwareIdentity_crc32(crc, data, len).
    extern uint32_t FirmwareIdentity_crc32(uint32_t crc, const uint8_t *data, uint32_t len);

    // Core 0. This running image's size and CRC-32 (see above), equal to those of the .bin from the
    // same build. The CRC is worked out on the first call, reading all of the image from flash
    // (some 50 ms): the boot banner makes that call, so it is not paid later.
    extern uint32_t FirmwareIdentity_image_size(void);
    extern uint32_t FirmwareIdentity_image_crc(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __FIRMWARE_IDENTITY__ */
