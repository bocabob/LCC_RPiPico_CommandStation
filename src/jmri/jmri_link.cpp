/*
 * jmri_link.cpp -- reads JMRI's roster and LCC turnouts over WiFi. See jmri_link.h.
 *
 * Not vendored; CommandStation's own code.
 */

#include "jmri_link.h"
#include "jmri_roster.h"
#include "jmri_turnouts.h"
#include "../console_out.h"

#include "Arduino.h"
#include <string.h>

#if defined(PICO_CYW43_SUPPORTED)
#include <WiFi.h>
#include <LEAmDNS.h>
#include "../application_callbacks/callbacks_hub.h"
#endif

// Requests from the serial console (Core 1) or the display, carried out here on Core 0.
static volatile bool _want_print = false;
static volatile bool _want_reload = false;
static volatile bool _want_test = false;
static volatile bool _want_turnouts_print = false;
static volatile bool _want_turnouts_test = false;

void JmriLink_request_print(void) {

    _want_print = true;
}

void JmriLink_request_reload(void) {

    _want_reload = true;
}

void JmriLink_request_self_test(void) {

    _want_test = true;
}

void JmriLink_request_turnouts_print(void) {

    _want_turnouts_print = true;
}

void JmriLink_request_turnouts_self_test(void) {

    _want_turnouts_test = true;
}

// What is read from JMRI, in this order: each a JSON document fed to its table's reader.
typedef struct {

    const char *path;
    const char *what;                        // for the console: "JMRI <what>: ..."
    const char *unit;                        // "<count> <unit> loaded"
    void (*begin)(void);
    bool (*feed)(char c);
    bool (*end)(void);
    void (*set_loaded)(const char *source);
    uint16_t (*count)(void);

} jmri_doc_t;

static const jmri_doc_t _docs[] = {
    { "/json/roster",   "roster",   "locomotive(s)",  JmriRoster_json_begin,   JmriRoster_json_feed,   JmriRoster_json_end,   JmriRoster_set_loaded,   JmriRoster_count },
    { "/json/turnouts", "turnouts", "LCC turnout(s)", JmriTurnouts_json_begin, JmriTurnouts_json_feed, JmriTurnouts_json_end, JmriTurnouts_set_loaded, JmriTurnouts_count },
};

#define DOC_COUNT  (sizeof(_docs) / sizeof(_docs[0]))

#if defined(PICO_CYW43_SUPPORTED)

typedef enum { L_IDLE, L_STATUS, L_HEADERS, L_BODY } link_state_t;

static link_state_t _state = L_IDLE;
static WiFiClient _client;
static uint8_t _doc = 0;                    // the document being read
static bool _doc_loaded[DOC_COUNT];         // read from JMRI since boot (a self test's sample does not count)
static uint8_t _ip[4];                      // the JMRI being read from
static uint16_t _port = JMRI_WEB_PORT;      // and its web server's port
static uint32_t _next_try_ms = 0;           // 0 = as soon as a JMRI is found
static uint32_t _started_ms = 0;
static char _source[24] = "";               // "192.168.1.20:12080"
static char _status[48];                    // the reply's status line
static uint8_t _status_len = 0;
static uint32_t _tail = 0;                  // the last four bytes of the headers
static uint32_t _body_bytes = 0;
static bool _no_answer = false;             // the last attempt failed
static bool _said_settling = false;         // "waiting for the WiFi hub's new connection" shown

// ---- Finding JMRI (2026-10-02) --------------------------------------------------------------
// JMRI's web server announces itself by mDNS as an "_http._tcp" service whose TXT record has a
// "json" key (and "path"; jmri.jar's jmri/web/server/WebServer). A standing query, installed
// whenever the hub has (re)started mDNS and kept current by the hub's MDNS.update(), lists every
// web server on the network; the first one with that key is JMRI -- the one at the WiFi hub
// client's address if there are several. This finds JMRI however JMRI reaches the LCC bus (WiFi,
// USB, a CAN adapter). Before, the station only knew a JMRI connected to its WiFi hub, so the
// roster loaded only once something (LCC Pro, say) connected over WiFi. That remains the fallback
// when no JMRI answers by mDNS, on JMRI's default port.

#define JMRI_FIND_EVERY_MS  1000
#define JMRI_REQUERY_MS     15000   // while no JMRI is found, ask again this often (bench 2026-10-03:
                                    // LEAmDNS sends a query once and then only when an answer's TTL
                                    // runs out, so a JMRI started later was found only much later)
#define JMRI_CHECK_MS       10000   // how long a [Roster] press keeps looking for JMRI
#define JMRI_FEEDBACK_MS    1500    // "checking for JMRI..." shows at least this long after a press

static MDNSResponder::hMDNSServiceQuery _query = 0;
static uint32_t _query_generation = 0;      // the mDNS start the query belongs to
static uint32_t _last_find_ms = 0;
static uint32_t _last_query_ms = 0;
static bool _checking = false;              // a [Roster] press is looking for JMRI
static uint32_t _check_until_ms = 0;
static uint32_t _feedback_until_ms = 0;
static bool _check_failed = false;          // the last press found no JMRI
static bool _found = false;                 // what the last look found
static bool _found_by_mdns = false;
static uint8_t _found_ip[4];
static uint16_t _found_port = JMRI_WEB_PORT;

static bool _all_loaded(void);

// Sends a fresh query now: a new query asks the network at once (JMRI answers within a second).
static void _requery(void) {

    if (_query) {
        MDNS.removeServiceQuery(_query);
    }

    _query = MDNS.installServiceQuery("http", "tcp",
                                      [](const MDNSResponder::MDNSServiceInfo &, MDNSResponder::AnswerType, bool) {});
    _last_query_ms = millis();
}

static void _find_jmri(void) {

    if (millis() - _last_find_ms < JMRI_FIND_EVERY_MS) {
        return;
    }
    _last_find_ms = millis();

    uint32_t generation = CallbacksHub_mdns_generation();

    if (generation == 0) {

        _query = 0;                          // mDNS is down; its queries went with it
        _query_generation = 0;

    } else if (generation != _query_generation) {

        _query = 0;                          // the old one went with the old mDNS start
        _requery();
        _query_generation = generation;

    } else if (!_found_by_mdns && !_all_loaded() && millis() - _last_query_ms >= JMRI_REQUERY_MS) {

        _requery();                          // no JMRI answered yet: ask again

    }

    uint8_t client[4];
    bool has_client = CallbacksHub_wifi_client_address(client);

    _found = false;
    _found_by_mdns = false;

    if (_query) {

        std::vector<MDNSResponder::MDNSServiceInfo> answers = MDNS.answerInfo(_query);

        for (auto &answer : answers) {

            if (!answer.value("json") || !answer.hostPortAvailable()) {
                continue;                    // not JMRI's web server, or not complete yet
            }

            std::vector<IPAddress> ips = answer.IP4Adresses();

            if (ips.empty()) {
                continue;
            }

            bool at_client = has_client && ips[0][0] == client[0] && ips[0][1] == client[1]
                             && ips[0][2] == client[2] && ips[0][3] == client[3];

            if (!_found || at_client) {

                for (int b = 0; b < 4; b++) {
                    _found_ip[b] = ips[0][b];
                }
                _found_port = answer.hostPort();
                _found = true;
                _found_by_mdns = true;

            }
        }
    }

    if (!_found && has_client) {

        for (int b = 0; b < 4; b++) {
            _found_ip[b] = client[b];
        }
        _found_port = JMRI_WEB_PORT;
        _found = true;

    }
}

static bool _found_is_new(void) {

    return _found && (memcmp(_found_ip, _ip, 4) != 0 || _found_port != _port);
}

static void _say(const char *what) {

    Console.print(F("JMRI "));
    Console.print(what);
    Console.print(F(": "));
}

static bool _all_loaded(void) {

    for (uint8_t d = 0; d < DOC_COUNT; d++) {
        if (!_doc_loaded[d]) {
            return false;
        }
    }

    return true;
}

static void _retry_later(void) {

    _no_answer = true;
    _client.stop();
    _state = L_IDLE;
    _next_try_ms = millis() + JMRI_RETRY_MS;

    if (_next_try_ms == 0) {
        _next_try_ms = 1;
    }
}

// Reads the first document not yet read.
static void _start(void) {

    _doc = 0;
    while (_doc < DOC_COUNT && _doc_loaded[_doc]) {
        _doc++;
    }

    if (_doc >= DOC_COUNT) {
        return;
    }

    const jmri_doc_t *doc = &_docs[_doc];

    snprintf(_source, sizeof(_source), "%u.%u.%u.%u:%u", _ip[0], _ip[1], _ip[2], _ip[3], _port);

    _client.setTimeout(JMRI_CONNECT_TIMEOUT_MS);

    if (!_client.connect(IPAddress(_ip[0], _ip[1], _ip[2], _ip[3]), _port)) {

        _say(doc->what);
        Console.print(F("no answer from "));
        Console.print(_source);
        Console.println(F(" (is JMRI's web server running?) -- trying again in 60 s"));
        _retry_later();
        return;

    }

    char request[112];
    snprintf(request, sizeof(request), "GET %s HTTP/1.0\r\nHost: %u.%u.%u.%u\r\nAccept: application/json\r\n\r\n",
             doc->path, _ip[0], _ip[1], _ip[2], _ip[3]);
    _client.write((const uint8_t *) request, strlen(request));

    _say(doc->what);
    Console.print(F("reading from "));
    Console.println(_source);

    _state = L_STATUS;
    _started_ms = millis();
    _status_len = 0;
    _tail = 0;
    _body_bytes = 0;
}

static void _finish(void) {

    const jmri_doc_t *doc = &_docs[_doc];

    bool complete = doc->end();
    _client.stop();

    if (!complete) {

        _say(doc->what);
        Console.print(F("the reply ended early or was not the expected JSON ("));
        Console.print(_body_bytes);
        Console.println(F(" bytes) -- trying again in 60 s"));
        _retry_later();
        return;

    }

    doc->set_loaded(_source);
    _doc_loaded[_doc] = true;
    _state = L_IDLE;

    _say(doc->what);
    Console.print(doc->count());
    Console.print(' ');
    Console.print(doc->unit);
    Console.print(F(" loaded from "));
    Console.print(_source);
    Console.print(F(" ("));
    Console.print(_body_bytes);
    Console.print(F(" bytes, "));
    Console.print(millis() - _started_ms);
    Console.println(F(" ms)"));

    if (_all_loaded()) {

        _no_answer = false;
        _check_failed = false;

    } else {

        _start();   // the next document, from the same JMRI

    }
}

static void _read(void) {

    const jmri_doc_t *doc = &_docs[_doc];

    if (millis() - _started_ms > JMRI_FETCH_TIMEOUT_MS) {

        _say(doc->what);
        Console.println(F("JMRI took too long to answer -- trying again in 60 s"));
        _retry_later();
        return;

    }

    for (int n = 0; n < JMRI_READ_PER_PASS && _client.available() > 0; n++) {

        char c = (char) _client.read();

        if (_state == L_STATUS) {

            if (c == '\n') {

                _status[_status_len] = '\0';

                // "HTTP/1.1 200 OK"
                const char *code = strchr(_status, ' ');

                if (!code || atoi(code + 1) != 200) {

                    _say(doc->what);
                    Console.print(F("JMRI answered \""));
                    Console.print(_status);
                    Console.println(F("\" -- trying again in 60 s"));
                    _retry_later();
                    return;

                }

                _state = L_HEADERS;
                _tail = 0x0D0A;   // the status line's \r\n: an empty line right after it ends the headers

            } else if (c != '\r' && _status_len < sizeof(_status) - 1) {

                _status[_status_len++] = c;

            }

        } else if (_state == L_HEADERS) {

            // The headers end at the first empty line: \r\n\r\n (or a bare \n\n).
            _tail = (_tail << 8) | (uint8_t) c;

            if (_tail == 0x0D0A0D0A || (_tail & 0xFFFF) == 0x0A0A) {

                doc->begin();
                _state = L_BODY;

            }

        } else {

            _body_bytes++;

            if (!doc->feed(c)) {

                _say(doc->what);
                Console.println(F("the reply is not the expected JSON -- trying again in 60 s"));
                _retry_later();
                return;

            }

        }

    }

    if (_client.available() == 0 && !_client.connected()) {

        if (_state == L_BODY) {

            _finish();

        } else {

            _say(doc->what);
            Console.println(F("JMRI closed the connection before sending it -- trying again in 60 s"));
            _retry_later();

        }

    }
}

#endif /* PICO_CYW43_SUPPORTED */

bool JmriLink_status(char *out, unsigned size) {

#if defined(PICO_CYW43_SUPPORTED)

    uint16_t n = JmriRoster_count();
    uint16_t t = JmriTurnouts_count();

    if (_state != L_IDLE) {

        snprintf(out, size, "reading from JMRI...");

    } else if (_want_reload || _checking || (int32_t) (millis() - _feedback_until_ms) < 0) {

        snprintf(out, size, "checking for JMRI...");

    } else if (_check_failed) {

        snprintf(out, size, "no JMRI found (kept %u locos, %u turnouts)", n, t);

    } else if (_all_loaded()) {

        // "192.168.10.178:12080" -> the address only
        char host[24];
        strncpy(host, _source, sizeof(host) - 1);
        host[sizeof(host) - 1] = '\0';
        char *colon = strchr(host, ':');
        if (colon) {
            *colon = '\0';
        }

        snprintf(out, size, "%u locos, %u turnouts from %s", n, t, host);

    } else if (_no_answer) {

        snprintf(out, size, "no answer from JMRI, retrying");

    } else if (!_found) {

        snprintf(out, size, CallbacksHub_mdns_generation() ? "looking for JMRI's web server" : "waiting for WiFi");

    } else if (JmriRoster_loaded_ms() != 0 || JmriTurnouts_loaded_ms() != 0) {

        snprintf(out, size, "%u locos, %u turnouts, test sample", n, t);

    } else {

        snprintf(out, size, "not read yet");

    }

    return true;

#else

    (void) out;
    (void) size;
    return false;

#endif
}

// A self test replaced the table of document d with its sample.
static void _after_self_test(uint8_t d, const char *what) {

#if defined(PICO_CYW43_SUPPORTED)
    _doc_loaded[d] = false;   // JMRI's copy is gone: the automatic read brings it back
    Console.print(what);
    Console.println(F(" test: the sample replaced the table -- JMRI's is read again as soon as a JMRI is connected"));
#else
    (void) d;
    Console.print(what);
    Console.println(F(" test: the sample is now the table (this build has no WiFi to read JMRI's)"));
#endif
}

void JmriLink_run(void) {

    bool busy = false;
#if defined(PICO_CYW43_SUPPORTED)
    busy = (_state != L_IDLE);
#endif

    if (_want_test || _want_turnouts_test) {

        if (busy) {

            Console.println(F("self test: a read from JMRI is in progress -- try again in a moment"));

        } else if (_want_test) {

            JmriRoster_self_test();
            _after_self_test(0, "roster");

        } else {

            JmriTurnouts_self_test();
            _after_self_test(1, "turnouts");

        }

        _want_test = false;
        _want_turnouts_test = false;

    }

    if (_want_print) {

        _want_print = false;
        JmriRoster_print();

    }

    if (_want_turnouts_print) {

        _want_turnouts_print = false;
        JmriTurnouts_print();

    }

#if defined(PICO_CYW43_SUPPORTED)

    if (_state != L_IDLE) {

        _read();
        return;

    }

    // [Roster] or `roster reload`: look for JMRI afresh, for up to JMRI_CHECK_MS, then read.
    if (_want_reload) {

        _want_reload = false;
        _checking = true;
        _check_failed = false;
        _check_until_ms = millis() + JMRI_CHECK_MS;
        _feedback_until_ms = millis() + JMRI_FEEDBACK_MS;

        if (CallbacksHub_mdns_generation() != 0) {
            _requery();
        }
        _last_find_ms = 0;                   // look at once
        Console.println(F("JMRI: checking for JMRI..."));

    }

    _find_jmri();

    if (_checking && !_found && (int32_t) (millis() - _check_until_ms) >= 0) {

        _checking = false;
        _check_failed = true;
        Console.println(F("JMRI: no JMRI found (its web server announces itself by mDNS once it is running) -- nothing read"));

    }

    bool reload = _checking && _found;
    bool due = reload || (!_all_loaded() && (_next_try_ms == 0 || (int32_t) (millis() - _next_try_ms) >= 0 || _found_is_new()));

    if (!due || !_found) {

        return;

    }

    // Not while a hub client's connect burst may be under way (2026-10-14): JMRI's takes about 18
    // of lwIP's 24 receive buffers, and the roster read beside it took the rest (work_plan.md,
    // Phase 17's checks). JMRI starting up connects to the hub and announces its web server at
    // the same moment, so the read would start in the middle of it. A [Roster] press waits too.
    if (CallbacksHub_wifi_settling()) {

        if (!_said_settling) {
            Console.println(F("JMRI: waiting for the WiFi hub's new connection to settle before reading"));
            _said_settling = true;
        }
        return;

    }

    _said_settling = false;
    _checking = false;

    if (_found_is_new()) {

        Console.print(F("JMRI: web server at "));
        Console.print(_found_ip[0]); Console.print('.'); Console.print(_found_ip[1]); Console.print('.');
        Console.print(_found_ip[2]); Console.print('.'); Console.print(_found_ip[3]); Console.print(':');
        Console.print(_found_port);
        Console.println(_found_by_mdns ? F(" (found by mDNS)") : F(" (the WiFi hub's client, JMRI's default port)"));

    }

    memcpy(_ip, _found_ip, 4);
    _port = _found_port;

    if (reload) {

        for (uint8_t d = 0; d < DOC_COUNT; d++) {
            _doc_loaded[d] = false;   // read everything again
        }

    }

    _start();

#else

    if (_want_reload) {

        _want_reload = false;
        Console.println(F("JMRI: this build has no WiFi (build for the Pico 2 W)"));

    }

#endif
}
