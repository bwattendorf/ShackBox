/* ft8_tx: the FT8 page's contacts (app/ft8_tx.c) on the shared path
 * (app/gen_tx.c) on the PC, in FT8 and in FT4: the page's mode chooses
 * (its own lock, GEN_TX_FT4, and limits, TXG_SRC_FT4), the 7.5 s cycles
 * against the 15 s slots (the turn, the key 0.4 s in, the latest start),
 * answering only a line of the page's mode, the turns the receiver skips
 * (ft8_tx_ours) and the next message after a cycle's decodes. With the
 * host build of shackbox-modes (SBX_MODES_HOST_LIB) its own sequencer and
 * transmitters: FT4's 105 symbols of 48 ms, four tones 20.833 Hz apart at
 * the offset, and FT8's 79 of 160 ms 6.25 Hz apart; without, a stand-in
 * (FT8TX_FAKE_LIB) for the rest. JT65 (the page's third mode): its 60 s
 * periods keyed 0.9 s in, its own lock and limits, the sequencer's texts
 * made JT65's, 126 symbols (46.8 s) 2.69 Hz apart. Fixture calls:
 * K1ABC, N0CALL. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "FreeRTOS.h"
#include "radio.h"
#include "settings.h"
#include "tx_guard.h"
#include "modes.h"
#include "ft8_slot.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int radio_tx_drive, radio_tx_power = 1;
int dsp_from_sd = 1;
int remote_local(void) { return 1; }
int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}

static int asks, asked_s, asked_src = -1;

void radio_tx_ask(int seconds, int src)
{
    asks++;
    asked_s = seconds;
    asked_src = src;
    radio_want_tx = seconds;
}

int radio_tx_audio_source(int src) { (void)src; return -1; }
int radio_tx_audio_feed(const int16_t *s, int n) { (void)s; (void)n; return -1; }
int play_ahead_ms(void) { return 0; }

static int32_t utc = -1;
static int page_ft4;
int32_t ft8_rx_utc_ms(void) { return utc; }
int ft8_rx_ft4(void) { return page_ft4; }
static int page_jt65;
int ft8_rx_mode(void) { return page_jt65 ? FT8_M_JT65 : page_ft4 ? FT8_M_FT4 : FT8_M_FT8; }
void gps_grid(char *out) { out[0] = 0; }
static struct settings set;
void settings_get(struct settings *s) { *s = set; }
void settings_set(const struct settings *s) { set = *s; }
static char last_note[96];
void menu_ui_note(const char *text) { format(last_note, sizeof last_note, "%s", text); }
static char said[512];
void say(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(said, sizeof said, fmt, ap);
    va_end(ap);
}
uint32_t parse_number(const char *s, int base, int *ok) { (void)s; (void)base; *ok = 0; return 0; }
int station_call(const char *in, char *out, int size) { (void)in; (void)out; (void)size; return -1; }
int station_grid(const char *in, char *out) { (void)in; (void)out; return -1; }

#ifdef FT8TX_FAKE_LIB
/* a stand-in sequencer and transmitters: CQ, then nothing */
static int fk_state, fk_left;
int sbx_ft8q_init(const char *call, const char *grid4) { (void)call; (void)grid4; fk_state = 0; return 0; }
void sbx_ft8q_call_cq(void) { fk_state = 1; }
void sbx_ft8q_answer(const char *call, int snr_db) { (void)call; (void)snr_db; fk_state = 2; }
void sbx_ft8q_abort(void) { fk_state = 0; }
int sbx_ft8q_hear(const char *text, int snr_db) { (void)text; (void)snr_db; return 0; }
int sbx_ft8q_state(void) { return fk_state; }
int sbx_ft8q_next_tx(uint8_t *out, uint32_t cap)
{
    const char *m = fk_state == 1 ? "CQ K1ABC FN42" : fk_state == 2 ? "N0CALL K1ABC FN42" : "";
    uint32_t n = (uint32_t)strlen(m);

    if (!n || n >= cap)
        return 0;
    memcpy(out, m, n);
    return (int)n;
}
int sbx_ft8_encode(const char *text, uint8_t *symbols79) { (void)symbols79; return text[0] ? 0 : -1; }
int sbx_ft8_set_message(const char *text) { return text[0] ? 0 : -1; }
void sbx_ft8_set_offset_hz(int hz) { (void)hz; }
void sbx_ft8_tx_start(void) { fk_left = 79 * 3840 / 3; }
int sbx_ft8_tx_sample(int16_t mic, int16_t *out) { (void)mic; for (int k = 0; k < 3; k++) out[k] = 12288; return fk_left-- > 0; }
void sbx_ft8_tx_stop(void) { fk_left = 0; }
int sbx_ft4_set_message(const char *text) { return text[0] ? 0 : -1; }
void sbx_ft4_set_offset_hz(int hz) { (void)hz; }
void sbx_ft4_tx_start(void) { fk_left = 105 * 1152 / 3; }
int sbx_ft4_tx_sample(int16_t mic, int16_t out[3]) { (void)mic; for (int k = 0; k < 3; k++) out[k] = 12288; return fk_left-- > 0; }
void sbx_ft4_tx_stop(void) { fk_left = 0; }
int sbx_jt65_check(const char *text, char *out, int cap) { format(out, cap, "%s", text); return text[0] ? 1 : -1; }
int sbx_jt65_tx_start(const char *text, int submode, int offset_hz) { (void)submode; (void)offset_hz; fk_left = 126 * 8916 / 3; return text[0] ? 0 : -1; }
int sbx_jt65_tx_next(int16_t *out, int n) { if (fk_left-- <= 0) return 0; for (int k = 0; k < n; k++) out[k] = 12288; return n; }
void sbx_jt65_tx_abort(void) { fk_left = 0; }
#endif

#include "../app/gen_tx.c"
#include "../app/ft8_tx.c"

#define HZ_20 14080000u                 /* 20 m FT4 */

/* @n in @s */
static int has(const char *s, const char *n)
{
    for (; *s; s++) {
        int k = 0;

        while (n[k] && s[k] == n[k])
            k++;
        if (!n[k])
            return 1;
    }
    return 0;
}

static void reset(void)
{
    memset(&g, 0, sizeof g);
    memset(&t, 0, sizeof t);
    t.offset_hz = FT8_TX_HZ_DEF;
    t.cq_slot = FT8_CQ_SLOT_AUTO;
    t.cq_tries = CQ_TIMES;
    t.slot = -1;
    memset(&radio_tx, 0, sizeof radio_tx);
    memset((void *)unlocked, 0, sizeof unlocked);
    memset((void *)armed, 0, sizeof armed);
    radio_want_tx = -1;
    radio_tx_hold = radio_tx_end = radio_tx_digital = 0;
    radio_hold = radio_held = radio_want_dsp_flash = 0;
    radio.rx = 1;
    radio.hz = HZ_20;
    radio.mode = RADIO_USB;
    dsp_from_sd = 1;
    asks = 0;
    asked_src = -1;
    utc = 10000;
    page_ft4 = 0;
    page_jt65 = 0;
    last_note[0] = 0;
    memset(&set, 0, sizeof set);
    memcpy(set.ft8_call, "K1ABC", 6);
    memcpy(set.ft8_grid, "FN42", 4);
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    tx_guard_clock(0);
}

static void radio_takes(int keys)
{
    if (radio_want_tx > 0 && keys)
        radio_tx.on = 1;
    if (radio_want_tx == 0)
        radio_tx.on = 0;
    radio_want_tx = -1;
}

/* FT4's cycle numbers from whole seconds, and its turns */
static void cycles(void)
{
    CHECK_EQ(FT4_SLOT_OF(0u), 0);
    CHECK_EQ(FT4_SLOT_OF(7u), 1);       /* 7.5 s: its second, 7 */
    CHECK_EQ(FT4_SLOT_OF(15u), 2);
    CHECK_EQ(FT4_SLOT_OF(22u), 3);
    CHECK_EQ(FT4_SLOT_OF(86392u), 11519);       /* 23:59:52.5, the day's last */
    for (uint32_t ms = 0; ms < 86400000u; ms += 7500u)
        if (FT4_SLOT_OF(ms / 1000u) != ms / 7500u) {
            CHECK_EQ(FT4_SLOT_OF(ms / 1000u), ms / 7500u);
            break;
        }
    CHECK_EQ(cycles_a_day(1), 11520);
    CHECK_EQ(cycles_a_day(0), 5760);
    CHECK(mode_of(1) == &ft4_mode && mode_of(0) == &ft8_mode);
    CHECK_EQ(kind_of(1), GEN_TX_FT4);
    CHECK_EQ(kind_of(0), GEN_TX_FT8);
    CHECK_EQ(ft4_mode.src, TXG_SRC_FT4);
    CHECK_EQ(ft4_mode.modes, 1u << RADIO_USB);
    CHECK(ft4_mode.ask_s * 1000 > 500 + 5040 && ft4_mode.ask_s <= tx_guard_rules[TXG_SRC_FT4].key_s);
    CHECK(FT4_KEY_LATE_MS + 5040 + 800 < 7500); /* keyed late, its symbols and radio.c's tail end before their turn */
    CHECK(host_same(gen_tx_kind_name(GEN_TX_FT4), "ft4"));
    CHECK_EQ(gen_tx_kind_of("FT4"), GEN_TX_FT4);
    /* JT65: the minute, its own mode, lock and limits; keyed late, its
       symbols and radio.c's tail inside our minute */
    CHECK_EQ(cycles_a_day(FT8_M_JT65), 1440);
    CHECK_EQ(cycle_of(FT8_M_JT65, 119), 1);
    CHECK_EQ(cycle_of(FT8_M_JT65, 120), 2);
    CHECK(mode_of(FT8_M_JT65) == &jt65_mode);
    CHECK_EQ(kind_of(FT8_M_JT65), GEN_TX_JT65);
    CHECK_EQ(jt65_mode.src, TXG_SRC_JT65);
    CHECK_EQ(jt65_mode.modes, 1u << RADIO_USB);
    CHECK_EQ(jt65_mode.carrier, GEN_TX_FREQ);
    CHECK(jt65_mode.ask_s * 1000 > 46811 + 100 && jt65_mode.ask_s <= tx_guard_ask_max(TXG_SRC_JT65));
    CHECK(key_late_ms(FT8_M_JT65) + 46811 + 800 < 60000);
    CHECK(key_at_ms(FT8_M_JT65) < 1000 && key_at_ms(FT8_M_JT65) > key_at_ms(FT8_M_FT8));   /* the symbols start 1 s in */
    CHECK(host_same(gen_tx_kind_name(GEN_TX_JT65), "jt65"));
}

/* the page's mode's lock: FT8 unlocked leaves FT4 locked, and back */
static void locks(void)
{
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_FT8, 1, 1), 0);
    page_ft4 = 1;
    CHECK_EQ(ft8_tx_locked(), 1);
    CHECK_EQ(ft8_tx_cq(), -1);
    CHECK(has(last_note, "FT4 TX locked"));
    CHECK_EQ(gen_tx_armed(GEN_TX_FT4), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_FT8), 0);
    page_ft4 = 0;
    CHECK_EQ(ft8_tx_locked(), 0);
    CHECK_EQ(ft8_tx_cq(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_FT8), 1);
    CHECK_EQ(gen_tx_armed(GEN_TX_FT4), 0);
    ft8_tx_stop();

    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_FT4, 1, 1), 0);
    CHECK_EQ(ft8_tx_locked(), 1);       /* FT8 on the page: still locked */
    CHECK_EQ(ft8_tx_cq(), -1);
    CHECK(has(last_note, "FT8 TX locked"));
    page_ft4 = 1;
    CHECK_EQ(ft8_tx_locked(), 0);
    tx_guard_set_enabled(0);
    CHECK_EQ(ft8_tx_cq(), -1);          /* Transmit OFF first */
    CHECK_EQ(gen_tx_armed(GEN_TX_FT4), 0);
    tx_guard_set_enabled(1);
    tx_guard_operator();
    CHECK_EQ(ft8_tx_cq(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_FT4), 1);
    ft8_tx_stop();
    CHECK_EQ(gen_tx_armed(GEN_TX_FT4), 0);
    CHECK_EQ(asks, 0);
}

/* #109 A4: a press that cannot send (the wrong radio mode, another
 * transmission on) is refused before arming and leaves the BBS's AUTO
 * armed, in FT8, FT4 and JT65 */
static void others_kept(void)
{
    static const int kinds[] = { GEN_TX_FT8, GEN_TX_FT4, GEN_TX_JT65 };

    for (int k = 0; k < 3; k++) {
        reset();
        page_ft4 = k == 1;
        page_jt65 = k == 2;
        CHECK_EQ(gen_tx_unlock(kinds[k], 1, 1), 0);
        CHECK_EQ(gen_tx_unlock(GEN_TX_BBS, 1, 1), 0);
        tx_guard_operator();
        CHECK_EQ(gen_tx_arm(GEN_TX_BBS), TXG_OK);
        radio.mode = RADIO_LSB;
        CHECK_EQ(ft8_tx_cq(), -1);
        CHECK(has(last_note, "USB only"));
        CHECK_EQ(gen_tx_armed(kinds[k]), 0);
        CHECK_EQ(gen_tx_armed(GEN_TX_BBS), 1);
        radio.mode = RADIO_USB;
        radio_tx.on = 1;                /* another transmission on */
        CHECK_EQ(ft8_tx_cq(), -1);
        CHECK(has(last_note, "another transmission"));
        CHECK_EQ(gen_tx_armed(GEN_TX_BBS), 1);
        radio_tx.on = 0;
        /* Transmit OFF is still said first */
        tx_guard_set_enabled(0);
        CHECK_EQ(ft8_tx_cq(), -1);
        CHECK(has(last_note, "transmit is off"));
        tx_guard_set_enabled(1);
        tx_guard_operator();
        /* one that can: armed, the BBS disarmed by it, as before */
        CHECK_EQ(ft8_tx_cq(), 0);
        CHECK_EQ(gen_tx_armed(kinds[k]), 1);
        CHECK_EQ(gen_tx_armed(GEN_TX_BBS), 0);
        ft8_tx_stop();
        CHECK_EQ(asks, 0);
    }
    page_ft4 = page_jt65 = 0;
}

/* #109 A5: CQ or REPLY with no UTC time (no GPS fix) is refused at the
 * press with the reason, on the page's TX line too, in FT8, FT4 and
 * JT65; nothing armed, the BBS's AUTO kept (it used to arm and then never
 * key, next_slot having no time, with nothing said) */
static void no_utc(void)
{
    static const int kinds[] = { GEN_TX_FT8, GEN_TX_FT4, GEN_TX_JT65 };
    struct ft8_line l;
    char st[96];

    for (int k = 0; k < 3; k++) {
        reset();
        page_ft4 = k == 1;
        page_jt65 = k == 2;
        CHECK_EQ(gen_tx_unlock(kinds[k], 1, 1), 0);
        CHECK_EQ(gen_tx_unlock(GEN_TX_BBS, 1, 1), 0);
        tx_guard_operator();
        CHECK_EQ(gen_tx_arm(GEN_TX_BBS), TXG_OK);
        utc = -1;
        CHECK_EQ(ft8_tx_cq(), -1);
        CHECK(has(last_note, "no UTC time"));
        CHECK_EQ(gen_tx_armed(kinds[k]), 0);
        CHECK_EQ(gen_tx_armed(GEN_TX_BBS), 1);
        ft8_tx_status(st, sizeof st);
        CHECK(has(st, "no UTC time"));
        memset(&l, 0, sizeof l);
        format(l.text, sizeof l.text, "CQ K9XYZ EN52");
        l.mode = k == 1 ? FT8_M_FT4 : k == 2 ? FT8_M_JT65 : FT8_M_FT8;
        last_note[0] = 0;
        CHECK_EQ(ft8_tx_answer(&l), -1);
        CHECK(has(last_note, "no UTC time"));
        CHECK_EQ(gen_tx_armed(kinds[k]), 0);
        CHECK_EQ(gen_tx_armed(GEN_TX_BBS), 1);
        /* Transmit OFF is still said first */
        tx_guard_set_enabled(0);
        CHECK_EQ(ft8_tx_cq(), -1);
        CHECK(has(last_note, "transmit is off"));
        tx_guard_set_enabled(1);
        tx_guard_operator();
        /* the time back: armed as before */
        utc = 10000;
        CHECK_EQ(ft8_tx_cq(), 0);
        CHECK_EQ(gen_tx_armed(kinds[k]), 1);
        ft8_tx_stop();
        CHECK_EQ(asks, 0);
    }
    page_ft4 = page_jt65 = 0;
}

/* run the voc task's side of the transmission now on: samples and the
   tones' spread, milli-Hz */
static long voc_run(long *lo, long *hi)
{
    const struct dv_mode *d = gen_tx_voc_mode();
    int16_t out[LINK_TX_PER];
    long n = 0;

    *lo = 1L << 30;
    *hi = -(1L << 30);
    CHECK(d != 0);
    if (!d)
        return 0;
    d->tx_start();
    radio_tx_hold = 1;                  /* the voc task: sending */
    gen_tx_poll();
    while (n < 24000L * 60) {           /* JT65's 46.8 s the longest */
        int r = d->tx_sample(0, out);

        if (!r)
            break;
        for (int k = 0; k < LINK_TX_PER; k++) {
            long mhz = (long)out[k] * 4000000L / 32768;

            *lo = mhz < *lo ? mhz : *lo;
            *hi = mhz > *hi ? mhz : *hi;
        }
        n += LINK_TX_PER;
    }
    return n;
}

/* CQ in FT4: the next cycle, keyed 0.4 s in with FT4's limits, its
   symbols, then the turn after next */
static void cq_ft4(void)
{
    char s[64];
    long lo, hi, n;

    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_FT4, 1, 1), 0);
    page_ft4 = 1;
    utc = 10000;                        /* cycle 1, 2.5 s in */
    CHECK_EQ(ft8_tx_cq(), 0);
    ft8_tx_work();                      /* the ft8 task */
    CHECK_EQ(t.mode, FT8_M_FT4);
    CHECK_EQ(t.active, 1);
    CHECK_EQ(t.slot, 2);                /* 15.0 s */
    CHECK_EQ(t.parity, 0);
    CHECK(has(t.text, "CQ K1ABC FN42"));
    ft8_tx_status(s, sizeof s);
    CHECK(has(s, "next 00:15.0 CQ K1ABC FN42"));
    CHECK_EQ(ft8_tx_ours(15), 1);       /* cycle 2: ours, not decoded */
    CHECK_EQ(ft8_tx_ours(22), 0);       /* cycle 3 (22.5 s): theirs */
    CHECK_EQ(ft8_tx_ours(30), 1);
    utc = 15000 + KEY_AT_MS - 1;
    ft8_tx_poll();
    CHECK_EQ(asks, 0);
    utc = 15000 + KEY_AT_MS;
    ft8_tx_poll();
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_FT4);
    CHECK_EQ(asked_s, FT4_TX_MAX_S);
    CHECK_EQ(radio_tx_digital, 1);
    CHECK(ft8_tx_on_air());
    radio_takes(1);
    gen_tx_poll();
    CHECK_EQ(gen_tx_state(), GEN_TX_ON);
    CHECK(gen_tx_now() == &ft4_mode);
    n = voc_run(&lo, &hi);
#ifndef FT8TX_FAKE_LIB
    /* 105 symbols of 48 ms (5.04 s; ramps in the first and last), four
       tones 20.833 Hz apart from the offset */
    CHECK(labs(n - 120960L) < 1200);
    CHECK(hi - lo > 3 * 20833 - 500 && hi - lo < 3 * 20834 + 500);
    CHECK(lo > (FT8_TX_HZ_DEF - 30) * 1000L && hi < (FT8_TX_HZ_DEF + 100) * 1000L);
    printf("FT4: %ld samples (%.3f s), tones %.3f..%.3f Hz\n", n, n / 24000.0, lo / 1000.0, hi / 1000.0);
#else
    printf("FT4: the stand-in transmitter (no SBX_MODES_HOST_LIB): tones not checked (%ld samples)\n", n);
#endif
    radio_tx_hold = 0;
    gen_tx_poll();
    radio_takes(0);
    gen_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
    ft8_tx_poll();
    CHECK(!ft8_tx_on_air());
    CHECK_EQ(gen_tx_armed(GEN_TX_FT4), 1);      /* the contact goes on: still armed */
    /* cycle 3 (22.5 s) heard, nobody answered: CQ again in cycle 4 (30 s) */
    ft8_tx_heard_done(22);
    CHECK_EQ(t.slot, 4);
    /* cycle 4 joined 1.001 s late: skipped, not keyed */
    utc = 30000 + FT4_KEY_LATE_MS + 1;
    ft8_tx_poll();
    CHECK_EQ(asks, 1);
    CHECK_EQ(t.slot, -1);
    CHECK(has(t.note, "too late"));
    ft8_tx_stop();
    ft8_tx_work();
    CHECK_EQ(t.active, 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_FT4), 0);
}

/* FT8 as it was: 15 s slots, a start 1.5 s in still keyed (FT4 would skip) */
static void cq_ft8(void)
{
    long lo, hi, n;

    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_FT8, 1, 1), 0);
    utc = 10000;                        /* slot 0, 10 s in: the next is slot 1 */
    CHECK_EQ(ft8_tx_cq(), 0);
    ft8_tx_work();
    CHECK_EQ(t.mode, FT8_M_FT8);
    CHECK_EQ(t.slot, 1);
    CHECK_EQ(ft8_tx_ours(15), 1);
    CHECK_EQ(ft8_tx_ours(30), 0);
    utc = 15000 + 1500;
    ft8_tx_poll();
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_FT8);
    CHECK_EQ(asked_s, TX_MAX_S);
    radio_takes(1);
    gen_tx_poll();
    CHECK(gen_tx_now() == &ft8_mode);
    n = voc_run(&lo, &hi);
#ifndef FT8TX_FAKE_LIB
    CHECK(labs(n - 303360L) < 4000);    /* 79 x 0.16 s = 12.64 s */
    CHECK(hi - lo > 7 * 6250 - 300 && hi - lo < 7 * 6250 + 300);
    printf("FT8: %ld samples (%.3f s), tones %.3f..%.3f Hz\n", n, n / 24000.0, lo / 1000.0, hi / 1000.0);
#else
    (void)n;
#endif
    radio_tx_hold = 0;
    gen_tx_poll();
    radio_takes(0);
    gen_tx_poll();
    ft8_tx_stop();
    ft8_tx_work();
}

/* answering: only a line of the page's mode; the turn opposite theirs */
static void answer(void)
{
    struct ft8_line l;

    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_FT4, 1, 1), 0);
    CHECK_EQ(gen_tx_unlock(GEN_TX_FT8, 1, 1), 0);
    memset(&l, 0, sizeof l);
    strcpy(l.text, "CQ N0CALL FN31");
    l.snr_db = -5;
    l.mode = FT8_M_FT8;                  /* heard in FT8 */
    l.slot_s = 15;
    page_ft4 = 1;                       /* the page now in FT4 */
    CHECK_EQ(ft8_tx_answer(&l), -1);
    CHECK(has(last_note, "heard in FT8"));
    CHECK_EQ(gen_tx_armed(GEN_TX_FT4) | gen_tx_armed(GEN_TX_FT8), 0);
    l.mode = FT8_M_FT4;
    l.slot_s = 22;                      /* their cycle 3, odd: ours even */
    utc = 30000 - 2000;
    CHECK_EQ(ft8_tx_answer(&l), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_FT4), 1);
    ft8_tx_work();
    CHECK_EQ(t.mode, FT8_M_FT4);
    CHECK_EQ(t.parity, 0);              /* the turn opposite theirs */
#ifndef FT8TX_FAKE_LIB
    /* N0CALL is no standard call (four letters after the digit): FT8's
       77 bits cannot carry "N0CALL K1ABC FN42" in full, so the contact
       ends here, with a note, before anything is keyed */
    CHECK_EQ(t.slot, -1);
    CHECK_EQ(t.active, 0);
    CHECK(has(t.note, "can't send"));
    CHECK_EQ(gen_tx_armed(GEN_TX_FT4), 0);
#else
    CHECK_EQ(t.slot, 4);                /* 30.0 s */
#endif
    ft8_tx_stop();
    ft8_tx_work();

    /* an FT8 CQ or answer while an FT4 contact is on (the page switched
       back without the stop the page's key makes): refused */
    utc = 30000 - 2000;
    CHECK_EQ(ft8_tx_cq(), 0);
    ft8_tx_work();
    CHECK_EQ(t.active, 1);
    CHECK_EQ(t.mode, FT8_M_FT4);
    CHECK_EQ(t.slot, 4);                /* 30.0 s */
    page_ft4 = 0;
    CHECK_EQ(ft8_tx_cq(), -1);
    CHECK(has(last_note, "an FT4 contact is on"));
    CHECK_EQ(gen_tx_armed(GEN_TX_FT8), 0);
    l.mode = FT8_M_FT8;
    CHECK_EQ(ft8_tx_answer(&l), -1);
    CHECK_EQ(gen_tx_armed(GEN_TX_FT8), 0);
    page_ft4 = 1;
    ft8_tx_stop();
    ft8_tx_work();
    CHECK_EQ(gen_tx_armed(GEN_TX_FT4), 0);
    CHECK_EQ(asks, 0);
}

/* the sequencer's FT8 texts made JT65's: reports clamped to -01..-30, RR73
   as RRR; JT65 then reads each back as sent (the library's check) */
static void jt65_text(void)
{
    char o[40];

    CHECK_EQ(ft8_tx_jt65_text("CQ K1ABC FN42", o, sizeof o), 0);
    CHECK(host_same(o, "CQ K1ABC FN42"));
    CHECK_EQ(ft8_tx_jt65_text("N0CALL K1ABC +05", o, sizeof o), 0);
    CHECK(host_same(o, "N0CALL K1ABC -01"));
    CHECK_EQ(ft8_tx_jt65_text("N0CALL K1ABC -07", o, sizeof o), 0);
    CHECK(host_same(o, "N0CALL K1ABC -07"));
    CHECK_EQ(ft8_tx_jt65_text("N0CALL K1ABC R-24", o, sizeof o), 0);
    CHECK(host_same(o, "N0CALL K1ABC R-24"));
    CHECK_EQ(ft8_tx_jt65_text("N0CALL K1ABC R+00", o, sizeof o), 0);
    CHECK(host_same(o, "N0CALL K1ABC R-01"));
    CHECK_EQ(ft8_tx_jt65_text("N0CALL K1ABC -35", o, sizeof o), 0);
    CHECK(host_same(o, "N0CALL K1ABC -30"));
    CHECK_EQ(ft8_tx_jt65_text("N0CALL K1ABC RR73", o, sizeof o), 0);
    CHECK(host_same(o, "N0CALL K1ABC RRR"));
    CHECK_EQ(ft8_tx_jt65_text("N0CALL K1ABC 73", o, sizeof o), 0);
    CHECK(host_same(o, "N0CALL K1ABC 73"));
    CHECK_EQ(ft8_tx_jt65_text("K1ABC  N0CALL   FN31", o, sizeof o), 0);    /* one space between */
    CHECK(host_same(o, "K1ABC N0CALL FN31"));
    CHECK_EQ(ft8_tx_jt65_text("CQ K1ABC FN42", o, 13), -1);   /* does not fit */
    CHECK_EQ(ft8_tx_jt65_text("CQ K1ABC FN42", o, 14), 0);
#ifndef FT8TX_FAKE_LIB
    {
        char back[40];

        CHECK_EQ(sbx_jt65_check("CQ K1ABC FN42", back, sizeof back), 1);
        CHECK(host_same(back, "CQ K1ABC FN42"));
        CHECK_EQ(ft8_tx_jt65_text("K1ABC K1ABC R+12", o, sizeof o), 0);
        CHECK_EQ(sbx_jt65_check(o, back, sizeof back), 1);      /* a report JT65 has */
        CHECK(host_same(back, o));
        CHECK(sbx_jt65_check("K1ABC K1ABC R+12", back, sizeof back) != 1 || !host_same(back, "K1ABC K1ABC R+12"));
    }
#endif
}

/* CQ in JT65: the next minute, keyed 0.9 s in with JT65's limits and its
   50 s ask, 126 symbols from the sync tone at the offset; then the minute
   after next, skipped if later than 2 s */
static void cq_jt65(void)
{
    char s[64];
    long lo, hi, n;

    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_FT8, 1, 1), 0);
    page_jt65 = 1;
    CHECK_EQ(ft8_tx_locked(), 1);       /* FT8's unlock is not JT65's */
    CHECK_EQ(ft8_tx_cq(), -1);
    CHECK(has(last_note, "JT65 TX locked"));
    CHECK_EQ(gen_tx_armed(GEN_TX_JT65) | gen_tx_armed(GEN_TX_FT8), 0);
    CHECK_EQ(gen_tx_unlock(GEN_TX_JT65, 1, 1), 0);
    tx_guard_set_enabled(0);
    CHECK_EQ(ft8_tx_cq(), -1);          /* Transmit OFF first */
    CHECK_EQ(gen_tx_armed(GEN_TX_JT65), 0);
    tx_guard_set_enabled(1);
    tx_guard_operator();
    utc = 10000;                        /* minute 0, 10 s in */
    CHECK_EQ(ft8_tx_cq(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_JT65), 1);
    ft8_tx_work();
    CHECK_EQ(t.mode, FT8_M_JT65);
    CHECK_EQ(t.active, 1);
    CHECK_EQ(t.slot, 1);                /* 00:01:00 */
    CHECK_EQ(t.parity, 1);
    CHECK(has(t.text, "CQ K1ABC FN42"));
    ft8_tx_status(s, sizeof s);
    CHECK(has(s, "next 01:00 CQ K1ABC FN42"));
    CHECK_EQ(ft8_tx_ours(60), 1);
    CHECK_EQ(ft8_tx_ours(119), 1);
    CHECK_EQ(ft8_tx_ours(120), 0);
    utc = 60000 + JT65_KEY_AT_MS - 1;
    ft8_tx_poll();
    CHECK_EQ(asks, 0);
    utc = 60000 + JT65_KEY_AT_MS;
    ft8_tx_poll();
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_JT65);
    CHECK_EQ(asked_s, JT65_TX_MAX_S);
    CHECK_EQ(radio_tx_digital, 1);
    radio_takes(1);
    gen_tx_poll();
    CHECK_EQ(gen_tx_state(), GEN_TX_ON);
    CHECK(gen_tx_now() == &jt65_mode);
    n = voc_run(&lo, &hi);
#ifndef FT8TX_FAKE_LIB
    /* 126 symbols of 4096/11025 s (46.81 s): the sync tone at the offset,
       the data 2..65 steps of 2.6917 Hz above it */
    CHECK(labs(n - (long)SBX_JT65_TX_SAMPLES) < 100);
    CHECK(lo > (FT8_TX_HZ_DEF - 1) * 1000L && lo < (FT8_TX_HZ_DEF + 1) * 1000L);
    CHECK(hi > lo + 2 * 2691 && hi < lo + 66 * 2692);
    printf("JT65: %ld samples (%.3f s), tones %.3f..%.3f Hz\n", n, n / 24000.0, lo / 1000.0, hi / 1000.0);
#else
    printf("JT65: the stand-in transmitter (no SBX_MODES_HOST_LIB): tones not checked (%ld samples)\n", n);
#endif
    radio_tx_hold = 0;
    gen_tx_poll();
    radio_takes(0);
    gen_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
    ft8_tx_poll();
    CHECK(!ft8_tx_on_air());
    CHECK_EQ(gen_tx_armed(GEN_TX_JT65), 1);     /* the contact goes on */
    /* minute 2 heard, nobody answered: CQ again in minute 3 */
    ft8_tx_heard_done(120);
    CHECK_EQ(t.slot, 3);
    utc = 180000 + KEY_LATE_MS + 1;     /* 2.001 s late: skipped */
    ft8_tx_poll();
    CHECK_EQ(asks, 1);
    CHECK_EQ(t.slot, -1);
    CHECK(has(t.note, "too late"));
    ft8_tx_stop();
    ft8_tx_work();
    CHECK_EQ(t.active, 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_JT65), 0);
}

/* answering in JT65: only a JT65 line on a JT65 page, the minute opposite
   theirs; a text JT65 cannot carry ends the contact unkeyed */
static void answer_jt65(void)
{
    struct ft8_line l;

    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_JT65, 1, 1), 0);
    memset(&l, 0, sizeof l);
    strcpy(l.text, "CQ N0CALL FN31");
    l.snr_db = -18;
    l.mode = FT8_M_FT8;                 /* heard in FT8 */
    l.slot_s = 120;
    page_jt65 = 1;
    CHECK_EQ(ft8_tx_answer(&l), -1);
    CHECK(has(last_note, "JT65: that line was heard in FT8"));
    l.mode = FT8_M_JT65;
    page_jt65 = 0;
    CHECK_EQ(ft8_tx_answer(&l), -1);    /* the page in FT8 */
    CHECK(has(last_note, "FT8: that line was heard in JT65"));
    CHECK_EQ(gen_tx_armed(GEN_TX_JT65) | gen_tx_armed(GEN_TX_FT8), 0);
    page_jt65 = 1;
    utc = 170000;                       /* minute 2 heard, minute 3 next */
    CHECK_EQ(ft8_tx_answer(&l), 0);
    ft8_tx_work();
    CHECK_EQ(t.mode, FT8_M_JT65);
    CHECK_EQ(t.parity, 1);              /* minute 2 theirs, even: ours odd */
#ifndef FT8TX_FAKE_LIB
    /* "N0CALL K1ABC FN42": N0CALL is no standard call, which JT65's 72
       bits need: refused at the scheduling, nothing keyed */
    CHECK_EQ(t.slot, -1);
    CHECK_EQ(t.active, 0);
    CHECK(has(t.note, "in JT65"));
    CHECK_EQ(gen_tx_armed(GEN_TX_JT65), 0);
#else
    CHECK_EQ(t.slot, 3);
#endif
    ft8_tx_stop();
    ft8_tx_work();
    CHECK_EQ(asks, 0);
}

/* "ft8 tx" says the power that goes out, not the one RF POWER is set to */
static void power_said(void)
{
    int was = tx_guard_max_power();

    radio_tx_power = 100;
    CHECK_EQ(tx_guard_set_max_power(10), 0);
    CHECK_EQ(ft8_cmd(0, 0), CMD_OK);
    CHECK(has(said, ", power 10 %"));
    radio_tx_power = 5;
    CHECK_EQ(ft8_cmd(0, 0), CMD_OK);
    CHECK(has(said, ", power 5 %"));
    CHECK_EQ(tx_guard_set_max_power(was), 0);
    radio_tx_power = 1;
}

/* job 02: the operator's CQ slot (auto/even/odd) and CQ tries. The slot
 * shapes only a CQ; answering always takes the turn opposite theirs. Tries
 * can only be fewer than the library's 5, never more than tx_guard's. */
static void cq_slot_tries(void)
{
    /* even: parity 0, whatever slot is next */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_FT8, 1, 1), 0);
    utc = 10000;                        /* the next cycle to come is 1 (odd) */
    ft8_tx_set_slot(FT8_CQ_SLOT_EVEN);
    CHECK_EQ(ft8_tx_slot(), FT8_CQ_SLOT_EVEN);
    CHECK_EQ(ft8_tx_cq(), 0);
    ft8_tx_work();
    CHECK_EQ(t.parity, 0u);
    CHECK_EQ(t.slot, 2);                /* cycle 1 is odd: pushed to 2 */
    CHECK_EQ(ft8_tx_ours(30), 1);       /* cycle 2 (even): ours */
    CHECK_EQ(ft8_tx_ours(15), 0);       /* cycle 1 (odd): theirs */
    ft8_tx_stop();
    ft8_tx_work();

    /* odd: parity 1 */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_FT8, 1, 1), 0);
    utc = 10000;
    ft8_tx_set_slot(FT8_CQ_SLOT_ODD);
    CHECK_EQ(ft8_tx_cq(), 0);
    ft8_tx_work();
    CHECK_EQ(t.parity, 1u);
    CHECK_EQ(t.slot, 1);
    CHECK_EQ(ft8_tx_ours(15), 1);
    ft8_tx_stop();
    ft8_tx_work();

    /* auto: the next slot to come (cycle 1, odd here), as it always was */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_FT8, 1, 1), 0);
    utc = 10000;
    ft8_tx_set_slot(99);                /* out of range: auto */
    CHECK_EQ(ft8_tx_slot(), FT8_CQ_SLOT_AUTO);
    CHECK_EQ(ft8_tx_cq(), 0);
    ft8_tx_work();
    CHECK_EQ(t.parity, 1u);
    CHECK_EQ(t.slot, 1);
    ft8_tx_stop();
    ft8_tx_work();

    /* tries: never above the library's 5, out of range is the default */
    ft8_tx_set_tries(2);
    CHECK_EQ(ft8_tx_tries(), 2);
    ft8_tx_set_tries(99);
    CHECK_EQ(ft8_tx_tries(), CQ_TIMES);
    ft8_tx_set_tries(0);
    CHECK_EQ(ft8_tx_tries(), CQ_TIMES);

    /* a CQ with tries 2 gives up after two unanswered turns */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_FT8, 1, 1), 0);
    utc = 10000;
    ft8_tx_set_slot(FT8_CQ_SLOT_ODD);   /* ours is odd, theirs even */
    ft8_tx_set_tries(2);
    CHECK_EQ(ft8_tx_cq(), 0);
    ft8_tx_work();
    CHECK_EQ(t.active, 1);
    ft8_tx_heard_done(30);              /* cycle 2 (even, theirs) done, next ours: 1 of 2 */
    CHECK_EQ(t.active, 1);
    ft8_tx_heard_done(60);              /* 2 of 2: give up */
    CHECK_EQ(t.active, 0);
    CHECK(has(t.note, "CQ 2 times, no answer"));
    ft8_tx_stop();
    ft8_tx_work();
}

int main(void)
{
#ifdef FT8TX_FAKE_LIB
    printf("sequencer and transmitters: a stand-in (no SBX_MODES_HOST_LIB)\n");
#else
    printf("sequencer and transmitters: shackbox-modes' own (its host build)\n");
#endif
    cycles();
    locks();
    others_kept();
    no_utc();
    cq_ft4();
    cq_ft8();
    answer();
    jt65_text();
    cq_jt65();
    answer_jt65();
    power_said();
    cq_slot_tries();
    return check_done("test_ft8_tx");
}
