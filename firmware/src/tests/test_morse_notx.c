/* MENU > DIGITAL > MORSE NEVER KEYS THE RADIO: every view of the page
 * (GEN with each kind, ECHO, KOCH, GAME, BOOK, SET) opened, started and
 * run with the touch keys and the KEY jack's paddle worked the whole
 * time, with transmit allowed (SET > Function > Transmit ON, the worst
 * case) and then with it OFF, while tx_guard's real decisions
 * (drivers/tx_guard.c) are linked in and every way into them is counted
 * (-Wl,--wrap: tx_guard_may_key, the radio task's question before it
 * keys; tx_guard_keyed, tx_guard_ptt, tx_guard_auto_reply). Checked after
 * each view:
 *
 * - tx_guard asked nothing: no may_key, keyed, ptt or auto_reply call,
 *   no transmission keyed (tx_guard_keyed_src -1), no automatic source's
 *   tries or hourly key-ups used;
 * - the radio's transmit entry points are not linked at all: this file
 *   and test_morse.c define no radio_tx_ask, radio_want_tx or gen_tx_*,
 *   so the page's code could not build here if it named one;
 * - the library's own transmit keyer (sbx_cw_send, wrapped) was never
 *   given text and sbx_cw_ptt() never asked to hold transmit;
 * - the paddle given to the DSP's keyer (morse_play_paddle) is always 0
 *   while the page is open, so radio.c's BK-IN has nothing to key from;
 * - radio_tx.on never set by anything here.
 *
 * Built on test_morse.c's stand-ins (the radio task's ticks, the DSP
 * playing in time, a FAT16 card image). With shackbox-modes' PC build
 * when it has the trainer, else the simulator's stand-in (it says so). */
#define main test_morse_main            /* test_morse.c's own run is not this one's */
#include "test_morse.c"
#undef main
#include "tx_guard.h"

/* ---- every way into tx_guard, counted */
static int n_may_key, n_keyed, n_ptt, n_reply, n_cw_send;
int __real_tx_guard_may_key(int src, uint32_t hz, int mode, int digital);
void __real_tx_guard_keyed(int on);
void __real_tx_guard_ptt(int held);
void __real_tx_guard_auto_reply(int src);

int __wrap_tx_guard_may_key(int src, uint32_t hz, int mode, int digital)
{
    n_may_key++;
    return __real_tx_guard_may_key(src, hz, mode, digital);
}

void __wrap_tx_guard_keyed(int on)
{
    n_keyed++;
    __real_tx_guard_keyed(on);
}

void __wrap_tx_guard_ptt(int held)
{
    n_ptt++;
    __real_tx_guard_ptt(held);
}

void __wrap_tx_guard_auto_reply(int src)
{
    n_reply++;
    __real_tx_guard_auto_reply(src);
}

#ifdef MORSE_REAL_LIB
int __real_sbx_cw_send(const char *text);

int __wrap_sbx_cw_send(const char *text)
{
    n_cw_send++;
    return __real_sbx_cw_send(text);
}
#endif

static int paddle_out;                  /* anything handed to the DSP's keyer */

/* the paddle and the touch keys worked for @ms, the card's turns too */
static void work_keys(int ms)
{
    for (int t = 0; t < ms; t += 10) {
        int raw = (t / 40) % 4;         /* dit, dah, both, none in turn */

        paddle_out |= morse_play_paddle(raw, raw);
        morse_play_touch((t / 60) % 3);
        morse_card_poll();
        run_ms(10);
    }
    morse_play_touch(0);
    paddle_out |= morse_play_paddle(0, 0);
}

/* tx_guard saw nothing at all: the counts, its own state */
static void nothing_asked(const char *what)
{
    int any = n_may_key | n_keyed | n_ptt | n_reply | n_cw_send | paddle_out | tx_seen;

    CHECK_EQ(n_may_key, 0);
    CHECK_EQ(n_keyed, 0);
    CHECK_EQ(n_ptt, 0);
    CHECK_EQ(n_reply, 0);
    CHECK_EQ(n_cw_send, 0);
    CHECK_EQ(paddle_out, 0);
    CHECK(!tx_seen);
    CHECK_EQ(radio_tx.on, 0);
    CHECK_EQ(tx_guard_keyed_src(), -1);
    for (int src = 0; src < TXG_SRC_N; src++) {
        int tries = -1, hour = -1;

        tx_guard_auto_used(src, &tries, &hour);
        CHECK_EQ(tries, 0);
        CHECK_EQ(hour, 0);
    }
    if (any)
        printf("  %s: something reached the transmitter's side\n", what);
}

/* view @v opened, started, keyed and run */
static void run_view(int v, int kind, const char *what)
{
    morse_run_open(now);
    card_turn();
    /* fast, so each view plays plenty (the trainer's memory is the page's:
     * set once it is open) */
    CHECK_EQ(sbx_morse_set(SBX_MORSE_WPM, 40), 0);
    morse_run_view(v);
    CHECK_EQ(M.view, v);
    if (v == MR_GEN)
        M.kind = kind;
    if (v == MR_GEN && kind == MR_K_FILE) {
        morse_run_file_next();          /* a training file from the card */
        for (int i = 0; i < 5; i++)
            card_turn();
    }
    if (v == MR_BOOK) {
        morse_run_book_next();          /* a book from the card */
        card_turn();
        card_turn();
        CHECK(M.b_name[0] != 0);
    }
    if (v == MR_SET) {                  /* every row stepped up and down */
        for (int r = 0; r < MR_SET_ROWS; r++) {
            morse_run_adjust(r, 1);
            work_keys(20);
            morse_run_adjust(r, -1);
        }
    } else {
        morse_run_start(now);
        CHECK(M.running);
    }
    if (v == MR_KOCH) {
        morse_run_koch(1);              /* the lesson changed while it plays */
        morse_run_start(now);
    }
    if (v == MR_BOOK) {
        work_keys(3000);
        morse_run_book_back();
        work_keys(2000);
        morse_run_stop();               /* PAUSE, PLAY */
        morse_run_start(now);
    }
    work_keys(v == MR_SET ? 500 : 8000);
    morse_run_stop();
    morse_run_close(now);
    card_turn();
    card_turn();
    nothing_asked(what);
}

static void every_view(void)
{
    static const char *const kinds[MR_KINDS] = { "GEN groups", "GEN Koch", "GEN calls", "GEN words",
                                                 "GEN abbreviations", "GEN file" };

    for (int k = 0; k < MR_KINDS; k++)
        run_view(MR_GEN, k, kinds[k]);
    run_view(MR_ECHO, 0, "ECHO");
    run_view(MR_KOCH, 0, "KOCH");
    run_view(MR_GAME, 0, "GAME");
    run_view(MR_BOOK, 0, "BOOK");
    run_view(MR_SET, 0, "SET");
}

int main(void)
{
    static const char book[] = "CHAPTER 1\r\n\r\nA short book. It is made up for this test. The end.\r\n";
    static const char calls[] = "W1XQZ\nK4ABJ\n";

    make_card();
    put_file("CALLS.TXT", (const uint8_t *)calls, sizeof calls - 1);
    put_file("BOOK.TXT", (const uint8_t *)book, sizeof book - 1);
    /* transmit allowed: the worst case for this page */
    tx_guard_set_enabled(1);
    CHECK(tx_guard_enabled());
    every_view();
    /* and off, as it starts */
    tx_guard_set_enabled(0);
    every_view();
    CHECK(morse_play_stats.texts > 0);  /* (the page did play: this was not a quiet run) */
#ifndef MORSE_REAL_LIB
    printf("test_morse_notx: shackbox-modes' PC build with the Morse trainer not found: on the stand-in\n");
#endif
    return check_done("test_morse_notx");
}
