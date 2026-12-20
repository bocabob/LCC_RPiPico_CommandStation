/*
 * console_out.h -- the serial console's output and input, wherever they go (Phase 14, 2026-09-26).
 *
 * Every console print in this project goes through Console (not Serial), so the USB port can be
 * handed to JMRI as an LCC hub (GridConnect) without console text getting mixed into it. The
 * user's decisions (2026-09-24, 2026-09-26):
 *   - one USB port: while the hub has it, the console is not on USB at all;
 *   - the console's output is kept in RAM, the last CONSOLE_LINES lines, and shown on the
 *     display's Console page (src/display/page_console.cpp), whatever page was showing when it
 *     was printed; the page scrolls through all of them.
 *
 * So Console always records into the RAM buffer, and also writes to USB while USB is the
 * console's (ConsoleOut_set_usb(true)); console input is read from USB only then. Until
 * ConsoleOut_set_usb() is first called (setup(), once the stored setting is known), output is
 * held in RAM only, and replayed to USB if USB turns out to be the console's -- so the boot
 * banner does not reach a JMRI hub port.
 *
 * Both cores print. Each core builds its own line (a line is committed at '\n', or when it
 * reaches CONSOLE_LINE_LEN characters -- the display wraps there), so the two cores' output is
 * not mixed within a line; committing takes a spinlock for a few instructions.
 *
 * Global libraries still print to Serial directly; they print only during setup(), before the
 * hub is running. The display library (RPiPico-RA8876) is told to print to Console instead
 * (StatusDisplay_setup()), since it can report a problem at any time.
 *
 * Not vendored; CommandStation's own application code.
 */

#ifndef __CONSOLE_OUT__
#define __CONSOLE_OUT__

#include <Arduino.h>

#define CONSOLE_LINES     1000
#define CONSOLE_LINE_LEN  128

class ConsoleOut : public Stream {

public:

    ConsoleOut(void);

    size_t write(uint8_t c) override;
    size_t write(const uint8_t *buffer, size_t size) override;
    int available(void) override;
    int read(void) override;
    int peek(void) override;
    void flush(void) override;

    using Print::write;
};

extern ConsoleOut Console;

// Where the console goes: true = USB (as before Phase 14), false = RAM and the Console page only
// (USB belongs to the LCC hub). The first call also ends the boot hold (see above).
extern void ConsoleOut_set_usb(bool usb);
extern bool ConsoleOut_usb(void);

// For the Console page (Core 0). Lines are numbered from 0 at boot; only the last CONSOLE_LINES
// are kept. ConsoleOut_line_count() is the number of the next line to be committed.
extern uint32_t ConsoleOut_line_count(void);
extern uint32_t ConsoleOut_first_kept_line(void);

// Copies line n (0-terminated). False if it is no longer (or not yet) kept.
extern bool ConsoleOut_get_line(uint32_t n, char *out, size_t out_size);

// Core 0 (the display's Settings page, 2026-10-05): types a command line into the console, as if
// it had been typed on USB -- the console (Core 1) reads it next, whoever has the USB port. The
// line is queued with its '\n'; false if the queue (CONSOLE_TYPED_LEN characters) has no room.
extern bool ConsoleOut_type(const char *line);

// Core 0, every pass of loop(): moves what USB brought into the same queue. Core 1 must not poll
// Serial: SerialUSB's calls run tud_task(), which holds interrupts off and so delays the DCC tick.
extern void ConsoleOut_usb_poll(void);

#define CONSOLE_TYPED_LEN 128

#endif /* __CONSOLE_OUT__ */
