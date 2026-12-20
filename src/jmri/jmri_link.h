/*
 * jmri_link.h -- reads JMRI's roster over WiFi into jmri_roster.* (Phase 15, step 15a), and since
 * 15c its LCC turnouts into jmri_turnouts.* (GET /json/turnouts, right after the roster, from the
 * same JMRI; the retries, the reload and "works" below cover both).
 *
 * Pico 2 W build only (PICO_CYW43_SUPPORTED). Which JMRI: the one connected to the station's WiFi
 * hub (callbacks_hub.h) -- the station learns its address from that connection, so nothing is set
 * up. What: GET /json/roster (then /json/turnouts) from JMRI's web server (JMRI_WEB_PORT, JMRI's default 12080; JMRI's
 * web server must be running). When: once per boot, as soon as a JMRI is connected; if that fails,
 * again every JMRI_RETRY_MS until it works -- "works" meaning JMRI's roster was read: the self
 * test's sample does not count, so it never stops the automatic read (15b). Console `roster
 * reload`, or tapping the Status page's Roster line, reads it again at once.
 *
 * Never blocks the loop for long: connecting waits at most JMRI_CONNECT_TIMEOUT_MS (refused is
 * immediate), the request is one short write, and the reply is read as it arrives, at most
 * JMRI_READ_PER_PASS bytes per loop pass, into the streaming JSON reader. HTTP/1.0, so the reply
 * is never chunked and ends when JMRI closes the connection.
 *
 * On a plain Pico 2 build only the console part is here: `roster` shows the (empty) table and
 * `roster test` runs the parser's self test.
 *
 * Core 0 only. Not vendored; CommandStation's own code.
 */

#ifndef __JMRI_LINK__
#define __JMRI_LINK__

#include <stdbool.h>

#define JMRI_WEB_PORT             12080
#define JMRI_CONNECT_TIMEOUT_MS   1000
#define JMRI_FETCH_TIMEOUT_MS     15000
#define JMRI_RETRY_MS             60000
#define JMRI_READ_PER_PASS        512

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

    // Core 0, every loop() iteration.
    extern void JmriLink_run(void);

    // From the serial console, which runs on Core 1: each only sets a request that JmriLink_run()
    // carries out on Core 0, so the table is never read while it is being filled.
    extern void JmriLink_request_print(void);
    extern void JmriLink_request_reload(void);
    extern void JmriLink_request_self_test(void);
    extern void JmriLink_request_turnouts_print(void);       // `turnouts` (Phase 15c)
    extern void JmriLink_request_turnouts_self_test(void);   // `turnouts test`

    // The Roster line for the display's Status page: what is loaded and from where, or what the
    // link is doing. False on a build without WiFi (the line is not shown there). Tapping that
    // line calls JmriLink_request_reload(), which only sets a request, so either core may call it.
    extern bool JmriLink_status(char *out, unsigned size);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __JMRI_LINK__ */
