/* Locks the drivers ask for, under FreeRTOS. Without these (BOOT.BIN, one
 * task) the drivers' own weak versions do nothing. */
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"
#include "tx_leave.h"
#include "sublink.h"
#include "eeprom.h"

/* The sub-CPU link (sublink.c): a recursive mutex, made at its first use.
 * Before the scheduler runs there is one thread, and nothing to lock. */
static SemaphoreHandle_t sublink_mutex;

void sublink_lock(void)
{
    if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING)
        return;
    if (!sublink_mutex) {
        vTaskSuspendAll();              /* two tasks' first use at once: one makes it */
        if (!sublink_mutex)
            sublink_mutex = xSemaphoreCreateRecursiveMutex();
        xTaskResumeAll();
    }
    xSemaphoreTakeRecursive(sublink_mutex, portMAX_DELAY);
}

void sublink_unlock(void)
{
    if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING || !sublink_mutex)
        return;
    xSemaphoreGiveRecursive(sublink_mutex);
}

/* The settings EEPROM (eeprom.c): a mutex, made at its first use; reads
 * from several tasks (radio.c's calibration, the console's "eeprom",
 * eebackup.c) one after the other, never mixed on the pins. */
static SemaphoreHandle_t eeprom_mutex;

void eeprom_lock(void)
{
    if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING)
        return;
    if (!eeprom_mutex) {
        vTaskSuspendAll();
        if (!eeprom_mutex)
            eeprom_mutex = xSemaphoreCreateMutex();
        xTaskResumeAll();
    }
    xSemaphoreTake(eeprom_mutex, portMAX_DELAY);
}

void eeprom_unlock(void)
{
    if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING || !eeprom_mutex)
        return;
    xSemaphoreGive(eeprom_mutex);
}

/* The HamClock web page's station table and solar values (app/hc_feed.h):
 * a mutex, made at its first use; the GUI task adds stations, the remote
 * task reads solar files from the card, the Wi-Fi task writes the page's
 * JSON. 0 if it could not be made (the caller skips its turn). */
static SemaphoreHandle_t hc_mutex;

int hc_lock(void)
{
    if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING)
        return 1;
    if (!hc_mutex) {
        vTaskSuspendAll();
        if (!hc_mutex)
            hc_mutex = xSemaphoreCreateMutex();
        xTaskResumeAll();
    }
    if (!hc_mutex)
        return 0;
    xSemaphoreTake(hc_mutex, portMAX_DELAY);
    return 1;
}

void hc_unlock(void)
{
    if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING || !hc_mutex)
        return;
    xSemaphoreGive(hc_mutex);
}

/* drivers/tx_leave.c: the radio task's turn, to end a transmission. None
 * with interrupts off (rtos_recover: no task runs any more) */
int tx_leave_wait(void)
{
    uint32_t cpsr;

    __asm__ volatile("mrs %0, cpsr" : "=r"(cpsr));
    if (cpsr & 0x80 || xTaskGetSchedulerState() != taskSCHEDULER_RUNNING)
        return 0;
    vTaskDelay(1);
    return 1;
}
