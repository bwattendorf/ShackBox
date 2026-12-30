/* A card app's own task: see kit_task.h */
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "kit_task.h"
#include "log.h"

#undef LOG_TAG
#define LOG_TAG "own"

static struct {
    void (*run)(void);
    volatile int state;
    volatile uint32_t spare;
} k;

static void __attribute__((noreturn)) end(int state)
{
    k.state = state;
    for (;;)
        vTaskDelete(0);                 /* the idle task gives its memory back */
}

static void own_task(void *arg)
{
    (void)arg;
    portTASK_USES_FLOATING_POINT();
    k.run();
    end(KIT_TASK_DONE);
}

int kit_task(void (*run)(void), int kb)
{
    uint32_t words = (uint32_t)kb * 1024 / sizeof(StackType_t);

    if (!run || kb < KIT_TASK_KB_MIN || kb > KIT_TASK_KB_MAX || k.state == KIT_TASK_RUNS || !heap_room(HEAP_TASK(words)))
        return -1;
    k.run = run;
    k.spare = (uint32_t)kb * 1024;
    k.state = KIT_TASK_RUNS;
    if (xTaskCreate(own_task, "own", words, 0, tskIDLE_PRIORITY + 1, 0) != pdPASS) {
        k.state = KIT_TASK_OFF;
        return -1;
    }
    return 0;
}

int kit_task_state(void)
{
    return k.state;
}

uint32_t kit_task_spare(void)
{
    return k.spare;
}

void kit_task_sleep(uint32_t ms)
{
    uint32_t left = uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);

    k.spare = left;
    if (left < KIT_TASK_SPARE) {
        LOGE("stopped: %u bytes of its stack left", (unsigned)left);
        end(KIT_TASK_NO_STACK);
    }
    vTaskDelay(ms ? pdMS_TO_TICKS(ms) : 1);
}

void kit_task_end(void)
{
    end(KIT_TASK_DONE);
}

uint32_t kit_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}
