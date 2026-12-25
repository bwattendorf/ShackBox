/* Olivia's receiver task: see olivia_run.h */
#include "FreeRTOS.h"
#include "task.h"
#include "kit_radio.h"
#include "log.h"
#include "olivia_run.h"
#include "olivia_rx.h"
#include "shackbox_audio.h"

#undef LOG_TAG
#define LOG_TAG "olivia"

#define RATE    16000                   /* the receive audio's */
#define RING_N  32768u                  /* 2 s of it */
#define STACK   16384                   /* words, from the app's heap */
#define POLL_MS 20

static int16_t ring[RING_N];
static volatile uint32_t ring_w;        /* samples written */
static TaskHandle_t task;

/* the radio's task: a sample of the receive audio */
static void sample(int16_t s)
{
    ring[ring_w % RING_N] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    ring_w++;
}

/* the receiver, while the page asks (olivia_rx.h), as ShackBox's ft8 task ran it */
static void olivia_task(void *arg)
{
    uint32_t r = 0;
    int on = 0;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the receiver is built hard-float */
    sbx_audio_set_rate(RATE);           /* before sbx_audio_add */
    if (sbx_audio_add(12000, olivia_rx_push) < 0)
        LOGE("no 16 to 12 kHz conversion");
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (olivia_rx_wanted()) {
            if (!on) {
                on = 1;
                r = ring_w;             /* from now: nothing heard before */
                kit_rx_audio(KIT_RX_MAIN, sample);
            }
            olivia_rx_step(ring, RING_N, ring_w, &r);
        } else if (on) {
            on = 0;
            kit_rx_audio(KIT_RX_MAIN, 0);
            olivia_rx_let_go();
        }
    }
}

int olivia_run_start(void)
{
    if (!task && xTaskCreate(olivia_task, "olivia", STACK, 0, tskIDLE_PRIORITY + 1, &task) != pdPASS) {
        task = 0;
        return -1;
    }
    return 0;
}

uint32_t olivia_run_stack_free(void)
{
    return task ? (uint32_t)uxTaskGetStackHighWaterMark(task) * sizeof(StackType_t) : 0;
}
