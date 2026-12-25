/* refcal.c's IQ ring and coarse()'s FFT scratch (the reference's
 * calibration): 76 KB from the heap only while a run or a measurement is
 * under way, not in .bss. No ring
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
static int requests;
static uint32_t req_hz;
void radio_request(uint32_t hz, int mode) { requests++; req_hz = hz; (void)mode; }

/* cp_tune.c's for a page that borrows the radio: from channel @from_ch (0
 * the operator's VFO), and back on it there, not by radio_request */
static uint16_t from_ch;
static int homes;
static uint32_t home_hz;
static int home_mode;
void cp_tune_from(struct cp_tune_way *w)
{
    memset(w, 0, sizeof *w);
    w->c.ch = from_ch;
    w->hz = radio.hz;
    w->mode = radio.mode;
}
int cp_tune_home(const struct cp_tune_way *w, uint32_t hz, int mode)
{
    CHECK_EQ(w->c.ch, from_ch);
    if (!w->c.ch)
        return 0;
    homes++;
    home_hz = hz;
    home_mode = mode;
    return 1;
}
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
    /* coarse()'s FFT scratch rides in the same lent block, not in .bss */
    CHECK(sizeof(struct rings) >= 2 * RING * sizeof(int16_t) + 3 * NFFT * sizeof(float));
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

    /* the FFT scratch (fre/fim/power) is reachable through the lent block
     * and coarse()'s maths work on it: a complex sinusoid at bin B lands
     * its power at bin B after the fft, and the heap is as it was after */
    CHECK_EQ(rings_take(), 0);
    {
        const int B = 100;
        float step = 2.0f * PI * (float)B / (float)NFFT, ph = 0.0f;
        for (int i = 0; i < NFFT; i++) {
            fre[i] = cos_(ph);          /* e^{+j ph}: a forward DFT peaks at B */
            fim[i] = sin_(ph);
            ph = wrap(ph + step);       /* small args: cos_/sin_ are good there */
        }
        fft(fre, fim, NFFT);
        for (int i = 0; i < NFFT; i++)
            power[i] = fre[i] * fre[i] + fim[i] * fim[i];
        int peak = 0;
        for (int i = 1; i < NFFT; i++)
            if (power[i] > power[peak])
                peak = i;
        CHECK_EQ(peak, B);
    }
    rings_give();
    CHECK_EQ(host_heap_used, used0);

    /* a run stopped at once: the radio as it was; started on a code plug
     * channel, back on it, not on its frequency alone */
    radio.hz = 146520000;
    radio.mode = RADIO_FM;
    stop_asked = 1;
    run();
    CHECK_EQ(refcal.state, REFCAL_STOPPED);
    CHECK_EQ(requests, 2);              /* the first station, and back */
    CHECK_EQ(req_hz, 146520000);
    CHECK_EQ(homes, 0);
    from_ch = 7;
    run();
    CHECK_EQ(requests, 3);
    CHECK(req_hz != 146520000);
    CHECK_EQ(homes, 1);
    CHECK_EQ(home_hz, 146520000);
    CHECK_EQ(home_mode, RADIO_FM);
    stop_asked = 0;

    return check_done("test_refcal");
}
