/*
 * Revision counter for LCC_NODE_STANDARD.md, in LCC_RPiPico_Common.
 * Bump both the int and string macro by one for every row added to the
 * standard's §13 changelog -- the two are meant to stay 1:1.
 *
 * Each project's .snip.software_version composes this with its own patch
 * number: LCC_NODE_STANDARD_REVISION_STR ".<patch>" -- see §7.3.
 *
 * This is CommandStation's own copy, per the established per-repo convention
 * (each node keeps a local copy, kept in sync by hand -- see
 * board_configs/BoardPins_Node_v30.h's own header comment for the same
 * pattern). Copied at Rev 20, 2026-09-19, when this project first needed it
 * (Phase 4 step 2, OpenLcbCLib bring-up). Keep in sync by hand going forward;
 * there is no shared/imported copy.
 */
#ifndef LCC_NODE_STANDARD_VERSION_H
#define LCC_NODE_STANDARD_VERSION_H

#define LCC_NODE_STANDARD_REVISION      20
#define LCC_NODE_STANDARD_REVISION_STR  "20"

#endif
