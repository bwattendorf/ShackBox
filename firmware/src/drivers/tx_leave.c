/* The transmitter off before the program ends: see tx_leave.h */
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "radio.h"
#include "tx_guard.h"
#include "tx_leave.h"

#ifdef __arm__
/* BOOT.BIN has restart.c too, and neither tasks nor a transmitter */
#pragma weak vTaskDelay
#pragma weak xTaskGetSchedulerState

static int tasks_run(void)
{
    uint32_t cpsr;

    __asm__ volatile("mrs %0, cpsr" : "=r"(cpsr));
    return !(cpsr & 0x80) && xTaskGetSchedulerState && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING;
}
#else
int tasks_run(void);                    /* tests/test_tx_leave.c */
#endif

void tx_leave(void)
{
    tx_guard_leave(1);                  /* before the look: a key-up either sees this or is seen here */
    if (tasks_run())
        for (uint32_t t = ticks(); tx_guard_keyed_now() && ticks() - t < TX_LEAVE_MS * TICKS_PER_MS;)
            vTaskDelay(1);
    radio_tx_force_off(0);
}

void tx_leave_over(void)
{
    tx_guard_leave(0);
}
