/*
 * jmri_roster.cpp -- JMRI's roster, as a table in RAM. See jmri_roster.h.
 *
 * Not vendored; CommandStation's own code.
 */

#include "jmri_roster.h"
#include "jmri_json.h"
#include "../console_out.h"

#include "Arduino.h"
#include <stdlib.h>
#include <string.h>

// ---- The table -----------------------------------------------------------------------------

static jmri_roster_entry_t *_entries[JMRI_ROSTER_MAX];
static uint16_t _count = 0;
static uint32_t _loaded_ms = 0;
static char _source[40] = "";
static uint32_t _generation = 0;

uint32_t JmriRoster_generation(void) {

    return _generation;
}

void JmriRoster_clear(void) {

    for (uint16_t i = 0; i < _count; i++) {

        free(_entries[i]);
        _entries[i] = NULL;

    }

    _count = 0;
    _loaded_ms = 0;
    _source[0] = '\0';
    _generation++;
}

bool JmriRoster_add(const jmri_roster_entry_t *entry) {

    for (uint16_t i = 0; i < _count; i++) {

        if (_entries[i]->address == entry->address && _entries[i]->is_long == entry->is_long) {

            *_entries[i] = *entry;   // listed twice in JMRI: the later one wins
            _generation++;
            return true;

        }

    }

    if (_count >= JMRI_ROSTER_MAX) {

        return false;

    }

    jmri_roster_entry_t *copy = (jmri_roster_entry_t *) malloc(sizeof(jmri_roster_entry_t));

    if (!copy) {

        return false;

    }

    *copy = *entry;
    _entries[_count++] = copy;
    _generation++;

    return true;
}

uint16_t JmriRoster_count(void) {

    return _count;
}

const jmri_roster_entry_t *JmriRoster_get(uint16_t index) {

    return (index < _count) ? _entries[index] : NULL;
}

const jmri_roster_entry_t *JmriRoster_find(uint16_t address, bool is_long) {

    for (uint16_t i = 0; i < _count; i++) {

        if (_entries[i]->address == address && _entries[i]->is_long == is_long) {

            return _entries[i];

        }

    }

    return NULL;
}

void JmriRoster_set_loaded(const char *source) {

    _loaded_ms = millis();
    if (_loaded_ms == 0) {
        _loaded_ms = 1;
    }

    strncpy(_source, source, sizeof(_source) - 1);
    _source[sizeof(_source) - 1] = '\0';
    _generation++;
}

uint32_t JmriRoster_loaded_ms(void) {

    return _loaded_ms;
}

const char *JmriRoster_source(void) {

    return _source;
}

// ---- Console -------------------------------------------------------------------------------

static void _print_address(const jmri_roster_entry_t *e) {

    Console.print(e->address);
    Console.print(e->is_long ? F(" long") : F(" short"));
}

void JmriRoster_print_entry(const jmri_roster_entry_t *e) {

    Console.print(F("  \""));
    Console.print(e->name);
    Console.print(F("\", DCC address "));
    _print_address(e);
    Console.println();

    for (int fn = 0; fn < JMRI_ROSTER_FUNCTIONS; fn++) {

        if (e->has_label & (1UL << fn)) {

            Console.print(F("    F"));
            Console.print(fn);
            Console.print(F("  "));
            Console.print(e->label[fn]);
            Console.println((e->momentary & (1UL << fn)) ? F("  (momentary)") : F(""));

        }

    }
}

void JmriRoster_print(void) {

    if (_loaded_ms == 0) {

        Console.println(F("  roster: not loaded (no JMRI reached since boot)"));
        return;

    }

    Console.print(F("  roster: "));
    Console.print(_count);
    Console.print(F(" locomotive(s) from "));
    Console.print(_source);
    Console.print(F(", loaded "));
    Console.print((millis() - _loaded_ms) / 1000);
    Console.println(F(" s ago"));

    for (uint16_t i = 0; i < _count; i++) {

        const jmri_roster_entry_t *e = _entries[i];
        int labels = 0;
        int momentary = 0;

        for (int fn = 0; fn < JMRI_ROSTER_FUNCTIONS; fn++) {

            labels += (e->has_label >> fn) & 1;
            momentary += (e->momentary >> fn) & 1;

        }

        Console.print(F("  "));
        Console.print(e->name);
        Console.print(F(" -- "));
        _print_address(e);
        Console.print(F(", "));
        Console.print(labels);
        Console.print(F(" labels, "));
        Console.print(momentary);
        Console.println(F(" momentary"));

    }
}

// ---- JMRI's JSON roster --------------------------------------------------------------------
// The reply is an array of {"type":"rosterEntry","data":{"name":..., "address":"143",
// "isLongAddress":true, ..., "functionKeys":[{"name":"F0","label":"Light","lockable":true}, ...]}}
// (jmri.jar, jmri/server/json/roster/rosterEntry-server.json, JMRI 5.17). An entry is the object
// at depth 2; its fields sit directly in it or in its "data" object; a function key is an object
// in an array under "functionKeys".

static json_reader_t _reader;
static char _keys[JSON_MAX_DEPTH + 1][JSON_KEY_LEN];   // [d]: the key container d opened under

static jmri_roster_entry_t _entry;       // the entry being read
static bool _in_entry = false;
static bool _long_given = false;         // the entry said isLongAddress
static uint8_t _key_depth = 0;           // depth of the function key object being read, 0 = none
static int _key_fn = -1;
static char _key_label[JMRI_ROSTER_LABEL_LEN];
static bool _key_has_label = false;
static bool _key_momentary = false;
static uint16_t _skipped = 0;            // entries without a usable address, or no room

static bool _is_entry_field(uint8_t depth) {

    return _in_entry && (depth == 2 || (depth == 3 && strcmp(_keys[3], "data") == 0));
}

static void _on_open(void *context, bool is_object, const char *key, uint8_t depth) {

    (void) context;

    strncpy(_keys[depth], key, JSON_KEY_LEN - 1);
    _keys[depth][JSON_KEY_LEN - 1] = '\0';

    if (is_object && depth == 2) {

        memset(&_entry, 0, sizeof(_entry));
        _in_entry = true;
        _long_given = false;
        _key_depth = 0;

    } else if (is_object && _in_entry && depth >= 2 && strcmp(_keys[depth - 1], "functionKeys") == 0) {

        _key_depth = depth;
        _key_fn = -1;
        _key_label[0] = '\0';
        _key_has_label = false;
        _key_momentary = false;

    }
}

static void _on_close(void *context, bool is_object, uint8_t depth) {

    (void) context;

    if (!is_object) {

        return;

    }

    if (_key_depth != 0 && depth == _key_depth) {

        if (_key_fn >= 0 && _key_fn < JMRI_ROSTER_FUNCTIONS) {

            if (_key_has_label && _key_label[0] != '\0') {

                strncpy(_entry.label[_key_fn], _key_label, JMRI_ROSTER_LABEL_LEN - 1);
                _entry.has_label |= (1UL << _key_fn);

            }

            if (_key_momentary) {

                _entry.momentary |= (1UL << _key_fn);

            }

        }

        _key_depth = 0;

    } else if (depth == 2 && _in_entry) {

        _in_entry = false;

        if (!_long_given) {

            _entry.is_long = _entry.address > 127;

        }

        if (_entry.address == 0 || _entry.address > 10239 || (!_entry.is_long && _entry.address > 127)
            || !JmriRoster_add(&_entry)) {

            _skipped++;

        }

    }
}

static void _on_value(void *context, const char *key, json_kind_t kind, const char *value, uint8_t depth) {

    (void) context;

    if (_key_depth != 0 && depth == _key_depth) {

        if (strcmp(key, "name") == 0 && kind == JSON_STRING && (value[0] == 'F' || value[0] == 'f')) {

            _key_fn = atoi(&value[1]);

        } else if (strcmp(key, "label") == 0 && kind == JSON_STRING) {

            strncpy(_key_label, value, JMRI_ROSTER_LABEL_LEN - 1);
            _key_label[JMRI_ROSTER_LABEL_LEN - 1] = '\0';
            _key_has_label = true;

        } else if (strcmp(key, "lockable") == 0) {

            _key_momentary = (kind == JSON_FALSE);

        }

        return;

    }

    if (!_is_entry_field(depth)) {

        return;

    }

    if (strcmp(key, "name") == 0 && kind == JSON_STRING) {

        strncpy(_entry.name, value, JMRI_ROSTER_NAME_LEN - 1);

    } else if (strcmp(key, "address") == 0 && (kind == JSON_STRING || kind == JSON_NUMBER)) {

        long a = atol(value);
        _entry.address = (a > 0 && a <= 10239) ? (uint16_t) a : 0;

    } else if (strcmp(key, "isLongAddress") == 0 && (kind == JSON_TRUE || kind == JSON_FALSE)) {

        _entry.is_long = (kind == JSON_TRUE);
        _long_given = true;

    }
}

static const json_handler_t _handler = { _on_open, _on_close, _on_value };

void JmriRoster_json_begin(void) {

    JmriRoster_clear();
    json_reader_reset(&_reader, &_handler, NULL);
    memset(_keys, 0, sizeof(_keys));
    _in_entry = false;
    _key_depth = 0;
    _skipped = 0;
}

bool JmriRoster_json_feed(char c) {

    return json_reader_feed(&_reader, c);
}

bool JmriRoster_json_end(void) {

    if (_skipped != 0) {

        Console.print(F("JMRI roster: "));
        Console.print(_skipped);
        Console.println(F(" entry(ies) skipped (no valid DCC address, or the table is full)"));

    }

    return _reader.done && !_reader.error;
}

// ---- Self test ------------------------------------------------------------------------------
// JMRI's format, trimmed: a wrapped entry with labels, nulls, a momentary key, an escaped quote
// and a \u escape; one with a long address; one with no usable address (skipped).
static const char _sample[] =
    "[{\"type\":\"rosterEntry\",\"data\":{\"name\":\"Loco 100\",\"address\":\"100\",\"isLongAddress\":false,"
    "\"road\":\"\",\"number\":\"\",\"maxSpeedPct\":100,\"icon\":null,\"image\":null,"
    "\"functionKeys\":[{\"name\":\"F0\",\"label\":\"Light\",\"lockable\":true,\"icon\":null,\"selectedIcon\":null},"
    "{\"name\":\"F1\",\"label\":\"Bell\",\"lockable\":true,\"icon\":null,\"selectedIcon\":null},"
    "{\"name\":\"F2\",\"label\":\"Horn\",\"lockable\":false,\"icon\":null,\"selectedIcon\":null},"
    "{\"name\":\"F3\",\"label\":null,\"lockable\":true,\"icon\":null,\"selectedIcon\":null}],"
    "\"rosterGroups\":[],\"attributes\":[{\"name\":\"x\",\"value\":null}]}},"
    "{\"type\":\"rosterEntry\",\"data\":{\"name\":\"SP \\\"Daylight\\\" 4449 \\u00e9\",\"address\":\"4449\",\"isLongAddress\":true,"
    "\"functionKeys\":[{\"name\":\"F2\",\"label\":\"Whistle\",\"lockable\":false}]}},"
    "{\"type\":\"rosterEntry\",\"data\":{\"name\":\"No address\",\"address\":\"\",\"isLongAddress\":false,\"functionKeys\":[]}}]";

void JmriRoster_self_test(void) {

    JmriRoster_json_begin();

    bool ok = true;

    for (const char *p = _sample; *p && ok; p++) {

        ok = JmriRoster_json_feed(*p);

    }

    bool complete = JmriRoster_json_end();
    JmriRoster_set_loaded("the built-in test sample");

    const jmri_roster_entry_t *a = JmriRoster_find(100, false);
    const jmri_roster_entry_t *b = JmriRoster_find(4449, true);

    bool pass = ok && complete && JmriRoster_count() == 2 && a && b
                && a->has_label == 0x7 && a->momentary == 0x4 && strcmp(a->label[2], "Horn") == 0
                && strcmp(b->name, "SP \"Daylight\" 4449 ?") == 0 && b->momentary == 0x4;

    Console.println(pass ? F("roster test: PASS") : F("roster test: FAIL"));
    JmriRoster_print();

    for (uint16_t i = 0; i < JmriRoster_count(); i++) {

        JmriRoster_print_entry(JmriRoster_get(i));

    }
}
