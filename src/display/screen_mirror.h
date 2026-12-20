/*
 * screen_mirror.h -- the display's output for a browser (Phase 20a, work_plan.md; the user's request,
 * 2026-11-02). A Pico 2 W build only: in a plain Pico 2 build everything here does nothing.
 *
 * A screen is 1.2 MB and the chip has 512 KB of RAM, so the station cannot hold a copy of one, and
 * reading the panel back takes about a second per screen. So a browser is sent what the pages draw,
 * not what the panel shows: DisplayUi_Canvas (display_ui.h) adds each drawing call to the ring here
 * as a short command, the web server hands them out (GET /draw, callbacks_web.*), and the Screen tab
 * of web/index.html replays them on a canvas. No fonts travel: a string carries the box the station
 * worked out for it, with its own font's widths, and the browser fits its own font into that box.
 *
 * The ring holds SCREEN_MIRROR_RING bytes of commands, and the oldest go first. A position in it is
 * a running byte count. Nothing is recorded until a browser asks, and recording stops
 * SCREEN_MIRROR_STOP_MS after the last request. A draw call then costs one check, and the position
 * has moved past everything that was held, so a browser's old position is always seen as too old.
 *
 * A browser with no position, or one the ring no longer holds, starts over: the reply says where to
 * ask from, and the shell draws the page again from scratch (StatusDisplay.cpp's _repaint(), on the
 * hidden screen, so the panel shows no flicker), at most once per SCREEN_MIRROR_REPAINT_MS.
 *
 * GET /draw's reply is a head of SCREEN_MIRROR_HEAD bytes, then whole commands. All numbers are
 * little-endian. web/index.html has the other end of all of this.
 *   head:    bytes 0-3 the position to ask from next; byte 4 flags (SCREEN_FLAG_*); byte 5 zero;
 *            bytes 6-7 the screen's width; bytes 8-9 its height.
 *
 * A browser's finger (Phase 20b, with the Web Screen setting View and Touch) travels with the same
 * requests: GET /draw?since=N&b=B&t=T&f=1&x=X&y=Y. B is the browser (a number the page picks when it
 * loads), T its touch (counted up at each touch-down), f=1 down at X, Y in the screen's pixels, f=0
 * lifted (with no x and y). Each request says the finger's state, not an event, so a request sent
 * again does no harm. The page sends every touch-down and every lift at least once, in order, so a
 * tap quicker than a request still arrives as a down and then a lift.
 *   - One finger is followed at a time. The panel's wins: a browser's finger on the page is lifted
 *     when the panel is touched. Among browsers, the first touch-down keeps the screen until it lifts;
 *     a touch made meanwhile is not followed, even after that, until it lifts and touches again.
 *   - The shell takes one thing the followed finger did per touch poll (every 50 ms), so a tap holds
 *     a momentary button for at least one poll, as at the panel.
 *   - A followed finger with no request for SCREEN_FINGER_DEAD_MS counts as lifted: a momentary
 *     function ends when the tab closes or WiFi drops.
 *   command: byte 0 its length in bytes, this byte included; byte 1 which command
 *            (screen_command_enum); then its 16-bit arguments; SCREEN_TEXT then has the text, with
 *            no terminator.
 *
 * Core 0 only.
 *
 * Not vendored; CommandStation's own application code.
 */

#ifndef __SCREEN_MIRROR__
#define __SCREEN_MIRROR__

#include <stdbool.h>
#include <stdint.h>

#include "../../BoardSettings.h"

#if defined(PICO_CYW43_SUPPORTED) && defined(STATUS_DISPLAY_ENABLED)
#define CS_SCREEN_MIRROR
#endif

#define SCREEN_MIRROR_RING        16384    // a power of 2. `web` shows how much of it gets used
#define SCREEN_MIRROR_STOP_MS     3000
#define SCREEN_MIRROR_REPAINT_MS  2000
#define SCREEN_MIRROR_HEAD        10

#define SCREEN_FLAG_START_OVER    0x01     // the position asked for is not held: the page is being drawn again
#define SCREEN_FLAG_TOUCH         0x02     // (20b) the Web Screen setting allows touch: send the finger
#define SCREEN_FLAG_TAKEN         0x04     // (20b) this browser's finger is not the one followed

#define SCREEN_FINGER_DEAD_MS     500      // (20b) a followed finger with no request this long is lifted
#define SCREEN_FINGER_QUEUE       16       // (20b) what it did, waiting for the shell's touch polls

// What a browser's finger did (20b), for the shell.
typedef enum {

    SCREEN_FINGER_DOWN = 1,
    SCREEN_FINGER_MOVE,
    SCREEN_FINGER_UP

} screen_finger_enum;

typedef struct {

    uint8_t what;               // screen_finger_enum
    int16_t x;                  // DOWN and MOVE: in the screen's pixels
    int16_t y;

} screen_finger_t;

typedef enum {

    SCREEN_FILL_RECT = 1,       // x y w h color
    SCREEN_DRAW_RECT,           // x y w h color
    SCREEN_HLINE,               // x y w color
    SCREEN_TRIANGLE,            // x1 y1 x2 y2 x3 y3 color
    SCREEN_CIRCLE,              // x y r color
    SCREEN_ARC,                 // x y r ir start end color round_ends (degrees, 0 at 6 o'clock, clockwise)
    SCREEN_WIDE_LINE,           // ax ay bx by width color
    SCREEN_SCROLL,              // x y w h dx dy color has_fill
    SCREEN_DRAW_PAGE,           // page
    SCREEN_SHOW_PAGE,           // page
    SCREEN_COMPOSITE_BEGIN,     // x y w h copy_background
    SCREEN_COMPOSITE_END,       //
    SCREEN_TEXT                 // x y w h fg bg font align (0 left, 1 center, 2 right), then the text

} screen_command_enum;

#if defined(CS_SCREEN_MIRROR)

extern bool ScreenMirror_recording;

// Whether a browser is watching, so whether a draw call has anything to add.
static inline bool ScreenMirror_on(void) {

    return ScreenMirror_recording;
}

// One command, while recording.
extern void ScreenMirror_add(uint8_t command, const uint16_t *args, uint8_t count);

// A drawString(), with the text's width and height in the station's font: works out the box from the
// datum as the library does, and adds it, with any padding (fg == bg: no background, as in the library).
extern void ScreenMirror_text(const char *text, int32_t x, int32_t y, int16_t w, int16_t h, uint8_t font,
                              uint16_t fg, uint16_t bg, uint8_t datum, uint16_t padding);

// StatusDisplay_setup(): there is a screen to show. `panel`: on a panel too; false on a headless
// station, whose pages run only while a browser watches (Phase 20c).
extern void ScreenMirror_begin(bool panel);
extern bool ScreenMirror_available(void);

// The shell: around drawing a whole page, for a page change or a repaint.
extern void ScreenMirror_page_begin(bool repaint);
extern void ScreenMirror_page_end(const char *label);

// The shell: a browser needs the page drawn again, and it is time to.
extern bool ScreenMirror_repaint_due(void);

// The web server, GET /draw: fills `out` with the head and the commands since `since` (have_since
// false: none given, so start over), whole commands up to `max` bytes, `flags` added to the head's
// (SCREEN_FLAG_TOUCH, SCREEN_FLAG_TAKEN). Returns the bytes filled.
extern uint32_t ScreenMirror_read(bool have_since, uint32_t since, uint8_t flags, uint8_t *out, uint32_t max);

// The web server, every pass: stops recording once no browser is asking.
extern void ScreenMirror_run(void);

// The web server, for a /draw that carries a finger, only while the Web Screen setting allows touch
// (20b): browser `browser`'s touch `touch`, down at x, y, or lifted. Coordinates outside the screen
// are brought to its edge.
extern void ScreenMirror_finger(uint32_t browser, uint16_t touch, bool down, int16_t x, int16_t y);

// The web server: whether `browser`'s finger is not the one followed, for SCREEN_FLAG_TAKEN.
extern bool ScreenMirror_finger_taken(uint32_t browser);

// The shell, every touch poll (20b). `panel_down`: the panel has a finger, so no browser's is
// followed and whatever waits is dropped (the shell lifts a browser's finger it was following).
// Otherwise the next thing the followed finger did, if anything: true and `event` filled.
extern bool ScreenMirror_finger_next(bool panel_down, screen_finger_t *event);

// The shell: whether a browser's finger is still followed or has something waiting. A finger the
// shell holds as down when this is false lost its lift (the queue was full): the shell lifts it.
extern bool ScreenMirror_finger_held(void);

// The console's `web`.
extern void ScreenMirror_print(void);

#else

static inline bool ScreenMirror_on(void) { return false; }
static inline void ScreenMirror_add(uint8_t, const uint16_t *, uint8_t) {}
static inline void ScreenMirror_text(const char *, int32_t, int32_t, int16_t, int16_t, uint8_t, uint16_t, uint16_t, uint8_t, uint16_t) {}
static inline void ScreenMirror_begin(bool) {}
static inline bool ScreenMirror_available(void) { return false; }
static inline void ScreenMirror_page_begin(bool) {}
static inline void ScreenMirror_page_end(const char *) {}
static inline bool ScreenMirror_repaint_due(void) { return false; }
static inline uint32_t ScreenMirror_read(bool, uint32_t, uint8_t, uint8_t *, uint32_t) { return 0; }
static inline void ScreenMirror_run(void) {}
static inline void ScreenMirror_finger(uint32_t, uint16_t, bool, int16_t, int16_t) {}
static inline bool ScreenMirror_finger_taken(uint32_t) { return false; }
static inline bool ScreenMirror_finger_next(bool, screen_finger_t *) { return false; }
static inline bool ScreenMirror_finger_held(void) { return false; }
static inline void ScreenMirror_print(void) {}

#endif /* CS_SCREEN_MIRROR */

#endif /* __SCREEN_MIRROR__ */
