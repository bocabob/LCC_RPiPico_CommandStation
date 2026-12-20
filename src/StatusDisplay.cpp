/*
 * StatusDisplay.cpp -- Phase 7 status display. See StatusDisplay.h for scope and the gating
 * flag, and work_plan.md's Phase 7 section for the full research trail this is built from.
 *
 * Hardware: RA8876/LT7381 over SPI1 (the user's RPiPico-RA8876 library, since 2026-10-08;
 * TFT_eSPI_RA8876 before), BBCapTouch capacitive touch over I2C0 (Wire, not Wire1 -- that's the
 * EEPROM). Wired the same way Turntable's Combo A does it (its own NodeConfig.h/
 * UserInterface.cpp), not guessed:
 *   - The library takes the pins and the SPI port (BoardSettings.h's DISPLAY_*) in its
 *     constructor and sets up the port and pins itself in tft.init(); the sketch no longer
 *     remaps SPI1 first. Nothing else may use SPI1: the library drives it directly.
 *   - The library's own messages (init result, problems) go to Console, not Serial
 *     (tft.setLogOutput()), so none reach a JMRI hub on USB.
 *   - Headless (2026-10-02, the user): a station built or running without its display works as
 *     a bare node -- LCC, JMRI, the CDI, the hub and the console all work. tft.init() gives up
 *     after 3 s when no panel answers and reports it through tft.panelFound(). Then nothing else
 *     here touches the display or the touch controller, and StatusDisplay_run() does nothing --
 *     except, on a Pico 2 W build (Phase 20c), run the pages for a browser while one watches
 *     (_headless below), drawing into the browser's ring alone.
 *     STATUS_DISPLAY_ENABLED (BoardSettings.h) still compiles the display out entirely.
 *   - TOUCH_RST and DISPLAY_RST share gp14 on this board. tp.init()'s chip-auto-detection
 *     toggles that pin with real reset pulses while probing for the touch controller type,
 *     which also resets the RA8876/LT7381 back to power-on defaults -- invisibly: every draw
 *     call afterward still succeeds, it just never reaches the screen. Keyed on the pins being
 *     shared, not the display library, as in Turntable's actual setupDisplay(). Fix: re-run
 *     tft.init()+setRotation() right after tp.init(), before any drawing.
 *
 * Pages (Phase 12, 2026-09-26): this file is the shell. It owns the display and the touch
 * controller, draws the page bar along the bottom (src/display/display_ui.h), and runs whichever
 * page is showing: Status (the Phase 7 screen, src/display/page_status.cpp), Throttle and
 * Program. A touch-down in the page bar switches pages; one above it goes to the page. More
 * pages are opened from a button on another page rather than from the page bar (2026-10-05,
 * DisplayUi_open() in display_ui.h): Settings, Locomotives and the accessory keypad. The
 * shell only reports touch-down EDGES (one per tap); a control that must not fire twice from
 * contact chatter, like the Status page's power button, adds its own time debounce.
 *
 * Redraw strategy: never draw from an event callback; StatusDisplay_run() runs once per loop()
 * pass and the page redraws only what changed since its last pass (each page caches what it
 * last drew). The same idea as Turntable's markTrackDirty()/updateDisplay(), scaled down.
 *
 * A browser can watch (Phase 20a, src/display/screen_mirror.h): pages draw through DisplayUi_Canvas,
 * which also records what they draw. One that joins, or falls behind, needs the whole page, so
 * _repaint() draws it again out of sight, keeping everything a person at the panel is in the middle of.
 * And with the Web Screen setting View and Touch, a browser can touch (Phase 20b): its finger comes
 * from screen_mirror.h and goes through the same touch-down, drag and lift as the panel's, one finger
 * at a time, the panel's first. The pages cannot tell the two apart.
 *
 * Not vendored/protected; this is CommandStation's own application code (patterned on
 * LCC_RPiPico_Turntable's UserInterface.cpp -- see StatusDisplay.h).
 */

#include "StatusDisplay.h"
#include "console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#include "../BoardSettings.h"

#if defined(STATUS_DISPLAY_ENABLED)

#include "Arduino.h"

#include <RPiPico-RA8876.h>
#include "application_drivers/my_bb_captouch.h"

#include "application_callbacks/callbacks_cv_activity.h"
#include "display/display_ui.h"

static RPiPico_RA8876   _panel(DISPLAY_CS, DISPLAY_RST, DISPLAY_SDO, DISPLAY_SCK, DISPLAY_SDI, DISPLAY_SPI_PORT);
static DisplayUi_Canvas tft(_panel);
static BBCapTouch     tp;
static TOUCHINFO      ti;

static bool _displayOK = false;

// No panel answered, on a Pico 2 W build (Phase 20c): the pages still run, with no panel and no
// touch controller, but only while a browser's Screen tab is asking (ScreenMirror_on()). They draw
// into the ring alone (DisplayUi_Canvas makes no panel call without one attached) and take only a
// browser's finger. With no request for 3 s the ring stops recording and the pages stop with it, as a
// headless station's always did; the next browser starts over, and _repaint() draws the page again.
static bool _headless = false;

DisplayUi_Canvas &DisplayUi_tft(void) {

    return tft;
}

// ---- Pages and the page bar ------------------------------------------------------------------

// In page bar order, left to right.
static const ui_page_t *const _pages[] = { &PageStatus, &PageThrottle, &PageTurnouts, &PageProgram, &PageConsole };

#define PAGE_COUNT        (sizeof(_pages) / sizeof(_pages[0]))
#define TAB_W             (HRES / PAGE_COUNT)
#define BAR_Y             (VRES - UI_BAR_H)

static uint8_t _page = 0;             // the page bar's page showing (or the one _sub was opened from)
static int8_t  _page_requested = 0;   // the page to show next; set by a tap on the page bar

// A page opened from a button (display_ui.h, DisplayUi_open()), or NULL.
static const ui_page_t *_sub = NULL;
static const ui_page_t *_sub_requested = NULL;

// The finger that is down touched down in the content area, on the page showing now. Cleared by a
// page change, so the page opened by a tap does not get that finger's drag or release.
static bool _dragging = false;

static const ui_page_t *_showing(void) {

    return _sub ? _sub : _pages[_page];
}

void DisplayUi_open(const ui_page_t *page) {

    _sub_requested = page;
}

void DisplayUi_close(void) {

    _sub_requested = NULL;
}

// The touch controller used to be read on every loop() pass. Every 50 ms is plenty for a finger.
#define TOUCH_POLL_MS       50

// A finger counts as lifted after this many polls in a row without a touch (100 ms). One poll
// was enough before momentary functions (2026-09-26): a single sample without a touch in the
// middle of a hold would have ended it.
#define TOUCH_RELEASE_POLLS 2

// A touch that arrived while the display was kept off its buses is handed to the page when the
// display resumes, unless it is older than this. A Read all's CV takes 1-3 s; JMRI's back-to-back
// reads can keep the display off for a minute, and a tap that old would only surprise.
#define TOUCH_HELD_MAX_MS   5000

static void _draw_page_bar(void) {

    DisplayUi_Steady steady(0, BAR_Y, HRES, UI_BAR_H);
    tft.fillRect(0, BAR_Y, HRES, UI_BAR_H, TFT_BLACK);
    tft.drawFastHLine(0, BAR_Y, HRES, TFT_DARKGREY);

    tft.setTextDatum(MC_DATUM);

    for (uint8_t i = 0; i < PAGE_COUNT; i++) {

        int16_t x = (int16_t)(i * TAB_W);
        bool active = (i == _page);
        uint32_t bg = active ? TFT_NAVY : TFT_BLACK;

        tft.fillRect(x + 4, BAR_Y + 6, TAB_W - 8, UI_BAR_H - 10, bg);
        tft.drawRect(x + 4, BAR_Y + 6, TAB_W - 8, UI_BAR_H - 10, active ? TFT_WHITE : TFT_DARKGREY);

        tft.setTextColor(active ? TFT_WHITE : TFT_LIGHTGREY, bg);
        tft.drawString(_pages[i]->tab_label, x + TAB_W / 2, BAR_Y + 6 + (UI_BAR_H - 10) / 2, 4);
    }

    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

// The display holds several whole screens ("pages" of its memory). One is shown and drawn on;
// a page change is drawn on the other, out of sight, and then shown in one step (2026-10-08, the
// user: page changes without the screen visibly clearing and filling in).
static uint8_t _front = 0;

static bool _repainting = false;

bool DisplayUi_repainting(void) {

    return _repainting;
}

// Draws the page from scratch on the hidden screen, then shows it. The page's enter() and first
// run() (which draws everything once after enter()) both happen before the switch, so the page
// appears complete.
static void _draw_whole_page(bool repaint) {

    ScreenMirror_page_begin(repaint);

    uint8_t back = _front ^ 1;
    tft.setDrawPage(back);

    tft.fillRect(0, 0, UI_CONTENT_W, UI_CONTENT_H, TFT_BLACK);
    _draw_page_bar();

    _showing()->enter();
    _showing()->run();

    tft.showPage(back);
    _front = back;          // later drawing goes to the screen now shown

    ScreenMirror_page_end(_showing()->tab_label);
}

// The requested page.
static void _show_page(uint8_t page) {

    _page = page;
    _sub = _sub_requested;
    _dragging = false;

    _draw_whole_page(false);
}

// The page showing, again, for a browser (Phase 20a). Not _show_page(): a finger holding a momentary
// function must still get its release(), so _dragging stays, and DisplayUi_repainting() tells the
// page's enter() to keep what is open.
static void _repaint(void) {

    _repainting = true;
    _draw_whole_page(true);
    _repainting = false;
}

// ---- Shared drawing ------------------------------------------------------------------------

void DisplayUi_draw_gear_icon(int cx, int cy) {

    DisplayUi_Steady steady(cx - ICON_R - 2, cy - ICON_R - 2, 2 * ICON_R + 4, 2 * ICON_R + 4);
    tft.fillRect(cx - ICON_R - 2, cy - ICON_R - 2, 2 * ICON_R + 4, 2 * ICON_R + 4, TFT_BLACK);
    tft.fillSmoothCircle(cx, cy, ICON_R, TFT_NAVY, TFT_BLACK);

    // Eight teeth, a ring and a hole.
    static const int8_t tooth[8][2] = { {0, -19}, {13, -13}, {19, 0}, {13, 13}, {0, 19}, {-13, 13}, {-19, 0}, {-13, -13} };

    for (int i = 0; i < 8; i++) {
        tft.drawWideLine(cx, cy, cx + tooth[i][0], cy + tooth[i][1], 7, TFT_WHITE, TFT_NAVY);
    }

    tft.fillSmoothCircle(cx, cy, 14, TFT_WHITE, TFT_NAVY);
    tft.fillSmoothCircle(cx, cy, 6, TFT_NAVY, TFT_WHITE);
}

void DisplayUi_draw_loco_icon(int cx, int cy) {

    DisplayUi_Steady steady(cx - ICON_R - 2, cy - ICON_R - 2, 2 * ICON_R + 4, 2 * ICON_R + 4);
    tft.fillRect(cx - ICON_R - 2, cy - ICON_R - 2, 2 * ICON_R + 4, 2 * ICON_R + 4, TFT_BLACK);
    tft.fillSmoothCircle(cx, cy, ICON_R, TFT_NAVY, TFT_BLACK);

    // A steam locomotive facing left: boiler, cab, chimney, three wheels, the rail.
    tft.fillRect(cx - 17, cy - 6, 24, 12, TFT_WHITE);         // boiler
    tft.fillRect(cx + 5, cy - 14, 12, 20, TFT_WHITE);         // cab
    tft.fillRect(cx + 3, cy - 16, 16, 3, TFT_WHITE);          // cab roof
    tft.fillRect(cx - 14, cy - 13, 5, 8, TFT_WHITE);          // chimney
    tft.fillRect(cx + 8, cy - 11, 6, 6, TFT_NAVY);            // cab window

    tft.fillSmoothCircle(cx - 11, cy + 10, 4, TFT_WHITE, TFT_NAVY);
    tft.fillSmoothCircle(cx - 1, cy + 10, 4, TFT_WHITE, TFT_NAVY);
    tft.fillSmoothCircle(cx + 11, cy + 10, 4, TFT_WHITE, TFT_NAVY);
    tft.drawFastHLine(cx - 20, cy + 16, 40, TFT_WHITE);
}

void DisplayUi_draw_close_icon(int cx, int cy) {

    DisplayUi_Steady steady(cx - ICON_R - 2, cy - ICON_R - 2, 2 * ICON_R + 4, 2 * ICON_R + 4);
    tft.fillRect(cx - ICON_R - 2, cy - ICON_R - 2, 2 * ICON_R + 4, 2 * ICON_R + 4, TFT_BLACK);
    tft.fillSmoothCircle(cx, cy, ICON_R, TFT_NAVY, TFT_BLACK);
    tft.drawWideLine(cx - 11, cy - 11, cx + 11, cy + 11, 5, TFT_WHITE, TFT_NAVY);
    tft.drawWideLine(cx - 11, cy + 11, cx + 11, cy - 11, 5, TFT_WHITE, TFT_NAVY);
}

#define DLG_X       212
#define DLG_Y       110
#define DLG_W       600
#define DLG_H       320
#define DLG_BTN_W   200
#define DLG_BTN_H   70
#define DLG_BTN_Y   (DLG_Y + DLG_H - DLG_BTN_H - 30)
#define DLG_YES_X   (DLG_X + 70)
#define DLG_NO_X    (DLG_X + DLG_W - 70 - DLG_BTN_W)

void DisplayUi_draw_dialog(const char *title, const char *line1, const char *line2, uint32_t yes_color) {

    DisplayUi_Steady steady(DLG_X, DLG_Y, DLG_W, DLG_H);
    tft.fillRect(DLG_X, DLG_Y, DLG_W, DLG_H, TFT_BLACK);
    tft.drawRect(DLG_X, DLG_Y, DLG_W, DLG_H, TFT_WHITE);
    tft.drawRect(DLG_X + 1, DLG_Y + 1, DLG_W - 2, DLG_H - 2, TFT_WHITE);

    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString(title, DLG_X + DLG_W / 2, DLG_Y + 30, 4);

    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    if (line1) {
        tft.drawString(line1, DLG_X + DLG_W / 2, DLG_Y + 85, 2);
    }
    if (line2) {
        tft.drawString(line2, DLG_X + DLG_W / 2, DLG_Y + 110, 2);
    }

    tft.setTextDatum(MC_DATUM);

    tft.fillRect(DLG_YES_X, DLG_BTN_Y, DLG_BTN_W, DLG_BTN_H, yes_color);
    tft.drawRect(DLG_YES_X, DLG_BTN_Y, DLG_BTN_W, DLG_BTN_H, TFT_WHITE);
    tft.setTextColor(TFT_WHITE, yes_color);
    tft.drawString("Yes", DLG_YES_X + DLG_BTN_W / 2, DLG_BTN_Y + DLG_BTN_H / 2, 4);

    tft.fillRect(DLG_NO_X, DLG_BTN_Y, DLG_BTN_W, DLG_BTN_H, TFT_BLACK);
    tft.drawRect(DLG_NO_X, DLG_BTN_Y, DLG_BTN_W, DLG_BTN_H, TFT_WHITE);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString("No", DLG_NO_X + DLG_BTN_W / 2, DLG_BTN_Y + DLG_BTN_H / 2, 4);

    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

int DisplayUi_dialog_hit(int x, int y) {

    if (y < DLG_BTN_Y || y >= DLG_BTN_Y + DLG_BTN_H) {
        return -1;
    }

    if (x >= DLG_YES_X && x < DLG_YES_X + DLG_BTN_W) {
        return 1;
    }

    if (x >= DLG_NO_X && x < DLG_NO_X + DLG_BTN_W) {
        return 0;
    }

    return -1;
}

// ---- Setup ---------------------------------------------------------------------------------

void StatusDisplay_setup(void) {

    // The library sets up SPI1 and its pins itself (see this file's header comment)
    _panel.setLogOutput(&Console);

    Console.println(F("StatusDisplay: initializing display..."));
    _panel.init();

    if (!_panel.panelFound()) {

        // Headless: no panel answered within the library's time limit (see this file's header).
#if defined(CS_SCREEN_MIRROR)
        _headless = true;                    // Phase 20c: the pages, for a browser (see _headless)
        ScreenMirror_begin(false);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
        tft.setTextDatum(TL_DATUM);
        Console.println(F("StatusDisplay: no display found -- running headless (LCC, JMRI, the CDI and the console work as usual;"));
        Console.println(F("               the web page's Screen tab shows the display's pages, run while a browser watches)"));
#else
        Console.println(F("StatusDisplay: no display found -- running headless (LCC, JMRI, the CDI and the console work as usual)"));
#endif
        return;

    }

    _displayOK = true;
    tft.attach();
    ScreenMirror_begin(true);
    _panel.setRotation(ROTATION);

    tp.init(TOUCH_SDA, TOUCH_SCL, TOUCH_RST, TOUCH_INT, 400000, &TOUCH_WIRE);

    // BENCH-CONFIRMED BUG, 2026-09-22: without this call, getSamples() hands back raw sensor
    // coordinates with no relation to the (already-correct) display orientation -- the button's
    // actual touch point landed in the corner diagonally opposite the button drawn on screen,
    // exactly what my_bb_captouch.cpp's own fixSamples() describes for TOUCH_ROTATION 180
    // (x = width-1-x, y = height-1-y) when this setup step is skipped. TOUCH_ROTATION is a
    // property of the touch controller's own mounting, independent of the display's ROTATION
    // (which was already correct) -- setOrientation() is what actually applies it, not the
    // TOUCH_ROTATION #define by itself.
    tp.setOrientation(TOUCH_ROTATION, HRES, VRES);

#if defined(TOUCH_RST) && defined(DISPLAY_RST) && (TOUCH_RST == DISPLAY_RST)
    // tp.init()'s auto-detection reset the display chip too -- see this file's header comment.
    // Nothing has been drawn yet, so there is nothing to lose by re-initializing before the
    // first real draw rather than after it.
    _panel.init();
    _panel.setRotation(ROTATION);
#endif

    _panel.fillScreen(TFT_BLACK);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setTextDatum(TL_DATUM);

    // The first page is drawn by the first StatusDisplay_run(), under the programming track's
    // bus rule like every other draw. init() leaves display page 0 shown and drawn on.
    _page = 0;
    _page_requested = 0;
    _front = 0;

    Console.println(F("StatusDisplay: initialized"));
}

// ---- Touch ---------------------------------------------------------------------------------
// One finger at a time, the panel's or a browser's (Phase 20b, screen_mirror.h), and both go through
// the same touch-down, drag and lift below. The panel's wins: a browser's finger the page is
// following is lifted first, so a momentary function held from a browser ends.

typedef enum { FINGER_NONE, FINGER_PANEL, FINGER_WEB } finger_enum;

static finger_enum _finger = FINGER_NONE;   // whose finger the page follows

// Edge-triggered: once per touch-down, not once per sample while a finger stays down.
static void _finger_down(int x, int y) {

    _dragging = false;

    if (y >= BAR_Y) {

        // A tab. Tapping the page that is showing does nothing, so contact chatter here is harmless.
        // It also leaves a page opened from a button, back to that tab's own page.
        int tab = x / (int)TAB_W;

        if (tab >= 0 && tab < (int)PAGE_COUNT) {
            _page_requested = (int8_t)tab;
            _sub_requested = NULL;
        }

        return;
    }

    _dragging = true;
    _showing()->touch(x, y);
}

// While it stays down, a page with a drag hook (a slider) follows it.
static void _finger_move(int x, int y) {

    if (_dragging && _showing()->drag) {
        _showing()->drag(x, y < BAR_Y ? y : BAR_Y - 1);
    }
}

static void _finger_up(void) {

    if (_dragging && _showing()->release) {
        _showing()->release();
    }

    _dragging = false;
    _finger = FINGER_NONE;
}

// The panel's finger, debounced: held through a missed sample or two.
static bool     _was_touching = false;
static uint8_t  _untouched_polls = 0;
static uint32_t _last_poll_ms = 0;
static bool     _panel_armed = false;       // a poll has seen the glass clear since the display started

// A touch-down seen while the display was off its buses, kept for the next pass that may draw.
static bool     _held_down = false;
static int      _held_x = 0;
static int      _held_y = 0;
static uint32_t _held_ms = 0;

// Reads the panel, at most once per TOUCH_POLL_MS: false when it is not time yet. Then *sample_out
// says whether this reading had a finger, and _was_touching is the finger debounced. I2C only.
static bool _read_panel(bool *sample_out) {

    if (millis() - _last_poll_ms < TOUCH_POLL_MS) {
        return false;
    }
    _last_poll_ms = millis();

    bool sample = _displayOK && tp.getSamples(&ti) && ti.count > 0;   // headless: no touch controller

    // A touch already there when the display starts is not a tap (2026-11-24, int_v1_bringup.md C3-5f).
    // This first poll runs before the first page is drawn. A sample here, whether a stale one from
    // the controller's reset, a hand on the glass or a scope lead lying on it (found on the bench),
    // went to the Status page's power button and switched the main track on at boot. So the panel's
    // samples count only once a poll has seen none: whatever is on the glass at start-up must lift
    // first. A browser's finger is not held back.
    if (!_panel_armed) {
        _panel_armed = !sample;
        sample = false;
    }

    if (sample) {
        _untouched_polls = 0;
        _was_touching = true;
    } else if (_was_touching && ++_untouched_polls >= TOUCH_RELEASE_POLLS) {
        _was_touching = false;
    }

    *sample_out = sample;

    return true;
}

// While the display is kept off its buses (a programming-track operation, and 250 ms after one;
// callbacks_cv_activity.h), the panel is still read, but nothing goes to the page: its touch() and
// release() run at the next pass that may draw. Until 2026-12-18 the panel was not read then either,
// so during the Program page's Read all it was read once per CV, about every 1.5 s, and a tap on
// Stop landed about one time in ten (int_v2_bringup.md B5). A touch-down is kept here; a lift needs
// nothing, since _was_touching carries it.
static void _poll_touch_held(void) {

    bool was = _was_touching;
    bool sample;

    if (!_read_panel(&sample)) {
        return;
    }

    if (!was && _was_touching && !_held_down) {   // it arrives only on a sample: ti is this one
        _held_down = true;
        _held_x = (int)ti.x[0];
        _held_y = (int)ti.y[0];
        _held_ms = millis();
    }
}

static void _poll_touch(void) {

    bool sample = false;
    bool polled = _read_panel(&sample);

    // A touch-down kept while the display was off its buses goes first, at once: the display may
    // be off again from this pass's own run() (a Read all starts its next CV here).
    if (_held_down) {

        _held_down = false;

        if (millis() - _held_ms <= TOUCH_HELD_MAX_MS) {

            ScreenMirror_finger_next(true, NULL);   // no browser's finger is followed meanwhile

            if (_finger != FINGER_NONE) {
                _finger_up();                       // the panel's earlier finger, lifted meanwhile, or a browser's
            }
            _finger = FINGER_PANEL;
            _finger_down(_held_x, _held_y);

            if (!_was_touching) {
                _finger_up();                       // lifted meanwhile: a tap
            }
            return;
        }
    }

    if (!polled) {
        return;
    }

    if (_was_touching) {

        ScreenMirror_finger_next(true, NULL);   // no browser's finger is followed meanwhile

        if (_finger == FINGER_WEB) {
            _finger_up();
        }

        if (_finger != FINGER_PANEL) {
            _finger = FINGER_PANEL;
            _finger_down((int)ti.x[0], (int)ti.y[0]);   // a sample, since _was_touching was false
        } else if (sample) {
            _finger_move((int)ti.x[0], (int)ti.y[0]);
        }
        return;
    }

    if (_finger == FINGER_PANEL) {
        _finger_up();
    }

    // A browser's finger (Phase 20b): one thing it did per poll, so a quick tap is still down for one.
    screen_finger_t event;

    if (ScreenMirror_finger_next(false, &event)) {

        switch (event.what) {

            case SCREEN_FINGER_DOWN:
                if (_finger == FINGER_WEB) {
                    _finger_up();
                }
                _finger = FINGER_WEB;
                _finger_down(event.x, event.y);
                break;

            case SCREEN_FINGER_MOVE:
                if (_finger == FINGER_WEB) {
                    _finger_move(event.x, event.y);
                }
                break;

            default:
                if (_finger == FINGER_WEB) {
                    _finger_up();
                }
                break;
        }

    } else if (_finger == FINGER_WEB && !ScreenMirror_finger_held()) {

        _finger_up();                       // its lift was lost
    }
}

// ---- Run -------------------------------------------------------------------------------------

void StatusDisplay_run(void) {

    static bool _first_run = true;

    // Headless (Phase 20c): the pages run only while a browser is watching.
    if (!_displayOK && !(_headless && ScreenMirror_on())) {
        return;
    }

    // No drawing while the programming track is measuring an ACK (and for a moment after) -- see
    // callbacks_cv_activity.h for the bench evidence. The touch panel is still read (I2C), and a
    // touch kept for the next pass.
    if (!CallbacksCvActivity_display_enter()) {
        _poll_touch_held();
        return;
    }

    _poll_touch();

    if (_first_run || _page_requested != (int8_t)_page || _sub_requested != _sub) {
        _show_page((uint8_t)_page_requested);
        _first_run = false;
    } else if (ScreenMirror_repaint_due()) {
        _repaint();
    }

    _showing()->run();

    CallbacksCvActivity_display_leave();
}

#endif /* STATUS_DISPLAY_ENABLED */
