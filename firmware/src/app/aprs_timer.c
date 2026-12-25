/* The timed APRS beacon's clock: see aprs_timer.h */
#include "aprs_timer.h"
#include "lib.h"

int aprs_timer_minutes(int min)
{
    return min < APRS_TIMER_MIN_MIN ? APRS_TIMER_MIN_MIN : min > APRS_TIMER_MAX_MIN ? APRS_TIMER_MAX_MIN : min;
}

void aprs_timer_start(struct aprs_timer *t, uint32_t now_s, int min, uint32_t hz, int mode)
{
    memset(t, 0, sizeof *t);
    t->state = APRS_TIMER_WAIT;
    t->every_s = (uint16_t)(aprs_timer_minutes(min) * 60);
    t->next_s = now_s;                  /* the first at once */
    t->hz = hz;
    t->mode = mode;
}

void aprs_timer_start_smart(struct aprs_timer *t, uint32_t now_s, uint32_t hz, int mode)
{
    memset(t, 0, sizeof *t);
    t->state = APRS_TIMER_WAIT;
    t->smart = 1;
    t->every_s = 0;                     /* no fixed interval: the caller's due decides */
    t->next_s = now_s;
    t->hz = hz;
    t->mode = mode;
}

void aprs_timer_stop(struct aprs_timer *t, int why)
{
    if (t->state == APRS_TIMER_WAIT || t->state == APRS_TIMER_SEND) {
        t->state = APRS_TIMER_STOPPED;
        t->why = (uint8_t)why;
    }
}

int aprs_timer_running(const struct aprs_timer *t)
{
    return t->state == APRS_TIMER_WAIT || t->state == APRS_TIMER_SEND;
}

/* the stop conditions shared by the timed and the smart poll (in the same
 * order): 1 if it just stopped, 0 to carry on */
static int stop_check(struct aprs_timer *t, uint32_t hz, int mode, int tx_on, int armed)
{
    if (!tx_on)
        aprs_timer_stop(t, APRS_STOP_TX_OFF);
    else if (hz != t->hz || mode != t->mode)
        aprs_timer_stop(t, APRS_STOP_MOVED);
    else if (!armed)
        aprs_timer_stop(t, APRS_STOP_DISARMED);
    else
        return 0;
    return 1;
}

int aprs_timer_poll(struct aprs_timer *t, uint32_t now_s, uint32_t hz, int mode, int tx_on, int armed)
{
    if (!aprs_timer_running(t))
        return t->state;
    if (stop_check(t, hz, mode, tx_on, armed))
        return t->state;
    if (t->sending)
        return APRS_TIMER_WAIT;         /* the last one still going */
    if ((int32_t)(now_s - t->next_s) >= APRS_TIMER_LATE_S)
        aprs_timer_stop(t, APRS_STOP_LATE);
    else
        t->state = (int32_t)(now_s - t->next_s) >= 0 ? APRS_TIMER_SEND : APRS_TIMER_WAIT;
    return t->state;
}

int aprs_timer_poll_smart(struct aprs_timer *t, uint32_t now_s, uint32_t hz, int mode, int tx_on,
                          int armed, int due)
{
    (void)now_s;                        /* smart has no schedule: @due decides */
    if (!aprs_timer_running(t))
        return t->state;
    if (stop_check(t, hz, mode, tx_on, armed))
        return t->state;
    if (t->sending)
        return APRS_TIMER_WAIT;         /* the last one still going */
    t->state = due ? APRS_TIMER_SEND : APRS_TIMER_WAIT;
    return t->state;
}

void aprs_timer_asked(struct aprs_timer *t, uint32_t now_s, int started)
{
    if (!aprs_timer_running(t))
        return;
    if (started > 0) {
        t->sending = 1;
        t->state = APRS_TIMER_WAIT;
        if (t->every_s) {               /* timed: from when it was due, no drift (smart has no schedule) */
            t->next_s += t->every_s;
            while ((int32_t)(now_s - t->next_s) >= 0)
                t->next_s += t->every_s;
        }
    } else if (started < 0) {
        aprs_timer_stop(t, APRS_STOP_LIMIT);
    }
}

void aprs_timer_done(struct aprs_timer *t, uint32_t now_s, int ok)
{
    (void)now_s;
    t->sending = 0;
    if (ok)
        t->sent++;
    else
        aprs_timer_stop(t, APRS_STOP_LIMIT);
}

static const char *const stop_text[APRS_STOP_N] = {
    [APRS_STOP_NONE] = "",
    [APRS_STOP_OPERATOR] = "stopped",
    [APRS_STOP_TX_OFF] = "stopped: Transmit OFF",
    [APRS_STOP_MOVED] = "stopped: frequency or mode changed",
    [APRS_STOP_LIMIT] = "stopped: a transmit limit (the log says which)",
    [APRS_STOP_LATE] = "stopped: not sent in time (radio busy, no fix)",
    [APRS_STOP_DISARMED] = "stopped: another mode or the lock",
};

const char *aprs_timer_why_text(int why)
{
    return why >= 0 && why < APRS_STOP_N && stop_text[why] ? stop_text[why] : "?";
}
