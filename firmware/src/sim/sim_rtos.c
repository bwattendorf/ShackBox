/* The screen simulator's FreeRTOS (include/FreeRTOS.h): one thread, the
 * tasks as coroutines (ucontext), as the host tests have them
 * (tests/host/rtos.h), with a clock of their own.
 *
 * The main loop (sim_main.c) is the gui task. sim_tasks_run() runs each
 * task whose time has come up to its next wait: vTaskDelay, a notify, a
 * queue or a mutex it cannot have yet. Nothing preempts: a task that never
 * waits would stop the simulator, as it would starve the radio's lower
 * priorities. The heap is counted (HEAP_BYTES, as heap_4 on the radio), so
 * the pages' heap_room() answers as they would. */
#include <stdio.h>
#include <stdlib.h>
#include <ucontext.h>
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "queue.h"
#include "heap_size.h"
#include "sim.h"

uint32_t sim_ms;

/* ------------------------------------------------------------ the heap */

struct block {
    size_t n;
    long long align;
};

static size_t heap_used;

void *pvPortMalloc(size_t n)
{
    struct block *b;

    if (n > HEAP_BYTES - heap_used || !(b = malloc(sizeof *b + n)))
        return 0;
    b->n = n;
    heap_used += n;
    return b + 1;
}

void vPortFree(void *p)
{
    struct block *b;

    if (!p)                             /* (before the arithmetic: a null minus one is undefined) */
        return;
    b = (struct block *)p - 1;
    heap_used -= b->n;
    free(b);
}

size_t xPortGetFreeHeapSize(void)
{
    return HEAP_BYTES - heap_used;
}

void vPortGetHeapStats(HeapStats_t *s)
{
    s->xAvailableHeapSpaceInBytes = xPortGetFreeHeapSize();
    s->xSizeOfLargestFreeBlockInBytes = s->xAvailableHeapSpaceInBytes;
}

void vAssertCalled(const char *file, int line)
{
    fprintf(stderr, "sim: FreeRTOS assert at %s:%d\n", file, line);
    exit(3);
}

/* ------------------------------------------------- tasks, queues, mutexes */

enum { H_TASK, H_MUTEX, H_QUEUE };

struct sim_handle {
    int kind;
    /* a task */
    ucontext_t ctx;
    TaskFunction_t fn;
    void *arg, *stack, *host_stack;
    uint32_t words;
    const char *name;
    uint32_t wake;                      /* sim_ms it may run again */
    uint32_t notify;
    int dead;
    /* a mutex */
    int taken;
    /* a queue */
    uint8_t *items;
    UBaseType_t n, size, head, count;
};

#define SIM_TASKS  32
#define HOST_STACK (1024 * 1024)

static struct sim_handle *tasks[SIM_TASKS];
static struct sim_handle *cur;          /* the task running; 0: the main loop */
static ucontext_t main_ctx;

static void task_start(void)
{
    cur->fn(cur->arg);
    fprintf(stderr, "sim: task %s returned\n", cur->name);
    cur->dead = 1;                      /* as vTaskDelete(0) */
    swapcontext(&cur->ctx, &main_ctx);
}

static void task_free(struct sim_handle *t)
{
    for (int i = 0; i < SIM_TASKS; i++)
        if (tasks[i] == t)
            tasks[i] = 0;
    free(t->host_stack);
    vPortFree(t->stack);
    vPortFree(t);
}

BaseType_t xTaskCreate(TaskFunction_t fn, const char *name, uint32_t words, void *arg,
                       UBaseType_t prio, TaskHandle_t *out)
{
    struct sim_handle *t;
    void *stack;
    int i;

    (void)prio;
    for (i = 0; i < SIM_TASKS && tasks[i]; i++)
        ;
    if (i == SIM_TASKS)
        return -1;
    if (!(stack = pvPortMalloc(words * sizeof(StackType_t))))
        return -1;                      /* errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY */
    if (!(t = pvPortMalloc(sizeof *t))) {
        vPortFree(stack);
        return -1;
    }
    *t = (struct sim_handle){ .kind = H_TASK, .fn = fn, .arg = arg, .stack = stack, .words = words, .name = name,
                              .wake = sim_ms };
    if (!(t->host_stack = malloc(HOST_STACK))) {
        vPortFree(stack);
        vPortFree(t);
        return -1;
    }
    memset(t->host_stack, 0xA5, HOST_STACK);
    /* the slot taken before getcontext, which returns twice: nothing
     * local is used after it (-Wclobbered with SAN=1); the task runs
     * only from sim_tasks_run, so the order is the same to it */
    tasks[i] = t;
    if (out)
        *out = t;
    getcontext(&t->ctx);
    t->ctx.uc_stack.ss_sp = t->host_stack;
    t->ctx.uc_stack.ss_size = HOST_STACK;
    t->ctx.uc_link = 0;
    makecontext(&t->ctx, task_start, 0);
    return pdPASS;
}

/* the task running gives way until sim_ms reaches @wake */
static void yield(uint32_t wake)
{
    cur->wake = wake;
    swapcontext(&cur->ctx, &main_ctx);
}

void sim_tasks_run(void)
{
    for (int i = 0; i < SIM_TASKS; i++) {
        struct sim_handle *t = tasks[i];

        if (!t || t->dead || (int32_t)(sim_ms - t->wake) < 0)
            continue;
        cur = t;
        swapcontext(&main_ctx, &t->ctx);
        cur = 0;
        if (t->dead)
            task_free(t);
    }
}

void vTaskDelete(TaskHandle_t h)
{
    struct sim_handle *t = h ? h : cur;

    if (!t)
        return;
    if (t != cur) {
        task_free(t);
        return;
    }
    t->dead = 1;
    swapcontext(&t->ctx, &main_ctx);    /* never back */
}

void vTaskDelay(TickType_t ticks)
{
    if (cur) {
        yield(sim_ms + ticks);
        return;
    }
    /* the main loop (the gui task) waiting: the others run meanwhile */
    for (uint32_t until = sim_ms + ticks; (int32_t)(sim_ms - until) < 0; ) {
        sim_ms++;
        sim_tasks_run();
    }
}

/* until @ready(@h), at most @wait ms: 1 if it came. A task gives way
 * meanwhile; the main loop runs the tasks itself (never for ever) */
static int wait_for(int (*ready)(struct sim_handle *), struct sim_handle *h, TickType_t wait)
{
    uint32_t start = sim_ms;

    while (!ready(h)) {
        if (wait == 0 || (wait != portMAX_DELAY && sim_ms - start >= wait))
            return 0;
        if (cur) {
            yield(sim_ms + 1);
        } else {
            if (sim_ms - start >= 10000)
                return 0;
            sim_ms++;
            sim_tasks_run();
        }
    }
    return 1;
}

void vTaskSuspendAll(void)
{
}

BaseType_t xTaskResumeAll(void)
{
    return 0;
}

void vTaskStartScheduler(void)
{
}

TaskHandle_t xTaskGetCurrentTaskHandle(void)
{
    return cur;
}

UBaseType_t uxTaskGetNumberOfTasks(void)
{
    UBaseType_t n = 4;                  /* gui, power, remote, idle, as on the radio */

    for (int i = 0; i < SIM_TASKS; i++)
        n += tasks[i] != 0;
    return n;
}

UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t t)
{
    /* the task running asks for its own: what the PC's stack never had
     * written, had it been as small as the radio's (the PC takes more) */
    if (!t && cur) {
        const uint64_t *p = cur->host_stack, bytes = cur->words * (uint64_t)sizeof(StackType_t);
        uint32_t n = 0;

        if (bytes < HOST_STACK)
            p += (HOST_STACK - bytes) / sizeof *p;
        while (n < bytes / sizeof *p && p[n] == 0xA5A5A5A5A5A5A5A5u)
            n++;
        return n * 2;
    }
    return 100;
}

BaseType_t xTaskNotifyGive(TaskHandle_t t)
{
    if (t)
        t->notify++;
    return pdPASS;
}

static int notified(struct sim_handle *t)
{
    return t->notify != 0;
}

uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t wait)
{
    uint32_t n;

    if (!cur || !wait_for(notified, cur, wait))
        return 0;
    n = cur->notify;
    cur->notify = clear ? 0 : n - 1;
    return n;
}

SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    struct sim_handle *s = pvPortMalloc(sizeof *s);

    if (s)
        *s = (struct sim_handle){ .kind = H_MUTEX };
    return s;
}

void vSemaphoreDelete(SemaphoreHandle_t s)
{
    vPortFree(s);
}

static int mutex_free(struct sim_handle *s)
{
    return !s->taken;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t wait)
{
    if (!wait_for(mutex_free, s, wait))
        return pdFALSE;
    s->taken = 1;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t s)
{
    s->taken = 0;
    return pdTRUE;
}

QueueHandle_t xQueueCreate(UBaseType_t n, UBaseType_t size)
{
    struct sim_handle *q = pvPortMalloc(sizeof *q);

    if (!q)
        return 0;
    *q = (struct sim_handle){ .kind = H_QUEUE, .n = n, .size = size };
    if (!(q->items = pvPortMalloc(n * size))) {
        vPortFree(q);
        return 0;
    }
    return q;
}

static int has_room(struct sim_handle *q)
{
    return q->count < q->n;
}

static int has_item(struct sim_handle *q)
{
    return q->count > 0;
}

BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait)
{
    if (!wait_for(has_room, q, wait))
        return pdFALSE;
    memcpy(q->items + (q->head + q->count) % q->n * q->size, item, q->size);
    q->count++;
    return pdTRUE;
}

BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait)
{
    if (!wait_for(has_item, q, wait))
        return pdFALSE;
    memcpy(item, q->items + q->head * q->size, q->size);
    q->head = (q->head + 1) % q->n;
    q->count--;
    return pdTRUE;
}
