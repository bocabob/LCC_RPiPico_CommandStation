/*
 * callbacks_boosters.h -- the boosters on the layout, as this station sees and controls them (work_plan.md
 * Phase 16; the format is LCC_RPiPico_Common's BOOSTER_STATION_PROTOCOL.md, version 1; written 2026-11-13,
 * compiled, not run on hardware).
 *
 * Each booster (LCC_RPiPico_Booster) sends, in its own event space:
 *   - its status record, <booster node ID>.B0.00 with a 34-byte payload, at login, on every change and
 *     every 5 s (the protocol's §2);
 *   - JMRI's meter report, 01.02.<booster node ID> with three analog blocks: Track Current, Track
 *     Voltage, Supply Voltage (§5, the format in callbacks_meters.h).
 * The library calls on_pc_event_report_with_payload for every report with payload, consumed or not, once
 * per node of the pool: only the station node's copy is taken, so nothing is registered here.
 *
 * What this module keeps (Core 0, in RAM): a table of up to BOOSTERS_MAX boosters, filled from the
 * CDI's Boosters list at boot and by every new booster's first record. Each is:
 *   - present: a record within the last 15 s (three keep-alives);
 *   - lost: heard since boot, then nothing for 15 s;
 *   - missing: remembered, but not heard within 30 s of this station's login;
 *   - waiting: remembered, not heard yet, still inside those 30 s.
 * A lost or missing booster is asked for its status (.B0.04) at once, again 3 minutes later and once more
 * 3 minutes after that (the user's decision 5); then the station stops asking, and [Ask again] or the
 * console's `booster N ask` starts over. Each ask also sends a global Verify Node ID (the library's
 * addressed one needs the booster's alias, which a PC Event Report does not give us), so the page can
 * tell "on the bus but not reporting" from "not on the bus". A record ends the round.
 *
 * The station's controls (decision 3): .B0.01 on, .B0.02 off, .B0.03 reset a latched trip, .B0.04 send
 * status now, as PC Event Reports from the station node, retried while the library's pool is full. This
 * station's own main track is listed first on the Boosters page (decision 4), through callbacks_power's
 * district controls.
 *
 * The CDI's Boosters segment: Monitoring Off empties the table and ignores the records. The list fills
 * itself (ConfigMemHelper_booster_remember()).
 *
 * Any core may read CallbacksBoosters_any_on(): DCC reaches a booster's district, so accessory commands
 * and POM are worth sending with this station's own main track off (CallbacksPower_any_district_on()).
 *
 * Console (Core 1 -> Core 0): `boosters`, `booster <n> on|off|reset|ask` (0 is this station's main track),
 * `boosters forget`.
 *
 * Not vendored/protected; this is CommandStation's own application code.
 */

#ifndef __CALLBACKS_BOOSTERS__
#define __CALLBACKS_BOOSTERS__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../openlcb/openlcb_types.h"
#include "../config/config_mem_layout.h"   // CSCFG_BOOSTER_SLOTS

#define BOOSTERS_MAX              CSCFG_BOOSTER_SLOTS
#define BOOSTER_NAME_LEN          13          // the record's 12 bytes and a terminator
#define BOOSTER_NO_TEMP           ((int16_t)0x8000)
#define BOOSTER_NO_SECONDS        0xFFFFFFFFUL

// The record's states and reasons (the protocol's §2, §2.1).
#define BOOSTER_STATE_OFF         0
#define BOOSTER_STATE_ON          1
#define BOOSTER_STATE_TRIPPED     2
#define BOOSTER_STATE_NO_DCC      3

#define BOOSTER_FLAG_DCC          0x01        // valid DCC packets arriving
#define BOOSTER_FLAG_RAILCOM      0x02        // RailCom cutouts seen
#define BOOSTER_FLAG_NO_SENSOR    0x08        // the temperature sensor is not reading
#define BOOSTER_FLAG_FOLLOWS      0x10        // follows the layout's Emergency Off
#define BOOSTER_FLAG_TAKES_LAYOUT 0x20        // a trip there sends Emergency Off

typedef enum {

    BOOSTER_WAITING,      // remembered, not heard yet, inside the first 30 s
    BOOSTER_PRESENT,      // a record within 15 s
    BOOSTER_LOST,         // heard, then 15 s without one
    BOOSTER_MISSING       // remembered, not heard within 30 s of login

} booster_seen_t;

// What a row shows, for the page's colors (and the console's words).
typedef enum {

    BOOSTER_SHOW_ON,
    BOOSTER_SHOW_OFF,
    BOOSTER_SHOW_TRIPPED,
    BOOSTER_SHOW_NO_DCC,
    BOOSTER_SHOW_UNHEARD  // waiting, lost or missing

} booster_show_t;

typedef enum {

    BOOSTER_CMD_ON    = 1,   // the event's last byte, .B0.01
    BOOSTER_CMD_OFF   = 2,
    BOOSTER_CMD_RESET = 3,
    BOOSTER_CMD_ASK   = 4

} booster_cmd_t;

typedef struct {

    uint64_t node_id;
    char name[BOOSTER_NAME_LEN];   // the record's, else the remembered one
    booster_seen_t seen;
    bool remembered;

    // The last record (have_record: one since boot), as of heard_ms.
    bool have_record;
    uint32_t heard_ms;
    uint8_t state;
    uint8_t reason;
    uint8_t flags;
    uint8_t last_trip_reason;      // 0: none since boot
    uint16_t last_trip_ma;
    uint16_t last_trip_s;          // 65535: none, or longer ago
    uint16_t trips;
    uint32_t uptime_s;
    uint32_t on_s;                 // BOOSTER_NO_SECONDS while off
    int16_t temp_dc;               // tenths of a degree C; BOOSTER_NO_TEMP with no reading

    // The last meter report (have_meters: one since boot).
    bool have_meters;
    uint32_t meters_ms;
    uint32_t current_ma;
    uint16_t track_dv;
    uint16_t supply_dv;

    // Asking (lost or missing).
    uint8_t asks;                  // sent in this round, 0..3
    uint32_t round_ms;             // when this round's first ask went
    uint32_t asked_ms;             // the last one
    uint32_t on_bus_ms;            // a Verified Node ID from it; 0: none since boot

} booster_info_t;

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    // Core 0, in setup(), once the station node exists.
    extern void CallbacksBoosters_initialize(openlcb_node_t *station_node);

    // Core 0 (config_mem_helper): the Boosters segment changed, or was loaded; read on the next pass.
    extern void CallbacksBoosters_config_changed(void);

    // Core 0: openlcb_config_t's on_pc_event_report_with_payload (every PCER with payload, every node).
    extern void CallbacksBoosters_on_pc_event_report_with_payload(openlcb_node_t *openlcb_node, event_id_t *event_id, uint16_t count, event_payload_t *payload);

    // Core 0: openlcb_config_t's on_verified_node_id.
    extern void CallbacksBoosters_on_verified_node_id(openlcb_node_t *openlcb_node, source_info_t *source);

    // Core 0, every loop(): ages the table, asks, sends the controls, carries out the console's requests.
    extern void CallbacksBoosters_run(void);

    // Core 0 (the page). How many boosters the table holds, and a copy of one (false past the end).
    extern uint8_t CallbacksBoosters_count(void);
    extern bool CallbacksBoosters_get(uint8_t index, booster_info_t *out);

    // Core 0 (the page). A control for booster `index` of the table. False if there is none.
    extern bool CallbacksBoosters_command(uint8_t index, booster_cmd_t cmd);

    // Core 0. A row's words: its state (short), and two lines of detail. What it shows, for its color.
    extern booster_show_t CallbacksBoosters_describe(const booster_info_t *b, char *state, size_t state_len,
                                                     char *line1, size_t line1_len, char *line2, size_t line2_len);

    // Core 0. The same for this station's own main track (the page's first row).
    extern booster_show_t CallbacksBoosters_describe_station(char *state, size_t state_len,
                                                             char *line1, size_t line1_len, char *line2, size_t line2_len);

    // Core 0 (the Status page). One line: "3 boosters: 2 on, 1 tripped (Yard, short, 12 s ago)".
    extern void CallbacksBoosters_synopsis(char *buf, size_t len);

    // Any core: a present booster reports itself on.
    extern bool CallbacksBoosters_any_on(void);

    // Core 1 (the console) -> Core 0. n: 0 this station's main track, 1..BOOSTERS_MAX as `boosters` lists.
    extern void CallbacksBoosters_request(uint8_t n, booster_cmd_t cmd);
    extern void CallbacksBoosters_request_print(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_BOOSTERS__ */
