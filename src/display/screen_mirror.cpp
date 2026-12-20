/*
 * screen_mirror.cpp -- see screen_mirror.h.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "screen_mirror.h"

#if defined(CS_SCREEN_MIRROR)

#include "Arduino.h"
#include <RPiPico-RA8876.h>                  // the text datums
#include <string.h>

#include "../console_out.h"

#define RING_MASK        (SCREEN_MIRROR_RING - 1)
#define TEXT_ARGS        8
#define COMMAND_MAX      255                 // its length is one byte
#define TEXT_MAX         (COMMAND_MAX - 2 - 2 * TEXT_ARGS)

static_assert((SCREEN_MIRROR_RING & RING_MASK) == 0, "the ring's size must be a power of 2");

bool ScreenMirror_recording = false;

static bool     _available = false;
static bool     _panel_attached = false;     // false: headless, the pages run only while watched (20c)
static uint8_t  _ring[SCREEN_MIRROR_RING];
static uint32_t _head = 0;                   // the position of the next byte
static uint32_t _tail = 0;                   // the position of the oldest command held
static uint32_t _last_request_ms = 0;
static bool     _repaint_wanted = false;
static bool     _repainted = false;          // since boot; _last_repaint_ms means nothing before
static uint32_t _last_repaint_ms = 0;
static uint32_t _page_start = 0;

// For the console's `web`, since boot.
static uint32_t    _requests = 0;
static uint32_t    _bytes_sent = 0;
static uint32_t    _repaints = 0;
static uint32_t    _fell_off = 0;            // a browser asked for a position the ring had dropped
static uint32_t    _most_behind = 0;         // the most a browser had yet to read when it asked
static const char *_page_label = "";
static uint32_t    _page_bytes = 0;
static const char *_largest_label = "";
static uint32_t    _largest_bytes = 0;

static void _put(uint8_t b) {

    _ring[_head++ & RING_MASK] = b;
}

// Starts a command of `len` bytes, dropping the oldest ones to make room.
static void _begin_command(uint32_t len, uint8_t command) {

    while (_head + len - _tail > SCREEN_MIRROR_RING) {
        _tail += _ring[_tail & RING_MASK];
    }

    _put((uint8_t)len);
    _put(command);
}

static void _put_args(const uint16_t *args, uint8_t count) {

    for (uint8_t i = 0; i < count; i++) {
        _put((uint8_t)(args[i] & 0xFF));
        _put((uint8_t)(args[i] >> 8));
    }
}

void ScreenMirror_add(uint8_t command, const uint16_t *args, uint8_t count) {

    _begin_command(2 + 2 * (uint32_t)count, command);
    _put_args(args, count);
}

static void _fill(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t color) {

    const uint16_t args[] = { (uint16_t)x, (uint16_t)y, (uint16_t)w, (uint16_t)h, color };

    ScreenMirror_add(SCREEN_FILL_RECT, args, 5);
}

void ScreenMirror_text(const char *text, int32_t x, int32_t y, int16_t w, int16_t h, uint8_t font,
                       uint16_t fg, uint16_t bg, uint8_t datum, uint16_t padding) {

    // Where the library's drawString() puts the box. No page uses the baseline datums.
    uint8_t align = 0;

    switch (datum) {
        case TC_DATUM: x -= w / 2;                 align = 1; break;
        case TR_DATUM: x -= w;                     align = 2; break;
        case ML_DATUM:             y -= h / 2;                break;
        case MC_DATUM: x -= w / 2; y -= h / 2;     align = 1; break;
        case MR_DATUM: x -= w;     y -= h / 2;     align = 2; break;
        case BL_DATUM:             y -= h;                    break;
        case BC_DATUM: x -= w / 2; y -= h;         align = 1; break;
        case BR_DATUM: x -= w;     y -= h;         align = 2; break;
        default:                                              break;
    }

    // The library fills the padding as rectangles beside the text; so does this.
    if (padding > w && fg != bg) {

        int32_t extra = padding - w;

        if (align == 0) {
            _fill(x + w, y, extra, h, bg);
        } else if (align == 1) {
            _fill(x + w, y, extra >> 1, h, bg);
            _fill(x - (extra >> 1), y, extra >> 1, h, bg);
        } else {
            _fill(x - extra, y, extra, h, bg);
        }
    }

    size_t len = strlen(text);

    if (len == 0) {
        return;
    }
    if (len > TEXT_MAX) {
        len = TEXT_MAX;
    }

    const uint16_t args[TEXT_ARGS] = { (uint16_t)x, (uint16_t)y, (uint16_t)w, (uint16_t)h, fg, bg, font, align };

    _begin_command(2 + 2 * TEXT_ARGS + (uint32_t)len, SCREEN_TEXT);
    _put_args(args, TEXT_ARGS);

    for (size_t i = 0; i < len; i++) {
        _put((uint8_t)text[i]);
    }
}

void ScreenMirror_begin(bool panel) {

    _available = true;
    _panel_attached = panel;
}

bool ScreenMirror_available(void) {

    return _available;
}

void ScreenMirror_page_begin(bool repaint) {

    _repaint_wanted = false;                 // a page change draws everything a repaint would

    if (repaint) {
        _repainted = true;
        _last_repaint_ms = millis();
        _repaints++;
    }

    _page_start = _head;
}

void ScreenMirror_page_end(const char *label) {

    if (!ScreenMirror_recording) {
        return;
    }

    _page_label = label;
    _page_bytes = _head - _page_start;

    if (_page_bytes > _largest_bytes) {
        _largest_label = label;
        _largest_bytes = _page_bytes;
    }
}

bool ScreenMirror_repaint_due(void) {

    return _repaint_wanted && (!_repainted || millis() - _last_repaint_ms >= SCREEN_MIRROR_REPAINT_MS);
}

// Whether `since` is where a command held in the ring begins. A browser's position normally is; one
// from before a reboot could fall inside a command, and the bytes from there would be nonsense.
static bool _held(uint32_t since) {

    if ((int32_t)(since - _tail) < 0 || (int32_t)(_head - since) < 0) {
        return false;
    }

    uint32_t at = _tail;

    while ((int32_t)(since - at) > 0) {
        at += _ring[at & RING_MASK];
    }

    return at == since;
}

static void _put_u16(uint8_t *out, uint16_t value) {

    out[0] = (uint8_t)(value & 0xFF);
    out[1] = (uint8_t)(value >> 8);
}

uint32_t ScreenMirror_read(bool have_since, uint32_t since, uint8_t flags, uint8_t *out, uint32_t max) {

    bool start_over = !ScreenMirror_recording || !have_since || !_held(since);

    if (start_over) {

        if (ScreenMirror_recording && have_since) {
            _fell_off++;
        }

        _repaint_wanted = true;
        since = _head;

    } else if (_head - since > _most_behind) {

        _most_behind = _head - since;
    }

    ScreenMirror_recording = true;
    _last_request_ms = millis();
    _requests++;

    uint32_t n = SCREEN_MIRROR_HEAD;

    while (since != _head) {

        uint32_t len = _ring[since & RING_MASK];

        if (n + len > max) {
            break;
        }

        for (uint32_t i = 0; i < len; i++) {
            out[n++] = _ring[(since + i) & RING_MASK];
        }

        since += len;
    }

    _put_u16(out, (uint16_t)(since & 0xFFFF));
    _put_u16(out + 2, (uint16_t)(since >> 16));
    out[4] = (uint8_t)((start_over ? SCREEN_FLAG_START_OVER : 0) | flags);
    out[5] = 0;
    _put_u16(out + 6, HRES);
    _put_u16(out + 8, VRES);

    _bytes_sent += n;

    return n;
}

void ScreenMirror_run(void) {

    if (ScreenMirror_recording && millis() - _last_request_ms >= SCREEN_MIRROR_STOP_MS) {

        ScreenMirror_recording = false;
        _repaint_wanted = false;
        _head += SCREEN_MIRROR_RING;
        _tail = _head;
    }
}

// ---- A browser's finger (Phase 20b) -----------------------------------------------------------

#define SEEN_BROWSERS   4

static uint32_t _holder = 0;                 // the browser whose finger is followed; 0: none
static uint16_t _holder_touch = 0;           //   which of its touches
static uint32_t _holder_ms = 0;              //   its last request
static bool     _panel = false;              // the panel had a finger at the shell's last poll

static screen_finger_t _queue[SCREEN_FINGER_QUEUE];
static uint8_t         _queue_first = 0;
static uint8_t         _queue_count = 0;

// The touch each browser was last judged on (followed or not), so that a touch not followed stays
// that way until it lifts, even once the screen is free. More browsers than this at once only
// means an old touch may be judged again.
static struct {

    uint32_t browser;
    uint16_t touch;
    uint32_t ms;

} _seen[SEEN_BROWSERS];

// For the console's `web`, since boot.
static uint32_t _touches = 0;                // touch-downs followed
static uint32_t _refused = 0;                // touch-downs not followed: someone else's finger had the screen
static uint32_t _panel_took = 0;             // followed fingers lifted because the panel was touched
static uint32_t _dead = 0;                   // followed fingers lifted for want of a request
static uint32_t _queue_full = 0;             // things a finger did that found the queue full

static void _push(uint8_t what, int16_t x, int16_t y) {

    if (what == SCREEN_FINGER_MOVE && _queue_count > 0) {

        screen_finger_t *last = &_queue[(_queue_first + _queue_count - 1) % SCREEN_FINGER_QUEUE];

        if (last->what == SCREEN_FINGER_MOVE) {
            last->x = x;
            last->y = y;
            return;
        }
    }

    if (_queue_count >= SCREEN_FINGER_QUEUE) {
        _queue_full++;
        return;
    }

    screen_finger_t *e = &_queue[(_queue_first + _queue_count) % SCREEN_FINGER_QUEUE];

    e->what = what;
    e->x = x;
    e->y = y;
    _queue_count++;
}

// Whether this touch of this browser was judged already; if not, it is now remembered as judged.
static bool _judged(uint32_t browser, uint16_t touch, uint32_t now) {

    uint8_t take = 0;

    for (uint8_t i = 0; i < SEEN_BROWSERS; i++) {

        if (_seen[i].browser == browser) {

            bool same = (_seen[i].touch == touch);

            _seen[i].touch = touch;
            _seen[i].ms = now;
            return same;
        }

        // A free entry, else the one heard from longest ago.
        if (_seen[take].browser != 0 && (_seen[i].browser == 0 || (int32_t)(_seen[i].ms - _seen[take].ms) < 0)) {
            take = i;
        }
    }

    _seen[take].browser = browser;
    _seen[take].touch = touch;
    _seen[take].ms = now;
    return false;
}

static int16_t _clamp(int16_t v, int16_t limit) {

    return v < 0 ? 0 : v >= limit ? (int16_t)(limit - 1) : v;
}

void ScreenMirror_finger(uint32_t browser, uint16_t touch, bool down, int16_t x, int16_t y) {

    uint32_t now = millis();

    if (browser == 0) {
        return;
    }

    x = _clamp(x, HRES);
    y = _clamp(y, VRES);

    if (browser == _holder) {

        _holder_ms = now;

        if (down && touch == _holder_touch) {
            _push(SCREEN_FINGER_MOVE, x, y);
            return;
        }

        // Lifted; or a new touch, whose lift between was lost: this one ends, and the new one is judged.
        _push(SCREEN_FINGER_UP, 0, 0);
        _holder = 0;
    }

    if (!down || _judged(browser, touch, now)) {
        return;
    }

    if (_holder != 0 || _panel) {
        _refused++;
        return;
    }

    _holder = browser;
    _holder_touch = touch;
    _holder_ms = now;
    _touches++;
    _push(SCREEN_FINGER_DOWN, x, y);
}

bool ScreenMirror_finger_taken(uint32_t browser) {

    return browser != _holder;
}

bool ScreenMirror_finger_next(bool panel_down, screen_finger_t *event) {

    _panel = panel_down;

    if (panel_down) {

        if (_holder != 0) {
            _panel_took++;
            _holder = 0;
        }
        _queue_count = 0;
        return false;
    }

    if (_holder != 0 && millis() - _holder_ms >= SCREEN_FINGER_DEAD_MS) {

        _holder = 0;
        _dead++;
        _push(SCREEN_FINGER_UP, 0, 0);
        Console.println(F("Web: a browser's finger on the screen counted as lifted (no request for 0.5 s)"));
    }

    if (_queue_count == 0) {
        return false;
    }

    *event = _queue[_queue_first];
    _queue_first = (uint8_t)((_queue_first + 1) % SCREEN_FINGER_QUEUE);
    _queue_count--;
    return true;
}

bool ScreenMirror_finger_held(void) {

    return _holder != 0 || _queue_count > 0;
}

// ---- The console ---------------------------------------------------------------------------

void ScreenMirror_print(void) {

    if (!_available) {
        Console.println(F("  screen: no display on this station"));
        return;
    }

    Console.print(F("  screen: "));
    if (!_panel_attached) {
        Console.print(ScreenMirror_recording ? F("no panel, its pages running for a browser; ")
                                             : F("no panel, its pages stopped until a browser asks; "));
    }
    Console.print(ScreenMirror_recording ? F("being watched") : F("not being watched"));
    Console.print(F(", since boot "));
    Console.print((unsigned long)_requests);
    Console.print(F(" requests, "));
    Console.print((unsigned long)_bytes_sent);
    Console.print(F(" bytes sent, "));
    Console.print((unsigned long)_repaints);
    Console.println(F(" repaints"));

    Console.print(F("  screen: last page drawn "));
    Console.print(_page_label);
    Console.print(F(" "));
    Console.print((unsigned long)_page_bytes);
    Console.print(F(" bytes, largest "));
    Console.print(_largest_label);
    Console.print(F(" "));
    Console.print((unsigned long)_largest_bytes);
    Console.print(F(" bytes, of a ring of "));
    Console.print((unsigned long)SCREEN_MIRROR_RING);
    Console.print(F("; a browser at most "));
    Console.print((unsigned long)_most_behind);
    Console.print(F(" bytes behind, off the end "));
    Console.print((unsigned long)_fell_off);
    Console.println(F(" times"));

    Console.print(F("  screen: since boot "));
    Console.print((unsigned long)_touches);
    Console.print(F(" browser touches, "));
    Console.print((unsigned long)_refused);
    Console.print(F(" not followed (another finger had it), "));
    Console.print((unsigned long)_panel_took);
    Console.print(F(" ended by the panel, "));
    Console.print((unsigned long)_dead);
    Console.print(F(" by no request for 0.5 s"));
    if (_queue_full) {
        Console.print(F(", "));
        Console.print((unsigned long)_queue_full);
        Console.print(F(" finger events lost (queue full)"));
    }
    Console.println(_holder ? F("; a browser's finger is down now") : F(""));
}

#endif /* CS_SCREEN_MIRROR */
