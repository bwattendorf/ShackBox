/* hell_rx.c's task: made when the page starts the receiver, gone when the
 * page closes, the heap as it was before and the audio feed let go;
 * started again at once, the task that has not yet ended goes on. */
#include "rtos.h"
#include "../app/dig_half.c"
#include "../app/hell_rx.c"

/* what hell_rx.c takes from the rest of the program: the kit's audio */
static int audio_users;

int kit_rx_audio(int rx, void (*take)(int16_t s))
{
    CHECK_EQ(rx, KIT_RX_MAIN);
    CHECK(!take || take == hell_rx_sample);
    audio_users = take != 0;
    return 0;
}

/* the receiver, as hell_rx.c asks for it */
static int lib_kind, lib_ink, lib_blank, lib_auto, lib_trim, lib_clock;

int sbx_hellt_rx_init(int rate_hz, int tone_hz)
{
    lib_kind = 'F';
    lib_ink = tone_hz;
    lib_blank = 0;
    return rate_hz == HELL_RATE ? 0 : -1;
}
int sbx_hellt_rx_fsk(int rate_hz, int ink_hz, int blank_hz)
{
    lib_kind = 'S';
    lib_ink = ink_hz;
    lib_blank = blank_hz;
    return rate_hz == HELL_RATE ? 0 : -1;
}
void sbx_hellt_rx_slip(void) {}
void sbx_hellt_rx_push(const int16_t *x, int n) {}
int sbx_hellt_rx_read(uint8_t *out, int max_cols) { return 0; }
int sbx_hellt_rx_signal(void) { return 0; }
int sbx_hellt_rx_lost(void) { return 0; }
void sbx_hellt_rx_auto(int on) { lib_auto = on; }
void sbx_hellt_rx_trim(int ppm) { lib_trim = ppm; }
int sbx_hellt_rx_clock(void) { return lib_auto ? lib_clock : lib_trim; }
int sbx_hellt_rx_locked(void) { return 0; }

/* Feld Hell, then FSK Hell, opened and closed: nothing kept */
static void test_cycles(void)
{
    size_t used = host_heap_used;
    int blocks = host_heap_blocks;

    for (int i = 0; i < 4; i++) {
        hell_rx_start(i & 1 ? HELL_FSK : HELL_FELD, 980);
        CHECK_EQ(host_tasks_run(3), 1);
        CHECK_EQ(audio_users, 1);
        CHECK_EQ(st.mode, i & 1 ? HELL_FSK : HELL_FELD);
        hell_rx_off();
        CHECK_EQ(host_tasks_run(3), 0);
        CHECK_EQ(host_heap_used, used);
        CHECK_EQ(host_heap_blocks, blocks);
        CHECK_EQ(audio_users, 0);
        CHECK_EQ(st.mode, HELL_OFF);
        CHECK_EQ(task, 0);
    }
    hell_rx_off();                      /* off when off: nothing */
    CHECK_EQ(host_tasks_run(1), 0);
    CHECK_EQ(host_heap_full, 0);
}

/* stopped and started again before the task saw it: the same task goes
 * on; stopped before it ever ran: it ends at once */
static void test_quick(void)
{
    size_t used = host_heap_used;
    int made;

    hell_rx_start(HELL_FELD, 980);
    CHECK_EQ(host_tasks_run(2), 1);
    made = host_tasks_made;
    hell_rx_off();
    hell_rx_start(HELL_FELD, 1000);
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK_EQ(host_tasks_made, made);
    CHECK_EQ(audio_users, 1);
    hell_rx_off();
    CHECK_EQ(host_tasks_run(2), 0);
    hell_rx_start(HELL_FELD, 980);
    hell_rx_off();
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
    struct hell_rx_status s;
    size_t used = host_heap_used;
    int made = host_tasks_made;
    void *f = fill_to(HEAP_TASK(STACK) + HEAP_MARGIN - 1);

    hell_rx_start(HELL_FELD, 980);
    CHECK_EQ(host_tasks_made, made);
    hell_rx_status(&s);
    CHECK(s.no_mem);
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK_EQ(audio_users, 0);
    vPortFree(f);
    host_heap_largest = STACK * sizeof(StackType_t);   /* room enough, but cut up */
    hell_rx_start(HELL_FELD, 980);
    CHECK_EQ(host_tasks_made, made);
    host_heap_largest = (size_t)-1;
    CHECK_EQ(host_heap_full, 0);
    CHECK_EQ(host_heap_used, used);
    hell_rx_start(HELL_FELD, 980);
    hell_rx_status(&s);
    CHECK(!s.no_mem);
    CHECK_EQ(host_tasks_run(2), 1);
    hell_rx_off();
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK_EQ(host_heap_used, used);
}

/* the modes ask the receiver for the right tones; auto on by default, and
 * off keeps the clock auto had found */
static void test_modes_and_auto(void)
{
    hell_rx_start(HELL_FELD, 1000);
    host_tasks_run(2);
    CHECK_EQ(lib_kind, 'F');
    CHECK_EQ(lib_ink, 1000);
    CHECK_EQ(lib_auto, 1);
    hell_rx_start(HELL_FSK, 980);
    host_tasks_run(2);
    CHECK_EQ(lib_kind, 'S');
    CHECK_EQ(lib_ink, 980);
    CHECK_EQ(lib_blank, 980 + HELL_FSK_SHIFT);
    hell_rx_start(HELL_FSKR, 1225);
    host_tasks_run(2);
    CHECK_EQ(lib_ink, 1225);
    CHECK_EQ(lib_blank, 1225 - HELL_FSK_SHIFT);
    CHECK_EQ(st.mode, HELL_FSKR);
    hell_rx_start(77, 1000);            /* anything else: Feld */
    host_tasks_run(2);
    CHECK_EQ(lib_kind, 'F');
    lib_clock = -4980;
    hell_rx_auto(0);
    host_tasks_run(2);
    CHECK_EQ(lib_auto, 0);
    CHECK_EQ(lib_trim, -4980);
    hell_rx_auto(1);
    host_tasks_run(2);
    CHECK_EQ(lib_auto, 1);
    hell_rx_off();
    host_tasks_run(2);
}

int main(void)
{
    test_cycles();
    test_modes_and_auto();
    test_quick();
    test_no_room();
    return check_done("hell_rx");
}
