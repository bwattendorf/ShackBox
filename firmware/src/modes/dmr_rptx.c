/* One over of DMR through a repeater: dmr_rptx.h */
#include "dmr_rptx.h"
#include "dmr_rpt.h"

/* one step for both tasks */
#ifdef __arm__
static uint32_t irq_off(void)
{
    uint32_t c;

    __asm__ volatile("mrs %0, cpsr" : "=r"(c));
    __asm__ volatile("cpsid i" ::: "memory");
    return c;
}

static void irq_back(uint32_t c)
{
    if (!(c & 0x80))
        __asm__ volatile("cpsie i" ::: "memory");
}
#else
static uint32_t irq_off(void) { return 0; }
static void irq_back(uint32_t c) { (void)c; }
#endif

static struct {
    struct dmr_rpt r;
    int active, kind;
    int sent;                   /* the mode has begun to send in this key-up (its hold was seen) */
    int asked;                  /* KEY was answered: the transmitter is to come on */
    int ending;                 /* UNKEY was answered */
    uint32_t go, epoch;
    const char *why;
} x = { .r = { .rx_cc = -1, .at = -1 } };
static int unlocked, delay_n = DMR_RPTX_DELAY;

int dmr_rptx_locked(void)
{
    return !DMR_RPT_TX_BENCHED && !unlocked;
}

int dmr_rptx_unlock(int on, int allowed)
{
    if (on && !allowed)
        return -1;
    unlocked = on != 0;
    return 0;
}

int dmr_rptx_delay(void)
{
    return delay_n;
}

int dmr_rptx_set_delay(int samples)
{
    if (samples < 0 || samples > DMR_RPTX_DELAY_MAX)
        return -1;
    delay_n = samples;
    return 0;
}

static void over(const char *why)
{
    x.active = 0;
    x.kind = DMR_RPTX_DIRECT;
    x.why = why;
    dmr_rpt_end(&x.r);
}

void dmr_rptx_press(uint8_t cc, uint8_t ts, uint32_t now)
{
    uint32_t irq = irq_off();

    dmr_rpt_begin(&x.r, cc, ts, now);
    x.active = 1;
    x.kind = DMR_RPTX_DIRECT;
    x.sent = x.asked = x.ending = 0;
    x.why = 0;
    irq_back(irq);
}

void dmr_rptx_release(void)
{
    uint32_t irq = irq_off();

    if (x.active && x.kind == DMR_RPTX_VOICE && x.asked) {
        x.ending = 1;           /* the slots go on to the terminator; the radio task unkeys */
    } else {
        over(0);
    }
    irq_back(irq);
}

int dmr_rptx_active(void)
{
    return x.active;
}

int dmr_rptx_kind(void)
{
    return x.active ? x.kind : DMR_RPTX_DIRECT;
}

const char *dmr_rptx_why(void)
{
    return x.why;
}

const char *dmr_rptx_state(void)
{
    static const char *const names[] = {
        [DMR_RPT_OFF] = "off", [DMR_RPT_LISTEN] = "listening", [DMR_RPT_WAKE] = "waking it", [DMR_RPT_WAIT] = "waiting for it",
        [DMR_RPT_QUALIFY] = "reading its slots", [DMR_RPT_GO] = "sending", [DMR_RPT_NO_ANSWER] = "no answer",
        [DMR_RPT_OTHER_CC] = "another color code", [DMR_RPT_BUSY] = "slot in use", [DMR_RPT_NOT_DMR] = "not DMR",
        [DMR_RPT_UNCLEAR] = "not clear",
    };

    return names[x.r.state];
}

static const char *refusal(int state)
{
    switch (state) {
    case DMR_RPT_NO_ANSWER: return "DMR repeater: no answer";
    case DMR_RPT_OTHER_CC: return "DMR repeater: another color code";
    case DMR_RPT_BUSY: return "DMR repeater: timeslot in use";
    case DMR_RPT_NOT_DMR: return "DMR repeater: channel in use, not DMR";
    default: return "DMR repeater: its signal is not clear";
    }
}

static int poll(uint32_t now, uint32_t epoch, int carrier, int keyed, int hold)
{
    if (epoch != x.epoch) {             /* the clock began again: nothing heard before counts */
        int was = x.active;

        x.epoch = epoch;
        dmr_rpt_forget(&x.r);
        if (was) {
            over("DMR repeater: timing lost, press again");
            return keyed ? DMR_RPTX_UNKEY : DMR_RPTX_NOTHING;
        }
    }
    if (!x.active)
        return DMR_RPTX_NOTHING;
    if (x.asked) {
        if (!keyed) {
            /* not keyed after all, or the key-up is over */
            if (x.kind == DMR_RPTX_WAKE && x.sent) {
                x.asked = x.sent = x.ending = 0;
                x.kind = DMR_RPTX_DIRECT;
                dmr_rpt_wake_sent(&x.r, now);
            } else {
                over(x.why);
            }
            return DMR_RPTX_NOTHING;
        }
        if (hold)
            x.sent = 1;
        if (x.sent && !hold) {          /* all is sent (or it could not be) */
            if (x.kind == DMR_RPTX_VOICE && !x.ending)
                x.why = "DMR repeater: timing lost, press again";
            x.ending = 1;
            return DMR_RPTX_UNKEY;
        }
        if (x.kind == DMR_RPTX_VOICE && !x.ending && now - x.go >= DMR_RPTX_OVER) {
            x.why = "DMR repeater: 3 minutes, press again";
            x.ending = 1;
            return DMR_RPTX_UNKEY;
        }
        return DMR_RPTX_NOTHING;
    }
    switch (dmr_rpt_step(&x.r, now, carrier)) {
    case DMR_RPT_WAKE:
        x.kind = DMR_RPTX_WAKE;
        break;
    case DMR_RPT_GO:
        x.kind = DMR_RPTX_VOICE;
        x.go = now;
        break;
    case DMR_RPT_LISTEN:
    case DMR_RPT_WAIT:
    case DMR_RPT_QUALIFY:
        return DMR_RPTX_NOTHING;
    default:
        over(refusal(x.r.state));
        return DMR_RPTX_NOTHING;
    }
    x.asked = 1;
    x.sent = x.ending = 0;
    return DMR_RPTX_KEY;
}

int dmr_rptx_poll(uint32_t now, uint32_t epoch, int carrier, int keyed, int hold)
{
    uint32_t irq = irq_off();
    int a = poll(now, epoch, carrier, keyed, hold);

    irq_back(irq);
    return a;
}

void dmr_rptx_burst(uint32_t t, int tact, uint8_t at, uint8_t tc, int cc)
{
    uint32_t irq = irq_off();

    dmr_rpt_burst(&x.r, t, tact, at, tc, cc);
    irq_back(irq);
}

int dmr_rptx_slot(uint32_t from, uint32_t *t)
{
    uint32_t irq = irq_off(), at = 0;
    int ok = x.active && x.kind == DMR_RPTX_VOICE && dmr_rpt_slot(&x.r, from + (uint32_t)delay_n, &at);

    irq_back(irq);
    *t = at - (uint32_t)delay_n;        /* so much earlier into the words */
    return ok;
}
