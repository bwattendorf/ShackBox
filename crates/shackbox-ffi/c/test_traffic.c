/* Host check of the message-text C interface (shackbox_traffic.h) the
 * way the firmware's Emergency page and Winlink outbox would call it:
 * an ICS-213 set field by field, built, read back and viewed; a radiogram
 * likewise, with its check, warnings and errors; plain text converted.
 * Names, places and numbers are made up (555-01xx telephone numbers).
 *   make -C crates/shackbox-ffi/c test_traffic && ./test_traffic */
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_traffic.h"

static int fails;

#define CHECK(c)                                                    \
    do {                                                            \
        if (!(c)) {                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);     \
            fails++;                                                \
        }                                                           \
    } while (0)

static char buf[4096];
static char out[4096];

static int ics_is(uint8_t f, const char *want)
{
    char b[1100];
    int n = sbx_ics213_get(f, b, sizeof b);
    return n == (int)strlen(want) && strcmp(b, want) == 0;
}

static int rg_is(uint8_t f, const char *want)
{
    char b[700];
    int n = sbx_rgram_get(f, b, sizeof b);
    return n == (int)strlen(want) && strcmp(b, want) == 0;
}

static int starts(const char *s, const char *p)
{
    return strncmp(s, p, strlen(p)) == 0;
}

static void layout(void)
{
    CHECK(sizeof(struct sbx_traffic_error) == 8);
    CHECK(offsetof(struct sbx_traffic_error, field) == 4);
    CHECK(sizeof(struct sbx_rgram_report) == 12);
    CHECK(offsetof(struct sbx_rgram_report, trailing_x) == 8);
}

static void ics213(void)
{
    struct sbx_traffic_error err;
    sbx_ics213_clear();
    CHECK(sbx_ics213_set(SBX_ICS_TO_NAME, "Jane Example") == SBX_TR_OK);
    CHECK(sbx_ics213_set(SBX_ICS_TO_POSITION, "EOC Logistics Chief") == SBX_TR_OK);
    CHECK(sbx_ics213_set(SBX_ICS_FROM_NAME, "W1BAW") == SBX_TR_OK);
    CHECK(sbx_ics213_set(SBX_ICS_SUBJECT, "Supplies") == SBX_TR_OK);
    CHECK(sbx_ics213_set(SBX_ICS_DATE, "12/17/2026") == SBX_TR_OK);
    CHECK(sbx_ics213_set(SBX_ICS_TIME, "15:53") == SBX_TR_OK);
    CHECK(sbx_ics213_set(SBX_ICS_MESSAGE, "Need:\r\n- 40 cots\r\n- water") == SBX_TR_OK);
    CHECK(ics_is(SBX_ICS_DATE, "2026-12-17"));
    CHECK(ics_is(SBX_ICS_TIME, "1553"));
    CHECK(ics_is(SBX_ICS_MESSAGE, "Need:\n- 40 cots\n- water"));
    /* Refusals leave the field as it was. */
    CHECK(sbx_ics213_set(SBX_ICS_DATE, "2026-02-30") == SBX_TR_VALUE);
    CHECK(sbx_ics213_set(SBX_ICS_TIME, "2400") == SBX_TR_VALUE);
    CHECK(sbx_ics213_set(SBX_ICS_FROM_NAME, "a name much longer than forty characters!!") == SBX_TR_TEXT);
    CHECK(sbx_ics213_set(SBX_ICS_SUBJECT, "tab\there") == SBX_TR_TEXT);
    CHECK(sbx_ics213_set(18, "x") == SBX_TR_BAD_FIELD);
    CHECK(sbx_ics213_get(18, buf, sizeof buf) == SBX_TR_BAD_FIELD);
    CHECK(sbx_ics213_get(SBX_ICS_TO_NAME, buf, 5) == SBX_TR_VALUE);
    CHECK(ics_is(SBX_ICS_DATE, "2026-12-17"));
    CHECK(ics_is(SBX_ICS_FROM_NAME, "W1BAW"));

    int n = sbx_ics213_build(80, 0, buf, sizeof buf, &err);
    CHECK(n > 0 && (size_t)n == strlen(buf));
    CHECK(starts(buf, "ICS-213 GENERAL MESSAGE\nTO NAME: Jane Example\n"));
    CHECK(strstr(buf, "MESSAGE:\nNeed:\n- 40 cots\n- water\nEND MESSAGE\n") != NULL);
    CHECK(strstr(buf, "END ICS-213\n") != NULL);

    /* Read back after clearing: the same fields. */
    sbx_ics213_clear();
    CHECK(ics_is(SBX_ICS_TO_NAME, ""));
    CHECK(sbx_ics213_parse((const uint8_t *)buf, (uint32_t)n, &err) == 0);
    CHECK(ics_is(SBX_ICS_TO_POSITION, "EOC Logistics Chief"));
    CHECK(ics_is(SBX_ICS_MESSAGE, "Need:\n- 40 cots\n- water"));
    int n2 = sbx_ics213_build(80, 0, out, sizeof out, &err);
    CHECK(n2 == n && memcmp(buf, out, (size_t)n) == 0);

    /* The screen view keeps lines within the width. */
    int v = sbx_ics213_view(40, 0, out, sizeof out, &err);
    CHECK(v > 0);
    for (char *l = out; *l;) {
        char *e = strchr(l, '\n');
        size_t len = e ? (size_t)(e - l) : strlen(l);
        CHECK(len <= 40);
        l = e ? e + 1 : l + len;
    }
    CHECK(sbx_ics213_view(39, 0, out, sizeof out, &err) == -2);

    /* A long line: refused until wrapped. */
    CHECK(sbx_ics213_set(SBX_ICS_MESSAGE,
                         "Water is needed at the north shelter before dark and the road "
                         "from the south is closed by the flood.") == SBX_TR_OK);
    memset(&err, 0, sizeof err);
    CHECK(sbx_ics213_build(48, 1, buf, sizeof buf, &err) == -1);
    CHECK(err.field == 7 && err.kind == 4);
    CHECK(sbx_ics213_wrap(SBX_ICS_MESSAGE, 48) == SBX_TR_OK);
    CHECK(sbx_ics213_wrap(SBX_ICS_SUBJECT, 48) == SBX_TR_BAD_FIELD);
    n = sbx_ics213_build(48, 1, buf, sizeof buf, &err);
    CHECK(n > 0);
    CHECK(sbx_ics213_build(48, 1, buf, (uint32_t)n, &err) == -3);
    CHECK(sbx_ics213_build(48, 1, buf, sizeof buf, &err) == n);

    /* A missing block and parse errors. */
    CHECK(sbx_ics213_set(SBX_ICS_SUBJECT, "") == SBX_TR_OK);
    CHECK(sbx_ics213_build(80, 1, out, sizeof out, &err) == -1);
    CHECK(err.field == 4 && err.kind == 1);
    const char *bad = "ICS-213 GENERAL MESSAGE\nTO NAME: A\nTOPIC: x\nEND ICS-213\n";
    CHECK(sbx_ics213_parse((const uint8_t *)bad, (uint32_t)strlen(bad), &err) == -1);
    CHECK(err.line == 3 && err.kind == 4);
    const char *nofrom = "ICS-213 GENERAL MESSAGE\nTO NAME: A\nEND ICS-213\n";
    CHECK(sbx_ics213_parse((const uint8_t *)nofrom, (uint32_t)strlen(nofrom), &err) == -1);
    CHECK(err.field == 3 && err.kind == 9);
    CHECK(sbx_ics213_parse(NULL, 0, &err) == -1 && err.kind == 1);
}

static void radiogram(void)
{
    struct sbx_traffic_error err;
    sbx_rgram_clear();
    CHECK(sbx_rgram_set(SBX_RG_NUMBER, "207") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_PRECEDENCE, "test welfare") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_HANDLING, "hxa50 HXC") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_STATION, "w1baw") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_PLACE, "Anytown RI") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_TIME, "1830z") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_DATE, "dec 20") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_ADDRESS, "JANE EXAMPLE\n12 SAMPLE STREET\nOTHERTOWN CT 06000") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_PHONE, "401 555 0142") == SBX_TR_OK);
    CHECK(sbx_rgram_set(SBX_RG_SIGNATURE, "BOB SAMPLE") == SBX_TR_OK);
    CHECK(rg_is(SBX_RG_PRECEDENCE, "TEST W"));
    CHECK(rg_is(SBX_RG_HANDLING, "HXA50 HXC"));
    CHECK(rg_is(SBX_RG_STATION, "W1BAW"));
    CHECK(rg_is(SBX_RG_TIME, "1830Z"));
    CHECK(rg_is(SBX_RG_DATE, "DEC 20"));

    /* Plain text in, converted, the check set from it. */
    const char *plain = "Exercise. All safe at shelter 2. Will call on 146.52.";
    struct sbx_rgram_report rep;
    int t = sbx_rgram_convert((const uint8_t *)plain, (uint32_t)strlen(plain), 0, out, sizeof out, &rep);
    CHECK(t > 0 && strcmp(out, "EXERCISE X ALL SAFE AT SHELTER 2 X WILL CALL ON 146R52") == 0);
    CHECK(rep.periods == 2 && rep.decimals == 1 && rep.trailing_x == 1);
    CHECK(sbx_rgram_convert((const uint8_t *)plain, (uint32_t)strlen(plain), 0, out, 10, &rep) == -3);
    CHECK(sbx_rgram_set(SBX_RG_TEXT, "EXERCISE X ALL SAFE AT SHELTER 2 X WILL CALL ON 146R52") == SBX_TR_OK);
    CHECK(sbx_rgram_warnings() == SBX_RG_W_CHECK_MISMATCH);
    sbx_rgram_set_check();
    CHECK(rg_is(SBX_RG_CHECK, "12"));
    CHECK(sbx_rgram_warnings() == 0);

    int n = sbx_rgram_build(5, 0, 1, buf, sizeof buf, &err);
    CHECK(n > 0);
    CHECK(starts(buf, "NR 207 TEST W HXA50 HXC W1BAW 12 ANYTOWN RI 1830Z DEC 20\n"));
    CHECK(strstr(buf, "\nBT\nEXERCISE X ALL SAFE AT\nSHELTER 2 X WILL CALL\nON 146R52\nBT\nBOB SAMPLE\nAR\n") != NULL);

    sbx_rgram_clear();
    CHECK(rg_is(SBX_RG_NUMBER, ""));
    CHECK(sbx_rgram_parse((const uint8_t *)buf, (uint32_t)n, &err) == 0);
    CHECK(rg_is(SBX_RG_ADDRESS, "JANE EXAMPLE\n12 SAMPLE STREET\nOTHERTOWN CT 06000"));
    CHECK(rg_is(SBX_RG_PHONE, "401 555 0142"));
    CHECK(sbx_rgram_build(5, 0, 1, out, sizeof out, &err) == n && memcmp(buf, out, (size_t)n) == 0);

    /* The NTS check: MPG 1.3 example, ARL 25. */
    const char *arl = "ARL FORTY SIX X DO YOU WANT THE 304/BA EQUIPMENT QUERY THE SIX DASH B "
                      "TYPE IS NO LONGER AVAILABLE X CU ON 7013R5 73";
    uint8_t has_arl = 0;
    CHECK(sbx_rgram_count((const uint8_t *)arl, (uint32_t)strlen(arl), &has_arl) == 25);
    CHECK(has_arl == 1);
    CHECK(sbx_rgram_count(NULL, 0, NULL) == 0);

    /* A wrong check read in: kept, flagged. */
    char *chk = strstr(buf, " 12 ");
    CHECK(chk != NULL);
    if (chk) {
        chk[2] = '3';
        CHECK(sbx_rgram_parse((const uint8_t *)buf, (uint32_t)n, &err) == SBX_RG_W_CHECK_MISMATCH);
        CHECK(rg_is(SBX_RG_CHECK, "13"));
    }

    /* View, errors. */
    int v = sbx_rgram_view(24, out, sizeof out, &err);
    CHECK(v > 0);
    CHECK(sbx_rgram_view(19, out, sizeof out, &err) == -2);
    CHECK(sbx_rgram_build(7, 0, 1, out, sizeof out, &err) == -2);
    CHECK(sbx_rgram_set(SBX_RG_PRECEDENCE, "E") == SBX_TR_VALUE);
    CHECK(sbx_rgram_set(SBX_RG_HANDLING, "HXB") == SBX_TR_VALUE);
    CHECK(sbx_rgram_set(SBX_RG_DATE, "FEB 30") == SBX_TR_VALUE);
    CHECK(sbx_rgram_set(SBX_RG_NUMBER, "0") == SBX_TR_VALUE);
    CHECK(sbx_rgram_set(17, "") == SBX_TR_BAD_FIELD);
    CHECK(sbx_rgram_set(SBX_RG_STATION, "NOCALL") == SBX_TR_OK);
    CHECK(sbx_rgram_build(5, 0, 1, out, sizeof out, &err) == -1);
    CHECK(err.field == SBX_RG_F_STATION && err.kind == 1);
    const char *nobt = "NR 1 R W1AW 2 ANYTOWN RI DEC 20\nJANE EXAMPLE\n";
    CHECK(sbx_rgram_parse((const uint8_t *)nobt, (uint32_t)strlen(nobt), &err) == -1);
    CHECK(err.kind == 5 && err.field == SBX_RG_F_ADDRESS && err.line == 2);
    const char *badprec = "NR 1 Q W1AW 2 ANYTOWN RI DEC 20\n";
    CHECK(sbx_rgram_parse((const uint8_t *)badprec, (uint32_t)strlen(badprec), &err) == -1);
    CHECK(err.kind == 3 && err.line == 1);
}

int main(void)
{
    layout();
    ics213();
    radiogram();
    if (fails) {
        printf("test_traffic: %d failed\n", fails);
        return 1;
    }
    printf("test_traffic: all passed\n");
    return 0;
}
