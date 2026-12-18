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
#include "shackbox_ft4.h"
#include "shackbox_ft8.h"
#include "shackbox_ft8q.h"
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
#define CQ_TIMES     5                  /* CQ this often unanswered, then stop (tx_guard's FT8 tries) */
#define TEXT_N       40

enum req { REQ_NONE, REQ_CQ, REQ_ANSWER, REQ_STOP };

static struct {
    int offset_hz;
    /* the gui's request, for the ft8 task */
    enum req req;
    char req_call[FT8_CALL_MAX + 1];
    int req_snr;
    uint32_t req_slot_s;
    int req_ft4;                        /* the request's mode: FT4 (the page's), else FT8 */
    /* the contact */
    int ft4;                            /* FT4 (7.5 s cycles), else FT8 (15 s) */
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
} t = { .offset_hz = FT8_TX_HZ_DEF, .slot = -1 };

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

/* the contact's: FT4 or FT8 */
static const struct gen_tx_mode *mode_of(int ft4)
{
    return ft4 ? &ft4_mode : &ft8_mode;
}

static int kind_of(int ft4)
{
    return ft4 ? GEN_TX_FT4 : GEN_TX_FT8;
}

static int cycle_ms(int ft4)
{
    return ft4 ? FT4_SLOT_MS : FT8_SLOT_MS;
}

static int32_t cycles_a_day(int ft4)
{
    return 86400000 / cycle_ms(ft4);
}

/* the cycle starting at UTC second @slot_s (whole: FT4's start on the
   half second), its number in the day */
static int32_t cycle_of(int ft4, uint32_t slot_s)
{
    return (int32_t)(ft4 ? FT4_SLOT_OF(slot_s) : FT8_SLOT_OF(slot_s));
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
static int can_ask(int ft4)
{
    char call[16], grid[8];
    int why;

    if (me(call, grid)) {
        menu_ui_note(ft4 ? "FT4: no call or grid (console: ft8 call)" : "FT8: no call or grid (console: ft8 call)");
        return -1;
    }
    if (t.active && t.ft4 != ft4) {     /* the other mode's contact: stopped first (the page does) */
        menu_ui_note(ft4 ? "FT4: an FT8 contact is on" : "FT8: an FT4 contact is on");
        return -1;
    }
    why = gen_tx_arm(kind_of(ft4));
    if (why != TXG_OK) {
        menu_ui_note(why == TXG_LOCKED ? (ft4 ? "FT4 TX locked: bench check first" : "FT8 TX locked: bench check first") :
                     why == TXG_NO_OPERATOR ? "FT8: touch the screen to transmit" :
                     "FT8: transmit is off (SET > Function)");
        return -1;
    }
    return 0;
}

int ft8_tx_cq(void)
{
    int ft4 = ft8_rx_ft4();             /* the page's mode */

    if (ft8_rx_mode() == FT8_M_JT65) {
        menu_ui_note("JT65: receive only (transmit not built)");
        return -1;
    }
    if (can_ask(ft4))
        return -1;
    lock();
    t.req = REQ_CQ;
    t.req_ft4 = ft4;
    unlock();
    return 0;
}

int ft8_tx_answer(const struct ft8_line *l)
{
    char call[FT8_CALL_MAX + 1];

    if (l->mode == FT8_M_JT65 || ft8_rx_mode() == FT8_M_JT65) {
        menu_ui_note("JT65: receive only (transmit not built)");
        return -1;
    }
    if (ft8_sender(l->text, call, sizeof call)) {
        menu_ui_note("FT8: no call to answer in that");
        return -1;
    }
    if ((l->mode == FT8_M_FT4) != !!ft8_rx_ft4()) {   /* heard in the other mode: its timing is not the page's */
        menu_ui_note(l->mode == FT8_M_FT4 ? "FT8: that line was heard in FT4" : "FT4: that line was heard in FT8");
        return -1;
    }
    if (can_ask(l->mode == FT8_M_FT4))
        return -1;
    lock();
    t.req_ft4 = l->mode == FT8_M_FT4;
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
}

int ft8_tx_locked(void)
{
    return gen_tx_locked(kind_of(ft8_rx_ft4()));     /* the page's mode */
}

int ft8_tx_mode(void)
{
    return t.ft4 ? FT8_M_FT4 : FT8_M_FT8;
}

int ft8_tx_offset(void)
{
    return t.offset_hz;
}

void ft8_tx_set_offset(int hz)
{
    t.offset_hz = hz < 300 ? 300 : hz > 2600 ? 2600 : hz;
}

int ft8_tx_on_air(void)
{
    return t.keyed;
}

/* the slot after now (or this one, if it is still early enough) with
 * @parity, as a number in the day */
static int32_t next_slot(unsigned parity)
{
    int32_t utc = ft8_rx_utc_ms(), ms = cycle_ms(t.ft4);
    int32_t n;

    if (utc < 0)
        return -1;
    n = utc / ms + (utc % ms > KEY_AT_MS - 100);
    if ((unsigned)(n & 1) != parity)
        n++;
    return n % cycles_a_day(t.ft4);
}

/* the sequencer's next message, for slot @n */
static void schedule(int32_t n)
{
    uint8_t buf[TEXT_N], sym[79];
    int len = sbx_ft8q_next_tx(buf, sizeof buf - 1);

    if (len > 0) {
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
        gen_tx_disarm(kind_of(t.ft4));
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

    t.ft4 = t.req_ft4;
    if (me(call, grid) || sbx_ft8q_init(call, grid)) {
        format(t.note, sizeof t.note, "bad call or grid: %s %s", call, grid);
        gen_tx_disarm(kind_of(t.ft4));
        return;
    }
    if (r == REQ_CQ) {
        int32_t utc = ft8_rx_utc_ms(), ms = cycle_ms(t.ft4);

        sbx_ft8q_call_cq();
        /* the next slot to come, whichever its turn */
        t.parity = (unsigned)(utc / ms + (utc % ms > KEY_AT_MS - 100)) & 1u;
        t.cq_left = CQ_TIMES;
    } else {
        sbx_ft8q_answer(t.req_call, t.req_snr);
        t.parity = ((unsigned)cycle_of(t.ft4, t.req_slot_s) & 1u) ^ 1u;  /* the other turn to theirs */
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
    return t.active && ((unsigned)cycle_of(t.ft4, slot_s) & 1u) == t.parity;
}

void ft8_tx_heard(const char *text, int snr_db)
{
    if (t.active && sbx_ft8q_hear(text, snr_db) == 1)
        tx_guard_auto_reply(t.ft4 ? TXG_SRC_FT4 : TXG_SRC_FT8);       /* they answered: the tries start again */
}

void ft8_tx_heard_done(uint32_t slot_s)
{
    int32_t n = (cycle_of(t.ft4, slot_s) + 1) % cycles_a_day(t.ft4);

    if (!t.active || (unsigned)(n & 1) != t.parity)
        return;
    if (sbx_ft8q_state() == 1 && --t.cq_left <= 0) {   /* CQ: nobody came */
        sbx_ft8q_abort();
        t.active = 0;
        gen_tx_disarm(kind_of(t.ft4));
        format(t.note, sizeof t.note, "CQ %d times, no answer", CQ_TIMES);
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
    gen_tx_disarm(kind_of(t.ft4));
    format(t.note, sizeof t.note, "%s", why);
}

void ft8_tx_poll(void)
{
    int32_t utc = ft8_rx_utc_ms(), cur, into, ms = cycle_ms(t.ft4);
    int why;

    if (t.keyed) {                      /* gen_tx lets go once the symbols are out (TX_MAX_S + 1 at most) */
        if (gen_tx_now() == mode_of(t.ft4))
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
    if (into < KEY_AT_MS)
        return;
    if (into > (t.ft4 ? FT4_KEY_LATE_MS : KEY_LATE_MS) || !gen_tx_armed(kind_of(t.ft4))) {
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
    why = gen_tx_start(mode_of(t.ft4), radio.hz, radio.mode);  /* asks with FT8's or FT4's limits (tx_guard.h) */
    if (why != TXG_OK) {
        char n[48];

        format(n, sizeof n, "transmit refused: %s", why == TXG_NO_MODE ? "USB only" : gen_tx_why_text(why));
        give_up(n);
        return;
    }
    t.keyed = 1;
    LOGI("TX %s %s at %d Hz, %ld ms into the slot", t.ft4 ? "FT4" : "FT8", t.sent, t.offset_hz, (long)into);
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
        int32_t s10 = t.slot * (cycle_ms(t.ft4) / 100);     /* tenths of a second into the day */

        if (t.ft4)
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
    } else if (argc) {
        return CMD_USAGE;
    }
    {
        char call[16], grid[8], st[64];

        me(call, grid);
        ft8_tx_status(st, sizeof st);
        say("FT8 TX %s; call %s, grid %s, offset %d Hz, power %d %%\n%s\n",
            ft8_tx_locked() ? "locked" : "UNLOCKED", call[0] ? call : "(none)", grid[0] ? grid : "(none)",
            t.offset_hz, radio_tx_power, st);
    }
    return CMD_OK;
}
