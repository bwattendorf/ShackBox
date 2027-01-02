/* The PC's time (ontime.h) from one program to the next: ShackBox to a card
 * app and back (#278), as wifi/nwp_note.c does for the Wi-Fi module. Each
 * program starts its own tick from 0, so what goes along is the time, how
 * old it was, and the reading of a clock that runs on between them: the
 * log's (log_clock: the CPU's cycle counter, the tick's own crystal; BOOT.BIN
 * goes on with it). Its start is another after every power-on, so a note
 * from before one is not taken, whatever the RAM still holds.
 *
 * Never a guess: a note that is not whole, not for this program, or was more
 * than ONTIME_PASS_MS on its way (the next program is there in seconds;
 * longer is a stop in BOOT.BIN's remote mode, or an app too old to know of
 * it) is dropped, and the radio is without a PC's time as before. */
#define LOG_TAG "clock"
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "lib.h"
#include "log.h"
#include "ontime.h"

#define ONTIME_PASS_MS 60000u

struct ontime_note {
    uint32_t magic;
    uint8_t size, to;                   /* sizeof; ONTIME_TO_* */
    uint16_t err_ms;
    uint32_t run;                       /* log_clock's power-on ... */
    uint32_t age_ms;                    /* ... the time's age when it read @at */
    uint64_t at;
    int64_t unix_ms;                    /* as the PC gave it */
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

void ontime_pass_on(int to)
{
    struct ontime_note n = { 0 };
    struct ontime_pc p;

    NOTE->magic = 0;
    if (!ontime_pc_peek(&p))
        return;
    n.age_ms = now_ms() - p.at_ms;
    n.at = log_clock(&n.run);
    if (n.age_ms >= ONTIME_KEEP_MS)
        return;
    n.magic = NOTE_MAGIC;
    n.size = sizeof n;
    n.to = (uint8_t)to;
    n.err_ms = p.err_ms;
    n.unix_ms = p.unix_ms;
    n.crc = NOTE_CRC(&n);
    *NOTE = n;
}

int ontime_arrive(int to)
{
    struct ontime_note n = *NOTE;
    struct ontime_pc p = { 0 };
    uint32_t run, now;
    uint64_t gone;

    NOTE->magic = 0;                    /* good once, whatever comes of it */
    if (n.magic != NOTE_MAGIC || n.size != sizeof n || n.crc != NOTE_CRC(&n) || n.to != to)
        return 0;
    taskENTER_CRITICAL();               /* the two clocks read together */
    gone = log_clock(&run) - n.at;
    now = now_ms();
    taskEXIT_CRITICAL();
    if (run != n.run || gone > (uint64_t)ONTIME_PASS_MS * TICKS_PER_MS) {
        LOGW("the PC's time did not come along: the radio was off or held up");
        return 0;
    }
    n.age_ms += (uint32_t)gone / TICKS_PER_MS;
    p.err_ms = (uint16_t)(n.err_ms + ONTIME_STEP_MS);   /* the two ticks' ms */
    if (n.age_ms >= ONTIME_KEEP_MS || p.err_ms + ONTIME_DRIFT_MS(ONTIME_PC_MS) > ONTIME_WORST_MS)
        return 0;                       /* forgotten; or passed on so often that it is no longer right to a slot */
    p.have = 1;
    p.unix_ms = n.unix_ms;
    p.at_ms = now - n.age_ms;           /* before this program's tick began: the difference counts */
    if (!ontime_pc_put(&p))
        return 0;
    LOGI("the PC's time came along, %u min old", (unsigned)(n.age_ms / 60000));
    return 1;
}
