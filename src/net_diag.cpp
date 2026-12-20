/*
 * net_diag.cpp -- see net_diag.h.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "net_diag.h"

#if defined(PICO_CYW43_SUPPORTED)   // Phase 17 is for the Pico 2 W build only

#include "Arduino.h"
#include <WiFi.h>
#include <lwip_wrap.h>                       // LWIPMutex: lwIP's lock
#include "lwip/memp.h"
#include "lwip/priv/memp_priv.h"             // struct memp_desc, struct memp: a pool's free list
#include "lwip/mem.h"
#include "lwip/ip_addr.h"
#include "lwip/tcp.h"
#include "lwip/priv/tcp_priv.h"              // tcp_active_pcbs, tcp_tw_pcbs, tcp_ticks

#include "console_out.h"
#include "application_callbacks/callbacks_hub.h"   // HUB_TCP_PORT, whether WiFi is up, the protection
#include "application_callbacks/callbacks_web.h"   // WEB_PORT

#define HEAP_EVERY_MS   100                  // the heaps are sampled this often (the pools every pass)
#define CONN_MAX        8                    // connections listed (lwIP has 5; ones closing included)

typedef struct {

    uint16_t now;
    uint16_t most;

} use_t;

static use_t    _tcp, _seg, _pool, _udp;     // pool elements in use
static uint32_t _held_now, _held_most;       // TCP data sent and not yet acknowledged, or not yet sent: lwIP's heap
static uint32_t _largest_now, _largest_least;   // lwIP heap: its largest free block
static int32_t  _c_free_now, _c_free_least;  // the C heap: free bytes
static uint32_t _heap_ms = 0;
static bool     _have = false;               // sampled since boot or `net reset`
static volatile bool _print_requested = false;
static volatile bool _reset_requested = false;

// Elements of a pool in use: its size less its free list. Under lwIP's lock.
static uint16_t _pool_used(memp_t type) {

    const struct memp_desc *d = memp_pools[type];
    uint16_t free_n = 0;

    for (struct memp *m = *d->tab; m != NULL && free_n < d->num; m = m->next) {
        free_n++;
    }

    return (uint16_t)(d->num - free_n);
}

// TCP data the connections hold: written and not yet acknowledged, or not yet sent. It is what
// lwIP's heap mostly holds. Under lwIP's lock.
static uint32_t _send_held(void) {

    uint32_t held = 0;

    for (struct tcp_pcb *pcb = tcp_active_pcbs; pcb != NULL; pcb = pcb->next) {
        held += (uint32_t)(TCP_SND_BUF - pcb->snd_buf);
    }

    return held;
}

// The largest block lwIP's heap can give now: asked for, and freed at once. Under lwIP's lock, so
// nothing else allocates meanwhile.
static uint32_t _largest_free(void) {

    uint32_t lo = 0;
    uint32_t hi = MEM_SIZE;

    while (lo < hi) {

        uint32_t mid = (lo + hi + 1) / 2;
        void *p = mem_malloc((mem_size_t)mid);

        if (p != NULL) {
            mem_free(p);
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }

    return lo;
}

static void _most(use_t *u, uint16_t now) {

    u->now = now;
    if (!_have || now > u->most) {
        u->most = now;
    }
}

static void _sample(uint32_t now) {

    bool heaps = !_have || now - _heap_ms >= HEAP_EVERY_MS;

    {
        LWIPMutex lock;

        _most(&_tcp, _pool_used(MEMP_TCP_PCB));
        _most(&_seg, _pool_used(MEMP_TCP_SEG));
        _most(&_pool, _pool_used(MEMP_PBUF_POOL));
        _most(&_udp, _pool_used(MEMP_UDP_PCB));

        _held_now = _send_held();
        if (heaps) {
            _largest_now = _largest_free();
        }
    }

    if (!_have || _held_now > _held_most) {
        _held_most = _held_now;
    }

    if (heaps) {

        _heap_ms = now;
        _c_free_now = rp2040.getFreeHeap();

        if (!_have || _largest_now < _largest_least) {
            _largest_least = _largest_now;
        }
        if (!_have || _c_free_now < _c_free_least) {
            _c_free_least = _c_free_now;
        }
    }

    _have = true;
}

// ---- Printing ------------------------------------------------------------------------------

typedef struct {

    uint16_t local_port;
    char remote[24];
    uint8_t state;
    uint8_t prio;
    uint32_t quiet_s;

} conn_t;

static const char *_state_name(uint8_t state) {

    static const char *const names[] = { "CLOSED", "LISTEN", "SYN_SENT", "SYN_RCVD", "ESTABLISHED", "FIN_WAIT_1",
                                         "FIN_WAIT_2", "CLOSE_WAIT", "CLOSING", "LAST_ACK", "TIME_WAIT" };

    return state < sizeof(names) / sizeof(names[0]) ? names[state] : "?";
}

static uint8_t _collect(struct tcp_pcb *list, conn_t *out, uint8_t n) {

    for (struct tcp_pcb *pcb = list; pcb != NULL && n < CONN_MAX; pcb = pcb->next) {

        conn_t *c = &out[n++];
        c->local_port = pcb->local_port;
        snprintf(c->remote, sizeof(c->remote), "%s:%u", ipaddr_ntoa(&pcb->remote_ip), pcb->remote_port);
        c->state = (uint8_t)pcb->state;
        c->prio = pcb->prio;
        c->quiet_s = (uint32_t)(tcp_ticks - pcb->tmr) * TCP_SLOW_INTERVAL / 1000;
    }

    return n;
}

static void _print_use(const __FlashStringHelper *what, const use_t *u, uint16_t of) {

    char text[48];

    snprintf(text, sizeof(text), " %3u   %3u   of %u", u->now, u->most, of);
    Console.print(what);
    Console.println(text);
}

static void _print(void) {

    conn_t conns[CONN_MAX];
    uint8_t n = 0;

    if (CallbacksHub_mdns_generation() != 0) {
        LWIPMutex lock;
        n = _collect(tcp_active_pcbs, conns, n);
        n = _collect(tcp_tw_pcbs, conns, n);
    }

    if (!_have) {
        Console.println(F("Net: nothing measured yet (WiFi has not been up)"));
        return;
    }

    char text[96];

    Console.println(F("Net: lwIP's memory (the core's fixed sizes), now and most since boot or `net reset`:"));
    Console.println(F("                       now  most"));
    _print_use(F("  TCP connections    "), &_tcp, MEMP_NUM_TCP_PCB);
    _print_use(F("  TCP send segments  "), &_seg, MEMP_NUM_TCP_SEG);
    _print_use(F("  receive buffers    "), &_pool, PBUF_POOL_SIZE);
    _print_use(F("  UDP sockets        "), &_udp, MEMP_NUM_UDP_PCB);
    snprintf(text, sizeof(text), "  TCP data held      %5lu %5lu bytes (lwIP's heap is %u)",
             (unsigned long)_held_now, (unsigned long)_held_most, (unsigned)MEM_SIZE);
    Console.println(text);
    snprintf(text, sizeof(text), "  lwIP heap's largest free block %lu now, %lu least",
             (unsigned long)_largest_now, (unsigned long)_largest_least);
    Console.println(text);
    snprintf(text, sizeof(text), "  C heap free %ld now, %ld least", (long)_c_free_now, (long)_c_free_least);
    Console.println(text);
    CallbacksHub_print_wifi_inputs();
    Console.println(CallbacksHub_protect()
                    ? F("  JMRI's hub connections: protected (a newcomer when all 5 are in use cannot push them out)")
                    : F("  JMRI's hub connections: NOT protected (`net protect off`): a newcomer may push one out"));

    if (CallbacksHub_mdns_generation() == 0) {
        Console.println(F("  (WiFi is not up now)"));
        return;
    }

    if (n == 0) {
        Console.println(F("  no TCP connections"));
    }

    for (uint8_t i = 0; i < n; i++) {

        const conn_t *c = &conns[i];
        const char *role = (c->local_port == HUB_TCP_PORT) ? "hub" : (c->local_port == WEB_PORT) ? "web" : "out";

        snprintf(text, sizeof(text), "  %-3s %-21s %-11s quiet %lu s, priority %u%s", role, c->remote,
                 _state_name(c->state), (unsigned long)c->quiet_s, c->prio, c->prio == TCP_PRIO_MAX ? " (protected)" : "");
        Console.println(text);
    }
}

// ---- Interface -----------------------------------------------------------------------------

void NetDiag_run(void) {

    if (_reset_requested) {
        _reset_requested = false;
        _have = false;
        CallbacksHub_wifi_in_most_reset();
        Console.println(F("Net: peaks cleared"));
    }

    // lwIP's lists and pools are only looked at while WiFi is up.
    if (CallbacksHub_mdns_generation() != 0) {
        _sample(millis());
    }

    if (_print_requested) {
        _print_requested = false;
        _print();
    }
}

void NetDiag_request_print(void) {

    _print_requested = true;
}

void NetDiag_request_reset(void) {

    _reset_requested = true;
}

#else  /* a plain Pico 2 build: no WiFi */

void NetDiag_run(void) {
}

void NetDiag_request_print(void) {
}

void NetDiag_request_reset(void) {
}

#endif /* PICO_CYW43_SUPPORTED */
