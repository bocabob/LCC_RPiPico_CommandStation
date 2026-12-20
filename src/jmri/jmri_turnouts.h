/*
 * jmri_turnouts.h -- JMRI's LCC turnouts, as a table in RAM (Phase 15c).
 *
 * Like jmri_roster.h: a copy of JMRI's turnout table, read after each boot, never stored, and the
 * table knows nothing about how its entries arrive (jmri_link.* reads them over WiFi).
 *
 * Only LCC turnouts are kept: a JMRI system name "M[n]T<thrown>;<closed>" whose two parts are
 * numeric event IDs -- dotted bytes, with or without leading zeros ("02.01.57.00.02.C1.00.36",
 * "2.1.57.0.2.C1.0.36"), or 16 hex digits (optionally "x"-prefixed). JMRI's own help: "A Turnout is
 * defined by two Events: The one that it produces for THROWN and the one that it produces for
 * CLOSED respectively" (help/en/html/hardware/openlcb/Names.shtml, JMRI 5.17). A turnout JMRI marks
 * "inverted" has the two swapped here, so THROWN always means what JMRI shows as thrown. Turnouts
 * of other systems, and LCC turnouts written with named events ("EvtA;EvtB", which only JMRI's
 * event table can resolve), are counted and left out.
 *
 * The state starts as JMRI reported it and then follows the LCC events (callbacks_turnouts.h).
 *
 * Sorted by name once a read ends (the user, 2026-09-27): case-insensitive, and a run of digits
 * compares by its value, so "Turnout 9" comes before "Turnout 10".
 *
 * Core 0 only. Not vendored; CommandStation's own code.
 */

#ifndef __JMRI_TURNOUTS__
#define __JMRI_TURNOUTS__

#include <stdbool.h>
#include <stdint.h>

#define JMRI_TURNOUTS_MAX        200
#define JMRI_TURNOUT_NAME_LEN    32

// JMRI's turnout states (jmri/server/json/turnout/turnout-server.json)
#define JMRI_TURNOUT_UNKNOWN       0
#define JMRI_TURNOUT_CLOSED        2
#define JMRI_TURNOUT_THROWN        4
#define JMRI_TURNOUT_INCONSISTENT  8

typedef struct {

    char name[JMRI_TURNOUT_NAME_LEN];     // JMRI's user name, or its system name if it has none
    uint64_t thrown_event;
    uint64_t closed_event;
    uint8_t state;                        // JMRI_TURNOUT_*

} jmri_turnout_t;

void JmriTurnouts_clear(void);
bool JmriTurnouts_add(const jmri_turnout_t *turnout);   // false when full or out of memory

uint16_t JmriTurnouts_count(void);
const jmri_turnout_t *JmriTurnouts_get(uint16_t index);  // NULL past the end; never kept across passes

// The turnout one of whose two events this is, and which: true if it is the THROWN event.
bool JmriTurnouts_find_event(uint64_t event_id, uint16_t *index, bool *thrown);

void JmriTurnouts_set_state(uint16_t index, uint8_t state);

// Changes when the list does (cleared, added, loaded) -- not when a state changes.
uint32_t JmriTurnouts_generation(void);

void JmriTurnouts_set_loaded(const char *source);
uint32_t JmriTurnouts_loaded_ms(void);

// How many of JMRI's turnouts the last read left out (not LCC, or LCC with named events): tells an
// empty JMRI table from one with no usable turnouts.
uint16_t JmriTurnouts_left_out(void);

// Serial console `turnouts`.
void JmriTurnouts_print(void);

// JMRI's /json/turnouts reply, fed byte by byte (as jmri_roster.h's JSON functions).
void JmriTurnouts_json_begin(void);
bool JmriTurnouts_json_feed(char c);
bool JmriTurnouts_json_end(void);

// Serial console `turnouts test`: reads a built-in sample in JMRI's format into the table.
void JmriTurnouts_self_test(void);

// "02.01.57.00.02.C1.00.36" or "0201570002C10036" -> the event ID; false if it is not one.
bool JmriTurnouts_parse_event(const char *text, uint64_t *event_id);

#endif /* __JMRI_TURNOUTS__ */
