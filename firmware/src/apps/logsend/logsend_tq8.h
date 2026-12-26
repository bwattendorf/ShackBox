/* The thin glue between the LOG SEND screens (logsend_ui.c) and the tq8
 * library's C interface (shackbox_tq8.h): name a candidate file, read a
 * .p12's public fields, and seal its key. Keeping the FFI calls here lets the
 * simulator stand in for the library (sim/fake_tq8.c) in one place, and the
 * screens stay about the UI.
 *
 * Secrets (docs/LOGGING_DESIGN.md B5.7): the passphrases are the caller's
 * (logsend_load); the plaintext private key never crosses to C here
 * (sbx_tq8_p12_seal opens and seals it inside tq8). The seal needs a secure
 * random source: the app sets one with logsend_set_random (on the radio, the
 * NWP's true RNG). With none set, logsend_seal refuses rather than seal with
 * weak randomness. */
#ifndef LOGSEND_TQ8_H
#define LOGSEND_TQ8_H

#include <stdint.h>
#include "cert_store.h"                 /* struct cert_rec */

/* Give the sealer @n fresh random bytes: 0, or non-zero on failure. Set by
 * the page (logsend_ui.c: kit_random.h, the Wi-Fi module's generator). */
void logsend_set_random(int (*fn)(uint8_t *out, int n));
/* asked during the long sums of all below: 0 (nobody wants the result any
 * more) ends them at once, with SBX_TQ8_STOPPED */
void logsend_set_go(int (*go)(void *ctx, int done));

/* 1 if a random source is set (so SC_SEAL can offer to seal). */
int logsend_have_random(void);

/* Look at the file @p12 (@len bytes) by its content (B5.4 step 2): a
 * CERT_MSG_* (cert_logic.h). @from_card picks the no-password path (B5.2). */
int logsend_look(const uint8_t *p12, uint32_t len, int from_card);

/* Read the certificate's public fields from @p12 under @pass into @out (for
 * CONFIRM and the store), with @profile as the location name. 0, or a
 * negative tq8 error (a wrong password or damage is one code). */
int logsend_read_fields(const uint8_t *p12, uint32_t len,
                        const char *pass, const char *profile,
                        struct cert_rec *out);

/* seal result codes (negative) */
#define LOGSEND_SEAL_NORNG  -100        /* no secure random source set */
#define LOGSEND_SEAL_BIG    -101        /* the sealed key is larger than @cap */

/* Open @p12 with @file_pass and seal its key under @seal_pass into @out (at
 * most @cap). The sealed length (>= 0), LOGSEND_SEAL_*, or a negative tq8
 * error. Uses the random source for the salt and IV. */
int logsend_seal(const uint8_t *p12, uint32_t len,
                 const char *file_pass, const char *seal_pass,
                 uint8_t *out, uint32_t cap);

/* The certificate itself (DER, public) out of @p12, for the signed file's
 * record of it: its length into @out, or a negative tq8 error. */
int logsend_cert_der(const uint8_t *p12, uint32_t len, const char *file_pass,
                     uint8_t *out, uint32_t cap);

#endif /* LOGSEND_TQ8_H */
