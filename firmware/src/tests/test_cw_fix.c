/* Decoded Morse put right for the coach (app/cw_fix.c), and whole overs sent
 * with a bad fist read by it (app/cw_coach.c). */
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "../app/cw_fix.c"

static const char *fixed(const char *a, const char *b, const char *d, int free, int *used)
{
    static char out[CWC_TEXT], rest[CWC_TEXT];
    const char *w[3] = { a, b, d };

    *used = cw_fix_word(w, d ? 3 : b ? 2 : 1, "W1BAW", "K1ABC", free, out, sizeof out, rest);
    return out;
}

static void test_far(void)
{
    CHECK_EQ(cw_fix_far("DE", "DE", 2), 0);
    CHECK_EQ(cw_fix_far("TIE", "DE", 2), 1);
    CHECK_EQ(cw_fix_far("NI", "DE", 2), 2);
    CHECK_EQ(cw_fix_far("D E", "DE", 2), 1);
    CHECK_EQ(cw_fix_far("5C", "5NN", 2), 1);
    CHECK_EQ(cw_fix_far("W1TSAW", "W1BAW", 4), 1);
    CHECK_EQ(cw_fix_far("W1B*W", "W1BAW", 4), 2);
    CHECK_EQ(cw_fix_far("W1BAR", "W1BAW", 4), 3);
    CHECK_EQ(cw_fix_far("W1BAR", "W1BAW", 2), 3);
    CHECK_EQ(cw_fix_far("", "W1BAW", 2), 3);
    CHECK_EQ(cw_fix_far("Q?", "QTH", 2), 3);
}

static void test_one(void)
{
    int n;

    CHECK_STR(fixed("W1TSAW", 0, 0, 0, &n), "W1BAW");
    CHECK_STR(fixed("W1", "BAW", "DE", 0, &n), "W1BAW");
    CHECK_EQ(n, 2);
    CHECK_STR(fixed("K1A", "BC", "K", 0, &n), "K1ABC");
    CHECK_EQ(n, 2);
    CHECK_STR(fixed("TIE", "K1ABC", 0, 0, &n), "DE");
    CHECK_STR(fixed("TIE", "RED", 0, 0, &n), "TIE");        /* no call after it: a word */
    CHECK_STR(fixed("5C", 0, 0, 0, &n), "5NN");
    CHECK_STR(fixed("NNQ", 0, 0, 0, &n), "CQ");
    CHECK_STR(fixed("C", "Q", "CQ", 0, &n), "CQ");
    CHECK_EQ(n, 2);
    CHECK_STR(fixed("S", "K", 0, 0, &n), "SK");
    /* other stations stay other stations */
    CHECK_STR(fixed("W1BAR", 0, 0, 0, &n), "W1BAR");
    CHECK_STR(fixed("K1ABD", "K", 0, 0, &n), "K1ABD");
    CHECK_STR(fixed("W2BAW", 0, 0, 0, &n), "W2BAW");
    CHECK_STR(fixed("N1ABC", "K", 0, 0, &n), "N1ABC");
    /* right words stay */
    CHECK_STR(fixed("MARS", 0, 0, 0, &n), "MARS");
    CHECK_STR(fixed("VA", "K", 0, 0, &n), "VA");
    CHECK_STR(fixed("K", "N", 0, 0, &n), "K");
    CHECK_EQ(n, 1);
    CHECK_STR(fixed("339", 0, 0, 0, &n), "339");
    CHECK_STR(fixed("5C", 0, 0, 1, &n), "5C");              /* a name or a town is due */
    CHECK_STR(fixed("W1TSAW", 0, 0, 1, &n), "W1BAW");
}

static void test_split(void)
{
    char out[CWC_TEXT], rest[CWC_TEXT], m[CWC_CALL];
    const char *w = "DEK1ABC";

    cw_fix_word(&w, 1, "W1BAW", "", 0, out, sizeof out, rest);
    CHECK_STR(out, "DE");
    CHECK_STR(rest, "K1ABC");
    w = "W1BAWDE";
    cw_fix_word(&w, 1, "W1BAW", "", 0, out, sizeof out, rest);
    CHECK_STR(out, "W1BAW");
    CHECK_STR(rest, "DE");
    w = "5NN5NN";
    cw_fix_word(&w, 1, "W1BAW", "", 0, out, sizeof out, rest);
    CHECK_STR(out, "5NN");
    CHECK_STR(rest, "5NN");
    w = "DELAWARE";
    cw_fix_word(&w, 1, "W1BAW", "", 0, out, sizeof out, rest);
    CHECK_STR(out, "DELAWARE");
    CHECK_STR(rest, "");
    CHECK(cw_fix_merge("K1A*C", "K*ABC", m, sizeof m));
    CHECK_STR(m, "K1ABC");
    CHECK(!cw_fix_merge("K1A*C", "K*ABD", m, sizeof m));
    CHECK(!cw_fix_merge("K1A*C", "K1A*C", m, sizeof m));    /* the same hole in both */
    CHECK(!cw_fix_merge("K1ABC", "K1AB", m, sizeof m));
}

/* ------------------------------------------------- a whole over, a bad fist */

static unsigned seed = 1;
static int chance(int percent)
{
    seed = seed * 1103515245u + 12345u;
    return (int)((seed >> 16) % 100) < percent;
}

/* @text as a decoder prints it when @percent of the gaps are a size wrong */
static void bad_fist(const char *text, int percent, char *out)
{
    static char s[2000];
    char one[8];
    int n = 0, k = 0;

    for (; *text; text++) {             /* as sound(), without its limit */
        const char *c;

        if (*text == ' ') {
            s[n++] = ' ';
            continue;
        }
        c = *text >= 'A' && *text <= 'Z' ? letters[*text - 'A'] : digits[*text - '0'];
        if (n && s[n - 1] != ' ')
            s[n++] = '|';
        while (*c) {
            s[n++] = *c++;
            if (*c && chance(percent) && chance(30))
                s[n++] = '|';           /* too long a gap within a character: rarer */
        }
    }
    s[n] = 0;
    for (int i = 0; i <= n; i++) {
        char c = s[i];

        if (c == '|' && chance(percent))
            c = chance(50) ? ' ' : 0;
        else if (c == ' ' && s[i + 1] && chance(percent / 2))
            c = '|';
        if (!c && i < n)
            continue;
        if (c == '.' || c == '-') {
            if (k < 7)
                one[k++] = c;
            continue;
        }
        if (k) {
            char ch = '*';

            one[k] = 0;
            k = 0;
            for (int j = 0; j < 36; j++)
                if (!strcmp(one, j < 26 ? letters[j] : digits[j - 26]))
                    ch = (char)(j < 26 ? 'A' + j : '0' + j - 26);
            *out++ = ch;
        }
        if (c == ' ')
            *out++ = ' ';
    }
    *out = 0;
}

static int right(int percent, int runs)
{
    static char t[1000];
    int ok = 0;

    for (int i = 0; i < runs; i++) {
        struct cw_coach_heard h;
        struct cw_coach_qso q = { 1, 1, "K1ABC", 0 };
        int good_ones = 1;

        cw_coach_clear(&h);
        bad_fist("CQ CQ CQ DE K1ABC K1ABC K1ABC K ", percent, t);
        cw_coach_read(&h, "W1BAW", t);
        good_ones &= !strcmp(h.call, "K1ABC");
        strcpy(h.call, "K1ABC");        /* taken by the operator, typed if need be */
        bad_fist("W1BAW DE K1ABC R TNX CALL UR RST 5NN 5NN NAME BOB BOB BK ", percent, t);
        cw_coach_read(&h, "W1BAW", t);
        good_ones &= !strcmp(h.rst, "599") && h.to_me;
        h.quiet = 1;
        {
            int a = cw_coach_advice(&h, &q, "W1BAW");

            good_ones &= a == CWA_SEND_REPORT || a == CWA_QUIET;
        }
        ok += good_ones;
    }
    return ok * 100 / runs;
}

static void test_fist(void)
{
    int r0 = right(0, 50), r3 = right(3, 2000), r6 = right(6, 2000), r10 = right(10, 2000);

    printf("whole contacts read right: %d %% with a clean fist, %d %% with 3 %% of the gaps wrong, %d %% at 6 %%, %d %% at 10 %%\n",
           r0, r3, r6, r10);
    CHECK_EQ(r0, 100);
    CHECK(r3 >= 90);
    CHECK(r6 >= 75);
}

/* any words: never out of bounds, at least one used up */
static void test_noise(void)
{
    static const char set[] = "ETIANMSURWDKGO*5CQ/B1N9?";
    char w[3][CWC_TEXT], out[CWC_TEXT], rest[CWC_TEXT];
    const char *p[3] = { w[0], w[1], w[2] };
    int bad = 0;

    for (int k = 0; k < 40000; k++) {
        int n = 1 + k % 3, used;

        for (int j = 0; j < 3; j++) {
            int len = 1;

            for (; len < (int)sizeof w[0] - 1 && chance(75); len++)
                ;
            for (int i = 0; i < len; i++) {
                chance(1);
                w[j][i] = set[(seed >> 16) % (sizeof set - 1)];
            }
            w[j][len] = 0;
        }
        used = cw_fix_word(p, n, "W1BAW", k & 1 ? "K1ABC" : "", k & 4, out, sizeof out, rest);
        bad += used < 1 || used > n || !out[0] || strlen(out) >= sizeof out || strlen(rest) >= sizeof rest;
        bad += rest[0] && strlen(rest) >= strlen(w[0]);     /* it always gets shorter */
    }
    CHECK_EQ(bad, 0);
}

int main(void)
{
    test_far();
    test_one();
    test_split();
    test_fist();
    test_noise();
    return check_done("test_cw_fix");
}
