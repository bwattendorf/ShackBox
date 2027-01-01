/* dig_rx.c's task (CW; RTTY and PSK are apps: test_rtty_dec.c,
 * test_psk_run.c): made when the page starts the decoder, gone when it
 * stops, the heap as it was before and the audio feed let go; started
 * again at once, the task that has not yet ended goes on. The 16 kHz feed
 * through the half-band filter to the decoder, a fall behind counted. */
#include "rtos.h"
#include "../app/dig_half.c"
#include "../app/dig_text.c"
#include "../app/dig_tune.c"
#include "../app/dig_rx.c"

/* what dig_rx.c takes from the rest of the program */
static int audio_users;

void radio_audio_use(int who, int on)
{
    audio_users = on ? audio_users | who : audio_users & ~who;
}

void sbx_cw_rx_start(int sample_rate, int pitch_hz) {}
static int pushed;
void sbx_cw_rx_samples(const short *x, int n) { CHECK(n <= BLK); pushed += n; }
void sbx_cw_on_text(sbx_cw_text_cb cb) {}
int sbx_cw_rx_wpm(void) { return 0; }
/* CW opened and closed: nothing kept */
static void test_cycles(void)
{
    size_t used = host_heap_used;
    int blocks = host_heap_blocks;

    for (int i = 0; i < 4; i++) {
        dig_rx_cw(700 + i);
        CHECK_EQ(host_tasks_run(3), 1);
        CHECK_EQ(audio_users, RADIO_AUDIO_CW);
        CHECK_EQ(st.mode, DIG_CW);
        dig_rx_off();
        CHECK_EQ(host_tasks_run(3), 0);
        CHECK_EQ(host_heap_used, used);
        CHECK_EQ(host_heap_blocks, blocks);
        CHECK_EQ(audio_users, 0);
        CHECK_EQ(st.mode, DIG_OFF);
        CHECK_EQ(task, 0);
    }
    dig_rx_off();                       /* off when off: nothing */
    CHECK_EQ(host_tasks_run(1), 0);
    CHECK_EQ(host_heap_full, 0);
}

/* stopped and started again before the task saw it: the same task goes
 * on; stopped before it ever ran: it ends at once */
static void test_quick(void)
{
    size_t used = host_heap_used;
    int made;

    dig_rx_cw(700);
    CHECK_EQ(host_tasks_run(2), 1);
    made = host_tasks_made;
    dig_rx_off();
    dig_rx_cw(600);
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK_EQ(host_tasks_made, made);
    CHECK_EQ(audio_users, RADIO_AUDIO_CW);
    dig_rx_off();
    CHECK_EQ(host_tasks_run(2), 0);
    dig_rx_cw(700);
    dig_rx_off();
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK_EQ(host_heap_used, used);
    CHECK_EQ(audio_users, 0);
}

/* the heap filled until @left bytes are free: the block that does it */
static void *fill_to(size_t left)
{
    return pvPortMalloc(xPortGetFreeHeapSize() - left);
}

/* not the room for the task: refused and said so (no_mem), nothing taken,
 * the malloc-failed hook never reached; with the room: made */
static void test_no_room(void)
{
    struct dig_rx_status s;
    size_t used = host_heap_used;
    int made = host_tasks_made;
    void *f = fill_to(HEAP_TASK(STACK) + HEAP_MARGIN - 1);

    dig_rx_cw(700);
    CHECK_EQ(host_tasks_made, made);
    dig_rx_status(&s);
    CHECK(s.no_mem);
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK_EQ(audio_users, 0);
    vPortFree(f);
    host_heap_largest = STACK * sizeof(StackType_t);   /* room enough, but cut up */
    dig_rx_cw(700);
    CHECK_EQ(host_tasks_made, made);
    host_heap_largest = (size_t)-1;
    CHECK_EQ(host_heap_full, 0);
    CHECK_EQ(host_heap_used, used);
    dig_rx_cw(700);
    dig_rx_status(&s);
    CHECK(!s.no_mem);
    CHECK_EQ(host_tasks_run(2), 1);
    dig_rx_off();
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK_EQ(host_heap_used, used);
}

/* a second of the 16 kHz feed: 8 kHz to the decoder, nothing lost; then
 * the task kept away: the oldest lost, and counted */
static void test_feed(void)
{
    struct dig_rx_status s;
    int16_t a[64];
    uint32_t heard;

    dig_rx_cw(700);
    host_tasks_run(2);
    pushed = 0;
    heard = dig_rx_audio(a, 64);
    for (int i = 0; i < 50; i++) {
        for (int j = 0; j < 320; j++)
            dig_rx_sample((int16_t)(j & 1 ? 500 : -500));
        host_tasks_run(1);
    }
    CHECK(pushed > 7900 && pushed <= 8000);
    dig_rx_status(&s);
    CHECK_EQ(s.lost, 0);
    /* the waterfall's count of the 8 kHz samples so far: on by what came
     * in, and where it was while nothing does (the page says so then) */
    CHECK_EQ(dig_rx_audio(a, 64) - heard, (uint32_t)pushed);
    heard = dig_rx_audio(a, 64);
    host_tasks_run(5);
    CHECK_EQ(dig_rx_audio(a, 64), heard);
    for (int i = 0; i < 20000; i++)
        dig_rx_sample(1);
    host_tasks_run(1);
    dig_rx_status(&s);
    CHECK_EQ(s.lost, 20000 - KEEP_N);
    dig_rx_off();
    CHECK_EQ(host_tasks_run(2), 0);
}

int main(void)
{
    test_cycles();
    test_feed();
    test_quick();
    test_no_room();
    return check_done("dig_rx");
}
