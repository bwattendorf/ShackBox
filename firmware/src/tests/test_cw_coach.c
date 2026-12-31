/* The CW page's coach (app/cw_coach.c): what it takes from decoded text and
 * what it advises, a whole contact either way, and text no one planned. */
#include <string.h>
#include "host.h"
#include "../app/cw_coach.h"

#define ME "W1BAW"

static struct cw_coach_heard rd(const char *t)
{
    struct cw_coach_heard h;

    cw_coach_clear(&h);
    cw_coach_read(&h, ME, t);
    return h;
}

static int adv(const struct cw_coach_heard *h, int answer, int step, const char *call, int waiting)
{
    struct cw_coach_qso q = { answer, step, call, waiting };

    return cw_coach_advice(h, &q, ME);
}

static void test_calls(void)
{
    static const char *const good[] = { "K1ABC", "W1BAW", "JA1XYZ", "3DA0RS", "K1ABC/P", "VE3/W1ABC", "HB9GZL", "G4X", "OH2BH/7" };
    static const char *const bad[] = { "", "CQ", "599", "5NN", "73", "UR599", "K", "BK", "TNX", "/P", "K1ABC/", "1ST", "K1",
                                       "K1ABCDE", "K1A?C", "QRL?", "ABCDEFGHIJK1A" };

    for (unsigned i = 0; i < sizeof good / sizeof good[0]; i++)
        CHECK(cw_coach_is_call(good[i], (int)strlen(good[i])));
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK(!cw_coach_is_call(bad[i], (int)strlen(bad[i])));
}

static void test_heard(void)
{
    struct cw_coach_heard h = rd("CQ CQ CQ DE K1ABC K1ABC K ");

    CHECK_STR(h.call, "K1ABC");
    CHECK(h.cq && h.ended && !h.to_me && !h.to_other && !h.kn);
    CHECK_STR(h.last, "K");
    h = rd("CQ DE K1AB");                                   /* the last word may not be all of it */
    CHECK_STR(h.call, "");
    h = rd("w1baw de k1abc = tnx call ur rst 57n 579 = name is tom tom = qth hr new york bk ");
    CHECK_STR(h.call, "K1ABC");
    CHECK_STR(h.rst, "579");
    CHECK_STR(h.name, "TOM");
    CHECK_STR(h.qth, "NEW YORK");
    CHECK(h.to_me && h.report && h.ended && !h.cq);
    h = rd("K9XYZ DE K1ABC UR 599 KN ");
    CHECK(h.to_other && !h.to_me && h.kn);
    /* a new over: the last one's flags gone, what was learnt kept */
    h = rd("W1BAW DE K1ABC UR 559 OP ANN BK R TU 73 SK ");
    CHECK(h.end && !h.to_me && !h.report);
    CHECK_STR(h.name, "ANN");
    CHECK_STR(h.rst, "559");
    h = rd("K1ABC K1ABC ");                                 /* an answer with no DE */
    CHECK_STR(h.call, "K1ABC");
    h = rd("QTH NH NH NAME BO ");
    CHECK_STR(h.qth, "NH");
    CHECK_STR(h.name, "BO");
    h = rd("W1BAW W1BAW ");                                 /* our own call is never theirs */
    CHECK_STR(h.call, "");
    h = rd("DE W1BAW ");
    CHECK_STR(h.call, "");
    h = rd("NAME K ");
    CHECK_STR(h.name, "");
    /* read again as the text grows: the same, not twice */
    cw_coach_clear(&h);
    cw_coach_read(&h, ME, "CQ DE K1ABC K ");
    cw_coach_read(&h, ME, "CQ DE K1ABC K W1BAW DE K1ABC UR 449 ");
    CHECK(h.to_me && h.report && !h.ended && !h.cq);
    CHECK_STR(h.rst, "449");
    cw_coach_clear(&h);
    cw_coach_read(&h, "", "CQ DE K1ABC K ");                /* no call of ours set */
    CHECK_STR(h.call, "K1ABC");
}

static void test_answer(void)
{
    struct cw_coach_heard h = rd("E E T ");

    CHECK_EQ(adv(&h, 1, 0, "", 0), CWA_LISTEN);
    h = rd("CQ CQ ");
    CHECK_EQ(adv(&h, 1, 0, "", 0), CWA_LISTEN);
    h = rd("CQ CQ DE K1ABC ");
    CHECK_EQ(adv(&h, 1, 0, "", 0), CWA_TAKE);
    CHECK_EQ(adv(&h, 1, 0, "K1ABC", 0), CWA_HOLD);          /* never over them */
    h = rd("CQ CQ DE K1ABC K1ABC K ");
    CHECK_EQ(adv(&h, 1, 0, "K1ABC", 0), CWA_SEND_CALL);
    CHECK_EQ(adv(&h, 1, 1, "K1ABC", 1), CWA_WAIT_REPORT);   /* and what comes next */
    CHECK_EQ(adv(&h, 1, 2, "K1ABC", 1), CWA_WAIT_73);
    CHECK_EQ(adv(&h, 0, 2, "K1ABC", 1), CWA_WAIT_REPORT);
    CHECK_EQ(adv(&h, 1, 1, "K1ABC", 0), CWA_NO_ANSWER);
    h = rd("K9XYZ DE K1ABC UR 599 ");
    CHECK_EQ(adv(&h, 1, 1, "K1ABC", 0), CWA_BUSY);
    CHECK_EQ(adv(&h, 1, 0, "K1ABC", 0), CWA_BUSY);
    h = rd("W1BAW DE K1ABC UR 579 579 ");
    CHECK_EQ(adv(&h, 1, 1, "K1ABC", 0), CWA_HOLD);
    h = rd("W1BAW DE K1ABC UR 579 579 BK ");
    CHECK_EQ(adv(&h, 1, 1, "K1ABC", 0), CWA_SEND_REPORT);
    h = rd("W1BAW DE K1ABC R TNX K ");
    CHECK_EQ(adv(&h, 1, 2, "K1ABC", 0), CWA_SEND_73);
    h = rd("R TU 73 SK ");
    CHECK_EQ(adv(&h, 1, 2, "K1ABC", 0), CWA_BYE);
    CHECK_EQ(adv(&h, 1, 3, "K1ABC", 0), CWA_DONE);
    h = rd("W1BAW DE K1ABC AGN AGN K ");
    CHECK_EQ(adv(&h, 1, 2, "K1ABC", 0), CWA_AGAIN);
    h = rd("PSE QRS K ");
    CHECK_EQ(adv(&h, 1, 1, "K1ABC", 0), CWA_SLOWER);
}

/* they stopped with no K; and they are further than the page */
static void test_next_part(void)
{
    struct cw_coach_heard h = rd("W1BAW DE K1ABC UR 579 579 ");

    CHECK_EQ(adv(&h, 1, 1, "K1ABC", 0), CWA_HOLD);
    h.quiet = 1;
    CHECK_EQ(adv(&h, 1, 1, "K1ABC", 0), CWA_QUIET);
    CHECK(cw_coach_quiet_ms(0) == 3000 && cw_coach_quiet_ms(25) == 3000 && cw_coach_quiet_ms(8) == 4200);
    /* our call went out by hand: they answer it, the page still shows it */
    h = rd("CQ DE K1ABC K W1BAW DE K1ABC UR 579 BK ");
    CHECK_EQ(adv(&h, 1, 0, "K1ABC", 0), CWA_GO_NEXT);
    h = rd("W1BAW DE K1ABC K ");
    CHECK_EQ(adv(&h, 0, 0, "", 0), CWA_GO_NEXT);
    /* the report too */
    h = rd("W1BAW DE K1ABC UR 579 BK W1BAW DE K1ABC R TU 73 SK ");
    CHECK_EQ(adv(&h, 1, 1, "K1ABC", 0), CWA_GO_NEXT);
    CHECK_EQ(adv(&h, 1, 2, "K1ABC", 0), CWA_BYE);
}

/* garbled, as a bad fist or fading leaves it */
static void test_garbled(void)
{
    struct cw_coach_heard h = rd("NNQ C Q TIE K1ABC K1ABC K ");

    CHECK(h.cq && h.ended);
    CHECK_STR(h.call, "K1ABC");
    h = rd("W1TSAW DEK1ABC UR 5C 5NN NAMEBOB K ");
    CHECK(h.to_me && h.report);
    CHECK_STR(h.rst, "599");
    h = rd("CQ DE K1A*C K*ABC K ");
    CHECK_STR(h.call, "K1ABC");
    CHECK(h.guess);
    h = rd("CQ DE K1A*C K*ABC K1ABC K1ABC K ");
    CHECK(!h.guess);
    h = rd("CQ DE K1A*C K ");
    CHECK_STR(h.call, "");
    /* a town is a town */
    h = rd("QTH VA VA K ");
    CHECK_STR(h.qth, "VA");
    CHECK(!h.end);
    h = rd("W1BAR DE K1ABC UR 599 K ");                     /* one letter from our call: not us */
    CHECK(h.to_other && !h.to_me);
}

static void test_run(void)
{
    struct cw_coach_heard h = rd("");

    CHECK_EQ(adv(&h, 0, 0, "", 0), CWA_RUN_CQ);
    CHECK_EQ(adv(&h, 0, 1, "", 1), CWA_WAIT);
    CHECK_EQ(adv(&h, 0, 1, "", 0), CWA_NO_ANSWER);
    h = rd("W1BAW DE K1ABC K1ABC ");
    CHECK_EQ(adv(&h, 0, 1, "", 0), CWA_TAKE);
    CHECK_EQ(adv(&h, 0, 1, "K1ABC", 0), CWA_HOLD);
    h = rd("W1BAW DE K1ABC K1ABC K ");
    CHECK_EQ(adv(&h, 0, 1, "K1ABC", 0), CWA_SEND_REPORT);
    h = rd("DE K1ABC UR 599 BK ");
    CHECK_EQ(adv(&h, 0, 2, "K1ABC", 0), CWA_SEND_73);
    {
        struct cw_coach_qso q = { 0, 0, "", 0 };

        CHECK_EQ(cw_coach_advice(&h, &q, ""), CWA_NO_CALL_OF_MINE);
    }
}

/* what they sent before our message is not the answer to it */
static void test_mark(void)
{
    struct cw_coach_mark m;
    struct cw_coach_heard h = rd("W1BAW DE K1ABC UR 579 BK ");
    int best = 0;
    char was[CWC_CALL] = "";

    cw_coach_mark(&m, &h);
    CHECK(!cw_coach_answered(&m, &h));
    h = rd("W1BAW DE K1ABC UR 579 BK R");                   /* a word not all here yet */
    CHECK(!cw_coach_answered(&m, &h));
    h = rd("W1BAW DE K1ABC UR 579 BK R ");
    CHECK(cw_coach_answered(&m, &h));
    /* the report: their strength while they sent, not after */
    h = rd("CQ ");
    cw_coach_level(&best, was, &h, 25);
    h = rd("CQ DE K1ABC K ");
    cw_coach_level(&best, was, &h, 3);
    CHECK_EQ(best, 25);
    h = rd("CQ DE K1ABC K CQ DE K9XYZ ");
    cw_coach_level(&best, was, &h, 8);
    CHECK_EQ(best, 8);
}

static void test_words(void)
{
    static const char t[] = "KN=only the station called may answer|K=go ahead|AGN=again";
    char o[64], s[6];

    CHECK(cw_coach_meaning(t, "K", o, sizeof o));
    CHECK_STR(o, "go ahead");
    CHECK(cw_coach_meaning(t, "AGN", o, sizeof o));
    CHECK_STR(o, "again");
    CHECK(!cw_coach_meaning(t, "AG", o, sizeof o));
    CHECK(!cw_coach_meaning(t, "", o, sizeof o));
    CHECK(!cw_coach_meaning(t, "again", o, sizeof o));
    CHECK(cw_coach_meaning(t, "KN", s, sizeof s));
    CHECK_STR(s, "only ");
    CHECK_STR(cw_coach_rst(30), "599");
    CHECK_STR(cw_coach_rst(12), "579");
    CHECK_STR(cw_coach_rst(7), "559");
    CHECK_STR(cw_coach_rst(-3), "339");
}

/* any text: ended strings, an advice there is, never out of bounds (SAN=1) */
static void test_noise(void)
{
    static const char set[] = "EEETTIANMSUDK CQQRSDE5N97 3?/<>=,.W1BAWKJ";
    static char t[700];
    unsigned seed = 7;
    int bad = 0;

    for (int k = 0; k < 20000; k++) {
        struct cw_coach_heard h;
        int n = k % (int)(sizeof t - 1);

        for (int i = 0; i < n; i++) {
            seed = seed * 1103515245u + 12345u;
            t[i] = set[(seed >> 16) % (sizeof set - 1)];
        }
        t[n] = 0;
        cw_coach_clear(&h);
        cw_coach_read(&h, ME, t);
        bad += strlen(h.call) >= sizeof h.call || strlen(h.rst) > 3 || strlen(h.name) >= sizeof h.name ||
               strlen(h.qth) >= sizeof h.qth || strlen(h.last) >= sizeof h.last;
        bad += h.call[0] && !cw_coach_is_call(h.call, (int)strlen(h.call));
        for (int s = 0; s < 4; s++)
            for (int a = 0; a < 2; a++) {
                int r = adv(&h, a, s, k & 1 ? "K1ABC" : "", 0);

                bad += r < 0 || r >= CWA_N;
                /* told to send only when their over has ended, or nothing is being sent */
                bad += (r == CWA_SEND_CALL || r == CWA_SEND_REPORT || r == CWA_SEND_73) && h.words && !h.ended;
            }
    }
    CHECK_EQ(bad, 0);
}

int main(void)
{
    test_calls();
    test_heard();
    test_answer();
    test_run();
    test_next_part();
    test_garbled();
    test_mark();
    test_words();
    test_noise();
    return check_done("test_cw_coach");
}
