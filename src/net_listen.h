/*
 * net_listen.h -- stopping a WiFiServer so that it can start again (bench, 2026-11-05; work_plan.md
 * Phase 20a's checks). For the hub's port and the web page's. A Pico 2 W build only.
 *
 * lwIP here has no SO_REUSE, so it will not bind a port while any connection on that port remains,
 * and a connection the station closed stays in TIME_WAIT for 2 minutes. WiFiServer::begin() says
 * nothing when the bind fails. WiFiServer also keeps the connections lwIP accepted and nobody took
 * when it stops: each holds the port and one of lwIP's 5 connections, and the peer waits on it for
 * an answer that will not come.
 *
 * Reaches under WiFiServer into lwIP's own lists, under lwIP's lock, as net_diag.cpp does; check it
 * after a core update.
 *
 * Core 0 only.
 *
 * Not vendored; CommandStation's own application code.
 */

#ifndef __NET_LISTEN__
#define __NET_LISTEN__

#if defined(PICO_CYW43_SUPPORTED)

#include <WiFi.h>

// Stops listening and drops the connections the server accepted and nobody took.
extern void NetListen_stop(WiFiServer &server);

// Clears what is left of connections on the server's port, then listens. Call it only with the
// caller's own connections on that port closed: any still there are aborted. False if it is not
// listening: the caller tries again later.
extern bool NetListen_start(WiFiServer &server);

#endif /* PICO_CYW43_SUPPORTED */

#endif /* __NET_LISTEN__ */
