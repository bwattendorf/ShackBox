/* Screen capture to the card: see capture.h. Mirrors rec.c's streaming
 * (a 64 KB part at a time) so the whole 480x272 screen is never held in
 * the heap. NEVER TRANSMITS: nothing here names a transmit entry point
 * (tools/test_tx_paths.py checks). */
#define LOG_TAG "cap"
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "sd_paths.h"
#include "capture_bmp.h"
#include "capture.h"

#define CHUNK   65536u                  /* a streamed part: whole clusters on any card (as rec.c) */
#define BUFSZ   (CHUNK + 2048u)         /* room to append one more row past a full chunk */

static volatile int asked, state = CAP_IDLE, last;
static char last_name[CAP_NAME_LEN + 1];

void capture_ask(void)
{
    taskENTER_CRITICAL();
    asked = 1;
    state = CAP_BUSY;
    taskEXIT_CRITICAL();
}

int capture_state(int *result, char *name, int namesz)
{
    taskENTER_CRITICAL();
    if (result)
        *result = last;
    if (name && namesz > 0) {
        int i = 0;

        for (; i < namesz - 1 && last_name[i]; i++)
            name[i] = last_name[i];
        name[i] = 0;
    }
    taskEXIT_CRITICAL();
    return state;
}

/* the highest SCRNnnnn.BMP number already in the folder */
static void each(const char *name, uint32_t size, int is_dir, void *ctx)
{
    int *max = ctx, no;

    (void)size;
    if (is_dir)
        return;
    no = cap_number(name);
    if (no > *max)
        *max = no;
}

int ui_private(void);                   /* ui/secret_kbd.c, else transfer.c's: 0 */

static int save(void)
{
    struct fat_stream stream = { 0, 0, 0 };
    const uint16_t *fb = (const uint16_t *)FB;
    int stride = cap_bmp_stride(LCD_W), max = 0;
    uint32_t dir, fill = 0;
    uint8_t *buf;
    char name[CAP_NAME_LEN + 1];
    int r;

    if (ui_private())                   /* a password's keys are open */
        return E_BUSY;
    if (!heap_room(BUFSZ) || !(buf = pvPortMalloc(BUFSZ)))
        return E_NOMEM;
    if ((r = sdp_write_dir(SDP_PICTURE, 0, 0, &dir))) {
        vPortFree(buf);
        return r;
    }
    sdp_each(SDP_PICTURE, each, &max);  /* E_NOFILE (no folder/files) leaves max 0 */
    if (max >= CAP_MAX_NO) {
        vPortFree(buf);
        return E_DIRFULL;
    }
    cap_name(name, max + 1);

    cap_bmp_header(buf, LCD_W, LCD_H);
    fill = CAP_BMP_HDR;
    for (int y = 0; y < LCD_H; y++) {
        cap_row_bgr(fb + (uint32_t)y * LCD_W, buf + fill, LCD_W);
        fill += (uint32_t)stride;
        while (fill >= CHUNK) {
            if ((r = fat_stream_add(&stream, buf, CHUNK))) {    /* a failed add has cancelled */
                vPortFree(buf);
                return r;
            }
            memmove(buf, buf + CHUNK, fill - CHUNK);
            fill -= CHUNK;
        }
    }
    r = fat_done(fat_stream_add(&stream, buf, fill));   /* the last part: any size */
    if (!r)
        r = fat_done(fat_stream_end(&stream, dir, name, 0, 0));
    else
        fat_stream_cancel(&stream);
    vPortFree(buf);
    if (!r) {
        taskENTER_CRITICAL();
        memcpy(last_name, name, sizeof name);
        taskEXIT_CRITICAL();
        LOGI("screen capture: " SDP_NEW_PATH "\\" SDP_D_PICTURE "\\%s", name);
    } else {
        LOGW("screen capture not written: %s", error_name(r));
    }
    return r;
}

void capture_poll(void)
{
    if (!asked)
        return;
    asked = 0;
    last = save();
    state = last ? CAP_FAILED : CAP_DONE;
}
