/*
 * net_listen.cpp -- see net_listen.h.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "net_listen.h"

#if defined(PICO_CYW43_SUPPORTED)   // Phase 17 is for the Pico 2 W build only

#include "Arduino.h"
#include <lwip_wrap.h>                       // LWIPMutex: lwIP's lock
#include "lwip/tcp.h"
#include "lwip/priv/tcp_priv.h"              // tcp_active_pcbs, tcp_tw_pcbs

void NetListen_stop(WiFiServer &server) {

    server.stop();

    while (server.hasClient()) {
        WiFiClient client = server.accept();
        client.stop(1);
    }
}

// A connection in TIME_WAIT goes without a word to its peer; one still closing gets a reset.
static void _clear_port(uint16_t port) {

    LWIPMutex lock;
    struct tcp_pcb *const lists[] = { tcp_active_pcbs, tcp_tw_pcbs };

    for (struct tcp_pcb *pcb : lists) {

        while (pcb != NULL) {

            struct tcp_pcb *next = pcb->next;

            if (pcb->local_port == port) {
                tcp_abort(pcb);
            }
            pcb = next;
        }
    }
}

bool NetListen_start(WiFiServer &server) {

    _clear_port(server.port());
    server.begin();

    return (bool)server;
}

#endif /* PICO_CYW43_SUPPORTED */
