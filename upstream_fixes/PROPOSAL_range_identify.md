# Proposal — let the application answer Identify Producers/Consumers inside its ranges

**Drafted 2026-12-07, posted the same day as
[issue #34](https://github.com/JimKueneman/OpenLcbCLib/issues/34).** Everything below the `---` is the
text as posted. The heading and these notes are for us.
- **Why an issue, not a pull request:** it is a new hook, not a fix.
- **No patch yet.** The rule for a feature is to raise it with Jim before writing much (as with L1,
  `PROPOSAL_dcc_cv_space.md`).
- **No ledger ID:** no local change was made. Our two nodes work around the gap in their own code. The
  ledger lists it under "Proposed, no local change" in [README_openlcb.md](README_openlcb.md).

Where things stood when it was posted (2026-12-07):

1. **PR 196** (openlcb/documents#196) was open, approved by Bob Jacobsen, not merged.
2. **Our nodes:** the workaround was written and compiled, not run (the Booster's `int_v1_bringup.md`
   C8 and this repo's `work_plan.md`, "RailCom Detector: answering Identify Producers"), so the text
   does not say it runs.
3. **Upstream** `master` was `76957356` (2026-10-24, the merge of #33). Since `54cb7a87`, the vendored
   copy here, it changes only `.github/workflows/wasm.yml`, so the code the proposal describes is the
   same. The fork clone (`C:\GdriveBG\Arduino\OpenLcbCLib`) fetched `upstream` that day; fetch again
   before branching for a patch.
4. **Posted** from your GitHub account, as #11 was.

**Title:** Proposal: let the application answer Identify Producers/Consumers for events inside its ranges

---

## What

Add an optional hook for an Identify Producers (and the same for Identify Consumers) whose event is
not in the node's event list but falls in one of its registered ranges. Today
`ProtocolEventTransport_handle_producer_identify()` answers every such query with Producer Identified
Unknown, echoing the queried event, and the application has no way to answer differently.

## Why

Some nodes produce a range in which they know the state of every event, and a draft Working Note now
asks them to report it. Balazs's
[openlcb/documents#196](https://github.com/openlcb/documents/pull/196) (approved by Bob Jacobsen, not merged yet)
adds Identify Producers rules to the DCC Detector Working Note.

A detector produces the 64k range `<detector ID>.<2-bit status | 14-bit DCC address>`. For an event in
it, the detector answers:
- **Valid or Invalid** by whether that locomotive is in the block.
- **Unknown** for the West/East events, if it cannot tell orientation.
- For **`<detector ID>.00.00`**, in this order:
  1. a Producer Identified Valid for every locomotive in the block;
  2. the answer for `.00.00` itself;
  3. a Producer Range Identified for the range.

  That is how a consumer that starts late (JMRI, for one) learns what is already in the block.

With the library as it is, a node can do this only by not registering the range at all and handling it
itself:
- reading Identify Producers and Identify Events off the transport, before the library sees them (on
  CAN, from the `on_rx` callback);
- announcing its range at login and to every Identify Events.

Our command station and booster (RP2350, OpenLcbCLib) do exactly that today. With a hook they could
register the range normally and leave the announcements to the library, on any transport.

## Proposed API

Two optional hooks in `openlcb_config_t`, passed on to `interface_openlcb_protocol_event_transport_t`:

```c
bool (*on_producer_identify_in_range)(openlcb_node_t *openlcb_node, event_id_t *event_id, event_status_enum *status);
bool (*on_consumer_identify_in_range)(openlcb_node_t *openlcb_node, event_id_t *event_id, event_status_enum *status);
```

- **When it is called:** only for an event that is in one of the node's registered ranges and not in its
  event list. An event in the list is answered from the list, as now.
- **Return true** and the library replies as it does now, but with the state the application set.
  `*status` arrives as `EVENT_STATUS_UNKNOWN`; the application may set `_SET` or `_CLEAR`, and the reply
  is Identified Valid, Invalid or Unknown to match.
- **Return false** and the library sends nothing for that node. The application answers itself, later and
  from its own loop, with as many messages as it needs, in its own order, for example through
  `OpenLcbApplication_send_event_with_mti()`. The detector's `.00.00` answer needs this: several messages,
  with the range last.
- **No hook:** exactly today's behaviour.

The producer side, in `ProtocolEventTransport_handle_producer_identify()`:

```c
    } else if (OpenLcbUtilities_is_event_id_in_producer_ranges(statemachine_info->openlcb_node, target_event_id)) {

        event_status_enum status = EVENT_STATUS_UNKNOWN;

        if (_interface->on_producer_identify_in_range &&
                !_interface->on_producer_identify_in_range(statemachine_info->openlcb_node, &target_event_id, &status)) {

            statemachine_info->outgoing_msg_info.valid = false;   // the application answers it itself
            return;

        }

        OpenLcbUtilities_load_openlcb_message(
                statemachine_info->outgoing_msg_info.msg_ptr,
                statemachine_info->openlcb_node->alias,
                statemachine_info->openlcb_node->id,
                statemachine_info->incoming_msg_info.msg_ptr->source_alias,
                statemachine_info->incoming_msg_info.msg_ptr->source_id,
                _producer_identified_mti(status));

        OpenLcbUtilities_copy_event_id_to_openlcb_payload(statemachine_info->outgoing_msg_info.msg_ptr, target_event_id);

        statemachine_info->outgoing_msg_info.valid = true;

    }
```

`_producer_identified_mti()` is the switch that `ProtocolEventTransport_extract_producer_event_status_mti()`
already has, taking a status instead of an index into the list. The consumer side is the same change in
`ProtocolEventTransport_handle_consumer_identify()`.

## Change

Small and additive:
- the two fields in `openlcb_config_t` and the event transport interface, and their wiring in
  `openlcb_config.c`;
- the two branches above.

With the hooks left NULL nothing changes. There is no patch yet. If the shape suits you, I'll make it on a
branch of my fork, add GoogleTest cases in the style of the existing `protocol_event_transport_Test.cxx`,
and move our two nodes onto it.

## Questions

1. **Shape.** One hook with an out-parameter and a "don't reply" return, or two hooks: one that gives the
   status, and one that says "the application answers this"?
2. **The consumer side.** We need only the producer side. I added the consumer one for symmetry. Keep it,
   or leave it until someone needs it?
3. **Names.**

## Also noticed (no patch)

- `protocol_event_transport.h`'s comments on `ProtocolEventTransport_handle_producer_identify()` and
  `..._consumer_identify()` say there is no response if the event is not in the node's producer (or
  consumer) list. Since the range branch was added, an event in a registered range gets an Unknown reply.
  The `.c` notes ("If event not produced by this node, no response is generated") still fit.
