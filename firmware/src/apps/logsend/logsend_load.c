/* The LOG SEND load session: see logsend_load.h. Pure; no LVGL, driver, card
 * or FFI call. */
#include "logsend_load.h"

#include "cert_logic.h"                 /* cert_issuer_is_arrl */
#include "lib.h"                        /* memset, memcpy, strlen */

void logsend_load_reset(struct logsend_load *s)
{
    memset(s, 0, sizeof *s);
}

void logsend_load_wipe_secrets(struct logsend_load *s)
{
    memset(s->file_pass, 0, sizeof s->file_pass);
    memset(s->seal_pass, 0, sizeof s->seal_pass);
}

int logsend_load_has_secret(const struct logsend_load *s)
{
    unsigned i;

    for (i = 0; i < sizeof s->file_pass; i++)
        if (s->file_pass[i])
            return 1;
    for (i = 0; i < sizeof s->seal_pass; i++)
        if (s->seal_pass[i])
            return 1;
    return 0;
}

static void cp(char *dst, int cap, const char *src)
{
    int i;

    for (i = 0; i < cap - 1 && src && src[i]; i++)
        dst[i] = src[i];
    dst[i] = 0;
}

static void copy_bytes(char *dst, int cap, const uint8_t *src, uint32_t n)
{
    uint32_t i;

    for (i = 0; i < n && (int)i < cap - 1; i++)
        dst[i] = (char)src[i];
    dst[i] = 0;
}

int logsend_rec_from_info(const sbx_tq8_cert_info *in, const char *profile,
                          struct cert_rec *out)
{
    static const char hex[] = "0123456789ABCDEF";
    char issuer[65], org[65];
    uint32_t i;
    int j;

    memset(out, 0, sizeof *out);
    if (!in || in->call_len == 0)
        return -1;                      /* no call: unusable */

    copy_bytes(out->f.call, (int)sizeof out->f.call, in->call,
               in->call_len < sizeof out->f.call ? in->call_len : (uint32_t)sizeof out->f.call - 1);
    out->f.dxcc = in->dxcc;
    out->f.valid_from.y = in->not_before_y;
    out->f.valid_from.m = in->not_before_m;
    out->f.valid_from.d = in->not_before_d;
    out->f.valid_to.y = in->not_after_y;
    out->f.valid_to.m = in->not_after_m;
    out->f.valid_to.d = in->not_after_d;
    out->f.qso_from.y = in->qso_from_y;
    out->f.qso_from.m = in->qso_from_m;
    out->f.qso_from.d = in->qso_from_d;
    out->f.qso_to.y = in->qso_to_y;
    out->f.qso_to.m = in->qso_to_m;
    out->f.qso_to.d = in->qso_to_d;

    /* the issuer text decides the ARRL/test flag (B5.5) */
    copy_bytes(issuer, (int)sizeof issuer, in->issuer,
               in->issuer_len < sizeof issuer ? in->issuer_len : (uint32_t)sizeof issuer - 1);
    copy_bytes(org, (int)sizeof org, in->issuer_org,
               in->issuer_org_len < sizeof org ? in->issuer_org_len : (uint32_t)sizeof org - 1);
    out->f.issuer_is_arrl = (uint8_t)cert_issuer_is_arrl(issuer, org);

    /* the serial as upper-case hex, trimmed of leading zeros, into the text
     * field; "" if none */
    j = 0;
    {
        uint32_t start = 0;
        while (start + 1 < in->serial_len && in->serial[start] == 0)
            start++;                    /* drop leading zero bytes */
        for (i = start; i < in->serial_len && j < (int)sizeof out->serial - 2; i++) {
            out->serial[j++] = hex[(in->serial[i] >> 4) & 0xF];
            out->serial[j++] = hex[in->serial[i] & 0xF];
        }
    }
    out->serial[j] = 0;

    cp(out->profile, (int)sizeof out->profile, profile ? profile : "");
    return 0;
}
