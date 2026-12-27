/* emg_send: the EMERGENCY page's forms-over-packet and APRS-beacon pieces,
 * BUILT CLOSED (RC1 job 08). These check the pure text work and, above all,
 * that the master gate is closed and the module names no transmit path.
 * The page itself stays receive and logging only (tools/test_tx_paths.py);
 * opening these waits for Bruce's yes (docs/cloud/rc1-08-emergency-send.md). */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../app/dig_cfg2.h"
#include "../app/pkt_link.h"
#include "../app/emg_send.c"

/* the two limits must match the ones they are meant to fit */
_Static_assert(EMG_SEND_COMMENT_MAX == DIG_CFG2_COMMENT_MAX, "beacon comment fits an APRS comment");
_Static_assert(EMG_SEND_LINE == PKT_LINE, "a form line fits what the packet link sends");

/* the rules an APRS comment is held to (app/dig_cfg2.h dig_cfg2_comment_ok):
 * 1..DIG_CFG2_COMMENT_MAX printable ASCII, never '|' or '~' */
static int comment_ok(const char *s)
{
    int n = (int)strlen(s), i;

    if (n < 1 || n > DIG_CFG2_COMMENT_MAX)
        return 0;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];

        if (c < 0x20 || c > 0x7E || c == '|' || c == '~')
            return 0;
    }
    return 1;
}

static void closed(void)
{
    /* the one thing that matters most: it ships closed */
    CHECK_EQ(EMG_SEND_ENABLED, 0);
    CHECK_EQ(emg_send_enabled(), 0);
}

static void precedence(void)
{
    CHECK_STR(emg_prec_word(EMG_PREC_ROUTINE), "ROUTINE");
    CHECK_STR(emg_prec_word(EMG_PREC_WELFARE), "WELFARE");
    CHECK_STR(emg_prec_word(EMG_PREC_PRIORITY), "PRIORITY");
    CHECK_STR(emg_prec_word(EMG_PREC_EMERGENCY), "EMERGENCY");
    CHECK_STR(emg_prec_word(-1), "");
    CHECK_STR(emg_prec_word(EMG_PREC_N), "");
    CHECK_EQ(emg_prec_next(EMG_PREC_ROUTINE), EMG_PREC_WELFARE);
    CHECK_EQ(emg_prec_next(EMG_PREC_EMERGENCY), EMG_PREC_ROUTINE);
    CHECK_EQ(emg_prec_next(99), EMG_PREC_ROUTINE);      /* a damaged byte folds home */
}

static void beacon_comment(void)
{
    char out[64];
    int n;

    /* the word alone */
    n = emg_beacon_comment(EMG_PREC_EMERGENCY, 0, out, sizeof out);
    CHECK_STR(out, "EMERGENCY");
    CHECK_EQ(n, 9);
    CHECK(comment_ok(out));
    n = emg_beacon_comment(EMG_PREC_PRIORITY, "", out, sizeof out);
    CHECK_STR(out, "PRIORITY");
    CHECK_EQ(n, 8);

    /* the word and a message */
    emg_beacon_comment(EMG_PREC_WELFARE, "ALL SAFE", out, sizeof out);
    CHECK_STR(out, "WELFARE ALL SAFE");
    CHECK(comment_ok(out));

    /* leading, trailing and run-of spaces fold to one; never a trailing one */
    emg_beacon_comment(EMG_PREC_PRIORITY, "   need   water   ", out, sizeof out);
    CHECK_STR(out, "PRIORITY need water");
    CHECK(comment_ok(out));

    /* '|' and '~' (APRS's own) and control bytes become a space, folded */
    emg_beacon_comment(EMG_PREC_ROUTINE, "a|b~c\td", out, sizeof out);
    CHECK_STR(out, "ROUTINE a b c d");
    CHECK(comment_ok(out));

    /* clamped to EMG_SEND_COMMENT_MAX and never a trailing space */
    emg_beacon_comment(EMG_PREC_EMERGENCY, "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", out, sizeof out);
    CHECK_EQ((int)strlen(out), EMG_SEND_COMMENT_MAX);
    CHECK(comment_ok(out));
    CHECK(out[EMG_SEND_COMMENT_MAX - 1] != ' ');

    /* clamped to a small cap too, still valid, still no trailing space */
    n = emg_beacon_comment(EMG_PREC_PRIORITY, "need water now", out, 12);
    CHECK_EQ(n, 11);
    CHECK_EQ((int)strlen(out), 11);
    CHECK(out[10] != ' ');
    CHECK(comment_ok(out));

    /* a message that is all spaces/bad bytes: just the word */
    emg_beacon_comment(EMG_PREC_ROUTINE, "   ~|~  ", out, sizeof out);
    CHECK_STR(out, "ROUTINE");

    /* refusals */
    CHECK_EQ(emg_beacon_comment(-1, "x", out, sizeof out), -1);
    CHECK_EQ(emg_beacon_comment(EMG_PREC_N, "x", out, sizeof out), -1);
    CHECK_EQ(emg_beacon_comment(EMG_PREC_ROUTINE, "x", out, 1), -1);
}

/* gather the emitted lines */
#define MAXL 64
static char lines[MAXL][EMG_SEND_LINE + 1];
static int nlines;

static void grab(void *ctx, const char *line)
{
    (void)ctx;
    if (nlines < MAXL) {
        int i = 0;

        for (; line[i] && i < EMG_SEND_LINE; i++)
            lines[nlines][i] = line[i];
        lines[nlines][i] = 0;
    }
    nlines++;
}

static int run(const char *s)
{
    nlines = 0;
    return emg_form_lines(s, (int)strlen(s), grab, 0);
}

static void form_lines(void)
{
    char longline[200];
    int r, i;

    /* a short ICS-213-style body, LF ends */
    r = run("ICS-213 GENERAL MESSAGE\nTO NAME: Jane Example\nMESSAGE:\nNeed water\nEND ICS-213");
    CHECK_EQ(r, 5);
    CHECK_EQ(nlines, 5);
    CHECK_STR(lines[0], "ICS-213 GENERAL MESSAGE");
    CHECK_STR(lines[1], "TO NAME: Jane Example");
    CHECK_STR(lines[4], "END ICS-213");

    /* CR LF ends: the CR is stripped, not a stray byte */
    r = run("A\r\nB\r\n");
    CHECK_EQ(r, 2);
    CHECK_STR(lines[0], "A");
    CHECK_STR(lines[1], "B");

    /* a blank line in the middle is kept; a trailing newline adds none */
    r = run("one\n\ntwo\n");
    CHECK_EQ(r, 3);
    CHECK_STR(lines[0], "one");
    CHECK_STR(lines[1], "");
    CHECK_STR(lines[2], "two");

    /* two trailing newlines do make one trailing blank line */
    r = run("x\n\n");
    CHECK_EQ(r, 2);
    CHECK_STR(lines[1], "");

    /* no final newline: the last partial line still comes out */
    r = run("tail");
    CHECK_EQ(r, 1);
    CHECK_STR(lines[0], "tail");

    /* non-printable bytes are dropped (never sent raw) */
    r = run("a\x01\x02 b");
    CHECK_EQ(r, 1);
    CHECK_STR(lines[0], "a b");

    /* a line longer than EMG_SEND_LINE wraps on a space */
    for (i = 0; i < 90; i++)
        longline[i] = 'a';
    longline[40] = ' ';                 /* a space to break on */
    longline[90] = 0;
    r = run(longline);
    CHECK_EQ(r, 2);
    CHECK_EQ((int)strlen(lines[0]), 40);
    CHECK_EQ((int)strlen(lines[1]), 49);        /* the 49 after the space */
    CHECK(strlen(lines[0]) <= EMG_SEND_LINE);
    CHECK(strlen(lines[1]) <= EMG_SEND_LINE);

    /* a word longer than a line is hard-split, nothing lost */
    for (i = 0; i < 180; i++)
        longline[i] = 'b';
    longline[180] = 0;
    r = run(longline);
    CHECK_EQ(r, 3);                     /* 80 + 80 + 20 */
    CHECK_EQ((int)strlen(lines[0]), EMG_SEND_LINE);
    CHECK_EQ((int)strlen(lines[1]), EMG_SEND_LINE);
    CHECK_EQ((int)strlen(lines[2]), 20);

    /* counting only (emit NULL) gives the same count */
    CHECK_EQ(emg_form_lines("a\nb\nc", 5, 0, 0), 3);

    /* empty input: no lines */
    CHECK_EQ(emg_form_lines("", 0, grab, 0), 0);

    /* bad arguments */
    CHECK_EQ(emg_form_lines(0, 0, grab, 0), -1);
    CHECK_EQ(emg_form_lines("x", -1, grab, 0), -1);

    /* too many lines is refused, not sent without end */
    {
        static char many[EMG_SEND_LINES_MAX * 2 + 10];
        int p = 0;

        for (i = 0; i < EMG_SEND_LINES_MAX + 5; i++) {
            many[p++] = 'x';
            many[p++] = '\n';
        }
        many[p] = 0;
        CHECK_EQ(emg_form_lines(many, p, 0, 0), -1);
    }
}

static void peer(void)
{
    CHECK_EQ(emg_peer_ok("W1BAW"), 1);
    CHECK_EQ(emg_peer_ok("W1BAW-1"), 1);
    CHECK_EQ(emg_peer_ok("Q0ABC-15"), 1);
    CHECK_EQ(emg_peer_ok("K1ABC-0"), 1);
    CHECK_EQ(emg_peer_ok("ABCDEF"), 1);         /* six characters */
    CHECK_EQ(emg_peer_ok(""), 0);
    CHECK_EQ(emg_peer_ok(0), 0);
    CHECK_EQ(emg_peer_ok("-1"), 0);             /* no base */
    CHECK_EQ(emg_peer_ok("ABCDEFG"), 0);        /* too long */
    CHECK_EQ(emg_peer_ok("W1BAW-16"), 0);       /* SSID out of range */
    CHECK_EQ(emg_peer_ok("W1BAW-01"), 0);       /* leading-zero two-digit SSID */
    CHECK_EQ(emg_peer_ok("W1BAW-"), 0);         /* a dash with no SSID */
    CHECK_EQ(emg_peer_ok("W1.AW"), 0);          /* a bad character */
    CHECK_EQ(emg_peer_ok("W1BAW-1-2"), 0);      /* a second dash */
}

int main(void)
{
    closed();
    precedence();
    beacon_comment();
    form_lines();
    peer();
    return check_done("test_emg_send");
}
