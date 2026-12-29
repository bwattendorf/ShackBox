/* A receiver in a card app (apps/kit/kit_listen.c): the audio at each rate,
 * whole and in order; start() refused; a radio that is late or never
 * comes; stopped and started again; a decoder too slow; no memory. The
 * 12 kHz converter is shackbox-modes' own on the radio, 3 of 4 here. */
#include "rtos.h"
#include "../app/dig_half.c"
#include "../apps/kit/kit_listen.c"

void (*scope_rx_sample)(int tag, int16_t s);
static int refused, hook_first;                 /* every keying refused; the hook set before that: wrong */
void tx_guard_set_rx_page(int on)
{
    hook_first += scope_rx_sample && (!on || !refused);
    refused = on;
}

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

    /* the raw discriminator: every keying refused before the first sample
     * and until after the last; all of it, the transmit audio not */
    static const struct kit_listener at24 = { KIT_LISTEN_DISC, start, push, turn };
    static void (*disc_take)(int, int16_t);

    fresh();
    CHECK_EQ(refused, 0);
    CHECK_EQ(kit_listen(&at24), 0);
    CHECK(take == 0 && scope_rx_sample && refused == 1 && !hook_first);
    disc_take = scope_rx_sample;
    host_tasks_run(1);
    CHECK_EQ(kit_listen_state(), KIT_LISTEN_ON);
    for (int i = 0; i < 24000; i++) {
        scope_rx_sample(SCOPE_TAG_RX, next++);
        if (i % 3 == 0)
            scope_rx_sample(SCOPE_TAG_MIC, 999);
        if (i % 960 == 959)
            host_tasks_run(1);
    }
    CHECK_EQ(pushed, 24000);
    CHECK_EQ(broken, 0);
    CHECK_EQ(kit_listen_lost(), 0);
    CHECK_EQ(kit_listen(&at24), 0);             /* asked again: still refused, still fed */
    CHECK(scope_rx_sample == disc_take && refused == 1);
    CHECK_EQ(kit_listen(&at16), 0);             /* the receive audio again: keying as before */
    CHECK(take && !scope_rx_sample && !refused);
    CHECK_EQ(kit_listen(&at24), 0);
    kit_listen_stop();
    CHECK(!take && !scope_rx_sample && !refused && !hook_first);
    refused = 1;                                /* somebody else's: not let go by a listener of audio */
    CHECK_EQ(kit_listen(&at16), 0);
    kit_listen_stop();
    CHECK_EQ(refused, 1);
    refused = 0;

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
