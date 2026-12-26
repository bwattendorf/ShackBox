/* JS8's JSC dictionary in RAM: see js8_dict.h */
#include "errors.h"
#include "fat.h"
#include "js8_dict.h"
#include "lang.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"

#undef LOG_TAG
#define LOG_TAG "js8"

#ifndef DICT_BYTES                      /* tests/test_js8_dict.c: a small file of its own */
#define DICT_BYTES JS8_DICT_BYTES
#define DICT_CRC   JS8_DICT_CRC
#endif
#define ROOM  ((DICT_BYTES + 511u) & ~511u)     /* read by whole sectors */
#define PARTS 8

static volatile int state;              /* enum js8_dict_state */
static volatile int lent;               /* part[] set (the js8 task), for the remote task */
static struct js8_dict_mem part[PARTS]; /* the file, one after the other */
static int parts;

/* the remote task's */
static struct fat_reader rd;
static uint32_t pos, crc;

/* up to @want bytes of @at..@at + @len, from its end if @tail, as a part:
 * whole sectors, 4-byte aligned (sd_read); how many */
static uint32_t take(uint8_t *at, uint32_t len, uint32_t want, int tail)
{
    uint32_t skip = -(uint32_t)(uintptr_t)at & 3u, n;

    if (len < skip + 512u || !want || parts == PARTS)
        return 0;
    n = (len - skip) & ~511u;
    if (n > want)
        n = want;
    if (tail)
        skip += (len - skip - n) & ~3u;
    part[parts].at = at + skip;
    part[parts++].len = n;
    return n;
}

uint32_t js8_dict_lend(const struct js8_dict_mem *m, int n, int big, uint32_t rx)
{
    uint32_t left = ROOM;

    if (lent || big < 0 || big >= n)
        return big >= 0 && big < n ? m[big].len : 0;
    for (int i = 0; i < n; i++)
        if (i != big)
            left -= take(m[i].at, m[i].len, left, 0);
    if (left && m[big].len >= rx && m[big].len - rx >= left + 4u)
        left -= take(m[big].at, m[big].len, left, 1);
    if (left) {
        parts = 0;
        state = JS8_DICT_ROOM;
        LOGW("no room for the JSC dictionary: %lu bytes short", (unsigned long)left);
        return m[big].len;
    }
    __asm__ volatile("" ::: "memory");  /* the parts before the word that they are there */
    lent = 1;
    for (int i = 0; i < parts; i++)
        if (part[i].at >= m[big].at && part[i].at < m[big].at + m[big].len)
            return (uint32_t)(part[i].at - m[big].at);
    return m[big].len;
}

static void over(int as, const char *why)
{
    if (as == JS8_DICT_OK)
        LOGI(JS8_DICT_FILE ": the JSC dictionary, %lu bytes", (unsigned long)DICT_BYTES);
    else if (as == JS8_DICT_NONE)
        LOGI("no " JS8_DICT_FILE ": JSC text not read");
    else
        LOGW(JS8_DICT_FILE ": %s: not used", why);
    state = as;
}

static void look(void)
{
    uint32_t cluster, size;
    int r;

    if (!ic705_dir) {
        over(JS8_DICT_NONE, 0);
        return;
    }
    r = fat_find_in(ic705_dir, JS8_DICT_FILE, 0, &cluster, &size);
    if (r == E_NOFILE) {
        over(JS8_DICT_NONE, 0);
    } else if (r) {
        over(JS8_DICT_CARD, error_name(r));
    } else if (size != DICT_BYTES) {
        over(JS8_DICT_BAD, "not the size of JS8Core's dictionary");
    } else {
        fat_reader_open(&rd, cluster, size);
        pos = crc = 0;
        state = JS8_DICT_LOADING;
    }
}

void js8_dict_poll(int hold)
{
    uint32_t o = pos, n;
    int i = 0, r;

    if (!lent || hold || (state != JS8_DICT_WAIT && state != JS8_DICT_LOADING))
        return;
    if (state == JS8_DICT_WAIT) {
        look();
        return;
    }
    while (o >= part[i].len)            /* pos < ROOM, the parts' sum */
        o -= part[i++].len;
    n = part[i].len - o;                /* whole sectors, as the parts are */
    if (n > JS8_DICT_CHUNK)
        n = JS8_DICT_CHUNK;
    if (n > DICT_BYTES - pos)
        n = DICT_BYTES - pos;           /* the last: its sector has room (ROOM) */
    if ((r = fat_read_at(&rd, pos, part[i].at + o, n))) {
        over(JS8_DICT_CARD, error_name(r));
        return;
    }
    crc = crc32_more(crc, part[i].at + o, n);
    pos += n;
    if (pos < DICT_BYTES)
        return;
    if (crc == DICT_CRC)
        over(JS8_DICT_OK, 0);
    else
        over(JS8_DICT_BAD, "its CRC is wrong (damaged, or another dictionary)");
}

int js8_dict_state(void)
{
    return state;
}

int js8_dict_ready(void)
{
    return state == JS8_DICT_OK;
}

void js8_dict_text(char *out, int size)
{
    int s = state;

    if (s == JS8_DICT_LOADING) {
        format(out, size, tr(STR_JS8_DICT_LOADING), (int)(pos / (DICT_BYTES / 100u + 1u)));
        return;
    }
    format(out, size, "%s",
           s == JS8_DICT_OK     ? tr(STR_JS8_DICT_LOADED)
           : s == JS8_DICT_WAIT ? tr(STR_JS8_DICT_WAIT)
           : s == JS8_DICT_BAD  ? tr(STR_JS8_DICT_BAD)
           : s == JS8_DICT_CARD ? tr(STR_JS8_DICT_CARD)
           : s == JS8_DICT_ROOM ? tr(STR_JS8_DICT_ROOM)
                                : tr(STR_JS8_DICT_NONE));
}

int js8_dict_read(void *ctx, uint32_t offset, uint8_t *buf, uint32_t len)
{
    (void)ctx;
    if (!js8_dict_ready() || offset > DICT_BYTES || len > DICT_BYTES - offset)
        return -1;
    for (int i = 0; len; i++) {
        uint32_t n;

        if (offset >= part[i].len) {
            offset -= part[i].len;
            continue;
        }
        n = part[i].len - offset < len ? part[i].len - offset : len;
        memcpy(buf, part[i].at + offset, n);
        buf += n;
        len -= n;
        offset = 0;
    }
    return 0;
}
