/*
 * callbacks_can.cpp -- CAN bus callback implementations for LCC_RPiPico_CommandStation.
 *
 * Phase 4 step 2 (2026-09-19): adapted from OpenLcbCLib's own BasicNode example
 * (include paths only). Prints every CAN frame in gridconnect format over the
 * existing USB serial console -- useful for bench bring-up, noisy for normal
 * operation; consider gating behind the same kind of verbose-toggle command
 * this project already has for RailCom ('rcverbose') once this is no longer
 * brand new.
 *
 * Phase 4 step 3 follow-up (2026-09-19): on_rx also watches for
 * MTI_VERIFY_NODE_ID_GLOBAL naming a specific target node ID, and hands it
 * to callbacks_train.cpp. Real JMRI traffic showed this -- not a Train
 * Search producer event -- is how a throttle actually asks "does this DCC
 * address have a train node yet" in practice; see
 * CallbacksTrain_ensure_node_for_verify_id's own comment for the full story.
 * This is the one place in the whole bridge that reads a raw CAN identifier
 * directly instead of going through the OpenLCB message layer -- the target
 * node ID fits in a single CAN frame's 8-byte payload, so there's no
 * multi-frame reassembly to duplicate here.
 */

#define PRINT_RX_TX_MESSAGE

#include "callbacks_can.h"
#include "callbacks_hub.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)
#include "callbacks_train.h"
#include "callbacks_meters.h"
#include "callbacks_presence.h"   // CallbacksPresence_on_can_rx(): the detector's Identify answers (2026-12-07)

#include "Arduino.h"
#include <stdio.h>

#include "../openlcb/openlcb_gridconnect.h"
#include "../openlcb/openlcb_defines.h"   // MTI_VERIFY_NODE_ID_GLOBAL
#include "../drivers/canbus/can_types.h"   // CAN_MTI_PCER_WITH_PAYLOAD_*

// CAN identifier layout for a global (non-addressed) OpenLCB message:
// 0x19000000 | (MTI << 12) | source_alias (12 bits). Derived and confirmed
// against real traffic (2026-09-19), not taken from a spec doc directly --
// e.g. Initialization Complete (MTI 0x0100) from alias 0x549 arrives as
// 0x19100549 = 0x19000000 | (0x0100 << 12) | 0x549. Masking off the low 12
// bits (the alias) isolates the frame type + MTI for comparison.
#define CAN_ID_GLOBAL_MTI_MASK   0x1FFFF000UL
#define CAN_ID_VERIFY_NODE_ID_GLOBAL  (0x19000000UL | ((uint32_t)MTI_VERIFY_NODE_ID_GLOBAL << 12))

// The Rx/Tx trace below, on or off at run time (2026-10-05, the user): the CDI's "Console LCC
// Traffic" and the display's Settings page ("Debug Messages"). Off until the stored setting is
// applied at boot, and off by default since 2026-10-13 (config_mem_layout.h, CSCFG_TRAFFIC_DEFAULT).
static volatile bool _trace = false;

void CallbacksCan_set_trace(bool on) {

    _trace = on;
}

bool CallbacksCan_trace_on(void) {

    return _trace;
}

void CallbacksCan_on_rx(can_msg_t *can_msg) {

    CallbacksHub_on_can_rx(can_msg);   // to JMRI on the USB hub, if it is on (Phase 14)

#ifdef PRINT_RX_TX_MESSAGE
    if (_trace) {

        gridconnect_buffer_t gridconnect;

        OpenLcbGridConnect_from_can_msg(&gridconnect, can_msg);

        unsigned int i = 0;
        Console.print("Rx: ");
        while ((gridconnect[i] != 0x00) && (i < sizeof(gridconnect_buffer_t))) {

            Console.print((char)gridconnect[i]);
            i++;
        }
        Console.println();
    }

#endif

    if ((can_msg->identifier & CAN_ID_GLOBAL_MTI_MASK) == CAN_ID_VERIFY_NODE_ID_GLOBAL
            && can_msg->payload_count == 6) {

        uint64_t target_node_id = 0;
        for (int b = 0; b < 6; b++) {
            target_node_id = (target_node_id << 8) | can_msg->payload[b];
        }
        CallbacksTrain_ensure_node_for_verify_id(target_node_id);
    }

#if defined(DCC_COMPILE_RAILCOM)
    // Identify Producers for the RailCom detector's range, and Identify Events: answered by
    // callbacks_presence.cpp, as the DCC Detector Working Note's PR 196 asks (2026-12-07).
    CallbacksPresence_on_can_rx(can_msg);
#endif
}

void CallbacksCan_on_tx(can_msg_t *can_msg) {

    CallbacksHub_on_can_tx(can_msg);   // to JMRI on the USB hub, if it is on (Phase 14)

#ifdef PRINT_RX_TX_MESSAGE
    if (!_trace) {
        return;
    }

    // The only PC Event Reports with payload this node sends are the JMRI meter reports
    // (callbacks_meters.h): several frames every report interval. Left out of the trace
    // unless `meters trace on` asked for them.
    // Bits 12-23 are the MTI only in a standard OpenLCB message frame (bit 27 set, frame type
    // 1 in bits 24-26); in datagram and CID frames they are something else.
    uint16_t can_mti = (uint16_t) ((can_msg->identifier >> 12) & 0x0FFF);
    bool standard_frame = (can_msg->identifier & 0x0F000000UL) == 0x09000000UL;

    if (!CallbacksMeters_trace_on() && standard_frame && (can_mti == CAN_MTI_PCER_WITH_PAYLOAD_FIRST
            || can_mti == CAN_MTI_PCER_WITH_PAYLOAD_MIDDLE || can_mti == CAN_MTI_PCER_WITH_PAYLOAD_LAST)) {

        return;

    }

    gridconnect_buffer_t gridconnect;

    OpenLcbGridConnect_from_can_msg(&gridconnect, can_msg);

    unsigned int i = 0;
    Console.print("Tx: ");
    while ((gridconnect[i] != 0x00) && (i < sizeof(gridconnect_buffer_t))) {

        Console.print((char)gridconnect[i]);
        i++;
    }
    Console.println();

#endif
}

// node_id_t is uint64_t -- Console.print(..., HEX) only takes 32-bit arguments
// on this core, and printf("%llX", ...) (BasicNode's own approach) has known
// flakiness over some Arduino cores' USB-CDC Console. Building a fixed-width
// hex string byte by byte sidesteps both: no truncation, and no leading
// zero dropped out from under a hi/lo split (2026-09-19 -- the first bench
// test's log printed the correct ID, 0x050101019401, as "0x5011019401",
// which reads back wrong at a glance -- each 32-bit half's own leading zero
// was dropped independently). Byte order matches NodeIdentity.cpp's
// node_id[i] = (uint8_t)(node_id >> ((5 - i) * 8)) convention (not yet
// ported here, but keep this consistent with it regardless).
static void _print_node_id(node_id_t node_id) {
    char buf[13];
    for (int i = 0; i < 6; i++) {
        uint8_t byte = (uint8_t)(node_id >> ((5 - i) * 8));
        sprintf(&buf[i * 2], "%02X", byte);
    }
    buf[12] = '\0';
    Console.print(buf);
}

void CallbacksCan_on_alias_change(uint16_t new_alias, node_id_t node_id) {

    Console.print("LCC alias allocated: 0x");
    Console.print(new_alias, HEX);
    Console.print("  NodeID: 0x");
    _print_node_id(node_id);
    Console.println();
}
