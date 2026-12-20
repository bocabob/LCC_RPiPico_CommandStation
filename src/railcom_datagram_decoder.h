// railcom_datagram_decoder.h
//
// Semantic interpretation of decoded RailCom datagrams, per RCN-217 (the
// "RailCom - DCC feedback protocol" spec, 21.07.2024 revision). The library
// (dcc_railcom_utilities.c / dcc_railcom_command_station.c) only extracts a
// raw datagram_id + data bytes from the 4/8-coded UART stream -- it does not
// know what any particular ID means. This file adds that layer, so the
// console can print e.g. "traveling=no" instead of just "id=3 data=0x53".
//
// Same-numbered IDs mean DIFFERENT things depending on the channel: RCN-217
// Table 5 defines a small ID set for Channel 1 (1=adr_high, 2=adr_low,
// 3=info1, 14/15=deprecated RailComPlus, everything else reserved), while
// Table 6 defines a larger, unrelated ID set for Channel 2 (0=pom, 1/2 same
// meaning as channel 1, 3=ext -- a different, 18-bit datagram, not info1 --
// 7=dyn, 8-11=xpom, 12=cv_auto, 14=time, ...). Decoding must dispatch on
// (channel, id) together, never id alone.

#ifndef __RAILCOM_DATAGRAM_DECODER__
#define __RAILCOM_DATAGRAM_DECODER__

#include "dcc/dcc_config.h"

#if defined(DCC_COMPILE_RAILCOM)

#include "dcc/dcc_types.h"

// Prints a human-readable interpretation of a decoded RailCom datagram to
// Serial (one or more lines, indented under the caller's own raw-hex line).
// Silently returns unless datagram->result is DCC_RAILCOM_RESULT_OK -- the caller's
// raw print already shows ACK/NACK and decode errors, there's nothing to interpret.
//
// IDs this project's own decoders/PDF-extract has actually confirmed against
// RCN-217 are fully decoded: Channel 1 ADR1/ADR2 (address reconstruction,
// Table 11) and Info1 (status bitfield, Table 12); Channel 2 POM (CV
// readback). Every other known-but-unimplemented ID (EXT, DYN, XPOM,
// CV_AUTO, TIME, LOGON_ENABLE) is named but its payload is not decoded --
// printed as "payload decode not implemented" alongside the raw hex, rather
// than guessing a bit layout that hasn't been checked against a real
// capture. IDs not listed for the given channel at all print as reserved/
// undefined for that channel, rather than being silently swallowed.
extern void RailcomDatagramDecoder_print(uint16_t address, uint8_t channel, const dcc_railcom_datagram_t *datagram);

// Prints the latest known RailCom-derived state for one address -- the
// confirmed address (once a matching ADR1+ADR2 pair has been seen), Info1's
// decoded status fields, and the last POM CV value -- to Serial, on demand
// (e.g. from a console command). Reads back whatever RailcomDatagramDecoder_
// print() has already cached; unlike that function, this does not consume a
// live datagram and triggers no new RailCom exchange.
extern void RailcomDatagramDecoder_print_read_set(uint16_t address);

// Enables/disables the live per-cutout Serial printing done by
// RailcomDatagramDecoder_print() above (both channels). Off by default:
// once Channel 1 decode is trusted, echoing a valid datagram to Serial on
// essentially every cutout (~every 8-9ms during ordinary loco traffic) is
// pure noise. The per-address cache backing RailcomDatagramDecoder_print_
// read_set() (rcread) and the POM value it reports are updated
// unconditionally regardless of this setting -- turning verbose off never
// affects their correctness, only whether the live stream is also echoed.
extern void RailcomDatagramDecoder_set_verbose(bool enabled);

// Returns the current verbose-printing state (see _set_verbose above).
extern bool RailcomDatagramDecoder_get_verbose(void);

// Clears the cached POM value for one address, if a cache entry already
// exists for it (does nothing otherwise -- never allocates a new slot).
// Intended to be called right before issuing a fresh POM request, so a
// subsequent rcread unambiguously reports "not yet seen" if THIS specific
// request never got a reply, instead of silently redisplaying a stale value
// left over from an earlier, unrelated POM call to the same address.
extern void RailcomDatagramDecoder_clear_pom(uint16_t address);

// The kind of address an ADR1+ADR2 pair reported (RCN-217 Table 11).
typedef enum {
    RAILCOM_ADDRESS_SHORT,     // "base" address, 1-127
    RAILCOM_ADDRESS_LONG,      // "extended" address, up to 10239
    RAILCOM_ADDRESS_CONSIST    // "multiple traction" address, 1-127
} railcom_address_kind_t;

// Called every time an ADR1+ADR2 pair reconstructs a full decoder address --
// i.e. "a decoder with this address is on the track and answering" (added
// 2026-09-20 for LCC presence reporting, see railcom_lcc_reporting.md).
// `commanded_address` is the address of the DCC packet whose cutout carried the
// reply (0 if that packet was not a plain locomotive address), so
// address != commanded_address means a decoder answered a packet meant for
// someone else. Runs on the caller's core, inside RailcomDatagramDecoder_print()
// -- Core 1's main loop in this firmware. Not called for an address of 0.
typedef void (*railcom_address_callback_t)(uint16_t address, railcom_address_kind_t kind, uint16_t commanded_address);

// Registers (or, with NULL, removes) the callback above.
extern void RailcomDatagramDecoder_set_address_callback(railcom_address_callback_t callback);

// Called every time a Channel 2 POM datagram (ID 0, RCN-217 Table 6) is decoded --
// the decoder's answer to a POM CV read/verify, carrying the CV's value (added
// 2026-09-20 for LCC CV access on train nodes, see callbacks_dcc_cv.h). `address`
// is the address of the DCC packet whose cutout carried the reply, i.e. the
// locomotive the POM packet was for. Runs on the caller's core, inside
// RailcomDatagramDecoder_print() -- Core 1's main loop in this firmware. Only a
// fully decoded, valid datagram gets here: a garbled reply, a bare ACK/NACK and
// silence are all invisible at this level.
typedef void (*railcom_pom_callback_t)(uint16_t address, uint8_t value);

// Registers (or, with NULL, removes) the callback above.
extern void RailcomDatagramDecoder_set_pom_callback(railcom_pom_callback_t callback);

#endif /* DCC_COMPILE_RAILCOM */

#endif /* __RAILCOM_DATAGRAM_DECODER__ */
