/* LOG SEND's worker task and its way to the card: see logsend_job.h */
#define LOG_TAG "logsend"
#include "FreeRTOS.h"
#include "task.h"
#include "logsend_job.h"

#if SIM
static int over;

void ls_job_init(void) { }
int ls_job_busy(void) { return 0; }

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

#else
static void (*volatile job)(void);
static volatile int over;
static TaskHandle_t task;

/* what the sums left on the stack (the opened key was on it) overwritten:
 * a frame as deep as the stack check lets the deepest call go. It is
 * written word by word through a volatile pointer: not left out. */
#define SCRUB (LS_JOB_STACK - 640)
static void __attribute__((noinline)) scrub(void)
{
    uint32_t b[SCRUB];
    volatile uint32_t *p = b;

    for (int i = 0; i < SCRUB; i++)
        p[i] = 0;
}

static void ls_task(void *arg)
{
    (void)arg;
    /* crates/tq8 is built hard-float: without this its VFP registers are
       not saved on a switch (tools/test_task_fp.py) */
    portTASK_USES_FLOATING_POINT();
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (!job)
            continue;
        job();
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

/* the card: one asked at a time, by the gui task */
enum { IDLE, ASKED, AT_WORK, DONE };
static volatile int card;
static void (*card_fn)(void *arg);
static void *card_arg;

int ls_on_card(void (*fn)(void *arg), void *arg)
{
    TickType_t t0 = xTaskGetTickCount();
    int r = 0;

    card_fn = fn;
    card_arg = arg;
    card = ASKED;
    while (card != DONE) {
        taskENTER_CRITICAL();
        if (card == ASKED && xTaskGetTickCount() - t0 > pdMS_TO_TICKS(LS_CARD_MS)) {
            card = IDLE;                /* taken back: not begun */
            r = -1;
        }
        taskEXIT_CRITICAL();
        if (r)
            return r;
        vTaskDelay(pdMS_TO_TICKS(2));   /* once begun it is waited for: @arg is the caller's */
    }
    card = IDLE;
    return 0;
}

void ls_card_poll(void)
{
    int go;

    taskENTER_CRITICAL();
    if ((go = card == ASKED) != 0)
        card = AT_WORK;
    taskEXIT_CRITICAL();
    if (!go)
        return;
    card_fn(card_arg);
    card = DONE;
}
#endif

int ls_job_over(void)
{
    int r = over && !ls_job_busy();

    if (r)
        over = 0;
    return r;
}
