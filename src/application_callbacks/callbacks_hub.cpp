/*
 * callbacks_hub.cpp -- the LCC hub: USB, and WiFi on a Pico 2 W build. See callbacks_hub.h.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "callbacks_hub.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#include "Arduino.h"

#include "../openlcb/openlcb_gridconnect.h"
#include "../drivers/canbus/can_rx_statemachine.h"
#include "../pico/rpi_pico_can_drivers.h"
#include "../config/config_mem_helper.h"
#include "callbacks_power.h"           // CallbacksPower_hub_client_connected()
#include "../net_listen.h"
#include "../../BoardSettings.h"       // CS_WIFI_AP_PASSWORD, CS_WIFI_AP_ADDRESS (Phase 17c)

#if defined(PICO_CYW43_SUPPORTED)
#include <WiFi.h>
#include <LEAmDNS.h>
#include <LwipIntfDev.h>
#include <utility/CYW43shim.h>
#include <pico/cyw43_arch.h>
#include <lwip_wrap.h>                 // LWIPMutex: lwIP's lock (core 6.2.0 asserts it is held)
#include "dhcpserver/dhcpserver.h"     // the access point's DHCP server (the core's WiFi library, Phase 17c)
#include "lwip/tcp.h"
#include "lwip/priv/tcp_priv.h"        // tcp_active_pcbs, tcp_ack_now()
#endif

// Frames from the links waiting for the CAN controller. A power of two.
#define HUB_TX_QUEUE  32

// Text waiting for each link, drained as the link has room. Powers of two.
//   USB: the core's own USB transmit buffer is 256 bytes (tusb_config.h's CFG_TUD_CDC_TX_BUFSIZE),
//   about 8 frames: a burst of replies (a 17-frame SNIP) overflowed it and the rest was dropped
//   (bench, 2026-09-26: 300-600 lost). 16 KB holds about 500 frames.
#define HUB_USB_RING  16384
#define HUB_TCP_RING  8192

// What a WiFi client has sent, taken out of lwIP at once and parsed from here (2026-10-14), 4 KB
// (HUB_TCP_IN, callbacks_hub.h). lwIP keeps each TCP segment it receives in one of its 24 receive
// buffers (PBUF_POOL) until it is read. When the queue is full the hub stops reading, so TCP's own
// flow control holds JMRI back as before.
//
// What the bench found (work_plan.md, Phase 17's checks): JMRI sends some 64 KB in the seconds
// after it connects (about 2,100 frames, the same each time), faster than CAN carries it (its
// busiest second, 25-30 KB, is about all CAN takes). While the hub is behind, lwIP holds a full
// TCP window of it, 11,680 bytes (the core's TCP_WND), in segments of ~20 frames: about 18 of the
// 24 receive buffers, however large this queue (16 KB did no better than 4 KB) and however the
// ACKs are timed (holding them back changed nothing). So a roster read, the other large transfer
// into the station, waits until a new client's burst is over (CallbacksHub_wifi_settling()): the
// two together had taken all 24, and while none is free the WiFi driver drops what arrives.
// The burst comes when JMRI's own start-up gets to it, not at a fixed time after it connects (a
// wait of 10 s missed it, bench 2026-10-14), so the wait follows the burst itself: a second in
// which the hub took HUB_BURST_BYTES or more from the client (JMRI's busiest is 25-30 KB; its
// everyday traffic far less), then until neither that nor the hub being behind has happened for
// HUB_SETTLE_QUIET_MS. A client that sends no such burst is waited out for HUB_SETTLE_MAX_MS.
#define HUB_BURST_BYTES      8192
#define HUB_SETTLE_QUIET_MS  3000
#define HUB_SETTLE_MAX_MS    60000

// Text parsed from one link in one pass (a frame is about 30 characters). 128 at first; 512 so the
// input queue empties as fast as the CAN queue takes frames, even on a slow pass (2026-10-14).
#define HUB_PARSE_PER_PASS  512

// WiFi: how long a connection attempt may take, and the wait before the next one.
#define WIFI_CONNECT_TIMEOUT_MS  30000
#define WIFI_RETRY_MS            10000

// The hub's port could not be bound (net_listen.h): try again this often.
#define HUB_LISTEN_RETRY_MS      1000

// ---- Links ---------------------------------------------------------------------------------

#define LINK_USB    0
#define LINK_TCP0   1
#define LINK_COUNT  (1 + HUB_TCP_CLIENTS)
#define LINK_NONE   0xFF

typedef enum { PARSE_START, PARSE_ID, PARSE_DATA } parse_enum;

typedef struct {

    bool active;
    uint8_t *ring;
    uint32_t ring_size;
    uint32_t head;                    // next byte to hand to the link
    uint32_t tail;                    // next free byte (both count up; index with & (ring_size - 1))

    // GridConnect parser -- one per link. The library's own parser keeps its state in statics,
    // so it can only serve one stream (upstream_fixes/README_openlcb.md).
    parse_enum parse;
    uint8_t len;
    char text[MAX_GRID_CONNECT_LEN];

    // WiFi links: what the client has sent, waiting to be parsed (HUB_TCP_IN; NULL for USB).
    uint8_t *in;
    uint32_t in_size;
    uint32_t in_head;                 // next byte to parse
    uint32_t in_tail;                 // next free byte (both count up)
    uint32_t in_since_ms;             // when the client connected
    uint32_t in_total;                // bytes taken from it since it connected
    uint32_t in_sec_ms;               // the second being counted: its start
    uint32_t in_sec_bytes;            //   bytes taken from the client in it
    uint32_t in_peak_sec;             // the most taken in any one second (`net`)
    bool in_burst_seen;               // a second with HUB_BURST_BYTES or more: its connect burst
    uint32_t in_burst_ms;             //   the last such moment

    uint32_t to;
    uint32_t from;
    uint32_t dropped;

} hub_link_t;

static uint8_t _usb_ring[HUB_USB_RING];
static hub_link_t _links[LINK_COUNT];

static bool _usb_hub = false;

static can_msg_t _tx_queue[HUB_TX_QUEUE];
static uint8_t   _tx_head = 0;
static uint8_t   _tx_tail = 0;

static uint8_t   _injecting_from = LINK_NONE; // a frame from this link is going through the station's receive path

static openlcb_node_t *_station = NULL;

#if defined(PICO_CYW43_SUPPORTED)

static uint8_t _tcp_rings[HUB_TCP_CLIENTS][HUB_TCP_RING];
static uint8_t _tcp_in[HUB_TCP_CLIENTS][HUB_TCP_IN];
static uint32_t _tcp_in_most = 0;          // the fullest any client's input queue has been (`net`)
static uint32_t _behind_ms = 0;            // when an input queue was last more than half full
static WiFiServer _server(HUB_TCP_PORT);

// The station's WiFi interface, built from the core's own parts instead of its WiFi object
// (bench, 2026-09-27). The core's WiFi.begin() AND WiFi.beginNoBlock() both wait inside
// CYW43::begin() until the network accepts the join or 15 s pass (Arduino-Pico 6.1.1,
// CYW43shim.cpp) -- far past the 3 s watchdog, so the station reset while "joining". This
// device starts the join and returns at once; the chip finishes it on its own, and lwIP's DHCP
// takes over when the link comes up. The netif is set up once, at the first join, and kept:
// leaving and joining again only talks to the chip, so nothing here blocks.
class HubCyw43 : public CYW43 {

public:

    HubCyw43(int8_t cs, arduino::SPIClass &spi, int8_t intr) : CYW43(cs, spi, intr) {}

    // Called once by LwipIntfDev::begin(), which then starts DHCP. What CYW43::begin() does for
    // a station, without its wait.
    bool begin(const uint8_t *address, netif *nif) {

        (void) address;
        _self  = &cyw43_state;
        _netif = nif;
        _itf   = CYW43_ITF_STA;

        cyw43_arch_enable_sta_mode();
        cyw43_wifi_get_mac(_self, _itf, nif->hwaddr);

        uint8_t mdns_mac[] = { 0x01, 0x00, 0x5E, 0x00, 0x00, 0xFB };   // mDNS multicast
        cyw43_wifi_update_multicast_filter(_self, mdns_mac, true);
        cyw43_wifi_pm(_self, 0xA11140);                               // no power saving, as the core does

        return join();
    }

    // Starts a join with the SSID and password set; returns without waiting.
    //
    // Security (2026-10-03, bench: a phone hotspot showed the station only for a moment, as
    // "Unknown" with its MAC address, and never gave it an address): the join asked for WPA2 only
    // (as the core's own does), which a WPA3 or WPA2/WPA3 hotspot refuses at the handshake. It now
    // asks for WPA2/WPA3 first and, after a failed attempt, plain WPA2 next, alternating, so both
    // new hotspots and older WPA2-only routers work; the mode that worked is kept for reconnects.
    bool join(void) {

        bool open = (_password == nullptr) || (_password[0] == 0);

        return cyw43_wifi_join(&cyw43_state, strlen(_ssid), (const uint8_t *) _ssid,
                               open ? 0 : strlen(_password), open ? nullptr : (const uint8_t *) _password,
                               open ? CYW43_AUTH_OPEN : _auth, nullptr, CYW43_CHANNEL_NONE) == 0;
    }

    // The other security mode for the next join (after one that failed).
    void next_security(void) {

        _auth = (_auth == CYW43_AUTH_WPA3_WPA2_AES_PSK) ? CYW43_AUTH_WPA2_AES_PSK : CYW43_AUTH_WPA3_WPA2_AES_PSK;
    }

    const __FlashStringHelper *security(void) const {

        return (_auth == CYW43_AUTH_WPA3_WPA2_AES_PSK) ? F("WPA2/WPA3") : F("WPA2");
    }

    // The driver's link state: CYW43_LINK_JOIN while joining or joined; below zero once a join has
    // failed (CYW43_LINK_BADAUTH, CYW43_LINK_NONET, CYW43_LINK_FAIL).
    int link(void) {

        return cyw43_wifi_link_status(&cyw43_state, CYW43_ITF_STA);
    }

    void leave(void) {

        cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
    }

    bool joined(void) {

        return cyw43_wifi_link_status(&cyw43_state, CYW43_ITF_STA) == CYW43_LINK_JOIN;
    }

private:

    uint32_t _auth = CYW43_AUTH_WPA3_WPA2_AES_PSK;
};

// Why a join failed, from the driver's link state.
static const __FlashStringHelper *_join_failure(int link) {

    switch (link) {
        case CYW43_LINK_BADAUTH: return F("authentication failed: wrong password, or a security mode this one cannot do");
        case CYW43_LINK_NONET:   return F("network not found: wrong name, out of range, or not on 2.4 GHz");
        case CYW43_LINK_FAIL:    return F("the connection failed");
        default:                 return F("no answer in 30 s");
    }
}

#define WIFI_FAIL_GRACE_MS  1000    // a fresh join's link state can still show the last failure

static LwipIntfDev<HubCyw43> _net(1);
static bool                  _net_started = false;

// Joined and given an address by DHCP.
static bool _net_up(void) {

    return _net.joined() && _net.localIP().isSet();
}
static WiFiClient _clients[HUB_TCP_CLIENTS];

// ---- The station's own access point (Phase 17c, 2026-10-13) ------------------------------------
// With WiFi On and no network name stored (a new or factory-reset station), or with Access Point
// chosen, the station opens its own network instead of joining one: named after it (_hostname),
// with CS_WIFI_AP_PASSWORD (BoardSettings.h), the station at CS_WIFI_AP_ADDRESS, and a DHCP server
// for the devices that join. It is the core's own CYW43 interface run as an access point
// (CYW43shim.cpp): unlike its station mode, its begin() does not wait, so it is used as it is,
// beside the hub's own station interface above. It is set up each time it opens and taken down
// each time it closes, as the core's WiFi.softAP() does. The hub's port, mDNS and the web page
// (callbacks_web.h, which follows CallbacksHub_mdns_generation()) work on it as on a joined network.
static LwipIntfDev<CYW43> _ap(1);
static dhcp_server_t      _dhcp;
static const uint8_t      _ap_address[4] = { CS_WIFI_AP_ADDRESS };

typedef enum { NET_OFF, NET_START, NET_CONNECTING, NET_UP, NET_WAIT_RETRY, NET_AP } wifi_enum;   // not WIFI_*: the WiFi library has WIFI_OFF

// What WiFi should be doing now, from the CDI's WiFi setting (17c's table, work_plan.md).
typedef enum { WANT_OFF, WANT_STATION, WANT_AP } want_enum;

static want_enum _want(void) {

    uint8_t mode = ConfigMemHelper_wifi_mode();

    if (mode == CSCFG_WIFI_OFF) {
        return WANT_OFF;
    }
    if (mode == CSCFG_WIFI_AP || ConfigMemHelper_wifi_ssid()[0] == '\0') {
        return WANT_AP;
    }
    return WANT_STATION;
}

static wifi_enum _wifi = NET_OFF;
static uint32_t  _wifi_since_ms = 0;
static bool      _wifi_changed = false;
static bool      _wifi_change_pending = false;    // a CDI write: apply once the writes have stopped
static uint32_t  _wifi_change_ms = 0;
#define WIFI_APPLY_AFTER_MS  3000
static char      _hostname[24] = "lcc-command-station";

#endif

static void _link_reset(hub_link_t *link) {

    link->head = link->tail = 0;
    link->in_head = link->in_tail = 0;
    link->in_since_ms = link->in_sec_ms = millis();
    link->in_total = link->in_sec_bytes = link->in_peak_sec = 0;
    link->in_burst_seen = false;
    link->in_burst_ms = 0;
    link->parse = PARSE_START;
    link->len = 0;
}

void CallbacksHub_initialize(openlcb_node_t *command_station_node) {

    _station = command_station_node;

    memset(_links, 0, sizeof(_links));
    _links[LINK_USB].ring = _usb_ring;
    _links[LINK_USB].ring_size = HUB_USB_RING;

#if defined(PICO_CYW43_SUPPORTED)
    for (int i = 0; i < HUB_TCP_CLIENTS; i++) {
        _links[LINK_TCP0 + i].ring = _tcp_rings[i];
        _links[LINK_TCP0 + i].ring_size = HUB_TCP_RING;
        _links[LINK_TCP0 + i].in = _tcp_in[i];
        _links[LINK_TCP0 + i].in_size = HUB_TCP_IN;
    }

    // The station's name on the network: its Node ID's last three bytes.
    if (_station) {
        snprintf(_hostname, sizeof(_hostname), "lcc-cs-%06lx", (unsigned long)(_station->id & 0xFFFFFFUL));
    }
#endif
}

void CallbacksHub_set_usb(bool hub) {

    if (hub != _usb_hub) {
        Console.println(hub ? F("USB port: now the LCC hub (GridConnect for JMRI); the console is on the display")
                            : F("USB port: now the serial console"));
    }

    _usb_hub = hub;
    _links[LINK_USB].active = hub;
    _link_reset(&_links[LINK_USB]);

    if (!CallbacksHub_active()) {
        _tx_head = _tx_tail = 0;
    }

    // Arduino-Pico's USB serial writes only while the PC holds DTR, unless told otherwise. JMRI's
    // GridConnect connection does not raise DTR: bench, 2026-09-26, every frame to JMRI was
    // dropped. The hub checks for room before every write, so it still never waits.
    Serial.ignoreFlowControl(hub);

    ConsoleOut_set_usb(!hub);
}

bool CallbacksHub_usb(void) {

    return _usb_hub;
}

bool CallbacksHub_active(void) {

    for (int i = 0; i < LINK_COUNT; i++) {
        if (_links[i].active) {
            return true;
        }
    }
    return false;
}

// ---- Writing to a link ---------------------------------------------------------------------

static int _link_room(uint8_t l) {

    if (l == LINK_USB) {
        return Serial.availableForWrite();   // 0 also while the other core holds the USB lock
    }
#if defined(PICO_CYW43_SUPPORTED)
    return (int)_clients[l - LINK_TCP0].availableForWrite();
#else
    return 0;
#endif
}

static size_t _link_write(uint8_t l, const uint8_t *data, size_t n) {

    if (l == LINK_USB) {
        return Serial.write(data, n);
    }
#if defined(PICO_CYW43_SUPPORTED)
    return _clients[l - LINK_TCP0].write(data, n);   // setSync(false), n <= room: queued, not waited for
#else
    return 0;
#endif
}

// Hands the link as much of its ring as it has room for. Never waits.
static void _drain(uint8_t l) {

    hub_link_t *link = &_links[l];

    while (link->active && link->head != link->tail) {

        int room = _link_room(l);

        if (room <= 0) {
            return;
        }

        uint32_t at = link->head & (link->ring_size - 1);
        uint32_t n = link->tail - link->head;

        if (n > link->ring_size - at) {
            n = link->ring_size - at;            // up to the end of the ring; the rest next time round
        }
        if (n > (uint32_t)room) {
            n = (uint32_t)room;
        }

        size_t written = _link_write(l, &link->ring[at], n);

        if (written == 0) {
            return;
        }

        link->head += (uint32_t)written;
    }
}

// Queues a frame's text for every active link but `except`.
static void _to_links(can_msg_t *can_msg, uint8_t except) {

    gridconnect_buffer_t text;
    bool made = false;
    uint32_t len = 0;

    for (uint8_t l = 0; l < LINK_COUNT; l++) {

        hub_link_t *link = &_links[l];

        if (!link->active || l == except) {
            continue;
        }

        if (!made) {
            OpenLcbGridConnect_from_can_msg(&text, can_msg);
            len = (uint32_t)strnlen((const char *)text, sizeof(text));
            made = true;
        }

        // Whole frames only: dropped (counted) when the ring has no room, i.e. the client has not
        // read for a long while.
        if (link->ring_size - (link->tail - link->head) < len + 1) {
            link->dropped++;
            continue;
        }

        for (uint32_t i = 0; i < len; i++) {
            link->ring[(link->tail++) & (link->ring_size - 1)] = text[i];
        }
        link->ring[(link->tail++) & (link->ring_size - 1)] = '\n';

        link->to++;
        _drain(l);
    }
}

void CallbacksHub_on_can_rx(can_msg_t *can_msg) {

    // A frame from the bus goes to every link. One from a link (going through the receive path
    // right now) has already been sent to the other links, and not back to its own.
    if (_injecting_from == LINK_NONE) {
        _to_links(can_msg, LINK_NONE);
    }
}

void CallbacksHub_on_can_tx(can_msg_t *can_msg) {

    _to_links(can_msg, LINK_NONE);
}

// ---- Reading from a link -------------------------------------------------------------------

static bool _queue_full(void) {

    return (uint8_t)((_tx_tail + 1) & (HUB_TX_QUEUE - 1)) == _tx_head;
}

static bool _is_hex(char c) {

    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
}

// One character of GridConnect: true when it completes a frame in link->text (":X<8 hex>N<data>;").
// Anything malformed, or data longer than 8 bytes, drops the frame and waits for the next 'X'.
static bool _parse(hub_link_t *link, char c) {

    switch (link->parse) {

        case PARSE_START:
            if (c == 'X' || c == 'x') {
                link->text[0] = ':';
                link->text[1] = 'X';
                link->len = 2;
                link->parse = PARSE_ID;
            }
            return false;

        case PARSE_ID:
            if (link->len == 10 && (c == 'N' || c == 'n')) {
                link->text[link->len++] = 'N';
                link->parse = PARSE_DATA;
            } else if (link->len < 10 && _is_hex(c)) {
                link->text[link->len++] = c;
            } else {
                link->parse = PARSE_START;
            }
            return false;

        case PARSE_DATA:
            if (c == ';') {
                link->parse = PARSE_START;
                if ((link->len - 11) % 2 != 0) {
                    return false;                      // an odd number of hex digits
                }
                link->text[link->len++] = ';';
                link->text[link->len] = '\0';
                return true;
            }
            if (_is_hex(c) && link->len < 11 + 16) {
                link->text[link->len++] = c;
            } else {
                link->parse = PARSE_START;
            }
            return false;
    }

    return false;
}

// A frame from link l: onto the CAN bus, into the station's own nodes, and to the other links.
static void _from_link(uint8_t l) {

    hub_link_t *link = &_links[l];

    can_msg_t frame;
    memset(&frame, 0, sizeof(frame));
    OpenLcbGridConnect_to_can_msg((gridconnect_buffer_t *)link->text, &frame);
    frame.state.allocated = true;

    link->from++;

    // Onto the CAN bus (in order, after anything already waiting) ...
    _tx_queue[_tx_tail] = frame;
    _tx_tail = (uint8_t)((_tx_tail + 1) & (HUB_TX_QUEUE - 1));

    // ... to the other links ...
    _to_links(&frame, l);

    // ... and to the station's own nodes, as if it had come from the bus.
    _injecting_from = l;
    CanRxStatemachine_incoming_can_driver_callback(&frame);
    _injecting_from = LINK_NONE;
}

// A WiFi link is read from its input queue (HUB_TCP_IN), which _fill_in() fills from the client.
static int _link_available(uint8_t l) {

    if (l == LINK_USB) {
        return Serial.available();
    }
    return (int)(_links[l].in_tail - _links[l].in_head);
}

static int _link_read(uint8_t l) {

    if (l == LINK_USB) {
        return Serial.read();
    }

    hub_link_t *link = &_links[l];

    if (link->in == NULL || link->in_head == link->in_tail) {
        return -1;
    }
    return link->in[link->in_head++ & (link->in_size - 1)];
}

#if defined(PICO_CYW43_SUPPORTED)

// Takes everything WiFi client l has sent, up to its input queue's room, out of lwIP (HUB_TCP_IN,
// above): in bulk, so lwIP's receive buffers are free again at once. Returns the bytes taken.
static int _fill_in(uint8_t l) {

    hub_link_t *link = &_links[l];
    WiFiClient *client = &_clients[l - LINK_TCP0];
    int taken = 0;

    while (link->active) {

        uint32_t room = link->in_size - (link->in_tail - link->in_head);
        uint32_t at = link->in_tail & (link->in_size - 1);
        uint32_t n = link->in_size - at;           // up to the end of the queue's memory
        int available = client->available();

        if (room == 0 || available <= 0) {
            break;
        }
        if (n > room) {
            n = room;
        }
        if (n > (uint32_t)available) {
            n = (uint32_t)available;
        }

        int got = client->read(link->in + at, n);

        if (got <= 0) {
            break;
        }
        link->in_tail += (uint32_t)got;
        taken += got;
    }

    uint32_t now = millis();

    link->in_total += (uint32_t)taken;
    if (now - link->in_sec_ms >= 1000) {
        link->in_sec_ms = now;
        link->in_sec_bytes = 0;
    }
    link->in_sec_bytes += (uint32_t)taken;
    if (link->in_sec_bytes > link->in_peak_sec) {
        link->in_peak_sec = link->in_sec_bytes;
    }
    if (link->in_sec_bytes >= HUB_BURST_BYTES) {
        link->in_burst_seen = true;
        link->in_burst_ms = now;
    }

    uint32_t used = link->in_tail - link->in_head;
    if (used > _tcp_in_most) {
        _tcp_in_most = used;
    }

    return taken;
}

#endif

// A few frames' worth of text from link l (a frame is about 30 characters). Not while the CAN
// queue is full: the link's own flow control then holds its sender back (for a WiFi client, once
// its input queue is full too, TCP's window).
static int _read_link(uint8_t l) {

    hub_link_t *link = &_links[l];
    int n = 0;

    for (; n < HUB_PARSE_PER_PASS && link->active && !_queue_full() && _link_available(l) > 0; n++) {

        int c = _link_read(l);

        if (c < 0) {
            break;
        }

        if (_parse(link, (char)c)) {
            _from_link(l);
        }
    }

    return n;
}

// ---- WiFi (a Pico 2 W build) ---------------------------------------------------------------

#if defined(PICO_CYW43_SUPPORTED)

// ---- Acknowledging at once (2026-10-03) -------------------------------------------------------
// A firmware upload from JMRI over WiFi took nearly an hour; over USB or a CAN adapter, under 4
// minutes (the user's bench). JMRI's socket keeps Nagle's algorithm on (Java's default), so after
// sending a small segment -- one GridConnect frame -- it holds the next ones until that segment is
// acknowledged; and lwIP delays the ACK for a lone small segment until its next fast timer, up to
// 250 ms, hoping to piggyback it on a reply. A 64-byte write is about 9 frames plus the
// acknowledgements, so every write waited on that delay once or twice: ~340 ms a write. So
// whenever the hub has read from a WiFi client, any ACK lwIP is holding back on a hub connection
// is sent now.
//
// This reaches under the core's WiFiClient (which does not expose its tcp_pcb): it walks lwIP's
// list of active TCP connections for the hub's (local port HUB_TCP_PORT), under lwIP's lock --
// core 6.2.0 asserts that lwIP is only ever called with it held. tcp_output() is one of the
// lwIP calls the core wraps with that lock too (lib/core_wrap.txt); the lock is recursive.
// Check this after a core update, like the WiFi join above. (Holding the ACK back while the hub
// is behind was tried on 2026-10-14, to make JMRI gather frames into fewer segments: it changed
// nothing, JMRI's segments already carry ~20 frames; see the input queue above.)
static void _ack_hub_connections_now(void) {

    LWIPMutex lock;

    for (struct tcp_pcb *pcb = tcp_active_pcbs; pcb != NULL; pcb = pcb->next) {

        if (pcb->local_port == HUB_TCP_PORT && (pcb->flags & TF_ACK_DELAY)) {

            tcp_ack_now(pcb);
            tcp_output(pcb);

        }
    }
}

// ---- Keeping JMRI's connection (2026-10-14) ---------------------------------------------------
// lwIP has 5 TCP connections for the whole station (the core's lwipopts.h, MEMP_NUM_TCP_PCB): the
// hub's, the web page's, the roster read's, and ones still closing. When a new connection needs
// one and all 5 are in use with none closing, tcp_alloc() aborts the established connection that
// has the lowest priority and has been quiet longest. The core's ClientContext gives every
// connection it wraps the lowest priority (TCP_PRIO_MIN), while a new one asks for more (an
// incoming SYN its listener's TCP_PRIO_NORMAL, tcp_in.c; an outgoing connect the same). So on a
// quiet layout a second browser opening the web page, or the roster read during a page load, could
// cut JMRI off. The hub's connections are therefore given the highest priority, which nothing new
// can abort; web and roster connections keep the core's lowest, so a newcomer takes the place of
// one of those (a browser asks again). Set every HUB_PROTECT_EVERY_MS while WiFi is up: the core
// sets its own priority when it wraps a connection, possibly after our pass. This reaches under
// WiFiClient as the ACK above does; check it after a core update.
#define HUB_PROTECT_EVERY_MS  250
static volatile bool _protect = true;      // the console's `net protect off`: the bench's before-and-after
static uint32_t _protect_ms = 0;

static void _protect_hub_connections(uint32_t now) {

    if (now - _protect_ms < HUB_PROTECT_EVERY_MS) {
        return;
    }
    _protect_ms = now;

    uint8_t prio = _protect ? TCP_PRIO_MAX : TCP_PRIO_MIN;
    LWIPMutex lock;

    for (struct tcp_pcb *pcb = tcp_active_pcbs; pcb != NULL; pcb = pcb->next) {

        if (pcb->local_port == HUB_TCP_PORT && pcb->prio != prio) {
            tcp_setprio(pcb, prio);
        }
    }
}

void CallbacksHub_set_protect(bool on) {

    _protect = on;
    _protect_ms = 0;                         // at the next pass
}

uint32_t CallbacksHub_wifi_in_most(void) {

    return _tcp_in_most;
}

void CallbacksHub_wifi_in_most_reset(void) {

    _tcp_in_most = 0;
}

bool CallbacksHub_wifi_settling(void) {

    uint32_t now = millis();

    for (int i = 0; i < HUB_TCP_CLIENTS; i++) {

        const hub_link_t *link = &_links[LINK_TCP0 + i];
        uint32_t age = now - link->in_since_ms;

        if (!link->active || age >= HUB_SETTLE_MAX_MS) {
            continue;
        }
        if (!link->in_burst_seen) {
            return true;                     // its burst has not come yet
        }
        if (now - link->in_burst_ms < HUB_SETTLE_QUIET_MS || now - _behind_ms < HUB_SETTLE_QUIET_MS) {
            return true;                     // it is still coming, or the hub is still behind on it
        }
    }

    return false;
}

void CallbacksHub_print_wifi_inputs(void) {

    char text[96];
    uint32_t now = millis();

    snprintf(text, sizeof(text), "  hub's input queue (per WiFi client): most %lu of %u bytes",
             (unsigned long)_tcp_in_most, (unsigned)HUB_TCP_IN);
    Console.println(text);

    for (int i = 0; i < HUB_TCP_CLIENTS; i++) {

        const hub_link_t *link = &_links[LINK_TCP0 + i];

        if (!link->active) {
            continue;
        }

        snprintf(text, sizeof(text), "    client %d: busiest second %lu bytes, %lu since it connected %lu s ago",
                 i + 1, (unsigned long)link->in_peak_sec,
                 (unsigned long)link->in_total, (unsigned long)((now - link->in_since_ms) / 1000));
        Console.println(text);
    }
}

bool CallbacksHub_protect(void) {

    return _protect;
}

static void _close_clients(void) {

    // Whatever state they are in: one the peer has closed still holds the port until it is stopped.
    for (int i = 0; i < HUB_TCP_CLIENTS; i++) {
        _clients[i].stop();
        _links[LINK_TCP0 + i].active = false;
    }
}

static uint32_t _mdns_generation = 0;   // counts MDNS.begin()s
static bool _mdns_running = false;
static bool _listen_failing = false;    // the last try at listening failed
static uint32_t _listen_failed_ms = 0;  //   when

static void _wifi_down(void) {

    _close_clients();
    NetListen_stop(_server);
    _listen_failing = false;
    MDNS.end();
    _mdns_running = false;
    _net.leave();
}

// The hub's port. If it cannot be had, _accept_clients() tries again. Every client was closed when
// WiFi last went down, as NetListen_start() needs.
static void _listen(void) {

    if (NetListen_start(_server)) {

        _server.setNoDelay(true);

        if (_listen_failing) {
            Console.println(F("WiFi hub: listening on its port now"));
        }
        _listen_failing = false;

    } else {

        if (!_listen_failing) {
            Console.println(F("WiFi hub: could not listen on its port: trying again every second"));
        }
        _listen_failing = true;
        _listen_failed_ms = millis();
    }
}

// The hub's port and mDNS, once a network is up (joined, or the access point open).
static void _services_start(void) {

    _listen();

    if (MDNS.begin(_hostname)) {
        MDNS.addService("openlcb-can", "tcp", HUB_TCP_PORT);
        _mdns_generation++;
        _mdns_running = true;
    }
}

// Opens the access point (see above). False if the chip would not.
static bool _ap_start(void) {

    IPAddress ip(_ap_address[0], _ap_address[1], _ap_address[2], _ap_address[3]);
    IPAddress mask(255, 255, 255, 0);

    _ap.setAP();
    _ap.setSSID(_hostname);
    _ap.setPassword(CS_WIFI_AP_PASSWORD);
    _ap.config(ip);                                  // a fixed address: no DHCP client on this side

    if (!_ap.begin()) {
        _ap.end();
        return false;
    }

    _ap.setDefault(true);

    // mDNS multicast, as the station interface lets in (a station that never joined has not).
    uint8_t mdns_mac[] = { 0x01, 0x00, 0x5E, 0x00, 0x00, 0xFB };
    cyw43_wifi_update_multicast_filter(&cyw43_state, mdns_mac, true);

    dhcp_server_init(&_dhcp, ip, mask, _ap.getNetIf());
    _services_start();

    Console.print(F("WiFi: access point \""));
    Console.print(_hostname);
    Console.print(F("\" open (password " CS_WIFI_AP_PASSWORD "): the station is at "));
    Console.print(ip);
    Console.print(F(", the LCC hub on port "));
    Console.println(HUB_TCP_PORT);

    return true;
}

static void _ap_stop(void) {

    _close_clients();
    NetListen_stop(_server);
    _listen_failing = false;
    MDNS.end();
    _mdns_running = false;
    dhcp_server_deinit(&_dhcp);
    _ap.end();                                       // leaves the access point and turns it off (CYW43shim.cpp)
}

// Takes down whatever WiFi is doing now.
static void _wifi_stop(void) {

    if (_wifi == NET_AP) {
        _ap_stop();
    } else {
        _wifi_down();
    }
}

static void _accept_clients(void) {

    if (_listen_failing && millis() - _listen_failed_ms >= HUB_LISTEN_RETRY_MS) {
        _listen();
    }

    WiFiClient client = _server.accept();

    if (client) {

        for (int i = 0; i < HUB_TCP_CLIENTS; i++) {

            if (!_links[LINK_TCP0 + i].active) {

                _clients[i] = client;
                _clients[i].setNoDelay(true);
                _clients[i].setSync(false);
                _link_reset(&_links[LINK_TCP0 + i]);
                _links[LINK_TCP0 + i].active = true;

                Console.print(F("WiFi hub: client "));
                Console.print(i + 1);
                Console.print(F(" connected from "));
                Console.println(client.remoteIP());
                CallbacksPower_hub_client_connected();   // the layout's power said to it (2026-11-26)
                return;
            }
        }

        Console.println(F("WiFi hub: a client was refused -- all connections in use"));
        client.stop();
    }

    for (int i = 0; i < HUB_TCP_CLIENTS; i++) {

        if (_links[LINK_TCP0 + i].active && !_clients[i].connected()) {

            _clients[i].stop();
            _links[LINK_TCP0 + i].active = false;
            Console.print(F("WiFi hub: client "));
            Console.print(i + 1);
            Console.println(F(" disconnected"));
        }
    }
}

static void _wifi_run(void) {

    want_enum want = _want();
    bool station = (want == WANT_STATION);
    uint32_t now = millis();

    // CDI writes to the WiFi settings: applied once they have stopped for WIFI_APPLY_AFTER_MS.
    if (_wifi_change_pending && millis() - _wifi_change_ms >= WIFI_APPLY_AFTER_MS) {
        _wifi_change_pending = false;
        _wifi_changed = true;
    }

    if (_wifi_changed) {

        _wifi_changed = false;

        if (_wifi != NET_OFF) {
            _wifi_stop();
            Console.println(F("WiFi: settings changed -- starting again"));
        }

        _wifi = NET_OFF;                             // which starts what is wanted now, below
    }

    switch (_wifi) {

        case NET_OFF:
            if (station) {
                _wifi = NET_START;
            } else if (want == WANT_AP) {
                if (_ap_start()) {
                    _wifi = NET_AP;
                } else {
                    Console.println(F("WiFi: the access point did not open -- trying again in 10 s"));
                    _wifi = NET_WAIT_RETRY;
                    _wifi_since_ms = now;
                }
            }
            break;

        case NET_START: {

            const char *password = ConfigMemHelper_wifi_password();

            _net.setSSID(ConfigMemHelper_wifi_ssid());
            _net.setPassword(password[0] ? password : nullptr);

            if (!_net_started) {
                _net.setHostname(_hostname);
                _net.setDefault(true);
                _net_started = _net.begin();   // the network interface and DHCP, then the join
            } else {
                _net.setDefault(true);         // the access point may have been the default since
                _net.join();
            }

            Console.print(F("WiFi: joining \""));
            Console.print(ConfigMemHelper_wifi_ssid());
            Console.print(F("\" ("));
            Console.print(password[0] ? _net.security() : F("open"));
            Console.println(F(")"));

            _wifi = NET_CONNECTING;
            _wifi_since_ms = now;
            break;
        }

        case NET_CONNECTING:

            if (!station) {
                _wifi_down();
                _wifi = NET_OFF;
            } else if (_net_up()) {

                _services_start();

                Console.print(F("WiFi: connected, the LCC hub is at "));
                Console.print(_net.localIP());
                Console.print(F(":"));
                Console.print(HUB_TCP_PORT);
                Console.print(F(" ("));
                Console.print(_hostname);
                Console.println(F(".local)"));

                _wifi = NET_UP;

            } else if (now - _wifi_since_ms > WIFI_CONNECT_TIMEOUT_MS
                       || (now - _wifi_since_ms > WIFI_FAIL_GRACE_MS && _net.link() < 0)) {

                int link = _net.link();
                Console.print(F("WiFi: could not join ("));
                Console.print(_net.security());
                Console.print(F("): "));
                Console.print(_join_failure(link));
                _net.next_security();
                Console.print(F(" -- trying again in 10 s, with "));
                Console.println(_net.security());
                _net.leave();
                _wifi = NET_WAIT_RETRY;
                _wifi_since_ms = now;
            }
            break;

        case NET_UP:

            if (!station) {
                _wifi_down();
                _wifi = NET_OFF;
                Console.println(F("WiFi: left the network"));
            } else if (!_net_up()) {
                _wifi_down();
                _wifi = NET_WAIT_RETRY;
                _wifi_since_ms = now;
                Console.println(F("WiFi: connection lost -- trying again in 10 s"));
            } else {
                _accept_clients();
                _protect_hub_connections(now);
                MDNS.update();
            }
            break;

        case NET_AP:

            if (want != WANT_AP) {
                _ap_stop();
                _wifi = NET_OFF;
                Console.println(F("WiFi: access point closed"));
            } else {
                _accept_clients();
                _protect_hub_connections(now);
                MDNS.update();
            }
            break;

        case NET_WAIT_RETRY:
            // After a failed join, or an access point that did not open: NET_OFF starts what is
            // wanted by then. (A change of settings does not wait: it comes through _wifi_changed.)
            if (want == WANT_OFF || now - _wifi_since_ms > WIFI_RETRY_MS) {
                _wifi = NET_OFF;
            }
            break;
    }
}

#else  /* a plain Pico 2 build: no WiFi, nothing to keep */

void CallbacksHub_set_protect(bool on) {

    (void) on;
}

bool CallbacksHub_protect(void) {

    return false;
}

uint32_t CallbacksHub_wifi_in_most(void) {

    return 0;
}

void CallbacksHub_wifi_in_most_reset(void) {
}

void CallbacksHub_print_wifi_inputs(void) {
}

bool CallbacksHub_wifi_settling(void) {

    return false;
}

#endif /* PICO_CYW43_SUPPORTED */

void CallbacksHub_wifi_settings_changed(bool at_once) {

#if defined(PICO_CYW43_SUPPORTED)
    if (at_once) {
        _wifi_changed = true;
        _wifi_change_pending = false;
    } else {
        _wifi_change_pending = true;              // CallbacksHub_run() applies it when the writes stop
        _wifi_change_ms = millis();
    }
#else
    (void) at_once;
#endif
}

bool CallbacksHub_wifi_supported(void) {

#if defined(PICO_CYW43_SUPPORTED)
    return true;
#else
    return false;
#endif
}

uint32_t CallbacksHub_mdns_generation(void) {

#if defined(PICO_CYW43_SUPPORTED)
    return _mdns_running ? _mdns_generation : 0;
#else
    return 0;
#endif
}

const char *CallbacksHub_hostname(void) {

#if defined(PICO_CYW43_SUPPORTED)
    return _hostname;
#else
    return "";
#endif
}

bool CallbacksHub_wifi_address(uint8_t ip[4]) {

#if defined(PICO_CYW43_SUPPORTED)
    if (_wifi == NET_UP) {

        IPAddress a = _net.localIP();

        for (int b = 0; b < 4; b++) {
            ip[b] = a[b];
        }
        return true;
    }

    if (_wifi == NET_AP) {
        memcpy(ip, _ap_address, 4);
        return true;
    }
#else
    (void) ip;
#endif

    return false;
}

bool CallbacksHub_wifi_client_address(uint8_t ip[4]) {

#if defined(PICO_CYW43_SUPPORTED)
    for (int i = 0; i < HUB_TCP_CLIENTS; i++) {

        if (_links[LINK_TCP0 + i].active) {

            IPAddress a = _clients[i].remoteIP();

            if (a.isSet()) {

                for (int b = 0; b < 4; b++) {
                    ip[b] = a[b];
                }
                return true;

            }

        }

    }
#else
    (void) ip;
#endif

    return false;
}

void CallbacksHub_wifi_status(char *out, size_t size) {

#if defined(PICO_CYW43_SUPPORTED)

    int clients = 0;
    for (int i = 0; i < HUB_TCP_CLIENTS; i++) {
        clients += _links[LINK_TCP0 + i].active ? 1 : 0;
    }

    switch (_wifi) {
        case NET_OFF:
            snprintf(out, size, ConfigMemHelper_wifi_on() ? "starting" : "off");
            break;
        case NET_START:
        case NET_CONNECTING:
            snprintf(out, size, "joining %s...", ConfigMemHelper_wifi_ssid());
            break;
        case NET_UP: {
            IPAddress ip = _net.localIP();
            snprintf(out, size, "%u.%u.%u.%u:%u, %d client%s", ip[0], ip[1], ip[2], ip[3], HUB_TCP_PORT, clients, clients == 1 ? "" : "s");
            break;
        }
        case NET_WAIT_RETRY:
            snprintf(out, size, "not connected, retrying");
            break;
        case NET_AP:
            // How to join it, for whoever reads the Status page (17c).
            snprintf(out, size, "access point %s, password %s, %u.%u.%u.%u, %d client%s", _hostname, CS_WIFI_AP_PASSWORD,
                     _ap_address[0], _ap_address[1], _ap_address[2], _ap_address[3], clients, clients == 1 ? "" : "s");
            break;
    }

#else
    snprintf(out, size, "not in this build (Pico 2)");
#endif
}

// ---- The loop ------------------------------------------------------------------------------

static volatile int8_t _usb_request = -1;   // from the console (Core 1): -1 none, 0 console, 1 hub

void CallbacksHub_request_usb(bool hub) {

    _usb_request = hub ? 1 : 0;
}

void CallbacksHub_run(void) {

    if (_usb_request >= 0) {

        bool hub = (_usb_request == 1);
        _usb_request = -1;

        if (hub) {
            Console.println(F("USB: switching to the LCC hub -- connect JMRI (\"CAN via GridConnect\") to this port; the console is on the display, if there is one"));
        }

        ConfigMemHelper_set_usb_hub(hub);   // stored, and applied at once

    }

#if defined(PICO_CYW43_SUPPORTED)
    _wifi_run();
#endif

    if (!CallbacksHub_active()) {
        return;
    }

    // Text waiting for the links.
    for (uint8_t l = 0; l < LINK_COUNT; l++) {
        _drain(l);
    }

    // Frames waiting for the CAN controller: as many as it takes.
    while (_tx_head != _tx_tail && RPiPicoCanDriver_transmit_raw_can_frame(&_tx_queue[_tx_head])) {
        _tx_head = (uint8_t)((_tx_head + 1) & (HUB_TX_QUEUE - 1));
    }

    // The links' text. A WiFi client's goes into its input queue first (_fill_in()).
    bool tcp_read = false;

    for (uint8_t l = 0; l < LINK_COUNT; l++) {

#if defined(PICO_CYW43_SUPPORTED)
        if (l >= LINK_TCP0 && _links[l].active) {

            if (_fill_in(l) > 0) {
                tcp_read = true;             // taken from the client: acknowledge it now (below)
            }
            if (_links[l].in_tail - _links[l].in_head > _links[l].in_size / 2) {
                _behind_ms = millis();       // the hub is behind on it (CallbacksHub_wifi_settling())
            }
        }
#endif
        if (_links[l].active) {
            _read_link(l);
        }
    }

#if defined(PICO_CYW43_SUPPORTED)
    // Data came from a WiFi client: acknowledge it now, not up to 250 ms later (see above).
    if (tcp_read) {
        _ack_hub_connections_now();
    }
#else
    (void) tcp_read;
#endif
}

void CallbacksHub_counts(uint32_t *to_links, uint32_t *from_links, uint32_t *dropped) {

    *to_links = *from_links = *dropped = 0;

    for (int i = 0; i < LINK_COUNT; i++) {
        *to_links += _links[i].to;
        *from_links += _links[i].from;
        *dropped += _links[i].dropped;
    }
}
