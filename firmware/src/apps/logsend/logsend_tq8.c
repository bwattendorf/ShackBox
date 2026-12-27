/* LOG SEND glue to the tq8 C interface: see logsend_tq8.h. */
#include "logsend_tq8.h"

#include "cert_logic.h"
#include "lib.h"
#include "logsend_load.h"
#include "shackbox_tq8.h"

/* The rounds of a key sealed from now on: here and nowhere else. The count
 * is in the sealed file, so one of another count opens all the same (50,000
 * to 1,000,000, tq8 seal.rs): raise it when the time on the radio is
 * measured (worked out: 5 to 7 s, docs/cloud/b4-log-cert.md). */
#define SEAL_ROUNDS_C 50000u

static int (*rngf)(uint8_t *out, int n);
static sbx_tq8_go wanted;

void logsend_set_random(int (*fn)(uint8_t *out, int n))
{
    rngf = fn;
}

void logsend_set_go(int (*go)(void *ctx, int done))
{
    wanted = go;
}

int logsend_have_random(void)
{
    return rngf != 0;
}

int logsend_look(const uint8_t *p12, uint32_t len, int from_card)
{
    int kind = sbx_tq8_file_kind(p12, (int)len);
    int pw = SBX_TQ8_PW_NEEDED, old_format = 0;

    if (kind == SBX_TQ8_KIND_P12) {
        pw = sbx_tq8_p12_password_state(p12, (int)len, wanted, 0);
        if (pw == SBX_TQ8_STOPPED)
            return CERT_MSG_UNKNOWN;    /* given up: nobody looks at it */
        if (pw < 0) {                   /* the old Apple-Keychain .p12 */
            old_format = 1;
            pw = SBX_TQ8_PW_NEEDED;
        }
    }
    return cert_file_message(kind, pw, old_format, from_card);
}

int logsend_read_fields(const uint8_t *p12, uint32_t len,
                        const char *pass, const char *profile,
                        struct cert_rec *out)
{
    sbx_tq8_cert_info info;
    int r;

    r = sbx_tq8_p12_info(p12, (int)len, (const uint8_t *)pass, (int)strlen(pass), &info, wanted, 0);
    if (r < 0)
        return r;                       /* a wrong password or damage */
    if (logsend_rec_from_info(&info, profile, out) < 0)
        return -1;
    return 0;
}

int logsend_seal(const uint8_t *p12, uint32_t len,
                 const char *file_pass, const char *seal_pass,
                 uint8_t *out, uint32_t cap)
{
    uint8_t rnd[32], *salt = rnd, *iv = rnd + 16;
    int n;

    if (!rngf)
        return LOGSEND_SEAL_NORNG;
    /* both in one asking: looked at together (kit_random.h) */
    if (rngf(rnd, sizeof rnd)) {
        memset(rnd, 0, sizeof rnd);
        return LOGSEND_SEAL_NORNG;
    }
    n = sbx_tq8_p12_seal(p12, (int)len,
                         (const uint8_t *)file_pass, (int)strlen(file_pass),
                         (const uint8_t *)seal_pass, (int)strlen(seal_pass),
                         SEAL_ROUNDS_C, salt, iv, out, (int)cap, wanted, 0);
    /* wipe the salt and IV; they are not secret but cost nothing to clear */
    memset(rnd, 0, sizeof rnd);
    if (n > 0 && (uint32_t)n > cap)
        return LOGSEND_SEAL_BIG;
    return n;
}

int logsend_seal_random(uint8_t rnd[32])
{
    if (rngf && !rngf(rnd, 32))
        return 0;
    memset(rnd, 0, 32);
    return LOGSEND_SEAL_NORNG;
}

int logsend_seal_bytes(const uint8_t *plain, uint32_t n, const char *pass, const uint8_t rnd[32],
                       uint8_t *out, uint32_t cap, int (*go)(void *ctx, int done), void *ctx)
{
    return sbx_tq8_seal_while(plain, (int)n, (const uint8_t *)pass, (int)strlen(pass), SEAL_ROUNDS_C, rnd, rnd + 16,
                              out, (int)cap, go, ctx);
}

int logsend_cert_der(const uint8_t *p12, uint32_t len, const char *file_pass,
                     uint8_t *out, uint32_t cap)
{
    return sbx_tq8_p12_cert_der(p12, (int)len, (const uint8_t *)file_pass,
                                (int)strlen(file_pass), out, (int)cap, wanted, 0);
}

static int from_der(const uint8_t *der, uint32_t len, struct cert_rec *is)
{
    sbx_tq8_cert_info info;

    return sbx_tq8_cert_info_der(der, (int)len, &info) || logsend_rec_from_info(&info, "", is) ? -1 : 0;
}

int logsend_der_arrl(const uint8_t *der, uint32_t len)
{
    struct cert_rec is;

    return !from_der(der, len, &is) && is.f.issuer_is_arrl;
}

int logsend_rec_true(const struct cert_rec *r, const uint8_t *der, uint32_t len)
{
    struct cert_rec is;

    return !from_der(der, len, &is) && !is.f.issuer_is_arrl == !r->f.issuer_is_arrl && is.f.dxcc == r->f.dxcc &&
           !strncmp((const char *)is.f.call, (const char *)r->f.call, sizeof is.f.call);
}

int logsend_certs(const struct cert_io *io, struct cert_rec recs[CERT_SLOTS], int used[CERT_SLOTS],
                  int has_der[CERT_SLOTS], int *err)
{
    static uint8_t der[CERT_DER_MAX];
    int n = cert_store_list(io, recs, used, err);

    for (int i = 0; i < CERT_SLOTS; i++) {
        uint32_t len;
        int has = n > 0 && used[i] == CERT_USED && cert_store_read_der(io, i, der, sizeof der, &len) == CERT_IO_OK;

        if (has && !logsend_rec_true(&recs[i], der, len))
            used[i] = CERT_DAMAGED;
        if (has_der)
            has_der[i] = has;
    }
    return n;
}
