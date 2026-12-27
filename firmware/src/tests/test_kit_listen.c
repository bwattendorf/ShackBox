/* A receiver in a card app (apps/kit/kit_listen.c): the audio at each rate,
 * whole and in order; start() refused; a radio that is late or never
 * comes; stopped and started again; a decoder too slow; no memory. The
 * 12 kHz converter is shackbox-modes' own on the radio, 3 of 4 here. */
#include "rtos.h"
#include "../app/dig_half.c"
#include "../apps/kit/kit_listen.c"

static int up = 1;
int app_kit_radio_up(void) { return up; }

static void (*take)(int16_t);
int kit_rx_audio(int rx, void (*t)(int16_t s))
{
    CHECK_EQ(rx, KIT_RX_MAIN);
    take = t;
    return 0;
}

static void (*conv)(const int16_t *x, int n);
static uint32_t conv_in, conv_out;
void sbx_audio_set_rate(uint32_t hz) { conv_in = hz; conv = 0; }
int sbx_audio_add(uint32_t hz, void (*cb)(const int16_t *x, int n)) { conv_out = hz; conv = cb; return 0; }
void sbx_audio_feed(int16_t x)
{
    static int n;

    if (conv && n++ % 4)
        conv(&x, 1);
}

static int starts, start_r, pushed, turned, longest, broken;
static int16_t last;
static int start(void) { starts++; return start_r; }
static void push(const int16_t *x, int n)
{
    longest = n > longest ? n : longest;
    for (int i = 0; i < n; i++) {
        broken += pushed && x[i] != (int16_t)(last + 1);
        last = x[i];
        pushed++;
    }
}
static void turn(void) { turned++; }

static int16_t next;
static void feed(int n)
{
    while (n--)
        if (take)
            take(next++);
}

static void fresh(void)
{
    starts = pushed = turned = longest = broken = 0;
}

static const struct kit_listener at16 = { 16000, start, push, turn }, at12 = { 12000, start, push, turn },
                                 at8 = { 8000, 0, push, 0 };

int main(void)
{
    int blocks;
    static const struct kit_listener odd = { 11025, start, push, turn }, none = { 8000, start, 0, turn };

    CHECK_EQ(kit_listen(0), -1);
    CHECK_EQ(kit_listen(&odd), -1);
    CHECK_EQ(kit_listen(&none), -1);
    CHECK_EQ(kit_listen_state(), KIT_LISTEN_OFF);
    host_heap_largest = 1000;                   /* no room for its task: said, the radio not stopped */
    CHECK_EQ(kit_listen(&at16), -1);
    CHECK_EQ(host_heap_full, 0);
    host_heap_largest = (size_t)-1;

    /* the radio late: waited for, then every sample from there on */
    up = 0;
    CHECK_EQ(kit_listen(&at16), 0);
    host_tasks_run(3);
    CHECK_EQ(kit_listen_state(), KIT_LISTEN_WAIT);
    CHECK_EQ(starts, 0);
    blocks = host_heap_blocks;
    up = 1;
    host_tasks_run(1);
    CHECK_EQ(kit_listen_state(), KIT_LISTEN_ON);
    CHECK_EQ(starts, 1);
    for (int i = 0; i < 100; i++) {
        feed(640 + i % 7);
        host_tasks_run(1);
    }
    CHECK_EQ(pushed, 100 * 640 + 14 * 21 + 0 + 1);
    CHECK_EQ(broken, 0);
    CHECK_EQ(longest, KIT_LISTEN_MAX);
    CHECK(turned >= 100);
    CHECK_EQ(kit_listen_lost(), 0);

    /* too slow: three seconds behind, the old audio thrown away and counted */
    feed(KIT_RX_RATE * 3);
    host_tasks_run(1);
    CHECK_EQ(kit_listen_lost(), KIT_RX_RATE * 3);
    pushed = 0;
    feed(640);
    host_tasks_run(1);
    CHECK_EQ(pushed, 640);
    CHECK_EQ(broken, 0);

    /* stopped: nothing more, whatever comes */
    kit_listen_stop();
    CHECK(take == 0);
    fresh();
    host_tasks_run(3);
    CHECK_EQ(pushed + turned, 0);
    CHECK_EQ(kit_listen_state(), KIT_LISTEN_OFF);

    /* again, at 8 kHz, with no start() and no turn(): half as many */
    CHECK_EQ(kit_listen(&at8), 0);
    host_tasks_run(1);
    CHECK_EQ(kit_listen_state(), KIT_LISTEN_ON);
    feed(16000);
    host_tasks_run(1);
    CHECK_EQ(pushed, 8000);
    /* at 12 kHz: the library's converter asked for 16 to 12 */
    fresh();
    CHECK_EQ(kit_listen(&at12), 0);
    host_tasks_run(1);
    feed(16000);
    host_tasks_run(1);
    CHECK_EQ(pushed, 12000);
    CHECK_EQ(conv_in, 16000);
    CHECK_EQ(conv_out, 12000);

    /* start() refuses: failed, no pushes; the radio that did not start: the same */
    start_r = -1;
    fresh();
    CHECK_EQ(kit_listen(&at16), 0);
    host_tasks_run(2);
    feed(640);
    host_tasks_run(2);
    CHECK_EQ(kit_listen_state(), KIT_LISTEN_FAILED);
    CHECK_EQ(starts, 1);
    CHECK_EQ(pushed + turned, 0);
    start_r = 0;
    up = -1;
    fresh();
    CHECK_EQ(kit_listen(&at16), 0);
    host_tasks_run(2);
    CHECK_EQ(kit_listen_state(), KIT_LISTEN_FAILED);
    CHECK_EQ(starts, 0);
    CHECK_EQ(host_heap_blocks, blocks);         /* one task made, whatever was asked */
    return check_done("kit_listen");
}
