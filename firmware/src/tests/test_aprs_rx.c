/* aprs_rx.c's task: made when the APRS page (or the BBS's monitor) asks,
 * gone when no user is left, the heap as it was before but for the mutex
 * made once, and the audio feed let go; once the BBS has started (its
 * hook), it stays, as the BBS goes on with its page closed. */
#include "rtos.h"
#include "../app/aprs_view.c"
#include "../app/aprs_rx.c"

/* what aprs_rx.c takes from the rest of the program */
struct gps_state gps;
static int audio_users, polls;

/* the notices (aprs_note.c, its own test): taken with the page's use and
 * given back when it goes, counted here */
static int notes_on, note_frames;

void aprs_note_begin(void)
{
    notes_on = 1;
}

void aprs_note_end(void)
{
    notes_on = 0;
}

void aprs_note_frame(const char *tnc2, int len)
{
    (void)tnc2, (void)len;
    note_frames++;
}

void aprs_note_poll(uint32_t now_s)
{
    (void)now_s;
}

/* the transmit-side VFP work the aprs task drives (SmartBeacon, the
 * digipeater; their own tests cover them): counted here */
static int smart_ticks, digi_ticks;
void aprs_smart_vfp(void) { smart_ticks++; }
void aprs_digi_vfp(void) { digi_ticks++; }

void radio_audio_use(int who, int on)
{
    audio_users = on ? audio_users | who : audio_users & ~who;
}

void sbx_aprs_rx_start(void) {}
void sbx_aprs_rx_samples(const int16_t *x, int n) {}
void sbx_aprs_on_frame(sbx_aprs_frame_cb cb) {}
int sbx_aprs_station_count(void) { return 0; }
int sbx_aprs_station_get(int i, sbx_aprs_station *out) { return -1; }
int sbx_aprs_station_comment(int i, char *out, uint32_t cap) { return 0; }
uint32_t sbx_aprs_seconds(void) { return 0; }
uint32_t sbx_aprs_frames_ok(void) { return 0; }
int sbx_radar_set(int32_t own_lat_e6, int32_t own_lon_e6, uint32_t m_per_px, uint16_t w, uint16_t h,
                   uint32_t fade_s, uint32_t expire_s) { return -1; }
int sbx_radar_items(uint32_t now, uint16_t min_dist, struct sbx_radar_item *out, uint32_t cap) { return 0; }
int sbx_radar_rings(uint16_t min_gap_px, struct sbx_radar_ring *out, uint32_t cap) { return 0; }
int sbx_radar_format_distance(uint32_t metres, char *out, uint32_t cap) { return 0; }

static void bbs_poll(void)
{
    polls++;
}

/* the beacon's movement decision, app/aprs_tx.c (test_aprs_tx.c has it) */
void aprs_smart_vfp(void) {}

static const struct aprs_rx_hook bbs_hook = { 0, bbs_poll };

#define LOCK sizeof(struct host_sem)    /* the mutex: made at the first use, kept */

/* the APRS page opened and closed: the task gone each time */
static void test_page(void)
{
    size_t used = host_heap_used;
    int blocks = host_heap_blocks;

    for (int i = 0; i < 3; i++) {
        aprs_rx_on(1);
        CHECK_EQ(host_tasks_run(3), 1);
        CHECK_EQ(audio_users, RADIO_AUDIO_APRS);
        CHECK_EQ(notes_on, 1);          /* the notices while the page is open */
        aprs_rx_on(0);
        CHECK_EQ(host_tasks_run(3), 0);
        CHECK_EQ(notes_on, 0);          /* and given back when the task ends */
        CHECK_EQ(host_heap_used, used + LOCK);
        CHECK_EQ(host_heap_blocks, blocks + 1);
        CHECK_EQ(audio_users, 0);
        CHECK_EQ(task, 0);
    }
    CHECK_EQ(host_heap_full, 0);
}

/* two users: the task goes on until the last has gone; closed and opened
 * again before the task saw it: the same task goes on */
static void test_users(void)
{
    size_t used = host_heap_used;
    int made;

    aprs_rx_on(1);
    aprs_rx_use(APRS_RX_BBS, 1);
    CHECK_EQ(host_tasks_run(2), 1);
    made = host_tasks_made;
    CHECK_EQ(notes_on, 1);
    aprs_rx_on(0);
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK_EQ(audio_users, RADIO_AUDIO_APRS);
    CHECK_EQ(notes_on, 0);              /* the BBS alone: no notices */
    aprs_rx_use(APRS_RX_BBS, 0);
    aprs_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK_EQ(host_tasks_made, made);
    aprs_rx_on(0);
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK_EQ(host_heap_used, used);
    CHECK_EQ(audio_users, 0);
}

/* the BBS started (its hook): the task stays for its poll, the monitor off
 * and the page closed; the feed off */
static void test_bbs(void)
{
    aprs_rx_hook(&bbs_hook);
    aprs_rx_use(APRS_RX_BBS, 1);
    CHECK_EQ(host_tasks_run(2), 1);
    aprs_rx_use(APRS_RX_BBS, 0);
    host_rtos_ticks += 1000;
    polls = 0;
    CHECK_EQ(host_tasks_run(20), 1);
    CHECK(polls > 0);
    CHECK_EQ(audio_users, 0);
    aprs_rx_on(1);                      /* the page again: the same task */
    aprs_rx_on(0);
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK_EQ(host_tasks_made, 6);
}

/* the heap filled until @left bytes are free: the block that does it */
static void *fill_to(size_t left)
{
    return pvPortMalloc(xPortGetFreeHeapSize() - left);
}

/* not the room for the task: refused and said so, nothing taken, the
 * malloc-failed hook never reached; with the room: made */
static void test_no_room(void)
{
    size_t used = host_heap_used;
    int made = host_tasks_made;
    void *f = fill_to(HEAP_TASK(STACK) + HEAP_MARGIN - 1);

    aprs_rx_on(1);
    CHECK_EQ(host_tasks_made, made);
    CHECK(aprs_rx_no_mem());
    CHECK_EQ(host_tasks_run(2), 0);
    aprs_rx_on(0);
    vPortFree(f);
    CHECK_EQ(host_heap_full, 0);
    CHECK_EQ(host_heap_used, used);
    aprs_rx_on(1);
    CHECK(!aprs_rx_no_mem());
    CHECK_EQ(host_tasks_run(2), 1);
    aprs_rx_on(0);
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK_EQ(host_heap_used, used);
}

int main(void)
{
    test_page();
    test_users();
    test_no_room();
    test_bbs();
    return check_done("aprs_rx");
}
