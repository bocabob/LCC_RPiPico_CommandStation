/*
 * page_program.cpp -- the Program page (Phase 13): CV programming from the screen.
 *
 * A button in the header toggles between two views (the user, 2026-09-26):
 *   - Programming track: like the CVs tab of JMRI's programmer. A table of the common CVs (and
 *     one row for any other CV) with each CV's value and state (Unknown / Read / Edited /
 *     Stored / Failed), Read and Write on every row, and Read all / Write changes. Direct mode.
 *   - POM: a single CV on a locomotive on the main track (ops mode, read back over RailCom).
 *     The locomotive starts as the throttle page's.
 * Tapping a value (or the CV number, or the locomotive) opens an editor: a keypad, plus the
 * eight bits of a value as toggles (for bitfield CVs like CV 29), plus short/long for an
 * address.
 *
 * The operations go through callbacks_dcc_cv.* (CallbacksDccCv_screen_*): the engine JMRI's
 * programmers use, with its one-operation-at-a-time rule. While JMRI is programming the page
 * says so and waits.
 *
 * The programming track freezes the screen: the display does not draw while an ACK is being
 * measured (callbacks_cv_activity.h), and run() and touch() are not called then. So the
 * page draws "Reading CV n..." first and starts the operation after it, and shows the result
 * when the display resumes. Read all and Write changes go one CV at a time the same way; Stop
 * ends them after the CV in progress. The shell still reads the touch panel meanwhile and hands a
 * tap to touch() when the display resumes (2026-12-18), so Stop answers a tap at any time; until
 * then it was read once per CV and most taps were lost. POM does not freeze the screen.
 *
 * Redraws: dirty flags per region (table rows, header, side panel, POM view); only what
 * changed is drawn.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "display_ui.h"

#if defined(STATUS_DISPLAY_ENABLED)

#include "Arduino.h"

#include "../application_callbacks/callbacks_dcc_cv.h"
#include "../application_callbacks/callbacks_cv_activity.h"
#include "../application_callbacks/callbacks_throttle.h"

// ---- Layout --------------------------------------------------------------------------------

#define HDR_H              68
#define MODE_X             170       // the Prog track | POM toggle: two halves
#define MODE_W             200
#define MODE_Y             9
#define MODE_H             50
#define ACTIVITY_X         590

// Programming track table
#define TBL_HDR_Y          78
#define TBL_Y0             106
#define ROW_H              32
#define COL_CV_X           20
#define COL_NAME_X         90
#define COL_VALUE_X        320
#define COL_VALUE_W        80
#define COL_STATE_X        415
#define COL_READ_X         530
#define COL_WRITE_X        610
#define ROW_BTN_W          72
#define ROW_BOX_H          28

// Side panel
#define PANEL_X            730
#define PANEL_W            270
#define PANEL_BTN_H        60
#define READ_ALL_Y         100
#define WRITE_CHG_Y        180
#define RESULT_Y           290

// POM view
#define POM_ROW_Y          110
#define POM_BOX_H          56
#define POM_LOCO_X         100
#define POM_LOCO_W         220
#define POM_CV_X           420
#define POM_CV_W           140
#define POM_VALUE_X        690
#define POM_VALUE_W        140
#define POM_BTN_Y          230
#define POM_BTN_W          250
#define POM_BTN_H          70
#define POM_READ_X         100
#define POM_WRITE_X        420
#define POM_RESULT_Y       350

// Editor (the whole content area)
#define KP_X0              20
#define KP_Y0              140
#define KP_W               95
#define KP_H               75
#define KP_GAP             10
#define KP_DISPLAY_Y       60
#define ED_SIDE_X          350
#define BIT_W              74
#define BIT_H              60
#define BIT_GAP            9
#define BIT_Y              170
#define ED_ACTION_Y        395
#define ED_ACTION_W        150
#define ED_ACTION_H        75
#define ED_OK_X            350
#define ED_CANCEL_X        520

// Contact chatter can report a second touch-down within one tap (StatusDisplay.cpp).
#define BUTTON_DEBOUNCE_MS 250

// ---- The CV table --------------------------------------------------------------------------

typedef enum { ST_UNKNOWN, ST_READ, ST_EDITED, ST_STORED, ST_FAILED } cv_state_enum;

typedef struct {

    uint16_t cv;                  // 0: the "other CV" row before a CV number is set
    const char *name;
    bool read_only;

} cv_row_def_t;

static const cv_row_def_t _defs[] = {

    {  1, "Primary address",   false },
    {  2, "Vstart",            false },
    {  3, "Acceleration",      false },
    {  4, "Deceleration",      false },
    {  5, "Vhigh",             false },
    {  6, "Vmid",              false },
    {  7, "Version",           true  },
    {  8, "Manufacturer",      true  },   // read only (the user, 2026-11-05): a write can reset a decoder, or leave
                                          // it silent until its power is cycled. On purpose: the (other CV) row
    { 17, "Long address high", false },
    { 18, "Long address low",  false },
    { 19, "Consist address",   false },
    { 29, "Configuration",     false },
    {  0, "(other CV)",        false },

};

#define ROW_COUNT   (sizeof(_defs) / sizeof(_defs[0]))
#define OTHER_ROW   (ROW_COUNT - 1)

typedef struct {

    uint16_t cv;
    int16_t value;                // -1: not known
    cv_state_enum state;

} cv_row_t;

static cv_row_t _rows[ROW_COUNT];

// ---- Page state ----------------------------------------------------------------------------

typedef enum { MODE_PROG, MODE_POM } mode_enum;
typedef enum { VIEW_MAIN, VIEW_EDIT } view_enum;
typedef enum { BATCH_NONE, BATCH_READ_ALL, BATCH_WRITE_CHANGES } batch_enum;
typedef enum { EDIT_ROW_VALUE, EDIT_OTHER_CV, EDIT_POM_ADDRESS, EDIT_POM_CV, EDIT_POM_VALUE } edit_enum;

static bool       _initialized = false;
static mode_enum  _mode = MODE_PROG;
static view_enum  _view = VIEW_MAIN;
static char       _edit_title[40];
static uint32_t   _last_button_ms = 0;

// The operation the page asked for: waiting to start (the display must draw "Reading..."
// first), running, or none.
static bool       _op_pending = false;
static bool       _op_running = false;
static bool       _op_pom = false;
static bool       _op_write = false;
static int8_t     _op_row = -1;             // the table row, -1 for POM
static uint16_t   _op_cv = 0;
static uint8_t    _op_value = 0;

static batch_enum _batch = BATCH_NONE;
static uint8_t    _batch_next = 0;          // the next table row the batch looks at

// POM
static uint16_t   _pom_address = 0;
static bool       _pom_long = false;
static uint16_t   _pom_cv = 1;
static int16_t    _pom_value = -1;

// Text lines
static char       _activity[48] = "";       // header: what is running, or "Busy: JMRI is programming"
static uint32_t   _activity_color = TFT_YELLOW;
static char       _result[2][48] = { "", "" };   // side panel / POM view: the last result
static uint32_t   _result_color = TFT_WHITE;

// Editor
static edit_enum  _edit = EDIT_ROW_VALUE;
static uint8_t    _edit_row = 0;
static char       _edit_digits[6] = "";
static bool       _edit_long = false;
static bool       _edit_invalid = false;

// Dirty flags
static bool       _dirty_all = true;
static uint32_t   _dirty_rows = 0;
static bool       _dirty_header = true;
static bool       _dirty_panel = true;
static bool       _dirty_pom = true;
static bool       _last_jmri_busy = false;

// ---- Helpers -------------------------------------------------------------------------------

static void _button(int x, int y, int w, int h, const char *label, uint32_t bg, uint32_t fg, uint32_t border, uint8_t font) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(x, y, w, h);

    tft.fillRect(x, y, w, h, bg);
    tft.drawRect(x, y, w, h, border);
    tft.setTextDatum(MC_DATUM);
    DisplayUi_button_text_color(fg, bg, font);
    tft.drawString(label, x + w / 2, y + h / 2, font);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static bool _in(int x, int y, int bx, int by, int bw, int bh) {

    return x >= bx && x < bx + bw && y >= by && y < by + bh;
}

static const char *_reason_text(cv_result_reason_t reason) {

    switch (reason) {

        case CV_RESULT_NO_LOCO:        return "no locomotive";
        case CV_RESULT_NO_ACK:         return "no ACK";
        case CV_RESULT_VERIFY_FAILED:  return "did not verify";
        case CV_RESULT_NO_RAILCOM:     return "no RailCom reply";
        case CV_RESULT_POWER_OFF:      return "track power off";
        case CV_RESULT_SHORT:          return "short circuit";
        case CV_RESULT_BUSY:           return "busy";
        default:                       return "error";

    }
}

static void _set_activity(const char *text, uint32_t color) {

    if (strcmp(_activity, text) != 0 || _activity_color != color) {
        snprintf(_activity, sizeof(_activity), "%s", text);
        _activity_color = color;
        _dirty_header = true;
    }
}

static void _set_result(const char *line1, const char *line2, uint32_t color) {

    snprintf(_result[0], sizeof(_result[0]), "%s", line1);
    snprintf(_result[1], sizeof(_result[1]), "%s", line2 ? line2 : "");
    _result_color = color;
    _dirty_panel = true;
    _dirty_pom = true;
}

static void _init_rows(void) {

    for (uint8_t i = 0; i < ROW_COUNT; i++) {
        _rows[i].cv = _defs[i].cv;
        _rows[i].value = -1;
        _rows[i].state = ST_UNKNOWN;
    }
}

// ---- Drawing: header -----------------------------------------------------------------------

static void _draw_header(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(0, 0, UI_CONTENT_W, HDR_H + 1);

    tft.fillRect(0, 0, UI_CONTENT_W, HDR_H, TFT_BLACK);
    tft.drawFastHLine(0, HDR_H, UI_CONTENT_W, TFT_DARKGREY);

    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString("Program", 20, 20, 4);

    bool prog = (_mode == MODE_PROG);
    _button(MODE_X, MODE_Y, MODE_W, MODE_H, "Prog track", prog ? TFT_NAVY : TFT_BLACK, TFT_WHITE, TFT_WHITE, 4);
    _button(MODE_X + MODE_W, MODE_Y, MODE_W, MODE_H, "POM", prog ? TFT_BLACK : TFT_NAVY, TFT_WHITE, TFT_WHITE, 4);

    tft.setTextColor(_activity_color, TFT_BLACK);
    tft.drawString(_activity, ACTIVITY_X, 20, 4);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

// ---- Drawing: programming track table -------------------------------------------------------

static const char *_state_text(cv_state_enum state, uint32_t *color) {

    switch (state) {
        case ST_READ:    *color = TFT_GREEN;     return "Read";
        case ST_EDITED:  *color = TFT_ORANGE;    return "Edited";
        case ST_STORED:  *color = TFT_CYAN;      return "Stored";
        case ST_FAILED:  *color = TFT_RED;       return "Failed";
        default:         *color = TFT_DARKGREY;  return "Unknown";
    }
}

static void _draw_table_header(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    tft.drawString("CV", COL_CV_X, TBL_HDR_Y, 2);
    tft.drawString("Name", COL_NAME_X, TBL_HDR_Y, 2);
    tft.drawString("Value", COL_VALUE_X, TBL_HDR_Y, 2);
    tft.drawString("State", COL_STATE_X, TBL_HDR_Y, 2);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static bool _row_can_run(uint8_t i) {

    return _rows[i].cv != 0 && !_op_running && !_op_pending && _batch == BATCH_NONE;
}

static void _draw_row(uint8_t i) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    int y = TBL_Y0 + i * ROW_H;
    DisplayUi_Steady steady(0, y, PANEL_X - 10, ROW_H);
    tft.fillRect(0, y, PANEL_X - 10, ROW_H, TFT_BLACK);

    char buf[12];

    // CV number: a box to tap on the "other CV" row
    if (i == OTHER_ROW) {
        if (_rows[i].cv) {
            snprintf(buf, sizeof(buf), "%u", (unsigned)_rows[i].cv);
        } else {
            snprintf(buf, sizeof(buf), "CV?");
        }
        _button(COL_CV_X - 6, y + 2, 64, ROW_BOX_H, buf, TFT_BLACK, TFT_WHITE, TFT_WHITE, 2);
    } else {
        snprintf(buf, sizeof(buf), "%u", (unsigned)_rows[i].cv);
        tft.drawString(buf, COL_CV_X, y + 3, 4);
    }

    tft.drawString(_defs[i].name, COL_NAME_X, y + 8, 2);

    // Value: a box to tap
    if (_rows[i].value >= 0) {
        snprintf(buf, sizeof(buf), "%d", _rows[i].value);
    } else {
        snprintf(buf, sizeof(buf), "-");
    }
    bool running_here = (_op_running || _op_pending) && _op_row == (int8_t)i;
    _button(COL_VALUE_X, y + 2, COL_VALUE_W, ROW_BOX_H, buf, running_here ? TFT_NAVY : TFT_BLACK, TFT_WHITE, TFT_WHITE, 4);

    uint32_t color;
    const char *st = _state_text(_rows[i].state, &color);
    tft.setTextColor(color, TFT_BLACK);
    tft.drawString(st, COL_STATE_X, y + 8, 2);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);

    bool can = _row_can_run(i);
    uint32_t rfg = can ? TFT_WHITE : TFT_DARKGREY;
    _button(COL_READ_X, y + 2, ROW_BTN_W, ROW_BOX_H, "Read", TFT_BLACK, rfg, rfg, 2);

    bool can_write = can && !_defs[i].read_only && _rows[i].value >= 0;
    uint32_t wfg = can_write ? TFT_WHITE : TFT_DARKGREY;
    _button(COL_WRITE_X, y + 2, ROW_BTN_W, ROW_BOX_H, "Write", TFT_BLACK, wfg, wfg, 2);
}

static void _draw_panel(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(PANEL_X - 5, HDR_H + 1, UI_CONTENT_W - PANEL_X + 5, UI_CONTENT_H - HDR_H - 1);

    tft.fillRect(PANEL_X - 5, HDR_H + 1, UI_CONTENT_W - PANEL_X + 5, UI_CONTENT_H - HDR_H - 1, TFT_BLACK);

    bool running = (_batch != BATCH_NONE);

    if (running) {
        _button(PANEL_X, READ_ALL_Y, PANEL_W, PANEL_BTN_H, "Stop", TFT_RED, TFT_WHITE, TFT_WHITE, 4);
    } else {
        bool idle = !_op_running && !_op_pending;
        uint32_t fg = idle ? TFT_WHITE : TFT_DARKGREY;
        _button(PANEL_X, READ_ALL_Y, PANEL_W, PANEL_BTN_H, "Read all", TFT_BLACK, fg, fg, 4);
        _button(PANEL_X, WRITE_CHG_Y, PANEL_W, PANEL_BTN_H, "Write changes", TFT_BLACK, fg, fg, 4);
    }

    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    tft.drawString("Last result:", PANEL_X, RESULT_Y, 2);
    tft.setTextColor(_result_color, TFT_BLACK);
    tft.drawString(_result[0], PANEL_X, RESULT_Y + 25, 2);
    tft.drawString(_result[1], PANEL_X, RESULT_Y + 45, 2);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

// ---- Drawing: POM view ---------------------------------------------------------------------

static void _draw_pom(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(0, HDR_H + 1, UI_CONTENT_W, UI_CONTENT_H - HDR_H - 1);

    tft.fillRect(0, HDR_H + 1, UI_CONTENT_W, UI_CONTENT_H - HDR_H - 1, TFT_BLACK);

    char buf[24];

    tft.drawString("Loco", 20, POM_ROW_Y + 16, 4);
    if (_pom_address) {
        snprintf(buf, sizeof(buf), "%u %s", (unsigned)_pom_address, _pom_long ? "long" : "short");
    } else {
        snprintf(buf, sizeof(buf), "-");
    }
    _button(POM_LOCO_X, POM_ROW_Y, POM_LOCO_W, POM_BOX_H, buf, TFT_BLACK, TFT_WHITE, TFT_WHITE, 4);

    tft.drawString("CV", POM_CV_X - 50, POM_ROW_Y + 16, 4);
    snprintf(buf, sizeof(buf), "%u", (unsigned)_pom_cv);
    _button(POM_CV_X, POM_ROW_Y, POM_CV_W, POM_BOX_H, buf, TFT_BLACK, TFT_WHITE, TFT_WHITE, 4);

    tft.drawString("Value", POM_VALUE_X - 90, POM_ROW_Y + 16, 4);
    if (_pom_value >= 0) {
        snprintf(buf, sizeof(buf), "%d", _pom_value);
    } else {
        snprintf(buf, sizeof(buf), "-");
    }
    _button(POM_VALUE_X, POM_ROW_Y, POM_VALUE_W, POM_BOX_H, buf, TFT_BLACK, TFT_WHITE, TFT_WHITE, 4);

    bool idle = !_op_running && !_op_pending && _pom_address != 0;
    uint32_t fg = idle ? TFT_WHITE : TFT_DARKGREY;
    _button(POM_READ_X, POM_BTN_Y, POM_BTN_W, POM_BTN_H, "Read", TFT_BLACK, fg, fg, 4);
    uint32_t wfg = (idle && _pom_value >= 0) ? TFT_WHITE : TFT_DARKGREY;
    _button(POM_WRITE_X, POM_BTN_Y, POM_BTN_W, POM_BTN_H, "Write", TFT_BLACK, wfg, wfg, 4);

    tft.setTextColor(_result_color, TFT_BLACK);
    tft.drawString(_result[0], 20, POM_RESULT_Y, 4);
    tft.drawString(_result[1], 20, POM_RESULT_Y + 40, 4);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

// ---- Editor --------------------------------------------------------------------------------

static const char *const _keys[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "Clear", "0", "Del" };

static void _key_pos(uint8_t k, int *x, int *y) {

    *x = KP_X0 + (k % 3) * (KP_W + KP_GAP);
    *y = KP_Y0 + (k / 3) * (KP_H + KP_GAP);
}

static bool _edit_is_value(void) {

    return _edit == EDIT_ROW_VALUE || _edit == EDIT_POM_VALUE;
}

static uint16_t _edit_max(void) {

    switch (_edit) {
        case EDIT_OTHER_CV:
        case EDIT_POM_CV:       return 1024;
        case EDIT_POM_ADDRESS:  return 10239;
        default:                return 255;
    }
}

static long _edit_number(void) {

    return _edit_digits[0] ? atol(_edit_digits) : -1;
}

static void _draw_edit_entry(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(KP_X0, KP_DISPLAY_Y, UI_CONTENT_W - KP_X0, BIT_Y - 30 + 140 - KP_DISPLAY_Y);

    tft.fillRect(KP_X0, KP_DISPLAY_Y, 300, 60, TFT_BLACK);
    tft.drawRect(KP_X0, KP_DISPLAY_Y, 300, 60, TFT_WHITE);

    char buf[24];
    if (_edit_invalid) {
        snprintf(buf, sizeof(buf), "1 - %u", (unsigned)_edit_max());
        tft.setTextColor(TFT_RED, TFT_BLACK);
    } else {
        snprintf(buf, sizeof(buf), "%s", _edit_digits[0] ? _edit_digits : "-");
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
    }
    tft.drawString(buf, KP_X0 + 15, KP_DISPLAY_Y + 17, 4);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);

    if (_edit_is_value()) {

        long v = _edit_number();

        tft.fillRect(ED_SIDE_X, BIT_Y - 30, UI_CONTENT_W - ED_SIDE_X, 140, TFT_BLACK);
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.drawString("Bits  7 ... 0", ED_SIDE_X, BIT_Y - 26, 2);

        for (uint8_t b = 0; b < 8; b++) {

            uint8_t bit = 7 - b;
            bool on = v >= 0 && ((v >> bit) & 1);
            char label[4];
            snprintf(label, sizeof(label), "%u", (unsigned)bit);
            _button(ED_SIDE_X + b * (BIT_W + BIT_GAP), BIT_Y, BIT_W, BIT_H, label, on ? TFT_DARKCYAN : TFT_BLACK, TFT_WHITE, on ? TFT_WHITE : TFT_DARKGREY, 4);
        }

        if (v >= 0 && v <= 255) {
            snprintf(buf, sizeof(buf), "hex 0x%02X", (unsigned)v);
        } else {
            buf[0] = '\0';
        }
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.drawString(buf, ED_SIDE_X, BIT_Y + BIT_H + 20, 4);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);

    } else if (_edit == EDIT_POM_ADDRESS) {

        bool is_long = _edit_long || _edit_number() > 127;
        _button(ED_SIDE_X, KP_DISPLAY_Y, ED_ACTION_W, 60, is_long ? "Long" : "Short", is_long ? TFT_NAVY : TFT_BLACK, TFT_WHITE, TFT_WHITE, 4);
    }
}

// The editor, from scratch: when it opens, and for a repaint (Phase 20a).
static void _draw_editor(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    DisplayUi_Steady steady(0, 0, UI_CONTENT_W, UI_CONTENT_H);
    tft.fillRect(0, 0, UI_CONTENT_W, UI_CONTENT_H, TFT_BLACK);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString(_edit_title, 20, 16, 4);

    for (uint8_t k = 0; k < 12; k++) {
        int x, y;
        _key_pos(k, &x, &y);
        _button(x, y, KP_W, KP_H, _keys[k], TFT_BLACK, TFT_WHITE, TFT_WHITE, 4);
    }

    _button(ED_OK_X, ED_ACTION_Y, ED_ACTION_W, ED_ACTION_H, "OK", TFT_DARKGREEN, TFT_WHITE, TFT_WHITE, 4);
    _button(ED_CANCEL_X, ED_ACTION_Y, ED_ACTION_W, ED_ACTION_H, "Cancel", TFT_BLACK, TFT_WHITE, TFT_WHITE, 4);

    _draw_edit_entry();
}

static void _open_editor(edit_enum what, uint8_t row) {

    _edit = what;
    _edit_row = row;
    _edit_invalid = false;
    _edit_long = false;
    _edit_digits[0] = '\0';

    long current = -1;

    switch (what) {
        case EDIT_ROW_VALUE:
            current = _rows[row].value;
            snprintf(_edit_title, sizeof(_edit_title), "CV %u  %s", (unsigned)_rows[row].cv, _defs[row].name);
            break;
        case EDIT_OTHER_CV:
            current = _rows[row].cv ? _rows[row].cv : -1;
            snprintf(_edit_title, sizeof(_edit_title), "Which CV (1 - 1024)");
            break;
        case EDIT_POM_ADDRESS:
            current = _pom_address ? _pom_address : -1;
            _edit_long = _pom_long;
            snprintf(_edit_title, sizeof(_edit_title), "Locomotive address");
            break;
        case EDIT_POM_CV:
            current = _pom_cv;
            snprintf(_edit_title, sizeof(_edit_title), "Which CV (1 - 1024)");
            break;
        case EDIT_POM_VALUE:
            current = _pom_value;
            snprintf(_edit_title, sizeof(_edit_title), "CV %u value", (unsigned)_pom_cv);
            break;
    }

    if (current >= 0) {
        snprintf(_edit_digits, sizeof(_edit_digits), "%ld", current);
    }

    _view = VIEW_EDIT;

    _draw_editor();
}

static void _close_editor(void) {

    _view = VIEW_MAIN;
    _dirty_all = true;        // run() redraws the whole main view in one step
}

static void _apply_editor(void) {

    long v = _edit_number();
    long min = _edit_is_value() ? 0 : 1;

    if (v < min || v > _edit_max()) {
        _edit_invalid = true;
        _draw_edit_entry();
        return;
    }

    switch (_edit) {

        case EDIT_ROW_VALUE:
            if (_rows[_edit_row].value != v || _rows[_edit_row].state == ST_UNKNOWN || _rows[_edit_row].state == ST_FAILED) {
                _rows[_edit_row].value = (int16_t)v;
                _rows[_edit_row].state = ST_EDITED;
            }
            break;

        case EDIT_OTHER_CV:
            if (_rows[_edit_row].cv != v) {
                _rows[_edit_row].cv = (uint16_t)v;
                _rows[_edit_row].value = -1;
                _rows[_edit_row].state = ST_UNKNOWN;
            }
            break;

        case EDIT_POM_ADDRESS:
            _pom_address = (uint16_t)v;
            _pom_long = _edit_long || v > 127;
            break;

        case EDIT_POM_CV:
            if (_pom_cv != v) {
                _pom_cv = (uint16_t)v;
                _pom_value = -1;
            }
            break;

        case EDIT_POM_VALUE:
            _pom_value = (int16_t)v;
            break;
    }

    _close_editor();
}

static void _touch_editor(int x, int y) {

    for (uint8_t k = 0; k < 12; k++) {

        int kx, ky;
        _key_pos(k, &kx, &ky);

        if (!_in(x, y, kx, ky, KP_W, KP_H)) {
            continue;
        }

        size_t len = strlen(_edit_digits);
        _edit_invalid = false;

        if (k == 9) {                       // Clear
            _edit_digits[0] = '\0';
        } else if (k == 11) {               // Del
            if (len > 0) {
                _edit_digits[len - 1] = '\0';
            }
        } else if (len < 5) {               // a digit ("0" alone is a valid value)
            if (len == 1 && _edit_digits[0] == '0') {
                len = 0;                    // no leading zero
            }
            _edit_digits[len] = _keys[k][0];
            _edit_digits[len + 1] = '\0';
        }

        _draw_edit_entry();
        return;
    }

    if (_edit_is_value()) {

        for (uint8_t b = 0; b < 8; b++) {

            if (_in(x, y, ED_SIDE_X + b * (BIT_W + BIT_GAP), BIT_Y, BIT_W, BIT_H)) {

                long v = _edit_number();
                if (v < 0 || v > 255) {
                    v = 0;
                }
                v ^= (1L << (7 - b));
                snprintf(_edit_digits, sizeof(_edit_digits), "%ld", v);
                _edit_invalid = false;
                _draw_edit_entry();
                return;
            }
        }

    } else if (_edit == EDIT_POM_ADDRESS && _in(x, y, ED_SIDE_X, KP_DISPLAY_Y, ED_ACTION_W, 60)) {

        _edit_long = !_edit_long;
        _draw_edit_entry();
        return;
    }

    if (_in(x, y, ED_OK_X, ED_ACTION_Y, ED_ACTION_W, ED_ACTION_H)) {
        _apply_editor();
        return;
    }

    if (_in(x, y, ED_CANCEL_X, ED_ACTION_Y, ED_ACTION_W, ED_ACTION_H)) {
        _close_editor();
    }
}

// ---- Operations ----------------------------------------------------------------------------

static void _request_row(uint8_t row, bool write) {

    _op_pending = true;
    _op_pom = false;
    _op_write = write;
    _op_row = (int8_t)row;
    _op_cv = _rows[row].cv;
    _op_value = write ? (uint8_t)_rows[row].value : 0;
    _dirty_rows |= (1UL << row);
    _dirty_panel = true;
}

static void _request_pom(bool write) {

    _op_pending = true;
    _op_pom = true;
    _op_write = write;
    _op_row = -1;
    _op_cv = _pom_cv;
    _op_value = write ? (uint8_t)_pom_value : 0;
    _dirty_pom = true;
}

// The batch's next row, or false when it is done.
static bool _batch_advance(void) {

    while (_batch_next < ROW_COUNT) {

        uint8_t i = _batch_next++;

        if (_rows[i].cv == 0) {
            continue;
        }
        if (_batch == BATCH_READ_ALL) {
            _request_row(i, false);
            return true;
        }
        if (_batch == BATCH_WRITE_CHANGES && _rows[i].state == ST_EDITED && !_defs[i].read_only) {
            _request_row(i, true);
            return true;
        }
    }

    _batch = BATCH_NONE;
    _dirty_panel = true;
    _dirty_all = true;   // the rows' Read/Write buttons come back
    return false;
}

static void _finish_op(cv_result_reason_t reason, uint8_t value) {

    char line1[48];
    char line2[48] = "";

    if (_op_pom) {
        snprintf(line1, sizeof(line1), "POM %u: %s CV %u", (unsigned)_pom_address, _op_write ? "write" : "read", (unsigned)_op_cv);
    } else {
        snprintf(line1, sizeof(line1), "%s CV %u", _op_write ? "Write" : "Read", (unsigned)_op_cv);
    }

    if (reason == CV_RESULT_OK) {

        snprintf(line2, sizeof(line2), _op_write ? "= %u  OK" : "= %u", (unsigned)(_op_write ? _op_value : value));

        if (_op_pom) {
            _pom_value = _op_write ? _op_value : value;
        } else if (_op_row >= 0) {
            _rows[_op_row].value = _op_write ? _op_value : value;
            _rows[_op_row].state = _op_write ? ST_STORED : ST_READ;
        }

        _set_result(line1, line2, TFT_GREEN);

    } else {

        snprintf(line2, sizeof(line2), "failed: %s", _reason_text(reason));

        if (!_op_pom && _op_row >= 0) {
            _rows[_op_row].state = ST_FAILED;
        }

        _set_result(line1, line2, TFT_RED);

        // No point going on through the table without a locomotive or with a short.
        if (reason == CV_RESULT_NO_LOCO || reason == CV_RESULT_SHORT || reason == CV_RESULT_POWER_OFF) {
            _batch = BATCH_NONE;
            _dirty_all = true;
        }
    }

    if (_op_row >= 0) {
        _dirty_rows |= (1UL << _op_row);
    }

    _op_running = false;
    _op_row = -1;
    _dirty_panel = true;
    _dirty_pom = true;
    _set_activity("", TFT_YELLOW);

    if (_batch != BATCH_NONE) {
        _batch_advance();
    } else {
        _dirty_all = true;   // the Read/Write buttons come back
    }
}

// Runs from run(), after the page has been drawn: starts a pending operation, or picks up the
// result of the one running.
static void _progress(void) {

    cv_result_reason_t reason;
    uint8_t value;

    if (_op_running && CallbacksDccCv_screen_result(&reason, &value)) {
        _finish_op(reason, value);
        return;
    }

    if (!_op_pending) {
        return;
    }

    if (CallbacksDccCv_busy()) {
        return;   // JMRI is programming: the header says so; try again next pass
    }

    // "Reading CV n..." is already on the screen (drawn in this pass, before this): a
    // programming track operation keeps the display off its buses until it is done.
    if (CallbacksDccCv_screen_start(_op_pom, _op_write, _op_cv, _op_value, _pom_address, _pom_long)) {
        _op_pending = false;
        _op_running = true;
    } else {
        _op_pending = false;
        _set_result("Could not start", "(CV out of range?)", TFT_RED);
        _batch = BATCH_NONE;
        _dirty_all = true;
    }
}

// ---- The page ------------------------------------------------------------------------------

static void _enter(void) {

    if (!_initialized) {
        _init_rows();
        _initialized = true;
    }

    // A loco selected on the throttle page is the POM default.
    if (_pom_address == 0) {
        uint16_t addr;
        bool is_long;
        if (CallbacksThrottle_selected(&addr, &is_long)) {
            _pom_address = addr;
            _pom_long = is_long;
        }
    }

    // A repaint for a browser (Phase 20a) leaves the editor open, drawn again as it was.
    if (DisplayUi_repainting() && _view == VIEW_EDIT) {
        _draw_editor();
        return;
    }

    _view = VIEW_MAIN;
    _dirty_all = true;
}

static void _run(void) {

    if (_view != VIEW_MAIN) {
        return;
    }

    // What the header says: our own operation (about to start or running), JMRI's, or nothing.
    bool jmri_busy = CallbacksDccCv_busy() && !CallbacksDccCv_screen_busy();

    if (_op_pending || _op_running) {
        char buf[48];
        snprintf(buf, sizeof(buf), "%s%s CV %u...", _op_pom ? "POM " : "", _op_write ? "Writing" : "Reading", (unsigned)_op_cv);
        _set_activity(jmri_busy ? "Busy: JMRI is programming" : buf, TFT_YELLOW);
    } else if (jmri_busy != _last_jmri_busy) {
        _set_activity(jmri_busy ? "Busy: JMRI is programming" : "", TFT_YELLOW);
    }
    _last_jmri_busy = jmri_busy;

    if (_dirty_all) {

        // The header and the body below it cover the whole content area
        DisplayUi_Steady whole(0, 0, UI_CONTENT_W, UI_CONTENT_H);

        _draw_header();

        if (_mode == MODE_PROG) {
            DisplayUi_tft().fillRect(0, HDR_H + 1, UI_CONTENT_W, UI_CONTENT_H - HDR_H - 1, TFT_BLACK);
            _draw_table_header();
            for (uint8_t i = 0; i < ROW_COUNT; i++) {
                _draw_row(i);
            }
            _draw_panel();
        } else {
            _draw_pom();
        }

        _dirty_all = _dirty_header = _dirty_panel = _dirty_pom = false;
        _dirty_rows = 0;

    } else {

        if (_dirty_header) {
            _draw_header();
            _dirty_header = false;
        }

        if (_mode == MODE_PROG) {

            for (uint8_t i = 0; i < ROW_COUNT; i++) {
                if (_dirty_rows & (1UL << i)) {
                    _draw_row(i);
                }
            }
            _dirty_rows = 0;

            if (_dirty_panel) {
                _draw_panel();
                _dirty_panel = false;
            }
            _dirty_pom = false;

        } else if (_dirty_pom) {

            _draw_pom();
            _dirty_pom = false;
            _dirty_panel = false;
            _dirty_rows = 0;
        }
    }

    _progress();
}

static void _touch_main(int x, int y) {

    // Mode toggle
    if (_in(x, y, MODE_X, MODE_Y, 2 * MODE_W, MODE_H)) {

        mode_enum m = (x < MODE_X + MODE_W) ? MODE_PROG : MODE_POM;

        if (m != _mode) {
            _mode = m;
            _dirty_all = true;
        }
        return;
    }

    bool idle = !_op_running && !_op_pending;

    if (_mode == MODE_PROG) {

        // Side panel
        if (_in(x, y, PANEL_X, READ_ALL_Y, PANEL_W, PANEL_BTN_H)) {

            if (_batch != BATCH_NONE) {
                _batch = BATCH_NONE;           // Stop: after the CV in progress
                _dirty_all = true;
            } else if (idle) {
                _batch = BATCH_READ_ALL;
                _batch_next = 0;
                _dirty_all = true;
                _batch_advance();
            }
            return;
        }

        if (_batch == BATCH_NONE && idle && _in(x, y, PANEL_X, WRITE_CHG_Y, PANEL_W, PANEL_BTN_H)) {
            _batch = BATCH_WRITE_CHANGES;
            _batch_next = 0;
            _dirty_all = true;
            _batch_advance();
            return;
        }

        // Table rows
        if (y < TBL_Y0 || y >= TBL_Y0 + (int)ROW_COUNT * ROW_H) {
            return;
        }

        uint8_t i = (uint8_t)((y - TBL_Y0) / ROW_H);

        if (i == OTHER_ROW && x < COL_NAME_X) {
            if (idle && _batch == BATCH_NONE) {
                _open_editor(EDIT_OTHER_CV, i);
            }
            return;
        }

        if (x >= COL_VALUE_X && x < COL_VALUE_X + COL_VALUE_W) {
            if (_rows[i].cv != 0 && !_defs[i].read_only && !((_op_running || _op_pending) && _op_row == (int8_t)i)) {
                _open_editor(EDIT_ROW_VALUE, i);
            }
            return;
        }

        if (!_row_can_run(i)) {
            return;
        }

        if (x >= COL_READ_X && x < COL_READ_X + ROW_BTN_W) {
            _request_row(i, false);
            _dirty_all = true;   // every row's buttons go grey while it runs
        } else if (x >= COL_WRITE_X && x < COL_WRITE_X + ROW_BTN_W && !_defs[i].read_only && _rows[i].value >= 0) {
            _request_row(i, true);
            _dirty_all = true;
        }
        return;
    }

    // POM view
    if (_in(x, y, POM_LOCO_X, POM_ROW_Y, POM_LOCO_W, POM_BOX_H)) {
        _open_editor(EDIT_POM_ADDRESS, 0);
        return;
    }
    if (_in(x, y, POM_CV_X, POM_ROW_Y, POM_CV_W, POM_BOX_H)) {
        _open_editor(EDIT_POM_CV, 0);
        return;
    }
    if (_in(x, y, POM_VALUE_X, POM_ROW_Y, POM_VALUE_W, POM_BOX_H)) {
        _open_editor(EDIT_POM_VALUE, 0);
        return;
    }

    if (!idle || _pom_address == 0) {
        return;
    }

    if (_in(x, y, POM_READ_X, POM_BTN_Y, POM_BTN_W, POM_BTN_H)) {
        _request_pom(false);
    } else if (_pom_value >= 0 && _in(x, y, POM_WRITE_X, POM_BTN_Y, POM_BTN_W, POM_BTN_H)) {
        _request_pom(true);
    }
}

static void _touch(int x, int y) {

    if (millis() - _last_button_ms < BUTTON_DEBOUNCE_MS) {
        return;
    }
    _last_button_ms = millis();

    if (_view == VIEW_EDIT) {
        _touch_editor(x, y);
    } else {
        _touch_main(x, y);
    }
}

const ui_page_t PageProgram = { "Program", _enter, _run, _touch, NULL, NULL };

#endif /* STATUS_DISPLAY_ENABLED */
