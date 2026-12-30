/* CODEPLUG.BIN on the card: see cp_card.h */
#define LOG_TAG "codeplug"
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "cp_card.h"

#define BLOCK 512

/* the reader's buffers, its own (.bss, about 1.3 KB): nothing taken from
 * the heap, at a lookup or at all */
static struct cp_work {
    uint8_t block[BLOCK] __attribute__((aligned(4)));   /* sd_read's */
    uint32_t marks[CP_CARD_MARKS];      /* the cluster at index k * step */
    uint8_t mem[CP_CARD_MEM];           /* the reader (sbx_cp_open) while one is open */
} work;
static struct cp_work *w;               /* &work while there is a file; 0 none */
static int open_;                       /* w->mem holds an open reader */

/* the file as last looked at */
static uint32_t f_cluster, f_size, f_stamp, f_crc, f_blocks;
static struct fat_reader rd;
static uint32_t n_marks, step, cluster_bytes;

/* the last check's file and outcome: that file is not checked again */
static uint32_t ok_cluster, ok_size, ok_stamp, ok_crc;
static int ok_state;                    /* CPC_READY or CPC_BAD (why ok_why); 0 none */
static int ok_why;

static volatile int state = CPC_NONE, why;
static volatile uint32_t at;            /* CPC_CHECKING: the next block */
static uint32_t crc;
static volatile uint32_t counts[SBX_CP_S_NEAR + 1];
static TickType_t looked;
static int looked_once;
static uint32_t reads, checks;
static volatile uint32_t gen;

static uint32_t cp_le32(const uint8_t *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

/* block @n of the file into @buf (the reader's, or block[]): 1, or 0 past
 * the end or on a card error. From the kept place at or before it in the
 * chain when that is nearer than where the reader is; a place passed in
 * order is kept. */
static int cp_read(void *ctx, uint32_t n, uint8_t *buf)
{
    uint32_t want, k;

    (void)ctx;
    if (!w || n >= f_blocks || !step)
        return 0;
    want = n * BLOCK / cluster_bytes;
    k = want / step;
    if (k >= n_marks)
        k = n_marks - 1;
    if (rd.index > want || rd.index < k * step) {
        rd.cluster = w->marks[k];
        rd.index = k * step;
    }
    if (fat_read_at(&rd, n * BLOCK, w->block, BLOCK))
        return 0;
    if (rd.index % step == 0 && rd.index / step == n_marks && n_marks < CP_CARD_MARKS)
        w->marks[n_marks++] = rd.cluster;
    reads++;
    if (buf != w->block)
        memcpy(buf, w->block, BLOCK);
    return 1;
}

static void close_reader(void)
{
    if (open_)
        sbx_cp_done(w->mem);
    open_ = 0;
    for (int s = 0; s <= SBX_CP_S_NEAR; s++)
        counts[s] = 0;
}

static void cp_ready(void)
{
    for (int s = 0; s <= SBX_CP_S_NEAR; s++)
        counts[s] = sbx_cp_count(w->mem, (uint32_t)s);
    gen++;
    state = CPC_READY;
    why = 0;
    LOGI("%s: %lu channels, %lu stations", CODEPLUG_FILE, (unsigned long)counts[SBX_CP_S_CHANNELS],
         (unsigned long)counts[SBX_CP_S_PEOPLE]);
}

/* refused for @w; a card error is not kept, so the file is tried again */
static void refuse(int w)
{
    close_reader();
    state = CPC_BAD;
    why = w;
    if (w == SBX_CP_BAD_READ)
        f_cluster = f_size = f_stamp = 0;
    LOGW("%s: %s", CODEPLUG_FILE, sbx_cp_bad_text(w));
}

static void keep_outcome(int s, int w)
{
    ok_cluster = f_cluster;
    ok_size = f_size;
    ok_stamp = f_stamp;
    ok_crc = f_crc;
    ok_state = s;
    ok_why = w;
}

/* the file now: a new or changed one opened (the header and table), its
 * check begun unless that file was checked before */
static void look(void)
{
    uint32_t dir, c, s, t, clusters;
    int r, sized;

    if (!ic705_dir)
        card_open();
    r = ic705_dir ? sdp_new_dir(SDP_CONFIG, &dir) : E_NOCARD;
    if (!r)
        r = fat_find_stamp(dir, CODEPLUG_FILE, 0, &c, &s, &t);
    if (r) {
        close_reader();
        w = 0;                          /* no file */
        f_cluster = f_size = f_stamp = 0;
        if (r == E_NOFILE || r == E_NOCARD) {
            state = CPC_NONE;
            why = 0;
        } else {
            state = CPC_BAD;            /* the folder could not be read */
            why = SBX_CP_BAD_READ;
        }
        return;
    }
    if (c == f_cluster && s == f_size && t == f_stamp && state != CPC_NONE)
        return;                         /* as it was */
    close_reader();
    w = &work;
    f_cluster = c;
    f_size = s;
    f_stamp = t;
    f_blocks = s / BLOCK;
    fat_size(&clusters, &cluster_bytes);
    if (!cluster_bytes)
        cluster_bytes = BLOCK;
    clusters = (s + cluster_bytes - 1) / cluster_bytes;
    step = (clusters + CP_CARD_MARKS - 1) / CP_CARD_MARKS;
    if (!step)
        step = 1;
    fat_reader_open(&rd, c, s);
    w->marks[0] = c;
    n_marks = 1;
    if (!cp_read(0, 0, w->block)) {
        refuse(SBX_CP_BAD_READ);
        return;
    }
    f_crc = cp_le32(w->block + 12);
    /* a code plug whose header's blocks are not the file's: damaged
     * (sizes), whether the reader stops at the end (a read past it) or not */
    sized = !memcmp(w->block, "SBCP", 4) && (s % BLOCK || cp_le32(w->block + 8) != f_blocks);
    r = sbx_cp_open(w->mem, sizeof w->mem, cp_read, 0);
    open_ = r == 0;
    if ((r == 0 || r == SBX_CP_BAD_READ) && sized)
        r = SBX_CP_BAD_GEOMETRY;
    if (r) {
        refuse(r > 0 ? r : SBX_CP_BAD_GEOMETRY);
        return;
    }
    if (ok_state && ok_cluster == c && ok_size == s && ok_stamp == t && ok_crc == f_crc) {
        if (ok_state == CPC_READY)
            cp_ready();
        else
            refuse(ok_why);
        return;
    }
    at = 0;
    crc = 0;
    state = CPC_CHECKING;
}

/* a part of the CRC check (docs/CODEPLUG.md: IEEE, over the whole file
 * with its own field zero) */
static void check_some(void)
{
    for (int i = 0; i < CP_CARD_CHECK_BLOCKS && at < f_blocks; i++, at++) {
        if (!cp_read(0, at, w->block)) {
            refuse(SBX_CP_BAD_READ);
            return;
        }
        if (at == 0)
            memset(w->block + 12, 0, 4);
        crc = crc32_more(crc, w->block, BLOCK);
    }
    if (at < f_blocks)
        return;
    checks++;
    if (crc != f_crc) {
        keep_outcome(CPC_BAD, SBX_CP_BAD_CRC);
        refuse(SBX_CP_BAD_CRC);
        return;
    }
    keep_outcome(CPC_READY, 0);
    cp_ready();
}

void cp_card_rescan(void)
{
    close_reader();                     /* its clusters are free now */
    w = 0;
    f_cluster = f_size = f_stamp = 0;
    state = CPC_NONE;
    why = 0;
    looked_once = 0;
}

void cp_card_poll(void)
{
    TickType_t now = xTaskGetTickCount();

    if (state == CPC_CHECKING) {
        check_some();
        return;
    }
    if (looked_once && now - looked < pdMS_TO_TICKS(CP_CARD_LOOK_MS))
        return;
    looked = now;
    looked_once = 1;
    look();
}

int cp_card_state(void)
{
    return state;
}

int cp_card_why(void)
{
    return state == CPC_BAD ? why : 0;
}

const char *cp_card_why_text(void)
{
    return state == CPC_BAD ? sbx_cp_bad_text(why) : "";
}

int cp_card_percent(void)
{
    uint32_t n = f_blocks;

    return state != CPC_CHECKING || !n ? 100 : (int)((uint64_t)at * 100 / n);
}

uint32_t cp_card_count(int s)
{
    return state == CPC_READY && s >= 0 && s <= SBX_CP_S_NEAR ? counts[s] : 0;
}

uint32_t cp_card_gen(void)
{
    return gen;
}

void *cp_card_reader(void)
{
    return state == CPC_READY && open_ ? w->mem : 0;
}

void cp_card_report(void)
{
    static const char *const names[] = { "none", "checking", "ready", "refused" };

    say("%s: %s", CODEPLUG_FILE, names[state & 3]);
    if (state == CPC_BAD)
        say(" (%s)", sbx_cp_bad_text(why));
    if (state == CPC_CHECKING)
        say(" (%d%%)", cp_card_percent());
    if (state == CPC_READY)
        say(", %lu channels, %lu zones, %lu stations, %lu sites", (unsigned long)counts[SBX_CP_S_CHANNELS],
            (unsigned long)counts[SBX_CP_S_ZONES], (unsigned long)counts[SBX_CP_S_PEOPLE],
            (unsigned long)counts[SBX_CP_S_SITES]);
    say("\nblocks read %lu, checks %lu\n", (unsigned long)reads, (unsigned long)checks);
}
