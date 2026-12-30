/* A card app's own task (apps/kit/kit_task.c): started, given its turns,
 * done, started again; a second one, a bad size and too little memory
 * refused; ended from deep inside; stopped before its stack is full; its
 * memory given back each time. */
#include "rtos.h"
static uint32_t left_words = 100000;
#undef uxTaskGetStackHighWaterMark
#define uxTaskGetStackHighWaterMark(t) (left_words)
#include "../apps/kit/kit_task.c"

static int turns, after, most;

static void counts(void)
{
    for (turns = 0; turns < most; turns++)
        kit_task_sleep(turns & 1 ? 5 : 0);
}

static void deep(int n)
{
    if (n)
        deep(n - 1);
    else if (!after)
        kit_task_end();
    after++;                            /* never */
}

static void ends(void)
{
    kit_task_sleep(1);
    deep(20);
    after++;
}

int main(void)
{
    CHECK_EQ(kit_task_state(), KIT_TASK_OFF);
    CHECK_EQ(kit_task(0, 16), -1);
    CHECK_EQ(kit_task(counts, KIT_TASK_KB_MIN - 1), -1);
    CHECK_EQ(kit_task(counts, KIT_TASK_KB_MAX + 1), -1);
    CHECK_EQ(kit_task_state(), KIT_TASK_OFF);
    CHECK_EQ(host_heap_blocks, 0);

    most = 5;
    CHECK_EQ(kit_task(counts, 48), 0);
    CHECK_EQ(kit_task_state(), KIT_TASK_RUNS);
    CHECK_EQ(kit_task_spare(), 48 * 1024);
    CHECK_EQ(kit_task(ends, 48), -1);           /* one at a time */
    CHECK(host_heap_used >= 48 * 1024);
    CHECK_EQ(host_tasks_run(3), 1);
    CHECK_EQ(turns, 2);
    CHECK_EQ(kit_task_state(), KIT_TASK_RUNS);
    CHECK_EQ(host_tasks_run(3), 0);
    CHECK_EQ(turns, 5);
    CHECK_EQ(kit_task_state(), KIT_TASK_DONE);
    CHECK_EQ(host_heap_blocks, 0);

    CHECK_EQ(kit_task(ends, 16), 0);            /* again; ended from inside */
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK_EQ(kit_task_state(), KIT_TASK_DONE);
    CHECK_EQ(after, 0);
    CHECK_EQ(host_heap_blocks, 0);

    most = 1000;                                /* its stack fills */
    CHECK_EQ(kit_task(counts, 16), 0);
    left_words = KIT_TASK_SPARE / 4;
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK_EQ(kit_task_spare(), KIT_TASK_SPARE);
    left_words--;
    CHECK_EQ(host_tasks_run(1), 0);
    CHECK_EQ(kit_task_state(), KIT_TASK_NO_STACK);
    CHECK_EQ(kit_task_spare(), KIT_TASK_SPARE - 4);
    CHECK_EQ(turns, 2);
    CHECK_EQ(host_heap_blocks, 0);
    left_words = 100000;

    host_heap_largest = 16 * 1024;              /* no room: said, and nothing taken */
    CHECK_EQ(kit_task(counts, 16), -1);
    CHECK_EQ(host_heap_full, 0);
    CHECK_EQ(kit_task_state(), KIT_TASK_NO_STACK);
    host_heap_largest = (size_t)-1;
    most = 1;
    CHECK_EQ(kit_task(counts, 16), 0);
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK_EQ(kit_task_state(), KIT_TASK_DONE);

    uint32_t t = kit_ms();
    vTaskDelay(7);
    CHECK_EQ(kit_ms() - t, 7);
    return check_done("test_kit_task");
}
