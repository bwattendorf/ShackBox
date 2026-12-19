/* refcal.c's IQ ring (the reference's calibration): 64 KB from the heap
 * only while a run or a measurement is under way, not in .bss. No ring
 * before a run: the DSP's samples are dropped, nothing written; taken:
 * the samples kept in order; given back: the heap as it was and the
 * samples dropped again; no room in the heap: refused without the
 * malloc-failed hook, the page told (HEAP_NO_ROOM), nothing held. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#define ulTaskNotifyTake(clear, wait) ((void)(clear), (void)(wait))   /* the task is not run here */
#define xTaskNotifyGive(t) ((void)(t))
#include "../modes/dsp_math.c"
#include "../app/refcal.c"

struct radio_state radio;
int radio_ref = 0xFF;
volatile int radio_want_fcal;
void (*scope_fcal_sample)(int tag, int16_t s);
void radio_request(uint32_t hz, int mode) { (void)hz; (void)mode; }
void radio_ref_trim(int v) { radio_ref = v; }
static struct settings saved;
void settings_get(struct settings *s) { *s = saved; }
void settings_set(const struct settings *s) { saved = *s; }

static void pair(int16_t i, int16_t q)
{
    on_sample(SCOPE_TAG_FCAL_I, i);
    on_sample(SCOPE_TAG_FCAL_Q, q);
}

int main(void)
{
    size_t used0 = host_heap_used;

    /* no ring: dropped, none counted */
    CHECK(rings == 0);
    pair(1, 2);
    CHECK_EQ(n_in, 0);

    /* taken: kept in order */
    CHECK_EQ(rings_take(), 0);
    CHECK(rings != 0);
    CHECK_EQ(host_heap_used - used0, sizeof(struct rings));
    CHECK(sizeof(struct rings) >= 2 * RING * sizeof(int16_t));
    for (int k = 0; k < RING + 5; k++)
        pair((int16_t)k, (int16_t)-k);
    CHECK_EQ(n_in, RING + 5);
    CHECK_EQ(ring_i[(RING + 4) % RING], RING + 4);
    CHECK_EQ(ring_q[(RING + 4) % RING], -(RING + 4));
    CHECK_EQ(ring_i[5], 5);             /* not yet written over */
    CHECK_EQ(ring_q[0], -RING);         /* written over by the RING'th */

    /* given back: the heap as it was, samples dropped again */
    rings_give();
    CHECK(rings == 0);
    CHECK_EQ(host_heap_used, used0);
    pair(7, 8);
    CHECK_EQ(n_in, RING + 5);
    rings_give();                       /* twice: nothing */
    CHECK_EQ(host_heap_used, used0);

    /* no room: refused, nothing held, the hook never reached */
    host_heap_largest = sizeof(struct rings) - 1;
    CHECK_EQ(rings_take(), -1);
    CHECK(rings == 0);
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(host_heap_full, 0);

    /* the task's turn without the room: FAILED, the page told, no run */
    refcal.state = REFCAL_SCAN;
    serve();
    CHECK_EQ(refcal.state, REFCAL_FAILED);
    CHECK_EQ(host_heap_used, used0);
    CHECK_STR(refcal.msg, HEAP_NO_ROOM);
    host_heap_largest = (size_t)-1;

    /* room again */
    CHECK_EQ(rings_take(), 0);
    rings_give();
    CHECK_EQ(host_heap_used, used0);

    return check_done("test_refcal");
}
