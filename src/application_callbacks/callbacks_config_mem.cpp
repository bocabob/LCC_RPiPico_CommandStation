/*
 * callbacks_config_mem.cpp -- configuration memory callback implementations for
 * LCC_RPiPico_CommandStation.
 *
 * Phase 4 step 2 (2026-09-19): adapted from OpenLcbCLib's own BasicNode example;
 * the factory reset only logged, because there was no config memory to reset.
 * Phase 4 step 5 (2026-09-20): there is now (src/config/config_mem_helper.*), so a
 * factory reset writes the defaults back. The node ID is NOT touched -- it lives in
 * the protected region above config memory (src/config/node_identity.h), which is the
 * point of keeping it there.
 */

#include "callbacks_config_mem.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#include "../openlcb/openlcb_utilities.h"
#include "../config/config_mem_helper.h"

#include "Arduino.h"
#include <stdio.h>

// See callbacks_can.cpp's _print_node_id for why this builds a fixed-width
// hex string rather than casting to 32-bit or a hi/lo HEX-print split.
static void _print_node_id(node_id_t node_id) {
    char buf[13];
    for (int i = 0; i < 6; i++) {
        uint8_t byte = (uint8_t)(node_id >> ((5 - i) * 8));
        sprintf(&buf[i * 2], "%02X", byte);
    }
    buf[12] = '\0';
    Console.print(buf);
}

void CallbacksConfigMem_factory_reset(openlcb_statemachine_info_t *statemachine_info, config_mem_operations_request_info_t *config_mem_operations_request_info) {

    (void)config_mem_operations_request_info;

    node_id_t node_id = OpenLcbUtilities_extract_node_id_from_openlcb_payload(statemachine_info->incoming_msg_info.msg_ptr, 0);

    Console.print("Factory Reset requested for NodeID: 0x");
    _print_node_id(node_id);
    Console.println();

    // Only the command station node has anything to reset. A train node has no
    // configuration memory, so the request means nothing to it.
    if (!ConfigMemHelper_is_command_station_node(statemachine_info->openlcb_node)) {
        Console.println("  (not the command station node -- a train node has no configuration to reset)");
        return;
    }

    if (ConfigMemHelper_reset_and_write_default()) {
        Console.println("  configuration memory reset to defaults (the node ID is untouched)");
    } else {
        Console.println("  *** the EEPROM did not take the write -- settings are the defaults for this run only");
    }
}
