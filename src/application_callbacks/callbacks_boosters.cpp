/*
 * callbacks_boosters.cpp -- see callbacks_boosters.h.
 */

#include "callbacks_boosters.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes

#include "Arduino.h"
#include <stdio.h>
#include <string.h>

#include "../openlcb/openlcb_application.h"
#include "../openlcb/openlcb_defines.h"     // RUNSTATE_RUN
#include "../openlcb/openlcb_float16.h"
#include "../config/config_mem_helper.h"
#include "callbacks_power.h"
#include "callbacks_protect.h"

#define STATUS_TAIL         0xB000ULL     // <booster node ID>.B0.00; the controls are .B0.01-.04
#define METERS_PREFIX       0x0102ULL     // 01.02.<booster node ID>
#define NODE_ID_MASK        0x0000FFFFFFFFFFFFULL
#define RECORD_MAGIC        0xB5
#define RECORD_VERSION      1
#define RECORD_LEN          34
#define BLOCK_ANALOG        11

#define LOST_MS             15000UL       // three missed keep-alives (the protocol's §2.3)
#define BOOT_GRACE_MS       30000UL       // a remembered booster not heard by then is missing
#define ASK_GAP_MS          180000UL      // the user's "a few minutes apart"
#define ASKS                3
#define VERIFY_GAP_MS       10000UL       // a global Verify Node ID at most this often
#define BUS_CHECK_MS        3000UL        // how long a Verified Node ID may take
#define SEND_RING           8             // a power of two

// ---- State (Core 0, except where marked) ------------------------------------------------------

static openlcb_node_t *_station = NULL;
static booster_info_t _table[BOOSTERS_MAX];
static uint8_t _count = 0;
static bool _monitoring = true;
static volatile bool _reload = true;        // the CDI's segment changed (or boot): read it
static bool _logged_in = false;
static uint32_t _login_ms = 0;
static volatile bool _any_on = false;       // read by either core

static uint64_t _send[SEND_RING];           // event IDs waiting for the library's pool
static uint8_t _send_head = 0;
static uint8_t _send_tail = 0;
static bool _verify_pending = false;
static uint32_t _verify_ms = 0;

static uint32_t _records = 0;
static uint32_t _malformed = 0;
static uint32_t _table_full = 0;
static uint32_t _meter_reports = 0;
static uint32_t _sent = 0;
static uint32_t _send_dropped = 0;
static uint32_t _verifies = 0;

// The console's requests (Core 1 writes, Core 0 takes).
static volatile int16_t _request = -1;      // (n << 8) | cmd
static volatile bool _request_print = false;

// ---- Small helpers --------------------------------------------------------------------------

static uint16_t _be16(const uint8_t *p) {

    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t _be32(const uint8_t *p) {

    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static int _find(uint64_t node_id) {

    for (uint8_t i = 0; i < _count; i++) {
        if (_table[i].node_id == node_id) {
            return i;
        }
    }

    return -1;
}

static int _add(uint64_t node_id) {

    if (_count >= BOOSTERS_MAX) {
        return -1;
    }

    booster_info_t *e = &_table[_count];
    memset(e, 0, sizeof(*e));
    e->node_id = node_id;
    e->seen = BOOSTER_WAITING;
    e->temp_dc = BOOSTER_NO_TEMP;
    e->on_s = BOOSTER_NO_SECONDS;
    e->last_trip_s = 0xFFFF;

    return _count++;
}

static void _remove(uint8_t index) {

    for (uint8_t i = index; i + 1 < _count; i++) {
        _table[i] = _table[i + 1];
    }

    _count--;
}

static bool _queue_send(uint64_t event_id) {

    uint8_t next = (uint8_t)((_send_head + 1u) & (SEND_RING - 1u));

    if (next == _send_tail) {
        _send_dropped++;
        return false;
    }

    _send[_send_head] = event_id;
    _send_head = next;
    return true;
}

// "12 s", "5 min", "3 h 12 min", "2 d 4 h".
static void _dur(uint32_t s, char *buf, size_t len) {

    if (s < 60) {
        snprintf(buf, len, "%lu s", (unsigned long)s);
    } else if (s < 3600) {
        snprintf(buf, len, "%lu min", (unsigned long)(s / 60));
    } else if (s < 86400) {
        snprintf(buf, len, "%lu h %lu min", (unsigned long)(s / 3600), (unsigned long)((s % 3600) / 60));
    } else {
        snprintf(buf, len, "%lu d %lu h", (unsigned long)(s / 86400), (unsigned long)((s % 86400) / 3600));
    }
}

// "2.31 A"
static void _amps(uint32_t ma, char *buf, size_t len) {

    snprintf(buf, len, "%lu.%02lu A", (unsigned long)(ma / 1000), (unsigned long)((ma % 1000) / 10));
}

static void _append(char *buf, size_t len, const char *text) {

    size_t n = strlen(buf);

    if (n + 1 < len) {
        strncpy(buf + n, text, len - n - 1);
        buf[len - 1] = '\0';
    }
}

static const char *_reason_text(uint8_t reason) {

    switch (reason) {
        case 1:  return "since boot";
        case 2:  return "commanded";
        case 3:  return "by the station";
        case 4:  return "Emergency Off";
        case 5:  return "short";
        case 6:  return "too hot";
        case 7:  return "no DCC input";
        default: return "";
    }
}

static void _name_of(const booster_info_t *b, char *buf, size_t len) {

    if (b->name[0]) {
        snprintf(buf, len, "%s", b->name);
    } else {
        snprintf(buf, len, "booster ..%02X.%02X", (unsigned)(uint8_t)(b->node_id >> 8), (unsigned)(uint8_t)b->node_id);
    }
}

// "Booster <name>" for a console line, without saying it twice when the name already starts with
// "Booster" (the Booster's default node name is "Booster Node": the console said "Booster Booster
// Node", its int_v1_bringup.md C4, 2026-11-19).
static void _label_of(const booster_info_t *b, char *buf, size_t len) {

    char name[BOOSTER_NAME_LEN + 16];
    _name_of(b, name, sizeof(name));

    static const char prefix[] = "booster";
    bool has_prefix = true;
    for (size_t i = 0; i < sizeof(prefix) - 1; i++) {
        char c = name[i];
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        if (c != prefix[i]) {
            has_prefix = false;
            break;
        }
    }

    if (has_prefix) {
        snprintf(buf, len, "Booster%s", &name[sizeof(prefix) - 1]);   // keeps the rest as written
    } else {
        snprintf(buf, len, "Booster %s", name);
    }
}

// The state alone, for a log line.
static void _state_text(const booster_info_t *b, char *buf, size_t len) {

    char line1[8], line2[8];
    CallbacksBoosters_describe(b, buf, len, line1, sizeof(line1), line2, sizeof(line2));
}

static void _log(const booster_info_t *b, const __FlashStringHelper *what) {

    char label[BOOSTER_NAME_LEN + 24], id[20], state[40];

    _label_of(b, label, sizeof(label));
    ConfigMemHelper_format_node_id(b->node_id, id, sizeof(id));
    _state_text(b, state, sizeof(state));

    Console.print(label);
    Console.print(F(" ("));
    Console.print(id);
    Console.print(F(") "));
    Console.print(what);
    Console.println(state);
}

// ---- Receiving (Core 0) ---------------------------------------------------------------------

static void _on_record(uint64_t node_id, const uint8_t *b, uint16_t count) {

    if (count < RECORD_LEN || b[0] != RECORD_MAGIC || b[1] != RECORD_VERSION) {
        _malformed++;
        return;
    }

    int i = _find(node_id);

    if (i < 0) {

        i = _add(node_id);

        if (i < 0) {
            _table_full++;
            return;
        }
    }

    booster_info_t *e = &_table[i];
    bool had = e->have_record;
    booster_seen_t was_seen = e->seen;
    uint8_t was_state = e->state;
    uint8_t was_reason = e->reason;

    e->state = b[2];
    e->reason = b[3];
    e->flags = b[4];
    e->last_trip_reason = b[5];
    e->last_trip_ma = _be16(&b[6]);
    e->last_trip_s = _be16(&b[8]);
    e->trips = _be16(&b[10]);
    e->uptime_s = _be32(&b[12]);
    e->on_s = _be32(&b[16]);
    e->temp_dc = (int16_t)_be16(&b[20]);

    char name[BOOSTER_NAME_LEN];
    memcpy(name, &b[22], BOOSTER_NAME_LEN - 1);
    name[BOOSTER_NAME_LEN - 1] = '\0';

    if (name[0]) {
        memcpy(e->name, name, sizeof(e->name));
    }

    e->have_record = true;
    e->heard_ms = millis();
    e->seen = BOOSTER_PRESENT;
    e->asks = 0;
    _records++;

    e->remembered = ConfigMemHelper_booster_remember(node_id, e->name);

    if (!had) {
        _log(e, F("found: "));
    } else if (was_seen != BOOSTER_PRESENT) {
        _log(e, F("reporting again: "));
    } else if (e->state != was_state || e->reason != was_reason) {
        _log(e, F("is now "));
    }
}

// JMRI's meter report (callbacks_meters.h): 2 bytes of flags, the 6-byte node ID, then blocks of
// [length][type][float16][unit][name], the length counting what follows it.
static bool _block_is(const uint8_t *text, uint8_t text_len, const char *name) {

    size_t n = strlen(name);
    return text_len == n && memcmp(text, name, n) == 0;
}

static uint32_t _non_negative(float value, float scale) {

    if (!(value > 0.0f)) {        // a NaN too
        return 0;
    }

    return (uint32_t)(value * scale + 0.5f);
}

static void _on_meters(uint64_t node_id, const uint8_t *b, uint16_t count) {

    int i = _find(node_id);

    if (i < 0 || count < 8) {
        return;                   // not one of the boosters (another station's meters, say)
    }

    booster_info_t *e = &_table[i];
    uint16_t pos = 8;

    while (pos < count) {

        uint8_t len = b[pos];

        if (len < 4 || pos + 1 + len > count) {
            break;
        }

        if (b[pos + 1] == BLOCK_ANALOG) {

            float value = OpenLcbFloat16_to_float(_be16(&b[pos + 2]));
            const uint8_t *text = &b[pos + 5];
            uint8_t text_len = (uint8_t)(len - 4);

            if (_block_is(text, text_len, "Track Current")) {
                e->current_ma = _non_negative(value, 1000.0f);
            } else if (_block_is(text, text_len, "Track Voltage")) {
                e->track_dv = (uint16_t)_non_negative(value, 10.0f);
            } else if (_block_is(text, text_len, "Supply Voltage")) {
                e->supply_dv = (uint16_t)_non_negative(value, 10.0f);
            }
        }

        pos = (uint16_t)(pos + 1 + len);
    }

    e->have_meters = true;
    e->meters_ms = millis();
    _meter_reports++;
}

void CallbacksBoosters_on_pc_event_report_with_payload(openlcb_node_t *openlcb_node, event_id_t *event_id, uint16_t count, event_payload_t *payload) {

    // Every node of the pool gets the call: take the station node's copy only.
    if (!_station || openlcb_node != _station || !event_id || !payload || !_monitoring) {
        return;
    }

    uint64_t event = *event_id;
    const uint8_t *b = (const uint8_t *)payload;   // the bytes after the event ID; count of them

    if ((event & 0xFFFFULL) == STATUS_TAIL) {
        _on_record(event >> 16, b, count);
    } else if ((event >> 48) == METERS_PREFIX) {
        _on_meters(event & NODE_ID_MASK, b, count);
    }
}

void CallbacksBoosters_on_verified_node_id(openlcb_node_t *openlcb_node, source_info_t *source) {

    if (!_station || openlcb_node != _station || !source) {
        return;
    }

    int i = _find(source->source_id);

    if (i >= 0) {
        _table[i].on_bus_ms = millis() | 1u;    // never 0, which means none
    }
}

// ---- The table and the CDI (Core 0) -----------------------------------------------------------

void CallbacksBoosters_initialize(openlcb_node_t *station_node) {

    _station = station_node;
}

void CallbacksBoosters_config_changed(void) {

    _reload = true;
}

static void _do_reload(void) {

    _monitoring = ConfigMemHelper_boosters_monitoring();

    if (!_monitoring) {
        _count = 0;
        _any_on = false;
        return;
    }

    for (uint8_t i = 0; i < _count; i++) {
        _table[i].remembered = false;
    }

    for (uint8_t s = 0; s < CSCFG_BOOSTER_SLOTS; s++) {

        uint64_t id;
        char name[BOOSTER_NAME_LEN];

        if (!ConfigMemHelper_booster_slot(s, &id, name, sizeof(name))) {
            continue;
        }

        int i = _find(id);

        if (i < 0) {
            i = _add(id);       // waiting; run() calls it missing once the first 30 s are over
        }

        if (i < 0) {
            continue;
        }

        _table[i].remembered = true;

        if (!_table[i].have_record && name[0]) {
            memcpy(_table[i].name, name, sizeof(_table[i].name));
        }
    }

    // Forgotten and not heard since boot: gone from the page too.
    for (uint8_t i = _count; i-- > 0;) {
        if (!_table[i].remembered && !_table[i].have_record) {
            _remove(i);
        }
    }
}

uint8_t CallbacksBoosters_count(void) {

    return _count;
}

bool CallbacksBoosters_get(uint8_t index, booster_info_t *out) {

    if (index >= _count) {
        return false;
    }

    *out = _table[index];
    return true;
}

bool CallbacksBoosters_any_on(void) {

    return _any_on;
}

bool CallbacksBoosters_command(uint8_t index, booster_cmd_t cmd) {

    if (index >= _count || cmd < BOOSTER_CMD_ON || cmd > BOOSTER_CMD_ASK) {
        return false;
    }

    booster_info_t *e = &_table[index];

    // Asking a lost or missing booster again starts a new round: run() asks at once, then twice more.
    if (cmd == BOOSTER_CMD_ASK && (e->seen == BOOSTER_LOST || e->seen == BOOSTER_MISSING)) {
        e->asks = 0;
        _log(e, F("asked again: "));
        return true;
    }

    static const char *const words[] = { "", "on", "off", "reset its trip", "send its status" };
    char label[BOOSTER_NAME_LEN + 24];
    _label_of(e, label, sizeof(label));

    if (!_queue_send((e->node_id << 16) | STATUS_TAIL | (uint64_t)cmd)) {
        Console.println(F("Boosters: the send queue is full -- not sent"));
        return false;
    }

    Console.print(label);
    Console.print(F(": telling it to "));
    Console.println(words[cmd]);
    return true;
}

// ---- Words (Core 0) ---------------------------------------------------------------------------

booster_show_t CallbacksBoosters_describe(const booster_info_t *b, char *state, size_t state_len,
                                          char *line1, size_t line1_len, char *line2, size_t line2_len) {

    uint32_t now = millis();
    char t[48], u[48];

    state[0] = line1[0] = line2[0] = '\0';

    if (b->seen != BOOSTER_PRESENT) {

        if (b->seen == BOOSTER_WAITING) {
            snprintf(state, state_len, "looking for it");
            snprintf(line1, line1_len, "remembered from before; a booster reports every 5 s");
            return BOOSTER_SHOW_UNHEARD;
        }

        if (b->seen == BOOSTER_LOST) {
            _dur((now - b->heard_ms) / 1000UL, t, sizeof(t));
            snprintf(state, state_len, "LOST");
            snprintf(line1, line1_len, "no status for %s", t);
        } else {
            snprintf(state, state_len, "MISSING");
            snprintf(line1, line1_len, "not heard since this station started");
        }

        if (b->asks > 0) {

            _dur((now - b->asked_ms) / 1000UL, t, sizeof(t));
            // "Not on the bus" only once a Verify Node ID has gone out since this round began and had its time.
            bool on_bus = b->on_bus_ms != 0 && (int32_t)(b->on_bus_ms - b->round_ms) >= 0;
            bool verified_since = _verifies > 0 && (int32_t)(_verify_ms - b->round_ms) >= 0;
            const char *bus = on_bus ? "on the bus, but not reporting"
                            : (verified_since && now - _verify_ms >= BUS_CHECK_MS ? "not on the bus" : "checking the bus");

            snprintf(line2, line2_len, "asked %u of %u times, last %s ago; %s%s", (unsigned)b->asks, (unsigned)ASKS, t, bus,
                     b->asks >= ASKS ? "; no more asking" : "");
        }

        return BOOSTER_SHOW_UNHEARD;
    }

    // Present: the record, brought up to now.
    uint32_t since = (now - b->heard_ms) / 1000UL;
    booster_show_t show;

    switch (b->state) {

        case BOOSTER_STATE_ON:
            snprintf(state, state_len, "on");
            show = BOOSTER_SHOW_ON;
            break;

        case BOOSTER_STATE_TRIPPED:
            snprintf(state, state_len, "TRIPPED: %s", b->reason == 6 ? "too hot" : "short");
            show = BOOSTER_SHOW_TRIPPED;
            break;

        case BOOSTER_STATE_NO_DCC:
            snprintf(state, state_len, "no DCC input");
            show = BOOSTER_SHOW_NO_DCC;
            break;

        default:
            if (b->reason >= 1 && b->reason <= 4) {
                snprintf(state, state_len, "off: %s", _reason_text(b->reason));
            } else {
                snprintf(state, state_len, "off");
            }
            show = BOOSTER_SHOW_OFF;
            break;
    }

    if (b->have_meters) {
        _amps(b->current_ma, t, sizeof(t));
        snprintf(line1, line1_len, "%s, track %u.%u V, supply %u.%u V", t, (unsigned)(b->track_dv / 10), (unsigned)(b->track_dv % 10),
                 (unsigned)(b->supply_dv / 10), (unsigned)(b->supply_dv % 10));
    } else {
        snprintf(line1, line1_len, "no meter reports");
    }

    if (b->temp_dc != BOOSTER_NO_TEMP) {
        int16_t c = b->temp_dc;
        snprintf(u, sizeof(u), ", %s%d.%d C", c < 0 ? "-" : "", abs(c) / 10, abs(c) % 10);
        _append(line1, line1_len, u);
    } else if (b->flags & BOOSTER_FLAG_NO_SENSOR) {
        _append(line1, line1_len, ", no temperature reading");
    }

    _dur(b->uptime_s + since, t, sizeof(t));
    snprintf(u, sizeof(u), "; up %s", t);
    _append(line1, line1_len, u);

    if (b->on_s != BOOSTER_NO_SECONDS) {
        _dur(b->on_s + since, t, sizeof(t));
        snprintf(u, sizeof(u), ", on for %s", t);
        _append(line1, line1_len, u);
    }

    snprintf(line2, line2_len, "trips %u", (unsigned)b->trips);

    if (b->last_trip_reason) {
        _amps(b->last_trip_ma, t, sizeof(t));
        char ago[24];

        if (b->last_trip_s == 0xFFFF) {
            snprintf(ago, sizeof(ago), "over 18 h");
        } else {
            _dur((uint32_t)b->last_trip_s + since, ago, sizeof(ago));
        }

        snprintf(u, sizeof(u), ", last: %s, %s, %s ago", _reason_text(b->last_trip_reason), t, ago);
        _append(line2, line2_len, u);
    }

    snprintf(u, sizeof(u), "; DCC in %s, RailCom %s", (b->flags & BOOSTER_FLAG_DCC) ? "yes" : "NO",
             (b->flags & BOOSTER_FLAG_RAILCOM) ? "yes" : "no");
    _append(line2, line2_len, u);

    // Only what differs from the defaults (its CDI's Station Link).
    if (!(b->flags & BOOSTER_FLAG_FOLLOWS)) {
        _append(line2, line2_len, "; ignores Emergency Off");
    }
    if (b->flags & BOOSTER_FLAG_TAKES_LAYOUT) {
        _append(line2, line2_len, "; a trip there stops the layout");
    }

    return show;
}

booster_show_t CallbacksBoosters_describe_station(char *state, size_t state_len,
                                                  char *line1, size_t line1_len, char *line2, size_t line2_len) {

    uint32_t now = millis();
    char t[48], u[64];
    booster_show_t show;

    state[0] = line1[0] = line2[0] = '\0';

    if (CallbacksPower_main_track_is_on()) {
        snprintf(state, state_len, "on");
        show = BOOSTER_SHOW_ON;
    } else if (CallbacksPower_held_for_firmware_upgrade()) {
        snprintf(state, state_len, "off: firmware update");
        show = BOOSTER_SHOW_OFF;
    } else if (CallbacksPower_held_by_watchdog()) {
        snprintf(state, state_len, "off: watchdog reset");
        show = BOOSTER_SHOW_OFF;
    } else if (CallbacksPower_short_circuit_latched()) {
        snprintf(state, state_len, "TRIPPED: short");
        show = BOOSTER_SHOW_TRIPPED;
    } else {
        snprintf(state, state_len, "off");
        show = BOOSTER_SHOW_OFF;
    }

    uint32_t peak_ma = 0, avg_ma = 0, supply_mv = 0, track_mv = 0;

    if (CallbacksProtect_main_current_ma(&peak_ma, &avg_ma)) {
        _amps(avg_ma, t, sizeof(t));
        snprintf(line1, line1_len, "%s", t);
    } else {
        snprintf(line1, line1_len, "no current reading");
    }

    if (CallbacksProtect_voltages_mv(&supply_mv, &track_mv)) {
        snprintf(u, sizeof(u), ", track %lu.%lu V, supply %lu.%lu V", (unsigned long)((track_mv + 50) / 1000),
                 (unsigned long)(((track_mv + 50) % 1000) / 100), (unsigned long)((supply_mv + 50) / 1000),
                 (unsigned long)(((supply_mv + 50) % 1000) / 100));
        _append(line1, line1_len, u);
    }

    _dur(now / 1000UL, t, sizeof(t));
    snprintf(u, sizeof(u), "; up %s", t);
    _append(line1, line1_len, u);

    uint32_t since_ms;

    if (CallbacksPower_main_on_since(&since_ms)) {
        _dur((now - since_ms) / 1000UL, t, sizeof(t));
        snprintf(u, sizeof(u), ", on for %s", t);
        _append(line1, line1_len, u);
    }

    uint32_t trips = 0, at_ms = 0, trip_peak_ma = 0;

    if (CallbacksProtect_last_main_trip(&trips, &at_ms, &trip_peak_ma)) {
        _amps(trip_peak_ma, t, sizeof(t));
        char ago[24];
        _dur((now - at_ms) / 1000UL, ago, sizeof(ago));
        snprintf(line2, line2_len, "trips %lu, last: %s peak, %s ago", (unsigned long)trips, t, ago);
    } else {
        snprintf(line2, line2_len, "trips 0");
    }

    _append(line2, line2_len, ConfigMemHelper_trip_takes_layout() ? "; a trip here stops the whole layout"
                                                                 : "; a trip here stops this district only");
    return show;
}

void CallbacksBoosters_synopsis(char *buf, size_t len) {

    if (!_monitoring) {
        snprintf(buf, len, "not followed (CDI: Boosters)");
        return;
    }

    if (_count == 0) {
        snprintf(buf, len, "none found");
        return;
    }

    uint8_t on = 0, off = 0, tripped = 0, no_dcc = 0, missing = 0, looking = 0;
    int last_trip = -1;
    uint32_t last_trip_age = 0;
    uint32_t now = millis();

    for (uint8_t i = 0; i < _count; i++) {

        const booster_info_t *b = &_table[i];

        if (b->seen == BOOSTER_WAITING) {
            looking++;
        } else if (b->seen != BOOSTER_PRESENT) {
            missing++;
        } else if (b->state == BOOSTER_STATE_ON) {
            on++;
        } else if (b->state == BOOSTER_STATE_TRIPPED) {
            tripped++;
            uint32_t age = (b->last_trip_s == 0xFFFF ? 0xFFFFFFFFUL : (uint32_t)b->last_trip_s + (now - b->heard_ms) / 1000UL);
            if (last_trip < 0 || age < last_trip_age) {
                last_trip = i;
                last_trip_age = age;
            }
        } else if (b->state == BOOSTER_STATE_NO_DCC) {
            no_dcc++;
        } else {
            off++;
        }
    }

    char part[24];
    snprintf(buf, len, "%u booster%s:", (unsigned)_count, _count == 1 ? "" : "s");
    const char *sep = " ";

    struct { uint8_t n; const char *what; } parts[] = {
        { on, "on" }, { off, "off" }, { tripped, "tripped" }, { no_dcc, "no DCC" }, { missing, "missing" }, { looking, "looking" }
    };

    for (size_t p = 0; p < sizeof(parts) / sizeof(parts[0]); p++) {
        if (parts[p].n) {
            snprintf(part, sizeof(part), "%s%u %s", sep, (unsigned)parts[p].n, parts[p].what);
            _append(buf, len, part);
            sep = ", ";
        }
    }

    if (last_trip >= 0) {

        char name[BOOSTER_NAME_LEN + 16], ago[24], tail[64];
        const booster_info_t *b = &_table[last_trip];
        _name_of(b, name, sizeof(name));

        if (last_trip_age == 0xFFFFFFFFUL) {
            snprintf(tail, sizeof(tail), " (%s, %s)", name, b->reason == 6 ? "too hot" : "short");
        } else {
            _dur(last_trip_age, ago, sizeof(ago));
            snprintf(tail, sizeof(tail), " (%s, %s, %s ago)", name, b->reason == 6 ? "too hot" : "short", ago);
        }

        _append(buf, len, tail);
    }
}

// ---- The console (Core 1 -> Core 0) ----------------------------------------------------------

void CallbacksBoosters_request(uint8_t n, booster_cmd_t cmd) {

    _request = (int16_t)(((uint16_t)n << 8) | (uint8_t)cmd);
}

void CallbacksBoosters_request_print(void) {

    _request_print = true;
}

static void _print_row(const char *head, booster_show_t show, const char *state, const char *line1, const char *line2) {

    (void)show;
    Console.print(head);
    Console.println(state);

    if (line1[0]) {
        Console.print(F("      "));
        Console.println(line1);
    }

    if (line2[0]) {
        Console.print(F("      "));
        Console.println(line2);
    }
}

static void _print(void) {

    char state[48], line1[160], line2[160], head[80], name[BOOSTER_NAME_LEN + 16], id[20];

    Console.print(F("Boosters (LCC_RPiPico_Common's BOOSTER_STATION_PROTOCOL.md, version 1): "));
    Console.print(_monitoring ? F("followed") : F("NOT followed (CDI: Boosters, Monitoring)"));
    Console.print(F(", "));
    Console.print(_count);
    Console.println(F(" listed"));
    Console.print(F("  status records "));
    Console.print(_records);
    Console.print(F(", malformed "));
    Console.print(_malformed);
    Console.print(F(", meter reports "));
    Console.print(_meter_reports);
    Console.print(F("; controls and asks sent "));
    Console.print(_sent);
    Console.print(F(", dropped "));
    Console.print(_send_dropped);
    Console.print(F("; Verify Node ID sent "));
    Console.print(_verifies);

    if (_table_full) {
        Console.print(F("; boosters not listed, the table full: "));
        Console.print(_table_full);
    }

    Console.println();

    booster_show_t show = CallbacksBoosters_describe_station(state, sizeof(state), line1, sizeof(line1), line2, sizeof(line2));
    _print_row("  0 this station's main track: ", show, state, line1, line2);

    for (uint8_t i = 0; i < _count; i++) {

        const booster_info_t *b = &_table[i];
        _name_of(b, name, sizeof(name));
        ConfigMemHelper_format_node_id(b->node_id, id, sizeof(id));
        snprintf(head, sizeof(head), "  %u %s (%s%s): ", (unsigned)(i + 1), name, id, b->remembered ? "" : ", not remembered: the list is full");

        show = CallbacksBoosters_describe(b, state, sizeof(state), line1, sizeof(line1), line2, sizeof(line2));
        _print_row(head, show, state, line1, line2);
    }

    Console.println(F("  booster <n> on|off|reset|ask (0: this station's main track, nothing sent on LCC); boosters forget"));
}

static void _do_request(uint8_t n, uint8_t cmd) {

    if (n == 0) {

        switch (cmd) {
            case BOOSTER_CMD_ON:    CallbacksPower_district_on();    break;
            case BOOSTER_CMD_OFF:   CallbacksPower_district_off();   break;
            case BOOSTER_CMD_RESET: CallbacksPower_district_reset(); break;
            default:                Console.println(F("  this station's own track has nothing to ask")); break;
        }
        return;
    }

    if (n > _count) {
        Console.print(F("  no booster "));
        Console.print(n);
        Console.print(F(": "));
        Console.print(_count);
        Console.println(F(" listed (boosters)"));
        return;
    }

    CallbacksBoosters_command((uint8_t)(n - 1), (booster_cmd_t)cmd);
}

// ---- The loop (Core 0) ------------------------------------------------------------------------

void CallbacksBoosters_run(void) {

    if (_reload) {
        _reload = false;
        _do_reload();
    }

    if (_request_print) {
        _request_print = false;
        _print();
    }

    // Not before the node has finished logging in: a PCER needs the node's alias.
    if (!_station || _station->state.run_state != RUNSTATE_RUN) {
        return;
    }

    uint32_t now = millis();

    if (!_logged_in) {
        _logged_in = true;
        _login_ms = now;
    }

    int16_t request = _request;

    if (request >= 0) {
        _request = -1;
        _do_request((uint8_t)(request >> 8), (uint8_t)request);
    }

    bool any_on = false;

    for (uint8_t i = 0; i < _count; i++) {

        booster_info_t *e = &_table[i];

        if (e->seen == BOOSTER_PRESENT && now - e->heard_ms > LOST_MS) {
            e->seen = BOOSTER_LOST;
            e->asks = 0;
            _log(e, F("lost: "));
        } else if (e->seen == BOOSTER_WAITING && now - _login_ms > BOOT_GRACE_MS) {
            e->seen = BOOSTER_MISSING;
            e->asks = 0;
            _log(e, F("not heard since this station started: "));
        }

        if (e->seen == BOOSTER_PRESENT && e->state == BOOSTER_STATE_ON) {
            any_on = true;
        }

        // Lost or missing: ask at once, then twice more, ASK_GAP_MS apart (decision 5).
        if ((e->seen == BOOSTER_LOST || e->seen == BOOSTER_MISSING) && e->asks < ASKS
                && (e->asks == 0 || now - e->asked_ms >= ASK_GAP_MS)) {

            if (_queue_send((e->node_id << 16) | STATUS_TAIL | (uint64_t)BOOSTER_CMD_ASK)) {

                if (e->asks == 0) {
                    e->round_ms = now;
                }

                e->asks++;
                e->asked_ms = now;
                _verify_pending = true;
            }
        }
    }

    _any_on = any_on;

    // One global Verify Node ID for the asks of this pass: the boosters on the bus answer it.
    if (_verify_pending && (_verifies == 0 || now - _verify_ms >= VERIFY_GAP_MS)) {

        if (OpenLcbApplication_send_verify_node_id_global(_station)) {
            _verify_pending = false;
            _verify_ms = now;
            _verifies++;
        }
    }

    while (_send_tail != _send_head) {

        if (!OpenLcbApplication_send_event_pc_report(_station, _send[_send_tail])) {
            break;                // the pool is full: next pass
        }

        _send_tail = (uint8_t)((_send_tail + 1u) & (SEND_RING - 1u));
        _sent++;
    }
}
