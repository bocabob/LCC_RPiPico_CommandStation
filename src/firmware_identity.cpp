/*
 * firmware_identity.cpp -- see firmware_identity.h.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "firmware_identity.h"

#include <stdio.h>
#include <string.h>

#include "../BoardSettings.h"                // BOARD_HARDWARE_VERSION_STR, the board and track hardware selections
#include "hardware/regs/addressmap.h"        // XIP_BASE

// The end of this image in flash (the linker's memmap, as callbacks_firmware.cpp declares it).
extern "C" char __flash_binary_end;

#if defined(CS_BOARD_INT_V1)
#define FIRMWARE_BOARD  "cs-int-v1"
#elif defined(CS_BOARD_INT_V2)
#define FIRMWARE_BOARD  "cs-int-v2"
#else
#define FIRMWARE_BOARD  "node-v3.0"
#endif

#if defined(PICO_CYW43_SUPPORTED)
#define FIRMWARE_CHIP   "pico2w"
#else
#define FIRMWARE_CHIP   "pico2"
#endif

#if defined(CS_TRACK_HW_V1C)
#define FIRMWARE_TRACK  "v1c"
#elif defined(CS_TRACK_HW_ALT_3A)
#define FIRMWARE_TRACK  "alt3a"
#elif defined(CS_TRACK_HW_ALT_5A)
#define FIRMWARE_TRACK  "alt5a"
#elif defined(CS_TRACK_HW_ALT_V2)
#define FIRMWARE_TRACK  "altv2"
#else
#error "No track driver hardware selected (BoardSettings.h)"
#endif

// The tag, its format version and the first separator: the marker's first 7 characters. A scan
// matches against the marker itself, so the tag is in the image once only, at the marker.
#define TAG_LEN  7

extern "C" const char FirmwareIdentity_marker[] __attribute__((used)) =
    "LCCFW1|" CS_SNIP_MANUFACTURER "|" CS_SNIP_MODEL
    "|board=" FIRMWARE_BOARD "|chip=" FIRMWARE_CHIP "|track=" FIRMWARE_TRACK
    "|hw=" BOARD_HARDWARE_VERSION_STR "|sw=" CS_SOFTWARE_VERSION_STR "|built=" __DATE__ " " __TIME__;

// ---- Reading a marker ----------------------------------------------------------------------

// The n-th '|'-separated part (0: the tag), into out. False if there are fewer parts.
static bool _part(const char *marker, int n, char *out, size_t size) {

    const char *p = marker;

    for (int i = 0; i < n; i++) {
        p = strchr(p, '|');
        if (!p) {
            return false;
        }
        p++;
    }

    size_t len = strcspn(p, "|");
    if (len >= size) {
        len = size - 1;
    }
    memcpy(out, p, len);
    out[len] = '\0';
    return true;
}

// The value of "|key=..." up to the next '|', into out. False if absent.
static bool _field(const char *marker, const char *key, char *out, size_t size) {

    char pattern[16];
    snprintf(pattern, sizeof(pattern), "|%s=", key);

    const char *p = strstr(marker, pattern);
    if (!p) {
        return false;
    }
    p += strlen(pattern);

    size_t len = strcspn(p, "|");
    if (len >= size) {
        len = size - 1;
    }
    memcpy(out, p, len);
    out[len] = '\0';
    return true;
}

// A candidate is a marker if it has this format's tag and the fields a check needs.
static bool _well_formed(const char *text) {

    char value[48];

    return strncmp(text, FirmwareIdentity_marker, TAG_LEN) == 0 && _part(text, 2, value, sizeof(value))
           && _field(text, "board", value, sizeof(value)) && _field(text, "chip", value, sizeof(value))
           && _field(text, "track", value, sizeof(value)) && _field(text, "sw", value, sizeof(value));
}

// ---- Scanning --------------------------------------------------------------------------------

void FirmwareIdentity_scan_begin(firmware_scan_t *scan) {

    memset(scan, 0, sizeof(*scan));
}

void FirmwareIdentity_scan(firmware_scan_t *scan, const uint8_t *data, uint32_t len) {

    for (uint32_t i = 0; i < len && !scan->found; i++) {

        uint8_t c = data[i];

        if (scan->capturing) {

            if (c >= 32 && c <= 126 && scan->len < FIRMWARE_MARKER_MAX - 1) {
                scan->text[scan->len++] = (char)c;
                continue;
            }

            // The end of a candidate: its 0, or something no marker holds.
            scan->text[scan->len] = '\0';
            scan->capturing = false;
            scan->len = 0;

            if (c == 0 && _well_formed(scan->text)) {
                scan->found = true;
                return;
            }
            continue;
        }

        if (c == (uint8_t)FirmwareIdentity_marker[scan->matched]) {

            if (++scan->matched == TAG_LEN) {
                memcpy(scan->text, FirmwareIdentity_marker, TAG_LEN);
                scan->len = TAG_LEN;
                scan->capturing = true;
                scan->matched = 0;
            }

        } else {

            scan->matched = (c == (uint8_t)FirmwareIdentity_marker[0]) ? 1 : 0;
        }
    }
}

// ---- Checking --------------------------------------------------------------------------------

firmware_id_result_t FirmwareIdentity_check(const char *marker) {

    char theirs[48];
    char ours[48];

    if (!marker || !marker[0] || !_well_formed(marker)) {
        return FIRMWARE_ID_NONE;
    }

    // The manufacturer and the model.
    for (int n = 1; n <= 2; n++) {
        _part(marker, n, theirs, sizeof(theirs));
        _part(FirmwareIdentity_marker, n, ours, sizeof(ours));
        if (strcmp(theirs, ours) != 0) {
            return FIRMWARE_ID_OTHER_PRODUCT;
        }
    }

    static const struct { const char *key; firmware_id_result_t mismatch; } keys[] = {
        { "board", FIRMWARE_ID_OTHER_BOARD },
        { "chip",  FIRMWARE_ID_OTHER_CHIP },
        { "track", FIRMWARE_ID_OTHER_TRACK },
    };

    for (size_t k = 0; k < sizeof(keys) / sizeof(keys[0]); k++) {
        _field(marker, keys[k].key, theirs, sizeof(theirs));
        _field(FirmwareIdentity_marker, keys[k].key, ours, sizeof(ours));
        if (strcmp(theirs, ours) != 0) {
            return keys[k].mismatch;
        }
    }

    return FIRMWARE_ID_OK;
}

// ---- The image's checksum -------------------------------------------------------------------

static uint32_t _crc_table[256];             // built on first use
static bool _crc_table_ready = false;

uint32_t FirmwareIdentity_crc32(uint32_t crc, const uint8_t *data, uint32_t len) {

    if (!_crc_table_ready) {
        for (uint32_t n = 0; n < 256; n++) {
            uint32_t c = n;
            for (int k = 0; k < 8; k++) {
                c = (c & 1) ? 0xEDB88320UL ^ (c >> 1) : c >> 1;
            }
            _crc_table[n] = c;
        }
        _crc_table_ready = true;
    }

    crc = ~crc;
    for (uint32_t i = 0; i < len; i++) {
        crc = _crc_table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    }
    return ~crc;
}

uint32_t FirmwareIdentity_image_size(void) {

    return (uint32_t)((uintptr_t)&__flash_binary_end - XIP_BASE);
}

uint32_t FirmwareIdentity_image_crc(void) {

    static uint32_t crc = 0;
    static bool done = false;

    if (!done) {
        crc = FirmwareIdentity_crc32(0, (const uint8_t *)XIP_BASE, FirmwareIdentity_image_size());
        done = true;
    }
    return crc;
}

const char *FirmwareIdentity_result_text(firmware_id_result_t result) {

    switch (result) {
        case FIRMWARE_ID_OK:            return "for this station";
        case FIRMWARE_ID_OTHER_PRODUCT: return "for another product";
        case FIRMWARE_ID_OTHER_BOARD:   return "for another board";
        case FIRMWARE_ID_OTHER_CHIP:    return "for the other chip (Pico 2 / Pico 2 W)";
        case FIRMWARE_ID_OTHER_TRACK:   return "for other track driver hardware";
        default:                        return "missing its firmware identity (another product, or a build from before Phase 17d)";
    }
}
