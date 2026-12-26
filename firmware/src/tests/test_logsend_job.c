/* LOG SEND's worker (apps/logsend/logsend_job.c) on a stack of its own that
 * is searched afterwards: nothing of what the work had on it is left when it
 * says that it is over, nor when it is ended by force in the middle; and the
 * card is asked by its own task only. */
#include <stdio.h>
#include <stdlib.h>
#include <ucontext.h>
#include "host.h"
#include "FreeRTOS.h"
#include "lib.h"

typedef void *TaskHandle_t;
typedef uint32_t StackType_t;
#define portTASK_USES_FLOATING_POINT()
#define portMAX_DELAY 0xffffffffu
#define pdTRUE 1

#define MORE 65536                      /* a PC's frames are bigger than the radio's */
static uint8_t *stack;
static size_t stack_size;
static ucontext_t here_, worker_;
static int in_worker, given, suspended, water_asked;
static void (*entry)(void *);

static void first(void) { entry(0); }
static int xTaskCreate(void (*fn)(void *), const char *name, uint32_t words, void *arg, int prio, TaskHandle_t *t)
{
    (void)name, (void)arg, (void)prio;
    stack_size = words * 4 + MORE;
    stack = calloc(1, stack_size);
    entry = fn;
    getcontext(&worker_);
    worker_.uc_stack.ss_sp = stack;
    worker_.uc_stack.ss_size = stack_size;
    worker_.uc_link = 0;
    makecontext(&worker_, first, 0);
    *t = &worker_;
    return 1;
}
static void run(void)                   /* the worker, until it waits */
{
    if (suspended)
        return;
    in_worker = 1;
    swapcontext(&here_, &worker_);
    in_worker = 0;
}
static void rest(void)
{
    if (in_worker)
        swapcontext(&worker_, &here_);
}
static uint32_t ulTaskNotifyTake(int clear, uint32_t t)
{
    (void)clear, (void)t;
    while (!given)
        rest();
    given = 0;
    return 1;
}
static void xTaskNotifyGive(TaskHandle_t t) { CHECK(t == &worker_); given = 1; }
static void vTaskDelay(TickType_t t) { host_rtos_ticks += t; rest(); }
static void vTaskSuspend(TaskHandle_t t) { CHECK(t == &worker_ && !in_worker); suspended = 1; }
static TaskHandle_t other = &here_;     /* which task asks, when it is not the worker */
static TaskHandle_t xTaskGetCurrentTaskHandle(void) { return in_worker ? (void *)&worker_ : other; }

int ls_job_busy(void);
static uint32_t uxTaskGetStackHighWaterMark(TaskHandle_t t)
{
    (void)t;
    water_asked++;
    CHECK(ls_job_busy());               /* the stack still has it all: not over yet */
    return 1000;
}
static int told;                        /* the watchdog, that this task waits */
void app_kit_waiting(void) { told++; }

/* at every word overwritten: not over yet, or remote_secret() is 0 too soon */
static uint32_t fills, too_soon;
static uint32_t fill(void)
{
    fills++;
    too_soon += !ls_job_busy();
    return 0xA5A5A5A5u;
}
#define FILL fill()
#include "../apps/logsend/logsend_job.c"

static const char secret[] = "the opened key, as it was on the stack";
static __attribute__((no_sanitize("address"))) int left(void)
{
    unsigned k = sizeof secret - 1;
    int n = 0;

    for (size_t i = 0; i + k <= stack_size; i++) {
        unsigned j = 0;

        while (j < k && stack[i + j] == (uint8_t)secret[j])
            j++;
        n += j == k;
    }
    return n;
}

static int asked, done_, scratch, killing;
int sbx_tq8_scratch_wipe(void)          /* the opened .p12's memory (crates/shackbox-ffi/tests/tq8_scratch.rs) */
{
    CHECK(suspended);                   /* the worker does not write to it any more */
    return scratch++ ? 0 : 25000;
}
static void on_card(void *arg)
{
    asked++;
    if (killing) {                      /* the card is at work for it: its stack is needed yet */
        uint32_t t0 = host_rtos_ticks;

        killing = 0;
        CHECK_EQ(ls_job_kill(), -1);
        CHECK(host_rtos_ticks - t0 >= 900 && host_rtos_ticks - t0 < 1500);
        CHECK_EQ(scratch, 1);
        CHECK(suspended && ls_job_dead());
        CHECK(left() > 100);
    }
    CHECK(*(int *)arg == 7);
}
static void __attribute__((noinline)) deep(int wait)
{
    volatile char b[LS_JOB_STACK * 4 - 4096];
    int arg = 7;

    for (size_t i = 0; i < sizeof b; i++)
        b[i] = secret[i % sizeof secret];
    if (wait)
        ls_on_card(on_card, &arg);
    done_ += b[100] == secret[100 % sizeof secret];
}
static void work_(void) { deep(0); }
static void work_and_wait(void) { deep(1); }

static void started(void)               /* the radio started anew */
{
    free(stack);
    memset(card, 0, sizeof card);
    job = 0;
    card_task = 0;
    over = dead = suspended = scratch = given = 0;
    ls_job_init();
    run();
}

int main(void)
{
    /* ended by force while the card is at work for it: -1, and nothing taken
     * from under the card's hands; once that is done, all of it */
    started();
    CHECK_EQ(ls_job_start(work_and_wait), 0);
    run();
    CHECK(left() > 100);
    killing = 1;
    ls_card_poll();
    CHECK(!killing);
    CHECK_EQ(asked, 1);
    CHECK_EQ(ls_job_kill(), 0);
    CHECK_EQ(left(), 0);
    CHECK(ls_job_busy() && ls_job_dead());
    asked = done_ = told = 0;

    started();
    CHECK(!ls_job_busy() && !ls_job_over());

    CHECK_EQ(ls_job_start(work_), 0);
    CHECK_EQ(ls_job_start(work_), -1);  /* one at a time */
    CHECK(ls_job_busy());
    run();
    CHECK_EQ(done_, 1);
    CHECK_EQ(water_asked, 1);
    CHECK(!ls_job_busy());
    CHECK_EQ(left(), 0);
    CHECK_EQ(ls_job_over(), 1);
    CHECK_EQ(ls_job_over(), 0);

    /* in the middle, waiting for the card: that is asked by its task alone */
    CHECK_EQ(ls_job_start(work_and_wait), 0);
    run();
    CHECK(left() > 100);
    CHECK_EQ(asked, 0);
    ls_card_turn();                     /* the power key's task: no card's */
    CHECK_EQ(asked, 0);
    CHECK_EQ(told, 0);
    ls_card_poll();
    CHECK_EQ(asked, 1);
    run();
    CHECK(!ls_job_busy() && ls_job_over());
    CHECK_EQ(left(), 0);

    CHECK_EQ(ls_job_start(work_and_wait), 0);
    run();
    ls_card_turn();                     /* the card's own task waits: it goes on serving */
    CHECK_EQ(told, 1);
    CHECK_EQ(asked, 2);
    run();
    CHECK(!ls_job_busy());

    /* ended by force there: nothing left, never asked again, busy for good */
    CHECK_EQ(ls_job_kill(), 0);         /* none at work: nothing */
    CHECK(!suspended && !ls_job_dead() && !scratch);
    CHECK_EQ(ls_job_start(work_and_wait), 0);
    run();
    CHECK(left() > 100);
    CHECK_EQ(ls_job_kill(), 0);
    CHECK(suspended && ls_job_dead());
    CHECK_EQ(scratch, 1);
    CHECK_EQ(left(), 0);
    ls_card_poll();
    CHECK_EQ(asked, 2);
    CHECK(ls_job_busy() && !ls_job_over());
    CHECK_EQ(ls_job_start(work_), -1);
    CHECK(fills > 3 * SCRUB);
    CHECK_EQ(too_soon, 0);
    return check_done("test_logsend_job");
}
