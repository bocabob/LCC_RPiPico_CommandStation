/*
 * console_out.cpp -- see console_out.h.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "console_out.h"

#include "pico/sync.h"

ConsoleOut Console;

// ---- The kept lines ------------------------------------------------------------------------

static char     _lines[CONSOLE_LINES][CONSOLE_LINE_LEN + 1];
static volatile uint32_t _count = 0;          // lines committed since boot

// Each core's line in progress (get_core_num() indexes it).
static char     _partial[2][CONSOLE_LINE_LEN + 1];
static uint8_t  _partial_len[2] = { 0, 0 };

// Set up by the constructor, before main() and so before either core prints. Bench, 2026-09-26: it
// used to be set up by whichever core printed first, and at boot both cores start at once.
static critical_section_t _lock;

// Where output goes: held (boot, until ConsoleOut_set_usb()), USB too, or RAM only.
static volatile bool _held = true;
static volatile bool _usb = false;

// Console input for Core 1: lines typed by the display (ConsoleOut_type()) and what USB brought
// (ConsoleOut_usb_poll()), both queued on Core 0. Both sides take _lock for the few instructions
// they touch it, and the console checks _typed_count without it.
static char     _typed[CONSOLE_TYPED_LEN];
static uint16_t _typed_head = 0;              // next character to read
static volatile uint16_t _typed_count = 0;

static void _commit(uint8_t core) {

    critical_section_enter_blocking(&_lock);

    uint32_t slot = _count % CONSOLE_LINES;
    memcpy(_lines[slot], _partial[core], _partial_len[core]);
    _lines[slot][_partial_len[core]] = '\0';
    _count = _count + 1;

    critical_section_exit(&_lock);

    _partial_len[core] = 0;
}

static void _record(uint8_t c) {

    uint8_t core = (uint8_t)get_core_num();

    if (c == '\r') {
        return;
    }

    if (c == '\n') {
        _commit(core);
        return;
    }

    if (_partial_len[core] >= CONSOLE_LINE_LEN) {
        _commit(core);   // the display wraps here
    }

    _partial[core][_partial_len[core]++] = (char)c;
}

// ---- Stream --------------------------------------------------------------------------------

ConsoleOut::ConsoleOut(void) {

    critical_section_init(&_lock);
}

size_t ConsoleOut::write(uint8_t c) {

    _record(c);

    if (_usb && !_held) {
        Serial.write(c);
    }

    return 1;
}

size_t ConsoleOut::write(const uint8_t *buffer, size_t size) {

    for (size_t i = 0; i < size; i++) {
        _record(buffer[i]);
    }

    if (_usb && !_held) {
        Serial.write(buffer, size);
    }

    return size;
}

// A line from the display only lands inside a line typed on USB if someone is typing there at that
// very moment.
static int _typed_take(bool remove) {

    int c = -1;

    critical_section_enter_blocking(&_lock);

    if (_typed_count > 0) {

        c = (uint8_t)_typed[_typed_head];

        if (remove) {
            _typed_head = (uint16_t)((_typed_head + 1) % CONSOLE_TYPED_LEN);
            _typed_count = _typed_count - 1;
        }
    }

    critical_section_exit(&_lock);

    return c;
}

int ConsoleOut::available(void) {

    return _typed_count;
}

int ConsoleOut::read(void) {

    return _typed_take(true);
}

int ConsoleOut::peek(void) {

    return _typed_take(false);
}

void ConsoleOut::flush(void) {

    if (_usb && !_held) {
        Serial.flush();
    }
}

// ---- Control and the Console page ----------------------------------------------------------

void ConsoleOut_set_usb(bool usb) {

    bool was_held = _held;

    _usb = usb;
    _held = false;

    // The boot hold ends: what was printed so far goes to USB too, if USB is the console's.
    if (was_held && usb) {

        uint32_t count = _count;
        uint32_t first = count > CONSOLE_LINES ? count - CONSOLE_LINES : 0;

        for (uint32_t n = first; n < count; n++) {
            Serial.println(_lines[n % CONSOLE_LINES]);
        }
    }
}

bool ConsoleOut_usb(void) {

    return _usb;
}

// Core 0. SerialUSB's available() and read() each run tud_task(), whose queue reads hold interrupts
// off in code that runs from flash. Polled from Core 1's loop, they started 3.5 % of the DCC ticks
// 3-33 us late (alt_v2_bringup.md B9, 2026-11-01), so Core 1 no longer touches USB to read.
void ConsoleOut_usb_poll(void) {

    if (!_usb || _held) {
        return;
    }

    while (_typed_count < CONSOLE_TYPED_LEN && Serial.available() > 0) {

        int c = Serial.read();

        if (c < 0) {
            return;
        }

        critical_section_enter_blocking(&_lock);
        _typed[(_typed_head + _typed_count) % CONSOLE_TYPED_LEN] = (char)c;
        _typed_count = _typed_count + 1;
        critical_section_exit(&_lock);
    }
}

bool ConsoleOut_type(const char *line) {

    size_t len = strlen(line);
    bool ok = false;

    critical_section_enter_blocking(&_lock);

    if (_typed_count + len + 1 <= CONSOLE_TYPED_LEN) {

        for (size_t i = 0; i <= len; i++) {
            _typed[(_typed_head + _typed_count) % CONSOLE_TYPED_LEN] = (i < len) ? line[i] : '\n';
            _typed_count = _typed_count + 1;
        }

        ok = true;
    }

    critical_section_exit(&_lock);

    return ok;
}

uint32_t ConsoleOut_line_count(void) {

    return _count;
}

uint32_t ConsoleOut_first_kept_line(void) {

    uint32_t count = _count;
    return count > CONSOLE_LINES ? count - CONSOLE_LINES : 0;
}

bool ConsoleOut_get_line(uint32_t n, char *out, size_t out_size) {

    if (out_size == 0) {
        return false;
    }

    critical_section_enter_blocking(&_lock);

    uint32_t count = _count;
    bool kept = (n < count) && (count - n) <= CONSOLE_LINES;

    if (kept) {
        strncpy(out, _lines[n % CONSOLE_LINES], out_size - 1);
        out[out_size - 1] = '\0';
    }

    critical_section_exit(&_lock);

    return kept;
}
