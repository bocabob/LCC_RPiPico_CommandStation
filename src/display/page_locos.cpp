/*
 * page_locos.cpp -- the Locomotives page (2026-10-05, the user's choice): opened from the locomotive
 * in the Throttle page's header (DisplayUi_open(), display_ui.h), closed by the cross in the same
 * place, or by any tab.
 *
 *   - Lists the station's train nodes (callbacks_train.h), eight to a page: DCC address, JMRI's
 *     roster name when the roster is loaded (Pico 2 W), the train's Set Speed and direction, which
 *     throttle holds it ("this display", none, or the throttle's node ID), and whether it is on the
 *     remembered list (re-created at every boot).
 *   - A tap on a locomotive selects it on the Throttle page and goes there.
 *   - [Release all]: every locomotive stopped and taken out of the refresh cycle; the throttles keep
 *     them (the console's `trains release`).
 *   - [Clear remembered]: the remembered list emptied (the console's `trainsclear`).
 *   Both after a Yes/No dialog; both are typed into the console, which logs them.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "display_ui.h"

#if defined(STATUS_DISPLAY_ENABLED)

#include "Arduino.h"

#include "../console_out.h"
#include "../application_callbacks/callbacks_train.h"
#include "../application_callbacks/callbacks_throttle.h"
#include "../config/config_mem_helper.h"
#include "../jmri/jmri_roster.h"

// ---- Layout --------------------------------------------------------------------------------

#define HDR_H              68       // as the Throttle page's
#define CLOSE_CX           908      // the cross: where the Throttle page's locomotive is
#define CLOSE_HIT_X0       872
#define CLOSE_HIT_X1       945

#define COLHDR_Y           76
#define LIST_Y             98
#define ROW_H              46
#define ROWS               8
#define ADDR_X             20
#define NAME_X             170
#define SPEED_X            520
#define CTRL_X             670
#define KEPT_X             950

#define BTN_Y              474
#define BTN_H              56
#define PREV_X             20
#define NEXT_X             140
#define NAV_W              110
#define PAGE_X             265
#define RELEASE_X          520
#define RELEASE_W          220
#define CLEAR_X            760
#define CLEAR_W            244

#define POLL_MS            500
#define TAP_DEBOUNCE_MS    500

// ---- State ---------------------------------------------------------------------------------

typedef struct {

    bool valid;
    train_info_t info;
    bool kept;
    bool display;          // the display's throttle controls it

} row_t;

static row_t    _row[ROWS];               // what each row shows
static bool     _first_draw = true;
static uint8_t  _first = 0;               // the train shown in the first row
static uint8_t  _drawn_count = 0xFF;
static uint32_t _last_poll_ms = 0;
static uint32_t _entered_ms = 0;
static uint32_t _last_tap_ms = 0;

typedef enum { CONFIRM_NONE, CONFIRM_RELEASE, CONFIRM_CLEAR } confirm_enum;
static confirm_enum _confirm = CONFIRM_NONE;

// ---- Helpers -------------------------------------------------------------------------------

static bool _remembered(uint16_t address, bool is_long) {

    for (uint8_t i = 0; i < CSCFG_TRAIN_SLOTS; i++) {

        uint16_t a;
        bool l;

        if (ConfigMemHelper_get_train_slot(i, &a, &l) && a == address && l == is_long) {
            return true;
        }
    }

    return false;
}

static void _fit(const char *text, char *buf, size_t len, int max_w, uint8_t font) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    strncpy(buf, text, len - 1);
    buf[len - 1] = '\0';

    size_t n = strlen(buf);

    while (n > 0 && tft.textWidth(buf, font) > max_w) {
        buf[--n] = '\0';
    }
}

static void _button(int x, int y, int w, int h, const char *label, uint32_t bg, uint32_t fg) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(x, y, w, h);

    tft.fillRect(x, y, w, h, bg);
    tft.drawRect(x, y, w, h, fg);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(fg, bg);
    tft.drawString(label, x + w / 2, y + h / 2, 4);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

// ---- Drawing -------------------------------------------------------------------------------

static void _draw_row(int r, const row_t *row) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    int y = LIST_Y + r * ROW_H;
    char buf[40];
    DisplayUi_Steady steady(0, y, UI_CONTENT_W, ROW_H);

    tft.fillRect(0, y, UI_CONTENT_W, ROW_H, TFT_BLACK);

    if (!row->valid) {
        return;
    }

    const train_info_t *t = &row->info;

    tft.drawFastHLine(ADDR_X, y + ROW_H - 1, UI_CONTENT_W - 2 * ADDR_X, TFT_DARKGREY);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);

    snprintf(buf, sizeof(buf), "%u (%s)", (unsigned)t->dcc_address, t->is_long ? "L" : "S");
    tft.drawString(buf, ADDR_X, y + 10, 4);

    const jmri_roster_entry_t *entry = JmriRoster_find(t->dcc_address, t->is_long);

    if (entry && entry->name[0]) {
        _fit(entry->name, buf, sizeof(buf), SPEED_X - NAME_X - 20, 4);
        tft.drawString(buf, NAME_X, y + 10, 4);
    }

    if (t->estop) {
        tft.setTextColor(TFT_RED, TFT_BLACK);
        snprintf(buf, sizeof(buf), "E-stop");
    } else if (t->step == 0) {
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        snprintf(buf, sizeof(buf), "stopped");
    } else {
        snprintf(buf, sizeof(buf), "%s %u", t->reverse ? "rev" : "fwd", (unsigned)t->step);
    }
    tft.drawString(buf, SPEED_X, y + 10, 4);

    if (row->display) {
        tft.setTextColor(TFT_GREEN, TFT_BLACK);
        tft.drawString("this display", CTRL_X, y + 10, 4);
    } else if (t->controller == 0) {
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.drawString("no throttle", CTRL_X, y + 10, 4);
    } else {
        snprintf(buf, sizeof(buf), "%02X.%02X.%02X.%02X.%02X.%02X",
                 (unsigned)(uint8_t)(t->controller >> 40), (unsigned)(uint8_t)(t->controller >> 32),
                 (unsigned)(uint8_t)(t->controller >> 24), (unsigned)(uint8_t)(t->controller >> 16),
                 (unsigned)(uint8_t)(t->controller >> 8), (unsigned)(uint8_t)t->controller);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
        tft.drawString(buf, CTRL_X, y + 15, 2);
    }

    if (row->kept) {
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.drawString("kept", KEPT_X, y + 15, 2);
    }

    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static void _draw_header(uint8_t count) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    char buf[64];
    DisplayUi_Steady steady(0, 0, CLOSE_HIT_X0, HDR_H);

    tft.fillRect(0, 0, CLOSE_HIT_X0, HDR_H, TFT_BLACK);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString("Locomotives", 20, 20, 4);

    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    snprintf(buf, sizeof(buf), "%u of %u active (Max Active Locomotives)", (unsigned)count, (unsigned)CallbacksTrain_active_ceiling());
    tft.drawString(buf, 230, 14, 2);
    tft.drawString("Tap one to drive it on the Throttle page.  kept = made again at every boot", 230, 38, 2);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static void _draw_nav(uint8_t count) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    char buf[24];

    bool prev = _first > 0;
    bool next = _first + ROWS < count;
    DisplayUi_Steady steady(PREV_X, BTN_Y, RELEASE_X - 10 - PREV_X, BTN_H);

    _button(PREV_X, BTN_Y, NAV_W, BTN_H, "<", TFT_BLACK, prev ? TFT_WHITE : TFT_DARKGREY);
    _button(NEXT_X, BTN_Y, NAV_W, BTN_H, ">", TFT_BLACK, next ? TFT_WHITE : TFT_DARKGREY);

    tft.fillRect(PAGE_X, BTN_Y, RELEASE_X - PAGE_X - 10, BTN_H, TFT_BLACK);

    if (count > ROWS) {
        snprintf(buf, sizeof(buf), "%u-%u of %u", (unsigned)(_first + 1),
                 (unsigned)((_first + ROWS < count) ? _first + ROWS : count), (unsigned)count);
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.drawString(buf, PAGE_X, BTN_Y + 20, 2);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
    }
}

static void _draw_page(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    tft.fillRect(0, 0, UI_CONTENT_W, UI_CONTENT_H, TFT_BLACK);
    tft.drawFastHLine(0, HDR_H, UI_CONTENT_W, TFT_DARKGREY);
    DisplayUi_draw_close_icon(CLOSE_CX, ICON_CY);

    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    tft.drawString("Address", ADDR_X, COLHDR_Y, 2);
    tft.drawString("Roster name", NAME_X, COLHDR_Y, 2);
    tft.drawString("Set speed", SPEED_X, COLHDR_Y, 2);
    tft.drawString("Throttle", CTRL_X, COLHDR_Y, 2);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);

    _button(RELEASE_X, BTN_Y, RELEASE_W, BTN_H, "Release all", TFT_MAROON, TFT_WHITE);
    _button(CLEAR_X, BTN_Y, CLEAR_W, BTN_H, "Clear remembered", TFT_MAROON, TFT_WHITE);

    memset(_row, 0, sizeof(_row));

    _drawn_count = 0xFF;
    _last_poll_ms = 0;
}

// ---- The page ------------------------------------------------------------------------------

static void _draw_confirm(void) {

    if (_confirm == CONFIRM_RELEASE) {
        DisplayUi_draw_dialog("Release all locomotives?",
                              "Every locomotive stops and is no longer refreshed on the track.",
                              "Throttles keep theirs: a throttle's next command brings it back.", TFT_MAROON);
    } else {
        DisplayUi_draw_dialog("Clear the remembered list?",
                              "No locomotive is made again at the next boot, so a JMRI",
                              "throttle left open then has to be opened again.", TFT_MAROON);
    }
}

static void _enter(void) {

    _first_draw = true;

    // A repaint for a browser (Phase 20a) leaves a dialog up, and a tap in time: run() draws it again.
    if (!DisplayUi_repainting()) {
        _confirm = CONFIRM_NONE;
        _entered_ms = millis();
    }
}

static void _run(void) {

    DisplayUi_Steady whole(0, 0, UI_CONTENT_W, UI_CONTENT_H, _first_draw);

    // _first_draw with a dialog up is a repaint: the rows, then the dialog over them.
    bool dialog_again = _first_draw && _confirm != CONFIRM_NONE;

    if (_first_draw) {
        _draw_page();
        _first_draw = false;
    }

    if ((_confirm != CONFIRM_NONE && !dialog_again) || millis() - _last_poll_ms < POLL_MS) {
        return;
    }
    _last_poll_ms = millis();

    uint8_t count = CallbacksTrain_active_count();

    if (_first >= count && _first > 0) {
        _first = (uint8_t)((count == 0) ? 0 : ((count - 1) / ROWS) * ROWS);
    }

    if (count != _drawn_count) {

        _draw_header(count);
        _draw_nav(count);

        if (count == 0) {
            DisplayUi_tft().setTextColor(TFT_LIGHTGREY, TFT_BLACK);
            DisplayUi_tft().drawString("None yet: a throttle makes one (JMRI, or Select on the Throttle page).", ADDR_X, LIST_Y + 10, 2);
            DisplayUi_tft().setTextColor(TFT_WHITE, TFT_BLACK);
        }

        _drawn_count = count;
    }

    // The display's throttle (the command station node) is "this display" in the Throttle column.
    uint16_t sel_addr = 0;
    bool sel_long = false;
    bool sel = CallbacksThrottle_selected(&sel_addr, &sel_long);

    for (int r = 0; r < ROWS; r++) {

        row_t now;
        memset(&now, 0, sizeof(now));

        now.valid = CallbacksTrain_info((uint8_t)(_first + r), &now.info);

        if (now.valid) {
            now.kept = _remembered(now.info.dcc_address, now.info.is_long);
            now.display = (CallbacksThrottle_mode() == THROTTLE_CONTROLLING) && sel && sel_addr == now.info.dcc_address
                          && sel_long == now.info.is_long;
        }

        if (memcmp(&now, &_row[r], sizeof(now)) != 0) {
            _draw_row(r, &now);
            memcpy(&_row[r], &now, sizeof(now));   // padding too, for the memcmp above
        }
    }

    if (dialog_again) {
        _draw_confirm();
    }
}

static void _touch(int x, int y) {

    if (millis() - _entered_ms < TAP_DEBOUNCE_MS) {
        return;   // still the tap that opened the page
    }

    if (_confirm != CONFIRM_NONE) {

        int hit = DisplayUi_dialog_hit(x, y);

        if (hit == 1) {
            ConsoleOut_type(_confirm == CONFIRM_RELEASE ? "trains release" : "trainsclear");
        }
        if (hit >= 0) {
            _confirm = CONFIRM_NONE;
            _first_draw = true;
        }
        return;
    }

    if (y < HDR_H) {

        if (x >= CLOSE_HIT_X0 && x < CLOSE_HIT_X1) {
            DisplayUi_close();
        }
        return;
    }

    if (millis() - _last_tap_ms < TAP_DEBOUNCE_MS) {
        return;
    }

    if (y >= BTN_Y && y < BTN_Y + BTN_H) {

        _last_tap_ms = millis();
        uint8_t count = CallbacksTrain_active_count();

        if (x >= PREV_X && x < PREV_X + NAV_W && _first > 0) {
            _first = (uint8_t)(_first >= ROWS ? _first - ROWS : 0);
            _first_draw = true;
        } else if (x >= NEXT_X && x < NEXT_X + NAV_W && _first + ROWS < count) {
            _first = (uint8_t)(_first + ROWS);
            _first_draw = true;
        } else if (x >= RELEASE_X && x < RELEASE_X + RELEASE_W) {
            _confirm = CONFIRM_RELEASE;
            _draw_confirm();
        } else if (x >= CLEAR_X && x < CLEAR_X + CLEAR_W) {
            _confirm = CONFIRM_CLEAR;
            _draw_confirm();
        }
        return;
    }

    // A locomotive: drive it on the Throttle page.
    if (y >= LIST_Y && y < LIST_Y + ROWS * ROW_H) {

        int r = (y - LIST_Y) / ROW_H;

        if (_row[r].valid) {
            _last_tap_ms = millis();
            CallbacksThrottle_select(_row[r].info.dcc_address, _row[r].info.is_long);
            DisplayUi_close();
        }
    }
}

const ui_page_t PageLocos = { "Locomotives", _enter, _run, _touch, NULL, NULL };

#endif /* STATUS_DISPLAY_ENABLED */
