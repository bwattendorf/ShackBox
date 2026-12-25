/* MESSAGES.BIN (apps/messages): its pure helpers (kind, label, names, the
 * draft file), and, when shackbox-modes' PC build is linked, a round trip
 * through the message-text library (shackbox_traffic.h): an ICS-213 and a
 * radiogram built, saved, their kind read back, parsed, and a draft that
 * holds a half-finished form faithfully. The transmit gate is linked and
 * must never be asked: MESSAGES only writes forms to the card, it never
 * sends. Names and numbers are made up (K1ABC, 555-01xx). */
#include <stdio.h>
#include "host.h"
#include "tx_guard.h"
#include "../apps/messages/msg_form.c"

#ifndef MSG_NO_LIB
#include "shackbox_traffic.h"
#endif

/* a substring search (lib.h has no strstr): @p in @s, 1 if found */
static int has(const char *s, const char *p)
{
    for (; *s; s++) {
        int i = 0;

        while (p[i] && s[i] == p[i])
            i++;
        if (!p[i])
            return 1;
    }
    return !*p;
}

/* ----- the draft callback: record (field, value) pairs ----- */
#define REC_MAX 32
#define REC_VAL 1100
static struct {
    int n;
    uint8_t field[REC_MAX];
    char val[REC_MAX][REC_VAL];
} rec;

static void rec_set(void *ctx, uint8_t field, const char *val)
{
    (void)ctx;
    if (rec.n >= REC_MAX)
        return;
    rec.field[rec.n] = field;
    format(rec.val[rec.n], REC_VAL, "%s", val);
    rec.n++;
}

static const char *rec_find(uint8_t field)
{
    for (int i = 0; i < rec.n; i++)
        if (rec.field[i] == field)
            return rec.val[i];
    return 0;
}

static void names(void)
{
    char b[13];

    msg_name(207, b);
    CHECK(strcmp(b, "MSG00207.TXT") == 0);
    msg_name(0, b);
    CHECK(strcmp(b, "MSG00000.TXT") == 0);
    msg_name(99999, b);
    CHECK(strcmp(b, "MSG99999.TXT") == 0);
    CHECK_EQ(msg_num_of("MSG00207.TXT"), 207);
    CHECK_EQ(msg_num_of("MSG00000.TXT"), 0);
    CHECK_EQ(msg_num_of("APP.BIN"), -1);
    CHECK_EQ(msg_num_of("MSG0020.TXT"), -1);      /* four digits */
    CHECK_EQ(msg_num_of("MSG00207.BIN"), -1);
    CHECK_EQ(msg_num_of("MSG0020X.TXT"), -1);
    CHECK_EQ(msg_num_of("msg00207.txt"), -1);     /* 8.3 is upper case */
    CHECK_EQ(msg_num_of(""), -1);
}

static void kinds(void)
{
    const char *ics = "ICS-213 GENERAL MESSAGE\nTO NAME: K1ABC\nEND ICS-213\n";
    const char *rg = "NR 207 TEST W HXA50 W1AW 12 ANYTOWN RI 1830Z DEC 20\nBT\n";
    char junk[4] = { 1, 2, 3, 0 };

    CHECK_EQ(msg_kind_of(ics, (int)strlen(ics)), MSG_KIND_ICS);
    CHECK_EQ(msg_kind_of(rg, (int)strlen(rg)), MSG_KIND_RG);
    CHECK_EQ(msg_kind_of("", 0), MSG_KIND_NONE);
    CHECK_EQ(msg_kind_of(0, 10), MSG_KIND_NONE);
    CHECK_EQ(msg_kind_of(junk, 3), MSG_KIND_NONE);
    CHECK_EQ(msg_kind_of("   \n", 4), MSG_KIND_NONE);   /* a blank first line */
    /* a short start that only begins the marker is not ICS */
    CHECK_EQ(msg_kind_of("ICS-2", 5), MSG_KIND_RG);
}

static void labels(void)
{
    char b[64];
    const char *ics = "ICS-213 GENERAL MESSAGE\nTO NAME: Jane Example\nSUBJECT: Supplies\nEND ICS-213\n";
    const char *ics2 = "ICS-213 GENERAL MESSAGE\nTO NAME: Jane Example\nEND ICS-213\n";
    const char *rg = "NR 207 TEST W HXA50 W1AW 12 ANYTOWN RI 1830Z DEC 20\nBT\n";

    msg_label(MSG_KIND_ICS, ics, (int)strlen(ics), b, sizeof b);
    CHECK(strcmp(b, "Supplies") == 0);
    msg_label(MSG_KIND_ICS, ics2, (int)strlen(ics2), b, sizeof b);
    CHECK(strcmp(b, "Jane Example") == 0);
    msg_label(MSG_KIND_RG, rg, (int)strlen(rg), b, sizeof b);
    CHECK(strcmp(b, "NR 207 TEST W HXA50 W1AW 12 ANYTOWN RI 1830Z DEC 20") == 0);
    msg_label(MSG_KIND_ICS, "ICS-213 GENERAL MESSAGE\n", 24, b, sizeof b);
    CHECK(strcmp(b, "ICS-213") == 0);
    /* a tiny buffer never overflows */
    msg_label(MSG_KIND_RG, rg, (int)strlen(rg), b, 6);
    CHECK(strlen(b) <= 5);
    msg_label(MSG_KIND_RG, rg, (int)strlen(rg), b, 1);
    CHECK(b[0] == 0);
}

static void draft_pure(void)
{
    static char buf[MSG_DOC_MAX];
    struct msg_pair p[4] = {
        { 5, "Supplies" },
        { 8, "Need:\n- 40 cots\n- water\\here" },     /* newlines and a backslash */
        { 1, "" },                                     /* empty: skipped */
        { 2, "EOC Logistics Chief" },
    };
    enum msg_kind k;
    int n;

    n = msg_draft_build(MSG_KIND_ICS, p, 4, buf, sizeof buf);
    CHECK(n > 0 && (int)strlen(buf) == n);
    CHECK(strncmp(buf, "SBXMSG1\nK=ICS\n", 14) == 0);
    CHECK(has(buf, "F5=Supplies\n"));
    CHECK(has(buf, "F8=Need:\\n- 40 cots\\n- water\\\\here\n"));
    CHECK(!has(buf, "F1="));     /* the empty field is not written */

    rec.n = 0;
    CHECK_EQ(msg_draft_read(buf, n, &k, rec_set, 0), 0);
    CHECK_EQ(k, MSG_KIND_ICS);
    CHECK_EQ(rec.n, 3);
    CHECK(rec_find(5) && strcmp(rec_find(5), "Supplies") == 0);
    CHECK(rec_find(8) && strcmp(rec_find(8), "Need:\n- 40 cots\n- water\\here") == 0);
    CHECK(rec_find(2) && strcmp(rec_find(2), "EOC Logistics Chief") == 0);

    /* RG kind */
    n = msg_draft_build(MSG_KIND_RG, p, 1, buf, sizeof buf);
    CHECK(n > 0);
    rec.n = 0;
    CHECK_EQ(msg_draft_read(buf, n, &k, rec_set, 0), 0);
    CHECK_EQ(k, MSG_KIND_RG);

    /* NONE is refused, a tiny buffer is refused, no overflow */
    CHECK_EQ(msg_draft_build(MSG_KIND_NONE, p, 4, buf, sizeof buf), -1);
    CHECK_EQ(msg_draft_build(MSG_KIND_ICS, p, 4, buf, 8), -1);
    for (int cap = 1; cap <= 40; cap++) {
        int r = msg_draft_build(MSG_KIND_ICS, p, 4, buf, cap);
        CHECK(r == -1 || (r >= 0 && r < cap && buf[r] == 0));
    }

    /* a bad draft is refused */
    rec.n = 0;
    CHECK_EQ(msg_draft_read("no magic here\n", 14, &k, rec_set, 0), -1);
    CHECK_EQ(k, MSG_KIND_NONE);
    CHECK_EQ(rec.n, 0);
    CHECK_EQ(msg_draft_read("SBXMSG1\n", 8, &k, rec_set, 0), -1);   /* no kind line */
    CHECK_EQ(msg_draft_read("", 0, &k, rec_set, 0), -1);
    CHECK_EQ(msg_draft_read(0, 0, &k, rec_set, 0), -1);

    /* a malformed or over-long field line is skipped, the rest kept */
    {
        static char big[MSG_VAL_MAX + 200];
        int at = format(big, sizeof big, "SBXMSG1\nK=ICS\nFx=bad\nF3=ok\nF4=");
        for (int i = 0; i < MSG_VAL_MAX + 10; i++)
            big[at++] = 'A';
        big[at++] = '\n';
        big[at] = 0;
        rec.n = 0;
        CHECK_EQ(msg_draft_read(big, at, &k, rec_set, 0), 0);
        CHECK(rec_find(3) && strcmp(rec_find(3), "ok") == 0);
        CHECK(rec_find(4) == 0);        /* the 1034-char value is dropped, not truncated in */
    }
}

#ifndef MSG_NO_LIB
/* gather the library's fields into draft pairs */
static char fval[18][REC_VAL];
static struct msg_pair fpair[18];

static int gather_ics(void)
{
    int n = 0;

    for (uint8_t f = 0; f <= SBX_ICS_REPLY_TIME && n < 18; f++) {
        int r = sbx_ics213_get(f, fval[n], REC_VAL);

        if (r >= 0 && fval[n][0]) {
            fpair[n].field = f;
            fpair[n].val = fval[n];
            n++;
        }
    }
    return n;
}

static void ffi_roundtrip(void)
{
    static char buf[MSG_DOC_MAX], buf2[MSG_DOC_MAX], draft[MSG_DOC_MAX];
    struct sbx_traffic_error err;
    enum msg_kind k;
    int n, pairs;

    /* an ICS-213 built, its kind read back, parsed, built the same */
    sbx_ics213_clear();
    CHECK(sbx_ics213_set(SBX_ICS_TO_NAME, "Jane Example") == SBX_TR_OK);
    CHECK(sbx_ics213_set(SBX_ICS_TO_POSITION, "EOC Logistics Chief") == SBX_TR_OK);
    CHECK(sbx_ics213_set(SBX_ICS_FROM_NAME, "K1ABC") == SBX_TR_OK);
    CHECK(sbx_ics213_set(SBX_ICS_SUBJECT, "Supplies") == SBX_TR_OK);
    CHECK(sbx_ics213_set(SBX_ICS_DATE, "12/17/2026") == SBX_TR_OK);
    CHECK(sbx_ics213_set(SBX_ICS_TIME, "15:53") == SBX_TR_OK);
    CHECK(sbx_ics213_set(SBX_ICS_MESSAGE, "Need:\n- 40 cots\n- water") == SBX_TR_OK);
    n = sbx_ics213_build(80, 0, buf, sizeof buf, &err);
    CHECK(n > 0);
    CHECK_EQ(msg_kind_of(buf, n), MSG_KIND_ICS);

    /* a draft of it round-trips through the library faithfully */
    pairs = gather_ics();
    CHECK(pairs >= 4);
    n = msg_draft_build(MSG_KIND_ICS, fpair, pairs, draft, sizeof draft);
    CHECK(n > 0);
    sbx_ics213_clear();
    rec.n = 0;
    CHECK_EQ(msg_draft_read(draft, n, &k, rec_set, 0), 0);
    CHECK_EQ(k, MSG_KIND_ICS);
    for (int i = 0; i < rec.n; i++)
        CHECK(sbx_ics213_set(rec.field[i], rec.val[i]) == SBX_TR_OK);
    n = sbx_ics213_build(80, 0, buf, sizeof buf, &err);
    int n2 = sbx_ics213_build(80, 0, buf2, sizeof buf2, &err);
    CHECK(n > 0 && n == n2 && memcmp(buf, buf2, (unsigned)n) == 0);
    CHECK(has(buf, "MESSAGE:\nNeed:\n- 40 cots\n- water\nEND MESSAGE\n"));

    /* a radiogram's kind */
    sbx_rgram_clear();
    CHECK(sbx_rgram_set(SBX_RG_NUMBER, "207") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_PRECEDENCE, "R") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_STATION, "K1ABC") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_PLACE, "ANYTOWN RI") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_TIME, "1830Z") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_DATE, "DEC 20") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_ADDRESS, "JANE EXAMPLE\n12 SAMPLE STREET\nOTHERTOWN CT 06000") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_SIGNATURE, "BOB SAMPLE") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_TEXT, "ALL SAFE AT SHELTER 2") == SBX_TR_OK);
    sbx_rgram_set_check();
    n = sbx_rgram_build(5, 0, 1, buf, sizeof buf, &err);
    CHECK(n > 0);
    CHECK_EQ(msg_kind_of(buf, n), MSG_KIND_RG);
}
#endif

int main(void)
{
    int why, n = 0;

    names();
    kinds();
    labels();
    draft_pure();
#ifndef MSG_NO_LIB
    ffi_roundtrip();
#else
    printf("test_messages: note: shackbox-modes' PC build was not linked; the library round trip did not run\n");
#endif
    /* receive only: nothing was ever asked of the transmit gate */
    for (int s = 0; s < TXG_SRC_N; s++)
        n += (int)tx_guard_refusals(s, &why);
    CHECK_EQ(n, 0);
    CHECK_EQ(tx_guard_keyed_src(), -1);
    return check_done("messages");
}
