/*
 * jmri_roster.h -- JMRI's roster, as a table in RAM (Phase 15).
 *
 * The station keeps no roster of its own (the user, 2026-09-26): this is a copy of JMRI's, read
 * after each boot, never stored, so it is as recent as the last boot. Without JMRI it is empty
 * and the throttle screen works by address as before.
 *
 * The table knows nothing about how its entries arrive. Today jmri_link.* fills it from JMRI's
 * JSON server over WiFi (Pico 2 W build); a future "JMRI serves the roster over LCC" path could
 * fill it the same way on either build. jmri_roster_json_* turns JMRI's JSON roster (the
 * /json/roster reply: an array of {"type":"rosterEntry","data":{...}}) into entries, fed byte by
 * byte, so it serves any transport that carries that JSON.
 *
 * Per locomotive: the roster name, the DCC address and whether it is long, and for F0-F28 a label
 * and whether the function is momentary (JMRI's "lockable" false). About 470 bytes each, allocated
 * as they arrive, at most JMRI_ROSTER_MAX.
 *
 * Core 0 only.
 *
 * Not vendored; CommandStation's own code.
 */

#ifndef __JMRI_ROSTER__
#define __JMRI_ROSTER__

#include <stdbool.h>
#include <stdint.h>

#define JMRI_ROSTER_MAX          100
#define JMRI_ROSTER_NAME_LEN     32     // JMRI roster id, cut to 31 characters
#define JMRI_ROSTER_FUNCTIONS    29     // F0-F28, as the throttle screen
#define JMRI_ROSTER_LABEL_LEN    13     // a function label, cut to 12 characters

typedef struct {

    char name[JMRI_ROSTER_NAME_LEN];
    uint16_t address;
    bool is_long;
    uint32_t has_label;                                        // bit n: F<n> has a label
    uint32_t momentary;                                        // bit n: F<n> is momentary
    char label[JMRI_ROSTER_FUNCTIONS][JMRI_ROSTER_LABEL_LEN];

} jmri_roster_entry_t;

// ---- The table -----------------------------------------------------------------------------

void JmriRoster_clear(void);

// Adds a copy of entry; false when the table is full or out of memory. An entry with the same
// address and long/short replaces the older one.
bool JmriRoster_add(const jmri_roster_entry_t *entry);

uint16_t JmriRoster_count(void);
const jmri_roster_entry_t *JmriRoster_get(uint16_t index);                  // NULL past the end
const jmri_roster_entry_t *JmriRoster_find(uint16_t address, bool is_long); // NULL if not listed

// Changes whenever the table does (cleared, an entry added, loaded): a screen that drew from the
// table redraws when this moves. Never hold a jmri_roster_entry_t pointer across loop passes --
// a reload frees the entries; look the locomotive up again instead.
uint32_t JmriRoster_generation(void);

// When the table was last filled (millis(); 0 = never) and from where, for the console.
void JmriRoster_set_loaded(const char *source);
uint32_t JmriRoster_loaded_ms(void);
const char *JmriRoster_source(void);

// Serial console `roster`: every entry, or one address in full.
void JmriRoster_print(void);
void JmriRoster_print_entry(const jmri_roster_entry_t *entry);

// ---- JMRI's JSON roster --------------------------------------------------------------------

// Starts reading a /json/roster reply into the table (which it clears).
void JmriRoster_json_begin(void);

// One byte of the reply body. False once the JSON is not what was expected.
bool JmriRoster_json_feed(char c);

// The reply has ended: true if it was a complete JSON document. The entries read are in the
// table either way.
bool JmriRoster_json_end(void);

// Serial console `roster test`: reads a built-in sample in JMRI's format into the table.
void JmriRoster_self_test(void);

#endif /* __JMRI_ROSTER__ */
