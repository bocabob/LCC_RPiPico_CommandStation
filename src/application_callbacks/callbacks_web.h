/*
 * callbacks_web.h -- the station's own web page (Phase 17b, 2026-10-13): its CDI as a form in any
 * browser, for managing the station without JMRI. A Pico 2 W build only (work_plan.md Phase 17,
 * decision 8); in a plain Pico 2 build every function here does nothing.
 *
 * What it serves, on HTTP port WEB_PORT of the station's WiFi address (and lcc-cs-xxxxxx.local,
 * advertised by mDNS as _http._tcp, without the "json" TXT key jmri_link.cpp looks for):
 *   GET  /                 the page (web/index.html, gzipped into src/web/web_page_gz.h by
 *                          tools/build_web.py). It draws its form from /cdi.xml, so it carries no
 *                          copy of the layout;
 *   GET  /cdi.xml          the compiled CDI, as LCC's memory space 0xFF serves it;
 *   GET  /info             {"nodeId":"05.01.01.01.94.02","host":"lcc-cs-019402", and (Phase 17d)
 *                          "fw": the firmware's identity marker (firmware_identity.h), "size"
 *                          and "crc": the running image's size and CRC-32 (8 hex digits), "web":
 *                          "open" or "settings", "upgrade": whether firmware update is offered
 *                          (Phase 9's boot check), "room": LittleFS's room in bytes, "session":
 *                          "none", "lcc" (JMRI's download) or "web", (Phase 20a) "screen":
 *                          whether there is a display to show (false too with the Web Screen
 *                          setting Off), (Phase 20b) "touch": whether a browser may touch it, and
 *                          (2026-11-05) "ip": the station's address on this connection};
 *   GET  /draw?since=      (Phase 20a) what the display's pages have drawn since that position, for
 *                          the page's Screen tab: binary, src/display/screen_mirror.h has the format.
 *                          With no position it starts over. 503: try again; 404: no display; 403:
 *                          the Web Screen setting is Off. (Phase 20b) With View and Touch it also
 *                          takes the browser's finger, &b=&t=&f=&x=&y= (screen_mirror.h), and the
 *                          first connection a finger comes on is logged; View Only ignores it;
 *   GET  /mem?addr=&len=   configuration memory (space 0xFD), up to 64 bytes, as hex;
 *   POST /mem?addr=        writes the body's hex (up to 64 bytes) there;
 *   POST /cmd?do=          reboot, defaults (`cfgdefaults`) or factoryreset;
 *   POST /fw?offset=       (Phase 17d) a piece of a firmware .bin, up to 4096 bytes as the body,
 *                          streamed into the upgrade session (callbacks_firmware.h); offset 0
 *                          begins it. Replies {"next":N};
 *   POST /fw?do=commit&size=  checks the size and the image's identity, stages it with PicoOTA,
 *                          replies, and reboots once the reply is acknowledged (422: not for this
 *                          station, and why);
 *   POST /fw?do=abort      ends the upload; the main track is given back.
 * /mem goes through ConfigMemHelper_config_mem_read() / _write(), the functions LCC's Memory
 * Configuration Protocol calls, so a setting changed here behaves as one changed from JMRI. /cmd
 * goes through the console's ConfigMemHelper_request_*(), once the reply has gone out.
 *
 * The CDI's "Web Page" setting (Phase 17d, ConfigMemHelper_web_mode()), followed here on its own:
 * Open, all of the above; Settings Only, /fw answers 403 (/draw still answers); Closed, the server stops listening and
 * its mDNS service is withdrawn, once any reply under way has gone out (so the page that set it
 * gets its answer). A web upload under way ends when the setting stops allowing it.
 *
 * A write waits while the programming track measures an ACK, as the display does
 * (CallbacksCvActivity_display_enter()): the reply is then 503 and the page tries again. Whether
 * an EEPROM write there disturbs the ACK has not been measured (work_plan.md, Phase 17's checks).
 *
 * Never blocks (the watchdog allows 3 s): the core's WebServer library waits on its client for up
 * to 5 s at a time and serves one client at a time, so this is a small server on WiFiServer /
 * WiFiClient written the way the hub's TCP link is. Connections are kept alive between requests
 * (a /cmd reply, or one to a malformed request, ends its connection once acknowledged). lwIP has a
 * 16 KB heap and 5 TCP connections for the whole station, so a reply goes out in pieces of two
 * segments at most, the web connections together keep at most four segments unacknowledged, and a
 * write that still finds the heap short gives up after 100 ms (callbacks_web.cpp). No
 * authentication: anyone on the station's network can already change any setting through the
 * hub's port (work_plan.md, Phase 17c).
 *
 * Core 0 only.
 *
 * Not vendored; CommandStation's own application code.
 */

#ifndef __CALLBACKS_WEB__
#define __CALLBACKS_WEB__

#include <stdbool.h>
#include <stdint.h>

#include "../openlcb/openlcb_types.h"

#define WEB_PORT     80
#define WEB_CLIENTS  4

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

    // Core 0, setup(), after the command station node exists: the node whose configuration memory
    // the page reads and writes.
    extern void CallbacksWeb_initialize(openlcb_node_t *command_station_node);

    // Core 0, every loop() iteration: starts and stops with the hub's mDNS (WiFi up or down) and
    // the Web Page setting, accepts connections, reads requests and sends replies, never waiting.
    extern void CallbacksWeb_run(void);

    // Core 1 (the console's `web`) -> Core 0: prints the Web Page setting, the server's counts, a
    // firmware upload under way, and each connection with its TCP state as lwIP holds it (unsent,
    // unacknowledged, retransmissions, the peer's window).
    extern void CallbacksWeb_request_print(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_WEB__ */
