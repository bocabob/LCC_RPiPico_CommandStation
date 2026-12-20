/*
 * page_keyboard.cpp -- the on-screen keyboard (Phase 17a, 2026-10-13; a form of two fields since
 * 17c): lines of text typed on the touch screen, then handed back together to the page that asked
 * for them (DisplayUi_keyboard_form() and DisplayUi_keyboard(), display_ui.h). Its users: the
 * Settings page's [Network Credentials] (the network name and the password, together).
 *
 *   The title; each field under its label ('*' for a password until [Show]); a tap on a field
 *   selects it, and only the selected one shows the cursor and takes the keys. [Cancel] and [OK]
 *   to the right of the fields. A hint line for the selected field, and its count of characters.
 *   Four rows of ten keys: digits, then letters, or with [#+=] every printable ASCII symbol; [Shift]
 *   switches the letters to capitals and back (it stays until tapped again). The bottom row:
 *   [Shift] [#+=] [Space] [Show] (a password field only) [Del].
 *
 * Every printable ASCII character can be typed (a WPA2 password may use any of them): the digits
 * and the letters, '-' '_' '.' '@' on the letter keys, and the other 28 symbols on the symbol keys.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "display_ui.h"

#if defined(STATUS_DISPLAY_ENABLED)

#include "Arduino.h"

// ---- Layout --------------------------------------------------------------------------------

#define TITLE_X            16
#define TITLE_Y            8

#define FIELD_X            16
#define FIELD_W            680
#define FIELD_H            48
#define FIELD_PAD          14
#define FIELD_LABEL_Y0     40       // field i's label at FIELD_LABEL_Y0 + i * FIELD_STEP (font 2)
#define FIELD_Y0           58       // field i's box at FIELD_Y0 + i * FIELD_STEP
#define FIELD_STEP         72       // field 1: label 112, box 130-178

#define ACT_X              712
#define ACT_W              296      // to x 1008, the keys' right edge
#define ACT_H              FIELD_H
#define CANCEL_Y           FIELD_Y0
#define OK_Y               (FIELD_Y0 + FIELD_STEP)

#define HINT_Y             186

#define KEYS_X0            16
#define KEYS_Y0            208
#define KEY_W              92
#define KEY_H              58       // 72 before the second field (17c)
#define KEY_GAP            6
#define COL_STEP           (KEY_W + 8)
#define ROW_STEP           (KEY_H + KEY_GAP)
#define KEYS_W             (10 * KEY_W + 9 * 8)             // 992: ends at x 1008
#define CHAR_ROWS          4

// The bottom row: [Shift] [#+=] [Space] [Show] [Del], KEYS_W wide.
#define BOT_Y              (KEYS_Y0 + CHAR_ROWS * ROW_STEP)  // 464: ends at y 522, above the page bar
#define SHIFT_X            KEYS_X0
#define SHIFT_W            150
#define SYM_X              (SHIFT_X + SHIFT_W + 8)
#define SYM_W              150
#define SPACE_X            (SYM_X + SYM_W + 8)
#define SPACE_W            400
#define SHOW_X             (SPACE_X + SPACE_W + 8)
#define SHOW_W             110
#define DEL_X              (SHOW_X + SHOW_W + 8)
#define DEL_W              150

#define OPEN_IGNORE_MS     500      // the tap that opened the keyboard, and its chatter
#define KEY_DEBOUNCE_MS    150      // one character per tap

// The character keys, ten to a row. Letters: the digits, then QWERTY, with - _ . @ in the gaps.
// Symbols: the digits, then the other 28 printable symbols, and - _ again.
static const char *const _letter_rows[CHAR_ROWS] = { "1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm_.@" };
static const char *const _symbol_rows[CHAR_ROWS] = { "1234567890", "!\"#$%&'()*", "+,/:;<=>?[", "\\]^`{|}~-_" };

// ---- State ---------------------------------------------------------------------------------

typedef struct {

    char    label[32];
    char    hint[96];
    char    text[DISPLAYUI_TEXT_MAX + 1];
    uint8_t len;
    uint8_t min_len;
    uint8_t max_len;
    bool    password;
    bool    show;                    // a password shown as typed

} field_t;

static char     _title[48];
static field_t  _fields[DISPLAYUI_FORM_FIELDS];
static uint8_t  _count = 1;
static uint8_t  _sel = 0;            // the field the keys type into
static bool     _shift = false;
static bool     _symbols = false;
static bool     _refused = false;    // OK was refused on the selected field: its hint is drawn red
static DisplayUi_form_done_t _done = NULL;
static const ui_page_t *_back = NULL;

static DisplayUi_text_done_t _done_one = NULL;   // DisplayUi_keyboard()'s caller

static bool     _first_draw = true;
static uint32_t _entered_ms = 0;
static uint32_t _last_key_ms = 0;

// ---- Drawing -------------------------------------------------------------------------------

static bool _in(int x, int y, int bx, int by, int bw, int bh) {

    return x >= bx && x < bx + bw && y >= by && y < by + bh;
}

static int _field_y(uint8_t i) {

    return FIELD_Y0 + i * FIELD_STEP;
}

static void _key(int x, int y, int w, int h, const char *label, uint32_t bg, uint32_t fg) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(x, y, w, h);

    tft.fillRect(x, y, w, h, bg);
    tft.drawRect(x, y, w, h, fg);
    tft.setTextDatum(MC_DATUM);
    DisplayUi_button_text_color(fg, bg, 4);
    tft.drawString(label, x + w / 2, y + h / 2, 4);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static char _key_char(uint8_t row, uint8_t col) {

    if (_symbols) {
        return _symbol_rows[row][col];
    }

    char c = _letter_rows[row][col];

    return (_shift && c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

// Field i: its label and box; the selected one with a white frame and the cursor.
static void _draw_field(uint8_t i) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    field_t *f = &_fields[i];
    int label_y = FIELD_LABEL_Y0 + i * FIELD_STEP;
    int box_y = _field_y(i);
    bool selected = (i == _sel);
    DisplayUi_Steady steady(FIELD_X, label_y, FIELD_W, box_y + FIELD_H - label_y);

    tft.fillRect(FIELD_X, label_y, FIELD_W, box_y + FIELD_H - label_y, TFT_BLACK);

    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(selected ? TFT_WHITE : TFT_LIGHTGREY, TFT_BLACK);
    tft.drawString(f->label, FIELD_X, label_y, 2);

    tft.drawRect(FIELD_X, box_y, FIELD_W, FIELD_H, selected ? TFT_WHITE : TFT_DARKGREY);
    if (selected) {
        tft.drawRect(FIELD_X + 1, box_y + 1, FIELD_W - 2, FIELD_H - 2, TFT_WHITE);
    }

    char shown[DISPLAYUI_TEXT_MAX + 1];

    for (uint8_t k = 0; k < f->len; k++) {
        shown[k] = (f->password && !f->show) ? '*' : f->text[k];
    }
    shown[f->len] = '\0';

    // Only the end of the text when all of it does not fit, after a grey '<'.
    int room = FIELD_W - 2 * FIELD_PAD - 8;          // the cursor's room
    int x = FIELD_X + FIELD_PAD;
    int y = box_y + (FIELD_H - 26) / 2;              // font 4 is 26 pixels high
    const char *from = shown;

    if (tft.textWidth(from, 4) > room) {

        int lt = tft.textWidth("<", 4) + 6;

        while (*from && tft.textWidth(from, 4) > room - lt) {
            from++;
        }

        tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
        tft.drawString("<", x, y, 4);
        x += lt;
    }

    tft.setTextColor(selected ? TFT_WHITE : TFT_LIGHTGREY, TFT_BLACK);

    if (*from) {
        tft.drawString(from, x, y, 4);
        x += tft.textWidth(from, 4);
    }

    if (selected) {
        tft.fillRect(x + 2, box_y + 10, 3, FIELD_H - 20, TFT_WHITE);   // the cursor
    }

    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static void _draw_hint(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    field_t *f = &_fields[_sel];
    DisplayUi_Steady steady(KEYS_X0, HINT_Y, KEYS_W, 16);

    tft.fillRect(KEYS_X0, HINT_Y, KEYS_W, 16, TFT_BLACK);

    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(_refused ? TFT_RED : TFT_LIGHTGREY, TFT_BLACK);
    tft.drawString(f->hint, KEYS_X0, HINT_Y, 2);

    char count[12];
    snprintf(count, sizeof(count), "%u / %u", (unsigned)f->len, (unsigned)f->max_len);
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    tft.drawString(count, KEYS_X0 + KEYS_W, HINT_Y, 2);

    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static void _draw_keys(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    field_t *f = &_fields[_sel];
    DisplayUi_Steady steady(KEYS_X0, KEYS_Y0, KEYS_W, BOT_Y + KEY_H - KEYS_Y0);

    tft.fillRect(KEYS_X0, KEYS_Y0, KEYS_W, BOT_Y + KEY_H - KEYS_Y0, TFT_BLACK);

    for (uint8_t r = 0; r < CHAR_ROWS; r++) {

        for (uint8_t c = 0; c < 10; c++) {

            char label[2] = { _key_char(r, c), '\0' };
            _key(KEYS_X0 + c * COL_STEP, KEYS_Y0 + r * ROW_STEP, KEY_W, KEY_H, label, TFT_BLACK, TFT_WHITE);
        }
    }

    // [Shift] has nothing to do on the symbol keys: grey there.
    _key(SHIFT_X, BOT_Y, SHIFT_W, KEY_H, "Shift", (_shift && !_symbols) ? TFT_NAVY : TFT_BLACK, _symbols ? TFT_DARKGREY : TFT_WHITE);
    _key(SYM_X, BOT_Y, SYM_W, KEY_H, _symbols ? "abc" : "#+=", _symbols ? TFT_NAVY : TFT_BLACK, TFT_WHITE);
    _key(SPACE_X, BOT_Y, SPACE_W, KEY_H, "Space", TFT_BLACK, TFT_WHITE);

    if (f->password) {
        _key(SHOW_X, BOT_Y, SHOW_W, KEY_H, f->show ? "Hide" : "Show", f->show ? TFT_NAVY : TFT_BLACK, TFT_WHITE);
    }

    _key(DEL_X, BOT_Y, DEL_W, KEY_H, "Del", TFT_BLACK, TFT_WHITE);
}

static void _draw_all(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(0, 0, UI_CONTENT_W, UI_CONTENT_H);

    tft.fillRect(0, 0, UI_CONTENT_W, UI_CONTENT_H, TFT_BLACK);

    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString(_title, TITLE_X, TITLE_Y, 4);

    _key(ACT_X, CANCEL_Y, ACT_W, ACT_H, "Cancel", TFT_BLACK, TFT_WHITE);
    _key(ACT_X, OK_Y, ACT_W, ACT_H, "OK", TFT_DARKGREEN, TFT_WHITE);

    for (uint8_t i = 0; i < _count; i++) {
        _draw_field(i);
    }

    _draw_hint();
    _draw_keys();
}

// ---- Actions -------------------------------------------------------------------------------

static void _select(uint8_t i) {

    if (i == _sel || i >= _count) {
        return;
    }

    uint8_t was = _sel;

    _sel = i;
    _refused = false;

    _draw_field(was);
    _draw_field(_sel);
    _draw_hint();
    _draw_keys();                            // [Show] belongs to the selected field
}

static void _type(char c) {

    field_t *f = &_fields[_sel];

    if (f->len >= f->max_len) {
        return;
    }

    f->text[f->len++] = c;
    f->text[f->len] = '\0';
    _refused = false;

    _draw_field(_sel);
    _draw_hint();
}

static void _delete(void) {

    field_t *f = &_fields[_sel];

    if (f->len == 0) {
        return;
    }

    f->text[--f->len] = '\0';
    _refused = false;

    _draw_field(_sel);
    _draw_hint();
}

static void _ok(void) {

    // Every field must pass; the first one that does not is selected and its hint goes red.
    for (uint8_t i = 0; i < _count; i++) {

        field_t *f = &_fields[i];

        if (f->len > 0 && f->len < f->min_len) {
            _select(i);
            _refused = true;
            _draw_hint();
            return;
        }
    }

    const char *texts[DISPLAYUI_FORM_FIELDS];

    for (uint8_t i = 0; i < _count; i++) {
        texts[i] = _fields[i].text;
    }

    if (_done) {
        _done(texts);
    }

    DisplayUi_open(_back);
}

// ---- The page ------------------------------------------------------------------------------

static void _enter(void) {

    _first_draw = true;

    if (!DisplayUi_repainting()) {       // a repaint for a browser (Phase 20a) does not lose a tap
        _entered_ms = millis();
    }
}

static void _run(void) {

    if (_first_draw) {
        _draw_all();
        _first_draw = false;
    }
}

static void _touch(int x, int y) {

    uint32_t now = millis();

    if (now - _entered_ms < OPEN_IGNORE_MS || now - _last_key_ms < KEY_DEBOUNCE_MS) {
        return;
    }
    _last_key_ms = now;

    if (_in(x, y, ACT_X, OK_Y, ACT_W, ACT_H)) {
        _ok();
        return;
    }

    if (_in(x, y, ACT_X, CANCEL_Y, ACT_W, ACT_H)) {
        DisplayUi_open(_back);
        return;
    }

    // A field, by its box or its label.
    for (uint8_t i = 0; i < _count; i++) {

        int label_y = FIELD_LABEL_Y0 + i * FIELD_STEP;

        if (_in(x, y, FIELD_X, label_y, FIELD_W, _field_y(i) + FIELD_H - label_y)) {
            _select(i);
            return;
        }
    }

    if (y >= KEYS_Y0 && y < BOT_Y) {

        int r = (y - KEYS_Y0) / ROW_STEP;
        int c = (x - KEYS_X0) / COL_STEP;

        // On a key, not in the gap beside it.
        if (x >= KEYS_X0 && c < 10 && _in(x, y, KEYS_X0 + c * COL_STEP, KEYS_Y0 + r * ROW_STEP, KEY_W, KEY_H)) {
            _type(_key_char((uint8_t)r, (uint8_t)c));
        }
        return;
    }

    field_t *f = &_fields[_sel];

    if (_in(x, y, SHIFT_X, BOT_Y, SHIFT_W, KEY_H)) {

        if (!_symbols) {
            _shift = !_shift;
            _draw_keys();
        }

    } else if (_in(x, y, SYM_X, BOT_Y, SYM_W, KEY_H)) {

        _symbols = !_symbols;
        _draw_keys();

    } else if (_in(x, y, SPACE_X, BOT_Y, SPACE_W, KEY_H)) {

        _type(' ');

    } else if (f->password && _in(x, y, SHOW_X, BOT_Y, SHOW_W, KEY_H)) {

        f->show = !f->show;
        _draw_keys();
        _draw_field(_sel);

    } else if (_in(x, y, DEL_X, BOT_Y, DEL_W, KEY_H)) {

        _delete();
    }
}

static const ui_page_t _page = { "Keyboard", _enter, _run, _touch, NULL, NULL };

void DisplayUi_keyboard_form(const char *title, const DisplayUi_text_field_t *fields, uint8_t count,
                             DisplayUi_form_done_t done, const ui_page_t *back) {

    snprintf(_title, sizeof(_title), "%s", title ? title : "");

    _count = (count < 1) ? 1 : (count > DISPLAYUI_FORM_FIELDS) ? DISPLAYUI_FORM_FIELDS : count;

    for (uint8_t i = 0; i < _count; i++) {

        const DisplayUi_text_field_t *in = &fields[i];
        field_t *f = &_fields[i];

        snprintf(f->label, sizeof(f->label), "%s", in->label ? in->label : "");
        snprintf(f->hint, sizeof(f->hint), "%s", in->hint ? in->hint : "");
        f->max_len = (in->max_len > DISPLAYUI_TEXT_MAX) ? DISPLAYUI_TEXT_MAX : in->max_len;
        f->min_len = in->min_len;
        f->password = in->password;
        f->show = false;

        // The starting text: its printable characters, as many as fit.
        f->len = 0;
        for (const char *p = in->text; p && *p && f->len < f->max_len; p++) {
            if ((uint8_t)*p >= 32 && (uint8_t)*p <= 126) {
                f->text[f->len++] = *p;
            }
        }
        f->text[f->len] = '\0';
    }

    _sel = 0;
    _shift = false;
    _symbols = false;
    _refused = false;
    _done = done;
    _back = back;

    DisplayUi_open(&_page);
}

// DisplayUi_keyboard()'s one field, handed back alone.
static void _one_done(const char *const texts[]) {

    if (_done_one) {
        _done_one(texts[0]);
    }
}

void DisplayUi_keyboard(const char *title, const char *hint, const char *text, uint8_t min_len, uint8_t max_len,
                        bool password, DisplayUi_text_done_t done, const ui_page_t *back) {

    DisplayUi_text_field_t field = { "", hint, text, min_len, max_len, password };

    _done_one = done;
    DisplayUi_keyboard_form(title, &field, 1, _one_done, back);
}

#endif /* STATUS_DISPLAY_ENABLED */
