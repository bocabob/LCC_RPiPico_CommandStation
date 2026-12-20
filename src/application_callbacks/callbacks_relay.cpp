/*
 * callbacks_relay.cpp -- see callbacks_relay.h.
 */

#include "callbacks_relay.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes

#include "Arduino.h"
#include "../../dcc_user_config.h"           // DCC_COMPILE_RAILCOM
#include "../dcc/dcc_defines.h"
#include "../dcc/dcc_types.h"
#include "../dcc/dcc_railcom_utilities.h"
#include "callbacks_dcc_cv.h"

#if defined(DCC_COMPILE_RAILCOM)

#define RELAY_EVENT_TAIL      0xB010ULL   // <booster node ID>.B0.10
#define RELAY_VERSION         1
#define RELAY_PACKET_MAX      8
#define RELAY_CH2_MAX         DCC_RAILCOM_CH2_MAX_BYTES
#define RELAY_RING            8

typedef struct {

    uint64_t source;                      // the booster's node ID (the event's high 48 bits)
    uint8_t  packet[RELAY_PACKET_MAX];    // the packet its cutout followed, without its check byte
    uint8_t  packet_count;
    uint8_t  ch2[RELAY_CH2_MAX];          // Channel 2's raw codewords
    uint8_t  ch2_count;

} relay_entry_t;

// ---- Core 0 -> Core 1 (single producer, single consumer) ----------------------------------------
static relay_entry_t _ring[RELAY_RING];
static volatile uint8_t _head = 0;        // Core 0 writes
static volatile uint8_t _tail = 0;        // Core 1 writes

static openlcb_node_t *_station = NULL;

// Core 0's counters.
static volatile uint32_t _received = 0;
static volatile uint32_t _malformed = 0;  // a .B0.10 report of another version, or lengths that do not fit
static volatile uint32_t _ring_full = 0;

// Core 1's.
static uint32_t _pom = 0;                 // POM datagrams handed on
static uint32_t _other = 0;               // a decoded datagram that is not POM (XPOM, ...)
static uint32_t _not_ok = 0;              // ACK or NACK alone, or codewords that did not decode
static uint64_t _last_source = 0;

static void _print_node_id(uint64_t id) {

    for (int i = 5; i >= 0; i--) {
        uint8_t b = (uint8_t)(id >> (i * 8));
        if (b < 0x10) {
            Console.print('0');
        }
        Console.print(b, HEX);
        if (i > 0) {
            Console.print('.');
        }
    }
}

void CallbacksRelay_initialize(openlcb_node_t *station_node) {

    _station = station_node;
}

void CallbacksRelay_on_pc_event_report_with_payload(openlcb_node_t *openlcb_node, event_id_t *event_id, uint16_t count, event_payload_t *payload) {

    // Every node of the pool gets the call: take the station node's copy only.
    if (!_station || openlcb_node != _station || !event_id || !payload) {
        return;
    }

    if ((*event_id & 0xFFFFULL) != RELAY_EVENT_TAIL) {
        return;
    }

    const uint8_t *b = (const uint8_t *)payload;   // the bytes after the event ID; count of them

    if (count < 5 || b[0] != RELAY_VERSION) {
        _malformed = _malformed + 1;
        return;
    }

    uint8_t p = b[2];
    if (p < 2 || p > RELAY_PACKET_MAX || count < (uint16_t)(4 + p)) {
        _malformed = _malformed + 1;
        return;
    }

    uint8_t r = b[3 + p];
    if (r < 1 || r > RELAY_CH2_MAX || count < (uint16_t)(4 + p + r)) {
        _malformed = _malformed + 1;
        return;
    }

    uint8_t head = _head;
    uint8_t next = (uint8_t)((head + 1) % RELAY_RING);

    if (next == _tail) {
        _ring_full = _ring_full + 1;
        return;
    }

    relay_entry_t *e = &_ring[head];
    e->source = (uint64_t)(*event_id >> 16);
    e->packet_count = p;
    for (uint8_t i = 0; i < p; i++) {
        e->packet[i] = b[3 + i];
    }
    e->ch2_count = r;
    for (uint8_t i = 0; i < r; i++) {
        e->ch2[i] = b[4 + p + i];
    }

    _received = _received + 1;
    __sync_synchronize();                 // the entry before the index that publishes it
    _head = next;
}

void CallbacksRelay_run(void) {

    while (_tail != _head) {

        __sync_synchronize();             // the index before the entry it published
        relay_entry_t e = _ring[_tail];
        __sync_synchronize();             // finish reading before handing the slot back
        _tail = (uint8_t)((_tail + 1) % RELAY_RING);

        _last_source = e.source;

        dcc_railcom_datagram_t dg;
        dcc_railcom_result_enum result = DccRailcomUtilities_decode_ch2(e.ch2, e.ch2_count, &dg);

        if (result != DCC_RAILCOM_RESULT_OK) {
            _not_ok++;
            continue;
        }

        if (dg.datagram_id != DCC_RAILCOM_ID_POM || dg.count < 1) {
            _other++;
            continue;
        }

        _pom++;
        CallbacksDccCv_on_relayed_pom(e.packet, e.packet_count, dg.data[0], e.source);
    }
}

void CallbacksRelay_print_status(void) {

    Console.println(F("Booster POM relay (<booster ID>.B0.10, railcom_lcc_reporting.md section E):"));
    Console.print(F("  received "));
    Console.print(_received);
    Console.print(F(", malformed "));
    Console.print(_malformed);
    Console.print(F(", lost (queue full) "));
    Console.println(_ring_full);
    Console.print(F("  POM replies handed to the programmer "));
    Console.print(_pom);
    Console.print(F(", other datagrams "));
    Console.print(_other);
    Console.print(F(", ACK/NACK alone or undecodable "));
    Console.println(_not_ok);
    if (_last_source) {
        Console.print(F("  last from booster "));
        _print_node_id(_last_source);
        Console.println();
    }
}

#else   // no RailCom compiled in: nothing to relay into

void CallbacksRelay_initialize(openlcb_node_t *station_node) { (void)station_node; }
void CallbacksRelay_on_pc_event_report_with_payload(openlcb_node_t *openlcb_node, event_id_t *event_id, uint16_t count, event_payload_t *payload) {
    (void)openlcb_node; (void)event_id; (void)count; (void)payload;
}
void CallbacksRelay_run(void) {}
void CallbacksRelay_print_status(void) {}

#endif /* DCC_COMPILE_RAILCOM */
