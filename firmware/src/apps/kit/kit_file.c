/* A card app's own files: see kit_file.h */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "kit_file.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"

#undef LOG_TAG
#define LOG_TAG "file"

#define DATE 0x5B87                     /* 2025-12-07: no clock here (as app/cfg_file.c) */

static struct {
    char name[13];
    uint8_t *buf;                       /* a read's, the page's own; 0 cancelled */
    uint8_t *mine;                      /* a write's copy, off the heap; the remote task gives it back */
    uint32_t cap, n, at, size;          /* at, size: a part's place, the whole file's length */
    int write, piece;                   /* piece: kit_file_read_at */
    volatile int state, busy;           /* busy: the remote task has something to do yet */
} f;

/* 1 to @max of A-Z 0-9 _ - at @s: how many, 0 if none or another character
 * than @end comes after them */
static int part(const char *s, int max, char end)
{
    int n = 0;

    while (n < max && ((s[n] >= 'A' && s[n] <= 'Z') || (s[n] >= '0' && s[n] <= '9') || s[n] == '_' || s[n] == '-'))
        n++;
    return s[n] == end ? n : 0;
}

static int name_ok(const char *s)
{
    int n = part(s, 8, '.');

    return n && part(s + n + 1, 3, 0);
}

static struct fat_reader big;            /* the last file read in parts, where it was: the remote task's */

static int ask(const char *name, uint8_t *buf, uint8_t *mine, uint32_t n, int write, int piece, uint32_t at)
{
    int r = -1;

    taskENTER_CRITICAL();
    if (!f.busy) {
        memcpy(f.name, name, strlen(name) + 1);
        f.buf = buf;
        f.mine = mine;
        f.cap = f.n = n;
        f.write = write;
        f.piece = piece;
        f.at = at;
        f.size = 0;
        f.state = KIT_FILE_BUSY;
        f.busy = 1;
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

int kit_file_read(const char *name, void *buf, uint32_t cap)
{
    if (!name || !name_ok(name) || !buf || !cap || cap > KIT_FILE_MAX)
        return -1;
    return ask(name, buf, 0, cap, 0, 0, 0);
}

int kit_file_read_at(const char *name, uint32_t at, void *buf, uint32_t cap)
{
    if (!name || !name_ok(name) || !buf || !cap || cap > KIT_FILE_MAX)
        return -1;
    return ask(name, buf, 0, cap, 0, 1, at);
}

int kit_file_write(const char *name, const void *data, uint32_t len)
{
    uint8_t *t;

    if (!name || !name_ok(name) || (!data && len) || len > KIT_FILE_MAX || f.busy)
        return -1;
    if (!heap_room(len + 4) || !(t = pvPortMalloc(len + 4)))   /* never 0 bytes; the card's driver takes it word-aligned */
        return -1;
    if (len)
        memcpy(t, data, len);
    if (ask(name, 0, t, len, 1, 0, 0)) {
        vPortFree(t);
        return -1;
    }
    return 0;
}

int kit_file_state(void)
{
    return f.state;
}

uint32_t kit_file_len(void)
{
    return f.state == KIT_FILE_DONE && !f.write ? f.n : 0;
}

uint32_t kit_file_size(void)
{
    return f.state == KIT_FILE_DONE && !f.write ? f.size : 0;
}

void kit_file_cancel(void)
{
    taskENTER_CRITICAL();
    if (!f.write)
        f.buf = 0;
    if (f.state == KIT_FILE_BUSY)
        f.state = KIT_FILE_IDLE;
    taskEXIT_CRITICAL();
}

int kit_file_busy(void)
{
    return f.busy;
}

/* the app's folder into *@dir; @make 1: made if missing. 0, 1 not there, or
 * the card's error */
static int folder(int make, uint32_t *dir)
{
    const char *const down[] = { SDP_NEW_HOME, SDP_D_APPDATA, 0 };
    char own[9];
    uint32_t size, at = 0;
    int n = 0, r;

    for (const char *p = app_def.name; *p && n < 8; p++) {
        char c = *p >= 'a' && *p <= 'z' ? (char)(*p - 32) : *p;

        own[n++] = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ? c : '_';
    }
    own[n] = 0;
    for (int i = 0; i < 3; i++) {
        const char *name = down[i] ? down[i] : own;

        if (make)
            r = fat_mkdir(at, name, DATE, 0, dir);
        else if ((r = fat_find_in(at, name, 1, dir, &size)) == E_NOFILE)
            return 1;
        if (r)
            return r;
        at = *dir;
    }
    return 0;
}

static int read_it(uint32_t *n)
{
    uint32_t dir, cluster, size, room, whole, from = 0, skip = 0;
    uint8_t *t;
    int r = folder(0, &dir), s = KIT_FILE_DONE;

    if (r == 1 || (!r && (r = fat_find_in(dir, f.name, 0, &cluster, &size)) == E_NOFILE))
        return KIT_FILE_NONE;
    if (r) {
        LOGW("%s: not read: %s", f.name, error_name(r));
        return KIT_FILE_FAILED;
    }
    whole = size;
    if (f.piece) {
        if (f.at >= size) {
            f.size = whole;
            return KIT_FILE_DONE;       /* past its end: nothing */
        }
        skip = f.at % 512;
        from = f.at - skip;
        size = size - f.at < f.cap ? size - f.at : f.cap;
    } else if (size > f.cap)
        return KIT_FILE_TOO_BIG;
    room = (skip + size + 511) / 512 * 512;    /* whole sectors, into a block of our own: the page may close meanwhile */
    if (!heap_room(room + 4) || !(t = pvPortMalloc(room + 4))) {
        LOGW("%s: no memory", f.name);
        return KIT_FILE_FAILED;
    }
    if (f.piece && (big.first != cluster || big.size != whole))
        fat_reader_open(&big, cluster, whole);
    if (size && (r = f.piece ? fat_read_at(&big, from, t, skip + size) : fat_load(cluster, size, t, room))) {
        big.first = 0;
        LOGW("%s: not read: %s", f.name, error_name(r));
        s = KIT_FILE_FAILED;
    }
    taskENTER_CRITICAL();
    if (s == KIT_FILE_DONE && f.buf && size)
        memcpy(f.buf, t + skip, size);
    taskEXIT_CRITICAL();
    vPortFree(t);
    *n = size;
    f.size = whole;
    return s;
}

static int write_it(void)
{
    uint32_t dir;
    int r = folder(1, &dir);

    big.first = 0;                      /* its clusters may be others now */

    if (!r)
        r = fat_done(fat_write(dir, f.name, f.mine, f.n, DATE, 0));
    if (!r)
        return KIT_FILE_DONE;
    LOGW("%s: not written: %s", f.name, error_name(r));
    return KIT_FILE_FAILED;
}

void kit_file_poll(void)
{
    uint32_t n = 0;
    int s;

    if (!f.busy)
        return;
    if ((!ic705_dir && card_open()) || !ic705_dir)
        s = KIT_FILE_NO_CARD;
    else if (f.write)
        s = write_it();
    else
        s = f.buf ? read_it(&n) : KIT_FILE_IDLE;
    if (f.mine)
        vPortFree(f.mine);
    taskENTER_CRITICAL();
    f.mine = 0;
    if (!f.write)
        f.n = n;
    if (f.state == KIT_FILE_BUSY)
        f.state = s;
    f.busy = 0;
    taskEXIT_CRITICAL();
}
