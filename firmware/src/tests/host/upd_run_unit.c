/* app/upd_run.c for tests/test_upd_run.c, a file of its own: its names are
 * update_cmd.c's too, which test_update.c includes. The release key and
 * number are the test's, FreeRTOS and the radio test_update.c's. */
#include <stdint.h>
#include <stdlib.h>
#include "host.h"
#define UPDATE_KEYS_H                   /* the test's key, not the built-in one */
#define UPD_NKEYS 1
#define UPD_INSTALLED_SEQ unit_seq
#define UPD_CHANNEL 1
#define UPD_MODEL "IC-705"
uint8_t *unit_keys;
uint32_t unit_seq;
#define upd_keys unit_keys
typedef void *TaskHandle_t;
#define HEAP_ROOM_H
#define HEAP_TASK(words) ((size_t)(words) * 4 + 512)
#define tskIDLE_PRIORITY 0
#define pdPASS 1
#define portTASK_USES_FLOATING_POINT()
#define WATCHDOG_H
int unit_heap_short;
static int heap_room(size_t n)
{
    return !unit_heap_short;
}
void vPortFree(void *p);
int xTaskCreate(void (*fn)(void *), const char *name, uint32_t words, void *arg, int prio, TaskHandle_t *t);
void vTaskDelete(void *t);
void vTaskDelay(uint32_t ticks);
void watchdog_feed(void);

#define StackType_t uint32_t
#define uxTaskGetStackHighWaterMark(t) 610u     /* words */
#include "../../app/upd_run.c"

struct gps_state gps;
int unit_tx_on, unit_restarts;
int unit_card_work, unit_worked, unit_keyed;      /* tx_guard_card_work: now; times said */

int timeset_ok(const struct gps_state *g, uint32_t now)
{
    return 0;
}

uint32_t track_unix(int y, int mo, int d, int h, int m, int s)
{
    return 0;
}

int tx_guard_enabled(void)
{
    return unit_tx_on;
}

void tx_guard_card_work(int on)
{
    unit_card_work = on != 0;
    unit_worked += on != 0;
}

int tx_guard_keyed_now(void)
{
    return unit_keyed;
}

void remote_task_restart(void)
{
    unit_restarts++;
}

/* the radio switched off: nothing of the run is left in RAM */
void unit_power_off(void);
void unit_power_off(void)
{
    upd_end();
    if (work)
        vPortFree(work);
    work = 0;
    memset(&st, 0, sizeof st);
    memset(&job, 0, sizeof job);
    asked_op = 0;
    trial_watch = 0;
    unit_restarts = unit_tx_on = unit_heap_short = unit_card_work = unit_worked = unit_keyed = 0;
    trial_counted = restarting = switching_off = 0;
    proof_at = 0;
}

int unit_holds_work(void);
int unit_holds_work(void)
{
    return work != 0;
}
