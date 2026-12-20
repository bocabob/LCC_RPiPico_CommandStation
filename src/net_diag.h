/*
 * net_diag.h -- how much of lwIP's fixed memory the station uses (bench, 2026-10-14; work_plan.md
 * Phase 17, "RAM"). A Pico 2 W build only; in a plain Pico 2 build every function here does
 * nothing.
 *
 * lwIP's sizes are the core's (its lwipopts.h, compiled into the core's library, so a sketch
 * cannot change them): 5 TCP connections for the whole station (MEMP_NUM_TCP_PCB, ones still
 * closing included), 32 queued TCP send segments, 24 receive buffers (PBUF_POOL), 7 UDP sockets,
 * and a 16 KB heap (MEM_SIZE) that holds the data sent and not yet acknowledged. Its own
 * statistics are compiled out (LWIP_STATS 0), so this counts for itself: the pools' free lists, the
 * TCP connections in lwIP's lists, the send data the connections hold, and the heap's largest free
 * block (found by asking lwIP's allocator for blocks and freeing them at once). It keeps the
 * most used (and least free) since boot or the last `net reset`.
 *
 * Console: `net` prints it, with each TCP connection (its role from its port: the hub, the web
 * page, or one the station opened, the roster read); `net reset` starts the peaks again; `net
 * protect on|off` (callbacks_hub.h) for the bench's before-and-after.
 *
 * Reaches under the core's WiFi library into lwIP's own lists and pools, under lwIP's lock, as
 * callbacks_hub.cpp and callbacks_web.cpp do; check it after a core update.
 *
 * Not vendored; CommandStation's own application code.
 */

#ifndef __NET_DIAG__
#define __NET_DIAG__

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

    // Core 0, every loop() pass: samples the pools (the heaps every 100 ms) for the peaks.
    extern void NetDiag_run(void);

    // Core 1 (the console) -> Core 0, which prints / clears at its next pass.
    extern void NetDiag_request_print(void);
    extern void NetDiag_request_reset(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __NET_DIAG__ */
