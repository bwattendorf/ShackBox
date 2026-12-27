/* The LOG SEND load session (apps/logsend/logsend_load.c): every way out of
 * the flow wipes the two passphrases, the .p12 bytes and the public fields;
 * and the cert fields read from a .p12 become a store record with the right
 * ARRL/test flag. Pure; no LVGL, card or FFI. Made-up calls only. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../apps/logsend/logsend_load.h"

static int any_nonzero(const void *p, unsigned n)
{
    const unsigned char *b = p;
    unsigned i;

    for (i = 0; i < n; i++)
        if (b[i])
            return 1;
    return 0;
}

/* a session dirtied as the flow would dirty it: a file, both passphrases, the
 * public fields filled */
static void dirty(struct logsend_load *s)
{
    memset(s, 0x5A, sizeof *s);     /* noise everywhere first */
    memset(s->p12, 0xAB, 1000);
    s->p12_len = 1000;
    s->from_card = 1;
    strcpy(s->card_name, "Q0ABCL~1.P12");
    strcpy(s->file_pass, "rhodeisland73");
    strcpy(s->seal_pass, "four plain words here");
    s->have_fields = 1;
    s->method = LS_SEAL_PASSPHRASE;
}

static sbx_tq8_cert_info info_q1abc(const char *issuer)
{
    sbx_tq8_cert_info in;
    unsigned i;

    memset(&in, 0, sizeof in);
    memcpy(in.call, "Q0ABC", 5);
    in.call_len = 5;
    in.dxcc = 291;
    in.not_before_y = 2026; in.not_before_m = 3; in.not_before_d = 14;
    in.not_after_y = 2029; in.not_after_m = 3; in.not_after_d = 14;
    in.qso_from_y = 2009; in.qso_from_m = 5; in.qso_from_d = 1;
    /* qso_to left 0: open end */
    for (i = 0; issuer && issuer[i] && i < sizeof in.issuer; i++)
        in.issuer[i] = (uint8_t)issuer[i];
    in.issuer_len = i;
    /* a two-byte serial 0x01E240 with a leading zero to be trimmed */
    in.serial[0] = 0x00; in.serial[1] = 0x1E; in.serial[2] = 0x24; in.serial[3] = 0xC0;
    in.serial_len = 4;
    return in;
}

int main(void)
{
    static struct logsend_load s;       /* 16 kB+, keep it off the stack */
    struct cert_rec rec;

    /* reset zeros everything and leaves no secret */
    dirty(&s);
    CHECK(logsend_load_has_secret(&s) == 1);
    logsend_load_reset(&s);
    CHECK(logsend_load_has_secret(&s) == 0);
    CHECK(!any_nonzero(&s, sizeof s));          /* a way out really wipes all of it */

    /* wipe_secrets clears the passphrases but keeps the file and the fields
     * (the DONE screen still shows them) */
    dirty(&s);
    logsend_load_wipe_secrets(&s);
    CHECK(logsend_load_has_secret(&s) == 0);
    CHECK(!any_nonzero(s.file_pass, sizeof s.file_pass));
    CHECK(!any_nonzero(s.seal_pass, sizeof s.seal_pass));
    CHECK(s.p12[0] == 0xAB && s.p12_len == 1000);   /* the file is still there */
    CHECK(s.have_fields == 1);

    /* model every way out as reset(): each leaves no secret in RAM */
    {
        const char *way[] = { "DONE", "BACK", "EXIT", "error", "5-min timeout" };
        int w;
        for (w = 0; w < 5; w++) {
            dirty(&s);
            logsend_load_reset(&s);
            CHECK(logsend_load_has_secret(&s) == 0);
            if (any_nonzero(&s, sizeof s))
                printf("  way out '%s' left bytes in the session\n", way[w]);
            CHECK(!any_nonzero(&s, sizeof s));
        }
    }

    /* a certificate from the ARRL reads as a store record, issuer_is_arrl 1 */
    {
        sbx_tq8_cert_info in = info_q1abc("ARRL Logbook of the World");
        CHECK(logsend_rec_from_info(&in, "Home", &rec) == 0);
        CHECK(strcmp(rec.f.call, "Q0ABC") == 0);
        CHECK(rec.f.dxcc == 291);
        CHECK(rec.f.valid_to.y == 2029 && rec.f.valid_to.m == 3 && rec.f.valid_to.d == 14);
        CHECK(rec.f.qso_from.y == 2009);
        CHECK(rec.f.qso_to.y == 0);             /* open end */
        CHECK(rec.f.issuer_is_arrl == 1);
        CHECK(strcmp(rec.serial, "1E24C0") == 0);   /* leading zero byte trimmed */
        CHECK(strcmp(rec.profile, "Home") == 0);
    }

    /* the made-up test CA reads as not-ARRL (CERT_W_NON_ARRL) */
    {
        sbx_tq8_cert_info in = info_q1abc("ShackBox TEST CA, not the ARRL");
        CHECK(logsend_rec_from_info(&in, "", &rec) == 0);
        CHECK(rec.f.issuer_is_arrl == 0);
        CHECK(rec.profile[0] == 0);
    }

    /* no call -> unusable */
    {
        sbx_tq8_cert_info in = info_q1abc("ARRL");
        in.call_len = 0;
        CHECK(logsend_rec_from_info(&in, "Home", &rec) == -1);
    }

    return check_done("test_logsend_load");
}
