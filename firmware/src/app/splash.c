/* The start screen: see splash.h */
#include "FreeRTOS.h"
#include "task.h"
#include "apps.h"
#include "fat.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "lvgl.h"
#include "remote.h"
#include "sd.h"
#include "settings.h"
#include "splash.h"
#include "sstv_pic.h"
#include "sd_paths.h"

#undef LOG_TAG
#define LOG_TAG "splash"

#define BYTES  ((uint32_t)SPLASH_W * SPLASH_H * 2)
#define CHUNK  8                        /* sectors read at a time */

static uint16_t *volatile ready;        /* the picture read: the gui task shows it, frees it */
static lv_obj_t *canvas;
static TickType_t shown_at;
static volatile int touched;
static volatile int settled;            /* splash_load has finished (splash_settled) */
static int lit;                         /* the LCD lit (splash_lit): the gui task's */

/* @size bytes of the file at @cluster into @px; 0, or -1 (said in the log) */
static int read_into(uint32_t cluster, uint32_t size, uint16_t *px, struct sstv_rd *rd, uint32_t *lba,
                     int max, uint8_t *buf)
{
    uint32_t spc, s = 0, sectors = (size + 511) / 512;
    int k = fat_map(cluster, size, lba, max, &spc), got = SSTV_RD_MORE;

    if (k < 0 || (uint64_t)k * spc * 512 < size) {
        LOGW(SPLASH_NAME ": not read (%d), not shown", k);
        return -1;
    }
    sstv_rd_init_to(rd, SPLASH_W, SPLASH_H, 0);
    while (s < sectors && got == SSTV_RD_MORE) {
        uint32_t in = spc - s % spc, n = in < CHUNK ? in : CHUNK, bytes;
        int r;

        if (n > sectors - s)
            n = sectors - s;
        if ((r = sd_read(lba[s / spc] + s % spc, n, buf))) {
            LOGW(SPLASH_NAME ": the card failed (%d), not shown", r);
            return -1;
        }
        bytes = s * 512 + n * 512 <= size ? n * 512 : size - s * 512;
        got = sstv_rd_feed(rd, buf, bytes, (uint8_t *)px);
        s += n;
        if (sstv_rd_size_is(rd, SPLASH_W, SPLASH_H) == 0) {
            LOGW(SPLASH_NAME " is %d x %d, not %d x %d: not shown", rd->w, rd->h, SPLASH_W, SPLASH_H);
            return -1;
        }
    }
    if (got != SSTV_RD_DONE) {
        LOGW(SPLASH_NAME ": %s, not shown", got == SSTV_RD_BAD ? "not a BMP it can show" : "cut short");
        return -1;
    }
    return 0;
}

int splash_settled(void)
{
    return settled;
}

static void load(void)
{
    struct settings set;
    uint32_t dir, cluster, size, need;
    int max;
    uint16_t *px;
    struct sstv_rd *rd;
    uint32_t *lba;
    uint8_t *buf;

    settings_get(&set);
    if (set.splash_off || apps_back(0))
        return;                         /* OFF, or back from an app (not a start): nothing to say */
    if (!ic705_dir || sdp_find(SDP_SPLASH, SPLASH_NAME, &dir, &cluster, &size))
        return;                         /* no file (\SHACKBOX\SPLASH, else \IC-705): nothing to say */
    if (size < 54 || size > SPLASH_MAX_FILE) {
        LOGW(SPLASH_NAME ": %lu bytes, not a %d x %d BMP: not shown", (unsigned long)size, SPLASH_W, SPLASH_H);
        return;
    }
    max = (int)((size + 511) / 512) + 1;        /* clusters, at 512 bytes the least */
    need = BYTES + sizeof *rd + (uint32_t)max * 4 + CHUNK * 512 + 4 * 16;
    if (!heap_room(need)) {
        LOGW(SPLASH_NAME ": no room in the heap for %lu bytes (%lu free), not shown", (unsigned long)need,
             (unsigned long)xPortGetFreeHeapSize());
        return;
    }
    px = pvPortMalloc(BYTES);
    rd = pvPortMalloc(sizeof *rd);
    lba = pvPortMalloc((size_t)max * 4);
    buf = pvPortMalloc(CHUNK * 512);
    if (px && rd && lba && buf && !read_into(cluster, size, px, rd, lba, max, buf)) {
        LOGI(SPLASH_NAME ": shown, %d bits", rd->bpp);
        ready = px;                     /* the gui task frees it */
        px = 0;
    }
    vPortFree(buf);
    vPortFree(lba);
    vPortFree(rd);
    vPortFree(px);
}

void splash_load(void)
{
    load();
    settled = 1;                        /* read, missing, OFF or not read: the screen may light */
}

void splash_lit(void)
{
    lit = 1;
}

static void on_touch(lv_event_t *e)
{
    (void)e;
    touched = 1;
}

void splash_poll(void)
{
    uint16_t *px = ready;

    if (!px)
        return;
    if (splash_too_late(lit, canvas != 0)) {
        LOGW(SPLASH_NAME " read after the screen lit: not shown");
        ready = 0;
        vPortFree(px);
        return;
    }
    if (!canvas) {
        canvas = lv_canvas_create(lv_layer_top());
        lv_obj_remove_style_all(canvas);
        lv_canvas_set_buffer(canvas, px, SPLASH_W, SPLASH_H, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_pos(canvas, 0, 0);
        lv_obj_add_flag(canvas, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(canvas, on_touch, LV_EVENT_CLICKED, 0);
        shown_at = xTaskGetTickCount();
        touched = 0;
        return;
    }
    if (!touched && xTaskGetTickCount() - shown_at < pdMS_TO_TICKS(SPLASH_MS))
        return;
    lv_obj_delete(canvas);              /* its picture dropped from LVGL's cache too */
    canvas = 0;
    ready = 0;
    vPortFree(px);
}
