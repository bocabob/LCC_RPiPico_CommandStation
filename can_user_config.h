/** @file can_user_config.h
 *  @brief User-editable CAN bus driver configuration for OpenLcbCLib
 *
 *  REQUIRED to exist somewhere on the include path -- can_types.h #errors if
 *  it can't find this file at all (searched via __has_include at several
 *  relative-path depths). "OPTIONAL" below refers to the VALUES inside it:
 *  every #define has a library default via #ifndef, so an empty file (just
 *  the include guard) would compile fine -- but the file itself still has to
 *  exist. Learned this the hard way (2026-09-19): assumed the file could be
 *  skipped entirely on the strength of this same comment, which doesn't
 *  actually hold given the #error mentioned above.
 *
 *  OPTIONAL (values only, not the file): if this file is present but empty
 *  of overrides, the CAN driver will use built-in defaults. Edit the value
 *  below to override it.
 *
 *  All values use #ifndef guards in can_types.h so defining them here (or
 *  via -D compiler flags) takes priority over the library defaults.
 */

#ifndef __CAN_USER_CONFIG__
#define __CAN_USER_CONFIG__

// =============================================================================
// CAN Message Buffer Pool
// =============================================================================
// Number of raw CAN message buffers in the driver pool.  Each buffer holds one
// CAN 2.0 frame (8 data bytes + header).  Tune for your platform's available
// RAM and expected bus traffic.
//
// Maximum value is 254 (0xFE).

#define USER_DEFINED_CAN_MSG_BUFFER_DEPTH            20     // must be >= 1; enforced by compiler

#endif /* __CAN_USER_CONFIG__ */
