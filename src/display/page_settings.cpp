/*
 * page_settings.cpp -- the Settings page (2026-10-05, the user's list): opened from the gear in the
 * Console page's top right corner (DisplayUi_open(), display_ui.h), and closed by the cross in the
 * same place, or by any tab.
 *
 *   Options, each a button showing its setting; a tap switches it (stored, and applied at once):
 *     - USB port: the serial console or the LCC hub for JMRI (moved here from the Console page);
 *     - Debug Messages: the console's Rx/Tx line for every CAN frame, shown or hidden (hidden by
 *       default since 2026-10-13; the button was "LCC traffic" until then);
 *     - Fast clock: 12 hour (AM/PM) or 24 hour, on the Status page;
 *     - RailCom live: the console's `rcverbose` (one line per RailCom cutout; not stored).
 *   WiFi (a Pico 2 W build; Phase 17a, redone in 17c):
 *     - [Network Credentials], two columns wide, shows the network name and whether a password is
 *       set; a tap opens the keyboard (page_keyboard.cpp) with both, and OK stores both together
 *       (ConfigMemHelper_set_wifi_credentials()), applied at once;
 *     - [WiFi] cycles Off -> On -> Access Point; the choice is applied once no tap has followed for
 *       3 s (ConfigMemHelper_choose_wifi_mode()), so stepping past a value never applies it, and
 *       the button shows the waiting choice meanwhile;
 *     - [Web Page] (Phase 17d) cycles Open -> Settings Only -> Closed, applied the same way
 *       (ConfigMemHelper_choose_web_mode()), so passing Settings Only never opens the page.
 *   Console commands: a tap types the command into the console (ConsoleOut_type()) and shows the
 *     Console page, where its output appears: cfg, cvstatus, rcstats, enter + detect (the
 *     programming track), and on a Pico 2 W build roster and turnouts.
 *   Restart: reboot, cfgdefaults and factoryreset, each after a Yes/No dialog, then the Console page.
 *
 * Every action goes through the console command that does it (typed, or the same ConfigMemHelper
 * call), so the Console page and a USB console log it like a typed one.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "display_ui.h"

#if defined(STATUS_DISPLAY_ENABLED)

#include "Arduino.h"

#include "../console_out.h"
#include "../railcom_datagram_decoder.h"     // DCC_COMPILE_RAILCOM, the `rcverbose` state
#include "../application_callbacks/callbacks_hub.h"
#include "../application_callbacks/callbacks_can.h"
#include "../config/config_mem_helper.h"

// ---- Layout --------------------------------------------------------------------------------

#define HDR_H              60
#define CLOSE_CX           984      // the cross: where the Console page's gear is
#define CLOSE_CY           (HDR_H / 2)
#define CLOSE_HIT_X0       940

#define COL_X0             22
#define COL_STEP           250
#define BTN_W              230
#define BTN_H              66

// Five rows of buttons above the page bar (y 536): the WiFi row (Phase 17a) moved the others up.
#define SEC_OPTIONS_Y      68
#define ROW_OPTIONS_Y      86
#define SEC_WIFI_Y         162
#define ROW_WIFI_Y         180
#define SEC_COMMANDS_Y     256
#define ROW_COMMANDS_Y     274
#define ROW_COMMANDS2_Y    348
#define SEC_RESTART_Y      424
#define ROW_RESTART_Y      442

#define TAP_DEBOUNCE_MS    500      // a second toggle would undo the first; the opening tap's chatter

// ---- The buttons ---------------------------------------------------------------------------

typedef enum {

    KIND_TOGGLE,       // shows a setting; a tap switches it
    KIND_TEXT,         // shows a stored text; a tap opens the keyboard to change it
    KIND_CYCLE,        // shows a setting; a tap steps to its next value, applied 3 s after the last tap
    KIND_COMMAND,      // types console commands, then shows the Console page
    KIND_CONFIRM       // the same, after a Yes/No dialog

} kind_enum;

typedef enum {

    ITEM_USB, ITEM_TRAFFIC, ITEM_CLOCK, ITEM_RAILCOM_LIVE,
    ITEM_WIFI_CREDENTIALS, ITEM_WIFI_MODE, ITEM_WEB_MODE,
    ITEM_CFG, ITEM_CVSTATUS, ITEM_RCSTATS, ITEM_DETECT, ITEM_ROSTER, ITEM_TURNOUTS,
    ITEM_REBOOT, ITEM_DEFAULTS, ITEM_FACTORY,
    ITEM_COUNT

} item_enum;

typedef struct {

    kind_enum kind;
    int16_t y;
    uint8_t col;
    const char *label;        // a toggle's, text's or cycle's caption, or a command's name
    const char *small;        // the console command(s), shown small under the name
    const char *command;      // typed into the console; a second one after a '|'
    const char *title;        // KIND_CONFIRM: the dialog
    const char *line1;
    const char *line2;
    uint8_t span;             // the columns it takes; 0 is 1

} item_t;

static const item_t _items[ITEM_COUNT] = {

    { KIND_TOGGLE,  ROW_OPTIONS_Y,   0, "USB port",       NULL, NULL, NULL, NULL, NULL },
    { KIND_TOGGLE,  ROW_OPTIONS_Y,   1, "Debug Messages", NULL, NULL, NULL, NULL, NULL },
    { KIND_TOGGLE,  ROW_OPTIONS_Y,   2, "Fast clock",     NULL, NULL, NULL, NULL, NULL },
    { KIND_TOGGLE,  ROW_OPTIONS_Y,   3, "RailCom live",   NULL, "rcverbose", NULL, NULL, NULL },

    { KIND_TEXT,    ROW_WIFI_Y,      0, "Network Credentials", NULL, NULL, NULL, NULL, NULL, 2 },
    { KIND_CYCLE,   ROW_WIFI_Y,      2, "WiFi",           NULL, NULL, NULL, NULL, NULL },
    { KIND_CYCLE,   ROW_WIFI_Y,      3, "Web Page",       NULL, NULL, NULL, NULL, NULL },

    { KIND_COMMAND, ROW_COMMANDS_Y,  0, "Configuration",  "cfg",          "cfg",          NULL, NULL, NULL },
    { KIND_COMMAND, ROW_COMMANDS_Y,  1, "CV status",      "cvstatus",     "cvstatus",     NULL, NULL, NULL },
    { KIND_COMMAND, ROW_COMMANDS_Y,  2, "RailCom stats",  "rcstats",      "rcstats",      NULL, NULL, NULL },
    { KIND_COMMAND, ROW_COMMANDS_Y,  3, "Detect decoder", "enter, detect", "enter|detect", NULL, NULL, NULL },
    { KIND_COMMAND, ROW_COMMANDS2_Y, 0, "Roster",         "roster",       "roster",       NULL, NULL, NULL },
    { KIND_COMMAND, ROW_COMMANDS2_Y, 1, "Turnouts",       "turnouts",     "turnouts",     NULL, NULL, NULL },

    { KIND_CONFIRM, ROW_RESTART_Y,   0, "Reboot",         "reboot",       "reboot",
      "Reboot the command station?",
      "It restarts at once, with the main track off.",
      "A JMRI connected over USB has to restart its connection." },
    { KIND_CONFIRM, ROW_RESTART_Y,   1, "Config defaults", "cfgdefaults", "cfgdefaults",
      "Settings back to their defaults?",
      "Kept: the node name, the remembered locomotives,",
      "WiFi, the USB port and the web page. Takes effect at once." },
    { KIND_CONFIRM, ROW_RESTART_Y,   2, "Factory reset",  "factoryreset", "factoryreset",
      "Factory reset?",
      "Everything back to defaults, remembered locomotives and WiFi",
      "too; it reboots as an access point. The node ID is kept." },
};

// ---- State ---------------------------------------------------------------------------------

#define NOT_DRAWN          0xFFFFFFFFUL

static bool     _first_draw = true;
static uint32_t _shown[ITEM_COUNT];        // what a toggle, text or choice shows, as drawn (_signature()), or NOT_DRAWN
static int8_t   _confirm = -1;             // the item whose dialog is up, or -1
static uint32_t _entered_ms = 0;
static uint32_t _last_tap_ms = 0;

// ---- Which items this build has -------------------------------------------------------------

static bool _present(item_enum item) {

    switch (item) {

        case ITEM_RAILCOM_LIVE:
        case ITEM_RCSTATS:
#if defined(DCC_COMPILE_RAILCOM)
            return true;
#else
            return false;
#endif

        case ITEM_ROSTER:
        case ITEM_TURNOUTS:
        case ITEM_WIFI_CREDENTIALS:
        case ITEM_WIFI_MODE:
        case ITEM_WEB_MODE:
            return CallbacksHub_wifi_supported();

        default:
            return true;
    }
}

static bool _toggle_state(item_enum item) {

    switch (item) {

        case ITEM_USB:           return CallbacksHub_usb();
        case ITEM_TRAFFIC:       return CallbacksCan_trace_on();
        case ITEM_CLOCK:         return ConfigMemHelper_clock_24h();
#if defined(DCC_COMPILE_RAILCOM)
        case ITEM_RAILCOM_LIVE:  return RailcomDatagramDecoder_get_verbose();
#endif
        default:                 return false;
    }
}

static const char *_toggle_value(item_enum item, bool state) {

    switch (item) {

        case ITEM_USB:           return state ? "JMRI hub" : "Console";
        case ITEM_TRAFFIC:       return state ? "shown" : "hidden";
        case ITEM_CLOCK:         return state ? "24 hour" : "12 hour";
        case ITEM_RAILCOM_LIVE:  return state ? "on" : "off";
        default:                 return "";
    }
}

// A text item's value as shown: the network name, and only whether there is a password.
static const char *_text_value(item_enum item) {

    static char text[CSCFG_LEN_WIFI_SSID + 24];

    if (item != ITEM_WIFI_CREDENTIALS) {
        return "";
    }

    if (!ConfigMemHelper_wifi_ssid()[0]) {
        return "none: access point";
    }

    snprintf(text, sizeof(text), "%s, %s", ConfigMemHelper_wifi_ssid(),
             ConfigMemHelper_wifi_password()[0] ? "password set" : "open");
    return text;
}

// A cycling item's value: the choice still waiting out its 3 s if there is one (*waiting true),
// else the stored setting.
static uint8_t _cycle_value(item_enum item, bool *waiting) {

    uint8_t mode = 0;

    *waiting = false;

    if (item == ITEM_WIFI_MODE) {
        *waiting = ConfigMemHelper_wifi_mode_chosen(&mode);
        if (!*waiting) {
            mode = ConfigMemHelper_wifi_mode();
        }
    } else if (item == ITEM_WEB_MODE) {
        *waiting = ConfigMemHelper_web_mode_chosen(&mode);
        if (!*waiting) {
            mode = ConfigMemHelper_web_mode();
        }
    }

    return mode;
}

static const char *_cycle_name(item_enum item, uint8_t value) {

    if (item == ITEM_WIFI_MODE) {
        switch (value) {
            case CSCFG_WIFI_OFF: return "Off";
            case CSCFG_WIFI_ON:  return "On";
            case CSCFG_WIFI_AP:  return "Access Point";
        }
    } else if (item == ITEM_WEB_MODE) {
        switch (value) {
            case CSCFG_WEB_OPEN:     return "Open";
            case CSCFG_WEB_SETTINGS: return "Settings Only";
            case CSCFG_WEB_CLOSED:   return "Closed";
        }
    }
    return "";
}

// What an item shows, as a number that changes when that does (NOT_DRAWN never: it means not drawn).
static uint32_t _signature(item_enum item) {

    switch (_items[item].kind) {

        case KIND_TOGGLE:        return _toggle_state(item) ? 1 : 0;

        case KIND_CYCLE: {

            bool waiting;
            uint8_t value = _cycle_value(item, &waiting);
            return (uint32_t)value * 2 + (waiting ? 1 : 0);
        }

        case KIND_TEXT: {

            uint32_t h = 2166136261UL;                     // FNV-1a
            for (const char *p = _text_value(item); *p; p++) {
                h = (h ^ (uint8_t)*p) * 16777619UL;
            }
            return h & 0x7FFFFFFFUL;
        }

        default:                 return 0;
    }
}

// ---- Drawing -------------------------------------------------------------------------------

static int _x(const item_t *it) {

    return COL_X0 + it->col * COL_STEP;
}

// A button's width: one column, or (17c's [Network Credentials]) two and the gap between.
static int _w(const item_t *it) {

    return (it->span > 1) ? it->span * COL_STEP - (COL_STEP - BTN_W) : BTN_W;
}

// A button's value under its caption: font 4 if it fits, else font 2, else its start and "..".
static void _draw_value(const char *value, int x, int y, int w) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    const int room = w - 16;

    if (tft.textWidth(value, 4) <= room) {
        tft.drawString(value, x + w / 2, y + 30, 4);
        return;
    }

    char cut[CSCFG_LEN_WIFI_SSID + 24];
    snprintf(cut, sizeof(cut), "%s", value);

    if (tft.textWidth(cut, 2) > room) {

        int dots = tft.textWidth("..", 2);
        size_t n = strlen(cut);

        while (n > 0 && tft.textWidth(cut, 2) + dots > room) {
            cut[--n] = '\0';
        }
        strcat(cut, "..");
    }

    tft.drawString(cut, x + w / 2, y + 36, 2);
}

static void _draw_item(item_enum item) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    const item_t *it = &_items[item];
    int x = _x(it);
    int w = _w(it);
    DisplayUi_Steady steady(x, it->y, w, BTN_H);

    if (it->kind == KIND_TOGGLE || it->kind == KIND_TEXT || it->kind == KIND_CYCLE) {

        // A stored setting: navy, white text. A cycle shows the choice still waiting, and says so.
        bool waiting = false;
        const char *caption = it->label;
        const char *value;

        if (it->kind == KIND_TOGGLE) {
            value = _toggle_value(item, _toggle_state(item));
        } else if (it->kind == KIND_TEXT) {
            value = _text_value(item);
        } else {
            value = _cycle_name(item, _cycle_value(item, &waiting));
            if (waiting) {
                caption = (item == ITEM_WEB_MODE) ? "Web Page, in 3 s" : "WiFi, in 3 s";
            }
        }

        tft.fillRect(x, it->y, w, BTN_H, TFT_NAVY);
        tft.drawRect(x, it->y, w, BTN_H, TFT_WHITE);
        tft.setTextDatum(TC_DATUM);
        DisplayUi_button_text_color(TFT_WHITE, TFT_NAVY, 2);
        tft.drawString(caption, x + w / 2, it->y + 7, 2);
        DisplayUi_button_text_color(TFT_WHITE, TFT_NAVY, 4);
        _draw_value(value, x, it->y, w);

        _shown[item] = _signature(item);

    } else {

        uint32_t bg = (it->kind == KIND_CONFIRM) ? TFT_MAROON : TFT_BLACK;

        tft.fillRect(x, it->y, BTN_W, BTN_H, bg);
        tft.drawRect(x, it->y, BTN_W, BTN_H, TFT_WHITE);
        tft.setTextDatum(TC_DATUM);
        DisplayUi_button_text_color(TFT_WHITE, bg, 4);
        tft.drawString(it->label, x + BTN_W / 2, it->y + 9, 4);
        DisplayUi_button_text_color(TFT_WHITE, bg, 2);
        tft.drawString(it->small, x + BTN_W / 2, it->y + 42, 2);
    }

    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

static void _draw_page(void) {

    DisplayUi_Canvas &tft = DisplayUi_tft();
    DisplayUi_Steady steady(0, 0, UI_CONTENT_W, UI_CONTENT_H);

    tft.fillRect(0, 0, UI_CONTENT_W, UI_CONTENT_H, TFT_BLACK);
    tft.drawFastHLine(0, HDR_H, UI_CONTENT_W, TFT_DARKGREY);

    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString("Settings", 20, 18, 4);
    DisplayUi_draw_close_icon(CLOSE_CX, CLOSE_CY);

    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    tft.drawString("Options (stored)", COL_X0, SEC_OPTIONS_Y, 2);
    if (CallbacksHub_wifi_supported()) {
        tft.drawString("WiFi and web page (stored): new credentials apply at once; a choice 3 s after the last tap",
                       COL_X0, SEC_WIFI_Y, 2);
    }
    tft.drawString("On the console: a tap runs the command and shows the Console page", COL_X0, SEC_COMMANDS_Y, 2);
    tft.drawString("Restart and reset (asks first)", COL_X0, SEC_RESTART_Y, 2);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);

    for (int i = 0; i < ITEM_COUNT; i++) {

        _shown[i] = NOT_DRAWN;

        if (_present((item_enum)i)) {
            _draw_item((item_enum)i);
        }
    }
}

// ---- Actions -------------------------------------------------------------------------------

// Types the item's command(s) into the console and shows the Console page.
static void _run_command(const item_t *it) {

    char line[32];
    const char *bar = strchr(it->command, '|');

    if (bar) {
        size_t n = (size_t)(bar - it->command);
        if (n >= sizeof(line)) {
            n = sizeof(line) - 1;
        }
        memcpy(line, it->command, n);
        line[n] = '\0';
        ConsoleOut_type(line);
        ConsoleOut_type(bar + 1);
    } else {
        ConsoleOut_type(it->command);
    }

    PageConsole_follow();
    DisplayUi_close();
}

static void _toggle(item_enum item) {

    bool state = _toggle_state(item);

    switch (item) {

        case ITEM_USB:           ConfigMemHelper_set_usb_hub(!state);         break;   // stored, and applied at once
        case ITEM_TRAFFIC:       ConfigMemHelper_set_console_traffic(!state); break;
        case ITEM_CLOCK:         ConfigMemHelper_set_clock_24h(!state);       break;
        case ITEM_RAILCOM_LIVE:  ConsoleOut_type(_items[item].command);       break;   // the console flips it
        default:                 break;
    }
}

#if defined(PICO_CYW43_SUPPORTED)   // Phase 17: a plain Pico 2 build has no WiFi row, and no keyboard

// The keyboard's OK (page_keyboard.cpp): both stored together, and only if either changed (storing
// the same again would move the WiFi link for nothing).
static void _credentials_entered(const char *const texts[]) {

    if (strcmp(texts[0], ConfigMemHelper_wifi_ssid()) != 0 || strcmp(texts[1], ConfigMemHelper_wifi_password()) != 0) {
        ConfigMemHelper_set_wifi_credentials(texts[0], texts[1]);
    }
}

#endif /* PICO_CYW43_SUPPORTED */

static void _edit_text(item_enum item) {

#if defined(PICO_CYW43_SUPPORTED)
    if (item == ITEM_WIFI_CREDENTIALS) {

        DisplayUi_text_field_t fields[2] = {
            { "Network name", "The network to join, 32 characters at most. None: the station opens its own access point.",
              ConfigMemHelper_wifi_ssid(), 0, CSCFG_LEN_WIFI_SSID - 1, false },
            { "Password", "8 to 63 characters, or none for an open network.",
              ConfigMemHelper_wifi_password(), CS_WIFI_PASSWORD_MIN_LEN, CSCFG_LEN_WIFI_PASSWORD - 1, true },
        };

        DisplayUi_keyboard_form("WiFi network credentials", fields, 2, _credentials_entered, &PageSettings);
    }
#else
    (void) item;
#endif
}

// A cycling button's tap: the next value, applied once 3 s pass without another tap.
static void _cycle(item_enum item) {

    bool waiting;
    uint8_t value = _cycle_value(item, &waiting);

    if (item == ITEM_WIFI_MODE) {
        ConfigMemHelper_choose_wifi_mode(value == CSCFG_WIFI_OFF ? CSCFG_WIFI_ON
                                         : value == CSCFG_WIFI_ON ? CSCFG_WIFI_AP : CSCFG_WIFI_OFF);
    } else if (item == ITEM_WEB_MODE) {
        ConfigMemHelper_choose_web_mode(value == CSCFG_WEB_OPEN ? CSCFG_WEB_SETTINGS
                                        : value == CSCFG_WEB_SETTINGS ? CSCFG_WEB_CLOSED : CSCFG_WEB_OPEN);
    }
}

// ---- The page ------------------------------------------------------------------------------

static void _enter(void) {

    _first_draw = true;

    // A repaint for a browser (Phase 20a) leaves a dialog up, and a tap in time: run() draws it again.
    if (!DisplayUi_repainting()) {
        _confirm = -1;
        _entered_ms = millis();
    }
}

static void _run(void) {

    if (_first_draw) {
        _draw_page();
        if (_confirm >= 0) {
            const item_t *it = &_items[_confirm];
            DisplayUi_draw_dialog(it->title, it->line1, it->line2, TFT_MAROON);
        }
        _first_draw = false;
        return;
    }

    if (_confirm >= 0) {
        return;   // the dialog covers some of the buttons
    }

    // A setting that changed since it was drawn (from here, the console, or a CDI write).
    for (int i = 0; i < ITEM_COUNT; i++) {

        if (_shown[i] != NOT_DRAWN && _shown[i] != _signature((item_enum)i)) {
            _draw_item((item_enum)i);
        }
    }
}

static void _touch(int x, int y) {

    if (millis() - _entered_ms < TAP_DEBOUNCE_MS) {
        return;   // still the tap that opened the page
    }

    if (_confirm >= 0) {

        int hit = DisplayUi_dialog_hit(x, y);

        if (hit == 1) {
            const item_t *it = &_items[_confirm];
            _confirm = -1;
            _run_command(it);
        } else if (hit == 0) {
            _confirm = -1;
            _first_draw = true;   // redraw the page without the dialog
        }
        return;
    }

    if (y < HDR_H) {

        if (x >= CLOSE_HIT_X0) {
            DisplayUi_close();
        }
        return;
    }

    for (int i = 0; i < ITEM_COUNT; i++) {

        const item_t *it = &_items[i];
        int bx = _x(it);

        if (!_present((item_enum)i) || x < bx || x >= bx + _w(it) || y < it->y || y >= it->y + BTN_H) {
            continue;
        }

        if (millis() - _last_tap_ms < TAP_DEBOUNCE_MS) {
            return;
        }
        _last_tap_ms = millis();

        switch (it->kind) {

            case KIND_TOGGLE:
                _toggle((item_enum)i);
                break;

            case KIND_TEXT:
                _edit_text((item_enum)i);
                break;

            case KIND_CYCLE:
                _cycle((item_enum)i);
                break;

            case KIND_COMMAND:
                _run_command(it);
                break;

            case KIND_CONFIRM:
                _confirm = (int8_t)i;
                DisplayUi_draw_dialog(it->title, it->line1, it->line2, TFT_MAROON);
                break;
        }
        return;
    }
}

const ui_page_t PageSettings = { "Settings", _enter, _run, _touch, NULL, NULL };

#endif /* STATUS_DISPLAY_ENABLED */
