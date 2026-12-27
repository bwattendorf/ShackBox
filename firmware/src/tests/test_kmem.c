/* kmem.c: KEYER.TXT's lines into the memories and back, and the send
 * path, run with drivers/cw_key.c itself: nothing is queued or asked
 * while Transmit is OFF (tx_guard says so first); with it ON the text goes
 * to CW's keyer and the transmission is asked for by radio_tx_ask(
 * CW_KEY_ASK_S, TXG_SRC_CW) once, and by nothing else. The libraries
 * (sbx_kmem_*, sbx_cw_*) are stand-ins here: the kmem one keeps the text
 * and fills {CALL} only, the keyer one records what it was given; their
 * own tests cover their rules (test_cw_key the keying).
 * Made-up calls only (N0CALL, K1ABC). */
#include "host.h"
#include "lib.h"
#include "radio.h"
#include "settings.h"
#include "../drivers/tx_guard.c"
#include "../drivers/cw_key.c"
#include "../app/kmem.c"
#include "kmem_layout.h"

/* radio.c's keyer settings as at power-on (radio.c's initial values,
 * 20 WPM: also main.c's KEY SPEED when the settings file has none) */
struct radio_keyer radio_key = { 0, 0, 0, 30, 4, 50, 0, 75, 20, 600 };

/* a new card's settings: nothing saved (multi_saved 0, key_wpm 0) */
void settings_get(struct settings *s)
{
    memset(s, 0, sizeof *s);
}

/* radio.c's request, recorded */
static int asked_s, asked_src = -1, asks;

void radio_tx_ask(int seconds, int src)
{
    asked_s = seconds;
    asked_src = src;
    asks++;
}

/* the keyer's stand-in: what it was given */
static char cw_text[CW_KEY_TEXT];
static int cw_sends, cw_wpm;

void sbx_cw_set_speed(int wpm, int char_wpm, int weight)
{
    cw_wpm = wpm;
    (void)char_wpm, (void)weight;
}

int sbx_cw_send(const char *text)
{
    format(cw_text, sizeof cw_text, "%s", text);
    cw_sends++;
    return (int)strlen(text);
}

void sbx_cw_abort(void) {}
int sbx_cw_tick(void) { return 0; }
int sbx_cw_ptt(void) { return 0; }

/* @w in @s, or 0 (no strstr in lib.h) */
static const char *find(const char *s, const char *w)
{
    int n = (int)strlen(w);

    for (; *s; s++)
        if (!memcmp(s, w, (unsigned)n))
            return s;
    return 0;
}

static char mem[KMEM_N][KMEM_LEN];
static int expand_calls;

int sbx_kmem_set(int i, const char *text)
{
    if (i < 0 || i >= KMEM_N || strlen(text) >= KMEM_LEN)
        return -5;
    if (strchr(text, '{') && !find(text, "{CALL}") && !find(text, "{MYCALL}"))
        return -1;                      /* an unknown field */
    format(mem[i], KMEM_LEN, "%s", text);
    return 0;
}

int sbx_kmem_get(int i, char *out, int cap)
{
    if (i < 0 || i >= KMEM_N)
        return -5;
    format(out, cap, "%s", mem[i]);
    return (int)strlen(out);
}

int sbx_kmem_expand(int i, const struct sbx_kmem_ctx *ctx, int cut, char *out, int cap)
{
    const char *f = find(mem[i], "{CALL}");

    expand_calls++;
    if (f && (!ctx->call || !ctx->call[0]))
        return -3;                      /* an empty field */
    if (f)
        format(out, cap, "%s%s", ctx->call, f + 6), memmove(out + (f - mem[i]), out, strlen(out) + 1),
            memcpy(out, mem[i], (unsigned)(f - mem[i]));  /* no %.*s in lib.c */
    else
        format(out, cap, "%s", mem[i]);
    return (int)strlen(out);
}


static void test_parse(void)
{
    static const char t[] = "# a comment\r\n1=CQ TEST {MYCALL}\n3=TU {CALL}  \n\n9=NO\nX=NO\n2={BAD}\n8=73";
    int bad = 0;

    memset(mem, 0, sizeof mem);
    CHECK_EQ(kmem_parse(t, (int)sizeof t - 1, &bad), 3);
    CHECK_EQ(bad, 3);                   /* 9=, X=, the unknown field */
    CHECK_STR(mem[0], "CQ TEST {MYCALL}");
    CHECK_STR(mem[2], "TU {CALL}");     /* the spaces at the end gone */
    CHECK_STR(mem[7], "73");            /* the last line, no end */
    CHECK_STR(mem[1], "");              /* refused: kept as it was */
    CHECK_EQ(kmem_parse("", 0, &bad), 0);
    CHECK_EQ(bad, 0);
    {
        char longline[200];

        memset(longline, 'E', sizeof longline);
        longline[0] = '4';
        longline[1] = '=';
        CHECK_EQ(kmem_parse(longline, (int)sizeof longline, &bad), 0);
        CHECK_EQ(bad, 1);
    }
}

static void test_format(void)
{
    char out[KMEM_TEXT_MAX];
    int bad, n;

    memset(mem, 0, sizeof mem);
    sbx_kmem_set(0, "CQ FD {MYCALL}");
    sbx_kmem_set(5, "{CALL} 5NN");
    n = kmem_format(out, sizeof out);
    CHECK(n > 0);
    CHECK(find(out, "\n1=CQ FD {MYCALL}\n") != 0);
    CHECK(find(out, "\n6={CALL} 5NN\n") != 0);
    CHECK(find(out, "\n8=\n") != 0);
    /* read back: the same memories */
    memset(mem, 0, sizeof mem);
    CHECK_EQ(kmem_parse(out, n, &bad), KMEM_N);
    CHECK_EQ(bad, 0);
    CHECK_STR(mem[0], "CQ FD {MYCALL}");
    CHECK_STR(mem[5], "{CALL} 5NN");
    CHECK_EQ(kmem_format(out, 20), -1);         /* too small: no half file */
    /* the largest memories fit in KEYER.TXT's room */
    for (int i = 0; i < KMEM_N; i++) {
        char t[KMEM_LEN];

        memset(t, 'T', sizeof t - 1);
        t[sizeof t - 1] = 0;
        CHECK_EQ(sbx_kmem_set(i, t), 0);
    }
    CHECK(kmem_format(out, sizeof out) > 0);
}

static void test_send(void)
{
    struct sbx_kmem_ctx c = { .mycall = "N0CALL", .call = "K1ABC", .rst = "599", .serial = 1 };
    char out[KMEM_LEN * 2];

    memset(mem, 0, sizeof mem);
    sbx_kmem_set(0, "TU {CALL}");
    tx_guard_init();                    /* power-on: Transmit OFF */
    cw_key_stop();
    asks = cw_sends = 0;

    /* OFF: refused by tx_guard's switch, the text made (shown), nothing
     * queued, nothing asked, in CW or not */
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_NONE, 20, RADIO_CW, out, sizeof out), TXG_TX_OFF);
    CHECK_STR(out, "TU K1ABC");
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_NONE, 20, RADIO_USB, out, sizeof out), TXG_TX_OFF);
    CHECK_EQ(asks, 0);
    CHECK_EQ(cw_sends, 0);

    /* ON, outside CW: no transmit in this mode, nothing asked */
    tx_guard_set_enabled(TXG_ENABLE_ON);
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_NONE, 20, RADIO_USB, out, sizeof out), TXG_NO_MODE);
    CHECK_EQ(asks, 0);
    CHECK_EQ(cw_sends, 0);
    /* a KEY SPEED out of cw_key's range: refused, nothing asked */
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_NONE, 49, RADIO_CW, out, sizeof out), TXG_LOCKED);
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_NONE, 5, RADIO_CW, out, sizeof out), TXG_LOCKED);
    CHECK_EQ(asks, 0);

    /* ON, in CW: the text to the keyer, then one radio_tx_ask, CW's */
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_NONE, 20, RADIO_CW, out, sizeof out), TXG_OK);
    CHECK_STR(cw_text, "TU K1ABC");
    CHECK_EQ(cw_wpm, 20);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_CW);
    CHECK_EQ(asked_s, CW_KEY_ASK_S);
    /* a second SEND while the first waits for the radio task: refused */
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_NONE, 20, RADIO_CWR, out, sizeof out), TXG_LOCKED);
    CHECK_EQ(asks, 1);
    CHECK_EQ(cw_sends, 1);
    cw_key_stop();                      /* the radio task dropped it */

    /* a message that cannot be made asks nothing */
    c.call = "";
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_NONE, 20, RADIO_CW, out, sizeof out), -3);
    CHECK_EQ(kmem_send(KMEM_N, &c, SBX_KMEM_CUT_NONE, 20, RADIO_CW, out, sizeof out), -5);
    CHECK_EQ(kmem_send(-1, &c, SBX_KMEM_CUT_NONE, 20, RADIO_CW, out, sizeof out), -5);
    CHECK_EQ(asks, 1);
    /* OFF again: OFF is the answer, whatever else, and nothing asked */
    c.call = "K1ABC";
    tx_guard_set_enabled(0);
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_ALL, 20, RADIO_CW, out, sizeof out), TXG_TX_OFF);
    CHECK_EQ(asks, 1);
    CHECK_EQ(cw_sends, 1);
}

/* a text macro's text (KEYER's MACRO rows) through kmem_send's
 * KMEM_SEND_TEXT: the same one way out, Transmit OFF first, the same
 * refusals; nothing (an empty text, one not ended) asks nothing */
static void test_send_text(void)
{
    char out[32];

    tx_guard_init();                    /* power-on: Transmit OFF */
    cw_key_stop();
    asks = cw_sends = 0;
    strcpy(out, "CQ DE N0CALL K");
    CHECK_EQ(kmem_send(KMEM_SEND_TEXT, 0, 0, 20, RADIO_CW, out, sizeof out), TXG_TX_OFF);
    CHECK_EQ(asks, 0);
    CHECK_EQ(cw_sends, 0);
    tx_guard_set_enabled(TXG_ENABLE_ON);
    CHECK_EQ(kmem_send(KMEM_SEND_TEXT, 0, 0, 20, RADIO_USB, out, sizeof out), TXG_NO_MODE);
    CHECK_EQ(asks, 0);
    out[0] = 0;
    CHECK_EQ(kmem_send(KMEM_SEND_TEXT, 0, 0, 20, RADIO_CW, out, sizeof out), -3);
    CHECK_EQ(kmem_send(KMEM_SEND_TEXT, 0, 0, 20, RADIO_CW, 0, sizeof out), -3);
    memset(out, 'E', sizeof out);       /* not ended within the buffer: refused */
    CHECK_EQ(kmem_send(KMEM_SEND_TEXT, 0, 0, 20, RADIO_CW, out, sizeof out), -5);
    CHECK_EQ(asks, 0);
    CHECK_EQ(cw_sends, 0);
    strcpy(out, "CQ DE N0CALL K");
    CHECK_EQ(kmem_send(KMEM_SEND_TEXT, 0, 0, 20, RADIO_CW, out, sizeof out), TXG_OK);
    CHECK_STR(cw_text, "CQ DE N0CALL K");
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_CW);
    CHECK_EQ(kmem_tx_why(), TXG_OK);    /* the TX line says it as a memory's */
    cw_key_stop();
    tx_guard_set_enabled(0);
    CHECK_EQ(kmem_send(KMEM_SEND_TEXT, 0, 0, 20, RADIO_CW, out, sizeof out), TXG_TX_OFF);
    CHECK_EQ(asks, 1);
}

/* #109 A3: a CW text macro of SBX_MACRO_TEXT_MAX (160) characters, and
 * anything up to what the library's keyer queues (KMEM_SEND_MAX, 255),
 * goes out whole (it was refused over 95 as TXG_LOCKED, which the screen
 * blamed on KEY SPEED); longer is refused as too long (KMEM_TOO_LONG),
 * nothing queued or asked; TXG_LOCKED's reason is the real one */
static void test_send_long(void)
{
    static char out[KMEM_SEND_MAX + 40];

    tx_guard_init();
    cw_key_stop();
    asks = cw_sends = 0;
    tx_guard_set_enabled(TXG_ENABLE_ON);
    CHECK(SBX_MACRO_TEXT_MAX <= KMEM_SEND_MAX);
    CHECK(KMEM_LEN * 2 - 1 <= KMEM_SEND_MAX);   /* a memory filled in, at most */
    for (int len = 96; len <= KMEM_SEND_MAX + 1; len++) {
        int want = len <= KMEM_SEND_MAX ? TXG_OK : KMEM_TOO_LONG, r;

        if (len != 96 && len != SBX_MACRO_TEXT_MAX && len != KMEM_SEND_MAX && len != KMEM_SEND_MAX + 1)
            continue;
        memset(out, 0, sizeof out);
        for (int i = 0; i < len; i++)
            out[i] = "CQ TEST "[i % 8];
        r = kmem_send(KMEM_SEND_TEXT, 0, 0, 20, RADIO_CW, out, sizeof out);
        CHECK_EQ(r, want);
        if (want == TXG_OK) {
            CHECK_EQ((int)strlen(cw_text), len);    /* the whole of it to the keyer */
            CHECK_EQ(asked_src, TXG_SRC_CW);
            cw_key_stop();
        } else {
            CHECK_EQ(kmem_tx_why(), KMEM_TOO_LONG);
        }
    }
    CHECK_EQ(asks, 3);
    CHECK_EQ(cw_sends, 3);
    /* the screen's reason for TXG_LOCKED */
    CHECK_EQ(kmem_locked_why(20), KMEM_LOCKED_BUSY);
    CHECK_EQ(kmem_locked_why(CW_KEY_WPM_MIN), KMEM_LOCKED_BUSY);
    CHECK_EQ(kmem_locked_why(CW_KEY_WPM_MAX), KMEM_LOCKED_BUSY);
    CHECK_EQ(kmem_locked_why(CW_KEY_WPM_MIN - 1), KMEM_LOCKED_SPEED);
    CHECK_EQ(kmem_locked_why(CW_KEY_WPM_MAX + 1), KMEM_LOCKED_SPEED);
    tx_guard_set_enabled(0);
}

/* KEYER SEND's speed (kmem_wpm, as kmem_ui.c on_send asks it): the
 * keyer's own, radio_key.wpm, never the settings' key_wpm. Found on the
 * radio 2026-12-19: the first SEND after start on a card with no KEY
 * SPEED saved was refused (TXG_LOCKED, "KEY SPEED outside 5..40 WPM")
 * while the console's "keyer" said 20 WPM */
static void test_send_speed(void)
{
    struct sbx_kmem_ctx c = { .mycall = "N0CALL", .call = "K1ABC", .rst = "599", .serial = 1 };
    struct settings s;
    char out[KMEM_LEN * 2];

    memset(mem, 0, sizeof mem);
    sbx_kmem_set(0, "TU {CALL}");
    tx_guard_init();
    cw_key_stop();
    asks = cw_sends = 0;
    cw_wpm = 0;
    settings_get(&s);
    CHECK_EQ(s.multi_saved, 0);         /* a new card: KEY SPEED never turned */

    /* Transmit ON, CW, the first SEND after start: at 20 WPM, asked once */
    tx_guard_set_enabled(TXG_ENABLE_ON);
    CHECK_EQ(kmem_wpm(), 20);
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_NONE, kmem_wpm(), RADIO_CW, out, sizeof out), TXG_OK);
    CHECK_EQ(cw_wpm, 20);
    CHECK_STR(cw_text, "TU K1ABC");
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_CW);
    cw_key_stop();

    /* the speed set live ("keyer wpm 30", not saved): SEND keys at it */
    radio_key.wpm = 30;
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_NONE, kmem_wpm(), RADIO_CW, out, sizeof out), TXG_OK);
    CHECK_EQ(cw_wpm, 30);
    CHECK_EQ(asks, 2);
    cw_key_stop();
    radio_key.wpm = 20;
    tx_guard_set_enabled(0);
}

/* The KEYER page's TX line (kmem_tx_why, kmem_ui.c): what came of the
 * last SEND, never a stale "refused". Found on the radio 2026-12-19
 * (int16.3): a SEND refused by tx_guard in the radio task ("no operator:
 * touch a key" in the log) showed "a message still going out, or KEY
 * SPEED outside 5..40 WPM", and so did a SEND that was going out: the line
 * said that whenever Transmit was ON. Here the radio task's part is
 * played by hand: cw_key_take, tx_guard_may_key, cw_key_start/stop. */
static void test_tx_line(void)
{
    struct sbx_kmem_ctx c = { .mycall = "N0CALL", .call = "K1ABC", .rst = "599", .serial = 1 };
    char out[KMEM_LEN * 2];
    const uint32_t hz = 7030000;        /* 40 m CW */

    memset(mem, 0, sizeof mem);
    sbx_kmem_set(0, "TU {CALL}");
    sbx_kmem_set(1, "{CALL}");
    tx_guard_init();
    cw_key_stop();
    kmem_tx_clear();               /* as the page does when it opens */
    /* Transmit OFF: says so, SEND or not */
    CHECK_EQ(kmem_tx_why(), TXG_TX_OFF);
    tx_guard_set_enabled(TXG_ENABLE_ON);
    CHECK_EQ(kmem_tx_why(), KMEM_TX_NONE);     /* nothing sent yet: nothing to say */

    /* sent, waiting for the radio task: "sending", not refused */
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_NONE, 20, RADIO_CW, out, sizeof out), TXG_OK);
    CHECK_EQ(kmem_tx_why(), TXG_OK);
    /* refused there for want of an operator's touch: that reason */
    CHECK_EQ(cw_key_take(TXG_SRC_CW), 1);
    for (int i = 0; i < 3000; i++)      /* long past the last touch */
        tx_guard_clock(0x7FFFFFFFu);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_CW, hz, RADIO_CW, 0), TXG_NO_OPERATOR);
    cw_key_stop();
    CHECK_EQ(kmem_tx_why(), TXG_NO_OPERATOR);
    CHECK(kmem_tx_why() != TXG_LOCKED);

    /* a touch, a SEND again: keyed this time, "sending" while it goes
     * out, nothing once it is over */
    tx_guard_operator();
    tx_guard_clock(1);
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_NONE, 20, RADIO_CW, out, sizeof out), TXG_OK);
    CHECK_EQ(kmem_tx_why(), TXG_OK);   /* the refusal before this SEND is not its */
    CHECK_EQ(cw_key_take(TXG_SRC_CW), 1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_CW, hz, RADIO_CW, 0), TXG_OK);
    cw_key_start(0);
    CHECK_EQ(kmem_tx_why(), TXG_OK);   /* going out: never "refused" */
    /* a second tap while it goes out is refused by cw_key itself (the
     * screen's note says so) */
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_NONE, 20, RADIO_CW, out, sizeof out), TXG_LOCKED);
    CHECK_EQ(kmem_tx_why(), TXG_OK);   /* the line keeps the first's "sending" */
    cw_key_stop();                      /* over */

    /* at once again: nearer the last key-up than CW's gap */
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_NONE, 20, RADIO_CW, out, sizeof out), TXG_OK);
    CHECK_EQ(cw_key_take(TXG_SRC_CW), 1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_CW, hz, RADIO_CW, 0), TXG_TOO_SOON);
    cw_key_stop();
    CHECK_EQ(kmem_tx_why(), TXG_TOO_SOON);
    /* out of the band plan (the operator's own source: no gap) */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, 7500000, RADIO_CW, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(kmem_tx_why(), TXG_TOO_SOON);     /* not the KEYER's */
    /* another source's refusal is not the KEYER's */
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_NONE, 20, RADIO_CW, out, sizeof out), TXG_OK);
    CHECK(tx_guard_may_key(TXG_SRC_FT8, 7500000, RADIO_USB, 1) != TXG_OK);
    CHECK_EQ(kmem_tx_why(), TXG_OK);
    CHECK_EQ(cw_key_take(TXG_SRC_CW), 1);
    cw_key_stop();                      /* dropped without a tx_guard reason: nothing */
    CHECK_EQ(kmem_tx_why(), KMEM_TX_NONE);

    /* outside CW: cw_key's own answer */
    CHECK_EQ(kmem_send(0, &c, SBX_KMEM_CUT_NONE, 20, RADIO_USB, out, sizeof out), TXG_NO_MODE);
    CHECK_EQ(kmem_tx_why(), TXG_NO_MODE);
    /* a memory that cannot be filled in: kmem_text's error */
    {
        struct sbx_kmem_ctx e = { .mycall = "N0CALL", .call = "", .rst = "599", .serial = 1 };

        CHECK_EQ(kmem_send(1, &e, SBX_KMEM_CUT_NONE, 20, RADIO_CW, out, sizeof out), -3);
        CHECK_EQ(kmem_tx_why(), -3);
    }
    /* Transmit turned OFF: that first */
    tx_guard_set_enabled(0);
    CHECK_EQ(kmem_tx_why(), TXG_TX_OFF);
}

/* the page's keys (kmem_layout.h): each on the 480x272 screen under the
 * status bar and the menu frame's title (22 high, menu_ui.c BAR_H), the
 * keys' touch size, none over another, none over the memory rows */
static int overlap(struct kmem_box a, struct kmem_box b)
{
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

static void test_layout(void)
{
    const int top = 22;
    struct kmem_box rows = { KMEM_LBL_X, kmem_rows_y(top), KMEM_ROWS_W, KMEM_N * KMEM_ROW_H };

    CHECK(rows.x >= 0 && rows.x + rows.w <= LCD_W);
    for (int k = 0; k < KMEM_K_N; k++) {
        struct kmem_box b = kmem_key_box(top, k);

        CHECK(b.x >= 0);
        CHECK(b.x + b.w <= LCD_W);
        CHECK(b.y >= top);
        CHECK(b.y + b.h <= KMEM_PAGE_H);
        if (k != KMEM_K_RETURN) {
            CHECK_EQ(b.h, KMEM_KEY_H);
            CHECK(b.w >= KMEM_KEY_W);
        }
        CHECK(!overlap(b, rows));
        for (int j = 0; j < k; j++)
            CHECK(!overlap(b, kmem_key_box(top, j)));
    }
}

/* kmem_send_note: a send result collapsed to a plain note code for a page
 * that may not name the transmit codes (the contest page) */
static void test_note(void)
{
    CHECK_EQ(kmem_send_note(TXG_OK, 20), KMEM_NOTE_SENT);
    CHECK_EQ(kmem_send_note(TXG_TX_OFF, 20), KMEM_NOTE_OFF);
    CHECK_EQ(kmem_send_note(TXG_NO_MODE, 20), KMEM_NOTE_NOMODE);
    CHECK_EQ(kmem_send_note(TXG_RX_ONLY, 20), KMEM_NOTE_NOMODE);
    CHECK_EQ(kmem_send_note(TXG_RX_PAGE, 20), KMEM_NOTE_NOMODE);
    CHECK_EQ(kmem_send_note(KMEM_TOO_LONG, 20), KMEM_NOTE_TOOLONG);
    CHECK_EQ(kmem_send_note(-1, 20), KMEM_NOTE_BAD);         /* a kmem_text error */
    CHECK_EQ(kmem_send_note(-3, 20), KMEM_NOTE_BAD);
    /* TXG_LOCKED: a speed out of range vs a message still going out */
    CHECK_EQ(kmem_send_note(TXG_LOCKED, 3), KMEM_NOTE_SPEED);
    CHECK_EQ(kmem_send_note(TXG_LOCKED, 99), KMEM_NOTE_SPEED);
    CHECK_EQ(kmem_send_note(TXG_LOCKED, 20), KMEM_NOTE_BUSY);
    /* any other tx_guard reason: the generic refusal (the KEYER page says why) */
    CHECK_EQ(kmem_send_note(TXG_HIGH_SWR, 20), KMEM_NOTE_REFUSED);
    CHECK_EQ(kmem_send_note(TXG_TIME_OUT, 20), KMEM_NOTE_REFUSED);
    CHECK_EQ(kmem_send_note(TXG_BATTERY, 20), KMEM_NOTE_REFUSED);
}

int main(void)
{
    test_parse();
    test_format();
    test_send();
    test_send_text();
    test_send_long();
    test_send_speed();
    test_tx_line();
    test_note();
    test_layout();
    return check_done("test_kmem");
}
