/* The host tests' FreeRTOS queue, for a module with a task that waits on a
 * queue with a timeout (app/hotspot.c): include rtos.h first (the task
 * machinery and the heap), then this.
 *
 * A queue is a small ring in the counted heap. xQueueSend copies an item in
 * (0 if full). xQueueReceive copies one out; when the queue is empty it
 * behaves like vTaskDelay(timeout): it moves the clock on and yields to the
 * scheduler (so the test pumps the sockets and the other tasks between the
 * task's loop passes), then returns pdFALSE. So one host_tasks_run pass over
 * the task is one pass of its loop. */
#ifndef HOST_QUEUE_H
#define HOST_QUEUE_H

#include "rtos.h"

/* a byte copy of our own, so this header needs neither <string.h> (which
 * clashes with the test's -Dmemcpy=lib_memcpy) nor lib.h's order */
static inline void hq_copy(void *d, const void *s, unsigned n)
{
    unsigned char *p = d;
    const unsigned char *q = s;

    while (n--)
        *p++ = *q++;
}

typedef struct host_queue *QueueHandle_t;

struct host_queue {
    uint8_t *buf;
    unsigned item;      /* bytes an item */
    unsigned cap;       /* items */
    unsigned head, tail, count;
};

static inline QueueHandle_t xQueueCreate(UBaseType_t len, UBaseType_t item)
{
    struct host_queue *q = pvPortMalloc(sizeof *q);

    if (!q)
        return 0;
    q->buf = pvPortMalloc((size_t)len * item);
    if (!q->buf) {
        vPortFree(q);
        return 0;
    }
    q->item = (unsigned)item;
    q->cap = (unsigned)len;
    q->head = q->tail = q->count = 0;
    return q;
}

static inline void vQueueDelete(QueueHandle_t q)
{
    if (!q)
        return;
    vPortFree(q->buf);
    vPortFree(q);
}

static inline BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait)
{
    (void)wait;
    if (!q || q->count == q->cap)
        return pdFALSE;
    hq_copy(q->buf + (size_t)q->tail * q->item, item, q->item);
    q->tail = (q->tail + 1) % q->cap;
    q->count++;
    return pdTRUE;
}

static inline BaseType_t xQueueReceive(QueueHandle_t q, void *out, TickType_t wait)
{
    if (q && q->count) {
        hq_copy(out, q->buf + (size_t)q->head * q->item, q->item);
        q->head = (q->head + 1) % q->cap;
        q->count--;
        return pdTRUE;
    }
    /* empty: wait like vTaskDelay, then report nothing */
    host_rtos_ticks += wait;
    if (host_cur)
        swapcontext(&host_cur->ctx, &host_main);
    return pdFALSE;
}

#endif
