/*
 * display_ui.h -- what the status display's pages share (Phase 12, screen navigation).
 *
 * StatusDisplay.cpp owns the display and the touch controller: it initializes both, polls
 * touch, draws the page bar along the bottom of the screen and runs the page that is showing.
 * A page is a ui_page_t below, in a file of its own in this folder:
 *   - enter(): draw the page from scratch into the content area, which the shell has just
 *     cleared. Forget any cached "last drawn" values, so run() redraws everything once. It is also
 *     called on a page already in use when a browser needs the whole screen: see
 *     DisplayUi_repainting().
 *   - run(): called every loop() pass while the page is showing. Redraw only what changed.
 *   - touch(x, y): a touch-down in the content area (one call per tap, not per sample).
 *   - drag(x, y): optional (NULL if the page has none). Called on every touch poll (50 ms)
 *     while the finger that touched down in the content area stays down, with where it is
 *     now -- for a slider. Not called for the touch-down itself.
 *   - release(): optional (NULL if the page has none). Called once when that finger lifts --
 *     for a button that acts only while held (a momentary function). The shell counts a lift
 *     only after TOUCH_RELEASE_POLLS polls without a touch, so a flicker in the sensor does not
 *     end a hold.
 *
 * The rules StatusDisplay.cpp's header comment gives hold for every page:
 *   - Core 0 only;
 *   - nothing is drawn from an event callback (LCC, DCC), only from enter(), run(), touch() and
 *     drag(), which the shell calls from StatusDisplay_run();
 *   - they are only called while the display may use its buses, never
 *     while the programming track is measuring an ACK (callbacks_cv_activity.h).
 *
 * Not vendored; CommandStation's own application code.
 */

#ifndef __DISPLAY_UI__
#define __DISPLAY_UI__

#include "../../BoardSettings.h"

#if defined(STATUS_DISPLAY_ENABLED)

#include <RPiPico-RA8876.h>

#include "screen_mirror.h"

// The screen: HRES x VRES (BoardSettings.h, 1024 x 600). The page bar takes the bottom
// UI_BAR_H pixels; a page draws only above it.
#define UI_BAR_H         64
#define UI_CONTENT_W     HRES
#define UI_CONTENT_H     (VRES - UI_BAR_H)

typedef struct {

    const char *tab_label;          // what the page bar shows
    void (*enter)(void);
    void (*run)(void);
    void (*touch)(int x, int y);
    void (*drag)(int x, int y);
    void (*release)(void);

} ui_page_t;

// What the pages draw with (Phase 20a): the display library's calls they use, and only those. Each
// goes to the panel and, while a browser is watching, into the ring (screen_mirror.h). So a page
// that uses another call does not compile until it is added here and in web/index.html, and the
// browser's copy cannot silently miss one. StatusDisplay.cpp keeps the library's object for what
// is not drawing: init(), setRotation(), panelFound() and so on.
//
// With no panel (a headless station, Phase 20c) nothing goes to the library's drawing: a call only
// goes into the ring. So no panel call is made, by construction. What is left of the library is RAM
// only: the text settings, and textWidth() and fontHeight(), which read font tables.
class DisplayUi_Canvas {

  public:

    explicit DisplayUi_Canvas(RPiPico_RA8876 &panel) : _panel(panel) {}

    // StatusDisplay_setup(), once a panel has answered: the calls go to it from then on.
    void attach(void) {

        _attached = true;
    }

    void setTextColor(uint16_t fg, uint16_t bg) {

        _fg = fg;
        _bg = bg;
        _panel.setTextColor(fg, bg);
    }

    void setTextDatum(uint8_t datum) {

        _datum = datum;
        _panel.setTextDatum(datum);
    }

    void setTextPadding(uint16_t width) {

        _padding = width;
        _panel.setTextPadding(width);
    }

    int16_t textWidth(const char *text, uint8_t font) {

        return _panel.textWidth(text, font);
    }

    int16_t drawString(const char *text, int32_t x, int32_t y, uint8_t font) {

        if (ScreenMirror_on()) {
            ScreenMirror_text(text, x, y, _panel.textWidth(text, font), _panel.fontHeight(font), font, _fg, _bg, _datum, _padding);
        }

        // No page uses what it returns; without a panel, the text's width, as the library's would be.
        return _attached ? _panel.drawString(text, x, y, font) : _panel.textWidth(text, font);
    }

    void fillRect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {

        if (_attached) _panel.fillRect(x, y, w, h, color);
        _mirror(SCREEN_FILL_RECT, x, y, w, h, color);
    }

    void drawRect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {

        if (_attached) _panel.drawRect(x, y, w, h, color);
        _mirror(SCREEN_DRAW_RECT, x, y, w, h, color);
    }

    void drawFastHLine(int32_t x, int32_t y, int32_t w, uint32_t color) {

        if (_attached) _panel.drawFastHLine(x, y, w, color);
        _mirror(SCREEN_HLINE, x, y, w, color);
    }

    void fillTriangle(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t x3, int32_t y3, uint32_t color) {

        if (_attached) _panel.fillTriangle(x1, y1, x2, y2, x3, y3, color);
        _mirror(SCREEN_TRIANGLE, x1, y1, x2, y2, x3, y3, color);
    }

    void fillSmoothCircle(int32_t x, int32_t y, int32_t r, uint32_t color, uint32_t bg) {

        if (_attached) _panel.fillSmoothCircle(x, y, r, color, bg);
        _mirror(SCREEN_CIRCLE, x, y, r, color);
    }

    void drawSmoothArc(int32_t x, int32_t y, int32_t r, int32_t ir, uint32_t start, uint32_t end, uint32_t fg, uint32_t bg, bool round_ends) {

        if (_attached) _panel.drawSmoothArc(x, y, r, ir, start, end, fg, bg, round_ends);
        _mirror(SCREEN_ARC, x, y, r, ir, start, end, fg, round_ends);
    }

    void drawWideLine(float ax, float ay, float bx, float by, float width, uint32_t fg, uint32_t bg) {

        if (_attached) _panel.drawWideLine(ax, ay, bx, by, width, fg, bg);
        _mirror(SCREEN_WIDE_LINE, (int32_t)ax, (int32_t)ay, (int32_t)bx, (int32_t)by, (int32_t)width, fg);
    }

    bool scrollRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t dx, int32_t dy, int32_t fill_color) {

        _mirror(SCREEN_SCROLL, x, y, w, h, dx, dy, fill_color, fill_color >= 0);
        return _attached ? _panel.scrollRect(x, y, w, h, dx, dy, fill_color) : true;
    }

    void setDrawPage(uint8_t page) {

        if (_attached) _panel.setDrawPage(page);
        _mirror(SCREEN_DRAW_PAGE, page);
    }

    void showPage(uint8_t page) {

        if (_attached) _panel.showPage(page);
        _mirror(SCREEN_SHOW_PAGE, page);
    }

    void beginComposite(int32_t x, int32_t y, int32_t w, int32_t h) {

        if (_attached) _panel.beginComposite(x, y, w, h);
        _mirror(SCREEN_COMPOSITE_BEGIN, x, y, w, h, 1);
    }

    void endComposite(void) {

        if (_attached) _panel.endComposite();
        _mirror(SCREEN_COMPOSITE_END);
    }

  private:

    template <typename... Args>
    static void _mirror(uint8_t command, Args... args) {

        if (ScreenMirror_on()) {
            const uint16_t list[sizeof...(args) + 1] = { (uint16_t)args... };
            ScreenMirror_add(command, list, (uint8_t)sizeof...(args));
        }
    }

    RPiPico_RA8876 &_panel;
    bool     _attached = false;              // a panel answered (StatusDisplay_setup())
    uint16_t _fg = TFT_WHITE;
    uint16_t _bg = TFT_BLACK;
    uint8_t  _datum = TL_DATUM;
    uint16_t _padding = 0;
};

// The display, for the pages to draw with. Only valid once StatusDisplay_setup() has run, and
// only ever used from the page functions above.
extern DisplayUi_Canvas &DisplayUi_tft(void);

// True during a page's enter() and run() when the shell is drawing the page again for a browser
// (Phase 20a) rather than opening it. The person at the panel is mid-use, so enter() must not close
// what is open or reset what a finger is doing: it keeps its state and draws what is open again.
extern bool DisplayUi_repainting(void);

// A page opened from a button on a tab's page instead of from the page bar (2026-10-05): Settings
// from the Console page's gear, Locomotives from the Throttle page's locomotive, the accessory
// keypad from the Turnouts page's [Keypad] (Phase 19a), Boosters from the Status page's [Boosters]
// (Phase 16). The tab it was
// opened from stays highlighted; a tap on any tab (that one too) leaves it, and so does
// DisplayUi_close(). Both take effect on the next StatusDisplay_run() pass, which calls the page's
// enter() as for a tab. Until the finger that opened it lifts, the new page gets no drag or release.
extern void DisplayUi_open(const ui_page_t *page);
extern void DisplayUi_close(void);

// The round icon buttons in the top right corners (the Throttle page's power button set the
// pattern): a filled circle of radius ICON_R. Each page draws its own symbol on it.
#define ICON_R           28
#define ICON_CY          34

// A gear (Settings), a locomotive (Locomotives) and a cross (close), in white on a navy circle.
extern void DisplayUi_draw_gear_icon(int cx, int cy);
extern void DisplayUi_draw_loco_icon(int cx, int cy);
extern void DisplayUi_draw_close_icon(int cx, int cy);

// A dialog over the page: a framed box with a title, up to two lines of explanation and [Yes] [No].
// The page draws it and checks taps with DisplayUi_dialog_hit(): 1 = Yes, 0 = No, -1 = neither.
extern void DisplayUi_draw_dialog(const char *title, const char *line1, const char *line2, uint32_t yes_color);
extern int DisplayUi_dialog_hit(int x, int y);

// The on-screen keyboard (page_keyboard.cpp, Phase 17a; two fields since 17c): a page that edits up
// to DISPLAYUI_FORM_FIELDS lines of printable ASCII and hands them back together. Call it from a
// page's touch(); it opens over that page (DisplayUi_open()). Each field:
//   - label: shown above it; hint: one line under the fields while it is selected (drawn red after
//     a refused OK);
//   - text: the starting text; max_len: at most this many characters (DISPLAYUI_TEXT_MAX at most);
//   - min_len: OK refuses a text shorter than this, except an empty one (a WiFi password: 8, or
//     none for an open network); 0 accepts any;
//   - password: the text shows as '*' until [Show] is tapped.
// A tap on a field selects it for the keys. OK checks every field (selecting the first one refused)
// and calls done(texts) with all of them; Cancel does not; either way the keyboard then opens `back`
// again. A tap on the page bar leaves it like any opened page, without calling done().
#define DISPLAYUI_TEXT_MAX     63
#define DISPLAYUI_FORM_FIELDS  2

typedef struct {

    const char *label;
    const char *hint;
    const char *text;
    uint8_t min_len;
    uint8_t max_len;
    bool password;

} DisplayUi_text_field_t;

typedef void (*DisplayUi_form_done_t)(const char *const texts[]);
extern void DisplayUi_keyboard_form(const char *title, const DisplayUi_text_field_t *fields, uint8_t count,
                                    DisplayUi_form_done_t done, const ui_page_t *back);

// The same with one field (17a's form), handing back its one text.
typedef void (*DisplayUi_text_done_t)(const char *text);
extern void DisplayUi_keyboard(const char *title, const char *hint, const char *text, uint8_t min_len, uint8_t max_len,
                               bool password, DisplayUi_text_done_t done, const ui_page_t *back);

// The text color for text drawn on a button, which has one background: its own fill (the user,
// 2026-10-05). On a colored button use white text. From 2026-10-05 to 2026-10-08 font 2 was drawn
// without its background box, because TFT_eSPI_RA8876 drew that box in another color than the
// button's fill (it sent that path's pixels with their bytes swapped). RPiPico-RA8876 draws it in
// the color given, so every font has its box again; `font` is kept for the callers.
static inline void DisplayUi_button_text_color(uint16_t fg, uint16_t bg, uint8_t font) {

    (void)font;
    DisplayUi_tft().setTextColor(fg, bg);
}

// While one of these is in scope, drawing goes to an off-screen copy of its rectangle, and the
// result is copied onto the screen in one step when it goes out of scope (the display library's
// beginComposite()/endComposite(); 2026-10-08, the user: no blink between clearing an area and
// drawing the new contents on it). Rules:
//   - everything drawn in its scope must lie inside the rectangle: anything outside is lost;
//   - nested ones do nothing (the outermost one's rectangle must cover theirs);
//   - enabled = false: does nothing.
class DisplayUi_Steady {

  public:

    DisplayUi_Steady(int x, int y, int w, int h, bool enabled = true) : _counted(enabled) {

        if (_counted && _depth++ == 0) {
            DisplayUi_tft().beginComposite(x, y, w, h);
        }
    }

    ~DisplayUi_Steady() {

        if (_counted && --_depth == 0) {
            DisplayUi_tft().endComposite();
        }
    }

    DisplayUi_Steady(const DisplayUi_Steady &) = delete;
    DisplayUi_Steady &operator=(const DisplayUi_Steady &) = delete;

  private:

    bool _counted;
    static inline uint8_t _depth = 0;
};

extern const ui_page_t PageStatus;      // page_status.cpp
extern const ui_page_t PageThrottle;    // page_throttle.cpp (Phase 12)
extern const ui_page_t PageProgram;     // page_program.cpp (Phase 13)
extern const ui_page_t PageConsole;     // page_console.cpp (Phase 14)
extern const ui_page_t PageTurnouts;    // page_turnouts.cpp (Phase 15c)
extern const ui_page_t PageSettings;    // page_settings.cpp (2026-10-05), from the Console page
extern const ui_page_t PageLocos;       // page_locos.cpp (2026-10-05), from the Throttle page
extern const ui_page_t PageAccyKeypad;  // page_accy_keypad.cpp (Phase 19a), from the Turnouts page
extern const ui_page_t PageAccyEdit;    // page_accy_edit.cpp (Phase 19c), from the Turnouts page's Station view
extern const ui_page_t PageBoosters;    // page_boosters.cpp (Phase 16), from the Status page's [Boosters]

// Opens the Accessory Map's line editor on this line (0..63), as it is stored.
extern void PageAccyEdit_open(uint8_t line);

// The Console page shows the newest output the next time it is entered (the Settings page, after
// running a command).
extern void PageConsole_follow(void);

#endif /* STATUS_DISPLAY_ENABLED */

#endif /* __DISPLAY_UI__ */
