/* CW keying: see cw_key.h */
#include "lib.h"
#include "cw_key.h"
#include "radio.h"
#include "shackbox_cw.h"
#include "tx_guard.h"

#if CW_KEY_HANG_MS <= CW_KEY_LEAD_MS + CW_KEY_RAMP_MS
#error "the hang time must outlast the lead, or the last element is cut"
#endif

/* 1 from cw_key_send() until the radio task starts or drops it: while
 * it is, or the keyer runs, nobody else touches the keyer */
static volatile uint8_t ready;
static volatile uint8_t ready_src;      /* whose request the text came with */

/* the radio task's */
static struct {
    uint8_t active;
    uint8_t down;                       /* the run's key */
    uint16_t run;                       /* ms of the run not sent yet */
    uint16_t held;                      /* ms the key has been down without a break */
    uint32_t t0;                        /* ms, the start */
    uint32_t gen;                       /* ms of the key line made so far */
    uint32_t last_down;                 /* gen at the end of the last key-down */
} k;

int cw_key_send(const char *t, int wpm, int mode)
{
    int n;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    if (mode != RADIO_CW && mode != RADIO_CWR)
        return TXG_NO_MODE;
    n = t ? (int)strlen(t) : 0;
    if (n == 0 || n >= CW_KEY_TEXT || wpm < CW_KEY_WPM_MIN || wpm > CW_KEY_WPM_MAX || ready || k.active)
        return TXG_LOCKED;
    sbx_cw_abort();                     /* the keyer is idle: ours to load */
    sbx_cw_set_speed(wpm, wpm, 50);    /* the hang time the library's, CW_KEY_HANG_MS */
    if (sbx_cw_send(t) != n) {          /* never half a message: the queue took it all, or nothing goes */
        sbx_cw_abort();
        return TXG_LOCKED;
    }
    ready_src = TXG_SRC_CW;
    __asm__ volatile("" ::: "memory"); /* the keyer loaded before the flag */
    ready = 1;
    radio_tx_ask(CW_KEY_ASK_S, TXG_SRC_CW);
    return TXG_OK;
}

int cw_key_send_id(const char *t, int wpm, int mode)
{
    int n;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    if (mode != RADIO_CW && mode != RADIO_CWR)
        return TXG_NO_MODE;
    n = t ? (int)strlen(t) : 0;
    if (n == 0 || n >= CW_KEY_TEXT || wpm < CW_KEY_WPM_MIN || wpm > CW_KEY_WPM_MAX || ready || k.active)
        return TXG_LOCKED;
    sbx_cw_abort();                     /* the keyer is idle: ours to load */
    sbx_cw_set_speed(wpm, wpm, 50);
    if (sbx_cw_send(t) != n) {          /* never half a message */
        sbx_cw_abort();
        return TXG_LOCKED;
    }
    ready_src = TXG_SRC_SWEEP_ID;
    __asm__ volatile("" ::: "memory"); /* the keyer loaded before the flag */
    ready = 1;
    radio_tx_ask(CW_KEY_ASK_S, TXG_SRC_SWEEP_ID);
    return TXG_OK;
}

int cw_key_busy(void)
{
    return ready || k.active;
}

int cw_key_take(int src)
{
    if (!ready)
        return 0;
    __asm__ volatile("" ::: "memory");
    if (src != ready_src) {             /* not the request its text came with */
        cw_key_stop();
        return 0;
    }
    if (src == TXG_SRC_SWEEP_ID)
        return 1;                       /* the antenna sweep's ID */
    if (src == TXG_SRC_CW)
        return 1;                       /* ready stays 1 until cw_key_start or cw_key_stop */
    cw_key_stop();
    return 0;
}

void cw_key_start(uint32_t now_ms)
{
    memset(&k, 0, sizeof k);
    k.active = 1;
    k.t0 = now_ms;
    __asm__ volatile("" ::: "memory"); /* active before ready goes */
    ready = 0;
}

int cw_key_poll(uint32_t now_ms, uint32_t *w, int *n)
{
    uint32_t to = now_ms - k.t0 + CW_KEY_LEAD_MS;

    *n = 0;
    if (!k.active)
        return CW_KEY_END;
    /* one word kept free for the last run's */
    while ((int32_t)(to - k.gen) > 0 && *n < CW_KEY_WORDS - 1 && k.run < 0xFFFF) {
        int d = sbx_cw_tick() != 0;

        k.gen++;
        if (!d) {
            k.held = 0;
        } else if (++k.held > CW_KEY_MAX_DOWN_MS) {
            cw_key_stop();              /* stuck: no more key-down from here */
            return CW_KEY_STUCK;
        } else {
            k.last_down = k.gen;
        }
        if (d != k.down && k.run) {
            w[(*n)++] = CW_KEY_WORD(k.down, k.run);
            k.run = 0;
        }
        k.down = (uint8_t)d;
        k.run++;
    }
    if (k.run) {                        /* the run so far: the SHARC has it in time */
        w[(*n)++] = CW_KEY_WORD(k.down, k.run);
        k.run = 0;
    }
    /* on while the keyer's T/R line is, and until the last element has
       played and ramped down (the SHARC plays the runs as they come) */
    return sbx_cw_ptt() || (int32_t)(k.last_down + CW_KEY_RAMP_MS + CW_KEY_SLACK_MS - (now_ms - k.t0)) > 0
           ? CW_KEY_HOLD : CW_KEY_END;
}

void cw_key_stop(void)
{
    sbx_cw_abort();
    k.active = 0;
    ready = 0;
}
