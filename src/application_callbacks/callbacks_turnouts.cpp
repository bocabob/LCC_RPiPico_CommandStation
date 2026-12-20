/*
 * callbacks_turnouts.cpp -- the LCC side of the Turnouts page. See callbacks_turnouts.h.
 *
 * Not vendored; CommandStation's own application code.
 */

#include "callbacks_turnouts.h"
#include "../console_out.h"

#include "Arduino.h"

#include "../openlcb/openlcb_application.h"
#include "../openlcb/openlcb_defines.h"     // RUNSTATE_RUN
#include "../jmri/jmri_turnouts.h"
#include "callbacks_accy_map.h"   // the station's own consumers hear its reports (Phase 19b)

static openlcb_node_t *_node = NULL;

// Events waiting to be sent, oldest first.
static event_id_t _queue[TURNOUT_QUEUE];
static uint8_t _queued = 0;

void CallbacksTurnouts_initialize(openlcb_node_t *command_station_node) {

    _node = command_station_node;
}

// The turnout (if any) this event belongs to takes the state it means.
static void _apply(event_id_t event_id) {

    uint16_t index;
    bool thrown;

    if (JmriTurnouts_find_event(event_id, &index, &thrown)) {

        JmriTurnouts_set_state(index, thrown ? JMRI_TURNOUT_THROWN : JMRI_TURNOUT_CLOSED);

    }
}

void CallbacksTurnouts_on_pc_event_report(openlcb_node_t *openlcb_node, event_id_t *event_id) {

    if (openlcb_node == _node && event_id) {

        _apply(*event_id);

    }
}

bool CallbacksTurnouts_command(uint16_t index, bool thrown) {

    const jmri_turnout_t *t = JmriTurnouts_get(index);

    if (!t || _queued >= TURNOUT_QUEUE) {

        return false;

    }

    _queue[_queued++] = thrown ? t->thrown_event : t->closed_event;

    return true;
}

void CallbacksTurnouts_run(void) {

    // A PCER needs the node's alias: not before it has logged in.
    if (_queued == 0 || !_node || _node->state.run_state != RUNSTATE_RUN) {

        return;

    }

    if (!OpenLcbApplication_send_event_pc_report(_node, _queue[0])) {

        return;   // transmit buffer busy: try again next loop

    }

    // This station never hears its own report: its turnout list, its DCC gateway and its
    // Accessory Map are told here, as every other node is told by the report (Phase 19b).
    CallbacksAccyMap_own_report(_queue[0], -1);

    for (uint8_t i = 1; i < _queued; i++) {

        _queue[i - 1] = _queue[i];

    }

    _queued--;
}
