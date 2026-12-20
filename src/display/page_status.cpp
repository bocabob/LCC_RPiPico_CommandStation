/*
 * page_status.cpp -- the Status page: the Phase 7 status screen, moved here unchanged when the
 * display got pages (Phase 12, 2026-09-26). Track power (a touch button), why power is off,
 * track current, the RailCom addresses present, the last programming result and the locomotive
 * count.
 *
 * Redraw strategy: each field caches its own last-drawn value; run() re-reads the live value
 * every call and only erases+redraws a field whose value actually changed. enter() forgets the
 * cache, so the first run() after it draws every field.
 *
 * Power, two buttons on the first row (2026-11-25, the user):
 *   - [Track Power], left: this station's main track alone, as the Boosters page's row for it
 *     (CallbacksPower_district_toggle(), nothing sent on LCC). It shows the track as applied, and the
 *     line below it why it is off: a short circuit, a watchdog reset, a firmware upgrade, the
 *     layout's Emergency Off, or this district switched off by itself. Until 2026-11-25 this button
 *     was the layout's, a JMRI power-button press.
 *   - [Layout Power], right: the whole layout, exactly JMRI's power button
 *     (CallbacksPower_layout_toggle(): Emergency Off / Clear Emergency Off). It shows the layout's
 *     state as JMRI sees it (CallbacksPower_layout_is_on()), so a press of JMRI's button, a booster's
 *     trip set to the whole layout, and this station's own Emergency Off (at login, after a watchdog
 *     reset, on a trip with Trip Scope the whole layout) all show here; below it, while off, who
 *     switched it off.
 * Neither can switch power on during a firmware upgrade (callbacks_power.cpp refuses it).
 *
 * On a Pico 2 W build two more rows: WiFi (Phase 14), and Roster (Phase 15b): what of JMRI's
 * roster and turnouts is loaded and from where (jmri_link.h). Its label is a [Roster] button
 * (2026-10-02, the user; before, the whole row was the tap target) that reads them again, like the
 * console's `roster reload`. The WiFi row's label is a [WiFi] button too (2026-10-03, the user):
 * it switches WiFi on or off (the CDI's WiFi setting, stored), green while on, grey while off.
 * Since Phase 17c the setting has a third value, Access Point: the button counts it as on (a tap
 * turns it off), and the row then shows the access point's name, password and address.
 *
 * Fast clock (2026-10-02, the user): once the layout's fast clock has reported (callbacks_clock.h),
 * the time shows as a button in the top right corner -- green while the clock runs, maroon while it
 * is stopped -- with its rate ("x4") to the right; a tap stops a running clock or starts a stopped
 * one. No label or wording: the button's color says running/stopped (the user, 2026-10-03, after
 * a first cut as a full row lower down). 12 hour (3:05 PM) or 24 hour (15:05): the CDI's "Display
 * and Console" segment, also on the Settings page (2026-10-05).
 *
 * RailCom (2026-10-05, the user): the row's label is a black and white [RailCom] button. A tap sends
 * an entry event to LCC again for every address present, so a JMRI started after the station learns
 * them (callbacks_presence.h), and prints the `presence` report on the console. There is no RailCom
 * query that makes a decoder answer: the decoders answer by themselves after every packet. The row
 * shows, like a JMRI Reporter's current and last report: the addresses present now, newest first,
 * and in small grey text when the newest of them entered -- or, with none present, the last one to
 * leave, when it entered and when it left. Which way a locomotive faces cannot be shown: the
 * detector combines its two current polarities before the opto (callbacks_presence.h). With the
 * main track off the row says "cannot read: track off", not "none on track" (2026-10-29, the user):
 * RailCom hears no decoder on an unpowered track.
 *
 * Programming (2026-10-28, the user): the row's label is a [Programming] button that enters or
 * leaves service mode, by typing the console's `enter` or `exit` (both run on Core 1, with the DCC
 * engine; the .ino's _console_enter() says what they guard against). Green
 * while in service mode with the track powered, black otherwise (like [RailCom]), and a tap on
 * black enters, which also powers a track a short circuit cut. At boot the track is powered but not
 * in service mode: black, and the row says "idle". After `exit` the row says "off" until a result
 * shows. The four buttons in the label column are one width, 200 px (2026-10-29).
 *
 * Boosters (Phase 16, 2026-11-13): the last row's label is a navy [Boosters] button that opens the
 * Boosters page (page_boosters.cpp), and the row says what callbacks_boosters.h holds in one line:
 * "3 boosters: 2 on, 1 tripped (Yard, short, 12 s ago)", "1 booster: 1 missing", "none found". At y 485 on
 * a Pico 2 W build (below Roster), at 385 on a plain Pico 2 build, which has no WiFi and Roster rows.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "display_ui.h"

#if defined(STATUS_DISPLAY_ENABLED)

#include "Arduino.h"

#include "../application_callbacks/callbacks_power.h"
#include "../application_callbacks/callbacks_presence.h"
#include "../application_callbacks/callbacks_train.h"
#include "../application_callbacks/callbacks_cv_activity.h"
#include "../application_callbacks/callbacks_protect.h"
#include "../application_callbacks/callbacks_hub.h"
#include "../jmri/jmri_link.h"
#include "../config/config_mem_helper.h"
#include "../application_callbacks/callbacks_clock.h"
#include "../application_callbacks/callbacks_boosters.h"   // the Boosters row (Phase 16)
#include "../openlcb/openlcb_application_dcc_detector.h"   // DCC_DETECTOR_SHORT_ADDRESS_PREFIX / _CONSIST_
#include "../console_out.h"                                // ConsoleOut_type(): [Programming]
#include "../rp2350_dcc_driver.h"                          // RP2350DccDriver_svc_track_powered()

// ---- Layout (1024x600, ROTATION 0; the page bar is below UI_CONTENT_H) ----------------------
//
// The power control lives at the "Track Power:" value position itself, not off to one side --
// showing the status text AND a separate button was redundant (2026-09-22, the user). The
// button IS the status: its own label/color follow the state directly.

#define COL_LABEL_X         20
#define ROW_TITLE_Y         16

#define ROW_POWER_Y         70
#define BUTTON_H            55
#define ROW_POWER_REASON_Y 140
#define ROW_CURRENT_Y      185
#define ROW_RAILCOM_Y      235
#define ROW_PROGRAM_Y      285
#define ROW_LOCOS_Y        335
#define ROW_WIFI_Y         385      // a Pico 2 W build only (Phase 14)
#define WIFI_REDRAW_MS     500
#define ROW_ROSTER_Y       435      // a Pico 2 W build only (Phase 15b)
#define LABEL_BTN_W        200      // every button in the label column, one width (the user,
                                    // 2026-10-29): "Programming" is 156 px in font 4
#define ROSTER_BTN_X       COL_LABEL_X   // [Roster] where the row's label goes: reads JMRI's roster again
#define ROSTER_BTN_Y       (ROW_ROSTER_Y - 9)
#define ROSTER_BTN_W       LABEL_BTN_W
#define ROSTER_BTN_H       44
#define ROSTER_DEBOUNCE_MS 1000
#define WIFI_BTN_Y         (ROW_WIFI_Y - 9)   // [WiFi] where the row's label goes: on/off
#define WIFI_BTN_W         LABEL_BTN_W
#define WIFI_BTN_H         44
#define CLOCK_BTN_W        180      // the fast clock: a button in the top right corner,
#define CLOCK_BTN_H        44
#define CLOCK_RATE_W       80       // with room to its right for the rate ("x4")
#define CLOCK_BTN_X        (UI_CONTENT_W - 16 - CLOCK_RATE_W - CLOCK_BTN_W)
#define CLOCK_BTN_Y        8
#define CLOCK_DEBOUNCE_MS  1000
#define RAILCOM_BTN_Y      (ROW_RAILCOM_Y - 9)   // [RailCom] where the row's label goes
#define RAILCOM_BTN_W      LABEL_BTN_W
#define RAILCOM_BTN_H      44
#define RAILCOM_FLASH_MS   1000     // the button shows inverted this long after a tap
#define RAILCOM_DETAIL_MS  1000     // the "... ago" text is brought up to date this often
#define PROG_BTN_Y         (ROW_PROGRAM_Y - 9)   // [Programming] where the row's label goes
#define PROG_BTN_W         LABEL_BTN_W
#define PROG_BTN_H         44
#define ROW_BOOSTERS_Y_W   485      // Phase 16: below Roster on a Pico 2 W build,
#define ROW_BOOSTERS_Y     385      // where WiFi would be on a plain Pico 2 build
#define BOOSTERS_BTN_W     LABEL_BTN_W
#define BOOSTERS_BTN_H     44
#define BOOSTERS_REDRAW_MS 1000     // the row's "... ago"

#define VALUE_X            260   // dynamic content starts here, clear of the longest label
#define VALUE_W            (UI_CONTENT_W - VALUE_X - 20)   // a row's value area
#define VALUE_H            30

#define BUTTON_X           VALUE_X
#define BUTTON_Y           ROW_POWER_Y
#define BUTTON_W           220

// [Layout Power] (2026-11-25): on the Track Power row, a label and then a button as Track Power has, the
// button's right edge where the rows' values end. "Layout Power:" is 159 px in font 4, so it starts 70 px
// after [Track Power] and ends 75 px before its own button. Its reason line sits under its button; Track
// Power's stops 20 px short of it (font 2: its longest, "switched off for this district only", is 213 px
// of 504; the layout's longest, "Emergency Off from LCC", 153 of 220).
#define LAYOUT_LABEL_X     550
#define LAYOUT_BUTTON_X    (UI_CONTENT_W - 20 - BUTTON_W)   // 784 on the 1024 px screen
#define LAYOUT_REASON_W    BUTTON_W
#define TRACK_REASON_W     (LAYOUT_BUTTON_X - 20 - VALUE_X)

// Minimum time between two accepted power toggles, regardless of how many touch-down edges the
// sensor reports in that window. The shell's edge detection alone was not enough on real
// hardware (2026-09-22, the user): capacitive touch contact/release chatter right at the edge
// of detection can present as more than one touch-down edge within a single intended tap, and
// a second toggle would switch the track straight back.
#define TOUCH_DEBOUNCE_MS  500

// How long the last CV result stays on the Programming row before it goes back to "idle".
#define PROG_RESULT_SHOW_MS 30000

// What the Programming row shows when it has no result to show: the programming track's power.
#define PROG_TRACK_IDLE    0        // powered: "idle"
#define PROG_TRACK_OFF     1        // off (`exit`): "off"
#define PROG_TRACK_CUT     2        // cut by a short circuit: "off: short circuit"

// ---- Cached last-drawn state, so run() only redraws what actually changed -------------------

static bool     _last_power_on          = true;
static uint8_t  _last_hold_reason_shown = 0xFF;     // TRACK_OFF_*, 0xFF=unknown
static int8_t   _last_layout_on         = -1;       // what [Layout Power] shows: -1 not drawn
static uint8_t  _last_layout_why        = 0xFF;     // layout_power_why_t shown under it
static uint32_t _last_layout_toggle_ms  = 0;
static bool     _last_current_valid     = false;
static uint32_t _last_current_avg_ma    = 0;
static uint16_t _last_volt_dv           = 0xFFFF;   // CS_HAS_VM_SENSE boards: the voltage on the current row
static char     _last_railcom_main[64]  = "";
static char     _last_railcom_detail[96] = "";
static int16_t  _railcom_detail_x       = 0;
static uint32_t _last_railcom_ms        = 0;
static uint32_t _railcom_tap_ms         = 0;
static int8_t   _railcom_btn_inverted   = -1;    // what the button shows: -1 not drawn
static uint32_t _last_prog_generation   = 0;
static bool     _last_prog_shown        = false;    // a result (not "idle") is on the row
static uint8_t  _last_prog_track        = 0xFF;     // what the row shows without a result: PROG_TRACK_*
static int8_t   _last_prog_btn_on       = -1;       // what [Programming] shows: -1 not drawn
static uint32_t _last_prog_tap_ms       = 0;
static uint8_t  _last_locos_count       = 0xFF;
static uint8_t  _last_locos_ceiling     = 0xFF;
static bool     _first_draw             = true;     // set by enter(): the next run() draws every field

static uint32_t _last_toggle_ms         = 0;
static char     _last_wifi[80]          = "";   // the access point's line is the longest (17c)
static uint32_t _last_wifi_ms           = 0;
static char     _last_roster[56]        = "";
static int8_t   _last_wifi_on           = -1;    // what the [WiFi] button shows: -1 not drawn
static uint32_t _last_wifi_tap_ms       = 0;
static uint32_t _last_roster_tap_ms     = 0;
static char     _last_clock[48]         = "";    // what the clock row shows; "" = no row yet
static uint32_t _last_clock_tap_ms      = 0;
static char     _last_boosters[96]      = "";
static uint32_t _last_boosters_ms       = 0;

// ---- Small drawing helpers --------------------------------------------------------------

static void _clear_value_area(int16_t y, int16_t w, int16_t h) {

    DisplayUi_tft().fillRect(VALUE_X, y, w, h, TFT_BLACK);
}

// Why [Track Power] shows off (the line below it).
#define TRACK_OFF_BY_LAYOUT      0   // the layout's Emergency Off (or off since start-up, with the layout)
#define TRACK_OFF_SHORT          1
#define TRACK_OFF_WATCHDOG       2
#define TRACK_OFF_FIRMWARE       3
#define TRACK_OFF_BY_DISTRICT    4   // [Track Power], the Boosters page or `booster 0 off`: this district alone

// Draws a power button, [Track Power] at BUTTON_X or [Layout Power] at LAYOUT_BUTTON_X, in its current
// state -- redrawn only when that state changes (its label/color follow it 1:1). Color is the STATUS
// convention (green = on, red = off), reversed from an earlier cut that colored it by the ACTION a tap
// would take (red = on/tap-to-turn-off) -- the user asked for this the other way round, 2026-09-22.
static void _draw_power_button(int16_t x, bool power_on) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(x, BUTTON_Y, BUTTON_W, BUTTON_H);

    uint32_t bg = power_on ? TFT_DARKGREEN : TFT_RED;
    const char *label = power_on ? "ON" : "OFF";

    tft.fillRect(x, BUTTON_Y, BUTTON_W, BUTTON_H, bg);
    tft.drawRect(x, BUTTON_Y, BUTTON_W, BUTTON_H, TFT_WHITE);

    tft.setTextDatum(MC_DATUM);   // middle-centre
    tft.setTextColor(TFT_WHITE, bg);
    tft.drawString(label, x + BUTTON_W / 2, BUTTON_Y + BUTTON_H / 2, 4);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

// [WiFi], drawn where the row's label would be (a Pico 2 W build): green while WiFi is set on,
// grey while it is off.
static void _draw_wifi_button(bool on) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(COL_LABEL_X, WIFI_BTN_Y, WIFI_BTN_W, WIFI_BTN_H);
    uint32_t bg = on ? TFT_DARKGREEN : TFT_DARKGREY;

    tft.fillRect(COL_LABEL_X, WIFI_BTN_Y, WIFI_BTN_W, WIFI_BTN_H, bg);
    tft.drawRect(COL_LABEL_X, WIFI_BTN_Y, WIFI_BTN_W, WIFI_BTN_H, TFT_WHITE);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_WHITE, bg);
    tft.drawString("WiFi", COL_LABEL_X + WIFI_BTN_W / 2, WIFI_BTN_Y + WIFI_BTN_H / 2, 4);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

// The Boosters row's place (Phase 16): below Roster when there is one.
static int16_t _boosters_row_y(void) {

    return CallbacksHub_wifi_supported() ? ROW_BOOSTERS_Y_W : ROW_BOOSTERS_Y;
}

// [Boosters], drawn where the row's label would be: opens the Boosters page.
static void _draw_boosters_button(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    int16_t y = (int16_t)(_boosters_row_y() - 9);
    DisplayUi_Steady steady(COL_LABEL_X, y, BOOSTERS_BTN_W, BOOSTERS_BTN_H);

    tft.fillRect(COL_LABEL_X, y, BOOSTERS_BTN_W, BOOSTERS_BTN_H, TFT_NAVY);
    tft.drawRect(COL_LABEL_X, y, BOOSTERS_BTN_W, BOOSTERS_BTN_H, TFT_WHITE);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_NAVY);
    tft.drawString("Boosters", COL_LABEL_X + BOOSTERS_BTN_W / 2, y + BOOSTERS_BTN_H / 2, 4);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

// [Roster], drawn where the row's label would be (a Pico 2 W build).
static void _draw_roster_button(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(ROSTER_BTN_X, ROSTER_BTN_Y, ROSTER_BTN_W, ROSTER_BTN_H);

    tft.fillRect(ROSTER_BTN_X, ROSTER_BTN_Y, ROSTER_BTN_W, ROSTER_BTN_H, TFT_NAVY);
    tft.drawRect(ROSTER_BTN_X, ROSTER_BTN_Y, ROSTER_BTN_W, ROSTER_BTN_H, TFT_WHITE);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_NAVY);
    tft.drawString("Roster", ROSTER_BTN_X + ROSTER_BTN_W / 2, ROSTER_BTN_Y + ROSTER_BTN_H / 2, 4);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

// The fast clock, top right: the time as a button (green: running, maroon: stopped) and the rate to
// its right. Drawn only once a clock has reported.
static void _draw_clock(uint8_t hour, uint8_t minute, bool running, int16_t rate) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(CLOCK_BTN_X, CLOCK_BTN_Y, UI_CONTENT_W - CLOCK_BTN_X, CLOCK_BTN_H + 1);

    tft.fillRect(CLOCK_BTN_X, CLOCK_BTN_Y, UI_CONTENT_W - CLOCK_BTN_X, CLOCK_BTN_H + 1, TFT_BLACK);

    char time[12];

    if (ConfigMemHelper_clock_24h()) {
        snprintf(time, sizeof(time), "%u:%02u", (unsigned)hour, (unsigned)minute);
    } else {
        snprintf(time, sizeof(time), "%u:%02u %s", (unsigned)((hour % 12) ? (hour % 12) : 12), (unsigned)minute, hour < 12 ? "AM" : "PM");
    }

    uint32_t bg = running ? TFT_DARKGREEN : TFT_MAROON;
    tft.fillRect(CLOCK_BTN_X, CLOCK_BTN_Y, CLOCK_BTN_W, CLOCK_BTN_H, bg);
    tft.drawRect(CLOCK_BTN_X, CLOCK_BTN_Y, CLOCK_BTN_W, CLOCK_BTN_H, TFT_WHITE);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_WHITE, bg);
    tft.drawString(time, CLOCK_BTN_X + CLOCK_BTN_W / 2, CLOCK_BTN_Y + CLOCK_BTN_H / 2, 4);

    // The rate: quarters, 4 = real time ("x1"); JMRI's usual fast clock is "x4".
    char rate_text[12];
    int16_t r = (rate < 0) ? (int16_t)-rate : rate;
    snprintf(rate_text, sizeof(rate_text), "x%s%d%s", rate < 0 ? "-" : "", r / 4,
             (r % 4) ? (r % 4 == 2 ? ".5" : (r % 4 == 1 ? ".25" : ".75")) : "");
    tft.setTextDatum(ML_DATUM);
    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    tft.drawString(rate_text, CLOCK_BTN_X + CLOCK_BTN_W + 12, CLOCK_BTN_Y + CLOCK_BTN_H / 2, 4);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static bool _touch_in_button(int16_t button_x, int x, int y) {

    return x >= button_x && x < button_x + BUTTON_W && y >= BUTTON_Y && y < BUTTON_Y + BUTTON_H;
}

// ---- Per-field redraw, each called only when its own cached value changed -------------------

static void _redraw_power(bool power_on, uint8_t hold_reason) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    _draw_power_button(BUTTON_X, power_on);

    DisplayUi_Steady steady(VALUE_X, ROW_POWER_REASON_Y, TRACK_REASON_W, VALUE_H);
    _clear_value_area(ROW_POWER_REASON_Y, TRACK_REASON_W, VALUE_H);

    if (!power_on) {

        const char *why = "the layout's Emergency Off";
        if (hold_reason == TRACK_OFF_SHORT) why = "short circuit";
        else if (hold_reason == TRACK_OFF_WATCHDOG) why = "watchdog reset";
        else if (hold_reason == TRACK_OFF_FIRMWARE) why = "firmware upgrade";
        else if (hold_reason == TRACK_OFF_BY_DISTRICT) why = "switched off for this district only";

        tft.setTextColor(TFT_YELLOW, TFT_BLACK);
        tft.drawString(why, VALUE_X, ROW_POWER_REASON_Y, 2);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
    }
}

// [Layout Power] and, while the layout is off, who switched it off (the line below the button).
static void _redraw_layout(bool layout_on, layout_power_why_t why) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    _draw_power_button(LAYOUT_BUTTON_X, layout_on);

    DisplayUi_Steady steady(LAYOUT_BUTTON_X, ROW_POWER_REASON_Y, LAYOUT_REASON_W, VALUE_H);
    tft.fillRect(LAYOUT_BUTTON_X, ROW_POWER_REASON_Y, LAYOUT_REASON_W, VALUE_H, TFT_BLACK);

    if (!layout_on) {

        const char *text = "Emergency Off from LCC";   // JMRI's button, a booster's trip, any node
        if (why == LAYOUT_POWER_FROM_BUTTON) text = "switched off here";
        else if (why == LAYOUT_POWER_AT_START) text = "off since start-up";
        else if (why == LAYOUT_POWER_BY_SHORT_CIRCUIT) text = "short circuit here";
        else if (why == LAYOUT_POWER_BY_WATCHDOG) text = "watchdog reset here";
        else if (why == LAYOUT_POWER_BY_FIRMWARE_UPGRADE) text = "firmware upgrade";
        else if (why == LAYOUT_POWER_FOR_REBOOT) text = "rebooting";

        tft.setTextColor(TFT_YELLOW, TFT_BLACK);
        tft.drawString(text, LAYOUT_BUTTON_X, ROW_POWER_REASON_Y, 2);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
    }
}

// Peak deliberately not shown: it is the single highest instantaneous sample in the window,
// which on a DCC track is dominated by switching-edge transients (PH toggling, RailCom cutout
// edges), not the loco's actual draw -- confirmed not useful here 2026-09-22 (the user: does
// not scale with average as loco speed rises, where average does). Still exactly what the
// Phase 5 short-circuit trip threshold should be watching; this screen just isn't the place for
// it. CallbacksProtect_main_current_ma() still returns it (unused here) in case a future caller
// wants it -- not worth trimming the accessor over one unused display field.
// On a board that measures its supply (alt v2, Phase 11b) the row also shows a voltage, in tenths
// of a volt: the track voltage estimate while the main track is on, the supply while it is off
// (a supply sagging during a short says a lot). volt_dv 0xFFFF = none.
static void _redraw_current(bool valid, uint32_t avg_ma, uint16_t volt_dv, bool volt_is_supply) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(VALUE_X, ROW_CURRENT_Y, VALUE_W, VALUE_H);

    _clear_value_area(ROW_CURRENT_Y, VALUE_W, VALUE_H);

    char buf[48];

    if (!valid) {
        snprintf(buf, sizeof(buf), "no reading yet");
    } else {
        snprintf(buf, sizeof(buf), "%u mA", (unsigned)avg_ma);
    }

    if (volt_dv != 0xFFFF) {
        size_t n = strlen(buf);
        snprintf(buf + n, sizeof(buf) - n, "   %u.%u V%s", (unsigned)(volt_dv / 10), (unsigned)(volt_dv % 10),
                 volt_is_supply ? " supply" : "");
    }

    tft.drawString(buf, VALUE_X, ROW_CURRENT_Y, 4);
}

// [RailCom], where the row's label would be: black and white (the user, 2026-10-05), inverted for
// a moment after a tap.
static void _draw_railcom_button(bool inverted) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(COL_LABEL_X, RAILCOM_BTN_Y, RAILCOM_BTN_W, RAILCOM_BTN_H);
    uint32_t bg = inverted ? TFT_WHITE : TFT_BLACK;
    uint32_t fg = inverted ? TFT_BLACK : TFT_WHITE;

    tft.fillRect(COL_LABEL_X, RAILCOM_BTN_Y, RAILCOM_BTN_W, RAILCOM_BTN_H, bg);
    tft.drawRect(COL_LABEL_X, RAILCOM_BTN_Y, RAILCOM_BTN_W, RAILCOM_BTN_H, TFT_WHITE);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(fg, bg);
    tft.drawString("RailCom", COL_LABEL_X + RAILCOM_BTN_W / 2, RAILCOM_BTN_Y + RAILCOM_BTN_H / 2, 4);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

#if defined(DCC_COMPILE_RAILCOM)

// A DCC Detection address as the row shows it: "3 (S)", "143 (L)", "5 (C)".
static void _railcom_address(uint16_t raw14, char *buf, size_t len) {

    uint8_t high = (uint8_t)(raw14 >> 8);

    if (high == DCC_DETECTOR_SHORT_ADDRESS_PREFIX) {
        snprintf(buf, len, "%u (S)", (unsigned)(raw14 & 0xFF));
    } else if (high == DCC_DETECTOR_CONSIST_ADDRESS_PREFIX) {
        snprintf(buf, len, "%u (C)", (unsigned)(raw14 & 0xFF));
    } else {
        snprintf(buf, len, "%u (L)", (unsigned)raw14);
    }
}

// "12 s ago", "5 min ago", "2 h ago".
static void _ago(uint32_t at_ms, char *buf, size_t len) {

    uint32_t s = (millis() - at_ms) / 1000;

    if (s < 60) {
        snprintf(buf, len, "%lu s ago", (unsigned long)s);
    } else if (s < 3600) {
        snprintf(buf, len, "%lu min ago", (unsigned long)(s / 60));
    } else {
        snprintf(buf, len, "%lu h ago", (unsigned long)(s / 3600));
    }
}

// The row's two texts: the addresses present (font 4), and when (font 2). With the main track off
// RailCom hears nothing, so the row says that rather than "none on track" (2026-10-29, the user);
// what is still present then leaves at the presence timeout.
static void _railcom_texts(char *main, size_t main_len, char *detail, size_t detail_len) {

    presence_event_view_t present[4];
    uint8_t count = CallbacksPresence_present(present, 4);
    presence_event_view_t last;
    bool have_last = CallbacksPresence_last(&last);
    bool track_on = CallbacksPower_main_track_is_on();
    char addr[16], ago[16], ago2[16];

    detail[0] = '\0';

    if (!track_on && count > 0) {

        snprintf(main, main_len, "cannot read: track off");
        _railcom_address(present[0].raw14, addr, sizeof(addr));
        if (count > 1) {
            snprintf(detail, detail_len, "%s +%u listed until the presence timeout", addr, (unsigned)(count - 1));
        } else {
            snprintf(detail, detail_len, "%s listed until the presence timeout", addr);
        }
        return;
    }

    if (count == 0) {

        snprintf(main, main_len, track_on ? "none on track" : "cannot read: track off");

        if (have_last && !last.present) {
            _railcom_address(last.raw14, addr, sizeof(addr));
            _ago(last.entered_ms, ago, sizeof(ago));
            _ago(last.left_ms, ago2, sizeof(ago2));
            snprintf(detail, detail_len, "last: %s, entered %s, left %s", addr, ago, ago2);
        } else {
            snprintf(detail, detail_len, "nothing heard since boot");
        }
        return;
    }

    main[0] = '\0';

    for (uint8_t i = 0; i < count && i < 4; i++) {
        _railcom_address(present[i].raw14, addr, sizeof(addr));
        size_t n = strlen(main);
        snprintf(main + n, main_len - n, "%s%s", i ? ", " : "", addr);
    }

    if (count > 4) {
        size_t n = strlen(main);
        snprintf(main + n, main_len - n, " +%u", (unsigned)(count - 4));
    }

    _ago(present[0].entered_ms, ago, sizeof(ago));

    if (count > 1) {
        _railcom_address(present[0].raw14, addr, sizeof(addr));
        snprintf(detail, detail_len, "%s entered %s", addr, ago);
    } else {
        snprintf(detail, detail_len, "entered %s", ago);
    }

    // The last event was a locomotive leaving: say that too.
    if (have_last && !last.present) {
        _railcom_address(last.raw14, addr, sizeof(addr));
        _ago(last.left_ms, ago2, sizeof(ago2));
        size_t n = strlen(detail);
        snprintf(detail + n, detail_len - n, "; %s left %s", addr, ago2);
    }
}

#endif /* DCC_COMPILE_RAILCOM */

// The row: the main text redrawn only when it changes, the small text behind it on its own.
static void _redraw_railcom(const char *main, const char *detail, bool main_changed) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(VALUE_X, ROW_RAILCOM_Y, VALUE_W, VALUE_H);

    if (main_changed) {
        _clear_value_area(ROW_RAILCOM_Y, VALUE_W, VALUE_H);
        tft.drawString(main, VALUE_X, ROW_RAILCOM_Y, 4);
        _railcom_detail_x = (int16_t)(VALUE_X + tft.textWidth(main, 4) + 20);
    } else {
        tft.fillRect(_railcom_detail_x, ROW_RAILCOM_Y, UI_CONTENT_W - 20 - _railcom_detail_x, 30, TFT_BLACK);
    }

    // Cut at the screen's edge.
    char fitted[96];
    strncpy(fitted, detail, sizeof(fitted) - 1);
    fitted[sizeof(fitted) - 1] = '\0';

    size_t n = strlen(fitted);
    while (n > 0 && tft.textWidth(fitted, 2) > UI_CONTENT_W - 20 - _railcom_detail_x) {
        fitted[--n] = '\0';
    }

    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    tft.drawString(fitted, _railcom_detail_x, ROW_RAILCOM_Y + 8, 2);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static const char *_reason_text(cv_result_reason_t reason) {

    switch (reason) {

        case CV_RESULT_NO_LOCO:        return "no locomotive";
        case CV_RESULT_NO_ACK:         return "no ACK";
        case CV_RESULT_VERIFY_FAILED:  return "did not verify";
        case CV_RESULT_NO_RAILCOM:     return "no RailCom reply";
        case CV_RESULT_POWER_OFF:      return "track power off";
        case CV_RESULT_SHORT:          return "short circuit";
        case CV_RESULT_BUSY:           return "busy";
        default:                       return "error";

    }
}

// [Programming], where the row's label would be: green while in service mode with the track
// powered, black otherwise, like [RailCom] (the user, 2026-10-29; grey before).
static void _draw_programming_button(bool on) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(COL_LABEL_X, PROG_BTN_Y, PROG_BTN_W, PROG_BTN_H);
    uint32_t bg = on ? TFT_DARKGREEN : TFT_BLACK;

    tft.fillRect(COL_LABEL_X, PROG_BTN_Y, PROG_BTN_W, PROG_BTN_H, bg);
    tft.drawRect(COL_LABEL_X, PROG_BTN_Y, PROG_BTN_W, PROG_BTN_H, TFT_WHITE);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_WHITE, bg);
    tft.drawString("Programming", COL_LABEL_X + PROG_BTN_W / 2, PROG_BTN_Y + PROG_BTN_H / 2, 4);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

// The last CV result (the row cannot show one in progress: the display stays off its buses
// while the programming track is measuring -- callbacks_cv_activity.h), or else the track's
// power: "idle", "off" or "off: short circuit".
static void _redraw_programming(bool show, const cv_last_result_t *r, uint8_t track) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(VALUE_X, ROW_PROGRAM_Y, VALUE_W, VALUE_H);

    _clear_value_area(ROW_PROGRAM_Y, VALUE_W, VALUE_H);

    if (!show) {
        if (track == PROG_TRACK_CUT) {
            tft.setTextColor(TFT_YELLOW, TFT_BLACK);
            tft.drawString("off: short circuit", VALUE_X, ROW_PROGRAM_Y, 4);
            tft.setTextColor(TFT_WHITE, TFT_BLACK);
        } else {
            tft.drawString(track == PROG_TRACK_OFF ? "off" : "idle", VALUE_X, ROW_PROGRAM_Y, 4);
        }
        return;
    }

    char where[16] = "";
    if (r->pom) {
        snprintf(where, sizeof(where), "POM %u: ", (unsigned)r->address);
    }

    const char *op = r->is_write ? "write" : "read";
    char buf[64];

    if (r->reason == CV_RESULT_OK) {
        snprintf(buf, sizeof(buf), "%s%s CV %u = %u%s", where, op, (unsigned)r->cv, (unsigned)r->value, r->is_write ? " OK" : "");
    } else {
        snprintf(buf, sizeof(buf), "%s%s CV %u: %s", where, op, (unsigned)r->cv, _reason_text(r->reason));
    }

    if (r->reason != CV_RESULT_OK) {
        tft.setTextColor(TFT_YELLOW, TFT_BLACK);
    }
    tft.drawString(buf, VALUE_X, ROW_PROGRAM_Y, 4);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static void _redraw_locos(uint8_t count, uint8_t ceiling) {

    DisplayUi_Steady steady(VALUE_X, ROW_LOCOS_Y, VALUE_W, VALUE_H);
    _clear_value_area(ROW_LOCOS_Y, VALUE_W, VALUE_H);

    char buf[24];
    snprintf(buf, sizeof(buf), "%u / %u active", (unsigned)count, (unsigned)ceiling);
    DisplayUi_tft().drawString(buf, VALUE_X, ROW_LOCOS_Y, 4);
}

// ---- The page ------------------------------------------------------------------------------

static void _enter(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();

    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setTextDatum(TL_DATUM);

    tft.drawString("LCC Command Station", COL_LABEL_X, ROW_TITLE_Y, 4);

    tft.drawString("Track Power:",  COL_LABEL_X, ROW_POWER_Y,   4);
    tft.drawString("Layout Power:", LAYOUT_LABEL_X, ROW_POWER_Y, 4);
    tft.drawString("Track Current:", COL_LABEL_X, ROW_CURRENT_Y, 4);
    tft.drawString("Locomotives:",  COL_LABEL_X, ROW_LOCOS_Y,   4);

    if (CallbacksHub_wifi_supported()) {
        _last_wifi_on = -1;                          // [WiFi] is drawn by run()
        _draw_roster_button();
    }

    _railcom_btn_inverted = -1;                      // [RailCom] is drawn by run()
    _last_prog_btn_on = -1;                          // so is [Programming]
    _draw_boosters_button();                         // Phase 16

    _first_draw = true;
}

static void _run(void) {

    bool power_on = CallbacksPower_main_track_is_on();
    uint8_t hold_reason = TRACK_OFF_BY_LAYOUT;
    if (!power_on) {
        if (CallbacksPower_held_for_firmware_upgrade()) hold_reason = TRACK_OFF_FIRMWARE;
        else if (CallbacksPower_held_by_watchdog())      hold_reason = TRACK_OFF_WATCHDOG;
        else if (CallbacksPower_short_circuit_latched()) hold_reason = TRACK_OFF_SHORT;
        else if (CallbacksPower_off_by_district())       hold_reason = TRACK_OFF_BY_DISTRICT;
    }

    if (_first_draw || power_on != _last_power_on || hold_reason != _last_hold_reason_shown) {
        _redraw_power(power_on, hold_reason);
        _last_power_on = power_on;
        _last_hold_reason_shown = hold_reason;
    }

    // [Layout Power]: the layout as JMRI sees it (Core 0's, like this page).
    bool layout_on = CallbacksPower_layout_is_on();
    layout_power_why_t layout_why = CallbacksPower_layout_why();

    if (_first_draw || _last_layout_on != (int8_t)layout_on || (!layout_on && _last_layout_why != (uint8_t)layout_why)) {
        _redraw_layout(layout_on, layout_why);
        _last_layout_on = (int8_t)layout_on;
        _last_layout_why = (uint8_t)layout_why;
    }

    // peak_ma is fetched (the accessor returns both) but deliberately not used here -- see
    // _redraw_current()'s own comment. Not compared for change-detection either: it is noisier
    // than the average and comparing it would redraw this row more often than the number
    // actually shown here changes.
    uint32_t current_avg_ma = 0, current_peak_ma = 0;
    bool current_valid = CallbacksProtect_main_current_ma(&current_peak_ma, &current_avg_ma);

    uint16_t volt_dv = 0xFFFF;
    uint32_t supply_mv = 0, track_mv = 0;

    if (CallbacksProtect_voltages_mv(&supply_mv, &track_mv)) {
        volt_dv = (uint16_t)(((power_on ? track_mv : supply_mv) + 50) / 100);
    }

    if (_first_draw || current_valid != _last_current_valid || current_avg_ma != _last_current_avg_ma
            || volt_dv != _last_volt_dv) {
        _redraw_current(current_valid, current_avg_ma, volt_dv, !power_on);
        _last_current_valid = current_valid;
        _last_current_avg_ma = current_avg_ma;
        _last_volt_dv = volt_dv;
    }

    // RailCom: the button, and the row once a second (its "... ago" text).
    bool inverted = _railcom_tap_ms != 0 && millis() - _railcom_tap_ms < RAILCOM_FLASH_MS;

    if (_railcom_btn_inverted != (int8_t)inverted) {
        _draw_railcom_button(inverted);
        _railcom_btn_inverted = (int8_t)inverted;
    }

    if (_first_draw || millis() - _last_railcom_ms >= RAILCOM_DETAIL_MS) {

        char main[64], detail[96];

#if defined(DCC_COMPILE_RAILCOM)
        _railcom_texts(main, sizeof(main), detail, sizeof(detail));
#else
        snprintf(main, sizeof(main), "not in this build");
        detail[0] = '\0';
#endif

        bool main_changed = _first_draw || strcmp(main, _last_railcom_main) != 0;

        if (main_changed || strcmp(detail, _last_railcom_detail) != 0) {
            _redraw_railcom(main, detail, main_changed);
            strncpy(_last_railcom_main, main, sizeof(_last_railcom_main) - 1);
            strncpy(_last_railcom_detail, detail, sizeof(_last_railcom_detail) - 1);
        }

        _last_railcom_ms = millis();
    }

    // Programming: the button (service mode), and the row (the last result, or the track's power).
    // Read across from Core 1 for display only: plain flags, one writer.
    bool prog_cut = CallbacksProtect_service_track_is_cut();
    bool prog_on = DccApplicationCommandStationServiceTrack_is_service_mode_active() && !prog_cut
            && RP2350DccDriver_svc_track_powered();
    uint8_t prog_track = prog_cut ? PROG_TRACK_CUT : (RP2350DccDriver_svc_track_powered() ? PROG_TRACK_IDLE : PROG_TRACK_OFF);

    if (_last_prog_btn_on != (int8_t)prog_on) {
        _draw_programming_button(prog_on);
        _last_prog_btn_on = (int8_t)prog_on;
    }

    cv_last_result_t prog;
    uint32_t prog_generation = 0;
    bool prog_have = CallbacksCvActivity_last_result(&prog, &prog_generation);
    bool prog_show = prog_have && (millis() - prog.at_ms) < PROG_RESULT_SHOW_MS;

    if (_first_draw || prog_show != _last_prog_shown || (prog_show && prog_generation != _last_prog_generation)
            || (!prog_show && prog_track != _last_prog_track)) {
        _redraw_programming(prog_show, &prog, prog_track);
        _last_prog_shown = prog_show;
        _last_prog_generation = prog_generation;
        _last_prog_track = prog_track;
    }

    uint8_t locos_count = CallbacksTrain_active_count();
    uint8_t locos_ceiling = CallbacksTrain_active_ceiling();

    if (_first_draw || locos_count != _last_locos_count || locos_ceiling != _last_locos_ceiling) {
        _redraw_locos(locos_count, locos_ceiling);
        _last_locos_count = locos_count;
        _last_locos_ceiling = locos_ceiling;
    }

    // WiFi (a Pico 2 W build): its status line, checked once a second.
    if (CallbacksHub_wifi_supported() && (_first_draw || millis() - _last_wifi_ms >= WIFI_REDRAW_MS)) {

        bool wifi_on = ConfigMemHelper_wifi_on();

        if (_last_wifi_on != (int8_t)wifi_on) {
            _draw_wifi_button(wifi_on);
            _last_wifi_on = (int8_t)wifi_on;
        }

        char wifi[sizeof(_last_wifi)];
        CallbacksHub_wifi_status(wifi, sizeof(wifi));
        _last_wifi_ms = millis();

        if (_first_draw || strcmp(wifi, _last_wifi) != 0) {
            // The access point's line (its name, password and address, 17c) is too long for font 4.
            uint8_t font = (DisplayUi_tft().textWidth(wifi, 4) <= VALUE_W) ? 4 : 2;
            DisplayUi_Steady steady(VALUE_X, ROW_WIFI_Y, VALUE_W, VALUE_H);
            _clear_value_area(ROW_WIFI_Y, VALUE_W, VALUE_H);
            DisplayUi_tft().drawString(wifi, VALUE_X, ROW_WIFI_Y + (font == 2 ? 6 : 0), font);
            strncpy(_last_wifi, wifi, sizeof(_last_wifi) - 1);
        }

        // Roster (Phase 15b), checked with the WiFi row.
        char roster[56];

        if (JmriLink_status(roster, sizeof(roster)) && (_first_draw || strcmp(roster, _last_roster) != 0)) {
            DisplayUi_Steady steady(VALUE_X, ROW_ROSTER_Y, VALUE_W, VALUE_H);
            _clear_value_area(ROW_ROSTER_Y, VALUE_W, VALUE_H);
            DisplayUi_tft().drawString(roster, VALUE_X, ROW_ROSTER_Y, 4);
            strncpy(_last_roster, roster, sizeof(_last_roster) - 1);
        }
    }

    // Boosters (Phase 16): the one-line synopsis, once a second.
    if (_first_draw || millis() - _last_boosters_ms >= BOOSTERS_REDRAW_MS) {

        char boosters[sizeof(_last_boosters)];
        CallbacksBoosters_synopsis(boosters, sizeof(boosters));
        _last_boosters_ms = millis();

        if (_first_draw || strcmp(boosters, _last_boosters) != 0) {
            int16_t y = _boosters_row_y();
            uint8_t font = (DisplayUi_tft().textWidth(boosters, 4) <= VALUE_W) ? 4 : 2;
            DisplayUi_Steady steady(VALUE_X, y, VALUE_W, VALUE_H);
            _clear_value_area(y, VALUE_W, VALUE_H);
            DisplayUi_tft().drawString(boosters, VALUE_X, y + (font == 2 ? 6 : 0), font);
            strncpy(_last_boosters, boosters, sizeof(_last_boosters) - 1);
        }
    }

    // The fast clock, once one has reported (both builds).
    {
        uint8_t hour, minute;
        bool running;
        int16_t rate;

        if (CallbacksClock_get(&hour, &minute, &running, &rate)) {

            char key[48];
            snprintf(key, sizeof(key), "%u:%u %d %d %d", hour, minute, (int)running, (int)rate, (int)ConfigMemHelper_clock_24h());

            if (_first_draw || strcmp(key, _last_clock) != 0) {
                _draw_clock(hour, minute, running, rate);
                strncpy(_last_clock, key, sizeof(_last_clock) - 1);
            }
        }
    }

    _first_draw = false;
}

static void _touch(int x, int y) {

    // The fast clock: stop or start it (only once one has reported and its row is drawn).
    if (_last_clock[0] && x >= CLOCK_BTN_X && x < CLOCK_BTN_X + CLOCK_BTN_W
            && y >= CLOCK_BTN_Y && y < CLOCK_BTN_Y + CLOCK_BTN_H) {

        if (millis() - _last_clock_tap_ms >= CLOCK_DEBOUNCE_MS) {
            CallbacksClock_toggle();
            _last_clock_tap_ms = millis();
        }
        return;
    }

    // [RailCom]: announce what is present to LCC again, and print the presence report.
    if (x >= COL_LABEL_X && x < COL_LABEL_X + RAILCOM_BTN_W && y >= RAILCOM_BTN_Y && y < RAILCOM_BTN_Y + RAILCOM_BTN_H) {

        if (millis() - _railcom_tap_ms >= ROSTER_DEBOUNCE_MS) {
#if defined(DCC_COMPILE_RAILCOM)
            CallbacksPresence_request_reannounce();
#endif
            _railcom_tap_ms = millis();
        }
        return;
    }

    // [Programming]: enter service mode or leave it, as the console's `enter` / `exit` (typed: both
    // run on Core 1). What the button shows decides which.
    if (x >= COL_LABEL_X && x < COL_LABEL_X + PROG_BTN_W && y >= PROG_BTN_Y && y < PROG_BTN_Y + PROG_BTN_H) {

        if (millis() - _last_prog_tap_ms >= ROSTER_DEBOUNCE_MS) {
            ConsoleOut_type(_last_prog_btn_on == 1 ? "exit" : "enter");
            _last_prog_tap_ms = millis();
        }
        return;
    }

    // [WiFi] (a Pico 2 W build): switch WiFi on or off.
    if (CallbacksHub_wifi_supported() && x >= COL_LABEL_X && x < COL_LABEL_X + WIFI_BTN_W
            && y >= WIFI_BTN_Y && y < WIFI_BTN_Y + WIFI_BTN_H) {

        if (millis() - _last_wifi_tap_ms >= ROSTER_DEBOUNCE_MS) {
            ConfigMemHelper_set_wifi_on(!ConfigMemHelper_wifi_on());
            _last_wifi_tap_ms = millis();
            _last_wifi_ms = 0;   // redraw the row on the next pass
        }
        return;
    }

    // [Boosters] (Phase 16): the Boosters page.
    if (x >= COL_LABEL_X && x < COL_LABEL_X + BOOSTERS_BTN_W && y >= _boosters_row_y() - 9
            && y < _boosters_row_y() - 9 + BOOSTERS_BTN_H) {

        DisplayUi_open(&PageBoosters);
        return;
    }

    // [Roster] (a Pico 2 W build): read JMRI's roster and turnouts again.
    if (CallbacksHub_wifi_supported() && x >= ROSTER_BTN_X && x < ROSTER_BTN_X + ROSTER_BTN_W
            && y >= ROSTER_BTN_Y && y < ROSTER_BTN_Y + ROSTER_BTN_H) {

        if (millis() - _last_roster_tap_ms >= ROSTER_DEBOUNCE_MS) {
            JmriLink_request_reload();
            _last_roster_tap_ms = millis();
            _last_wifi_ms = 0;   // redraw the row on the next pass: it shows "reading"
        }
        return;
    }

    // [Layout Power]: the whole layout, as JMRI's power button (Emergency Off / Clear Emergency Off).
    if (_touch_in_button(LAYOUT_BUTTON_X, x, y)) {

        if (millis() - _last_layout_toggle_ms >= TOUCH_DEBOUNCE_MS) {
            CallbacksPower_layout_toggle();
            _last_layout_toggle_ms = millis();
        }
        return;
    }

    // [Track Power]: this station's main track alone, nothing sent on LCC.
    if (!_touch_in_button(BUTTON_X, x, y)) {
        return;
    }

    if (millis() - _last_toggle_ms < TOUCH_DEBOUNCE_MS) {
        return;
    }

    CallbacksPower_district_toggle();
    _last_toggle_ms = millis();
}

const ui_page_t PageStatus = { "Status", _enter, _run, _touch, NULL, NULL };

#endif /* STATUS_DISPLAY_ENABLED */
