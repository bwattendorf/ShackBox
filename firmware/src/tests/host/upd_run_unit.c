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
/* the update's task and the remote task by turns, for real: a context of
 * its own, changed at every vTaskDelay, so the card's lending is run as on
 * the radio and a wait that nobody ends never ends here either */
#include <ucontext.h>
static ucontext_t co_main, co_task;
static char co_stack[4 << 20];
static void (*co_fn)(void *);
static int co_alive, co_in;
extern uint32_t host_rtos_ticks;
uint32_t unit_lent_turns;               /* turns of the remote task with the card lent to it */
static void co_run(void)
{
    co_fn(0);
    co_alive = co_in = 0;
    swapcontext(&co_task, &co_main);
}
static void co_to_task(void)
{
    co_in = 1;
    swapcontext(&co_main, &co_task);
}
static int unit_task_create(void (*fn)(void *), const char *name, uint32_t words, void *arg, int prio, TaskHandle_t *t)
{
    getcontext(&co_task);
    co_task.uc_stack.ss_sp = co_stack;
    co_task.uc_stack.ss_size = sizeof co_stack;
    co_task.uc_link = 0;
    co_fn = fn;
    co_alive = 1;
    makecontext(&co_task, co_run, 0);
    return pdPASS;
}
void unit_delay(uint32_t ticks);
void unit_delay(uint32_t ticks)
{
    host_rtos_ticks += ticks;
    if (co_in) {
        co_in = 0;
        swapcontext(&co_task, &co_main);
    } else if (co_alive) {
        co_to_task();
    }
}
#define xTaskCreate unit_task_create
#define vTaskDelete(t) ((void)0)
#define vTaskDelay unit_delay
void watchdog_feed(void);

#define StackType_t uint32_t
#define uxTaskGetStackHighWaterMark(t) 610u     /* words */
#define REMOTE_H
volatile uint32_t card_opens;
#include "../../app/upd_run.c"

/* SET > Online Update's BETA BUILDS, and the folder CHECK and DOWNLOAD read */
uint8_t unit_beta;
void settings_read(size_t off, void *dst, size_t n)
{
    *(uint8_t *)dst = off == offsetof(struct settings, upd_beta) && n == 1 ? unit_beta : 0xEE;
}

int unit_folder(void);
int unit_folder(void)
{
    return net.channel;
}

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
    co_alive = co_in = in_back = 0;
    card_turn = CARD_OURS;
    upd_set_working(0);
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

/* the remote task until nothing is under way; @between each turn that has
 * the card lent to it (another job of the card's) */
void unit_run_all(void (*between)(void));
void unit_run_all(void (*between)(void))
{
    struct upd_run_status s;

    for (long i = 0; i < 50000000; i++) {
        upd_run_poll();
        upd_run_status(&s);
        if (!s.busy)
            return;
        CHECK(!co_in);
        CHECK(card_turn != CARD_OURS);  /* back here: never with the update at the card */
        unit_lent_turns++;
        if (between)
            between();
        unit_delay(1);
    }
    CHECK(!"the update never ended");
}
