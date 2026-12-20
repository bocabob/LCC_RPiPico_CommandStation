/*
 * page_console.cpp -- the Console page (Phase 14): the serial console's output, kept in RAM by
 * console_out.* (the last CONSOLE_LINES lines, whatever page was showing when they were printed).
 *
 * The user's design (2026-09-26): the output survives page changes, and there is a scroll bar.
 *   - 26 rows in the display's own 8 x 16 character ROM font (ROM_FONT_16, since 2026-10-08;
 *     font 2 before): 120 characters a row. A longer line is cut at the scroll bar.
 *   - Follows new output while it is at the bottom. Scrolling up (dragging the text, dragging
 *     the scroll bar's thumb, or tapping above/below the thumb to page) stops following;
 *     scrolling back to the bottom follows again.
 *   - The scroll bar has a spot at each end (2026-10-05, the user; they replace the [Newest] /
 *     [Following] button): the top one jumps to the oldest line kept, the bottom one to the newest,
 *     and follows again. The bottom one is grey while the page is following.
 *   - The gear in the top right corner opens the Settings page (page_settings.cpp), which now has
 *     the USB button that used to be in this page's header (2026-10-05, the user). The header still
 *     says what the USB port carries and, with the hub on, its frame counts.
 *
 * Drawing is spread over loop passes: each row remembers which line it shows, and a pass redraws
 * out-of-date rows only until DRAW_BUDGET_US has gone (at least one row). While it follows new
 * output the text is refreshed at most every FOLLOW_REDRAW_MS, the counts and scroll bar every
 * INFO_REDRAW_MS. All of this is Core 0, which also runs CAN and the LCC hub. Bench, 2026-09-26:
 *   - the first version drew the whole text area at once in font 1 at size 2, which this library
 *     draws pixel by pixel; one screenful took Core 0 past the watchdog's 3 s;
 *   - the second drew 4 rows per pass whenever a line arrived: with the hub on, every CAN frame
 *     is a console line (the Rx/Tx trace), and JMRI's throttle stopped working while this page
 *     was showing.
 * Since 2026-10-08 (the RPiPico-RA8876 library) the controller draws the characters itself, a row
 * is written over in one pass with no separate clear (opaque text padded to the row's width), and
 * when the view moves the rows already on screen are moved in the display's hardware
 * (scrollRect()), so only the rows that come into view are drawn. The first pass after enter()
 * draws every row, ignoring the budget, so the page appears complete.
 * The info line shows how long the last row took to draw.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "display_ui.h"

#if defined(STATUS_DISPLAY_ENABLED)

#include "Arduino.h"

#include "../console_out.h"
#include "../application_callbacks/callbacks_hub.h"
#include "../application_callbacks/callbacks_can.h"

// ---- Layout --------------------------------------------------------------------------------

#define HDR_H              60
#define TEXT_X             8
#define TEXT_Y             (HDR_H + 4)
#define ROW_H              18
#define ROWS               ((UI_CONTENT_H - TEXT_Y) / ROW_H)      // 26
#define TEXT_W             (BAR_X - 8 - TEXT_X)
#define TEXT_FONT          ROM_FONT_16
#define TEXT_CHARS         (TEXT_W / 8)                          // 120: ROM_FONT_16 is 8 pixels wide

#define BAR_X              980
#define BAR_W              36
#define SPOT_H             44                                   // the spot at each end
#define SPOT_TOP_Y         TEXT_Y
#define SPOT_BOTTOM_Y      (TEXT_Y + ROWS * ROW_H - SPOT_H)
#define BAR_Y              (SPOT_TOP_Y + SPOT_H + 4)            // the thumb's track, between them
#define BAR_H              (SPOT_BOTTOM_Y - 4 - BAR_Y)
#define BAR_HIT_X0         (BAR_X - 20)
#define THUMB_MIN_H        30

#define GEAR_CX            984      // the Settings button: a gear in the top right corner
#define GEAR_CY            (HDR_H / 2)
#define GEAR_HIT_X0        940
#define GEAR_DEBOUNCE_MS   500

#define INFO_X             170

#define DRAW_BUDGET_US     3000     // row drawing per loop pass (at least one row)
#define FOLLOW_REDRAW_MS   300      // new output while following: text refreshed at most this often
#define INFO_REDRAW_MS     500      // the scroll bar and the counts

#define NO_LINE            0xFFFFFFFFUL

// ---- State ---------------------------------------------------------------------------------

static bool     _follow = true;
static uint32_t _top = 0;                 // the line number shown in the first row

static uint32_t _row_line[ROWS];          // the line each row shows now (NO_LINE: not drawn)
static bool     _row_had[ROWS];           // ... and whether that line existed when it was drawn

static bool     _dirty_header = true;
static int8_t   _drawn_follow = -1;       // what the bottom spot shows: -1 not drawn
static uint32_t _last_info_ms = 0;
static uint32_t _info_count = NO_LINE;
static uint32_t _info_top = NO_LINE;
static uint32_t _last_follow_ms = 0;
static uint32_t _row_us = 0;              // how long the last row took to draw
static uint32_t _shown_top = NO_LINE;     // the _top the rows were laid out for (NO_LINE: none)
static bool     _first_pass = false;      // set by enter(): the next run() draws every row
static uint32_t _entered_ms = 0;

// Dragging
typedef enum { DRAG_NONE, DRAG_TEXT, DRAG_THUMB } drag_enum;
static drag_enum _drag = DRAG_NONE;
static int      _drag_start_y = 0;
static uint32_t _drag_start_top = 0;

void PageConsole_follow(void) {

    _follow = true;
}

// ---- Scroll range --------------------------------------------------------------------------

static uint32_t _max_top(void) {

    uint32_t count = ConsoleOut_line_count();
    uint32_t first = ConsoleOut_first_kept_line();

    return (count - first > ROWS) ? count - ROWS : first;
}

static void _clamp_top(void) {

    uint32_t first = ConsoleOut_first_kept_line();
    uint32_t max = _max_top();

    if (_top < first) {
        _top = first;
    }
    if (_top > max) {
        _top = max;
    }
}

static void _scroll_to(uint32_t top) {

    _top = top;
    _clamp_top();
    _follow = (_top == _max_top());
}

// The thumb: where it is and how tall, for the current range.
static void _thumb(int *y, int *h) {

    uint32_t first = ConsoleOut_first_kept_line();
    uint32_t total = ConsoleOut_line_count() - first;

    if (total <= ROWS) {
        *y = BAR_Y;
        *h = BAR_H;
        return;
    }

    int th = (int)((uint32_t)BAR_H * ROWS / total);
    if (th < THUMB_MIN_H) {
        th = THUMB_MIN_H;
    }

    uint32_t range = total - ROWS;
    *y = BAR_Y + (int)((uint64_t)(BAR_H - th) * (_top - first) / range);
    *h = th;
}

// ---- Drawing -------------------------------------------------------------------------------

static void _draw_header(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(0, 0, UI_CONTENT_W, HDR_H + 1);

    tft.fillRect(0, 0, UI_CONTENT_W, HDR_H, TFT_BLACK);
    tft.drawFastHLine(0, HDR_H, UI_CONTENT_W, TFT_DARKGREY);

    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setTextDatum(TL_DATUM);
    tft.drawString("Console", 20, 18, 4);

    DisplayUi_draw_gear_icon(GEAR_CX, GEAR_CY);
}

// A spot at one end of the scroll bar: a triangle pointing up (the oldest line) or down (the
// newest). The bottom one is grey while the page follows new output.
static void _draw_spot(bool top, bool dim) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    int y = top ? SPOT_TOP_Y : SPOT_BOTTOM_Y;
    uint32_t fg = dim ? TFT_DARKGREY : TFT_WHITE;
    int cx = BAR_X + BAR_W / 2;
    int cy = y + SPOT_H / 2;
    DisplayUi_Steady steady(BAR_X, y, BAR_W, SPOT_H);

    tft.fillRect(BAR_X, y, BAR_W, SPOT_H, TFT_BLACK);
    tft.drawRect(BAR_X, y, BAR_W, SPOT_H, fg);

    if (top) {
        tft.fillTriangle(cx, cy - 8, cx - 10, cy + 7, cx + 10, cy + 7, fg);
    } else {
        tft.fillTriangle(cx, cy + 8, cx - 10, cy - 7, cx + 10, cy - 7, fg);
    }
}

static void _draw_info(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    char buf[80];
    uint32_t count = ConsoleOut_line_count();
    uint32_t first = ConsoleOut_first_kept_line();

    {
        DisplayUi_Steady steady(INFO_X, 6, GEAR_HIT_X0 - INFO_X - 10, 50);

        tft.fillRect(INFO_X, 6, GEAR_HIT_X0 - INFO_X - 10, 50, TFT_BLACK);
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);

        snprintf(buf, sizeof(buf), "%lu lines kept, %lu us/row   USB: %s   debug messages %s", (unsigned long)(count - first),
                 (unsigned long)_row_us, CallbacksHub_usb() ? "JMRI hub" : "console", CallbacksCan_trace_on() ? "shown" : "hidden");
        tft.drawString(buf, INFO_X, 10, 2);

        if (CallbacksHub_active()) {
            uint32_t out, in, dropped;
            CallbacksHub_counts(&out, &in, &dropped);
            snprintf(buf, sizeof(buf), "hub: %lu out %lu in %lu lost", (unsigned long)out, (unsigned long)in, (unsigned long)dropped);
            tft.drawString(buf, INFO_X, 32, 2);
        }

        tft.setTextColor(TFT_WHITE, TFT_BLACK);
    }

    // The scroll bar's track
    DisplayUi_Steady steady(BAR_X, BAR_Y, BAR_W, BAR_H);
    tft.fillRect(BAR_X, BAR_Y, BAR_W, BAR_H, TFT_BLACK);
    tft.drawRect(BAR_X, BAR_Y, BAR_W, BAR_H, TFT_DARKGREY);

    int y, h;
    _thumb(&y, &h);
    tft.fillRect(BAR_X + 3, y + 2, BAR_W - 6, h - 4, _follow ? TFT_DARKGREY : TFT_LIGHTGREY);
}

// Cuts a line at the text area's width (the font is fixed width; console lines are ASCII).
static void _fit(char *line) {

    if (strlen(line) > TEXT_CHARS) {
        line[TEXT_CHARS] = '\0';
    }
}

static void _draw_row(int r) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    char line[CONSOLE_LINE_LEN + 1];
    uint32_t n = _top + (uint32_t)r;
    int y = TEXT_Y + r * ROW_H;

    uint32_t t0 = micros();

    bool have = ConsoleOut_get_line(n, line, sizeof(line));

    if (!have) {
        line[0] = '\0';
    }
    _fit(line);

    // Opaque, padded to the row's width: the old text is written over in the same pass, with no
    // clear first. The row's top and bottom pixel lines are never drawn on, so stay black.
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setTextDatum(TL_DATUM);
    tft.setTextPadding(TEXT_W);
    tft.drawString(line, TEXT_X, y + 1, TEXT_FONT);
    tft.setTextPadding(0);

    _row_line[r] = n;
    _row_had[r] = have;
    _row_us = micros() - t0;
}

// ---- The page ------------------------------------------------------------------------------

static void _enter(void) {

    for (int r = 0; r < ROWS; r++) {
        _row_line[r] = NO_LINE;
        _row_had[r] = false;
    }

    _dirty_header = true;
    _drawn_follow = -1;
    _info_count = NO_LINE;

    if (DisplayUi_repainting()) {
        _last_info_ms = millis() - INFO_REDRAW_MS;   // for a browser (Phase 20a): the counts at once, a drag goes on
    } else {
        _drag = DRAG_NONE;
        _entered_ms = millis();
    }

    _shown_top = NO_LINE;
    _first_pass = true;
}

static void _run(void) {

    if (_follow) {

        // New output moves the view: not more often than FOLLOW_REDRAW_MS.
        if (millis() - _last_follow_ms >= FOLLOW_REDRAW_MS) {
            _top = _max_top();
            _last_follow_ms = millis();
        }

    } else {
        _clamp_top();   // lines dropping off the far end move the view with them
    }

    if (_dirty_header) {
        _draw_header();
        _draw_spot(true, false);
        _dirty_header = false;
        _info_count = NO_LINE;
    }

    if (_drawn_follow != (int8_t)_follow) {
        _draw_spot(false, _follow);
        _drawn_follow = (int8_t)_follow;
        _info_count = NO_LINE;
    }

    // The view moved by fewer rows than the page holds: move the rows already on screen in the
    // display's hardware, and with them what each row knows it shows. The rows the move uncovers
    // are drawn below.
    if (_shown_top != NO_LINE && _top != _shown_top) {

        long d = (long)_top - (long)_shown_top;

        if (d > -ROWS && d < ROWS) {

            DisplayUi_tft().scrollRect(TEXT_X, TEXT_Y, TEXT_W, ROWS * ROW_H, 0, (int32_t)(-d * ROW_H), TFT_BLACK);

            if (d > 0) {
                for (int r = 0; r < ROWS; r++) {
                    bool kept = r + d < ROWS;
                    _row_line[r] = kept ? _row_line[r + d] : NO_LINE;
                    _row_had[r]  = kept ? _row_had[r + d]  : false;
                }
            } else {
                for (int r = ROWS - 1; r >= 0; r--) {
                    bool kept = r + d >= 0;
                    _row_line[r] = kept ? _row_line[r + d] : NO_LINE;
                    _row_had[r]  = kept ? _row_had[r + d]  : false;
                }
            }
        }
    }
    _shown_top = _top;

    // Rows that show the wrong line, or a line that has arrived since: until the budget is spent
    // (every row on the first pass after enter(), which draws on the screen not yet shown).
    uint32_t count = ConsoleOut_line_count();
    uint32_t t0 = micros();

    for (int r = 0; r < ROWS; r++) {

        uint32_t n = _top + (uint32_t)r;

        if (_row_line[r] != n || (!_row_had[r] && n < count)) {

            _draw_row(r);

            if (!_first_pass && micros() - t0 >= DRAW_BUDGET_US) {
                break;
            }
        }
    }

    _first_pass = false;

    // The scroll bar and the counts: when they change, at most every INFO_REDRAW_MS.
    bool info_changed = (count != _info_count) || (_top != _info_top) || CallbacksHub_active();

    if (info_changed && (millis() - _last_info_ms) >= INFO_REDRAW_MS) {
        _draw_info();
        _info_count = count;
        _info_top = _top;
        _last_info_ms = millis();
    }
}

static void _touch(int x, int y) {

    _drag = DRAG_NONE;

    if (y < HDR_H) {

        // The gear: the Settings page. Not in the first moments on this page, so the tap that
        // closed Settings (its cross is in the same place) cannot open it again.
        if (x >= GEAR_HIT_X0 && millis() - _entered_ms >= GEAR_DEBOUNCE_MS) {
            DisplayUi_open(&PageSettings);
        }
        return;
    }

    if (x >= BAR_HIT_X0) {

        if (y < SPOT_TOP_Y + SPOT_H) {
            _scroll_to(ConsoleOut_first_kept_line());           // the oldest line kept
            return;
        }

        if (y >= SPOT_BOTTOM_Y) {
            _follow = true;                                    // the newest, and follow
            _top = _max_top();
            return;
        }

        int ty, th;
        _thumb(&ty, &th);

        if (y < ty) {
            _scroll_to(_top > ROWS ? _top - ROWS : 0);          // page up
        } else if (y >= ty + th) {
            _scroll_to(_top + ROWS);                           // page down
        } else {
            _drag = DRAG_THUMB;
            _drag_start_y = y;
            _drag_start_top = _top;
        }
        return;
    }

    _drag = DRAG_TEXT;
    _drag_start_y = y;
    _drag_start_top = _top;
}

static void _drag_to(int x, int y) {

    (void)x;

    int dy = y - _drag_start_y;

    if (_drag == DRAG_TEXT) {

        // The text moves with the finger: dragging down shows older lines.
        long top = (long)_drag_start_top - (long)(dy / ROW_H);
        _scroll_to(top < 0 ? 0 : (uint32_t)top);

    } else if (_drag == DRAG_THUMB) {

        uint32_t first = ConsoleOut_first_kept_line();
        uint32_t total = ConsoleOut_line_count() - first;

        if (total > ROWS) {
            int ty, th;
            _thumb(&ty, &th);
            long travel = BAR_H - th;
            long lines = travel > 0 ? (long)dy * (long)(total - ROWS) / travel : 0;
            long top = (long)_drag_start_top + lines;
            _scroll_to(top < 0 ? 0 : (uint32_t)top);
        }
    }
}

static void _release(void) {

    _drag = DRAG_NONE;
}

const ui_page_t PageConsole = { "Console", _enter, _run, _touch, _drag_to, _release };

#endif /* STATUS_DISPLAY_ENABLED */
