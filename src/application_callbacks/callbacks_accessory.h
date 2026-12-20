/*
 * callbacks_accessory.h -- the DCC gateway: well-known LCC DCC accessory events -> DCC basic and
 * extended accessory packets on the main track, for LCC_RPiPico_CommandStation (Phase 10,
 * 2026-09-24; extended accessories 2026-10-10).
 *
 * The events (openlcb_defines.h, the Event Identifiers standard):
 *   01.01.02.00.00.FF.xx.xx   EVENT_ID_DCC_ACCESSORY_ACTIVATE     "switch this output"
 *   01.01.02.00.00.FE.xx.xx   EVENT_ID_DCC_ACCESSORY_DEACTIVATE   "switch it off again"
 * The low 12 bits are the event offset: offset >> 1 is the 11-bit output address on the wire
 * (board = output >> 2, port = output & 3), and bit 0 is the direction -- 1 closed/normal,
 * 0 thrown/reversed. That is OpenMRN's DccAccyConsumer (the LCC reference implementation, also
 * inside TCS's CS-105), checked 2026-09-24: add_dcc_basic_accessory(offset) puts offset >> 1
 * straight into the packet's address bits. Accessory NUMBER n, as OpenMRN's producer and this
 * module's console count them, is output n - 1: accessory 1 is board 0, port 0. That is the
 * "Roco" numbering -- 4 below the NMRA/JMRI-DCC convention where accessory 1 is board 1 -- kept
 * so event IDs mean the same thing here as on other LCC command stations.
 *
 *   closed (normal)  = 01.01.02.00.00.FF + ((n - 1) * 2 + 1)
 *   thrown (reverse) = 01.01.02.00.00.FF + ((n - 1) * 2)
 *
 * Only the command station node consumes them: two consumer ranges of 4096 events each (2048
 * outputs x 2 directions).
 *
 * Extended accessories (signal aspects; 2026-10-10, once OpenDccCLib #19 fixed the address bits,
 * our issue #18):
 *
 *   01.01.02.00.01.00.00.00 + (address << 8) + aspect
 *
 * address is the 11-bit packet address A10..A0 (0-2047) and aspect 0-255. That is OpenMRN's
 * DccExtAccyConsumer: (event >> 8) & 2047 goes straight into add_dcc_accy_address(), with no
 * offset -- so packet address 4 is the NMRA's "user address 1" (S-9.2.1 2.4.2). One consumer range
 * of 2^19 events. Each event sends one extended accessory packet; a signal holds its aspect, so no
 * off packet follows. The mode (off ignores them too) and the queue time limit apply as for the
 * basic accessories.
 *
 * Settings (CDI segment "DCC Gateway", config_mem_layout.h):
 *   - mode: on with an off packet after the pulse time (like JMRI's own DCC turnouts), on
 *     without one (for decoders that time their own outputs), or off (the events are ignored);
 *   - pulse time: how long after a switch command the off packet for that output goes out;
 *   - queue time limit: while the main track is off, a command waits this long for the power
 *     to return and is then dropped as stale; 0 = never wait (dropped at once).
 * An off packet that falls due while the track is off is dropped -- it is moot.
 *
 * Cross-core design: the LCC event arrives on Core 0; packets are built and scheduled on Core 1,
 * which owns the DCC scheduler. Core 0 pushes commands into a single-producer/single-consumer
 * ring that CallbacksAccessory_dcc_run() drains from loop1 -- the same shape as
 * callbacks_train.*'s queue.
 *
 * The display's accessory keypad (Phase 19a, page_accy_keypad.cpp) runs on Core 0 too and uses
 * the same ring (CallbacksAccessory_screen_*), but treats a command as the console's `accy` does:
 * whatever the mode, and refused with the main track off rather than queued. The off packet after
 * the pulse time follows as for an LCC event.
 *
 * The Accessory Map (Phase 19b, callbacks_accy_map.*) puts its lines' commands into the same ring
 * (CallbacksAccessory_map_*), each with the line's own off packet choice. Every command the gateway
 * hears or takes on Core 0 is noted for the map, so a line shows its accessory's last state; the
 * console's `accy n c|t`, on Core 1, is not.
 *
 * Not vendored/protected; this is CommandStation's own application code.
 */

#ifndef __CALLBACKS_ACCESSORY__
#define __CALLBACKS_ACCESSORY__

#include <stdbool.h>
#include <stdint.h>

#include "../openlcb/openlcb_types.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

    // Core 0, setup(), before the node's first login pass: declares the two consumer ranges on
    // the command station node, so it answers Identify Consumers for them.
    extern void CallbacksAccessory_initialize(openlcb_node_t *command_station_node);

    // Core 0. From config_mem_helper.cpp at boot, after a reset and after a configuration tool
    // writes the DCC Gateway segment. mode is a CSCFG_GATEWAY_* value; all are range-checked.
    extern void CallbacksAccessory_apply_settings(uint8_t mode, uint16_t pulse_ms, uint8_t queue_limit_s);

    // Core 0. The library's consumed-event callback, shared with callbacks_power.* (the sketch
    // calls both). Acts only on the command station node and the two accessory event spaces.
    extern void CallbacksAccessory_on_consumed_event_pcer(openlcb_node_t *openlcb_node, uint16_t index, event_id_t *event_id, event_payload_t *payload);

    // Core 0. The display's keypad (Phase 19a): accessory 1..2048 closed/thrown, or an extended
    // accessory's packet address 0..2047 and aspect, into the ring. Logged on the console.
    typedef enum {

        ACCY_SCREEN_SENT,          // queued; Core 1 sends it on its next pass
        ACCY_SCREEN_TRACK_OFF,     // refused: no track is on (the main track, or a booster: Phase 16)
        ACCY_SCREEN_QUEUE_FULL,    // refused: the ring is full
        ACCY_SCREEN_BAD_ADDRESS    // refused: out of range

    } accy_screen_result_t;

    extern accy_screen_result_t CallbacksAccessory_screen_command(uint16_t accessory, bool closed);
    extern accy_screen_result_t CallbacksAccessory_screen_extended(uint16_t address, uint8_t aspect);

    // Core 0. A command for an Accessory Map line (Phase 19b, callbacks_accy_map.h). wire: a basic
    // accessory's output 0..2047, or an extended one's packet address 0..2047; off_rule: the line's
    // CSCFG_MAP_OFF_* choice. `source` starts its console line ("Accessory map line 3").
    //   _lcc:    from an LCC event, as a well-known one is treated: the gateway's mode (Off ignores
    //            it) and its queue time limit. False if it was ignored or dropped.
    //   _screen: the station's own command, as the keypad's is treated.
    // Both note the command for the map (CallbacksAccyMap_note()), as every command the gateway
    // hears or takes is.
    extern bool CallbacksAccessory_map_lcc(const char *source, uint16_t wire, bool extended, bool closed, uint8_t aspect, uint8_t off_rule);
    extern accy_screen_result_t CallbacksAccessory_map_screen(const char *source, uint16_t wire, bool extended, bool closed, uint8_t aspect, uint8_t off_rule);

    // The well-known event that sends accessory 1..2048 closed/thrown, and the one that sends an
    // extended accessory's aspect (0 if out of range). For the keypad to show.
    extern event_id_t CallbacksAccessory_basic_event(uint16_t accessory, bool closed);
    extern event_id_t CallbacksAccessory_extended_event(uint16_t address, uint8_t aspect);

    // Core 1, every loop1() iteration: sends queued commands and due off packets.
    extern void CallbacksAccessory_dcc_run(void);

    // Serial console (Core 1). `accy`: settings and counters. `accy <n>`: accessory n's event
    // IDs. `accy <n> c|t`: send accessory n closed/thrown directly (no LCC), for the bench.
    // `accy x <address> <aspect>`: send an extended accessory packet directly, and print its event.
    extern void CallbacksAccessory_print_status(void);
    extern void CallbacksAccessory_print_events(uint16_t accessory);
    extern bool CallbacksAccessory_console_command(uint16_t accessory, bool closed);
    extern bool CallbacksAccessory_console_extended(uint16_t address, uint8_t aspect);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_ACCESSORY__ */
