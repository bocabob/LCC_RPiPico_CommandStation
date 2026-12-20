/*
 * callbacks_hub.h -- the LCC hub (Phase 14): JMRI (or any GridConnect client) connected to the
 * station as its connection to the LCC bus, with no separate USB-CAN adapter.
 *
 * Links, each carrying GridConnect text (":X19490AAAN;"):
 *   - USB: JMRI opens the station's serial port as a "CAN via GridConnect" connection. The USB
 *     port is either this or the serial console (the CDI's "LCC Hub" segment, or the Console
 *     page's button); with the hub on, the console is shown on the display only (console_out.h).
 *   - WiFi (a build for the Raspberry Pi Pico 2 W only, PICO_CYW43_SUPPORTED): the station joins
 *     the network named in the CDI's "WiFi" segment and serves GridConnect on TCP port
 *     HUB_TCP_PORT to up to HUB_TCP_CLIENTS clients at once, advertised by mDNS as
 *     _openlcb-can._tcp. JMRI connects with "LCC via TCP (GridConnect)". With no network named,
 *     or Access Point chosen (Phase 17c), the station opens its own network instead (callbacks_hub.cpp)
 *     and serves the same there. One codebase, two builds:
 *     the Arduino-Pico core cannot tell a Pico 2 from a Pico 2 W at run time on the RP2350 (its
 *     isPicoW() only works on the RP2040), and a Pico 2 W build starts the WiFi chip before
 *     setup(), so the board setting in the IDE decides (the user, 2026-09-26: the Pico 2 W is a
 *     drop-in replacement for the station's Pico 2, same board otherwise).
 *
 * What goes where (work_plan.md Phase 14):
 *   - every frame received from the CAN bus, and every frame the station's own nodes transmit,
 *     goes to every link;
 *   - every frame from a link goes onto the CAN bus, into the station's own receive path (so the
 *     station and its train nodes answer it like any other node would), and to every OTHER link.
 *     It is not echoed back to the link it came from.
 *
 * Flow control, and what can be lost:
 *   - links -> CAN: frames wait in a queue for the CAN controller. While it is full, no link is
 *     read, so USB's and TCP's own flow control hold the senders back: nothing is dropped.
 *   - CAN/station -> a link: each link has its own ring of text, drained as the link has room,
 *     never waiting. A frame is dropped (counted) only when that link's ring is full, i.e. its
 *     client has not read for a long while.
 * As decided (the user, 2026-09-24): another node must be on the CAN bus to acknowledge frames.
 *
 * Core 0 only.
 */

#ifndef __CALLBACKS_HUB__
#define __CALLBACKS_HUB__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../drivers/canbus/can_types.h"
#include "../openlcb/openlcb_types.h"

#define HUB_TCP_PORT     12021
#define HUB_TCP_CLIENTS  3
#define HUB_TCP_IN       4096   // each WiFi client's input queue, a power of two (callbacks_hub.cpp, 2026-10-14)

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

    // Core 0, setup(), after the command station node exists (its Node ID names the station on
    // the network).
    extern void CallbacksHub_initialize(openlcb_node_t *command_station_node);

    // Core 0. Switches the USB port between the hub (true) and the serial console (false). Also
    // moves the console (ConsoleOut_set_usb()). Called at boot and whenever the setting changes.
    extern void CallbacksHub_set_usb(bool hub);
    extern bool CallbacksHub_usb(void);

    // Core 0. The CDI's WiFi settings were written: reconnect with them.
    extern void CallbacksHub_wifi_settings_changed(bool at_once);
    // at_once false (a CDI write): reconnect only once the WiFi settings have not been written for
    // WIFI_APPLY_AFTER_MS. JMRI's "Save changes" writes the network name and the password one after
    // the other; acting on the name at once dropped a JMRI connected over this WiFi before the
    // password arrived, so the new password was never stored (bench, 2026-10-03). at_once true:
    // the Status page's [WiFi] button.

    // This build has WiFi (a Pico 2 W build).
    extern bool CallbacksHub_wifi_supported(void);

    // The WiFi link as one line of text for the display: off, connecting, the address and the
    // number of clients, the access point with its name, password and address (17c), or that
    // this build has none.
    extern void CallbacksHub_wifi_status(char *out, size_t size);

    // Any link is carrying frames (the USB hub is on, or a WiFi client is connected).
    extern bool CallbacksHub_active(void);

    // The IPv4 address of the first connected WiFi client -- JMRI, whose web server has the
    // roster (Phase 15, jmri_link.h). False if no client is connected, or this build has no WiFi.
    extern bool CallbacksHub_wifi_client_address(uint8_t ip[4]);

    // mDNS (the station's LEAmDNS responder) is running: 0 while it is not, otherwise a number
    // that changes each time it is started again, so a query installed on the old one can be
    // installed again (jmri_link.cpp finds JMRI's web server with one, 2026-10-02). Core 0.
    extern uint32_t CallbacksHub_mdns_generation(void);

    // Pico 2 W (2026-10-14): whether the hub's WiFi connections are kept at lwIP's highest
    // priority, so a new connection when all 5 are in use cannot abort JMRI's (callbacks_hub.cpp,
    // "Keeping JMRI's connection"). On at boot; off only for the bench (`net protect off`). Any core.
    extern void CallbacksHub_set_protect(bool on);
    extern bool CallbacksHub_protect(void);

    // Pico 2 W (2026-10-14): the fullest any WiFi client's input queue (HUB_TCP_IN) has been, in
    // bytes, since boot or the reset (`net`, `net reset`). Core 0.
    extern uint32_t CallbacksHub_wifi_in_most(void);
    extern void CallbacksHub_wifi_in_most_reset(void);

    // Core 0, for `net`: the input queues' fullest, and for each connected WiFi client the most
    // taken from it in one second and in all since it connected.
    extern void CallbacksHub_print_wifi_inputs(void);

    // Core 0 (2026-10-14): a WiFi client connected within the last 60 s and its connect burst is
    // not over: it has not come yet (no second with 8 KB or more from it), or it came or the hub
    // was behind within the last 3 s. jmri_link.cpp holds a roster read back meanwhile: JMRI's
    // burst takes about 18 of lwIP's 24 receive buffers, and a roster read beside it the rest.
    extern bool CallbacksHub_wifi_settling(void);

    // The station's name on the network, "lcc-cs-" and its Node ID's last three bytes in hex
    // (mDNS: <name>.local). The web page shows it (Phase 17b). Core 0.
    extern const char *CallbacksHub_hostname(void);

    // The station's own IPv4 address on its WiFi network, or on its access point (17c). False while
    // WiFi is not up, or in a build
    // without WiFi. Core 0.
    extern bool CallbacksHub_wifi_address(uint8_t ip[4]);

    // The serial console (Core 1) `usb hub` / `usb console`: switch the USB port's role, stored in
    // the CDI's LCC Hub setting and applied at once -- carried out by CallbacksHub_run() on Core 0
    // (the EEPROM is Core 0's). How a headless station (no display, so no Console page button)
    // gets onto JMRI over USB (2026-10-02).
    extern void CallbacksHub_request_usb(bool hub);

    // Core 0, every loop() iteration: reads the links, sends their frames on, keeps WiFi up.
    extern void CallbacksHub_run(void);

    // Core 0, from CallbacksCan_on_rx / _on_tx (callbacks_can.cpp): a frame received from the
    // bus, and a frame this station has transmitted.
    extern void CallbacksHub_on_can_rx(can_msg_t *can_msg);
    extern void CallbacksHub_on_can_tx(can_msg_t *can_msg);

    // For the Console page, over all links: frames out, frames in, frames dropped on the way out.
    extern void CallbacksHub_counts(uint32_t *to_links, uint32_t *from_links, uint32_t *dropped);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_HUB__ */
