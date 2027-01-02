/* aprs_map_card.c: the street map read from a slow card by the remote task,
 * which must feed the watchdog every WATCHDOG_SECONDS (#252): no long gap
 * without a feed while the maps are looked through and drawn, no sector
 * read twice in a row, and a read that never ends is still caught. The
 * card is the tiled fixture map; every sector read takes READ_MS. */
#include <stdio.h>
#include <string.h>
#include "rtos.h"
#include "board.h"
/* lib.h names the C library's functions as this PC's <string.h> does, with
 * other types: only what the module needs from it */
#include <stdarg.h>
#define LIB_H
int format(char *out, int size, const char *fmt, ...);
#include "watchdog.h"

static uint32_t now_ms, fed_ms, gap_ms;     /* the test's clock */
static int reads, same_again;
static uint32_t last_off = ~0u;

#define ticks test_ticks
static uint32_t test_ticks(void) { return now_ms * (TICKS_PER_SEC / 1000); }

#include "../app/aprs_map.c"
#include "../app/aprs_map_card.c"
#undef ticks

#define READ_MS 40

static uint8_t data[65536] __attribute__((aligned(4)));
static uint32_t flen;

void watchdog_feed(void)
{
    if (now_ms - fed_ms > gap_ms)
        gap_ms = now_ms - fed_ms;
    fed_ms = now_ms;
}

void fat_reader_open(struct fat_reader *r, uint32_t cluster, uint32_t size) { r->first = cluster; r->size = size; last_off = ~0u; }
int fat_read_at(struct fat_reader *r, uint32_t offset, uint8_t *dest, uint32_t n)
{
    if (offset & 511 || offset > r->size || n > r->size - offset)
        return 1;                           /* as fs/fat.c: nothing past the file's end */
    reads++;
    same_again += offset == last_off;
    last_off = offset;
    now_ms += READ_MS;
    memset(dest, 0, n);
    if (offset < flen)
        memcpy(dest, data + offset, flen - offset < n ? flen - offset : n);
    return 0;
}
int sdp_each(int k, void (*fn)(const char *, uint32_t, int, void *), void *ctx)
{
    (void)k;
    fn("ONE.O7M", flen, 0, ctx);
    fn("TWO.O7M", flen, 0, ctx);
    fn("THREE.O7M", flen, 0, ctx);
    fn("FOUR.O7M", flen, 0, ctx);
    return 0;
}
int sdp_find(int k, const char *name, uint32_t *dir, uint32_t *cluster, uint32_t *size)
{
    (void)k; (void)name;
    *dir = 1; *cluster = 2; *size = flen;
    return 0;
}
void settings_read(size_t at, void *dst, size_t n) { (void)at; memset(dst, 0, n); }
void settings_update(int (*fn)(struct settings *s, void *arg), void *arg) { (void)fn; (void)arg; }
void log_write(enum log_level level, const char *tag, const char *fmt, ...) { (void)level; (void)tag; (void)fmt; }
void *page_mem_take(size_t n, const char *what) { (void)what; return pvPortMalloc(n); }

int main(void)
{
    FILE *f = fopen(APRS_MAP_FIXTURE, "rb");
    struct aprs_map_pic pic;
    uint8_t b[8];
    uint32_t t;

    CHECK(f != 0);
    if (!f)
        return check_done("test_aprs_map_card");
    flen = (uint32_t)fread(data, 1, sizeof data, f);
    fclose(f);

    aprs_map_card_open(404, 204);
    aprs_map_card_view(30030000, -40030000, 12);
    for (int i = 0; i < 4; i++) {           /* the block taken, the maps looked through, drawn */
        aprs_map_card_poll();
        watchdog_feed();                    /* the remote task's own, each round */
    }
    CHECK(aprs_map_card_take(&pic));
    CHECK(pic.r.has_map && !pic.r.damaged);
    printf("aprs_map_card: %d sector reads, %d of them the same again, longest without a feed %u ms\n",
           reads, same_again, (unsigned)gap_ms);
    CHECK(gap_ms <= 1000);
    CHECK_EQ(same_again, 0);

    /* the file's last bytes, which fill no whole sector */
    CHECK(flen % 512 != 0);
    CHECK_EQ(src_read(&st->meta[0], flen - 5, b, 5), 5);
    CHECK(!memcmp(b, data + flen - 5, 5));
    CHECK_EQ(src_read(&st->meta[0], flen - 5, b, 8), 5);
    CHECK_EQ(src_read(&st->meta[0], flen, b, 1), 0);

    /* a map that takes longer than APRS_MAP_ALIVE gets no more of the card:
     * the drawing ends by itself, before the watchdog would end it */
    aprs_map_card_view(30030000, -40030000, 24);
    aprs_map_card_poll();
    work_from = test_ticks();
    t = now_ms;
    gap_ms = 0;
    for (uint32_t off = 0; now_ms - t < 120000 && src_read(&st->meta[0], off % flen, b, 1); off += 512)
        ;
    CHECK(now_ms - t >= APRS_MAP_ALIVE * 1000 && now_ms - t < (APRS_MAP_ALIVE + 1) * 1000);
    CHECK(now_ms - fed_ms <= 1000 && gap_ms <= 1000);

    aprs_map_card_close();
    aprs_map_card_poll();
    CHECK_EQ(host_heap_blocks, 0);
    return check_done("test_aprs_map_card");
}
