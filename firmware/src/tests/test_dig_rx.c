/* dig_rx.c's task (CW, RTTY and PSK): made when a page starts a decoder,
 * gone when it stops, the heap as it was before and the audio feed let go;
 * started again at once, the task that has not yet ended goes on. PSK31
 * through the whole path: the 16 kHz feed, the half-band filter, the
 * decoder, the text. */
#include "rtos.h"
#include "psk_gen.h"
#include "../tests/host/psk_gen.c"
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
void sbx_cw_rx_samples(const short *x, int n) {}
void sbx_cw_on_text(sbx_cw_text_cb cb) {}
int sbx_cw_rx_wpm(void) { return 0; }
int sbx_rtty_rx_init(int rate_hz, int baud_code, int mark_hz, int shift_hz, int reverse) { return 0; }
void sbx_rtty_rx_set_usos(int on) {}
void sbx_rtty_rx_push(const int16_t *x, int n) {}
int sbx_rtty_rx_read(char *out, int cap) { return 0; }
int sbx_rtty_rx_signal(void) { return 0; }
/* CW, then RTTY, opened and closed: nothing kept */
static void test_cycles(void)
{
    static const struct dig_rtty_cfg rc = { 0, 2125, 170, 0, 1 };
    size_t used = host_heap_used;
    int blocks = host_heap_blocks;

    for (int i = 0; i < 4; i++) {
        if (i & 1)
            dig_rx_rtty(&rc);
        else
            dig_rx_cw(700);
        CHECK_EQ(host_tasks_run(3), 1);
        CHECK_EQ(audio_users, i & 1 ? RADIO_AUDIO_RTTY : RADIO_AUDIO_CW);
        CHECK_EQ(st.mode, i & 1 ? DIG_RTTY : DIG_CW);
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

/* PSK31 at 16 kHz into the feed, 20 ms a turn of the task: the text read,
 * the AFC on the signal; the AFC turned off and on again leaves the tuning
 * where the AFC had it (a new tuning would start again) */
static void test_psk(void)
{
    static const char sent[] = "CQ CQ de W1BAW k\n";
    struct dig_psk_cfg pc = { 0, 1006, 1, 30, 1 };
    struct dig_rx_status s;
    struct psk_gen g;
    static char got[DIG_TEXT_N + 1];
    size_t used = host_heap_used;

    dig_rx_psk(&pc);
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK_EQ(audio_users, RADIO_AUDIO_PSK);
    psk_gen_init(&g, 16000, 31.25, 1000, 8000, sent, 64);
    for (int i = 0; i < 50 * 8; i++) {
        for (int j = 0; j < 320; j++)
            dig_rx_sample((int16_t)psk_gen_next(&g));
        host_tasks_run(1);
    }
    dig_rx_text(got, sizeof got, 0);
    CHECK(strstr(got, "CQ CQ de W1BAW k") != 0);
    dig_rx_status(&s);
    CHECK_EQ(s.mode, DIG_PSK);
    CHECK(s.signal && s.psk_quality > 90);
    CHECK(s.psk_centihz > 99970 && s.psk_centihz < 100030);
    CHECK_EQ(s.lost, 0);
    pc.afc = 0;
    dig_rx_psk(&pc);
    host_tasks_run(2);
    pc.afc = 1;
    dig_rx_psk(&pc);
    host_tasks_run(2);
    dig_rx_status(&s);
    CHECK(s.psk_centihz > 99970 && s.psk_centihz < 100030);
    pc.tune++;                          /* a new tuning: back to 1006 */
    dig_rx_psk(&pc);
    host_tasks_run(2);
    dig_rx_status(&s);
    CHECK_EQ(s.psk_centihz, 100600);
    dig_rx_off();
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK_EQ(audio_users, 0);
    CHECK_EQ(host_heap_used, used);
}

int main(void)
{
    test_cycles();
    test_psk();
    test_quick();
    test_no_room();
    return check_done("dig_rx");
}
