/*
 * page_throttle.cpp -- the Throttle page (Phase 12): drive a locomotive from the screen.
 *
 * Layout (the user's choice, 2026-09-26, like JMRI's throttle window), in the 1024 x 536
 * content area:
 *   - a header row: the selected locomotive, [Select], [Release], what the throttle is doing, and
 *     a power button in the top right corner (the user, 2026-09-26): the power symbol on a green
 *     (on) or red (off) circle. It is the layout's, as JMRI's throttle window's power button is:
 *     it shows and switches what the Status page's [Layout Power] does (the user, 2026-11-25), not
 *     [Track Power]'s district. Left of it a
 *     locomotive on a navy circle (2026-10-05) opens the Locomotives page (page_locos.cpp): every
 *     train node, release all, clear the remembered list;
 *   - a vertical speed slider on the left (0-126 steps) with the speed below it;
 *   - Forward, Reverse, Stop and Emergency stop next to it;
 *   - the function grid on the right: F0-F12 on the first page, F13-F28 on the second. Or,
 *     when there is a question to answer or nothing to drive, a message and its buttons there.
 * Function buttons are latching or momentary, per the CDI's "Throttle Screen" segment
 * (ConfigMemHelper_function_momentary(); F1 and F2 by default): a momentary one is on only while
 * held -- the shell's release() hook turns it off -- and shows a small "hold".
 * [Select] opens a second view on this page: a keypad for the address, short/long, and on the
 * right two tabs: Roster, JMRI's roster as read over WiFi (Phase 15b, jmri_roster.h), a paged
 * list of names; and Remembered, quick picks from the CDI's "Active Locomotives".
 *
 * JMRI's roster (Phase 15b): when the selected locomotive is in it (by address and long/short),
 * the header shows its roster name, each function button its roster label, and a function is
 * momentary exactly when JMRI's roster says so ("lockable" false) -- the CDI's Throttle Screen
 * setting then does not apply. A locomotive not in the roster works as before. The roster entry
 * is looked up afresh on every pass, never kept: a reload frees the entries.
 *
 * All the LCC work is in callbacks_throttle.*: this file only draws, and turns taps into
 * CallbacksThrottle_* calls. Everything shown (speed, direction, functions, who controls the
 * train) is read back from the train node, so a change JMRI makes shows here too.
 *
 * Redraws: every region caches what it last drew and redraws only when that changes, like the
 * Status page.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "display_ui.h"

#if defined(STATUS_DISPLAY_ENABLED)

#include "Arduino.h"

#include "../application_callbacks/callbacks_throttle.h"
#include "../application_callbacks/callbacks_power.h"
#include "../config/config_mem_helper.h"
#include "../jmri/jmri_roster.h"

// ---- Layout --------------------------------------------------------------------------------

#define HDR_H              68

#define SEL_BTN_X          330
#define REL_BTN_X          475
#define HDR_BTN_Y          9
#define HDR_BTN_W          130      // 150 until the locomotive button came (2026-10-05)
#define HDR_BTN_H          50
#define STATUS_X           620

#define LOCO_CX            908      // the Locomotives page's button: a locomotive left of the power button
#define LOCO_HIT_X0        872
#define LOCO_DEBOUNCE_MS   500      // its cross is in the same place: the tap that closed it must not reopen it

#define POWER_CX           984      // the layout power button: a circle in the top right corner
#define POWER_CY           34
#define POWER_R            28
#define POWER_HIT_X0       945      // where a touch counts as the power button
#define POWER_DEBOUNCE_MS  500      // as the Status page's power button: a second toggle would undo the first

#define SLIDER_X           50       // the track
#define SLIDER_W           60
#define SLIDER_TOP         100
#define SLIDER_H           360
#define SLIDER_HIT_X0      10       // where a touch counts as the slider
#define SLIDER_HIT_X1      150
#define READOUT_Y          480

#define CTRL_X             170
#define CTRL_W             150
#define FWD_Y              95
#define REV_Y              165
#define DIR_H              60
#define STOP_Y             265
#define STOP_H             60
#define ESTOP_Y            375
#define ESTOP_H            85

#define RIGHT_X            350      // the function grid, or a message and its buttons
#define FN_COLS            4
#define FN_ROWS            5
#define FN_W               150
#define FN_H               66
#define FN_GAP_X           12
#define FN_GAP_Y           10
#define FN_Y0              88
#define FN_NAV_CELL        (FN_COLS * FN_ROWS - 1)   // the last cell switches function pages

#define DLG_TEXT_Y         120
#define DLG_BTN_Y          260
#define DLG_BTN_W          200
#define DLG_BTN_H          70
#define DLG_BTN_GAP        20

// Keypad view
#define KP_X0              20
#define KP_Y0              140
#define KP_W               95
#define KP_H               75
#define KP_GAP             10
#define KP_DISPLAY_Y       60
#define KP_LONG_X          350
#define KP_OK_X            350
#define KP_CANCEL_X        520
#define KP_ACTION_Y        395
#define KP_ACTION_W        150
#define KP_ACTION_H        75
#define PICK_X0            700
#define PICK_W             145
#define PICK_H             60
#define PICK_GAP           15
#define PICK_Y0            115
#define TAB_Y              50       // [Roster] [Remembered]
#define TAB_H              50
#define ROSTER_ROWS        5        // one page of the roster list
#define ROSTER_ROW_W       (2 * PICK_W + PICK_GAP)
#define ROSTER_ROW_H       52
#define ROSTER_ROW_GAP     6
#define ROSTER_NAV_Y       410      // [< Prev] [Next >]
#define ROSTER_NAV_H       55

// Contact chatter can report a second touch-down within one tap (StatusDisplay.cpp). A button
// takes at most one tap in this long -- short enough for typing an address.
#define BUTTON_DEBOUNCE_MS 250

// ---- View state ----------------------------------------------------------------------------

typedef enum { VIEW_MAIN, VIEW_SELECT } view_enum;

typedef enum {

    RIGHT_NONE = 0,       // forces the first draw
    RIGHT_IDLE,
    RIGHT_WAIT,
    RIGHT_CONFLICT,
    RIGHT_DISPLACED,
    RIGHT_FAILED,
    RIGHT_FUNCTIONS

} right_enum;

static view_enum _view = VIEW_MAIN;
static uint8_t   _fn_page = 0;               // 0: F0-F12, 1: F13-F28
static uint32_t  _last_button_ms = 0;
static bool      _slider_held = false;      // the finger that is down touched down on the slider
static int8_t    _held_fn = -1;             // the momentary function the finger that is down is holding on
static uint32_t  _last_power_toggle_ms = 0;

// The select view's right-hand panel
typedef enum { PICK_ROSTER, PICK_REMEMBERED } pick_tab_enum;
static pick_tab_enum _pick_tab = PICK_REMEMBERED;
static uint16_t  _roster_page = 0;
static uint32_t  _select_roster_gen = 0;     // the roster generation the select view last drew

static void _draw_pick_panel(void);
static void _draw_roster_list(void);

// Address entry
static char     _digits[6] = "";
static bool     _entry_long = false;         // the user's choice; an address over 127 is always long
static bool     _entry_invalid = false;

// What each region last drew (see the header comment)
static bool       _drawn = false;            // false: everything is redrawn on the next run()
static throttle_mode_enum _last_mode;
static uint16_t   _last_addr;
static bool       _last_long;
static bool       _last_have;
static int16_t    _last_step;
static bool       _last_estop;
static bool       _last_reverse;
static bool       _last_drive;
static right_enum _last_right;
static uint32_t   _last_fn_mask;
static uint32_t   _last_momentary_mask;
static uint8_t    _last_fn_page;
static node_id_t  _last_other;
static bool       _last_power;
static uint32_t   _last_roster_gen;

// ---- Drawing helpers -----------------------------------------------------------------------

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

static void _node_id_text(node_id_t id, char *buf, size_t len) {

    snprintf(buf, len, "%02X.%02X.%02X.%02X.%02X.%02X",
             (unsigned)((id >> 40) & 0xFF), (unsigned)((id >> 32) & 0xFF), (unsigned)((id >> 24) & 0xFF),
             (unsigned)((id >> 16) & 0xFF), (unsigned)((id >> 8) & 0xFF), (unsigned)(id & 0xFF));
}

static bool _drivable(throttle_mode_enum mode) {

    return mode == THROTTLE_CONTROLLING || mode == THROTTLE_SHARING;
}

// The selected locomotive's JMRI roster entry, or NULL. Looked up on every call, never kept.
static const jmri_roster_entry_t *_roster_entry(void) {

    uint16_t addr;
    bool is_long;

    if (!CallbacksThrottle_selected(&addr, &is_long)) {
        return NULL;
    }

    return JmriRoster_find(addr, is_long);
}

// Momentary per JMRI's roster for a roster locomotive, else per the CDI's Throttle Screen setting.
static bool _momentary(const jmri_roster_entry_t *entry, uint8_t fn) {

    if (entry) {
        return (entry->momentary >> fn) & 1;
    }

    return ConfigMemHelper_function_momentary(fn);
}

// Copies text into buf, cut so it fits max_w pixels in font.
static void _fit(const char *text, char *buf, size_t len, int max_w, uint8_t font) {

    strncpy(buf, text, len - 1);
    buf[len - 1] = '\0';

    size_t n = strlen(buf);

    while (n > 0 && DisplayUi_tft().textWidth(buf, font) > max_w) {
        buf[--n] = '\0';
    }
}

// ---- Main view: regions --------------------------------------------------------------------

static void _draw_header(bool have, uint16_t addr, bool is_long, throttle_mode_enum mode) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    tft.fillRect(0, 0, UI_CONTENT_W, HDR_H, TFT_BLACK);
    tft.drawFastHLine(0, HDR_H, UI_CONTENT_W, TFT_DARKGREY);

    char buf[40];
    const jmri_roster_entry_t *entry = have ? JmriRoster_find(addr, is_long) : NULL;

    tft.setTextColor(TFT_WHITE, TFT_BLACK);

    if (entry && entry->name[0]) {

        // The roster name, and the address under it (Phase 15b)
        _fit(entry->name, buf, sizeof(buf), SEL_BTN_X - 30, 4);
        tft.drawString(buf, 20, 8, 4);
        snprintf(buf, sizeof(buf), "%u (%s)", (unsigned)addr, is_long ? "long" : "short");
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.drawString(buf, 20, 42, 2);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);

    } else {

        if (have) {
            snprintf(buf, sizeof(buf), "Loco %u (%s)", (unsigned)addr, is_long ? "long" : "short");
        } else {
            snprintf(buf, sizeof(buf), "No locomotive");
        }

        tft.drawString(buf, 20, 20, 4);
    }

    _button(SEL_BTN_X, HDR_BTN_Y, HDR_BTN_W, HDR_BTN_H, "Select", TFT_NAVY, TFT_WHITE, TFT_WHITE, 4);

    bool can_release = have;
    _button(REL_BTN_X, HDR_BTN_Y, HDR_BTN_W, HDR_BTN_H, "Release", TFT_BLACK,
            can_release ? TFT_WHITE : TFT_DARKGREY, can_release ? TFT_WHITE : TFT_DARKGREY, 4);

    const char *text = "";
    uint32_t color = TFT_LIGHTGREY;

    switch (mode) {
        case THROTTLE_IDLE:        text = "";                          break;
        case THROTTLE_STARTING:
        case THROTTLE_ASSIGNING:   text = "Connecting...";             color = TFT_YELLOW; break;
        case THROTTLE_CONFLICT:    text = "Held by another";           color = TFT_YELLOW; break;
        case THROTTLE_CONTROLLING: text = "Controlling";               color = TFT_GREEN;  break;
        case THROTTLE_SHARING:     text = "Sharing";                   color = TFT_CYAN;   break;
        case THROTTLE_DISPLACED:   text = "Taken by another";          color = TFT_YELLOW; break;
        case THROTTLE_FAILED:      text = "Not available";             color = TFT_RED;    break;
    }

    tft.setTextColor(color, TFT_BLACK);
    tft.drawString(text, STATUS_X, 20, 4);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

// The track power button: the power symbol (a ring open at the top, and a bar through the gap)
// in white on a green (on) or red (off) circle. Arc angles run clockwise from the bottom (0).
static void _draw_power(bool on) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    uint32_t bg = on ? TFT_DARKGREEN : TFT_RED;
    DisplayUi_Steady steady(POWER_CX - POWER_R - 2, POWER_CY - POWER_R - 2, 2 * POWER_R + 4, 2 * POWER_R + 4);

    tft.fillRect(POWER_CX - POWER_R - 2, POWER_CY - POWER_R - 2, 2 * POWER_R + 4, 2 * POWER_R + 4, TFT_BLACK);
    tft.fillSmoothCircle(POWER_CX, POWER_CY, POWER_R, bg, TFT_BLACK);

    tft.drawSmoothArc(POWER_CX, POWER_CY + 2, 16, 12, 0, 140, TFT_WHITE, bg, true);
    tft.drawSmoothArc(POWER_CX, POWER_CY + 2, 16, 12, 220, 360, TFT_WHITE, bg, true);
    tft.drawWideLine(POWER_CX, POWER_CY - 17, POWER_CX, POWER_CY - 1, 4, TFT_WHITE, bg);
}

static void _draw_slider(bool drive, uint8_t step, bool estop) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    uint32_t frame = drive ? TFT_WHITE : TFT_DARKGREY;
    int fill_h = (int)((uint32_t)step * SLIDER_H / 126);
    DisplayUi_Steady steady(SLIDER_HIT_X0, SLIDER_TOP - 1, SLIDER_HIT_X1 - SLIDER_HIT_X0, READOUT_Y + 40 - (SLIDER_TOP - 1));

    tft.fillRect(SLIDER_X, SLIDER_TOP, SLIDER_W, SLIDER_H - fill_h, TFT_BLACK);
    tft.fillRect(SLIDER_X, SLIDER_TOP + SLIDER_H - fill_h, SLIDER_W, fill_h, drive ? TFT_DARKGREEN : TFT_DARKGREY);
    tft.drawRect(SLIDER_X - 1, SLIDER_TOP - 1, SLIDER_W + 2, SLIDER_H + 2, frame);

    tft.fillRect(SLIDER_HIT_X0, READOUT_Y, SLIDER_HIT_X1 - SLIDER_HIT_X0, 40, TFT_BLACK);
    tft.setTextDatum(TC_DATUM);

    if (estop) {
        tft.setTextColor(TFT_RED, TFT_BLACK);
        tft.drawString("E-STOP", SLIDER_X + SLIDER_W / 2, READOUT_Y, 4);
    } else {
        char buf[8];
        snprintf(buf, sizeof(buf), "%u", (unsigned)step);
        tft.setTextColor(drive ? TFT_WHITE : TFT_DARKGREY, TFT_BLACK);
        tft.drawString(buf, SLIDER_X + SLIDER_W / 2, READOUT_Y, 4);
    }

    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static void _draw_controls(bool drive, bool reverse) {

    uint32_t fg = drive ? TFT_WHITE : TFT_DARKGREY;
    uint32_t border = drive ? TFT_WHITE : TFT_DARKGREY;

    _button(CTRL_X, FWD_Y, CTRL_W, DIR_H, "Forward", (drive && !reverse) ? TFT_NAVY : TFT_BLACK, fg, border, 4);
    _button(CTRL_X, REV_Y, CTRL_W, DIR_H, "Reverse", (drive && reverse) ? TFT_NAVY : TFT_BLACK, fg, border, 4);
    _button(CTRL_X, STOP_Y, CTRL_W, STOP_H, "Stop", TFT_BLACK, fg, border, 4);
    _button(CTRL_X, ESTOP_Y, CTRL_W, ESTOP_H, "E-STOP", drive ? TFT_RED : TFT_BLACK, fg, border, 4);
}

static void _fn_cell(uint8_t cell, int *x, int *y) {

    *x = RIGHT_X + (cell % FN_COLS) * (FN_W + FN_GAP_X);
    *y = FN_Y0 + (cell / FN_COLS) * (FN_H + FN_GAP_Y);
}

// The function on `cell` of the page showing, or -1 for an empty cell (the navigation cell is
// handled separately).
static int _fn_at_cell(uint8_t cell) {

    int fn = (_fn_page == 0) ? cell : 13 + cell;
    int last = (_fn_page == 0) ? 12 : THROTTLE_FUNCTION_COUNT - 1;

    return (fn <= last) ? fn : -1;
}

static void _clear_right(void) {

    DisplayUi_tft().fillRect(RIGHT_X, HDR_H + 1, UI_CONTENT_W - RIGHT_X, UI_CONTENT_H - HDR_H - 1, TFT_BLACK);
}

static void _draw_functions(uint32_t mask) {

    _clear_right();

    const jmri_roster_entry_t *entry = _roster_entry();

    for (uint8_t cell = 0; cell < FN_COLS * FN_ROWS; cell++) {

        int x, y;
        _fn_cell(cell, &x, &y);

        if (cell == FN_NAV_CELL) {
            _button(x, y, FN_W, FN_H, _fn_page == 0 ? "F13-F28 >" : "< F0-F12", TFT_BLACK, TFT_LIGHTGREY, TFT_LIGHTGREY, 2);
            continue;
        }

        int fn = _fn_at_cell(cell);

        if (fn < 0) {
            continue;
        }

        char number[6];
        snprintf(number, sizeof(number), "F%d", fn);

        bool on = (mask >> fn) & 1;
        uint32_t bg = on ? TFT_DARKCYAN : TFT_BLACK;
        bool labelled = entry && ((entry->has_label >> fn) & 1);
        DisplayUi_Canvas &tft = DisplayUi_tft();

        if (labelled) {

            // JMRI's label in the middle (font 4 if it fits, else font 2), the number in a corner
            uint8_t font = (tft.textWidth(entry->label[fn], 4) <= FN_W - 12) ? 4 : 2;
            _button(x, y, FN_W, FN_H, entry->label[fn], bg, TFT_WHITE, on ? TFT_WHITE : TFT_DARKGREY, font);
            DisplayUi_button_text_color(on ? TFT_WHITE : TFT_LIGHTGREY, bg, 2);
            tft.drawString(number, x + 6, y + 4, 2);

        } else {

            _button(x, y, FN_W, FN_H, number, bg, TFT_WHITE, on ? TFT_WHITE : TFT_DARKGREY, 4);

        }

        if (_momentary(entry, (uint8_t)fn)) {
            DisplayUi_button_text_color(on ? TFT_WHITE : TFT_LIGHTGREY, bg, 2);
            tft.setTextDatum(TR_DATUM);
            tft.drawString("hold", x + FN_W - 6, y + 4, 2);
            tft.setTextDatum(TL_DATUM);
        }

        tft.setTextColor(TFT_WHITE, TFT_BLACK);
    }
}

static void _draw_message(const char *line1, const char *line2, uint32_t color) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    _clear_right();
    tft.setTextColor(color, TFT_BLACK);
    tft.drawString(line1, RIGHT_X + 10, DLG_TEXT_Y, 4);
    if (line2) {
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.drawString(line2, RIGHT_X + 10, DLG_TEXT_Y + 45, 4);
    }
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static void _draw_choice(const char *line1, node_id_t other, const char *b1, const char *b2, const char *b3) {

    char who[40];
    char id[24];
    _node_id_text(other, id, sizeof(id));
    snprintf(who, sizeof(who), "Controller: %s", id);

    _draw_message(line1, who, TFT_YELLOW);

    int x = RIGHT_X + 10;
    _button(x, DLG_BTN_Y, DLG_BTN_W, DLG_BTN_H, b1, TFT_NAVY, TFT_WHITE, TFT_WHITE, 4);
    x += DLG_BTN_W + DLG_BTN_GAP;
    _button(x, DLG_BTN_Y, DLG_BTN_W, DLG_BTN_H, b2, TFT_BLACK, TFT_WHITE, TFT_WHITE, 4);
    x += DLG_BTN_W + DLG_BTN_GAP;
    _button(x, DLG_BTN_Y, DLG_BTN_W, DLG_BTN_H, b3, TFT_BLACK, TFT_WHITE, TFT_WHITE, 4);
}

// Which of the three dialog buttons (0-2) a touch hit, or -1.
static int _choice_hit(int x, int y) {

    for (int i = 0; i < 3; i++) {

        if (_in(x, y, RIGHT_X + 10 + i * (DLG_BTN_W + DLG_BTN_GAP), DLG_BTN_Y, DLG_BTN_W, DLG_BTN_H)) {
            return i;
        }
    }

    return -1;
}

static right_enum _right_for(throttle_mode_enum mode) {

    switch (mode) {
        case THROTTLE_IDLE:        return RIGHT_IDLE;
        case THROTTLE_STARTING:
        case THROTTLE_ASSIGNING:   return RIGHT_WAIT;
        case THROTTLE_CONFLICT:    return RIGHT_CONFLICT;
        case THROTTLE_DISPLACED:   return RIGHT_DISPLACED;
        case THROTTLE_FAILED:      return RIGHT_FAILED;
        default:                   return RIGHT_FUNCTIONS;
    }
}

static void _draw_right(right_enum right, uint32_t mask, node_id_t other) {

    uint16_t addr;
    bool is_long;
    DisplayUi_Steady steady(RIGHT_X, HDR_H + 1, UI_CONTENT_W - RIGHT_X, UI_CONTENT_H - HDR_H - 1);

    switch (right) {

        case RIGHT_IDLE:
            _draw_message("Tap Select to choose a locomotive.", NULL, TFT_LIGHTGREY);
            break;

        case RIGHT_WAIT:
            _draw_message("Connecting to the locomotive...", NULL, TFT_YELLOW);
            break;

        case RIGHT_CONFLICT:
            _draw_choice("Another throttle controls it.", other, "Take control", "Share", "Cancel");
            break;

        case RIGHT_DISPLACED:
            _draw_choice("Another throttle took it.", other, "Take back", "Share", "Release");
            break;

        case RIGHT_FAILED:
            // No node: the station could not make one. A node: it did not take the assign.
            if (CallbacksThrottle_selected(&addr, &is_long)) {
                _draw_message("The locomotive did not accept", "this throttle. Try Select again.", TFT_RED);
            } else {
                _draw_message("Could not get this locomotive.", "Max Active Locomotives reached?", TFT_RED);
            }
            break;

        case RIGHT_FUNCTIONS:
        default:
            _draw_functions(mask);
            break;
    }
}

// ---- Select view ---------------------------------------------------------------------------

static const char *const _keys[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "Clear", "0", "Del" };

static void _key_pos(uint8_t k, int *x, int *y) {

    *x = KP_X0 + (k % 3) * (KP_W + KP_GAP);
    *y = KP_Y0 + (k / 3) * (KP_H + KP_GAP);
}

static uint16_t _entry_value(void) {

    return (uint16_t)atoi(_digits);
}

static bool _entry_is_long(void) {

    return _entry_long || _entry_value() > 127;
}

static void _draw_entry(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(KP_X0, KP_DISPLAY_Y, KP_LONG_X + KP_ACTION_W - KP_X0, 60);

    tft.fillRect(KP_X0, KP_DISPLAY_Y, 300, 60, TFT_BLACK);
    tft.drawRect(KP_X0, KP_DISPLAY_Y, 300, 60, TFT_WHITE);

    char buf[24];
    if (_entry_invalid) {
        snprintf(buf, sizeof(buf), "not valid");
        tft.setTextColor(TFT_RED, TFT_BLACK);
    } else {
        snprintf(buf, sizeof(buf), "%s", _digits[0] ? _digits : "-");
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
    }
    tft.drawString(buf, KP_X0 + 15, KP_DISPLAY_Y + 17, 4);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);

    bool is_long = _entry_is_long();
    _button(KP_LONG_X, KP_DISPLAY_Y, KP_ACTION_W, 60, is_long ? "Long" : "Short", is_long ? TFT_NAVY : TFT_BLACK, TFT_WHITE, TFT_WHITE, 4);
}

static void _draw_select_view(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(0, 0, UI_CONTENT_W, UI_CONTENT_H);

    tft.fillRect(0, 0, UI_CONTENT_W, UI_CONTENT_H, TFT_BLACK);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString("Select locomotive", 20, 16, 4);

    for (uint8_t k = 0; k < 12; k++) {
        int x, y;
        _key_pos(k, &x, &y);
        _button(x, y, KP_W, KP_H, _keys[k], TFT_BLACK, TFT_WHITE, TFT_WHITE, 4);
    }

    _button(KP_OK_X, KP_ACTION_Y, KP_ACTION_W, KP_ACTION_H, "OK", TFT_DARKGREEN, TFT_WHITE, TFT_WHITE, 4);
    _button(KP_CANCEL_X, KP_ACTION_Y, KP_ACTION_W, KP_ACTION_H, "Cancel", TFT_BLACK, TFT_WHITE, TFT_WHITE, 4);

    _draw_entry();
    _draw_pick_panel();
}

// The select view's right-hand panel: the tabs, then the roster list or the remembered picks.
static void _draw_pick_panel(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(PICK_X0, TAB_Y, UI_CONTENT_W - PICK_X0, UI_CONTENT_H - TAB_Y);

    tft.fillRect(PICK_X0, TAB_Y, UI_CONTENT_W - PICK_X0, UI_CONTENT_H - TAB_Y, TFT_BLACK);

    char tab[20];
    snprintf(tab, sizeof(tab), "Roster (%u)", (unsigned)JmriRoster_count());
    bool roster = (_pick_tab == PICK_ROSTER);
    _button(PICK_X0, TAB_Y, PICK_W, TAB_H, tab, roster ? TFT_NAVY : TFT_BLACK, TFT_WHITE, TFT_WHITE, 2);
    _button(PICK_X0 + PICK_W + PICK_GAP, TAB_Y, PICK_W, TAB_H, "Remembered", roster ? TFT_BLACK : TFT_NAVY, TFT_WHITE, TFT_WHITE, 2);

    _select_roster_gen = JmriRoster_generation();

    if (roster) {
        _draw_roster_list();
        return;
    }

    for (uint8_t i = 0; i < CSCFG_TRAIN_SLOTS; i++) {

        uint16_t addr;
        bool is_long;

        if (!ConfigMemHelper_get_train_slot(i, &addr, &is_long)) {
            continue;
        }

        char label[16];
        snprintf(label, sizeof(label), "%u%s", (unsigned)addr, is_long ? " L" : "");

        int x = PICK_X0 + (i % 2) * (PICK_W + PICK_GAP);
        int y = PICK_Y0 + (i / 2) * (PICK_H + PICK_GAP);
        _button(x, y, PICK_W, PICK_H, label, TFT_BLACK, TFT_WHITE, TFT_WHITE, 4);
    }
}

static uint16_t _roster_pages(void) {

    uint16_t n = JmriRoster_count();

    return (n == 0) ? 1 : (uint16_t)((n + ROSTER_ROWS - 1) / ROSTER_ROWS);
}

static int _roster_row_y(uint8_t row) {

    return PICK_Y0 + row * (ROSTER_ROW_H + ROSTER_ROW_GAP);
}

// One page of JMRI's roster: a row per locomotive, name on the left, address on the right.
static void _draw_roster_list(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    if (JmriRoster_count() == 0) {
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.drawString("No roster loaded.", PICK_X0, PICK_Y0 + 10, 4);
        tft.drawString("JMRI's roster is read over WiFi", PICK_X0, PICK_Y0 + 50, 2);
        tft.drawString("(Pico 2 W build); see the Status page.", PICK_X0, PICK_Y0 + 72, 2);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
        return;
    }

    if (_roster_page >= _roster_pages()) {
        _roster_page = _roster_pages() - 1;
    }

    for (uint8_t row = 0; row < ROSTER_ROWS; row++) {

        const jmri_roster_entry_t *e = JmriRoster_get((uint16_t)(_roster_page * ROSTER_ROWS + row));

        if (!e) {
            break;
        }

        int y = _roster_row_y(row);
        tft.fillRect(PICK_X0, y, ROSTER_ROW_W, ROSTER_ROW_H, TFT_BLACK);
        tft.drawRect(PICK_X0, y, ROSTER_ROW_W, ROSTER_ROW_H, TFT_WHITE);

        char addr[12];
        snprintf(addr, sizeof(addr), "%u%s", (unsigned)e->address, (e->is_long && e->address <= 127) ? " L" : "");
        int addr_w = tft.textWidth(addr, 2);

        char name[JMRI_ROSTER_NAME_LEN];
        _fit(e->name[0] ? e->name : "(no name)", name, sizeof(name), ROSTER_ROW_W - addr_w - 30, 4);

        tft.setTextColor(TFT_WHITE, TFT_BLACK);
        tft.drawString(name, PICK_X0 + 8, y + 13, 4);
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.setTextDatum(TR_DATUM);
        tft.drawString(addr, PICK_X0 + ROSTER_ROW_W - 8, y + 18, 2);
        tft.setTextDatum(TL_DATUM);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
    }

    if (_roster_pages() > 1) {

        bool prev = _roster_page > 0;
        bool next = _roster_page + 1 < _roster_pages();
        _button(PICK_X0, ROSTER_NAV_Y, PICK_W, ROSTER_NAV_H, "< Prev", TFT_BLACK,
                prev ? TFT_WHITE : TFT_DARKGREY, prev ? TFT_WHITE : TFT_DARKGREY, 4);
        _button(PICK_X0 + PICK_W + PICK_GAP, ROSTER_NAV_Y, PICK_W, ROSTER_NAV_H, "Next >", TFT_BLACK,
                next ? TFT_WHITE : TFT_DARKGREY, next ? TFT_WHITE : TFT_DARKGREY, 4);

        char page[16];
        snprintf(page, sizeof(page), "%u / %u", (unsigned)(_roster_page + 1), (unsigned)_roster_pages());
        tft.setTextDatum(TC_DATUM);
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.drawString(page, PICK_X0 + ROSTER_ROW_W / 2, ROSTER_NAV_Y + ROSTER_NAV_H + 8, 2);
        tft.setTextDatum(TL_DATUM);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
    }
}

static void _open_select(void) {

    _view = VIEW_SELECT;
    _digits[0] = '\0';
    _entry_long = false;
    _entry_invalid = false;
    _pick_tab = (JmriRoster_count() > 0) ? PICK_ROSTER : PICK_REMEMBERED;
    _roster_page = 0;
    _draw_select_view();
}

static void _close_select(void) {

    _view = VIEW_MAIN;
    _drawn = false;           // run() clears and redraws the main view in one step
}

static void _touch_select(int x, int y) {

    for (uint8_t k = 0; k < 12; k++) {

        int kx, ky;
        _key_pos(k, &kx, &ky);

        if (!_in(x, y, kx, ky, KP_W, KP_H)) {
            continue;
        }

        size_t len = strlen(_digits);
        _entry_invalid = false;

        if (k == 9) {                       // Clear
            _digits[0] = '\0';
        } else if (k == 11) {               // Del
            if (len > 0) {
                _digits[len - 1] = '\0';
            }
        } else if (len < 5 && !(len == 0 && k == 10)) {   // a digit; no leading zero
            _digits[len] = _keys[k][0];
            _digits[len + 1] = '\0';
        }

        _draw_entry();
        return;
    }

    if (_in(x, y, KP_LONG_X, KP_DISPLAY_Y, KP_ACTION_W, 60)) {
        _entry_long = !_entry_long;
        _draw_entry();
        return;
    }

    if (_in(x, y, KP_OK_X, KP_ACTION_Y, KP_ACTION_W, KP_ACTION_H)) {

        if (_digits[0] && CallbacksThrottle_select(_entry_value(), _entry_is_long())) {
            _fn_page = 0;
            _close_select();
        } else {
            _entry_invalid = true;
            _draw_entry();
        }
        return;
    }

    if (_in(x, y, KP_CANCEL_X, KP_ACTION_Y, KP_ACTION_W, KP_ACTION_H)) {
        _close_select();
        return;
    }

    // The tabs
    if (_in(x, y, PICK_X0, TAB_Y, PICK_W, TAB_H)) {
        _pick_tab = PICK_ROSTER;
        _draw_pick_panel();
        return;
    }

    if (_in(x, y, PICK_X0 + PICK_W + PICK_GAP, TAB_Y, PICK_W, TAB_H)) {
        _pick_tab = PICK_REMEMBERED;
        _draw_pick_panel();
        return;
    }

    if (_pick_tab == PICK_ROSTER) {

        if (_in(x, y, PICK_X0, ROSTER_NAV_Y, PICK_W, ROSTER_NAV_H) && _roster_page > 0) {
            _roster_page--;
            _draw_pick_panel();
            return;
        }

        if (_in(x, y, PICK_X0 + PICK_W + PICK_GAP, ROSTER_NAV_Y, PICK_W, ROSTER_NAV_H) && _roster_page + 1 < _roster_pages()) {
            _roster_page++;
            _draw_pick_panel();
            return;
        }

        for (uint8_t row = 0; row < ROSTER_ROWS; row++) {

            const jmri_roster_entry_t *e = JmriRoster_get((uint16_t)(_roster_page * ROSTER_ROWS + row));

            if (e && _in(x, y, PICK_X0, _roster_row_y(row), ROSTER_ROW_W, ROSTER_ROW_H)) {

                CallbacksThrottle_select(e->address, e->is_long);
                _fn_page = 0;
                _close_select();
                return;
            }
        }

        return;   // the remembered picks are not showing
    }

    for (uint8_t i = 0; i < CSCFG_TRAIN_SLOTS; i++) {

        int px = PICK_X0 + (i % 2) * (PICK_W + PICK_GAP);
        int py = PICK_Y0 + (i / 2) * (PICK_H + PICK_GAP);
        uint16_t addr;
        bool is_long;

        if (_in(x, y, px, py, PICK_W, PICK_H) && ConfigMemHelper_get_train_slot(i, &addr, &is_long)) {

            CallbacksThrottle_select(addr, is_long);
            _fn_page = 0;
            _close_select();
            return;
        }
    }
}

// ---- The page ------------------------------------------------------------------------------

static uint32_t _entered_ms = 0;

static void _enter(void) {

    // A repaint for a browser (Phase 20a) leaves the select view open, drawn again as it was.
    if (DisplayUi_repainting()) {
        _drawn = false;
        if (_view == VIEW_SELECT) {
            _draw_select_view();
        }
        return;
    }

    // The shell has cleared the content area. Coming back to the page shows the main view.
    _view = VIEW_MAIN;
    _drawn = false;
    _entered_ms = millis();
}

static void _run(void) {

    if (_view != VIEW_MAIN) {

        // A roster read finished (or started) while the list is showing: redraw it.
        if (_view == VIEW_SELECT && JmriRoster_generation() != _select_roster_gen) {
            _draw_pick_panel();
        }
        return;
    }

    throttle_mode_enum mode = CallbacksThrottle_mode();

    uint16_t addr = 0;
    bool is_long = false;
    bool have = CallbacksThrottle_selected(&addr, &is_long);

    uint8_t step = 0;
    bool reverse = false;
    bool estop = false;
    CallbacksThrottle_train_speed(&step, &reverse, &estop);

    bool drive = _drivable(mode);
    right_enum right = _right_for(mode);
    node_id_t other = CallbacksThrottle_train_controller();

    const jmri_roster_entry_t *entry = have ? JmriRoster_find(addr, is_long) : NULL;
    uint32_t roster_gen = JmriRoster_generation();

    uint32_t mask = 0;
    uint32_t momentary = 0;
    for (uint8_t fn = 0; fn < THROTTLE_FUNCTION_COUNT; fn++) {
        if (CallbacksThrottle_train_function(fn)) {
            mask |= (1UL << fn);
        }
        if (_momentary(entry, fn)) {
            momentary |= (1UL << fn);
        }
    }

    bool power = CallbacksPower_layout_is_on();   // the layout's, as [Layout Power] shows it
    bool header = !_drawn || mode != _last_mode || have != _last_have || addr != _last_addr || is_long != _last_long ||
                  roster_gen != _last_roster_gen;

    // The first draw after enter() or the select view: the whole view appears at once
    DisplayUi_Steady whole(0, 0, UI_CONTENT_W, UI_CONTENT_H, !_drawn);

    if (!_drawn) {
        DisplayUi_tft().fillRect(0, 0, UI_CONTENT_W, UI_CONTENT_H, TFT_BLACK);
    }

    if (header || power != _last_power) {

        // The header clears its whole row, power button and locomotive icon included
        DisplayUi_Steady steady(0, 0, UI_CONTENT_W, HDR_H + 1);

        if (header) {
            _draw_header(have, addr, is_long, mode);
            DisplayUi_draw_loco_icon(LOCO_CX, POWER_CY);
        }

        _draw_power(power);
    }

    if (!_drawn || step != _last_step || estop != _last_estop || drive != _last_drive) {
        _draw_slider(drive, step, estop);
    }

    if (!_drawn || reverse != _last_reverse || drive != _last_drive) {
        _draw_controls(drive, reverse);
    }

    bool right_changed = !_drawn || right != _last_right || _fn_page != _last_fn_page ||
                         (right == RIGHT_FUNCTIONS && (mask != _last_fn_mask || momentary != _last_momentary_mask ||
                                                       roster_gen != _last_roster_gen)) ||
                         ((right == RIGHT_CONFLICT || right == RIGHT_DISPLACED) && other != _last_other);

    if (right_changed) {
        _draw_right(right, mask, other);
    }

    _drawn = true;
    _last_mode = mode;
    _last_have = have;
    _last_addr = addr;
    _last_long = is_long;
    _last_step = step;
    _last_estop = estop;
    _last_reverse = reverse;
    _last_drive = drive;
    _last_right = right;
    _last_fn_mask = mask;
    _last_momentary_mask = momentary;
    _last_fn_page = _fn_page;
    _last_other = other;
    _last_power = power;
    _last_roster_gen = roster_gen;
}

static uint8_t _step_at(int y) {

    int from_bottom = SLIDER_TOP + SLIDER_H - y;

    if (from_bottom <= 0) {
        return 0;
    }
    if (from_bottom >= SLIDER_H) {
        return 126;
    }

    return (uint8_t)((from_bottom * 126 + SLIDER_H / 2) / SLIDER_H);
}

static bool _in_slider(int x, int y) {

    return x >= SLIDER_HIT_X0 && x < SLIDER_HIT_X1 && y >= SLIDER_TOP - 20 && y < SLIDER_TOP + SLIDER_H + 20;
}

static void _slider_to(int y) {

    uint8_t step = 0;
    bool reverse = false;
    bool estop = false;
    CallbacksThrottle_train_speed(&step, &reverse, &estop);
    CallbacksThrottle_set_speed(_step_at(y), reverse);
}

static void _touch(int x, int y) {

    _slider_held = (_view == VIEW_MAIN && _in_slider(x, y));

    if (_slider_held) {
        _slider_to(y);   // the slider is not debounced: it follows the finger
        return;
    }

    if (millis() - _last_button_ms < BUTTON_DEBOUNCE_MS) {
        return;
    }
    _last_button_ms = millis();

    if (_view == VIEW_SELECT) {
        _touch_select(x, y);
        return;
    }

    throttle_mode_enum mode = CallbacksThrottle_mode();

    if (x >= POWER_HIT_X0 && y < HDR_H) {

        if (millis() - _last_power_toggle_ms >= POWER_DEBOUNCE_MS) {
            CallbacksPower_layout_toggle();   // as the Status page's [Layout Power]: JMRI's power button (callbacks_power.h)
            _last_power_toggle_ms = millis();
        }
        return;
    }

    if (x >= LOCO_HIT_X0 && y < HDR_H) {

        if (millis() - _entered_ms >= LOCO_DEBOUNCE_MS) {
            DisplayUi_open(&PageLocos);
        }
        return;
    }

    if (_in(x, y, SEL_BTN_X, HDR_BTN_Y, HDR_BTN_W, HDR_BTN_H)) {
        _open_select();
        return;
    }

    if (_in(x, y, REL_BTN_X, HDR_BTN_Y, HDR_BTN_W, HDR_BTN_H)) {
        CallbacksThrottle_release();
        return;
    }

    uint8_t step = 0;
    bool reverse = false;
    bool estop = false;
    CallbacksThrottle_train_speed(&step, &reverse, &estop);

    if (_in(x, y, CTRL_X, FWD_Y, CTRL_W, DIR_H)) {
        CallbacksThrottle_set_speed(step, false);
        return;
    }
    if (_in(x, y, CTRL_X, REV_Y, CTRL_W, DIR_H)) {
        CallbacksThrottle_set_speed(step, true);
        return;
    }
    if (_in(x, y, CTRL_X, STOP_Y, CTRL_W, STOP_H)) {
        CallbacksThrottle_set_speed(0, reverse);
        return;
    }
    if (_in(x, y, CTRL_X, ESTOP_Y, CTRL_W, ESTOP_H)) {
        CallbacksThrottle_emergency_stop();
        return;
    }

    right_enum right = _right_for(mode);

    if (right == RIGHT_CONFLICT || right == RIGHT_DISPLACED) {

        int choice = _choice_hit(x, y);

        if (choice == 0) {
            CallbacksThrottle_take_control();
        } else if (choice == 1) {
            CallbacksThrottle_share();
        } else if (choice == 2) {
            CallbacksThrottle_release();   // Cancel / Release: drop the selection
        }
        return;
    }

    if (right != RIGHT_FUNCTIONS) {
        return;
    }

    for (uint8_t cell = 0; cell < FN_COLS * FN_ROWS; cell++) {

        int fx, fy;
        _fn_cell(cell, &fx, &fy);

        if (!_in(x, y, fx, fy, FN_W, FN_H)) {
            continue;
        }

        if (cell == FN_NAV_CELL) {
            _fn_page ^= 1;
            return;
        }

        int fn = _fn_at_cell(cell);

        if (fn >= 0 && _momentary(_roster_entry(), (uint8_t)fn)) {
            CallbacksThrottle_set_function((uint8_t)fn, true);   // off again in _release()
            _held_fn = (int8_t)fn;
        } else if (fn >= 0) {
            CallbacksThrottle_set_function((uint8_t)fn, !CallbacksThrottle_train_function((uint8_t)fn));
        }
        return;
    }
}

static void _drag(int x, int y) {

    (void)x;

    if (_slider_held && _view == VIEW_MAIN) {
        _slider_to(y);
    }
}

// The finger is off the screen: a momentary function it was holding goes off.
static void _release(void) {

    if (_held_fn >= 0) {
        CallbacksThrottle_set_function((uint8_t)_held_fn, false);
        _held_fn = -1;
    }
}

const ui_page_t PageThrottle = { "Throttle", _enter, _run, _touch, _drag, _release };

#endif /* STATUS_DISPLAY_ENABLED */
