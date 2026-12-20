/*
 * callbacks_dcc_cv_stub.h -- BENCH STUB for LCC Memory Configuration space 0xF8
 * (DCC CV access), for LCC_RPiPico_CommandStation (Phase 4 step 4b, 2026-09-20).
 *
 * ############################################################################
 * #  THIS IS NOT REAL CV ACCESS.  No decoder is read, no decoder is written, #
 * #  nothing goes onto the track.  Every value JMRI sees from it is FAKE.    #
 * #  It exists only to exercise the library's deferred-reply path (4b) from  #
 * #  JMRI. It is OFF by default since step 4d and is deleted once the 4b     #
 * #  bench test has been done.                                               #
 * ############################################################################
 *
 * SCOPE SINCE STEP 4d (2026-09-20): both kinds of 0xF8 request are REAL now, see
 * callbacks_dcc_cv.h -- the command station node is the DCC programming track
 * (service mode, 4c) and a train node reads and writes CVs by POM over RailCom
 * (4d). This stub is therefore a dormant test harness: with DCC_CV_BENCH_STUB at 0
 * (the default) it is not called at all; set it to 1 and a TRAIN node's requests
 * -- JMRI's OPS-MODE programmer, address 3 -- are answered by the fake below
 * INSTEAD of by POM, which is what the CV-number table below needs. It exists so the
 * library's timeout, retry-absorption and synchronous paths, which real CV work
 * cannot reproduce on demand, can still be bench-tested. The command station node's
 * 0xF8 (the service-mode programmer) is never diverted here.
 *
 * What it does. The vendored OpenLcbCLib now serves space 0xF8 and lets the
 * application answer a request later (src/openlcb/openlcb_application_dcc_cv.h,
 * upstream_fixes/README_openlcb.md ledger entry L1). This stub is the
 * application side of that, and answers according to the CV NUMBER, so one
 * JMRI programmer window can drive every path just by typing a CV number:
 *
 *   CV 1..999, 1006..1024   answered LATER (300 ms): read -> the byte last
 *                           written to that CV through this stub, else 0xA5;
 *                           write -> stored in a RAM array, OK.
 *   CV 1000                 answered at once (the synchronous path): read -> 0x5A,
 *                           write -> OK (not stored).
 *   CV 1001                 fails at once, 0x2031 "no locomotive" (JMRI: no loco).
 *   CV 1002                 fails after 300 ms, 0x2033 "no RailCom" (JMRI: no
 *                           acknowledge for a read; a POM WRITE reports OK, by
 *                           JMRI's own rule).
 *   CV 1003                 NEVER completed -- the library answers 0x2011 after
 *                           8 s. JMRI re-sends the request every 3 s meanwhile,
 *                           which also exercises the duplicate-request handling.
 *   CV 1004                 answered after 4 s (longer than JMRI's 3 s retry):
 *                           read -> 0x44. The retry must not start a second
 *                           operation and JMRI must still get exactly one result.
 *   CV 1005                 the hook completes the request from inside itself,
 *                           then still says "pending" (read -> 0x77).
 *
 * How to try it. JMRI, LCC connection: an ops-mode (addressed) programmer for
 * address 3 talks to loco 3's train node -- that node exists at boot. Read and
 * write CVs from the basic programmer. The serial console prints one line per
 * request and one per completion, each starting "DCC CV STUB". (JMRI's
 * SERVICE-mode programmer does not reach this stub any more: it finds the command
 * station node through the IS_PROGRAMMINGTRACK event and gets real service-mode
 * answers, see callbacks_dcc_cv.h.)
 *
 * Core 0 only: the hooks run inside OpenLcbConfig_run() and the completions are
 * made from loop(), which is where the library requires them (it takes no lock).
 * The real implementations run the DCC work on Core 1 and hand the result back to
 * Core 0 the same way callbacks_presence hands presence events over --
 * callbacks_dcc_cv does exactly that, for the programming track and for POM.
 *
 * Not vendored/protected; this is CommandStation's own application code.
 */

#ifndef __CALLBACKS_DCC_CV_STUB__
#define __CALLBACKS_DCC_CV_STUB__

#include <stdbool.h>
#include <stdint.h>

#include "../openlcb/openlcb_types.h"

// 1 = a train node's space 0xF8 is answered by this fake (nothing reaches a decoder).
// 0 = it is not: train nodes get real POM (callbacks_dcc_cv.cpp), and this file is inert.
#define DCC_CV_BENCH_STUB 0

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    // Wire to openlcb_config_t's dcc_cv_read / dcc_cv_write.
    extern uint16_t CallbacksDccCvStub_read(openlcb_node_t *openlcb_node, uint32_t cv_address, uint8_t *value, uint16_t handle);
    extern uint16_t CallbacksDccCvStub_write(openlcb_node_t *openlcb_node, uint32_t cv_address, uint8_t value, uint16_t handle);

    // Core 0. Call every loop() iteration: completes the requests that are due.
    extern void CallbacksDccCvStub_run(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __CALLBACKS_DCC_CV_STUB__ */
