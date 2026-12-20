/*
 * node_identity.h -- protected NVM node identity block, for
 * LCC_RPiPico_CommandStation (Phase 4 step 5, 2026-09-20).
 *
 * Ported from the sibling nodes' NodeIdentity.h (Booster is the reference), same
 * design: LCC_NODE_STANDARD.md §7.1. Stores the node's 48-bit LCC node ID in a
 * small block above CONFIG_MEM_SIZE, out of reach of everything that works on
 * configuration memory -- config-memory writes from a configuration tool, a
 * factory reset, and the layout-version reset that follows an EEPROM_VERSION bump
 * -- so the node keeps its ID through all of them.
 *
 * Core 0 only: it does EEPROM I/O and delay(). The serial console (Core 1) never
 * calls the write functions; it starts the two-step provisioning (begin, which only
 * sets RAM flags) and asks Core 0 to finish it -- see config_mem_helper.h.
 *
 * Not vendored/protected; this is CommandStation's own application code.
 */

#ifndef __CS_NODE_IDENTITY__
#define __CS_NODE_IDENTITY__

#include <stdint.h>
#include <stdbool.h>

#include "../../BoardSettings.h"

#define NODE_IDENTITY_MAGIC   0xDEADBEEFUL
#define NODE_IDENTITY_ADDR    CONFIG_MEM_SIZE   // first address of the protected region, above config memory

#pragma pack(push, 1)
typedef struct {
  uint32_t magic;       // NODE_IDENTITY_MAGIC when provisioned
  uint8_t  node_id[6];  // 6-byte big-endian node ID
  uint16_t crc;         // checksum over magic + node_id
} node_identity_t;      // 12 bytes -- offset +0 of the 64-byte protected region
#pragma pack(pop)

// Offset +12 of the protected region (LCC_NODE_STANDARD.md §7.1's registry): one
// byte recording which EEPROM_VERSION last wrote real defaults into config memory.
// Read at boot and compared with the firmware's own EEPROM_VERSION; a mismatch
// (including a blank 0xFF on a chip nothing has initialized) means config memory
// is not in this firmware's layout and gets rewritten with defaults.
#define EEPROM_VERSION_MARKER_ADDR (CONFIG_MEM_SIZE + 12)

// Offset +13, 4 bytes (§7.1's registry, claimed 2026-10-30): the main track's current calibration,
// a uint16 in parts per ten thousand followed by its bitwise complement (a blank chip's 0xFFFF
// pair fails the check, so it reads as none). A property of the board's current sense, like the
// node ID of the board: kept through `cfgdefaults`, `factoryreset` and an EEPROM_VERSION bump.
#define MAIN_CURRENT_CAL_ADDR      (CONFIG_MEM_SIZE + 13)

#ifdef __cplusplus
extern "C" {
#endif

// Returns the provisioned 48-bit node ID, or 0 if the identity block is not
// provisioned (blank NVM) or fails its CRC check.
extern uint64_t NodeIdentity_read(void);

// Writes a new identity block for the given 48-bit node ID and reads it back.
// Returns true only if the read-back matches.
extern bool NodeIdentity_write(uint64_t node_id);

// Two-step 'N' / 'Y' serial provisioning flow (the console's `N<12 hex digits>`,
// then `Y`). begin/pending/cancel only touch RAM; confirm writes to the EEPROM.
extern void NodeIdentity_begin_provision(uint64_t node_id);
extern bool NodeIdentity_provision_pending(void);
extern uint64_t NodeIdentity_pending_id(void);
extern bool NodeIdentity_confirm_provision(void);
extern void NodeIdentity_cancel_provision(void);

// Returns the EEPROM_VERSION marker last written, or 0xFF if never written (blank
// chip, or a chip that has only ever run firmware that predates the marker).
extern uint8_t NodeIdentity_read_eeprom_version(void);

// Writes the marker and reads it back. Call after (re)writing config memory
// defaults, so the next boot knows this chip matches the current layout.
extern bool NodeIdentity_write_eeprom_version(uint8_t version);

// The main track's current calibration (rp2350_dcc_driver.h): 0 if none is stored or it fails its
// check. Writing 0 erases it. The write reads back and returns true only if it took.
extern uint16_t NodeIdentity_read_main_current_cal(void);
extern bool NodeIdentity_write_main_current_cal(uint16_t per10k);

// setup() records which ID it created the node with and whether that came from the
// EEPROM (true) or is the compiled-in fallback (false), for NodeIdentity_print_status().
extern void NodeIdentity_set_boot_state(uint64_t active_id, bool from_eeprom);

// Prints the active ID, where it came from, and any provisioning waiting for 'Y'.
// Safe from either core (reads RAM only).
extern void NodeIdentity_print_status(void);

#ifdef __cplusplus
}
#endif

#endif /* __CS_NODE_IDENTITY__ */
