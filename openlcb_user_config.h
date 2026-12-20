/** @file openlcb_user_config.h
 *  @brief User-editable project configuration for OpenLcbCLib
 *
 *  REQUIRED: Copy this file to your project's include path and edit.
 *    Arduino:     place next to your .ino file (sketch dir is on include path)
 *
 *  ALL values in this file are MANDATORY. The library will not compile if
 *  any are missing. Edit the values to match your project's requirements.
 *
 *  Phase 4 step 2 (2026-09-19): adapted from OpenLcbCLib's own BasicNode
 *  example, not LCC_RPiPico_Turntable's (Turntable's is tuned for its own
 *  application -- fast clock consumer, door/track producer events -- none
 *  of which apply here). Using BasicNode's own documented "Standard
 *  configurable node" recipe: events + datagrams + memory configuration.
 *  Phase 4 step 3 (2026-09-19) turned on OPENLCB_COMPILE_TRAIN and
 *  _TRAIN_SEARCH and raised USER_DEFINED_NODE_BUFFER_DEPTH below -- see
 *  src/application_callbacks/callbacks_train.* for the actual DCC bridge.
 */

#ifndef __OPENLCB_USER_CONFIG__
#define __OPENLCB_USER_CONFIG__

// =============================================================================
// Feature Flags -- uncomment to enable optional protocols
// =============================================================================

 #define OPENLCB_COMPILE_EVENTS
 #define OPENLCB_COMPILE_DATAGRAMS
 #define OPENLCB_COMPILE_MEMORY_CONFIGURATION
 #define OPENLCB_COMPILE_FIRMWARE             // Phase 9 (2026-09-22): firmware upgrade over LCC, ported from LCC_RPiPico_Turntable
 #define OPENLCB_COMPILE_BROADCAST_TIME     // 2026-10-02: the fast clock on the Status page (callbacks_clock.h)
 #define OPENLCB_COMPILE_TRAIN                // Phase 4 step 3 (2026-09-19)
 #define OPENLCB_COMPILE_TRAIN_SEARCH         // Phase 4 step 3 (2026-09-19)
 #define OPENLCB_COMPILE_DCC_DETECTOR         // Phase 4 step 4a (2026-09-20): RailCom presence -> DCC Detection events
 #define OPENLCB_COMPILE_DCC_CV               // Phase 4 step 4b (2026-09-20): Memory Config space 0xF8 (CV access for JMRI's programmer), deferred replies -- upstream since 2026-09-24 (our proposal, OpenLcbCLib issue #11)

// =============================================================================
// Transport -- since the 2026-09-25 re-vendor the library asks for one explicitly
// =============================================================================

 #define OPENLCB_COMPILE_CAN
// #define OPENLCB_COMPILE_TCP                // Phase 14 (LCC hub over WiFi) will need this

// =============================================================================
// Debug -- uncomment to print feature summary during compilation
// =============================================================================

// #define OPENLCB_COMPILE_VERBOSE

// =============================================================================
// Core Message Buffer Pool
// =============================================================================
// The library uses a pool of message buffers of different sizes.  Tune these
// for your platform's available RAM.  The total number of buffers is the sum
// of all four types.  On 8-bit processors the total must not exceed 126.
//
//   BASIC    (16 bytes each)  -- most OpenLCB messages fit in this size
//   DATAGRAM (72 bytes each)  -- datagram protocol messages
//   SNIP     (256 bytes each) -- SNIP replies and Events with Payload
//   STREAM   (USER_DEFINED_STREAM_BUFFER_LEN bytes each) -- stream data transfer

#define USER_DEFINED_BASIC_BUFFER_DEPTH              32     // must be >= 1; enforced by compiler
#define USER_DEFINED_DATAGRAM_BUFFER_DEPTH           4      // must be >= 1; enforced by compiler
#define USER_DEFINED_SNIP_BUFFER_DEPTH               4      // must be >= 1; enforced by compiler
#define USER_DEFINED_STREAM_BUFFER_DEPTH             1      // must be >= 1; enforced by compiler

// =============================================================================
// Stream Transport (requires OPENLCB_COMPILE_STREAM)
// =============================================================================
#define USER_DEFINED_STREAM_BUFFER_LEN               256    // ignored and overridden to 1 if OPENLCB_COMPILE_STREAM is not defined
#define USER_DEFINED_MAX_CONCURRENT_ACTIVE_STREAMS   1      // must be >= 1; enforced by compiler

// =============================================================================
// Virtual Node Allocation
// =============================================================================
// How many virtual nodes this device can host: 1 for the command station
// itself, plus one per simultaneously-active train -- matches
// USER_DEFINED_TRAIN_NODE_COUNT below. Raise both together if more trains
// need to run at once.
//
// Phase 6 (2026-09-22): raised 5 -> 33 (32 trains) at the user's request, after
// checking what it actually costs. Measured from the built ELF (arm-none-eabi-nm):
// one openlcb_node_t is ~432 bytes, one train_state_t (openlcb_application_train.c)
// is ~216 bytes, so 32 trains cost roughly 32 * 648 = ~21 KB -- against 512 KB of
// SRAM (27 KB used at 4 trains), RAM was never the limit. The real one is DCC
// refresh bandwidth: the scheduler's auto-refresh round-robin (dcc_scheduler.c)
// gives every active slot an equal turn regardless of whether its locomotive is
// moving or parked, so more trains means a longer wait between updates for
// whichever ones ARE moving. 32 slots is still only ~190 ms per full round at the
// scheduler's current pace -- responsive -- which is why 32 was chosen over
// literally matching a commercial station's much larger roster figure (that
// figure almost certainly is not 32-260 locomotives all under continuous
// round-robin refresh at once; see the refresh pacing in dcc_scheduler.c --
// DCC_REFRESH_* in dcc_defines.h, upstream OpenDccCLib #9/#10 -- which stops
// treating a long-idle locomotive equally with an actively-changing one, for the
// piece that actually lets a larger pool scale).
// CSCFG_MAX_ACTIVE_LOCOMOTIVES_MAX (config_mem_layout.h) must equal this --
// config_mem_helper.cpp static_asserts it -- since that CDI setting is a runtime
// ceiling BELOW this compiled one (CallbacksTrain_apply_max_active), not a way to
// raise it past what is actually built.
#define USER_DEFINED_NODE_BUFFER_DEPTH               33     // must be >= 1; enforced by compiler

// =============================================================================
// Events (requires OPENLCB_COMPILE_EVENTS)
// =============================================================================
#define USER_DEFINED_PRODUCER_COUNT                  8      // must be >= 1; enforced by compiler
#define USER_DEFINED_PRODUCER_RANGE_COUNT            2      // must be >= 1; enforced by compiler. The fast clock 2 (2026-10-02). RailCom presence had 2 until 2026-12-07: callbacks_presence.cpp answers for its range itself
#define USER_DEFINED_CONSUMER_COUNT                  8      // must be >= 1; enforced by compiler
#define USER_DEFINED_CONSUMER_RANGE_COUNT            5      // must be >= 1; enforced by compiler. DCC gateway 2 + its extended accessories 1 (2026-10-10) + the fast clock 2 (2026-10-02)

// =============================================================================
// Train Protocol (requires OPENLCB_COMPILE_TRAIN)
// =============================================================================
// TRAIN_NODE_COUNT is how many locomotives can have a train node created for
// them THIS BOOT SESSION -- matches USER_DEFINED_NODE_BUFFER_DEPTH above (1
// command station + this many trains). Raise both together if more are needed;
// see the comment above NODE_BUFFER_DEPTH for the RAM/bandwidth reasoning
// behind 32. A created train node is never freed (the underlying library has
// no delete), so this is really "how many DISTINCT locomotives can this
// firmware ever address between one boot and the next", not "how many can be
// controlled at the same instant" -- releasing a throttle does not give its
// slot back. dcc_user_config.h's USER_DEFINED_DCC_SCHEDULER_SLOT_COUNT must
// stay at least 6x this (a train can hold up to 6 auto-refresh slots: speed +
// five function groups) -- config_mem_helper.cpp does not check that one
// automatically, there being no CDI number to check it against.
// MAX_LISTENERS_PER_TRAIN/MAX_TRAIN_FUNCTIONS are still BasicNode's own
// generic defaults, not tuned for anything specific to this project yet.

#define USER_DEFINED_TRAIN_NODE_COUNT                32     // must be >= 1; enforced by compiler
#define USER_DEFINED_MAX_LISTENERS_PER_TRAIN         6      // must be >= 1; enforced by compiler
#define USER_DEFINED_MAX_TRAIN_FUNCTIONS             29     // must be >= 1; enforced by compiler

// =============================================================================
// Listener Alias Verification (requires OPENLCB_COMPILE_TRAIN)
// =============================================================================
#define USER_DEFINED_LISTENER_PROBE_TICK_INTERVAL    1
#define USER_DEFINED_LISTENER_PROBE_INTERVAL_TICKS   250
#define USER_DEFINED_LISTENER_VERIFY_TIMEOUT_TICKS   30

// =============================================================================
// Application-defined node parameters (forward-declared to avoid circular include)
// =============================================================================

#ifdef __cplusplus
extern "C" {
#endif

extern const struct node_parameters_TAG OpenLcbUserConfig_node_parameters;         // the command station node (has the CDI and config memory)
extern const struct node_parameters_TAG OpenLcbUserConfig_train_node_parameters;   // every locomotive's train node (neither) -- see openlcb_user_config.c

#ifdef __cplusplus
}
#endif

#endif /* __OPENLCB_USER_CONFIG__ */
