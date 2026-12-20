/*
 * page_boosters.cpp -- the Boosters page (work_plan.md Phase 16, 2026-11-13; compiled, not run on hardware):
 * opened from the Status page's [Boosters] button (DisplayUi_open(), display_ui.h), closed by the cross in
 * the top right corner, or by any tab.
 *
 *   - This station's main track first (decision 4), then every booster callbacks_boosters.h holds, four
 *     to a page: the name, the state in color (green on, red tripped, orange no DCC / lost / missing,
 *     grey off), and two lines of detail: current and voltages, temperature, uptime and time on; trips
 *     and the last one; DCC and RailCom; or, for one not heard, how often it was asked and whether it is
 *     on the bus.
 *   - [On] [Off] [Reset] on each row (decision 3), at once, as the Status page's power button acts. On
 *     this station's row they act on this district alone and send nothing on LCC (callbacks_power.h); on a
 *     booster's they send its .B0.01-.03. A lost or missing booster has [Ask again] instead.
 *   - The rows are read again every second, and a row is drawn again only when its words change.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "display_ui.h"

#if defined(STATUS_DISPLAY_ENABLED)

#include "Arduino.h"

#include "../application_callbacks/callbacks_boosters.h"
#include "../application_callbacks/callbacks_power.h"

// ---- Layout --------------------------------------------------------------------------------

#define HDR_H              68       // as the Locomotives page's
#define CLOSE_CX           908
#define CLOSE_HIT_X0       872
#define CLOSE_HIT_X1       945

#define LIST_Y             72
#define ROW_H              100
#define ROWS               4
#define NAME_X             20
#define NAME_W             290
#define STATE_X            320
#define STATE_W            290
#define DETAIL_X           20
#define DETAIL_W           (UI_CONTENT_W - 2 * DETAIL_X)
#define RBTN_Y             6        // the row's buttons, from the row's top
#define RBTN_H             44
#define RBTN_W             120
#define ON_X               620
#define OFF_X              752
#define RESET_X            884
#define ASK_X              752
#define ASK_W              (RESET_X + RBTN_W - ASK_X)

#define BTN_Y              478
#define BTN_H              52
#define PREV_X             20
#define NEXT_X             140
#define NAV_W              110
#define PAGE_X             265

#define POLL_MS            1000
#define TAP_DEBOUNCE_MS    500

// ---- State ---------------------------------------------------------------------------------

typedef struct {

    bool valid;
    booster_show_t show;
    bool station;
    char name[BOOSTER_NAME_LEN + 16];
    char state[40];
    char line1[160];
    char line2[160];

} row_t;

static row_t    _row[ROWS];
static bool     _first_draw = true;
static uint8_t  _first = 0;               // the entry in the first row: 0 is this station
static uint8_t  _drawn_entries = 0xFF;
static char     _drawn_synopsis[96] = "";
static uint32_t _last_poll_ms = 0;
static uint32_t _entered_ms = 0;
static uint32_t _last_tap_ms = 0;

// ---- Helpers -------------------------------------------------------------------------------

static uint8_t _entries(void) {

    return (uint8_t)(1 + CallbacksBoosters_count());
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

static uint32_t _state_color(booster_show_t show) {

    switch (show) {
        case BOOSTER_SHOW_ON:       return TFT_GREEN;
        case BOOSTER_SHOW_TRIPPED:  return TFT_RED;
        case BOOSTER_SHOW_NO_DCC:   return TFT_ORANGE;
        case BOOSTER_SHOW_UNHEARD:  return TFT_ORANGE;
        default:                    return TFT_LIGHTGREY;
    }
}

// What entry `entry` shows now (0: this station).
static void _read_row(uint8_t entry, row_t *row) {

    memset(row, 0, sizeof(*row));

    if (entry == 0) {

        row->valid = true;
        row->station = true;
        snprintf(row->name, sizeof(row->name), "This station");
        row->show = CallbacksBoosters_describe_station(row->state, sizeof(row->state), row->line1, sizeof(row->line1),
                                                       row->line2, sizeof(row->line2));
        return;
    }

    booster_info_t b;

    if (!CallbacksBoosters_get((uint8_t)(entry - 1), &b)) {
        return;
    }

    row->valid = true;

    if (b.name[0]) {
        snprintf(row->name, sizeof(row->name), "%s", b.name);
    } else {
        snprintf(row->name, sizeof(row->name), "..%02X.%02X", (unsigned)(uint8_t)(b.node_id >> 8), (unsigned)(uint8_t)b.node_id);
    }

    row->show = CallbacksBoosters_describe(&b, row->state, sizeof(row->state), row->line1, sizeof(row->line1),
                                           row->line2, sizeof(row->line2));
}

// ---- Drawing -------------------------------------------------------------------------------

static void _draw_row(int r, const row_t *row) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    int y = LIST_Y + r * ROW_H;
    char buf[160];
    DisplayUi_Steady steady(0, y, UI_CONTENT_W, ROW_H);

    tft.fillRect(0, y, UI_CONTENT_W, ROW_H, TFT_BLACK);

    if (!row->valid) {
        return;
    }

    tft.drawFastHLine(NAME_X, y + ROW_H - 1, UI_CONTENT_W - 2 * NAME_X, TFT_DARKGREY);

    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    _fit(row->name, buf, sizeof(buf), NAME_W, 4);
    tft.drawString(buf, NAME_X, y + 14, 4);

    tft.setTextColor(_state_color(row->show), TFT_BLACK);
    _fit(row->state, buf, sizeof(buf), STATE_W, 4);
    tft.drawString(buf, STATE_X, y + 14, 4);

    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    _fit(row->line1, buf, sizeof(buf), DETAIL_W, 2);
    tft.drawString(buf, DETAIL_X, y + 56, 2);
    _fit(row->line2, buf, sizeof(buf), DETAIL_W, 2);
    tft.drawString(buf, DETAIL_X, y + 76, 2);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);

    if (row->show == BOOSTER_SHOW_UNHEARD && !row->station) {
        _button(ASK_X, y + RBTN_Y, ASK_W, RBTN_H, "Ask again", TFT_NAVY, TFT_WHITE);
    } else {
        _button(ON_X, y + RBTN_Y, RBTN_W, RBTN_H, "On", TFT_DARKGREEN, TFT_WHITE);
        _button(OFF_X, y + RBTN_Y, RBTN_W, RBTN_H, "Off", TFT_MAROON, TFT_WHITE);
        _button(RESET_X, y + RBTN_Y, RBTN_W, RBTN_H, "Reset", TFT_NAVY, TFT_WHITE);
    }
}

static void _draw_header(const char *synopsis) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    char buf[96];
    DisplayUi_Steady steady(0, 0, CLOSE_HIT_X0, HDR_H);

    tft.fillRect(0, 0, CLOSE_HIT_X0, HDR_H, TFT_BLACK);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString("Boosters", 20, 20, 4);

    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    _fit(synopsis, buf, sizeof(buf), CLOSE_HIT_X0 - 200 - 10, 2);
    tft.drawString(buf, 200, 14, 2);
    tft.drawString("On, Off and Reset act at once. This station's row sends nothing on LCC.", 200, 38, 2);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static void _draw_nav(uint8_t entries) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    char buf[24];

    bool prev = _first > 0;
    bool next = _first + ROWS < entries;
    DisplayUi_Steady steady(PREV_X, BTN_Y, UI_CONTENT_W - PREV_X, BTN_H);

    _button(PREV_X, BTN_Y, NAV_W, BTN_H, "<", TFT_BLACK, prev ? TFT_WHITE : TFT_DARKGREY);
    _button(NEXT_X, BTN_Y, NAV_W, BTN_H, ">", TFT_BLACK, next ? TFT_WHITE : TFT_DARKGREY);

    tft.fillRect(PAGE_X, BTN_Y, UI_CONTENT_W - PAGE_X, BTN_H, TFT_BLACK);

    if (entries > ROWS) {
        snprintf(buf, sizeof(buf), "%u-%u of %u", (unsigned)(_first + 1),
                 (unsigned)((_first + ROWS < entries) ? _first + ROWS : entries), (unsigned)entries);
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.drawString(buf, PAGE_X, BTN_Y + 18, 2);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
    }
}

static void _draw_page(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    tft.fillRect(0, 0, UI_CONTENT_W, UI_CONTENT_H, TFT_BLACK);
    tft.drawFastHLine(0, HDR_H, UI_CONTENT_W, TFT_DARKGREY);
    DisplayUi_draw_close_icon(CLOSE_CX, ICON_CY);

    memset(_row, 0, sizeof(_row));
    _drawn_entries = 0xFF;
    _drawn_synopsis[0] = '\0';
    _last_poll_ms = 0;
}

// ---- The page ------------------------------------------------------------------------------

static void _enter(void) {

    _first_draw = true;

    // A repaint for a browser (Phase 20a) keeps the page the person is on, and a tap in time.
    if (!DisplayUi_repainting()) {
        _entered_ms = millis();
    }
}

static void _run(void) {

    DisplayUi_Steady whole(0, 0, UI_CONTENT_W, UI_CONTENT_H, _first_draw);

    bool first = _first_draw;

    if (_first_draw) {
        _draw_page();
        _first_draw = false;
    }

    if (!first && millis() - _last_poll_ms < POLL_MS) {
        return;
    }
    _last_poll_ms = millis();

    uint8_t entries = _entries();

    if (_first >= entries) {
        _first = (uint8_t)(((entries - 1) / ROWS) * ROWS);
    }

    char synopsis[sizeof(_drawn_synopsis)];
    CallbacksBoosters_synopsis(synopsis, sizeof(synopsis));

    if (entries != _drawn_entries || strcmp(synopsis, _drawn_synopsis) != 0) {

        _draw_header(synopsis);

        if (entries != _drawn_entries) {
            _draw_nav(entries);
        }

        strncpy(_drawn_synopsis, synopsis, sizeof(_drawn_synopsis) - 1);
        _drawn_entries = entries;
    }

    for (int r = 0; r < ROWS; r++) {

        row_t now;
        _read_row((uint8_t)(_first + r), &now);

        if (memcmp(&now, &_row[r], sizeof(now)) != 0) {
            _draw_row(r, &now);
            memcpy(&_row[r], &now, sizeof(now));
        }
    }
}

static void _row_tap(const row_t *row, uint8_t entry, int x) {

    if (row->station) {

        if (x >= ON_X && x < ON_X + RBTN_W) {
            CallbacksPower_district_on();
        } else if (x >= OFF_X && x < OFF_X + RBTN_W) {
            CallbacksPower_district_off();
        } else if (x >= RESET_X && x < RESET_X + RBTN_W) {
            CallbacksPower_district_reset();
        }
        return;
    }

    uint8_t index = (uint8_t)(entry - 1);

    if (row->show == BOOSTER_SHOW_UNHEARD) {

        if (x >= ASK_X && x < ASK_X + ASK_W) {
            CallbacksBoosters_command(index, BOOSTER_CMD_ASK);
        }
        return;
    }

    if (x >= ON_X && x < ON_X + RBTN_W) {
        CallbacksBoosters_command(index, BOOSTER_CMD_ON);
    } else if (x >= OFF_X && x < OFF_X + RBTN_W) {
        CallbacksBoosters_command(index, BOOSTER_CMD_OFF);
    } else if (x >= RESET_X && x < RESET_X + RBTN_W) {
        CallbacksBoosters_command(index, BOOSTER_CMD_RESET);
    }
}

static void _touch(int x, int y) {

    if (millis() - _entered_ms < TAP_DEBOUNCE_MS) {
        return;   // still the tap that opened the page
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

        uint8_t entries = _entries();

        if (x >= PREV_X && x < PREV_X + NAV_W && _first > 0) {
            _last_tap_ms = millis();
            _first = (uint8_t)(_first >= ROWS ? _first - ROWS : 0);
            _first_draw = true;
        } else if (x >= NEXT_X && x < NEXT_X + NAV_W && _first + ROWS < entries) {
            _last_tap_ms = millis();
            _first = (uint8_t)(_first + ROWS);
            _first_draw = true;
        }
        return;
    }

    if (y < LIST_Y || y >= LIST_Y + ROWS * ROW_H) {
        return;
    }

    int r = (y - LIST_Y) / ROW_H;
    int in_row = (y - LIST_Y) % ROW_H;

    // The buttons only: the detail lines below them are not a target.
    if (!_row[r].valid || in_row < RBTN_Y || in_row >= RBTN_Y + RBTN_H) {
        return;
    }

    _last_tap_ms = millis();
    _row_tap(&_row[r], (uint8_t)(_first + r), x);
    _last_poll_ms = 0;   // read the rows again on the next pass
}

const ui_page_t PageBoosters = { "Boosters", _enter, _run, _touch, NULL, NULL };

#endif /* STATUS_DISPLAY_ENABLED */
