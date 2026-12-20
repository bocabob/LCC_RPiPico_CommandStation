/*
 * page_accy_edit.cpp -- the Accessory Map's line editor (Phase 19c, 2026-10-22). Opened from the
 * Turnouts page's Station view (PageAccyEdit_open(): [New line], or a line tapped with [Edit] on);
 * closed by [Save], [Cancel], the cross, or any tab. Nothing is stored until [Save].
 *
 *   - Name: a tap opens the keyboard (DisplayUi_keyboard(), which opens this page again).
 *   - Kind: [Turnout | Signal].
 *   - Number, in LCC numbering, as the CDI keeps it (work_plan.md Phase 19, decision 3): a
 *     turnout's accessory 1-2048, a signal's packet address 0-2047. Beside it, the same accessory in
 *     JMRI's numbering. Typed on the keys on the right, as are a signal's two aspects: a tap on a
 *     field selects it (framed in yellow).
 *   - Event A (closes a turnout, sends a signal aspect A) and Event B: [Learn] takes the next event
 *     heard on the bus (CallbacksAccyMap_learn_*(), which skips the fast clock), [None] clears it.
 *     There is no typing of event IDs here: JMRI's CDI or the web page does that.
 *   - Off packet (turnouts): as the gateway's mode, always, never -- a tap cycles.
 *   - [Clear line]: after a Yes/No dialog, the line is emptied (stored at once).
 *
 * [Save] checks the number and the aspects, then stores the line through
 * ConfigMemHelper_write_map_line(): the path a CDI write takes, so JMRI and the web page show it.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "display_ui.h"

#if defined(STATUS_DISPLAY_ENABLED)

#include "Arduino.h"

#include "../application_callbacks/callbacks_accy_map.h"

// ---- Layout (1024 x 536 content area) ------------------------------------------------------

#define HDR_H              68
#define CLEAR_X            560
#define CLEAR_W            200
#define CLEAR_Y            9
#define CLEAR_H            50
#define CLOSE_CX           984       // the cross, in the corner as on the Settings page
#define CLOSE_CY           (HDR_H / 2)
#define CLOSE_HIT_X0       940

#define LABEL_X            20
#define CTRL_X             150
#define ROW_Y0             80
#define ROW_H              56
#define ROW_GAP            10
#define ROW_Y(r)           (ROW_Y0 + (r) * (ROW_H + ROW_GAP))
#define NAME_W             500
#define KIND_W             160       // each half of [Turnout | Signal]
#define NUMBER_W           150
#define NUMBER_INFO_X      320
#define ASPECT_X           380
#define ASPECT_W           90
#define LEARN_X            480
#define NONE_X             575
#define SMALL_W            85
#define OFF_W              320
#define STATUS_Y           476

// The keys: the keypad page's, moved to the right
#define KP_X0              700
#define KP_Y0              80
#define KP_W               95
#define KP_H               75
#define KP_GAP             10
#define SAVE_X             700
#define CANCEL_X           855
#define ACTION_Y           430
#define ACTION_W           150
#define ACTION_H           70

#define NUMBER_DIGITS      4
#define ASPECT_DIGITS      3

#define BUTTON_DEBOUNCE_MS 250
#define ENTER_DEBOUNCE_MS  500

// ---- State ---------------------------------------------------------------------------------

typedef enum { FIELD_NUMBER, FIELD_ASPECT_A, FIELD_ASPECT_B } field_enum;

static uint8_t            _line = 0;
static bool               _fresh = false;       // PageAccyEdit_open(): load the line at enter()
static config_map_line_t  _draft;
static char               _digits[3][6];        // the number, aspect A, aspect B; room for a stored 65535
static field_enum         _field = FIELD_NUMBER;
static int8_t             _learning_for = -1;   // 0 event A, 1 event B, while the map is learning
static char               _status[80] = "";
static uint32_t           _status_color = TFT_LIGHTGREY;
static bool               _confirm_clear = false;

static bool               _dirty_all = true;
static bool               _dirty_rows = true;
static bool               _dirty_status = true;
static uint32_t           _entered_ms = 0;
static uint32_t           _last_tap_ms = 0;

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

static bool _extended(void) {

    return _draft.kind == CSCFG_MAP_KIND_EXTENDED;
}

static long _value(field_enum field) {

    return _digits[field][0] ? atol(_digits[field]) : -1;
}

static void _set_status(const char *text, uint32_t color) {

    snprintf(_status, sizeof(_status), "%s", text);
    _status_color = color;
    _dirty_status = true;
}

static void _event_text(event_id_t ev, char *buf, size_t len) {

    if (ev == 0) {
        snprintf(buf, len, "(none)");
        return;
    }

    snprintf(buf, len, "%02X.%02X.%02X.%02X.%02X.%02X.%02X.%02X",
             (unsigned) (uint8_t) (ev >> 56), (unsigned) (uint8_t) (ev >> 48), (unsigned) (uint8_t) (ev >> 40),
             (unsigned) (uint8_t) (ev >> 32), (unsigned) (uint8_t) (ev >> 24), (unsigned) (uint8_t) (ev >> 16),
             (unsigned) (uint8_t) (ev >> 8), (unsigned) (uint8_t) ev);
}

static const char *_off_label(uint8_t off) {

    switch (off) {
        case CSCFG_MAP_OFF_ALWAYS:  return "Always";
        case CSCFG_MAP_OFF_NEVER:   return "Never";
        default:                    return "As the gateway's mode";
    }
}

static void _stop_learning(void) {

    if (_learning_for >= 0) {
        CallbacksAccyMap_learn_stop();
        _learning_for = -1;
        _dirty_rows = true;
    }
}

// ---- Drawing -------------------------------------------------------------------------------

static void _draw_header(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    tft.fillRect(0, 0, UI_CONTENT_W, HDR_H, TFT_BLACK);
    tft.drawFastHLine(0, HDR_H, UI_CONTENT_W, TFT_DARKGREY);

    char title[32];
    snprintf(title, sizeof(title), "Accessory Map, line %u", (unsigned) _line + 1);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString(title, 20, 20, 4);

    _button(CLEAR_X, CLEAR_Y, CLEAR_W, CLEAR_H, "Clear line", TFT_BLACK, TFT_WHITE);
    DisplayUi_draw_close_icon(CLOSE_CX, CLOSE_CY);
}

static void _draw_keys(void) {

    for (uint8_t k = 0; k < 12; k++) {
        int x, y;
        _key_pos(k, &x, &y);
        _button(x, y, KP_W, KP_H, _keys[k], TFT_BLACK, TFT_WHITE);
    }

    _button(SAVE_X, ACTION_Y, ACTION_W, ACTION_H, "Save", TFT_DARKGREEN, TFT_WHITE);
    _button(CANCEL_X, ACTION_Y, ACTION_W, ACTION_H, "Cancel", TFT_BLACK, TFT_WHITE);
}

static void _label(int row, const char *text) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    tft.drawString(text, LABEL_X, ROW_Y(row) + 20, 2);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static void _box(int x, int y, int w, const char *text, bool selected, bool grey) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    uint32_t border = selected ? TFT_YELLOW : TFT_DARKGREY;

    tft.fillRect(x, y, w, ROW_H, TFT_BLACK);
    tft.drawRect(x, y, w, ROW_H, border);
    tft.drawRect(x + 1, y + 1, w - 2, ROW_H - 2, border);
    tft.setTextColor(grey ? TFT_LIGHTGREY : TFT_WHITE, TFT_BLACK);
    tft.drawString(text, x + 12, y + 16, 4);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static void _draw_event_row(int row, bool b) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    int y = ROW_Y(row);
    char text[24];

    _label(row, b ? (_extended() ? "Event B" : "Thrown by") : (_extended() ? "Event A" : "Closed by"));

    _event_text(CallbacksAccyMap_event(b ? _draft.event_b : _draft.event_a), text, sizeof(text));
    tft.setTextColor(CallbacksAccyMap_event(b ? _draft.event_b : _draft.event_a) ? TFT_WHITE : TFT_LIGHTGREY, TFT_BLACK);
    tft.drawString(text, CTRL_X, y + 20, 2);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);

    if (_extended()) {
        field_enum f = b ? FIELD_ASPECT_B : FIELD_ASPECT_A;
        _box(ASPECT_X, y, ASPECT_W, _digits[f][0] ? _digits[f] : "-", _field == f, false);
    }

    bool learning = _learning_for == (b ? 1 : 0);
    _button(LEARN_X, y, SMALL_W, ROW_H, learning ? "Stop" : "Learn", learning ? TFT_NAVY : TFT_BLACK, TFT_WHITE);
    _button(NONE_X, y, SMALL_W, ROW_H, "None", TFT_BLACK, TFT_WHITE);
}

static void _draw_rows(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(0, ROW_Y0, KP_X0 - 10, STATUS_Y - ROW_Y0);

    tft.fillRect(0, ROW_Y0, KP_X0 - 10, STATUS_Y - ROW_Y0, TFT_BLACK);

    // Name
    _label(0, "Name");
    _box(CTRL_X, ROW_Y(0), NAME_W, _draft.name[0] ? _draft.name : "(none: tap to type one)", false, _draft.name[0] == '\0');

    // Kind
    _label(1, "Kind");
    _button(CTRL_X, ROW_Y(1), KIND_W, ROW_H, "Turnout", _extended() ? TFT_BLACK : TFT_NAVY, TFT_WHITE);
    _button(CTRL_X + KIND_W, ROW_Y(1), KIND_W, ROW_H, "Signal", _extended() ? TFT_NAVY : TFT_BLACK, TFT_WHITE);

    // Number, and the same accessory in JMRI's numbering
    _label(2, _extended() ? "Address" : "Accessory");
    _box(CTRL_X, ROW_Y(2), NUMBER_W, _digits[FIELD_NUMBER][0] ? _digits[FIELD_NUMBER] : "-", _field == FIELD_NUMBER, false);

    char line1[48] = "";
    char line2[48] = "";
    long n = _value(FIELD_NUMBER);

    if (_extended()) {
        if (n < 0 || n > CSCFG_MAP_EXTENDED_MAX) {
            snprintf(line1, sizeof(line1), "Packet address, 0 - %d", CSCFG_MAP_EXTENDED_MAX);
        } else if (n >= 4) {
            snprintf(line1, sizeof(line1), "= user address %ld", n - 3);
        } else {
            snprintf(line1, sizeof(line1), "(no user address)");
        }
    } else {
        if (n < CSCFG_MAP_BASIC_MIN || n > CSCFG_MAP_BASIC_MAX) {
            snprintf(line1, sizeof(line1), "Accessory, %d - %d", CSCFG_MAP_BASIC_MIN, CSCFG_MAP_BASIC_MAX);
        } else {
            if (n >= 5) {
                snprintf(line1, sizeof(line1), "= JMRI DCC turnout %ld", n - 4);
            } else {
                snprintf(line1, sizeof(line1), "(no JMRI DCC number)");
            }
            snprintf(line2, sizeof(line2), "board %ld, port %ld", (n - 1) >> 2, (n - 1) & 3);
        }
    }

    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    tft.drawString(line1, NUMBER_INFO_X, ROW_Y(2) + 8, 2);
    tft.drawString(line2, NUMBER_INFO_X, ROW_Y(2) + 30, 2);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);

    // The two events
    _draw_event_row(3, false);
    _draw_event_row(4, true);

    // The off packet (turnouts only)
    if (!_extended()) {
        _label(5, "Off packet");
        _button(CTRL_X, ROW_Y(5), OFF_W, ROW_H, _off_label(_draft.off_packet), TFT_BLACK, TFT_WHITE);
    }

    _dirty_rows = false;
}

static void _draw_status(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(0, STATUS_Y, KP_X0 - 10, UI_CONTENT_H - STATUS_Y);

    tft.fillRect(0, STATUS_Y, KP_X0 - 10, UI_CONTENT_H - STATUS_Y, TFT_BLACK);
    tft.setTextColor(_status_color, TFT_BLACK);
    tft.drawString(_status, LABEL_X, STATUS_Y + 12, 2);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);

    _dirty_status = false;
}

// ---- Loading and saving --------------------------------------------------------------------

static void _load(void) {

    const config_map_line_t *l = ConfigMemHelper_map_line(_line);

    memset(_digits, 0, sizeof(_digits));

    if (l && l->kind != CSCFG_MAP_KIND_UNUSED) {

        _draft = *l;
        _draft.name[sizeof(_draft.name) - 1] = '\0';
        snprintf(_digits[FIELD_NUMBER], sizeof(_digits[FIELD_NUMBER]), "%u", (unsigned) ((l->number_be[0] << 8) | l->number_be[1]));
        snprintf(_digits[FIELD_ASPECT_A], sizeof(_digits[FIELD_ASPECT_A]), "%u", (unsigned) l->aspect_a);
        snprintf(_digits[FIELD_ASPECT_B], sizeof(_digits[FIELD_ASPECT_B]), "%u", (unsigned) l->aspect_b);
        _set_status("", TFT_LIGHTGREY);

    } else {

        // A new line: a turnout, nothing set; a signal would send aspects 0 and 1
        memset(&_draft, 0, sizeof(_draft));
        _draft.kind = CSCFG_MAP_KIND_BASIC;
        _draft.off_packet = CSCFG_MAP_OFF_AS_MODE;
        snprintf(_digits[FIELD_ASPECT_A], sizeof(_digits[FIELD_ASPECT_A]), "0");
        snprintf(_digits[FIELD_ASPECT_B], sizeof(_digits[FIELD_ASPECT_B]), "1");
        _set_status("A new line: type its number, then Learn its events.", TFT_LIGHTGREY);
    }

    _field = FIELD_NUMBER;
    _confirm_clear = false;
}

static void _save(void) {

    long n = _value(FIELD_NUMBER);

    if (_extended() ? (n < 0 || n > CSCFG_MAP_EXTENDED_MAX) : (n < CSCFG_MAP_BASIC_MIN || n > CSCFG_MAP_BASIC_MAX)) {
        _field = FIELD_NUMBER;
        _dirty_rows = true;
        _set_status(_extended() ? "Not saved: the address is 0 - 2047." : "Not saved: the accessory number is 1 - 2048.", TFT_RED);
        return;
    }

    config_map_line_t line = _draft;

    line.number_be[0] = (uint8_t) (n >> 8);
    line.number_be[1] = (uint8_t) n;

    if (_extended()) {

        long a = _value(FIELD_ASPECT_A);
        long b = _value(FIELD_ASPECT_B);

        if (a < 0 || a > 255 || b < 0 || b > 255) {
            _field = (a < 0 || a > 255) ? FIELD_ASPECT_A : FIELD_ASPECT_B;
            _dirty_rows = true;
            _set_status("Not saved: an aspect is 0 - 255.", TFT_RED);
            return;
        }

        line.aspect_a = (uint8_t) a;
        line.aspect_b = (uint8_t) b;
        line.off_packet = CSCFG_MAP_OFF_AS_MODE;   // turnouts only

    } else {

        line.aspect_a = 0;
        line.aspect_b = 0;
    }

    _stop_learning();

    if (!ConfigMemHelper_write_map_line(_line, &line)) {
        _set_status("Not saved: the EEPROM did not take the write.", TFT_RED);
        return;
    }

    DisplayUi_close();
}

static void _clear(void) {

    config_map_line_t line;
    memset(&line, 0, sizeof(line));

    _stop_learning();

    if (!ConfigMemHelper_write_map_line(_line, &line)) {
        _confirm_clear = false;
        _dirty_all = true;
        _set_status("Not cleared: the EEPROM did not take the write.", TFT_RED);
        return;
    }

    DisplayUi_close();
}

static void _name_typed(const char *text) {

    strncpy(_draft.name, text, sizeof(_draft.name) - 1);
    _draft.name[sizeof(_draft.name) - 1] = '\0';
}

// ---- Actions -------------------------------------------------------------------------------

static void _key(uint8_t k) {

    char *digits = _digits[_field];
    size_t max = (_field == FIELD_NUMBER) ? NUMBER_DIGITS : ASPECT_DIGITS;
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

    _dirty_rows = true;
}

static void _learn(bool b) {

    if (_learning_for == (b ? 1 : 0)) {
        _stop_learning();
        _set_status("", TFT_LIGHTGREY);
        return;
    }

    CallbacksAccyMap_learn_start();
    _learning_for = b ? 1 : 0;
    _dirty_rows = true;
    _set_status("Waiting for an event: press the button, or change the turnout in JMRI.", TFT_YELLOW);
}

// ---- The page ------------------------------------------------------------------------------

void PageAccyEdit_open(uint8_t line) {

    _line = (line < CSCFG_MAP_LINES) ? line : 0;
    _fresh = true;
    DisplayUi_open(&PageAccyEdit);
}

static void _enter(void) {

    if (_fresh) {

        // From the Turnouts page: this line as stored. Back from the keyboard: the draft as it was.
        CallbacksAccyMap_learn_stop();
        CallbacksAccyMap_learned(NULL);   // drop an event taken for an editor that was left
        _learning_for = -1;
        _load();
        _fresh = false;
    }

    _dirty_all = true;

    if (!DisplayUi_repainting()) {       // a repaint for a browser (Phase 20a) does not lose a tap
        _entered_ms = millis();
    }
}

static void _run(void) {

    // An event taken by [Learn]
    event_id_t event_id;

    if (_learning_for >= 0 && CallbacksAccyMap_learned(&event_id)) {

        char text[64], ev[24];
        _event_text(event_id, ev, sizeof(ev));

        CallbacksAccyMap_put_event(_learning_for ? _draft.event_b : _draft.event_a, event_id);
        snprintf(text, sizeof(text), "Event %c taken: %s. Save to keep it.", _learning_for ? 'B' : 'A', ev);
        _set_status(text, TFT_GREEN);
        _learning_for = -1;
        _dirty_rows = true;

    } else if (_learning_for >= 0 && !CallbacksAccyMap_learning()) {

        _learning_for = -1;   // stopped elsewhere
        _dirty_rows = true;
    }

    DisplayUi_Steady whole(0, 0, UI_CONTENT_W, UI_CONTENT_H, _dirty_all);

    if (_dirty_all) {

        DisplayUi_tft().fillRect(0, 0, UI_CONTENT_W, UI_CONTENT_H, TFT_BLACK);
        _draw_header();
        _draw_keys();
        _dirty_rows = true;
        _dirty_status = true;
        _dirty_all = false;

        if (_confirm_clear) {
            char title[40];
            snprintf(title, sizeof(title), "Clear line %u?", (unsigned) _line + 1);
            _draw_rows();
            _draw_status();
            DisplayUi_draw_dialog(title, "Its name, number and events are removed,", "and stored at once.", TFT_RED);
            return;
        }
    }

    if (_confirm_clear) {
        return;
    }

    if (_dirty_rows) {
        _draw_rows();
    }

    if (_dirty_status) {
        _draw_status();
    }
}

static void _touch(int x, int y) {

    if (millis() - _entered_ms < ENTER_DEBOUNCE_MS || millis() - _last_tap_ms < BUTTON_DEBOUNCE_MS) {
        return;
    }
    _last_tap_ms = millis();

    if (_confirm_clear) {

        int hit = DisplayUi_dialog_hit(x, y);

        if (hit == 1) {
            _clear();
        } else if (hit == 0) {
            _confirm_clear = false;
            _dirty_all = true;
        }
        return;
    }

    if (y < HDR_H) {

        if (x >= CLOSE_HIT_X0) {
            _stop_learning();
            DisplayUi_close();
        } else if (_in(x, y, CLEAR_X, CLEAR_Y, CLEAR_W, CLEAR_H)) {
            _confirm_clear = true;
            _dirty_all = true;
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

    if (_in(x, y, SAVE_X, ACTION_Y, ACTION_W, ACTION_H)) {
        _save();
        return;
    }

    if (_in(x, y, CANCEL_X, ACTION_Y, ACTION_W, ACTION_H)) {
        _stop_learning();
        DisplayUi_close();
        return;
    }

    if (_in(x, y, CTRL_X, ROW_Y(0), NAME_W, ROW_H)) {
        _stop_learning();
        char title[40];
        snprintf(title, sizeof(title), "Line %u name", (unsigned) _line + 1);
        DisplayUi_keyboard(title, "Shown on the Turnouts page, up to 15 characters.", _draft.name, 0,
                           CSCFG_LEN_MAP_NAME - 1, false, _name_typed, &PageAccyEdit);
        return;
    }

    if (_in(x, y, CTRL_X, ROW_Y(1), 2 * KIND_W, ROW_H)) {
        uint8_t kind = (x < CTRL_X + KIND_W) ? CSCFG_MAP_KIND_BASIC : CSCFG_MAP_KIND_EXTENDED;
        if (kind != _draft.kind) {
            _draft.kind = kind;
            _field = FIELD_NUMBER;
            _dirty_rows = true;
        }
        return;
    }

    if (_in(x, y, CTRL_X, ROW_Y(2), NUMBER_W, ROW_H)) {
        _field = FIELD_NUMBER;
        _dirty_rows = true;
        return;
    }

    for (int r = 0; r < 2; r++) {

        bool b = r == 1;
        int ry = ROW_Y(3 + r);

        if (_extended() && _in(x, y, ASPECT_X, ry, ASPECT_W, ROW_H)) {
            _field = b ? FIELD_ASPECT_B : FIELD_ASPECT_A;
            _dirty_rows = true;
            return;
        }

        if (_in(x, y, LEARN_X, ry, SMALL_W, ROW_H)) {
            _learn(b);
            return;
        }

        if (_in(x, y, NONE_X, ry, SMALL_W, ROW_H)) {
            if (_learning_for == (b ? 1 : 0)) {
                _stop_learning();
            }
            memset(b ? _draft.event_b : _draft.event_a, 0, 8);
            _set_status("", TFT_LIGHTGREY);
            _dirty_rows = true;
            return;
        }
    }

    if (!_extended() && _in(x, y, CTRL_X, ROW_Y(5), OFF_W, ROW_H)) {
        _draft.off_packet = (uint8_t) ((_draft.off_packet + 1) % (CSCFG_MAP_OFF_NEVER + 1));
        _dirty_rows = true;
    }
}

const ui_page_t PageAccyEdit = { "Accessory line", _enter, _run, _touch, NULL, NULL };

#endif /* STATUS_DISPLAY_ENABLED */
