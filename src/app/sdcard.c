/* SET > SD Card's work on the card (sdcard.h), in the remote task, the
 * card's owner. It works on its own view (w) and hands a copy to the page
 * (shown) under a critical section. */
#define LOG_TAG "sdcard"
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"
#include "sd.h"
#include "sdcard.h"
#include "settings.h"
#include "watchdog.h"

#define COUNT_TURN 1024                 /* FAT entries a turn: 8 FAT32 sectors */
#define PART       65536                /* the speed test's part: whole clusters */
#define PARTS      (SD_SPEED_KB * 1024 / PART)
#define MAX_CLUSTERS (SD_SPEED_KB * 2)  /* 512-byte clusters at the smallest */

static struct sdcard_view w, shown;
static volatile int asked;              /* SD_*: the next job */
static uint32_t count_at;               /* the next cluster to count; 0: not counting */
static uint32_t free_clusters, clusters;

/* the speed test's part, and after it the sectors of the clusters it
 * wrote (fat_map): one block from the heap while the test runs (speed),
 * not 64 KB and 8 KB of .bss all the time; pvPortMalloc's blocks are
 * 8-byte aligned, PART a multiple of 4 */
#define LBA_BYTES (MAX_CLUSTERS * sizeof(uint32_t))
static uint8_t *part;
static uint32_t *lba;                   /* in part's block, past the part; 0 with it */

void sdcard_ask(int job)
{
    taskENTER_CRITICAL();
    asked = job;
    shown.busy = job;                   /* the page sees it at once */
    shown.seq++;
    taskEXIT_CRITICAL();
}

void sdcard_get(struct sdcard_view *v)
{
    taskENTER_CRITICAL();
    *v = shown;
    taskEXIT_CRITICAL();
}

static void publish(void)
{
    w.held = settings_held();
    taskENTER_CRITICAL();
    w.busy = asked;                     /* one asked meanwhile still shows */
    w.seq = shown.seq + 1;
    shown = w;
    taskEXIT_CRITICAL();
}

/* SD_LOOK: what the card is, and Open705's files on it; the count begins */
static void look(void)
{
    uint32_t cluster, bytes;

    w.looked = 1;
    w.present = sd_card_present();
    w.open = ic705_dir != 0;
    format(w.info, sizeof w.info, "%s", card_info);
    w.kb = w.cluster_bytes = w.free_kb = 0;
    w.counted = 0;
    w.count_error = 0;
    count_at = 0;
    for (int i = 0; i < SD_FILES; i++)
        w.files[i].found = 0, w.files[i].size = 0;
    if (!w.open)
        return;
    fat_size(&clusters, &bytes);
    w.cluster_bytes = bytes;
    w.kb = sd_text_kb_of(clusters, bytes);
    for (int i = 0; i < SD_FILES; i++) {
        uint32_t dir;

        if (sd_files_moved[i] < 0 || sdp_file_dir(sd_files_moved[i], &dir))
            dir = ic705_dir;            /* (MEMORY.CSV and the like: \SHACKBOX\CONFIG's) */
        w.files[i].found = !fat_find_in(dir, sd_files[i], 0, &cluster, &w.files[i].size);
    }
    free_clusters = 0;
    count_at = 2;
}

/* a turn of the count */
static void count(void)
{
    int r = fat_count_free(&count_at, COUNT_TURN, &free_clusters);
    int pc = sd_text_percent(count_at - 2, clusters);

    if (r) {
        w.count_error = r;
        count_at = 0;
        LOGW("free space not counted: %s", error_name(r));
    } else if (count_at >= clusters + 2) {
        count_at = 0;
        pc = 100;
    }
    w.free_kb = sd_text_kb_of(free_clusters, w.cluster_bytes);
    if (pc != w.counted || !count_at) {
        w.counted = pc;
        publish();
    }
}

/* part @p of the test's data */
static void fill(int p)
{
    uint32_t *x = (uint32_t *)part;

    for (uint32_t i = 0; i < PART / 4; i++)
        x[i] = (uint32_t)p * 0x9E3779B9u ^ i * 2654435761u;
}

/* the test with part[] taken: 0 or an E_ code; the times into w */
static int speed_with_part(void)
{
    struct fat_stream s = { 0, 0, 0 };
    uint32_t crcs[PARTS], spc, n, per, t0;
    int r;

    for (int p = 0; p < PARTS; p++) {
        fill(p);
        crcs[p] = crc32(part, PART);
        t0 = xTaskGetTickCount();
        r = fat_stream_add(&s, part, PART);     /* written, and read back by fat.c */
        w.write_ms += xTaskGetTickCount() - t0;
        watchdog_feed();
        if (r)
            return r;                   /* fat_stream_add has given it back */
    }
    if ((r = fat_map(s.first, s.size, lba, MAX_CLUSTERS, &spc)) < 0) {
        fat_stream_cancel(&s);
        return r;
    }
    n = (uint32_t)r;
    r = 0;
    per = PART / (spc * 512);           /* clusters a part */
    for (int p = 0; p < PARTS && !r; p++) {
        t0 = xTaskGetTickCount();
        for (uint32_t c = 0; c < per && !r; c++)
            r = p * per + c < n ? sd_read(lba[p * per + c], spc, part + c * spc * 512) : E_CHAIN;
        w.read_ms += xTaskGetTickCount() - t0;
        watchdog_feed();
        if (!r && crc32(part, PART) != crcs[p])
            r = E_VERIFY;
    }
    fat_stream_cancel(&s);              /* the clusters free again: no file */
    return r < 0 ? r : 0;
}

/* SD_SPEED: 0 or an E_ code; the times into w. part[] and lba[] from the
 * heap for the test only, given back after it (E_NOMEM, nothing written,
 * without the room) */
static int speed(void)
{
    int r;

    w.write_ms = w.read_ms = 0;
    if (!ic705_dir)
        return E_NOCARD;
    if (!heap_room(PART + LBA_BYTES) || !(part = pvPortMalloc(PART + LBA_BYTES))) {
        part = 0;
        return E_NOMEM;
    }
    lba = (uint32_t *)(part + PART);
    r = speed_with_part();
    vPortFree(part);
    part = 0;
    lba = 0;
    return r;
}

void sdcard_poll(void)
{
    int job;

    taskENTER_CRITICAL();
    job = asked;
    asked = SD_NONE;
    taskEXIT_CRITICAL();
    if (job == SD_NONE) {
        if (count_at)
            count();
        return;
    }
    switch (job) {
    case SD_SAVE:
        w.result = settings_copy_save();
        look();                         /* its size in the list */
        break;
    case SD_LOAD:
        w.result = settings_copy_load();
        break;
    case SD_SPEED:
        w.result = speed();
        break;
    default:
        look();
        w.result = 0;
        break;
    }
    if (w.result)
        LOGW("%d: %s", job, error_name(w.result));
    w.done = job;
    publish();
}
