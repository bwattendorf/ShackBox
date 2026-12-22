/* The host tests: what settings.c and the like take from FreeRTOS */
#ifndef FREERTOS_H
#define FREERTOS_H

#define taskENTER_CRITICAL()
#define taskEXIT_CRITICAL()

/* the scheduler's clock, 1 ms a tick: a test moves it on */
#include <stdint.h>
typedef uint32_t TickType_t;
extern TickType_t host_rtos_ticks;
#define xTaskGetTickCount() host_rtos_ticks
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#ifndef portTICK_PERIOD_MS
#define portTICK_PERIOD_MS 1
#endif

#endif
