/* The RTTY, PSK and KEYER pages' text macros (app/macro_set.c) on
 * shackbox-modes' PC build (src/Makefile TEST_SRC_macro_set): the macros
 * live only in the memory lent (refused without it, too little of it,
 * after it is given back), the shipped CQ, REPLY and 73 of each mode,
 * the tokens filled from the station and the contact, a token with no
 * value refused (never half a message), the time from the GPS's Unix
 * seconds, a macro's line breaks made one line. Nothing here sends: no
 * send call is linked. Made-up call signs only. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "../app/macro_set.c"

#ifdef MACRO_NO_LIB
/* no library: every call refused */
uint32_t sbx_macro_work_size(void) { return 0; }
int sbx_macro_work_init(void *mem, uint32_t len) { return -1; }
void sbx_macro_work_done(void *work) {}
int sbx_macro_get_in(void *w, int mode, int slot, char *l, int lc, char *t, int tc) { return SBX_MACRO_E_WORK; }
int sbx_macro_expand_in(void *w, int mode, int slot, const struct sbx_macro_ctx *c, char *o, int cap, int *at)
{ return SBX_MACRO_E_WORK; }
#endif

#define T0 1798000000u                  /* 2026-12-23 04:26:40 UTC */

static void one_line(void)
{
    char s[64];

    strcpy(s, "\nCQ CQ DE N0CALL\nK\n");
    macro_set_one_line(s);
    CHECK_STR(s, "CQ CQ DE N0CALL K");
    strcpy(s, "  A \r\n  B  ");
    macro_set_one_line(s);
    CHECK_STR(s, "A B");
    strcpy(s, "\n\n");
    macro_set_one_line(s);
    CHECK_STR(s, "");
}

static void ctx(void)
{
    struct sbx_macro_ctx c;

    macro_set_ctx(&c, "N0CALL", "FN42", "K1ABC", "599", 7, T0);
    CHECK_STR(c.mycall, "N0CALL");
    CHECK_STR(c.call, "K1ABC");
    CHECK_STR(c.rst, "599");
    CHECK_STR(c.grid, "FN42");
    CHECK_EQ(c.serial, 7);
    CHECK(c.myname == 0 && c.qth == 0 && c.name == 0);
    CHECK_EQ(c.year, 2026);
    CHECK_EQ(c.month, 12);
    CHECK_EQ(c.day, 23);
    CHECK_EQ(c.hour, 4);
    CHECK_EQ(c.minute, 26);
    macro_set_ctx(&c, "", 0, "", "", 0, 0);
    CHECK(c.mycall == 0 && c.grid == 0 && c.call == 0 && c.rst == 0);
    CHECK_EQ(c.year, 0);                /* no clock: <UTC> has no value */
    macro_set_ctx(&c, "N0CALL", 0, 0, 0, 0, 951782400u);   /* 2000-02-29 00:00 */
    CHECK(c.year == 2000 && c.month == 2 && c.day == 29 && c.hour == 0 && c.minute == 0);
    macro_set_ctx(&c, "N0CALL", 0, 0, 0, 0, 86399u);       /* 1970-01-01 23:59 */
    CHECK(c.year == 1970 && c.month == 1 && c.day == 1 && c.hour == 23 && c.minute == 59);
}

#ifndef MACRO_NO_LIB

static void lent(void)
{
    struct macro_set m;
    struct sbx_macro_ctx c;
    uint32_t n = macro_set_bytes();
    char *mem = malloc(n + 1), label[SBX_MACRO_LABEL_MAX + 1], t[SBX_MACRO_TEXT_MAX + 1];

    CHECK(n > 1000 && n < 8 * 1024);
    CHECK(mem != 0);
    if (!mem)
        return;
    /* no memory, too little: nothing, every call refused, never a crash */
    CHECK_EQ(macro_set_open(&m, 0, n), -1);
    CHECK(m.work == 0);
    CHECK_EQ(macro_set_open(&m, mem + 1, n - 1), -1);
    CHECK(m.work == 0);
    CHECK(macro_set_label(&m, SBX_MACRO_RTTY, 0, label) < 0 && !label[0]);
    macro_set_ctx(&c, "N0CALL", "FN42", "K1ABC", "599", 1, T0);
    CHECK_EQ(macro_set_text(&m, SBX_MACRO_RTTY, 0, &c, t, sizeof t), SBX_MACRO_E_WORK);
    CHECK_STR(t, "");
    CHECK(macro_set_close(&m) == 0);
    /* lent at an odd address: the shipped set */
    CHECK_EQ(macro_set_open(&m, mem + 1, n), 0);
    {
        static const int modes[] = { SBX_MACRO_RTTY, SBX_MACRO_PSK, SBX_MACRO_CW };
        static const char *const labels[] = { "CQ", "REPLY", "73" };

        for (int i = 0; i < 3; i++) {
            for (int s = 0; s < 3; s++) {
                CHECK_EQ(macro_set_label(&m, modes[i], s, label), 0);
                CHECK_STR(label, labels[s]);
            }
            for (int s = 3; s < MACRO_SLOTS; s++) {
                CHECK_EQ(macro_set_label(&m, modes[i], s, label), 0);
                CHECK_STR(label, "");   /* empty: no key */
            }
            CHECK(macro_set_label(&m, modes[i], MACRO_SLOTS, label) < 0);
            CHECK(macro_set_label(&m, modes[i], -1, label) < 0);
        }
    }
    /* CQ: our call; 73: theirs too */
    CHECK(macro_set_text(&m, SBX_MACRO_RTTY, 0, &c, t, sizeof t) > 0);
    macro_set_one_line(t);
    CHECK_STR(t, "CQ CQ CQ DE N0CALL N0CALL N0CALL CQ CQ CQ DE N0CALL N0CALL N0CALL K");
    CHECK(macro_set_text(&m, SBX_MACRO_CW, 2, &c, t, sizeof t) > 0);
    CHECK_STR(t, "K1ABC TNX FER QSO 73 DE N0CALL <SK>");
    CHECK(macro_set_text(&m, SBX_MACRO_PSK, 2, &c, t, sizeof t) > 0);
    CHECK(strstr(t, "K1ABC tnx for the QSO, 73!") != 0);
    /* REPLY needs our name and QTH: refused whole, nothing to send */
    CHECK_EQ(macro_set_text(&m, SBX_MACRO_CW, 1, &c, t, sizeof t), SBX_MACRO_E_EMPTY);
    CHECK_STR(t, "");
    /* no contact: 73 refused; an empty slot refused */
    macro_set_ctx(&c, "N0CALL", "FN42", "", "", 0, 0);
    CHECK_EQ(macro_set_text(&m, SBX_MACRO_RTTY, 2, &c, t, sizeof t), SBX_MACRO_E_EMPTY);
    CHECK(macro_set_text(&m, SBX_MACRO_RTTY, 5, &c, t, sizeof t) < 0);
    CHECK_STR(t, "");
    CHECK(macro_set_text(&m, SBX_MACRO_RTTY, 0, &c, t, 8) == SBX_MACRO_E_LONG);   /* too small: nothing */
    CHECK_STR(t, "");
    CHECK_EQ(macro_set_text(&m, SBX_MACRO_RTTY, 0, &c, t, 0), SBX_MACRO_E_LONG);
    /* given back: the same memory, every call refused after */
    CHECK(macro_set_close(&m) == mem + 1);
    CHECK(m.work == 0);
    {
        struct macro_set stale = { mem + 1, mem + 1 };    /* a copy kept past close */

        CHECK(macro_set_label(&stale, SBX_MACRO_RTTY, 0, label) < 0);
        CHECK_EQ(macro_set_text(&stale, SBX_MACRO_RTTY, 0, &c, t, sizeof t), SBX_MACRO_E_WORK);
    }
    CHECK(macro_set_close(&m) == 0);    /* twice: nothing */
    free(mem);
}

#endif

int main(void)
{
    one_line();
    ctx();
#ifdef MACRO_NO_LIB
    printf("test_macro_set: shackbox-modes' PC build not found (SBX_MODES_LIB): the library's parts not checked\n");
#else
    lent();
#endif
    return check_done("test_macro_set");
}
