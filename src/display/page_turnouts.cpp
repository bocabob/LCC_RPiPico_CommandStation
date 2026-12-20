/*
 * page_turnouts.cpp -- the Turnouts page (Phase 15c): JMRI's LCC turnouts, thrown and closed from
 * the screen; since Phase 19c also the station's own Accessory Map.
 *
 * [JMRI | Station] in the title row picks the list (the user, 2026-10-22). Until it is tapped, the
 * page opens on JMRI when JMRI's list holds any turnout, on Station otherwise (always on a plain
 * Pico 2 build); after a tap, on the list picked.
 *
 * JMRI: JMRI's turnout table as read over WiFi (jmri_turnouts.h; only LCC turnouts with numeric
 * event IDs), sorted by name, 24 to a page (4 x 6, the user, 2026-09-27): a button per turnout with
 * its name and state, green when closed, brown when thrown, grey when unknown. A tap throws a closed
 * turnout and closes any other; callbacks_turnouts.* sends the event and follows every turnout event
 * on the bus, so a change made anywhere (JMRI, a panel) shows here too.
 *
 * Station: the Accessory Map's lines in use (callbacks_accy_map.h), in line order, 20 to a page
 * (4 x 5), above a row of buttons:
 *   - a line's button: its name (or "Line n") and its last state, green A (closed), brown B
 *     (thrown), grey unknown. A tap sends the other value, and the line's event
 *     (CallbacksAccyMap_command(): refused with the main track off; the reason shows in the row).
 *   - [Edit]: while it is on, a tap on a line opens the line editor (page_accy_edit.cpp) instead.
 *   - [New line]: the editor on the first unused line.
 *   - [Refresh]: every known state sent again, a quarter second apart.
 *
 * [Keypad] in the title row opens the accessory keypad (page_accy_keypad.cpp, Phase 19a): DCC
 * accessory commands typed by number, with or without JMRI.
 *
 * Redraws: the whole page when the list, the view or the page changes; JMRI's buttons whose state
 * changed; the Station view's lines and buttons whenever the map's generation moves. Entries are
 * fetched by index on every pass, never kept (a reload frees them).
 *
 * Not vendored; CommandStation's own application code.
 */

#include "display_ui.h"

#if defined(STATUS_DISPLAY_ENABLED)

#include "Arduino.h"

#include "../jmri/jmri_turnouts.h"
#include "../application_callbacks/callbacks_turnouts.h"
#include "../application_callbacks/callbacks_accy_map.h"

// ---- Layout (1024 x 536 content area) ------------------------------------------------------

#define TITLE_Y         16
#define NAV_Y           8
#define NAV_W           145
#define NAV_H           50
#define PREV_X          700
#define NEXT_X          860
#define PAGE_TEXT_X     625
#define SOURCE_X        230      // [JMRI | Station]: two halves
#define SOURCE_W        110      // each half
#define KEYPAD_X        465      // [Keypad], between the switch and the page count

#define COLS            4
#define ROWS_JMRI       6
#define ROWS_STATION    5        // a row of buttons below
#define MAX_PER_PAGE    (COLS * ROWS_JMRI)
#define CELL_X0         20
#define CELL_Y0         72
#define CELL_W          236
#define CELL_H          64
#define CELL_GAP        12
#define ROW_GAP         8
#define NAME_DY         8        // the name's top, within a button
#define STATE_DY        42       // the state's top

// The Station view's row of buttons
#define TOOL_Y          452
#define TOOL_H          56
#define EDIT_X          20
#define EDIT_W          140
#define NEW_X           175
#define NEW_W           170
#define REFRESH_X       360
#define REFRESH_W       160
#define STATUS_X        540

#define BUTTON_DEBOUNCE_MS  300

#define THROWN_BG       TFT_BROWN
#define CLOSED_BG       TFT_DARKGREEN
#define UNKNOWN_BG      TFT_BLACK

// ---- State ---------------------------------------------------------------------------------

typedef enum { SOURCE_JMRI, SOURCE_STATION } source_enum;

static source_enum _source = SOURCE_JMRI;
static bool     _source_picked = false;  // by a tap; until then each entry picks it (JMRI's list loads late)
static uint16_t _page = 0;
static bool     _drawn = false;
static uint32_t _drawn_gen = 0;          // JmriTurnouts_generation() or CallbacksAccyMap_generation()
static uint16_t _drawn_page = 0;
static uint8_t  _drawn_state[MAX_PER_PAGE];
static uint32_t _last_tap_ms = 0;

static bool     _edit = false;           // Station: a tap on a line opens the editor
static char     _status[64] = "";        // Station: the row's message
static uint32_t _status_color = TFT_LIGHTGREY;
static bool     _status_dirty = false;

// The Station view's lines in use, in line order, as numbers into the map; rebuilt on every pass
// that needs it (64 checks of a byte).
static uint8_t  _station[CSCFG_MAP_LINES];
static uint8_t  _station_count = 0;

static void _collect_station(void) {

    _station_count = 0;

    for (uint8_t i = 0; i < CSCFG_MAP_LINES; i++) {
        if (CallbacksAccyMap_in_use(i)) {
            _station[_station_count++] = i;
        }
    }
}

static uint8_t _per_page(void) {

    return COLS * ((_source == SOURCE_JMRI) ? ROWS_JMRI : ROWS_STATION);
}

static uint16_t _count(void) {

    return (_source == SOURCE_JMRI) ? JmriTurnouts_count() : _station_count;
}

static uint16_t _pages(void) {

    uint16_t n = _count();

    return (n == 0) ? 1 : (uint16_t) ((n + _per_page() - 1) / _per_page());
}

static uint32_t _generation(void) {

    return (_source == SOURCE_JMRI) ? JmriTurnouts_generation() : CallbacksAccyMap_generation();
}

static void _cell_pos(uint8_t cell, int *x, int *y) {

    *x = CELL_X0 + (cell % COLS) * (CELL_W + CELL_GAP);
    *y = CELL_Y0 + (cell / COLS) * (CELL_H + ROW_GAP);
}

static bool _in(int x, int y, int bx, int by, int bw, int bh) {

    return x >= bx && x < bx + bw && y >= by && y < by + bh;
}

static void _set_status(const char *text, uint32_t color) {

    snprintf(_status, sizeof(_status), "%s", text);
    _status_color = color;
    _status_dirty = true;
}

static void _nav_button(int x, const char *label, bool enabled) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    uint32_t fg = enabled ? TFT_WHITE : TFT_DARKGREY;
    DisplayUi_Steady steady(x, NAV_Y, NAV_W, NAV_H);

    tft.fillRect(x, NAV_Y, NAV_W, NAV_H, TFT_BLACK);
    tft.drawRect(x, NAV_Y, NAV_W, NAV_H, fg);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(fg, TFT_BLACK);
    tft.drawString(label, x + NAV_W / 2, NAV_Y + NAV_H / 2, 4);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static void _button(int x, int y, int w, int h, const char *label, uint32_t bg) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(x, y, w, h);

    tft.fillRect(x, y, w, h, bg);
    tft.drawRect(x, y, w, h, TFT_WHITE);
    tft.setTextDatum(MC_DATUM);
    DisplayUi_button_text_color(TFT_WHITE, bg, 4);
    tft.drawString(label, x + w / 2, y + h / 2, 4);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

// A cell's frame and name; the caller draws the state line.
static void _cell_frame(uint8_t cell, uint32_t bg, uint32_t border, const char *text) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    int x, y;
    _cell_pos(cell, &x, &y);

    tft.fillRect(x, y, CELL_W, CELL_H, bg);
    tft.drawRect(x, y, CELL_W, CELL_H, border);

    // The name, cut to fit
    char name[JMRI_TURNOUT_NAME_LEN];
    strncpy(name, text, sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    size_t n = strlen(name);
    while (n > 0 && tft.textWidth(name, 4) > CELL_W - 16) {
        name[--n] = '\0';
    }

    DisplayUi_button_text_color(TFT_WHITE, bg, 4);
    tft.drawString(name, x + 8, y + NAME_DY, 4);
}

static void _cell_state(uint8_t cell, uint32_t bg, uint32_t fg, const char *state) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    int x, y;
    _cell_pos(cell, &x, &y);

    DisplayUi_button_text_color(fg, bg, 2);
    tft.drawString(state, x + 8, y + STATE_DY, 2);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

// ---- JMRI ----------------------------------------------------------------------------------

static void _draw_cell(uint8_t cell, const jmri_turnout_t *t) {

    int x, y;
    _cell_pos(cell, &x, &y);
    DisplayUi_Steady steady(x, y, CELL_W, CELL_H);

    uint32_t bg = UNKNOWN_BG;
    const char *state = "unknown";

    switch (t->state) {
        case JMRI_TURNOUT_CLOSED:       bg = CLOSED_BG;  state = "closed";       break;
        case JMRI_TURNOUT_THROWN:       bg = THROWN_BG;  state = "thrown";       break;
        case JMRI_TURNOUT_INCONSISTENT:                  state = "inconsistent"; break;
        default:                                                                 break;
    }

    _cell_frame(cell, bg, (bg == UNKNOWN_BG) ? TFT_DARKGREY : TFT_WHITE, t->name);
    _cell_state(cell, bg, bg == UNKNOWN_BG ? TFT_LIGHTGREY : TFT_WHITE, state);
}

static void _draw_jmri_list(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    if (JmriTurnouts_count() == 0) {

        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        if (JmriTurnouts_loaded_ms() == 0) {
            tft.drawString("No turnout list loaded.", 20, 110, 4);
            tft.drawString("JMRI's LCC turnouts are read over WiFi (Pico 2 W build), with the roster;", 20, 160, 2);
            tft.drawString("the Status page's Roster line shows how that is going.", 20, 185, 2);
        } else if (JmriTurnouts_left_out() == 0) {
            tft.drawString("JMRI's turnout table is empty.", 20, 110, 4);
            tft.drawString("Add LCC turnouts in JMRI (Tables > Turnouts), then tap the Status page's Roster line.", 20, 160, 2);
        } else {
            char text[64];
            snprintf(text, sizeof(text), "None of JMRI's %u turnouts is usable here.", (unsigned) JmriTurnouts_left_out());
            tft.drawString(text, 20, 110, 4);
            tft.drawString("Only LCC turnouts whose system name holds two numeric event IDs are listed", 20, 160, 2);
            tft.drawString("(not named events); `turnouts` on the console says more.", 20, 185, 2);
        }
        tft.drawString("[Station] lists the station's own Accessory Map; [Keypad] sends DCC accessory commands", 20, 230, 2);
        tft.drawString("by number. Both work with or without JMRI.", 20, 252, 2);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
        return;
    }

    for (uint8_t cell = 0; cell < _per_page(); cell++) {

        const jmri_turnout_t *t = JmriTurnouts_get((uint16_t) (_page * _per_page() + cell));

        if (!t) {
            break;
        }

        _draw_cell(cell, t);
        _drawn_state[cell] = t->state;
    }
}

// ---- Station -------------------------------------------------------------------------------

static void _draw_line_cell(uint8_t cell, uint8_t line) {

    const config_map_line_t *l = ConfigMemHelper_map_line(line);
    bool extended = l->kind == CSCFG_MAP_KIND_EXTENDED;
    uint8_t state = CallbacksAccyMap_state(line);

    char name[24];
    if (l->name[0]) {
        snprintf(name, sizeof(name), "%s", l->name);
    } else {
        snprintf(name, sizeof(name), "Line %u", (unsigned) line + 1);
    }

    char text[40];
    uint32_t bg = UNKNOWN_BG;
    uint16_t number = (uint16_t) ((l->number_be[0] << 8) | l->number_be[1]);

    if (!CallbacksAccyMap_usable(line)) {

        snprintf(text, sizeof(text), "number %u out of range", (unsigned) number);

    } else {

        const char *what;
        char aspect[12];

        switch (state) {
            case ACCY_MAP_A:
                bg = CLOSED_BG;
                snprintf(aspect, sizeof(aspect), "aspect %u", (unsigned) l->aspect_a);
                what = extended ? aspect : "closed";
                break;
            case ACCY_MAP_B:
                bg = THROWN_BG;
                snprintf(aspect, sizeof(aspect), "aspect %u", (unsigned) l->aspect_b);
                what = extended ? aspect : "thrown";
                break;
            default:
                what = "unknown";
                break;
        }

        snprintf(text, sizeof(text), "%s   %s %u", what, extended ? "signal" : "accessory", (unsigned) number);
    }

    int x, y;
    _cell_pos(cell, &x, &y);
    DisplayUi_Steady steady(x, y, CELL_W, CELL_H);

    _cell_frame(cell, bg, _edit ? TFT_YELLOW : ((bg == UNKNOWN_BG) ? TFT_DARKGREY : TFT_WHITE), name);
    _cell_state(cell, bg, bg == UNKNOWN_BG ? TFT_LIGHTGREY : TFT_WHITE, text);
}

static void _draw_station_status(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(STATUS_X, TOOL_Y, UI_CONTENT_W - STATUS_X, TOOL_H);

    tft.fillRect(STATUS_X, TOOL_Y, UI_CONTENT_W - STATUS_X, TOOL_H, TFT_BLACK);

    if (_status[0]) {
        tft.setTextColor(_status_color, TFT_BLACK);
        tft.drawString(_status, STATUS_X, TOOL_Y + 8, 2);
    } else {
        char text[48];
        snprintf(text, sizeof(text), "%u of %u lines in use", (unsigned) _station_count, (unsigned) CSCFG_MAP_LINES);
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.drawString(text, STATUS_X, TOOL_Y + 8, 2);
        tft.drawString(_edit ? "Tap a line to change it." : "Tap a line to send its other state.", STATUS_X, TOOL_Y + 30, 2);
    }

    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    _status_dirty = false;
}

static void _draw_station_tools(void) {

    _button(EDIT_X, TOOL_Y, EDIT_W, TOOL_H, "Edit", _edit ? TFT_NAVY : TFT_BLACK);
    _button(NEW_X, TOOL_Y, NEW_W, TOOL_H, "New line", TFT_BLACK);
    _button(REFRESH_X, TOOL_Y, REFRESH_W, TOOL_H, CallbacksAccyMap_refreshing() ? "Refreshing" : "Refresh",
            CallbacksAccyMap_refreshing() ? TFT_NAVY : TFT_BLACK);
    _draw_station_status();
}

static void _draw_station_list(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(0, CELL_Y0, UI_CONTENT_W, TOOL_Y - CELL_Y0);

    tft.fillRect(0, CELL_Y0, UI_CONTENT_W, TOOL_Y - CELL_Y0, TFT_BLACK);

    if (_station_count == 0) {

        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.drawString("No Accessory Map lines yet.", 20, 110, 4);
        tft.drawString("A line sends a DCC accessory command when it hears one of its two LCC events: [New line],", 20, 160, 2);
        tft.drawString("then [Learn] takes the event of the next button pressed. Also in the CDI's Accessory Map segment.", 20, 182, 2);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
        return;
    }

    for (uint8_t cell = 0; cell < _per_page(); cell++) {

        uint16_t index = (uint16_t) (_page * _per_page() + cell);

        if (index >= _station_count) {
            break;
        }

        _draw_line_cell(cell, _station[index]);
    }
}

// ---- The whole page ------------------------------------------------------------------------

static void _draw_page(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(0, 0, UI_CONTENT_W, UI_CONTENT_H);

    if (_source == SOURCE_STATION) {
        _collect_station();
    }

    tft.fillRect(0, 0, UI_CONTENT_W, UI_CONTENT_H, TFT_BLACK);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);

    char title[32];
    snprintf(title, sizeof(title), "Turnouts (%u)", (unsigned) _count());
    tft.drawString(title, 20, TITLE_Y, 4);

    _button(SOURCE_X, NAV_Y, SOURCE_W, NAV_H, "JMRI", _source == SOURCE_JMRI ? TFT_NAVY : TFT_BLACK);
    _button(SOURCE_X + SOURCE_W, NAV_Y, SOURCE_W, NAV_H, "Station", _source == SOURCE_STATION ? TFT_NAVY : TFT_BLACK);
    _nav_button(KEYPAD_X, "Keypad", true);

    if (_page >= _pages()) {
        _page = _pages() - 1;
    }

    if (_pages() > 1) {

        _nav_button(PREV_X, "< Prev", _page > 0);
        _nav_button(NEXT_X, "Next >", _page + 1 < _pages());

        char page[16];
        snprintf(page, sizeof(page), "%u / %u", (unsigned) (_page + 1), (unsigned) _pages());
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.drawString(page, PAGE_TEXT_X, TITLE_Y + 6, 2);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
    }

    if (_source == SOURCE_JMRI) {
        _draw_jmri_list();
    } else {
        _draw_station_list();
        _draw_station_tools();
    }

    _drawn = true;
    _drawn_gen = _generation();
    _drawn_page = _page;
}

static void _enter(void) {

    if (!_source_picked) {
        _source = (JmriTurnouts_count() > 0) ? SOURCE_JMRI : SOURCE_STATION;
    }

    _drawn = false;
}

static void _run(void) {

    if (!_drawn || _page != _drawn_page || (_source == SOURCE_JMRI && _generation() != _drawn_gen)) {

        _draw_page();
        return;

    }

    if (_source == SOURCE_STATION) {

        if (_generation() != _drawn_gen) {

            uint8_t count = _station_count;
            _collect_station();

            if (_station_count != count || _page >= _pages()) {
                _draw_page();   // the list grew or shrank: the title and the page count change
                return;
            }

            _draw_station_list();
            _draw_station_tools();
            _drawn_gen = _generation();

        } else if (_status_dirty) {

            _draw_station_status();
        }

        return;
    }

    // Only the buttons whose state changed
    for (uint8_t cell = 0; cell < _per_page(); cell++) {

        const jmri_turnout_t *t = JmriTurnouts_get((uint16_t) (_page * _per_page() + cell));

        if (!t) {
            break;
        }

        if (t->state != _drawn_state[cell]) {
            _draw_cell(cell, t);
            _drawn_state[cell] = t->state;
        }
    }
}

static void _station_command(uint8_t line) {

    if (!CallbacksAccyMap_usable(line)) {
        _set_status("Its number is out of range: [Edit] to fix it.", TFT_RED);
        return;
    }

    // Closed (A) -> throw (B); thrown or unknown -> close
    switch (CallbacksAccyMap_command(line, CallbacksAccyMap_state(line) == ACCY_MAP_A)) {
        case ACCY_SCREEN_SENT:        _set_status("", TFT_LIGHTGREY);                                break;
        case ACCY_SCREEN_TRACK_OFF:   _set_status("Not sent: no track is on.", TFT_RED);       break;
        case ACCY_SCREEN_QUEUE_FULL:  _set_status("Not sent: the gateway's queue is full.", TFT_RED); break;
        default:                      _set_status("Not sent: out of range.", TFT_RED);                break;
    }
}

static void _touch_station(int x, int y) {

    if (_in(x, y, EDIT_X, TOOL_Y, EDIT_W, TOOL_H)) {
        _edit = !_edit;
        _status[0] = '\0';
        _drawn = false;   // every line's frame shows the mode
        return;
    }

    if (_in(x, y, NEW_X, TOOL_Y, NEW_W, TOOL_H)) {
        for (uint8_t i = 0; i < CSCFG_MAP_LINES; i++) {
            if (!CallbacksAccyMap_in_use(i)) {
                PageAccyEdit_open(i);
                return;
            }
        }
        _set_status("All 64 lines are in use.", TFT_RED);
        return;
    }

    if (_in(x, y, REFRESH_X, TOOL_Y, REFRESH_W, TOOL_H)) {
        if (!CallbacksAccyMap_refresh()) {
            _set_status("No track is on: nothing sent.", TFT_RED);
        }
        return;
    }

    for (uint8_t cell = 0; cell < _per_page(); cell++) {

        int cx, cy;
        _cell_pos(cell, &cx, &cy);

        if (!_in(x, y, cx, cy, CELL_W, CELL_H)) {
            continue;
        }

        uint16_t index = (uint16_t) (_page * _per_page() + cell);

        if (index < _station_count) {
            if (_edit) {
                PageAccyEdit_open(_station[index]);
            } else {
                _station_command(_station[index]);
            }
        }
        return;
    }
}

static void _touch(int x, int y) {

    if (millis() - _last_tap_ms < BUTTON_DEBOUNCE_MS) {
        return;
    }
    _last_tap_ms = millis();

    if (_in(x, y, SOURCE_X, NAV_Y, 2 * SOURCE_W, NAV_H)) {
        source_enum source = (x < SOURCE_X + SOURCE_W) ? SOURCE_JMRI : SOURCE_STATION;
        _source_picked = true;
        if (source != _source) {
            _source = source;
            _page = 0;
            _status[0] = '\0';
            _drawn = false;
        }
        return;
    }

    if (_in(x, y, KEYPAD_X, NAV_Y, NAV_W, NAV_H)) {
        DisplayUi_open(&PageAccyKeypad);
        return;
    }

    if (_pages() > 1 && _in(x, y, PREV_X, NAV_Y, NAV_W, NAV_H)) {
        if (_page > 0) {
            _page--;
        }
        return;
    }

    if (_pages() > 1 && _in(x, y, NEXT_X, NAV_Y, NAV_W, NAV_H)) {
        if (_page + 1 < _pages()) {
            _page++;
        }
        return;
    }

    if (_source == SOURCE_STATION) {
        _touch_station(x, y);
        return;
    }

    for (uint8_t cell = 0; cell < _per_page(); cell++) {

        int cx, cy;
        _cell_pos(cell, &cx, &cy);

        if (!_in(x, y, cx, cy, CELL_W, CELL_H)) {
            continue;
        }

        uint16_t index = (uint16_t) (_page * _per_page() + cell);
        const jmri_turnout_t *t = JmriTurnouts_get(index);

        if (t) {
            // Closed -> throw; thrown, unknown or inconsistent -> close
            CallbacksTurnouts_command(index, t->state == JMRI_TURNOUT_CLOSED);
        }
        return;
    }
}

const ui_page_t PageTurnouts = { "Turnouts", _enter, _run, _touch, NULL, NULL };

#endif /* STATUS_DISPLAY_ENABLED */
