/* The PC's time and the network's (ontime.h) from one program to the next:
 * ShackBox to a card app and back (#278), as wifi/nwp_note.c does for the Wi-Fi
 * module. Each program starts its own tick from 0, so what goes along is each
 * time, how old it was, and the reading of a clock that runs on between them: the
 * log's (log_clock: the CPU's cycle counter, the tick's own crystal; BOOT.BIN
 * goes on with it). Its start is another after every power-on, so a note
 * from before one is not taken, whatever the RAM still holds.
 *
 * Never a guess: a note that is not whole, not for this program, or was more
 * than ONTIME_PASS_MS on its way (the next program is there in seconds;
 * longer is a stop in BOOT.BIN's remote mode, or an app too old to know of
 * it) is dropped, and the radio is without them as before. */
#define LOG_TAG "clock"
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "lib.h"
#include "log.h"
#include "ontime.h"

#define ONTIME_PASS_MS 60000u

struct ontime_one {
    int64_t unix_ms;                    /* as it was given */
    uint32_t age_ms;                    /* its age when log_clock read the note's @at */
    uint16_t err_ms;
    uint16_t have;
};

struct ontime_note {
    uint32_t magic;
    uint8_t size, to;                   /* sizeof; ONTIME_TO_* */
    uint16_t pad16;
    uint32_t run;                       /* log_clock's power-on ... */
    uint32_t pad32;
    uint64_t at;
    struct ontime_one pc, net;
    uint32_t crc;                       /* CRC-32 of everything before it */
    uint32_t pad;
};
#define NOTE_MAGIC 0x454D4954u          /* "TIME" */
#define NOTE_CRC(n) crc32((n), (uint32_t)((const uint8_t *)&(n)->crc - (const uint8_t *)(n)))
#ifdef ONTIME_NOTE_TEST
static struct ontime_note note_test;    /* tests/test_ontime_pass.c */
#define NOTE (&note_test)
#else
#define NOTE ((struct ontime_note *)RAM_TIME_NOTE)
_Static_assert(RAM_TIME_NOTE + sizeof(struct ontime_note) <= 0x209C0400UL, "before APP.BIN's .midbss");
#endif

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static void put_one(struct ontime_one *o, int have, const struct ontime_pc *p, uint32_t now)
{
    uint32_t age = now - p->at_ms;

    if (!have || age >= ONTIME_KEEP_MS)
        return;
    o->have = 1;
    o->unix_ms = p->unix_ms;
    o->age_ms = age;
    o->err_ms = p->err_ms;
}

void ontime_pass_on(int to)
{
    struct ontime_note n = { 0 };
    struct ontime_pc p, net;
    int have, have_net;
    uint32_t now;

    NOTE->magic = 0;
    have = ontime_pc_peek(&p);
    have_net = ontime_net_peek(&net);
    now = now_ms();
    n.at = log_clock(&n.run);
    put_one(&n.pc, have, &p, now);
    put_one(&n.net, have_net, &net, now);
    if (!n.pc.have && !n.net.have)
        return;
    n.magic = NOTE_MAGIC;
    n.size = sizeof n;
    n.to = (uint8_t)to;
    n.crc = NOTE_CRC(&n);
    *NOTE = n;
}

/* @o, @gone_ms on its way, as this program keeps it at its tick @now: 1 */
static int take_one(const struct ontime_one *o, uint32_t gone_ms, uint32_t now, struct ontime_pc *p)
{
    uint32_t age = o->age_ms + gone_ms;

    memset(p, 0, sizeof *p);
    if (!o->have || age >= ONTIME_KEEP_MS)
        return 0;
    p->have = 1;
    p->err_ms = (uint16_t)(o->err_ms + ONTIME_STEP_MS); /* the two ticks' ms */
    p->unix_ms = o->unix_ms;
    p->at_ms = now - age;               /* before this program's tick began: the difference counts */
    return 1;
}

int ontime_arrive(int to)
{
    struct ontime_note n = *NOTE;
    struct ontime_pc p;
    uint32_t run, now, ms;
    uint64_t gone;
    int came = 0;

    NOTE->magic = 0;                    /* good once, whatever comes of it */
    if (n.magic != NOTE_MAGIC || n.size != sizeof n || n.crc != NOTE_CRC(&n) || n.to != to)
        return 0;
    taskENTER_CRITICAL();               /* the two clocks read together */
    gone = log_clock(&run) - n.at;
    now = now_ms();
    taskEXIT_CRITICAL();
    if (run != n.run || gone > (uint64_t)ONTIME_PASS_MS * TICKS_PER_MS) {
        LOGW("the time given did not come along: the radio was off or held up");
        return 0;
    }
    ms = (uint32_t)gone / TICKS_PER_MS;
    /* the PC's: forgotten when it was passed on so often that it is no longer
     * right to a slot; the network's then is the clocks' (ontime_net_good) */
    if (take_one(&n.pc, ms, now, &p) && p.err_ms + ONTIME_DRIFT_MS(ONTIME_PC_MS) <= ONTIME_WORST_MS &&
        ontime_pc_put(&p)) {
        came = 1;
        LOGI("the PC's time came along, %u min old", (unsigned)((n.pc.age_ms + ms) / 60000));
    }
    if (take_one(&n.net, ms, now, &p) && ontime_net_arrived(&p)) {
        came = 1;
        LOGI("the network's time came along, %u min old", (unsigned)((n.net.age_ms + ms) / 60000));
    }
    return came;
}
