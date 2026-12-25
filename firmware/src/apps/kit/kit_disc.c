/* The discriminator to a receive-only app: see kit_disc.h */
#include "FreeRTOS.h"
#include "task.h"
#include "kit_disc.h"
#include "modes.h"
#include "scope_rx.h"
#include "tx_guard.h"
#include "voc_cmd.h"

#define RING    8192u                   /* samples: 341 ms at LINK_RATE; a power of 2 */
#define BATCH   256
#define POLL_MS 5

static int16_t ring[RING];
static volatile uint32_t wr, rd;
static volatile uint32_t lost;
static const struct dv_listen *volatile want;   /* asked for; 0 none */
static const struct dv_listen *on;              /* started by the task */
static TaskHandle_t task;

/* scope_rx.c's hook (the radio's task): the discriminator only */
static void take(int tag, int16_t s)
{
    if (tag != SCOPE_TAG_RX)
        return;
    if (wr - rd >= RING) {
        lost++;
        return;
    }
    ring[wr & (RING - 1)] = s;
    __asm__ volatile("" ::: "memory");  /* the sample before the index */
    wr++;
}

void voc_link_listen(const struct dv_listen *l)
{
    if (l)
        tx_guard_set_rx_page(1);        /* every keying refused first, then the listener */
    want = l;
    if (!l)
        tx_guard_set_rx_page(0);        /* the listener gone first, then allowed */
}

const struct dv_listen *voc_link_listener(void)
{
    return want;
}

static void turn(void)
{
    const struct dv_listen *l = want;
    int16_t x[BATCH];
    int n;

    if (l != on) {                      /* its receiver from the start, nothing heard before */
        on = l;
        rd = wr;
        if (l)
            l->rx_start();
    }
    if (!l) {
        rd = wr;
        return;
    }
    while ((n = (int)(wr - rd)) > 0) {
        if (n > BATCH)
            n = BATCH;
        for (int i = 0; i < n; i++)
            x[i] = ring[(rd + (uint32_t)i) & (RING - 1)];
        __asm__ volatile("" ::: "memory");
        rd += (uint32_t)n;
        l->rx_samples(x, n);
    }
}

static void kit_disc_task(void *arg)
{
    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* a decoder may run here: the library is hard-float */
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        turn();
    }
}

int kit_disc_start(void)
{
    if (task)
        return 0;
    if (xTaskCreate(kit_disc_task, "disc", KIT_DISC_STACK, 0, 1, &task) != pdPASS) {
        task = 0;
        return -1;
    }
    scope_rx_sample = take;
    return 0;
}

uint32_t kit_disc_lost(void)
{
    return lost;
}

uint32_t kit_disc_stack_free(void)
{
    return task ? (uint32_t)uxTaskGetStackHighWaterMark(task) * sizeof(StackType_t) : 0;
}
