/* nwp.c's start (nwp_start): the module's init-complete waited for a
 * bounded time, with the host driver stood in for: a module that answers,
 * one that answers late, one that never does (the hang after a lockup),
 * the driver's own error */
#include "host.h"

/* FreeRTOS as nwp.c uses it, beyond the host's FreeRTOS.h: the tick
 * (host_rtos_ticks) moves on with each wait */
#include "FreeRTOS.h"
typedef void *TaskHandle_t;
typedef long BaseType_t;
#define pdFALSE 0
#define pdTRUE 1
#define portTICK_PERIOD_MS 1
#define rtos_ms host_rtos_ticks
static TaskHandle_t xTaskGetCurrentTaskHandle(void) { return (TaskHandle_t)1; }
static void vTaskDelay(uint32_t t) { rtos_ms += t; }
static uint32_t ulTaskNotifyTake(BaseType_t clear, uint32_t t) { rtos_ms += t; return 0; }
static void vTaskNotifyGiveFromISR(TaskHandle_t t, BaseType_t *w) {}
static void xTaskNotifyGive(TaskHandle_t t) {}
#define portYIELD_FROM_ISR(w) ((void)(w))

#include "../wifi/nwp.c"

/* the interrupts nwp.c touches */
void nwp_note_drop(void) {}
void irq_attach(unsigned id, void (*fn)(void), unsigned prio, enum irq_trigger trigger) {}
void irq_detach(unsigned id) {}
void irq_enable(unsigned id, int on) {}

/* the host driver: sl_Start with a callback returns at once; the
 * init-complete comes when the driver's work runs (from nwp_sync_wait),
 * after @answer_ms, or never (answer_ms < 0) */
static P_INIT_CALLBACK cb;
static int answer_ms, start_error, started_at;
static long role = 2;                   /* ROLE_STA */

/* without a callback the driver itself waits for the init-complete, for
 * ever (SL_DRV_SYNC_OBJ_WAIT_FOREVER: nwp_sync_wait(obj, 0xFFFFFFFF)) */
static volatile uint32_t sync_obj;
static int sync_waiting;

_i16 sl_Start(const void *pIfHdl, _i8 *pDevName, const P_INIT_CALLBACK pInitCallBack)
{
    if (start_error)
        return start_error;
    started_at = rtos_ms;
    if (!pInitCallBack) {
        sync_waiting = 1;
        nwp_sync_wait(&sync_obj, 0xFFFFFFFFu);
        sync_waiting = 0;
        return (_i16)role;
    }
    cb = pInitCallBack;
    return 0;
}

void tiDriverSpawnCallback(void)
{
    if (answer_ms < 0 || rtos_ms - started_at < (uint32_t)answer_ms)
        return;
    if (cb) {
        P_INIT_CALLBACK f = cb;

        cb = 0;
        f((_u32)role, 0);
    } else if (sync_waiting) {
        sync_obj++;
    }
}
_SlNonOsRetVal_t _SlNonOsHandleSpawnTask(void) { return 0; }

/* the module's true random numbers: 4 bytes an asking, and what can go
 * wrong at the @rnd_bad'th */
static int rnd_asked, rnd_bad, rnd_error, rnd_short;

_i16 sl_NetUtilGet(const _u16 option, const _u32 id, _u8 *values, _u16 *len)
{
    CHECK_EQ(option, SL_NETUTIL_TRUE_RANDOM);
    CHECK_EQ(*len, 4);
    rnd_asked++;
    for (int i = 0; i < 4; i++)
        values[i] = (_u8)(rnd_asked * 16 + i);
    if (rnd_asked == rnd_bad) {
        if (rnd_short)
            *len = 2;
        return (_i16)rnd_error;
    }
    return 0;
}

static void random_bytes(void)
{
    uint8_t b[12];

    rnd_asked = 0;
    memset(b, 0xEE, sizeof b);
    CHECK_EQ(nwp_random(b, 8), 0);
    CHECK_EQ(rnd_asked, 2);
    CHECK_EQ(b[0], 0x10);
    CHECK_EQ(b[7], 0x23);
    CHECK_EQ(b[8], 0xEE);                       /* no byte past @n */
    rnd_asked = 0;
    CHECK_EQ(nwp_random(b, 6), 0);              /* not a multiple of 4 */
    CHECK_EQ(b[5], 0x21);
    CHECK_EQ(b[8], 0xEE);

    rnd_asked = 0;                              /* an error, and a short answer: none at all */
    rnd_bad = 2;
    rnd_error = -100;
    CHECK_EQ(nwp_random(b, 8), -1);
    rnd_asked = 0;
    rnd_error = 0;
    rnd_short = 1;
    CHECK_EQ(nwp_random(b, 8), -1);
}

/* the line: a rise is a message, a line still high after one is not */
static int told;
static void heard(void *v) { (void)v; told++; }

static void line(int high)
{
    if (high)
        PPR(2) |= IRQ;
    else
        PPR(2) &= (uint16_t)~IRQ;
}

static void irq_line(void)
{
    powered = 1;
    nwp_irq_register(heard, 0);
    nwp_irq_unmask();
    line(0);
    irq_poll();
    CHECK_EQ(told, 0);
    line(1);
    tint_isr();                                 /* the first message */
    irq_poll();
    CHECK_EQ(told, 1);
    read_at = ticks();                          /* read; the line lags: #135 */
    for (int i = 0; i < 5; i++)
        irq_poll();
    CHECK_EQ(told, 1);
    tint_isr();                                 /* down and up between two looks: the next one */
    irq_poll();
    CHECK_EQ(told, 2);
    line(0);
    irq_poll();
    line(1);                                    /* a rise the interrupt missed */
    irq_poll();
    CHECK_EQ(told, 3);
    irq_poll();
    CHECK_EQ(told, 3);
    read_at = ticks() - (STALE_MS + 1) * TICKS_PER_MS;  /* high for long: something is there after all */
    irq_poll();
    CHECK_EQ(told, 4);
    nwp_irq_mask();                             /* the driver reading: nothing */
    tint_isr();
    irq_poll();
    CHECK_EQ(told, 4);
    nwp_irq_unmask();
    irq_poll();
    CHECK_EQ(told, 5);
    line(0);
    irq_poll();
    tint_isr();                                 /* counted, but low again: nothing to read */
    irq_poll();
    CHECK_EQ(told, 5);
    nwp_irq_mask();
    irq_handler = 0;
    powered = 0;
}

int main(void)
{
    irq_line();
    /* answers at once and late (but in time): the role */
    answer_ms = 0;
    rtos_ms = 0;
    CHECK(cb == 0);
    CHECK_EQ(nwp_start(NWP_START_MS), 2);
    CHECK(rtos_ms >= NWP_SETTLE_MS && rtos_ms < NWP_SETTLE_MS + 10);    /* left alone before the first command (#135) */
    CHECK(NWP_SETTLE_MS >= 300);
    answer_ms = NWP_START_MS - 100;
    rtos_ms = 0;
    CHECK_EQ(nwp_start(NWP_START_MS), 2);

    /* never answers (left stuck by the program before): the time-out,
     * not a wait for ever, and an E line */
    answer_ms = -1;
    rtos_ms = 0;
    host_text_clear();
    CHECK_EQ(nwp_start(NWP_START_MS), NWP_START_TIMEOUT);
    CHECK(rtos_ms >= NWP_START_MS && rtos_ms < NWP_START_MS + 10);
    CHECK(host_text_has("no init-complete"));

    /* answers with an error status: passed on */
    answer_ms = 0;
    role = -4110;
    CHECK_EQ(nwp_start(NWP_START_MS), -4110);
    role = 2;

    /* the driver refuses the start: passed on, no wait */
    start_error = -2018;
    rtos_ms = 0;
    CHECK_EQ(nwp_start(NWP_START_MS), -2018);
    CHECK_EQ(rtos_ms, 0);
    random_bytes();
    return check_done("test_nwp");
}
