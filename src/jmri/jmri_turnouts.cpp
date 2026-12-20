/*
 * jmri_turnouts.cpp -- JMRI's LCC turnouts, as a table in RAM. See jmri_turnouts.h.
 *
 * Not vendored; CommandStation's own code.
 */

#include "jmri_turnouts.h"
#include "jmri_json.h"
#include "../console_out.h"

#include "Arduino.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

// ---- The table -----------------------------------------------------------------------------

static jmri_turnout_t *_entries[JMRI_TURNOUTS_MAX];
static uint16_t _count = 0;
static uint32_t _loaded_ms = 0;
static char _source[40] = "";
static uint32_t _generation = 0;

void JmriTurnouts_clear(void) {

    for (uint16_t i = 0; i < _count; i++) {

        free(_entries[i]);
        _entries[i] = NULL;

    }

    _count = 0;
    _loaded_ms = 0;
    _source[0] = '\0';
    _generation++;
}

bool JmriTurnouts_add(const jmri_turnout_t *turnout) {

    if (_count >= JMRI_TURNOUTS_MAX) {

        return false;

    }

    jmri_turnout_t *copy = (jmri_turnout_t *) malloc(sizeof(jmri_turnout_t));

    if (!copy) {

        return false;

    }

    *copy = *turnout;
    _entries[_count++] = copy;
    _generation++;

    return true;
}

uint16_t JmriTurnouts_count(void) {

    return _count;
}

const jmri_turnout_t *JmriTurnouts_get(uint16_t index) {

    return (index < _count) ? _entries[index] : NULL;
}

bool JmriTurnouts_find_event(uint64_t event_id, uint16_t *index, bool *thrown) {

    for (uint16_t i = 0; i < _count; i++) {

        if (_entries[i]->thrown_event == event_id || _entries[i]->closed_event == event_id) {

            *index = i;
            *thrown = (_entries[i]->thrown_event == event_id);
            return true;

        }

    }

    return false;
}

void JmriTurnouts_set_state(uint16_t index, uint8_t state) {

    if (index < _count) {

        _entries[index]->state = state;

    }
}

uint32_t JmriTurnouts_generation(void) {

    return _generation;
}

void JmriTurnouts_set_loaded(const char *source) {

    _loaded_ms = millis();
    if (_loaded_ms == 0) {
        _loaded_ms = 1;
    }

    strncpy(_source, source, sizeof(_source) - 1);
    _source[sizeof(_source) - 1] = '\0';
    _generation++;
}

uint32_t JmriTurnouts_loaded_ms(void) {

    return _loaded_ms;
}

// ---- Event IDs -----------------------------------------------------------------------------

static int _hex(char c) {

    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool JmriTurnouts_parse_event(const char *t, uint64_t *event_id) {

    uint64_t id = 0;

    while (*t == ' ') {
        t++;
    }

    if (*t == 'x' || *t == 'X') {
        t++;
    }

    if (strchr(t, '.')) {

        // Eight dotted bytes, one or two hex digits each.
        for (int b = 0; b < 8; b++) {

            int digits = 0;
            uint8_t v = 0;

            while (_hex(*t) >= 0 && digits < 2) {
                v = (uint8_t) ((v << 4) | _hex(*t));
                t++;
                digits++;
            }

            if (digits == 0) {
                return false;
            }

            id = (id << 8) | v;

            if (b < 7) {
                if (*t != '.') {
                    return false;
                }
                t++;
            }
        }

    } else {

        // Sixteen hex digits.
        for (int d = 0; d < 16; d++) {

            if (_hex(*t) < 0) {
                return false;
            }

            id = (id << 4) | (uint64_t) _hex(*t);
            t++;
        }
    }

    while (*t == ' ') {
        t++;
    }

    if (*t != '\0') {
        return false;
    }

    *event_id = id;
    return true;
}

// "MT<thrown>;<closed>" (or "M2T..."): the two event IDs; false if not an LCC turnout with numeric events.
static bool _parse_system_name(const char *name, uint64_t *thrown, uint64_t *closed) {

    if (name[0] != 'M') {
        return false;
    }

    const char *p = name + 1;

    while (*p >= '0' && *p <= '9') {
        p++;
    }

    if (*p != 'T') {
        return false;
    }

    p++;

    const char *semi = strchr(p, ';');

    if (!semi || (semi - p) >= 32) {
        return false;
    }

    char first[32];
    memcpy(first, p, semi - p);
    first[semi - p] = '\0';

    return JmriTurnouts_parse_event(first, thrown) && JmriTurnouts_parse_event(semi + 1, closed);
}

// ---- Console -------------------------------------------------------------------------------

static void _print_event(uint64_t e) {

    for (int b = 7; b >= 0; b--) {

        uint8_t v = (uint8_t) (e >> (b * 8));
        if (v < 0x10) {
            Console.print('0');
        }
        Console.print(v, HEX);
        if (b) {
            Console.print('.');
        }
    }
}

static const __FlashStringHelper *_state_text(uint8_t state) {

    switch (state) {
        case JMRI_TURNOUT_CLOSED:       return F("closed");
        case JMRI_TURNOUT_THROWN:       return F("thrown");
        case JMRI_TURNOUT_INCONSISTENT: return F("inconsistent");
        default:                        return F("unknown");
    }
}

void JmriTurnouts_print(void) {

    if (_loaded_ms == 0) {

        Console.println(F("  turnouts: not loaded (no JMRI reached since boot)"));
        return;

    }

    Console.print(F("  turnouts: "));
    Console.print(_count);
    Console.print(F(" LCC turnout(s) from "));
    Console.print(_source);
    Console.print(F(", loaded "));
    Console.print((millis() - _loaded_ms) / 1000);
    Console.println(F(" s ago"));

    for (uint16_t i = 0; i < _count; i++) {

        const jmri_turnout_t *t = _entries[i];

        Console.print(F("  "));
        Console.print(t->name);
        Console.print(F(" -- "));
        Console.print(_state_text(t->state));
        Console.print(F(", thrown "));
        _print_event(t->thrown_event);
        Console.print(F(", closed "));
        _print_event(t->closed_event);
        Console.println();

    }
}

// ---- JMRI's JSON turnouts ------------------------------------------------------------------
// An array of {"type":"turnout","data":{"name":"MT...;...","userName":"..." or null,"state":2,
// "inverted":false,...}} (jmri/server/json/turnout/turnout-server.json, JMRI 5.17). A turnout is
// the object at depth 2; its fields sit directly in it or in its "data" object.

static json_reader_t _reader;
static char _keys[JSON_MAX_DEPTH + 1][JSON_KEY_LEN];

static bool _in_entry = false;
static char _system_name[JSON_VALUE_LEN];
static char _user_name[JMRI_TURNOUT_NAME_LEN];
static uint8_t _state = JMRI_TURNOUT_UNKNOWN;
static bool _inverted = false;
static uint16_t _left_out = 0;     // not LCC, or LCC with named events
static uint16_t _no_room = 0;

static void _on_open(void *context, bool is_object, const char *key, uint8_t depth) {

    (void) context;

    strncpy(_keys[depth], key, JSON_KEY_LEN - 1);
    _keys[depth][JSON_KEY_LEN - 1] = '\0';

    if (is_object && depth == 2) {

        _in_entry = true;
        _system_name[0] = '\0';
        _user_name[0] = '\0';
        _state = JMRI_TURNOUT_UNKNOWN;
        _inverted = false;

    }
}

static void _on_close(void *context, bool is_object, uint8_t depth) {

    (void) context;

    if (!is_object || depth != 2 || !_in_entry) {

        return;

    }

    _in_entry = false;

    jmri_turnout_t t;
    memset(&t, 0, sizeof(t));

    if (!_parse_system_name(_system_name, &t.thrown_event, &t.closed_event)) {

        _left_out++;
        return;

    }

    if (_inverted) {

        uint64_t swap = t.thrown_event;
        t.thrown_event = t.closed_event;
        t.closed_event = swap;

    }

    strncpy(t.name, _user_name[0] ? _user_name : _system_name, JMRI_TURNOUT_NAME_LEN - 1);
    t.state = _state;

    if (!JmriTurnouts_add(&t)) {

        _no_room++;

    }
}

static void _on_value(void *context, const char *key, json_kind_t kind, const char *value, uint8_t depth) {

    (void) context;

    if (!_in_entry || !(depth == 2 || (depth == 3 && strcmp(_keys[3], "data") == 0))) {

        return;

    }

    if (strcmp(key, "name") == 0 && kind == JSON_STRING) {

        strncpy(_system_name, value, sizeof(_system_name) - 1);
        _system_name[sizeof(_system_name) - 1] = '\0';

    } else if (strcmp(key, "userName") == 0 && kind == JSON_STRING) {

        strncpy(_user_name, value, sizeof(_user_name) - 1);
        _user_name[sizeof(_user_name) - 1] = '\0';

    } else if (strcmp(key, "state") == 0 && kind == JSON_NUMBER) {

        int s = atoi(value);
        _state = (s == JMRI_TURNOUT_CLOSED || s == JMRI_TURNOUT_THROWN || s == JMRI_TURNOUT_INCONSISTENT) ? (uint8_t) s : JMRI_TURNOUT_UNKNOWN;

    } else if (strcmp(key, "inverted") == 0 && (kind == JSON_TRUE || kind == JSON_FALSE)) {

        _inverted = (kind == JSON_TRUE);

    }
}

static const json_handler_t _handler = { _on_open, _on_close, _on_value };

uint16_t JmriTurnouts_left_out(void) {

    return _left_out;
}

void JmriTurnouts_json_begin(void) {

    JmriTurnouts_clear();
    json_reader_reset(&_reader, &_handler, NULL);
    memset(_keys, 0, sizeof(_keys));
    _in_entry = false;
    _left_out = 0;
    _no_room = 0;
}

bool JmriTurnouts_json_feed(char c) {

    return json_reader_feed(&_reader, c);
}

// Natural order: case-insensitive, and a run of digits compares by its value ("T9" < "T10").
static int _natural_compare(const char *a, const char *b) {

    while (*a && *b) {

        if (isdigit((unsigned char) *a) && isdigit((unsigned char) *b)) {

            while (*a == '0') a++;
            while (*b == '0') b++;

            const char *da = a;
            const char *db = b;
            while (isdigit((unsigned char) *a)) a++;
            while (isdigit((unsigned char) *b)) b++;

            int la = (int) (a - da);
            int lb = (int) (b - db);

            if (la != lb) {
                return la - lb;   // more digits (without leading zeros): larger
            }

            int c = strncmp(da, db, (size_t) la);
            if (c != 0) {
                return c;
            }

            continue;
        }

        int ca = tolower((unsigned char) *a);
        int cb = tolower((unsigned char) *b);

        if (ca != cb) {
            return ca - cb;
        }

        a++;
        b++;
    }

    return (unsigned char) *a - (unsigned char) *b;
}

static int _compare_entries(const void *x, const void *y) {

    const jmri_turnout_t *a = *(const jmri_turnout_t *const *) x;
    const jmri_turnout_t *b = *(const jmri_turnout_t *const *) y;

    return _natural_compare(a->name, b->name);
}

bool JmriTurnouts_json_end(void) {

    qsort(_entries, _count, sizeof(_entries[0]), _compare_entries);
    _generation++;

    if (_left_out != 0) {

        Console.print(F("JMRI turnouts: "));
        Console.print(_left_out);
        Console.println(F(" left out (not LCC turnouts, or LCC turnouts written with named events)"));

    }

    if (_no_room != 0) {

        Console.print(F("JMRI turnouts: "));
        Console.print(_no_room);
        Console.println(F(" left out (the table is full)"));

    }

    return _reader.done && !_reader.error;
}

// ---- Self test ------------------------------------------------------------------------------
// JMRI's format, trimmed: an LCC turnout with dotted events; an inverted one written without
// leading zeros and no user name; one with 16-hex-digit events; an internal turnout and an LCC
// turnout with named events (both left out).
static const char _sample[] =
    "[{\"type\":\"turnout\",\"data\":{\"name\":\"MT02.01.57.00.02.C1.00.36;02.01.57.00.02.C1.00.37\","
    "\"userName\":\"Yard Lead\",\"comment\":null,\"properties\":[],\"inverted\":false,\"state\":2,"
    "\"feedbackMode\":1,\"feedbackModes\":[1,16],\"sensor\":[null,null]}},"
    "{\"type\":\"turnout\",\"data\":{\"name\":\"MT5.1.1.1.94.18.0.1;5.1.1.1.94.18.0.2\",\"userName\":null,"
    "\"inverted\":true,\"state\":4}},"
    "{\"type\":\"turnout\",\"data\":{\"name\":\"MTx0501010194180003;x0501010194180004\",\"userName\":\"Siding\",\"state\":0}},"
    "{\"type\":\"turnout\",\"data\":{\"name\":\"IT1\",\"userName\":\"Internal\",\"state\":2}},"
    "{\"type\":\"turnout\",\"data\":{\"name\":\"MTEvtA;EvtB\",\"userName\":\"Named\",\"state\":2}}]";

void JmriTurnouts_self_test(void) {

    JmriTurnouts_json_begin();

    bool ok = true;

    for (const char *p = _sample; *p && ok; p++) {

        ok = JmriTurnouts_json_feed(*p);

    }

    bool complete = JmriTurnouts_json_end();
    JmriTurnouts_set_loaded("the built-in test sample");

    // Sorted by name: "MT5.1.1.1..." (no user name), "Siding", "Yard Lead"
    const jmri_turnout_t *a = JmriTurnouts_get(2);
    const jmri_turnout_t *b = JmriTurnouts_get(0);
    const jmri_turnout_t *c = JmriTurnouts_get(1);
    uint16_t index = 0;
    bool thrown = false;

    bool pass = ok && complete && JmriTurnouts_count() == 3 && a && b && c
                && strcmp(a->name, "Yard Lead") == 0 && a->state == JMRI_TURNOUT_CLOSED
                && a->thrown_event == 0x0201570002C10036ULL
                && b->thrown_event == 0x0501010194180002ULL && b->closed_event == 0x0501010194180001ULL   // inverted
                && b->state == JMRI_TURNOUT_THROWN && strncmp(b->name, "MT5.1.1.1", 9) == 0
                && c->closed_event == 0x0501010194180004ULL && c->state == JMRI_TURNOUT_UNKNOWN
                && JmriTurnouts_find_event(0x0501010194180004ULL, &index, &thrown) && index == 1 && !thrown;

    Console.println(pass ? F("turnouts test: PASS") : F("turnouts test: FAIL"));
    JmriTurnouts_print();
}
