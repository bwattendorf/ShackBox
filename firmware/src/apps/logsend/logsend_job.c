/* LOG SEND's worker task and its way to the card: see logsend_job.h */
#define LOG_TAG "logsend"
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "log.h"
#include "logsend_job.h"
#include "shackbox_tq8.h"

#if SIM
static int over;

void ls_job_init(void) { }
int ls_job_busy(void) { return 0; }
int ls_job_kill(void) { return 0; }
int ls_job_dead(void) { return 0; }

int ls_job_start(void (*work)(void))
{
    work();
    over = 1;
    return 0;
}

int ls_on_card(void (*fn)(void *arg), void *arg)
{
    fn(arg);
    return 0;
}

void ls_card_poll(void) { }
void ls_card_turn(void) { }

#else
static void (*volatile job)(void);
static volatile int over, dead;
static TaskHandle_t task, card_task;
static uint8_t *stack_top;              /* the worker's: from its first frame down */

/* what the sums left on the stack (the opened key was on it) overwritten:
 * a frame as deep as the stack check lets the deepest call go. It is
 * written word by word through a volatile pointer: not left out. FreeRTOS's
 * own fill: so the high-water mark before it is this work's. */
#ifndef FILL                            /* (test_logsend_job looks on) */
#define FILL 0xA5A5A5A5u
#endif
#define SCRUB (LS_JOB_STACK - 640)
static void __attribute__((noinline)) scrub(void)
{
    uint32_t b[SCRUB];
    volatile uint32_t *p = b;

    for (int i = 0; i < SCRUB; i++)
        p[i] = FILL;
}

static void ls_task(void *arg)
{
    TickType_t t0;
    uint32_t here;

    stack_top = (uint8_t *)&here;

    (void)arg;
    /* crates/tq8 is built hard-float: without this its VFP registers are
       not saved on a switch (tools/test_task_fp.py) */
    portTASK_USES_FLOATING_POINT();
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (!job)
            continue;
        t0 = xTaskGetTickCount();
        job();
        LOGI("worked %lu ms, %lu bytes of the stack left",
             (unsigned long)((xTaskGetTickCount() - t0) * portTICK_PERIOD_MS),
             (unsigned long)(uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t)));
        scrub();
        over = 1;
        job = 0;
    }
}

void ls_job_init(void)
{
    xTaskCreate(ls_task, "logsend", LS_JOB_STACK, 0, 1, &task);
}

int ls_job_busy(void)
{
    return job != 0;
}

int ls_job_start(void (*work)(void))
{
    if (job || !task)
        return -1;
    over = 0;
    job = work;
    xTaskNotifyGive(task);
    return 0;
}

/* the card: one asked at a time by the gui task and one by the worker */
enum { IDLE, ASKED, AT_WORK, DONE };
static struct {
    volatile int st;
    void (*fn)(void *arg);
    void *arg;
} card[2];

int ls_job_kill(void)
{
    if (!job || !stack_top)
        return 0;
    vTaskSuspend(task);
    dead = 1;
    sbx_tq8_scratch_wipe();
    taskENTER_CRITICAL();
    if (card[1].st == ASKED)
        card[1].st = IDLE;              /* not begun: it will not be */
    taskEXIT_CRITICAL();
    for (int i = 0; i < 200 && card[1].st == AT_WORK; i++) {
        ls_card_turn();
        vTaskDelay(pdMS_TO_TICKS(5));   /* its argument is on that stack */
    }
    if (card[1].st == AT_WORK)
        return -1;
    /* the lowest 512 bytes are inside the margin the stack check keeps */
    for (volatile uint8_t *p = stack_top - (LS_JOB_STACK * 4 - 512); p < stack_top; p++)
        *p = (uint8_t)FILL;
    return 0;
}

int ls_job_dead(void)
{
    return dead;
}

int ls_on_card(void (*fn)(void *arg), void *arg)
{
    int i = xTaskGetCurrentTaskHandle() == task;
    TickType_t t0 = xTaskGetTickCount();
    int r = 0;

    card[i].fn = fn;
    card[i].arg = arg;
    card[i].st = ASKED;
    while (card[i].st != DONE) {
        taskENTER_CRITICAL();
        if (card[i].st == ASKED && xTaskGetTickCount() - t0 > pdMS_TO_TICKS(LS_CARD_MS)) {
            card[i].st = IDLE;          /* taken back: not begun */
            r = -1;
        }
        taskEXIT_CRITICAL();
        if (r)
            return r;
        vTaskDelay(pdMS_TO_TICKS(2));   /* once begun it is waited for: @arg is the caller's */
    }
    card[i].st = IDLE;
    return 0;
}

void ls_card_turn(void)
{
    if (xTaskGetCurrentTaskHandle() != card_task)
        return;
    app_kit_waiting();
    ls_card_poll();
}

void ls_card_poll(void)
{
    card_task = xTaskGetCurrentTaskHandle();
    for (int i = 0; i < 2; i++) {
        int go;

        taskENTER_CRITICAL();
        if ((go = card[i].st == ASKED) != 0)
            card[i].st = AT_WORK;
        taskEXIT_CRITICAL();
        if (!go)
            continue;
        card[i].fn(card[i].arg);
        card[i].st = DONE;
    }
}
#endif

int ls_job_over(void)
{
    int r = over && !ls_job_busy();

    if (r)
        over = 0;
    return r;
}
