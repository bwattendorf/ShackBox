/* FT8 transmit: see ft8_tx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "ft8_rx.h"
#include "ft8_tx.h"
#include "gen_tx.h"
#include "gps.h"
#include "lib.h"
#include "log.h"
#include "modes.h"
#include "menu_ui.h"
#include "mode_cfg.h"
#include "shackbox_ft4.h"
#include "shackbox_ft8.h"
#include "shackbox_ft8q.h"
#include "shackbox_jt65.h"
#include "radio.h"
#include "remote.h"
#include "settings.h"
#include "station.h"
#include "tx_guard.h"

#undef LOG_TAG
#define LOG_TAG "ft8"

#define KEY_AT_MS    400                /* into our slot: the symbols start about 0.5 s in */
#define KEY_LATE_MS  2000               /* later than this: this slot is skipped */
#define TX_MAX_S     14                 /* 79 x 0.16 s = 12.64 s, and the margin */
/* FT4: 7.5 s cycles, 11520 a day; 105 symbols x 48 ms = 5.04 s from about
   0.5 s in, so a cycle joined at most 1 s late still ends by 6.6 s */
#define FT4_KEY_LATE_MS 1000
#define FT4_TX_MAX_S 7
/* JT65A: 126 symbols of 4096/11025 s (46.8 s) from 1 s into the UTC
   minute; keyed 0.9 s in, skipped if later than 2 s (its receivers find
   starts up to 5 s late), let go by 50 s after the key */
#define JT65_KEY_AT_MS 900
#define JT65_TX_MAX_S 50
#define CQ_TIMES     5                  /* CQ this often unanswered, then stop (tx_guard's FT8 tries) */
#define TEXT_N       40

enum req { REQ_NONE, REQ_CQ, REQ_ANSWER, REQ_STOP };

static struct {
    int offset_hz;
    int cq_slot;                        /* FT8_CQ_SLOT_* the operator chose */
    int cq_tries;                       /* a CQ repeats this often, then stops (<= CQ_TIMES) */
    /* the gui's request, for the ft8 task */
    enum req req;
    char req_call[FT8_CALL_MAX + 1];
    int req_snr;
    uint32_t req_slot_s;
    int req_mode;                       /* the request's mode: the page's (FT8_M_*) */
    /* the contact */
    int mode;                           /* FT8_M_FT8 (15 s), FT8_M_FT4 (7.5 s), FT8_M_JT65 (60 s) */
    int active;
    unsigned parity;                    /* the slots we send in */
    int cq_left;
    /* what to send, in which slot (number in the day; -1 none) */
    char text[TEXT_N];
    int32_t slot;
    /* the transmitter */
    int keyed;                          /* gen_tx has our transmission (asked, on or ending) */
    char sent[TEXT_N];                  /* the last sent (the voc task loads it), for the status */
    int sent_hz;                        /* ... at this offset */
    volatile int bad;                   /* the voc task: the modulator refused it */
    char note[48];                      /* the last thing gone wrong */
} t = { .offset_hz = FT8_TX_HZ_DEF, .cq_slot = FT8_CQ_SLOT_AUTO, .cq_tries = CQ_TIMES, .slot = -1 };

_Static_assert(FT8_CQ_TRIES_DEF == CQ_TIMES, "ft8_tx's CQ tries default is the header's");

/* the voc task, once keyed: the message (checked by the ft8 task when it
   was scheduled) and the offset loaded, the symbols started. The library
   is built hard-float: the gui task, which has no VFP, never calls it. A
   message it refuses leaves nothing to send: it ends at once */
static void start(void)
{
    t.bad = sbx_ft8_set_message(t.sent) != 0;
    if (t.bad)
        return;
    sbx_ft8_set_offset_hz(t.sent_hz);
    sbx_ft8_tx_start();
}

static int freq(int16_t mic, int16_t *out)
{
    if (t.bad) {
        for (int k = 0; k < LINK_TX_PER; k++)
            out[k] = 0;
        return 0;
    }
    return sbx_ft8_tx_sample(mic, out);
}

/* the same for FT4: FT8's 77-bit texts, its own 4-tone symbols (20.833 Hz
   apart, 48 ms) */
static void start4(void)
{
    t.bad = sbx_ft4_set_message(t.sent) != 0;
    if (t.bad)
        return;
    sbx_ft4_set_offset_hz(t.sent_hz);
    sbx_ft4_tx_start();
}

static int freq4(int16_t mic, int16_t *out)
{
    if (t.bad) {
        for (int k = 0; k < LINK_TX_PER; k++)
            out[k] = 0;
        return 0;
    }
    return sbx_ft4_tx_sample(mic, out);
}

/* the same for JT65A: the sequencer's text made JT65's when it was
   scheduled (ft8_tx_jt65_text, checked by sbx_jt65_check in the ft8 task),
   the sync tone at the offset, the data tones 2..65 steps of 2.69 Hz above */
static void start65(void)
{
    t.bad = sbx_jt65_tx_start(t.sent, SBX_JT65_A, t.sent_hz) != 0;
}

static int freq65(int16_t mic, int16_t *out)
{
    int n = 0;

    (void)mic;
    if (!t.bad)
        n = sbx_jt65_tx_next(out, LINK_TX_PER);
    for (int k = n < 0 ? 0 : n; k < LINK_TX_PER; k++)
        out[k] = 0;                     /* the end: the carrier at the dial's offset 0 */
    return n == LINK_TX_PER;
}

/* FT8 on the shared path (gen_tx.h): the library's transmitter as its
   FREQ carrier, USB only, FT8's limits (tx_guard.h TXG_SRC_FT8) */
static const struct gen_tx_mode ft8_mode = {
    .name    = "FT8",
    .kind    = GEN_TX_FT8,
    .src     = TXG_SRC_FT8,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_USB,
    .ask_s   = TX_MAX_S,
    .start   = start,
    .stop    = sbx_ft8_tx_stop,
    .freq    = freq,
};

/* FT4 on the same path: its own lock (GEN_TX_BENCH_FT4) and limits
   (TXG_SRC_FT4), USB only */
static const struct gen_tx_mode ft4_mode = {
    .name    = "FT4",
    .kind    = GEN_TX_FT4,
    .src     = TXG_SRC_FT4,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_USB,
    .ask_s   = FT4_TX_MAX_S,
    .start   = start4,
    .stop    = sbx_ft4_tx_stop,
    .freq    = freq4,
};

/* JT65 on the same path: its own lock (GEN_TX_BENCH_JT65) and limits
   (TXG_SRC_JT65, its ask over radio.c's 30 s: tx_guard_ask_max), USB only */
static const struct gen_tx_mode jt65_mode = {
    .name    = "JT65",
    .kind    = GEN_TX_JT65,
    .src     = TXG_SRC_JT65,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_USB,
    .ask_s   = JT65_TX_MAX_S,
    .start   = start65,
    .stop    = sbx_jt65_tx_abort,
    .freq    = freq65,
};

/* the contact's (FT8_M_*): FT8, FT4 or JT65 */
static const struct gen_tx_mode *mode_of(int mode)
{
    return mode == FT8_M_FT4 ? &ft4_mode : mode == FT8_M_JT65 ? &jt65_mode : &ft8_mode;
}

static int kind_of(int mode)
{
    return mode == FT8_M_FT4 ? GEN_TX_FT4 : mode == FT8_M_JT65 ? GEN_TX_JT65 : GEN_TX_FT8;
}

static const char *name_of(int mode)
{
    return mode_of(mode)->name;
}

static int cycle_ms(int mode)
{
    return ft8_mode_slot_ms(mode);
}

static int32_t cycles_a_day(int mode)
{
    return 86400000 / cycle_ms(mode);
}

/* the cycle starting at UTC second @slot_s (whole: FT4's start on the
   half second), its number in the day */
static int32_t cycle_of(int mode, uint32_t slot_s)
{
    return (int32_t)(mode == FT8_M_FT4 ? FT4_SLOT_OF(slot_s) : mode == FT8_M_JT65 ? JT65_SLOT_OF(slot_s)
                     : FT8_SLOT_OF(slot_s));
}

/* how far into our period the key goes down, and the latest it may */
static int key_at_ms(int mode)
{
    return mode == FT8_M_JT65 ? JT65_KEY_AT_MS : KEY_AT_MS;
}

static int key_late_ms(int mode)
{
    return mode == FT8_M_FT4 ? FT4_KEY_LATE_MS : KEY_LATE_MS;
}

int ft8_tx_jt65_text(const char *in, char *out, int size)
{
    char w[16];
    int len = 0;

    if (size < 1)
        return -1;
    out[0] = 0;
    for (int i = 0; ft8_word(in, i, w, sizeof w); i++) {
        char x[8];
        const char *p = w;
        int r = 0, n;

        if (!strcmp(w, "RR73")) {
            p = "RRR";                  /* JT65 has no RR73 */
        } else {
            const char *q = w;

            if (*q == 'R' && (q[1] == '+' || q[1] == '-'))
                r = 1, q++;
            if ((q[0] == '+' || q[0] == '-') && q[1] >= '0' && q[1] <= '9' && q[2] >= '0' && q[2] <= '9' && !q[3]) {
                n = (q[1] - '0') * 10 + (q[2] - '0');
                n = q[0] == '-' ? -n : n;
                n = n > -1 ? -1 : n < -30 ? -30 : n;    /* JT65's reports: -01 .. -30 */
                format(x, sizeof x, "%s-%02d", r ? "R" : "", -n);
                p = x;
            }
        }
        n = (int)strlen(p);
        if (len + (len ? 1 : 0) + n >= size)
            return -1;
        if (len)
            out[len++] = ' ';
        memcpy(out + len, p, (size_t)n + 1);
        len += n;
    }
    return 0;
}

static void lock(void)
{
    taskENTER_CRITICAL();
}

static void unlock(void)
{
    taskEXIT_CRITICAL();
}

/* our call and grid: the settings', the grid the GPS's when it has a fix */
static int me(char *call, char *grid)
{
    struct settings s;
    char g[8];

    settings_get(&s);
    memcpy(call, s.ft8_call, sizeof s.ft8_call);
    call[sizeof s.ft8_call - 1] = 0;
    gps_grid(g);
    if (g[0]) {
        memcpy(grid, g, 4);
        grid[4] = 0;
    } else {
        memcpy(grid, s.ft8_grid, 4);
        grid[4] = 0;
    }
    return call[0] && strlen(grid) == 4 ? 0 : -1;
}

/* the gui task, the operator's touch: a request may go. FT8 is armed
   (gen_tx_arm: Transmit ON, unlocked, a touch on the panel just now) for
   this contact; it is disarmed when the contact ends */
static int can_ask(int mode)
{
    char call[16], grid[8], n[48];
    int why;

    if (me(call, grid)) {
        format(n, sizeof n, "%s: no call or grid (console: ft8 call)", name_of(mode));
        menu_ui_note(n);
        return -1;
    }
    if (t.active && t.mode != mode) {   /* another mode's contact: stopped first (the page does) */
        format(n, sizeof n, "%s: an %s contact is on", name_of(mode), name_of(t.mode));
        menu_ui_note(n);
        return -1;
    }
    /* what would refuse it, before arming: arming disarms every other
       mode (the BBS's AUTO, the APRS timer; #109 A4) */
    why = gen_tx_check(mode_of(mode), radio.hz, radio.mode);
    if (why == TXG_OK && ft8_rx_utc_ms() < 0) {
        /* no UTC time (no GPS fix): no slot could ever be keyed
           (next_slot), so say so now, on the page too, and arm nothing
           (#109 A5, as WSPR does) */
        format(n, sizeof n, "%s: no UTC time: the GPS on", name_of(mode));
        menu_ui_note(n);
        lock();
        if (!t.active)
            format(t.note, sizeof t.note, "no UTC time: the GPS on");
        unlock();
        return -1;
    }
    if (why == TXG_OK)
        why = gen_tx_arm(kind_of(mode));
    if (why != TXG_OK) {
        if (why == TXG_LOCKED)
            format(n, sizeof n, "%s TX locked: bench check first", name_of(mode));
        else if (why == TXG_NO_OPERATOR || why == TXG_TX_OFF)
            format(n, sizeof n, "%s", why == TXG_NO_OPERATOR ? "FT8: touch the screen to transmit"
                                      : "FT8: transmit is off (SET > Function)");
        else
            format(n, sizeof n, "%s: %s", name_of(mode), why == TXG_NO_MODE ? "USB only" : gen_tx_why_text(why));
        menu_ui_note(n);
        return -1;
    }
    return 0;
}

int ft8_tx_cq(void)
{
    int mode = ft8_rx_mode();           /* the page's mode */

    if (can_ask(mode))
        return -1;
    lock();
    t.req = REQ_CQ;
    t.req_mode = mode;
    unlock();
    return 0;
}

int ft8_tx_answer(const struct ft8_line *l)
{
    char call[FT8_CALL_MAX + 1];

    if (ft8_sender(l->text, call, sizeof call)) {
        menu_ui_note("FT8: no call to answer in that");
        return -1;
    }
    if (l->mode != ft8_rx_mode()) {     /* heard in another mode: its timing is not the page's */
        char n[48];

        format(n, sizeof n, "%s: that line was heard in %s", name_of(ft8_rx_mode()), name_of(l->mode));
        menu_ui_note(n);
        return -1;
    }
    if (can_ask(l->mode))
        return -1;
    lock();
    t.req_mode = l->mode;
    strcpy(t.req_call, call);
    t.req_snr = l->snr_db;
    t.req_slot_s = l->slot_s;
    t.req = REQ_ANSWER;
    unlock();
    return 0;
}

void ft8_tx_stop(void)
{
    lock();
    t.req = REQ_STOP;
    t.slot = -1;
    unlock();
    gen_tx_disarm(GEN_TX_FT8);          /* a transmission: gen_tx lets go at its next poll */
    gen_tx_disarm(GEN_TX_FT4);
    gen_tx_disarm(GEN_TX_JT65);
}

int ft8_tx_locked(void)
{
    return gen_tx_locked(kind_of(ft8_rx_mode()));    /* the page's mode */
}

int ft8_tx_mode(void)
{
    return t.mode;
}

int ft8_tx_offset(void)
{
    return t.offset_hz;
}

void ft8_tx_set_offset(int hz)
{
    t.offset_hz = hz < 300 ? 300 : hz > 2600 ? 2600 : hz;
}

int ft8_tx_slot(void)
{
    return t.cq_slot;
}

void ft8_tx_set_slot(int slot)
{
    t.cq_slot = slot >= FT8_CQ_SLOT_EVEN && slot <= FT8_CQ_SLOT_ODD ? slot : FT8_CQ_SLOT_AUTO;
}

int ft8_tx_tries(void)
{
    return t.cq_tries;
}

void ft8_tx_set_tries(int n)
{
    t.cq_tries = n >= 1 && n <= CQ_TIMES ? n : CQ_TIMES;
}

int ft8_tx_on_air(void)
{
    return t.keyed;
}

/* the slot after now (or this one, if it is still early enough) with
 * @parity, as a number in the day */
static int32_t next_slot(unsigned parity)
{
    int32_t utc = ft8_rx_utc_ms(), ms = cycle_ms(t.mode);
    int32_t n;

    if (utc < 0)
        return -1;
    n = utc / ms + (utc % ms > key_at_ms(t.mode) - 100);
    if ((unsigned)(n & 1) != parity)
        n++;
    return n % cycles_a_day(t.mode);
}

/* the sequencer's next message, for slot @n */
static void schedule(int32_t n)
{
    uint8_t buf[TEXT_N], sym[79];
    char jt[TEXT_N], back[TEXT_N];
    int len = sbx_ft8q_next_tx(buf, sizeof buf - 1);

    if (len > 0 && t.mode == FT8_M_JT65) {     /* JT65's form of it, which it must read back as sent */
        buf[len] = 0;
        if (ft8_tx_jt65_text((const char *)buf, jt, sizeof jt) || sbx_jt65_check(jt, back, sizeof back) != 1 ||
            strcmp(jt, back)) {
            format(t.note, sizeof t.note, "can't send \"%s\" in JT65", (const char *)buf);
            sbx_ft8q_abort();
            len = 0;
        } else {
            len = (int)strlen(jt);
            memcpy(buf, jt, (size_t)len + 1);
        }
    } else if (len > 0) {
        buf[len] = 0;
        if (sbx_ft8_encode((const char *)buf, sym)) {   /* the modulator would refuse it: here, not keyed */
            format(t.note, sizeof t.note, "can't send \"%s\"", (const char *)buf);
            sbx_ft8q_abort();
            len = 0;
        }
    }
    if (len <= 0) {                     /* nothing more: the contact is over */
        lock();
        t.active = 0;
        t.slot = -1;
        unlock();
        gen_tx_disarm(kind_of(t.mode));
        return;
    }
    lock();
    memcpy(t.text, buf, (size_t)len + 1);
    t.slot = n;
    unlock();
}

/* the ft8 task: start the contact asked for */
static void begin(enum req r)
{
    char call[16], grid[8];

    t.mode = t.req_mode;
    if (me(call, grid) || sbx_ft8q_init(call, grid)) {
        format(t.note, sizeof t.note, "bad call or grid: %s %s", call, grid);
        gen_tx_disarm(kind_of(t.mode));
        return;
    }
    if (r == REQ_CQ) {
        int32_t utc = ft8_rx_utc_ms(), ms = cycle_ms(t.mode);

        sbx_ft8q_call_cq();
        if (t.cq_slot == FT8_CQ_SLOT_EVEN)
            t.parity = 0;               /* the even cycles (:00, :30 ...) */
        else if (t.cq_slot == FT8_CQ_SLOT_ODD)
            t.parity = 1;               /* the odd cycles */
        else                            /* auto: the next slot to come, whichever its turn */
            t.parity = (unsigned)(utc / ms + (utc % ms > key_at_ms(t.mode) - 100)) & 1u;
        t.cq_left = t.cq_tries;
    } else {
        sbx_ft8q_answer(t.req_call, t.req_snr);
        t.parity = ((unsigned)cycle_of(t.mode, t.req_slot_s) & 1u) ^ 1u;  /* the other turn to theirs */
        t.cq_left = 0;
    }
    t.active = 1;
    t.note[0] = 0;
    schedule(next_slot(t.parity));
}

void ft8_tx_work(void)
{
    enum req r;

    lock();
    r = t.req;
    t.req = REQ_NONE;
    unlock();
    if (r == REQ_STOP) {
        sbx_ft8q_abort();
        t.active = 0;
        gen_tx_disarm(GEN_TX_FT8);
        gen_tx_disarm(GEN_TX_FT4);
        gen_tx_disarm(GEN_TX_JT65);
    } else if (r == REQ_CQ || r == REQ_ANSWER) {
        begin(r);
    }
}

int ft8_tx_hurry(void)
{
    return t.active;
}

int ft8_tx_ours(uint32_t slot_s)
{
    return t.active && ((unsigned)cycle_of(t.mode, slot_s) & 1u) == t.parity;
}

void ft8_tx_heard(const char *text, int snr_db)
{
    if (t.active && sbx_ft8q_hear(text, snr_db) == 1)
        tx_guard_auto_reply(mode_of(t.mode)->src);     /* they answered: the tries start again */
}

void ft8_tx_heard_done(uint32_t slot_s)
{
    int32_t n = (cycle_of(t.mode, slot_s) + 1) % cycles_a_day(t.mode);

    if (!t.active || (unsigned)(n & 1) != t.parity)
        return;
    if (sbx_ft8q_state() == 1 && --t.cq_left <= 0) {   /* CQ: nobody came */
        sbx_ft8q_abort();
        t.active = 0;
        gen_tx_disarm(kind_of(t.mode));
        format(t.note, sizeof t.note, "CQ %d times, no answer", t.cq_tries);
        return;
    }
    schedule(n);
}

/* the contact ends here, with @why for the page */
static void give_up(const char *why)
{
    lock();
    t.req = REQ_STOP;
    t.slot = -1;
    unlock();
    gen_tx_disarm(kind_of(t.mode));
    format(t.note, sizeof t.note, "%s", why);
}

void ft8_tx_poll(void)
{
    int32_t utc = ft8_rx_utc_ms(), cur, into, ms = cycle_ms(t.mode);
    int why;

    if (t.keyed) {                      /* gen_tx lets go once the symbols are out (the mode's ask at most) */
        if (gen_tx_now() == mode_of(t.mode))
            return;
        t.keyed = 0;
        if (gen_tx_result() == GEN_TX_REFUSED)  /* tx_guard's note says why */
            give_up("transmit refused: contact stopped");
        else if (gen_tx_result() == GEN_TX_CUT)
            give_up("transmit cut: contact stopped");
        return;
    }
    if (utc < 0 || t.slot < 0)
        return;
    cur = utc / ms;
    into = utc % ms;
    if (t.slot != cur)
        return;
    if (into < key_at_ms(t.mode))
        return;
    if (into > key_late_ms(t.mode) || !gen_tx_armed(kind_of(t.mode))) {
        lock();
        t.slot = -1;
        unlock();
        format(t.note, sizeof t.note, "too late for the slot: skipped");
        return;
    }
    strcpy(t.sent, t.text);             /* the voc task loads it (start) */
    t.sent_hz = t.offset_hz;
    t.bad = 0;
    lock();
    t.slot = -1;
    unlock();
    why = gen_tx_start(mode_of(t.mode), radio.hz, radio.mode);  /* asks with the mode's limits (tx_guard.h) */
    if (why != TXG_OK) {
        char n[48];

        format(n, sizeof n, "transmit refused: %s", why == TXG_NO_MODE ? "USB only" : gen_tx_why_text(why));
        give_up(n);
        return;
    }
    t.keyed = 1;
    LOGI("TX %s %s at %d Hz, %ld ms into the slot", name_of(t.mode), t.sent, t.offset_hz, (long)into);
}

void ft8_tx_status(char *out, int size)
{
    if (ft8_tx_locked())
        format(out, size, "TX locked (bench check first)");
    else if (t.keyed)
        format(out, size, "TX %s", t.sent);
    else if (t.note[0] && !t.active)
        format(out, size, "TX: %s", t.note);
    else if (t.active && t.slot >= 0) {
        int32_t s10 = t.slot * (cycle_ms(t.mode) / 100);    /* tenths of a second into the day */

        if (t.mode == FT8_M_FT4)
            format(out, size, "next %02ld:%02ld.%ld %s", (long)(s10 / 600 % 60), (long)(s10 / 10 % 60),
                        (long)(s10 % 10), t.text);
        else
            format(out, size, "next %02ld:%02ld %s", (long)(s10 / 600 % 60), (long)(s10 / 10 % 60), t.text);
    }
    else if (t.active)
        format(out, size, "TX waiting for an answer");
    else
        format(out, size, "TX ready at %d Hz", t.offset_hz);
}

int ft8_cmd(int argc, char **argv)
{
    struct settings s;

    if (argc >= 2 && same_text(argv[0], "call")) {
        char c[STATION_CALL_MAX + 1];

        if (station_call(argv[1], c, sizeof c)) {
            say("not a call: 3 to %d letters, digits and '/'\n", STATION_CALL_MAX);
            return CMD_USAGE;
        }
        settings_get(&s);
        memset(s.ft8_call, 0, sizeof s.ft8_call);
        memcpy(s.ft8_call, c, strlen(c));
        settings_set(&s);
    } else if (argc >= 2 && same_text(argv[0], "grid")) {
        char g[STATION_GRID_LEN + 1];

        if (station_grid(argv[1], g)) {
            say("not a grid square: two letters A..R, two digits (FN31)\n");
            return CMD_USAGE;
        }
        settings_get(&s);
        memset(s.ft8_grid, 0, sizeof s.ft8_grid);
        memcpy(s.ft8_grid, g, STATION_GRID_LEN);
        settings_set(&s);
    } else if (argc >= 1 && same_text(argv[0], "unlock")) {   /* gen_tx's lock: for the bench, not saved */
        if (gen_tx_unlock(GEN_TX_FT8, 1, remote_local()))
            say("ft8 unlock: refused; the USB console only (not Wi-Fi or Bluetooth)\n");
    } else if (argc >= 1 && same_text(argv[0], "lock")) {
        gen_tx_unlock(GEN_TX_FT8, 0, remote_local());
        ft8_tx_stop();
    } else if (argc >= 2 && same_text(argv[0], "offset")) {
        int ok;
        uint32_t hz = parse_number(argv[1], 10, &ok);

        if (!ok)
            return CMD_USAGE;
        ft8_tx_set_offset((int)hz);
    } else if (argc >= 2 && same_text(argv[0], "slot")) {
        struct mode_cfg m;
        int slot = same_text(argv[1], "auto") ? FT8_CQ_SLOT_AUTO
                 : same_text(argv[1], "even") ? FT8_CQ_SLOT_EVEN
                 : same_text(argv[1], "odd")  ? FT8_CQ_SLOT_ODD : -1;

        if (slot < 0) {
            say("ft8 slot: auto, even or odd\n");
            return CMD_USAGE;
        }
        ft8_tx_set_slot(slot);
        mode_cfg_load(&m);
        m.ft8_slot = slot;
        mode_cfg_store(&m);
    } else if (argc >= 2 && same_text(argv[0], "tries")) {
        int ok;
        uint32_t n = parse_number(argv[1], 10, &ok);
        struct mode_cfg m;

        if (!ok || n < 1 || n > FT8_CQ_TRIES_DEF) {
            say("ft8 tries: 1 to %d (fewer CQ calls before it stops)\n", FT8_CQ_TRIES_DEF);
            return CMD_USAGE;
        }
        ft8_tx_set_tries((int)n);
        mode_cfg_load(&m);
        m.ft8_tries = (int)n;
        mode_cfg_store(&m);
    } else if (argc) {
        return CMD_USAGE;
    }
    {
        char call[16], grid[8], st[64];

        me(call, grid);
        ft8_tx_status(st, sizeof st);
        static const char *const slot_name[] = { "auto", "even", "odd" };

        say("FT8 TX %s; call %s, grid %s, offset %d Hz, slot %s, tries %d, power %d %%\n%s\n",
            ft8_tx_locked() ? "locked" : "UNLOCKED", call[0] ? call : "(none)", grid[0] ? grid : "(none)",
            t.offset_hz, slot_name[t.cq_slot], t.cq_tries, tx_guard_power(radio_tx_power), st);
    }
    return CMD_OK;
}
