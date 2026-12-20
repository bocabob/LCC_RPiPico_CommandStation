/*
 * node_identity.cpp -- protected NVM node identity block implementation.
 * See node_identity.h and LCC_NODE_STANDARD.md §7.1 for the design; ported from
 * the sibling nodes' NodeIdentity.cpp.
 */

#include "node_identity.h"
#include "../console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#include "Arduino.h"
#include <stdio.h>

#include "../pico/rpi_pico_drivers.h"

static bool _pending = false;
static uint64_t _pending_id = 0;

static uint64_t _active_id = 0;
static bool _active_from_eeprom = false;

// Simple XOR-based checksum (per the original design) -- not cryptographic,
// just enough to detect a torn/blank/corrupted write.
static uint16_t _checksum(const uint8_t *data, size_t len) {

  uint16_t crc = 0;

  for (size_t i = 0; i < len; i++) {

    if (i % 2 == 0) {

      crc ^= (uint16_t) data[i];

    } else {

      crc ^= (uint16_t) data[i] << 8;

    }

  }

  return crc;
}

// Fixed-width hex, one byte at a time: a uint64_t through Console.print(x, HEX)
// drops leading zeros (and callbacks_can.cpp documents a related split-half bug),
// which is exactly wrong for an ID that begins 05.01.
static void _print_id(uint64_t id) {

  char buf[13];

  for (int i = 0; i < 6; i++) {

    sprintf(&buf[i * 2], "%02X", (uint8_t) (id >> ((5 - i) * 8)));

  }

  buf[12] = '\0';
  Console.print(buf);
}

uint64_t NodeIdentity_read(void) {

  node_identity_t block;
  uint16_t n = RPiPicoDrivers_nvm_raw_read(NODE_IDENTITY_ADDR, (uint8_t *) &block, sizeof(block));

  if (n != sizeof(block)) {

    return 0;

  }

  if (block.magic != NODE_IDENTITY_MAGIC) {

    return 0;

  }

  uint16_t expected = _checksum((uint8_t *) &block, sizeof(block) - sizeof(block.crc));

  if (block.crc != expected) {

    return 0;

  }

  uint64_t id = 0;

  for (int i = 0; i < 6; i++) {

    id = (id << 8) | block.node_id[i];

  }

  return id;
}

bool NodeIdentity_write(uint64_t node_id) {

  node_identity_t block;
  block.magic = NODE_IDENTITY_MAGIC;

  for (int i = 0; i < 6; i++) {

    block.node_id[i] = (uint8_t) (node_id >> ((5 - i) * 8));

  }

  block.crc = _checksum((uint8_t *) &block, sizeof(block) - sizeof(block.crc));

  uint16_t n = RPiPicoDrivers_nvm_raw_write(NODE_IDENTITY_ADDR, (uint8_t *) &block, sizeof(block));

  if (n != sizeof(block)) {

    return false;

  }

  // EEPROM chips need a few ms after the write transaction to internally commit
  // the page -- without this, an immediate reboot (as the 'Y' serial command does)
  // can read back stale/blank data on the very next boot. See §7.1's
  // "write-then-verify" note.
  delay(20);

  // Verify by reading back rather than trusting the write call alone.
  return NodeIdentity_read() == node_id;
}

void NodeIdentity_begin_provision(uint64_t node_id) {

  _pending = true;
  _pending_id = node_id;
}

bool NodeIdentity_provision_pending(void) {

  return _pending;
}

uint64_t NodeIdentity_pending_id(void) {

  return _pending_id;
}

bool NodeIdentity_confirm_provision(void) {

  if (!_pending) {

    return false;

  }

  bool ok = NodeIdentity_write(_pending_id);
  _pending = false;

  return ok;
}

void NodeIdentity_cancel_provision(void) {

  _pending = false;
}

uint8_t NodeIdentity_read_eeprom_version(void) {

  uint8_t version = 0xFF;
  uint16_t n = RPiPicoDrivers_nvm_raw_read(EEPROM_VERSION_MARKER_ADDR, &version, sizeof(version));

  if (n != sizeof(version)) {

    return 0xFF;

  }

  return version;
}

bool NodeIdentity_write_eeprom_version(uint8_t version) {

  uint16_t n = RPiPicoDrivers_nvm_raw_write(EEPROM_VERSION_MARKER_ADDR, &version, sizeof(version));

  if (n != sizeof(version)) {

    return false;

  }

  delay(20);  // same page-commit settling as NodeIdentity_write()

  return NodeIdentity_read_eeprom_version() == version;
}

uint16_t NodeIdentity_read_main_current_cal(void) {

  uint16_t pair[2] = { 0xFFFF, 0xFFFF };
  uint16_t n = RPiPicoDrivers_nvm_raw_read(MAIN_CURRENT_CAL_ADDR, (uint8_t *) pair, sizeof(pair));

  if (n != sizeof(pair) || pair[1] != (uint16_t) ~pair[0]) {

    return 0;

  }

  return pair[0];
}

bool NodeIdentity_write_main_current_cal(uint16_t per10k) {

  uint16_t pair[2] = { 0xFFFF, 0xFFFF };   // 0: erased, as on a blank chip

  if (per10k != 0) {

    pair[0] = per10k;
    pair[1] = (uint16_t) ~per10k;

  }

  uint16_t n = RPiPicoDrivers_nvm_raw_write(MAIN_CURRENT_CAL_ADDR, (uint8_t *) pair, sizeof(pair));

  if (n != sizeof(pair)) {

    return false;

  }

  delay(20);  // same page-commit settling as NodeIdentity_write()

  return NodeIdentity_read_main_current_cal() == per10k;
}

void NodeIdentity_set_boot_state(uint64_t active_id, bool from_eeprom) {

  _active_id = active_id;
  _active_from_eeprom = from_eeprom;
}

void NodeIdentity_print_status(void) {

  Console.print(F("  node ID: "));
  _print_id(_active_id);

  if (_active_from_eeprom) {

    Console.println(F("  (provisioned in the EEPROM)"));

  } else {

    Console.println(F("  (compiled-in NODE_ID_DEFAULT -- NOT provisioned)"));

  }

  if (_pending) {

    Console.print(F("  waiting for 'Y' to write node ID "));
    _print_id(_pending_id);
    Console.println();

  }
}
