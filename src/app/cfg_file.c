/* A \SHACKBOX\CONFIG file into a lent buffer: see cfg_file.h */
#define LOG_TAG "cfg"
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"
#include "cfg_file.h"

static struct {
    char *buf;                          /* lent by the GUI task; 0 cancelled */
    int cap, n, sdf;
    volatile int state;
} f;

void cfg_file_read(int sdf, char *buf, int cap)
{
    taskENTER_CRITICAL();
    f.buf = buf;
    f.cap = cap;
    f.n = 0;
    f.sdf = sdf;
    f.state = buf && cap > 0 ? CFG_F_BUSY : CFG_F_BIG;
    taskEXIT_CRITICAL();
}

int cfg_file_state(void)
{
    return f.state;
}

int cfg_file_len(void)
{
    return f.state == CFG_F_READ ? f.n : 0;
}

void cfg_file_cancel(void)
{
    taskENTER_CRITICAL();
    f.buf = 0;
    if (f.state == CFG_F_BUSY)
        f.state = CFG_F_NONE;
    taskEXIT_CRITICAL();
}

/* the file into a block of our own, then into the lent buffer if it is
 * still lent: the card's wait never holds the GUI task's buffer */
static int read_file(uint32_t dir, const char *name, int cap, int *n)
{
    uint32_t cluster, size, room;
    uint8_t *t;
    int s = CFG_F_READ;

    if (fat_find_in(dir, name, 0, &cluster, &size))
        return CFG_F_NOFILE;
    if (size >= (uint32_t)cap)
        return CFG_F_BIG;
    room = (size + 511) / 512 * 512;
    if (!heap_room(room + 1) || !(t = pvPortMalloc(room + 1)))
        return CFG_F_BIG;
    if (size && fat_load(cluster, size, t, room))
        s = CFG_F_NOCARD;
    taskENTER_CRITICAL();
    if (s == CFG_F_READ && f.buf && f.state == CFG_F_BUSY) {
        memcpy(f.buf, t, size);
        f.buf[size] = 0;
    }
    taskEXIT_CRITICAL();
    vPortFree(t);
    *n = (int)size;
    return s;
}

void cfg_file_poll(void)
{
    const char *name;
    uint32_t dir;
    int s, n = 0;

    if (f.state != CFG_F_BUSY)
        return;
    name = sdp_file_name(f.sdf);
    if ((!ic705_dir && card_open()) || !ic705_dir || sdp_file_dir(f.sdf, &dir))
        s = CFG_F_NOCARD;
    else
        s = read_file(dir, name, f.cap, &n);
    if (s == CFG_F_NOCARD || s == CFG_F_BIG)
        LOGW("%s: not read (%d)", name, s);
    taskENTER_CRITICAL();
    if (f.state == CFG_F_BUSY && f.buf) {
        f.n = s == CFG_F_READ ? n : 0;
        f.state = s;
    }
    taskEXIT_CRITICAL();
}
