// railcom_datagram_decoder.cpp
//
// See railcom_datagram_decoder.h for the overall design. Bit layouts below
// are transcribed directly from RCN-217 (21.07.2024), not re-derived --
// specific table numbers are cited so a mismatch can be checked against the
// actual spec (C:\GdriveBG\Trains\Electronic Projects\RailCom\RCN-217
// en-GB.pdf) rather than against this comment's memory of it.

#include "railcom_datagram_decoder.h"
#include "console_out.h"   // Console: the serial console, wherever it goes (Phase 14)

#if defined(DCC_COMPILE_RAILCOM)

#include "dcc/dcc_defines.h"
#include <Arduino.h>

// --------------------------------------------
//  ADR1 / ADR2 (IDs 1 & 2) -- RCN-217 Table 11
// --------------------------------------------
// A decoder's active address is split across two datagrams sent as
// separate cutouts (ID 1, then ID 2, repeating) -- there's no single
// datagram containing a full address. ADR1's value alone identifies which
// of three address *types* is being reported (base/multi-traction/
// extended); only once a matching ADR2 for the same commanded address
// arrives can the full value be reconstructed. Info1 and POM values are
// also address-scoped, so this same per-address record holds the latest of
// all three -- everything RailcomDatagramDecoder_print_read_set() has to
// report on demand. Held in a short fixed-size cache (a debug aid tracking
// a handful of locos on a hobby layout, not a safety-rated system --
// bounded and simple over exhaustive).
typedef enum {
    _ADR_TYPE_UNKNOWN,
    _ADR_TYPE_BASE,
    _ADR_TYPE_MULTI_TRACTION,
    _ADR_TYPE_EXTENDED
} _adr1_type_enum;

typedef struct {
    uint16_t address;      // DCC address this entry is tracking; 0 = unused slot
    _adr1_type_enum type;
    uint8_t adr1_raw;
    bool has_confirmed_address;
    uint16_t confirmed_address;
    bool has_info1;
    uint8_t info1_raw;
    bool has_pom;
    uint8_t pom_value;
} _address_state_t;

#define _ADDRESS_STATE_CACHE_SIZE 4
static _address_state_t _address_state_cache[_ADDRESS_STATE_CACHE_SIZE] = {};

// Gates the live per-cutout Serial printing below (both channels). Off by
// default: Channel 1 now decodes a valid datagram on essentially every
// cutout (~every 8-9ms during ordinary loco traffic), which floods the
// console with no new information once that decode is already trusted.
// Every function below still updates _address_state_cache unconditionally
// regardless of this flag -- rcread and the POM value it reports are always
// correct; this only controls whether the live stream is also echoed here.
static bool _verbose = false;

// Optional listener for reconstructed decoder addresses, see the declaration in
// railcom_datagram_decoder.h. NULL = nobody listening.
static railcom_address_callback_t _address_callback = NULL;

void RailcomDatagramDecoder_set_address_callback(railcom_address_callback_t callback) {
    _address_callback = callback;
}

// Optional listener for POM replies, see the declaration in railcom_datagram_decoder.h.
static railcom_pom_callback_t _pom_callback = NULL;

void RailcomDatagramDecoder_set_pom_callback(railcom_pom_callback_t callback) {
    _pom_callback = callback;
}

static void _report_address(uint16_t address, railcom_address_kind_t kind, uint16_t commanded_address) {

    // Address 0 is the broadcast address, never a locomotive -- and as a short
    // address it would collide with the DCC Detection "track is empty" value.
    if (_address_callback && address != 0) {
        _address_callback(address, kind, commanded_address);
    }
}

static _address_state_t *_address_state_slot_for(uint16_t address) {

    for (uint8_t i = 0; i < _ADDRESS_STATE_CACHE_SIZE; i++) {
        if (_address_state_cache[i].address == address) {
            return &_address_state_cache[i];
        }
    }
    for (uint8_t i = 0; i < _ADDRESS_STATE_CACHE_SIZE; i++) {
        if (_address_state_cache[i].address == 0) {
            return &_address_state_cache[i];
        }
    }
    return &_address_state_cache[0];   // cache full: reuse the oldest slot rather than grow

}

// --------------------------------------------
//  Info1 (Channel 1, ID 3) -- RCN-217 Table 12
// --------------------------------------------
// A one-byte status bitfield, not an address. It only varies with the
// decoder's actual travel state. (Until 2026-09-19 a wrong 4/8 decode table
// made the ADR2 datagram show up here as a fixed, "suspiciously constant"
// info1 value -- that was the table, not the decoder; see
// dcc_railcom_utilities.c.)
static void _record_info1(uint16_t address, uint8_t data) {

    _address_state_t *entry = _address_state_slot_for(address);
    entry->address   = address;
    entry->has_info1 = true;
    entry->info1_raw = data;

}

// Print-only -- also called directly from RailcomDatagramDecoder_print_read_
// set() (the on-demand `rcread` snapshot), which must always print regardless
// of _verbose. Recording (above) already happened by the time either caller
// gets here, so this never touches the cache.
static void _print_info1(uint16_t address, uint8_t data) {

    (void)address;

    bool polarity_positive = (data & 0x01) != 0;   // bit0
    bool direction_bit     = (data & 0x02) != 0;   // bit1: relative to decoder wiring (CV29 bit1 / CV19 bit7), not absolute travel direction
    bool traveling         = (data & 0x04) != 0;   // bit2
    bool multiple_traction = (data & 0x08) != 0;   // bit3
    bool wants_ch2         = (data & 0x10) != 0;   // bit4: decoder is requesting to be addressed so it can send a Channel 2 message
    uint8_t reserved_bits  = (data >> 5) & 0x07;   // bits5-7, spec says reserved

    Console.print(F("  info1: polarity="));
    Console.print(polarity_positive ? F("positive") : F("negative"));
    Console.print(F(" direction_bit="));
    Console.print(direction_bit ? 1 : 0);
    Console.print(F(" traveling="));
    Console.print(traveling ? F("yes") : F("no (stationary)"));
    Console.print(F(" multi_traction="));
    Console.print(multiple_traction ? F("yes") : F("no"));
    Console.print(F(" wants_ch2="));
    Console.print(wants_ch2 ? F("yes") : F("no"));
    if (reserved_bits != 0) {
        Console.print(F(" reserved_bits=0b"));
        Console.print(reserved_bits, BIN);
    }
    Console.println();

}

// --------------------------------------------
//  ADR1 / ADR2 (IDs 1 & 2) -- RCN-217 Table 11
// --------------------------------------------
// See the per-address record's declaration above for why ADR1/ADR2 share a
// cache with Info1 and POM. ADR1's value alone identifies which of three
// address *types* is being reported (base/multi-traction/extended); only
// once a matching ADR2 for the same commanded address arrives can the full
// value be reconstructed.
static void _print_adr1(uint16_t address, uint8_t data) {

    _address_state_t *entry = _address_state_slot_for(address);
    entry->address  = address;
    entry->adr1_raw = data;

    if (_verbose) {
        Console.print(F("  ADR1: "));
    }
    if (data == 0x00) {
        entry->type = _ADR_TYPE_BASE;
        if (_verbose) { Console.println(F("base address marker")); }
    } else if (data == 0x60) {
        entry->type = _ADR_TYPE_MULTI_TRACTION;
        if (_verbose) { Console.println(F("multiple-traction address marker")); }
    } else if ((data & 0xC0) == 0x80) {
        entry->type = _ADR_TYPE_EXTENDED;
        if (_verbose) {
            Console.print(F("extended address, high bits=0x"));
            Console.println(data & 0x3F, HEX);
        }
    } else {
        entry->type = _ADR_TYPE_UNKNOWN;
        if (_verbose) {
            Console.print(F("unrecognized pattern 0x"));
            Console.println(data, HEX);
        }
    }

}

static void _print_adr2(uint16_t address, uint8_t data) {

    _address_state_t *entry = NULL;
    for (uint8_t i = 0; i < _ADDRESS_STATE_CACHE_SIZE; i++) {
        if (_address_state_cache[i].address == address) {
            entry = &_address_state_cache[i];
            break;
        }
    }

    if (entry == NULL || entry->type == _ADR_TYPE_UNKNOWN) {
        if (_verbose) {
            Console.print(F("  ADR2: raw=0x"));
            Console.print(data, HEX);
            Console.println(F(" (no matching ADR1 seen yet)"));
        }
        return;
    }

    if (_verbose) {
        Console.print(F("  ADR2: "));
    }

    switch (entry->type) {
        case _ADR_TYPE_BASE:
            entry->has_confirmed_address = true;
            entry->confirmed_address     = data & 0x7F;
            if (_verbose) {
                Console.print(F("active base address = "));
                Console.println(data & 0x7F);
            }
            _report_address(entry->confirmed_address, RAILCOM_ADDRESS_SHORT, address);
            break;
        case _ADR_TYPE_MULTI_TRACTION:
            entry->has_confirmed_address = true;
            entry->confirmed_address     = data & 0x7F;
            if (_verbose) {
                Console.print(F("active multiple-traction address = "));
                Console.print(data & 0x7F);
                Console.print(F(", reversed="));
                Console.println((data & 0x80) ? F("yes") : F("no"));
            }
            _report_address(entry->confirmed_address, RAILCOM_ADDRESS_CONSIST, address);
            break;
        case _ADR_TYPE_EXTENDED: {
            uint16_t full = ((uint16_t)(entry->adr1_raw & 0x3F) << 8) | data;
            entry->has_confirmed_address = true;
            entry->confirmed_address     = full;
            if (_verbose) {
                Console.print(F("active extended address = "));
                Console.println(full);
            }
            _report_address(full, RAILCOM_ADDRESS_LONG, address);
            break;
        }
        default:
            break;
    }

}

// --------------------------------------------
//  Channel 1 dispatch -- RCN-217 Table 5
// --------------------------------------------
static void _print_ch1(uint16_t address, const dcc_railcom_datagram_t *datagram) {

    uint8_t data0 = (datagram->count > 0) ? datagram->data[0] : 0;

    switch (datagram->datagram_id) {
        case DCC_RAILCOM_ID_ADR1_HIGH:
            _print_adr1(address, data0);
            return;
        case DCC_RAILCOM_ID_ADR2_LOW:
            _print_adr2(address, data0);
            return;
        case 3:   // Table 5: channel 1 id=3 is info1 -- NOT the same as DCC_RAILCOM_ID_EXT (also 3, but that name is channel-2-scoped, see dcc_defines.h)
            _record_info1(address, data0);
            if (_verbose) {
                _print_info1(address, data0);
            }
            return;
        case 14:
        case 15:
            if (_verbose) {
                Console.println(F("  RailComPlus (deprecated, no longer used)"));
            }
            return;
        default:
            // Anything Table 5 does not define for channel 1. (Before
            // 2026-09-19 this fired on every other cutout with id=0: that was
            // the ADR1 datagram decoded through a wrong 4/8 table, not a real
            // reserved ID.) Same _verbose gate as the known IDs above --
            // nothing here is cached, so there's no record/print split.
            if (_verbose) {
                Console.print(F("  reserved/undefined for Channel 1 per RCN-217 Table 5 (id="));
                Console.print(datagram->datagram_id);
                Console.println(F(")"));
            }
            return;
    }

}

// --------------------------------------------
//  POM (Channel 2, ID 0) -- RCN-217 Table 6
// --------------------------------------------
// The reply to a Programming-on-Main CV read: just the CV's value, one
// byte. The CV *number* isn't part of this datagram -- the command station
// already knows it, since it's the one that issued the read.
static void _print_pom(uint16_t address, uint8_t data) {

    _address_state_t *entry = _address_state_slot_for(address);
    entry->address   = address;
    entry->has_pom   = true;
    entry->pom_value = data;

    if (_pom_callback) {
        _pom_callback(address, data);
    }

    if (!_verbose) {
        return;
    }

    Console.print(F("  POM: CV value = "));
    Console.println(data);

}

// --------------------------------------------
//  Channel 2 dispatch -- RCN-217 Table 6
// --------------------------------------------
static void _print_ch2(uint16_t address, const dcc_railcom_datagram_t *datagram) {

    uint8_t data0 = (datagram->count > 0) ? datagram->data[0] : 0;

    switch (datagram->datagram_id) {
        case DCC_RAILCOM_ID_POM:
            _print_pom(address, data0);
            return;
        case DCC_RAILCOM_ID_ADR1_HIGH:
            _print_adr1(address, data0);
            return;
        case DCC_RAILCOM_ID_ADR2_LOW:
            _print_adr2(address, data0);
            return;
        case DCC_RAILCOM_ID_EXT:
            if (_verbose) {
                Console.println(F("  EXT (extended/location info, 18-bit) -- payload decode not implemented"));
            }
            return;
        case DCC_RAILCOM_ID_DYN:
            if (_verbose) {
                Console.println(F("  DYN (dynamic data) -- payload decode not implemented"));
            }
            return;
        case DCC_RAILCOM_ID_XPOM_8:
        case DCC_RAILCOM_ID_XPOM_9:
        case DCC_RAILCOM_ID_XPOM_10:
        case DCC_RAILCOM_ID_XPOM_11:
            if (_verbose) {
                Console.println(F("  XPOM -- payload decode not implemented"));
            }
            return;
        case DCC_RAILCOM_ID_CV_AUTO:
            if (_verbose) {
                Console.println(F("  CV auto-transfer -- payload decode not implemented"));
            }
            return;
        case DCC_RAILCOM_ID_TIME:
            if (_verbose) {
                Console.println(F("  Time datagram -- payload decode not implemented"));
            }
            return;
        case DCC_RAILCOM_ID_LOGON_ENABLE:
            if (_verbose) {
                Console.println(F("  Logon Enable -- payload decode not implemented"));
            }
            return;
        default:
            if (_verbose) {
                Console.print(F("  reserved/undefined for Channel 2 (id="));
                Console.print(datagram->datagram_id);
                Console.println(F(")"));
            }
            return;
    }

}

void RailcomDatagramDecoder_print(uint16_t address, uint8_t channel, const dcc_railcom_datagram_t *datagram) {

    if (datagram->result != DCC_RAILCOM_RESULT_OK) {
        return;   // ACK/NACK or a decode error: nothing to interpret
    }

    if (channel == DCC_RAILCOM_CH1) {
        _print_ch1(address, datagram);
    } else {
        _print_ch2(address, datagram);
    }

}

void RailcomDatagramDecoder_print_read_set(uint16_t address) {

    _address_state_t *entry = NULL;
    for (uint8_t i = 0; i < _ADDRESS_STATE_CACHE_SIZE; i++) {
        if (_address_state_cache[i].address == address) {
            entry = &_address_state_cache[i];
            break;
        }
    }

    Console.print(F("RailCom read set for address "));
    Console.print(address);
    Console.println(F(":"));

    if (entry == NULL) {
        Console.println(F("  nothing received yet"));
        return;
    }

    if (entry->has_confirmed_address) {
        Console.print(F("  confirmed address: "));
        Console.println(entry->confirmed_address);
    } else {
        Console.println(F("  confirmed address: not yet seen (need a matching ADR1+ADR2 pair)"));
    }

    if (entry->has_info1) {
        _print_info1(address, entry->info1_raw);
    } else {
        Console.println(F("  info1: not yet seen"));
    }

    if (entry->has_pom) {
        Console.print(F("  last POM CV value: "));
        Console.println(entry->pom_value);
    } else {
        Console.println(F("  POM: not yet seen"));
    }

}

void RailcomDatagramDecoder_set_verbose(bool enabled) {

    _verbose = enabled;

}

bool RailcomDatagramDecoder_get_verbose(void) {

    return _verbose;

}

void RailcomDatagramDecoder_clear_pom(uint16_t address) {

    for (uint8_t i = 0; i < _ADDRESS_STATE_CACHE_SIZE; i++) {
        if (_address_state_cache[i].address == address) {
            _address_state_cache[i].has_pom = false;
            return;
        }
    }

}

#endif /* DCC_COMPILE_RAILCOM */
