/* JT9 transmit: see jt9_tx.h */
#include "jt9_tx.h"
#include "jt9_msg.h"
#include "kit_guard.h"
#include "kit_radio.h"
#include "lib.h"
#include "modes.h"
#include "ontime.h"
#include "settings.h"
#include "shackbox_jt65.h"
#include "shackbox_jt9.h"
#include "tx_guard.h"

#define MINUTE   60000
#define DAY_MIN  1440
#define M630_TOP 1000000u               /* below this is 630 m (and no other band of ours) */

/* The message: the gui task writes it before @ask says so; weak_task makes
 * it once (jt9_tx_check), kit_tx's task again once keyed */
static struct {
    uint8_t busy;                       /* armed, until it is over */
    volatile uint8_t on_air;            /* asked for, until gen_tx has let go */
    int8_t news;                        /* jt9_tx_ended's answer, once */
    volatile uint8_t bad;               /* kit_tx's task: the library refused it all the same */
    volatile uint8_t fits;              /* jt9_tx_check's answer about @checked */
    volatile uint32_t ask, checked;
    int16_t offset, why;
    int8_t parity, mode;
    int16_t last;                       /* the minute of the day the last one began in, -1 none */
    uint32_t hz;
    char text[JT9_TEXT];
} t = { .last = -1 };

/* ------------------------------------------ the tasks with the VFP */

void jt9_tx_check(void)
{
    uint8_t tones[SBX_JT9_SYMBOLS];
    char read[32];
    uint32_t ask = t.ask;
    int ok;

    if (ask == t.checked)
        return;
    __asm__ volatile("" ::: "memory");  /* the message as it was set before it was asked */
    /* read back as it is shown, or not sent: a report or a call JT9 has no
       place for would go out as something else */
    ok = sbx_jt65_check(t.text, read, sizeof read) >= 0 && !strcmp(read, t.text) &&
         sbx_jt9_encode(t.text, tones) == 0;
    t.fits = (uint8_t)ok;
    __asm__ volatile("" ::: "memory");
    t.checked = ask;
}

static void start(void)
{
    t.bad = sbx_jt9_tx_start(t.text, t.offset) != 0;
}

static int freq(int16_t mic, int16_t *out)
{
    int n = 0;

    (void)mic;
    if (!t.bad)
        n = sbx_jt9_tx_next(out, LINK_TX_PER);
    for (int k = n < 0 ? 0 : n; k < LINK_TX_PER; k++)
        out[k] = 0;                     /* the end: the carrier at the dial's offset 0 */
    return n == LINK_TX_PER;
}

static const struct gen_tx_mode jt9_mode = {
    .name    = "JT9",
    .kind    = GEN_TX_JT9,
    .src     = TXG_SRC_JT9,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << KIT_USB,
    .ask_s   = JT9_TX_ASK_S,
    .start   = start,
    .stop    = sbx_jt9_tx_abort,
    .freq    = freq,
};

/* --------------------------------------------------- the gui task */

/* UTC ms of the day, -1 none: the GPS's, else a fresh PC's (rtos/ontime.h) */
static int32_t utc_now(void)
{
    return ontime_day_ms();
}

static void end(int why, int whole)
{
    t.news = whole ? 1 : -1;
    t.busy = 0;
    t.on_air = 0;
    t.why = (int16_t)why;
    gen_tx_disarm(GEN_TX_JT9);          /* one press, one transmission */
}

int jt9_tx_send(const char *text, int offset_hz, int parity, uint32_t hz, int mode)
{
    struct settings s;
    size_t n = text ? strlen(text) : 0;
    int why;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    if (gen_tx_locked(GEN_TX_JT9))
        return TXG_LOCKED;
    if (t.busy)
        return GEN_TX_BUSY;
    if (mode != KIT_USB)
        return TXG_NO_MODE;
    if (hz < M630_TOP)
        return JT9_TX_NOT_630M;
    if (offset_hz < JT9_TX_LOW_HZ || offset_hz + JT9_TX_WIDTH_HZ > JT9_TX_HIGH_HZ)
        return JT9_TX_OFFSET;
    if (utc_now() < 0)
        return JT9_TX_NO_TIME;
    settings_get(&s);
    if (!s.ft8_call[0])
        return JT9_TX_NO_CALL;
    if (n == 0 || n >= sizeof t.text)
        return JT9_TX_BAD_TEXT;
    why = gen_tx_check(&jt9_mode, hz, mode);    /* the rest of the refusals before arming */
    if (why == TXG_OK)
        why = gen_tx_arm(GEN_TX_JT9);
    if (why != TXG_OK)
        return why;
    memcpy(t.text, text, n + 1);
    t.offset = (int16_t)offset_hz;
    t.parity = (int8_t)parity;
    t.hz = hz;
    t.mode = (int8_t)mode;
    t.bad = 0;
    t.news = 0;
    t.why = TXG_OK;
    __asm__ volatile("" ::: "memory");  /* all set before jt9_tx_check sees it */
    t.ask++;
    t.busy = 1;
    return TXG_OK;
}

/* over: how it went */
static void over(void)
{
    int r = gen_tx_result(), why = TXG_OK;

    if (r == GEN_TX_REFUSED)
        tx_guard_refusals(TXG_SRC_JT9, &why);   /* the radio's own word for it */
    else if (r != GEN_TX_DONE && !tx_guard_enabled())
        why = TXG_TX_OFF;
    end(t.bad ? JT9_TX_BAD_TEXT : why, r == GEN_TX_DONE && !t.bad);
}

/* when it is asked for, UTC ms of the day (past its end: tomorrow's): the
 * first minute from @utc of its parity, and none next to the last one sent
 * (TXG_SRC_JT9's gap: every other minute at most) */
static int32_t when(int32_t utc)
{
    int32_t m = utc / MINUTE;

    if (utc % MINUTE >= JT9_TX_KEY_AT_MS + JT9_TX_LATE_MS)
        m++;
    while ((t.parity >= 0 && (m & 1) != t.parity) || (t.last >= 0 && (m - t.last + DAY_MIN) % DAY_MIN < 2))
        m++;
    return m * MINUTE + JT9_TX_KEY_AT_MS;
}

void jt9_tx_poll(uint32_t hz, int mode)
{
    int32_t utc;
    int why;

    if (!t.busy)
        return;
    if (kit_guard_mic()) {              /* the PTT: the operator takes the radio back */
        end(JT9_TX_PTT, 0);
        return;
    }
    if (!gen_tx_armed(GEN_TX_JT9)) {    /* STOP, Transmit OFF, the lock */
        end(tx_guard_enabled() ? TXG_OK : TXG_TX_OFF, 0);
        return;
    }
    if (t.on_air) {
        if (gen_tx_now() != &jt9_mode)
            over();
        return;
    }
    if (!tx_guard_enabled()) {
        end(TXG_TX_OFF, 0);
        return;
    }
    if (hz != t.hz || mode != t.mode) {
        end(JT9_TX_MOVED, 0);
        return;
    }
    utc = utc_now();
    if (utc < 0) {
        end(JT9_TX_NO_TIME, 0);
        return;
    }
    if (t.checked != t.ask)
        return;                         /* not made yet: this minute goes by */
    if (!t.fits) {
        end(JT9_TX_BAD_TEXT, 0);        /* nothing asked, nothing keyed */
        return;
    }
    if (utc < when(utc))
        return;
    why = gen_tx_start(&jt9_mode, t.hz, t.mode);
    if (why != TXG_OK) {
        end(why, 0);
        return;
    }
    t.last = (int16_t)(utc / MINUTE);
    t.on_air = 1;
}

void jt9_tx_stop(void)
{
    if (t.busy)
        gen_tx_disarm(GEN_TX_JT9);      /* gen_tx lets go at its next poll; jt9_tx_poll ends the rest */
}

int jt9_tx_busy(void)
{
    return t.busy;
}

int jt9_tx_on_air(void)
{
    return t.on_air;
}

int jt9_tx_wait_s(void)
{
    int32_t utc = utc_now();

    if (!t.busy || t.on_air || utc < 0)
        return -1;
    return (int)((when(utc) - utc + 999) / 1000);
}

const char *jt9_tx_text(void)
{
    return t.text;
}

int jt9_tx_ended(int *why)
{
    int n = t.news;

    t.news = 0;
    *why = t.why;
    return n;
}

int jt9_tx_locked(void)
{
    return gen_tx_locked(GEN_TX_JT9);
}

const char *jt9_tx_why_text(int why)
{
    static const char *const own[JT9_TX_WHY_END - JT9_TX_BAD_TEXT] = {
        [JT9_TX_BAD_TEXT - JT9_TX_BAD_TEXT] = "JT9 cannot carry this text",
        [JT9_TX_OFFSET - JT9_TX_BAD_TEXT] = "the signal must be inside 1000..2700 Hz",
        [JT9_TX_NO_TIME - JT9_TX_BAD_TEXT] = "no UTC: needs the GPS, NTP or a PC's time",
        [JT9_TX_NO_CALL - JT9_TX_BAD_TEXT] = "set your call first (SET > My Station)",
        [JT9_TX_NOT_630M - JT9_TX_BAD_TEXT] = "not on 630 m: receive only there",
        [JT9_TX_MOVED - JT9_TX_BAD_TEXT] = "stopped: the dial or the mode changed",
        [JT9_TX_PTT - JT9_TX_BAD_TEXT] = "stopped by the PTT",
    };

    if (why == TXG_LOCKED)
        return "locked (bench check first): receive only";
    if (why == TXG_NO_MODE)
        return "USB only";
    if (why >= JT9_TX_BAD_TEXT && why < JT9_TX_WHY_END)
        return own[why - JT9_TX_BAD_TEXT];
    return gen_tx_why_text(why);
}
