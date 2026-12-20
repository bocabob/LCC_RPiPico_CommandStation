/*
 * page_accy_keypad.cpp -- the accessory keypad (Phase 19a, 2026-10-22): DCC accessory commands typed
 * on the screen. Opened from the Turnouts page's [Keypad] button (DisplayUi_open(), display_ui.h),
 * closed by the cross in the top right corner, or by any tab.
 *
 *   - Basic: an accessory number, then [Closed] or [Thrown]. Extended (signal aspects): an address
 *     and an aspect 0-255, then [Send]. A tap on a field selects it for the keys.
 *   - Numbering, the header's second toggle:
 *       [LCC #]   as the station's events and the console's `accy` count: accessory n is output
 *                 n - 1, and an extended accessory is its packet address;
 *       [JMRI #]  as JMRI's DCC turnouts and the NMRA's user addresses count: the wire's address
 *                 minus 3 for both kinds (JMRI DCC turnout 1 is output 4, our accessory 5).
 *     Switching keeps the same decoder: the number typed is converted. The page shows the number
 *     both ways, the board and port, and the well-known LCC events for it. The first visit after a
 *     boot starts from the CDI's Keypad Numbering (Accessory Map segment, Phase 19b); a tap's choice
 *     then lasts until the next reboot.
 *   - Commands go into the DCC gateway's ring (CallbacksAccessory_screen_*, callbacks_accessory.h):
 *     whatever the gateway's mode, refused with the main track off rather than queued, and the off
 *     packet after the pulse time as for an LCC event. The console logs each one.
 *
 * Redraws: the whole page in one step when it is entered or a toggle changes; otherwise only the
 * fields and the result line, from run().
 *
 * Not vendored; CommandStation's own application code.
 */

#include "display_ui.h"

#if defined(STATUS_DISPLAY_ENABLED)

#include "Arduino.h"

#include "../application_callbacks/callbacks_accessory.h"
#include "../config/config_mem_helper.h"   // the Keypad Numbering default (Phase 19b)

// ---- Layout (1024 x 536 content area) ------------------------------------------------------

#define HDR_H              68
#define KIND_X             170       // the Basic | Extended toggle: two halves
#define NUMBERING_X        520       // the LCC # | JMRI # toggle: two halves
#define TOGGLE_W           150       // each half
#define TOGGLE_Y           9
#define TOGGLE_H           50
#define CLOSE_CX           984       // the cross, in the corner as on the Settings page
#define CLOSE_CY           (HDR_H / 2)
#define CLOSE_HIT_X0       940

// The keys: the Program page's editor's, in the same place
#define KP_X0              20
#define KP_Y0              140
#define KP_W               95
#define KP_H               75
#define KP_GAP             10

// Beside the keys
#define SIDE_X             350
#define SIDE_W             (UI_CONTENT_W - SIDE_X)
#define FIELD_Y            KP_Y0
#define FIELD_H            KP_H
#define NUMBER_W           300
#define ASPECT_X           670
#define ASPECT_W           200
#define INFO_Y             228       // line 1, font 4; then three lines of font 2
#define INFO_LINE_H        22
#define RESULT_Y           340
#define RESULT_H           40
#define ACTION_Y           395       // level with the bottom row of keys
#define ACTION_H           75
#define ACTION_W           200
#define CLOSED_X           SIDE_X
#define THROWN_X           570
#define SEND_X             SIDE_X

#define CLOSED_BG          TFT_DARKGREEN   // as the Turnouts page's buttons
#define THROWN_BG          TFT_BROWN
#define SEND_BG            TFT_NAVY

#define NUMBER_DIGITS      4
#define ASPECT_DIGITS      3

// Contact chatter can report a second touch-down within one tap (StatusDisplay.cpp).
#define BUTTON_DEBOUNCE_MS 250
#define ENTER_DEBOUNCE_MS  500       // the tap that opened the page

// ---- State ---------------------------------------------------------------------------------

static bool     _extended = false;            // a signal's aspect; otherwise a basic accessory
static bool     _jmri = false;                // [JMRI #]: numbers are the wire's address - 3
static bool     _numbering_read = false;      // the CDI's default, taken at the first visit
static uint8_t  _field = 0;                   // what the keys type into: 0 the number, 1 the aspect
static char     _digits[2][NUMBER_DIGITS + 1] = { "", "" };
static char     _result[64] = "";
static uint32_t _result_color = TFT_WHITE;

static bool     _dirty_all = true;
static bool     _dirty_fields = true;
static bool     _dirty_result = true;
static uint32_t _entered_ms = 0;
static uint32_t _last_tap_ms = 0;

static const char *const _keys[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "Clear", "0", "Del" };

// ---- Helpers -------------------------------------------------------------------------------

static void _button(int x, int y, int w, int h, const char *label, uint32_t bg, uint32_t border) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(x, y, w, h);

    tft.fillRect(x, y, w, h, bg);
    tft.drawRect(x, y, w, h, border);
    tft.setTextDatum(MC_DATUM);
    DisplayUi_button_text_color(TFT_WHITE, bg, 4);
    tft.drawString(label, x + w / 2, y + h / 2, 4);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static bool _in(int x, int y, int bx, int by, int bw, int bh) {

    return x >= bx && x < bx + bw && y >= by && y < by + bh;
}

static void _key_pos(uint8_t k, int *x, int *y) {

    *x = KP_X0 + (k % 3) * (KP_W + KP_GAP);
    *y = KP_Y0 + (k / 3) * (KP_H + KP_GAP);
}

static long _value(uint8_t field) {

    return _digits[field][0] ? atol(_digits[field]) : -1;
}

// The number field's range, in the kind and numbering chosen.
static void _number_range(long *lo, long *hi) {

    if (_jmri) {
        *lo = 1;                 // the wire's 4..2047
        *hi = 2044;
    } else if (_extended) {
        *lo = 0;                 // the packet address
        *hi = 2047;
    } else {
        *lo = 1;                 // accessory n = output n - 1
        *hi = 2048;
    }
}

// The wire's address for a number in the numbering chosen -- basic: the output 0..2047; extended:
// the packet address -- or -1 when it is out of range.
static long _wire_from(long n) {

    long lo, hi;
    _number_range(&lo, &hi);

    if (n < lo || n > hi) {
        return -1;
    }

    if (_jmri) {
        return n + 3;
    }

    return _extended ? n : n - 1;
}

// And back: the number for a wire's address, or -1 when the numbering chosen has none for it.
static long _number_from(long wire) {

    long n = _jmri ? wire - 3 : (_extended ? wire : wire + 1);
    long lo, hi;
    _number_range(&lo, &hi);

    return (n < lo || n > hi) ? -1 : n;
}

static const char *_number_label(void) {

    if (_extended) {
        return _jmri ? "User address" : "Packet address";
    }

    return _jmri ? "JMRI DCC turnout" : "Accessory";
}

static void _event_text(event_id_t ev, char *buf, size_t len) {

    snprintf(buf, len, "%02X.%02X.%02X.%02X.%02X.%02X.%02X.%02X",
             (unsigned) (uint8_t) (ev >> 56), (unsigned) (uint8_t) (ev >> 48), (unsigned) (uint8_t) (ev >> 40),
             (unsigned) (uint8_t) (ev >> 32), (unsigned) (uint8_t) (ev >> 24), (unsigned) (uint8_t) (ev >> 16),
             (unsigned) (uint8_t) (ev >> 8), (unsigned) (uint8_t) ev);
}

static void _set_result(const char *text, uint32_t color) {

    snprintf(_result, sizeof(_result), "%s", text);
    _result_color = color;
    _dirty_result = true;
}

// ---- Drawing -------------------------------------------------------------------------------

static void _draw_header(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    tft.fillRect(0, 0, UI_CONTENT_W, HDR_H, TFT_BLACK);
    tft.drawFastHLine(0, HDR_H, UI_CONTENT_W, TFT_DARKGREY);

    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString("Keypad", 20, 20, 4);

    _button(KIND_X, TOGGLE_Y, TOGGLE_W, TOGGLE_H, "Basic", _extended ? TFT_BLACK : TFT_NAVY, TFT_WHITE);
    _button(KIND_X + TOGGLE_W, TOGGLE_Y, TOGGLE_W, TOGGLE_H, "Extended", _extended ? TFT_NAVY : TFT_BLACK, TFT_WHITE);
    _button(NUMBERING_X, TOGGLE_Y, TOGGLE_W, TOGGLE_H, "LCC #", _jmri ? TFT_BLACK : TFT_NAVY, TFT_WHITE);
    _button(NUMBERING_X + TOGGLE_W, TOGGLE_Y, TOGGLE_W, TOGGLE_H, "JMRI #", _jmri ? TFT_NAVY : TFT_BLACK, TFT_WHITE);

    DisplayUi_draw_close_icon(CLOSE_CX, CLOSE_CY);
}

static void _draw_keys(void) {

    for (uint8_t k = 0; k < 12; k++) {

        int x, y;
        _key_pos(k, &x, &y);
        _button(x, y, KP_W, KP_H, _keys[k], TFT_BLACK, TFT_WHITE);
    }
}

static void _draw_actions(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    tft.fillRect(SIDE_X, ACTION_Y, SIDE_W, ACTION_H, TFT_BLACK);

    if (_extended) {
        _button(SEND_X, ACTION_Y, ACTION_W, ACTION_H, "Send", SEND_BG, TFT_WHITE);
    } else {
        _button(CLOSED_X, ACTION_Y, ACTION_W, ACTION_H, "Closed", CLOSED_BG, TFT_WHITE);
        _button(THROWN_X, ACTION_Y, ACTION_W, ACTION_H, "Thrown", THROWN_BG, TFT_WHITE);
    }
}

static void _draw_field(int x, int w, const char *label, uint8_t field) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    uint32_t border = (_field == field) ? TFT_YELLOW : TFT_DARKGREY;

    tft.fillRect(x, FIELD_Y, w, FIELD_H, TFT_BLACK);
    tft.drawRect(x, FIELD_Y, w, FIELD_H, border);
    tft.drawRect(x + 1, FIELD_Y + 1, w - 2, FIELD_H - 2, border);

    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    tft.drawString(label, x + 12, FIELD_Y + 8, 2);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString(_digits[field][0] ? _digits[field] : "-", x + 12, FIELD_Y + 36, 4);
}

static void _draw_fields(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(SIDE_X, FIELD_Y, SIDE_W, RESULT_Y - FIELD_Y);

    tft.fillRect(SIDE_X, FIELD_Y, SIDE_W, RESULT_Y - FIELD_Y, TFT_BLACK);

    _draw_field(SIDE_X, NUMBER_W, _number_label(), 0);

    if (_extended) {
        _draw_field(ASPECT_X, ASPECT_W, "Aspect", 1);
    }

    char line[64];
    char ev[24];
    long lo, hi;
    long n = _value(0);
    long wire = _wire_from(n);

    _number_range(&lo, &hi);

    if (wire < 0) {

        snprintf(line, sizeof(line), "%s: %ld - %ld", _number_label(), lo, hi);
        tft.setTextColor(n < 0 ? TFT_LIGHTGREY : TFT_RED, TFT_BLACK);
        tft.drawString(line, SIDE_X, INFO_Y, 4);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
        return;
    }

    // The number both ways
    if (_extended) {

        if (wire >= 4) {
            snprintf(line, sizeof(line), "Packet address %ld = user address %ld", wire, wire - 3);
        } else {
            snprintf(line, sizeof(line), "Packet address %ld (no user address)", wire);
        }

    } else {

        if (wire >= 4) {
            snprintf(line, sizeof(line), "Accessory %ld = JMRI DCC turnout %ld", wire + 1, wire - 3);
        } else {
            snprintf(line, sizeof(line), "Accessory %ld (no JMRI DCC number)", wire + 1);
        }
    }

    tft.drawString(line, SIDE_X, INFO_Y, 4);
    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);

    int y = INFO_Y + 38;

    if (_extended) {

        long aspect = _value(1);

        if (aspect >= 0 && aspect <= 255) {
            _event_text(CallbacksAccessory_extended_event((uint16_t) wire, (uint8_t) aspect), ev, sizeof(ev));
            snprintf(line, sizeof(line), "Aspect %ld, LCC event %s", aspect, ev);
        } else {
            snprintf(line, sizeof(line), "Aspect: 0 - 255");
            if (aspect > 255) {
                tft.setTextColor(TFT_RED, TFT_BLACK);
            }
        }
        tft.drawString(line, SIDE_X, y, 2);

    } else {

        snprintf(line, sizeof(line), "Board %ld, port %ld", wire >> 2, wire & 3);
        tft.drawString(line, SIDE_X, y, 2);

        _event_text(CallbacksAccessory_basic_event((uint16_t) (wire + 1), true), ev, sizeof(ev));
        snprintf(line, sizeof(line), "Closed: LCC event %s", ev);
        tft.drawString(line, SIDE_X, y + INFO_LINE_H, 2);

        _event_text(CallbacksAccessory_basic_event((uint16_t) (wire + 1), false), ev, sizeof(ev));
        snprintf(line, sizeof(line), "Thrown: LCC event %s", ev);
        tft.drawString(line, SIDE_X, y + 2 * INFO_LINE_H, 2);
    }

    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static void _draw_result(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(SIDE_X, RESULT_Y, SIDE_W, RESULT_H);

    tft.fillRect(SIDE_X, RESULT_Y, SIDE_W, RESULT_H, TFT_BLACK);
    tft.setTextColor(_result_color, TFT_BLACK);
    tft.drawString(_result, SIDE_X, RESULT_Y + 6, 4);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

// ---- Actions -------------------------------------------------------------------------------

static void _send(bool closed) {

    long wire = _wire_from(_value(0));

    if (wire < 0) {
        _field = 0;
        _dirty_fields = true;
        _set_result("Not sent: type a number first", TFT_RED);
        return;
    }

    accy_screen_result_t r;
    char text[64];

    if (_extended) {

        long aspect = _value(1);

        if (aspect < 0 || aspect > 255) {
            _field = 1;
            _dirty_fields = true;
            _set_result("Not sent: type an aspect, 0 - 255", TFT_RED);
            return;
        }

        r = CallbacksAccessory_screen_extended((uint16_t) wire, (uint8_t) aspect);
        snprintf(text, sizeof(text), "Sent: %s %ld, aspect %ld", _number_label(), _value(0), aspect);

    } else {

        r = CallbacksAccessory_screen_command((uint16_t) (wire + 1), closed);
        snprintf(text, sizeof(text), "Sent: %s %ld, %s", _number_label(), _value(0), closed ? "closed" : "thrown");
    }

    switch (r) {
        case ACCY_SCREEN_SENT:        _set_result(text, TFT_GREEN);                                break;
        case ACCY_SCREEN_TRACK_OFF:   _set_result("Not sent: no track is on", TFT_RED);     break;
        case ACCY_SCREEN_QUEUE_FULL:  _set_result("Not sent: the gateway's queue is full", TFT_RED); break;
        default:                      _set_result("Not sent: out of range", TFT_RED);              break;
    }
}

// The other numbering, keeping the same decoder: the number typed is converted, or cleared when
// the other numbering has none for it.
static void _set_numbering(bool jmri) {

    long wire = _wire_from(_value(0));

    _jmri = jmri;

    if (wire >= 0) {

        long n = _number_from(wire);

        if (n >= 0) {
            snprintf(_digits[0], sizeof(_digits[0]), "%ld", n);
        } else {
            _digits[0][0] = '\0';
        }
    }
}

static void _key(uint8_t k) {

    char *digits = _digits[_field];
    size_t max = (_field == 0) ? NUMBER_DIGITS : ASPECT_DIGITS;
    size_t len = strlen(digits);

    if (k == 9) {                       // Clear
        digits[0] = '\0';
    } else if (k == 11) {               // Del
        if (len > 0) {
            digits[len - 1] = '\0';
        }
    } else if (len < max) {             // a digit ("0" alone is a valid address and aspect)
        if (len == 1 && digits[0] == '0') {
            len = 0;                    // no leading zero
        }
        digits[len] = _keys[k][0];
        digits[len + 1] = '\0';
    }

    _dirty_fields = true;

    if (_result[0]) {
        _set_result("", TFT_WHITE);     // it was about the number before
    }
}

// ---- The page ------------------------------------------------------------------------------

static void _enter(void) {

    if (!_numbering_read) {
        _jmri = ConfigMemHelper_map_numbering_jmri();
        _numbering_read = true;
    }

    _dirty_all = true;

    if (!DisplayUi_repainting()) {       // a repaint for a browser (Phase 20a) does not lose a tap
        _entered_ms = millis();
    }
}

static void _run(void) {

    DisplayUi_Steady whole(0, 0, UI_CONTENT_W, UI_CONTENT_H, _dirty_all);

    if (_dirty_all) {

        DisplayUi_tft().fillRect(0, 0, UI_CONTENT_W, UI_CONTENT_H, TFT_BLACK);
        _draw_header();
        _draw_keys();
        _draw_actions();
        _dirty_fields = true;
        _dirty_result = true;
        _dirty_all = false;
    }

    if (_dirty_fields) {
        _draw_fields();
        _dirty_fields = false;
    }

    if (_dirty_result) {
        _draw_result();
        _dirty_result = false;
    }
}

static void _touch(int x, int y) {

    if (millis() - _entered_ms < ENTER_DEBOUNCE_MS || millis() - _last_tap_ms < BUTTON_DEBOUNCE_MS) {
        return;
    }
    _last_tap_ms = millis();

    if (y < HDR_H) {

        if (x >= CLOSE_HIT_X0) {
            DisplayUi_close();
        } else if (_in(x, y, KIND_X, TOGGLE_Y, 2 * TOGGLE_W, TOGGLE_H)) {
            bool extended = x >= KIND_X + TOGGLE_W;
            if (extended != _extended) {
                _extended = extended;
                _field = 0;
                _result[0] = '\0';
                _dirty_all = true;
            }
        } else if (_in(x, y, NUMBERING_X, TOGGLE_Y, 2 * TOGGLE_W, TOGGLE_H)) {
            bool jmri = x >= NUMBERING_X + TOGGLE_W;
            if (jmri != _jmri) {
                _set_numbering(jmri);
                _result[0] = '\0';
                _dirty_all = true;
            }
        }
        return;
    }

    for (uint8_t k = 0; k < 12; k++) {

        int kx, ky;
        _key_pos(k, &kx, &ky);

        if (_in(x, y, kx, ky, KP_W, KP_H)) {
            _key(k);
            return;
        }
    }

    if (_in(x, y, SIDE_X, FIELD_Y, NUMBER_W, FIELD_H)) {
        _field = 0;
        _dirty_fields = true;
        return;
    }

    if (_extended && _in(x, y, ASPECT_X, FIELD_Y, ASPECT_W, FIELD_H)) {
        _field = 1;
        _dirty_fields = true;
        return;
    }

    if (_extended) {

        if (_in(x, y, SEND_X, ACTION_Y, ACTION_W, ACTION_H)) {
            _send(false);
        }

    } else if (_in(x, y, CLOSED_X, ACTION_Y, ACTION_W, ACTION_H)) {
        _send(true);
    } else if (_in(x, y, THROWN_X, ACTION_Y, ACTION_W, ACTION_H)) {
        _send(false);
    }
}

const ui_page_t PageAccyKeypad = { "Keypad", _enter, _run, _touch, NULL, NULL };

#endif /* STATUS_DISPLAY_ENABLED */
