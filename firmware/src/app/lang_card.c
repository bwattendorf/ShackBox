/* The card's translation file and its font: see lang_card.h */
#include "FreeRTOS.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "lang.h"
#include "lang_card.h"
#include "lang_font.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "sd.h"

#undef LOG_TAG
#define LOG_TAG "lang"

#define CHUNK 4                         /* sectors read at a time */

/* what a file's bytes are given to: @n bytes from offset @pos */
typedef void (*feed_fn)(void *ctx, uint32_t pos, const uint8_t *data, uint32_t n);

/* the file at @cluster, @size bytes, given to @fn in turn; 0, or -1 with
 * why in @why */
static int read_file(uint32_t cluster, uint32_t size, uint32_t *lba, int max, uint8_t *buf, feed_fn fn,
                     void *ctx, char *why, int why_n)
{
    uint32_t spc, s = 0, sectors = (size + 511) / 512;
    int k = fat_map(cluster, size, lba, max, &spc);

    if (k < 0 || (uint64_t)k * spc * 512 < size) {
        format(why, why_n, "not read (%s)", k < 0 ? error_name(k) : "short");
        return -1;
    }
    while (s < sectors) {
        uint32_t in = spc - s % spc, n = in < CHUNK ? in : CHUNK, bytes;
        int r;

        if (n > sectors - s)
            n = sectors - s;
        if ((r = sd_read(lba[s / spc] + s % spc, n, buf))) {
            format(why, why_n, "the card failed (%s)", error_name(r));
            return -1;
        }
        bytes = s * 512 + n * 512 <= size ? n * 512 : size - s * 512;
        fn(ctx, s * 512, buf, bytes);
        s += n;
    }
    return 0;
}

static void to_lang(void *ctx, uint32_t pos, const uint8_t *data, uint32_t n)
{
    (void)pos;
    lang_feed(ctx, data, n);
}

static int feed_file(struct lang_load *l, uint32_t cluster, uint32_t size, uint32_t *lba, int max,
                     uint8_t *buf, char *why, int why_n)
{
    return read_file(cluster, size, lba, max, buf, to_lang, l, why, why_n);
}

/* ------------------------------------------------------------ the font */

struct font_read {
    const struct lfont_file *f;
    void **mem;
    uint32_t got;                       /* bytes of the header in head[] */
    uint8_t head[LFONT_HEAD(LFONT_FACES)];
};

static void to_head(void *ctx, uint32_t pos, const uint8_t *data, uint32_t n)
{
    struct font_read *r = ctx;

    for (; n && pos < sizeof r->head; n--)
        r->head[pos++] = *data++;
    if (pos > r->got)
        r->got = pos;
}

static void to_font(void *ctx, uint32_t pos, const uint8_t *data, uint32_t n)
{
    struct font_read *r = ctx;

    lfont_feed(r->f, r->mem, pos, data, n);
}

/* The card's font (LANG_FONT_NAME, ui/lang_font.h), for a translation with
 * characters the built-in fonts lack: read into the heap, a block a size,
 * and made the built-in fonts' fallback, kept for good. 0, or -1: nothing
 * kept, why in @why. @buf: CHUNK sectors, borrowed. */
static int font_load(uint8_t *buf, char *why, int why_n)
{
    static struct lfont_file f;         /* (100 bytes, off the task's stack) */
    struct font_read r = { .f = &f };
    void *mem[LFONT_FACES] = { 0 };
    uint32_t cluster, size, *lba = 0, total = 0;
    int max, ok = -1;

    if (fat_find_in(ic705_dir, LANG_FONT_NAME, 0, &cluster, &size)) {
        format(why, why_n, "not on the card");
        return -1;
    }
    if (size > LFONT_MAX) {
        format(why, why_n, "%lu bytes (at most %d)", (unsigned long)size, LFONT_MAX);
        return -1;
    }
    max = (int)((size + 511) / 512) + 1;
    if (!heap_room((size_t)max * 4) || !(lba = pvPortMalloc((size_t)max * 4))) {
        format(why, why_n, "no room in the heap to read it");
        return -1;
    }
    /* the header: in the first sector (LFONT_HEAD(LFONT_FACES) bytes) */
    if (read_file(cluster, size < 512 ? size : 512, lba, max, buf, to_head, &r, why, why_n) ||
        lfont_head(&f, r.head, r.got, size, why, why_n))
        goto out;
    for (int i = 0; i < f.faces; i++) {
        if (!heap_room(f.face[i].mem) || !(mem[i] = pvPortMalloc(f.face[i].mem))) {
            format(why, why_n, "no room in the heap for its %d sizes", f.faces);
            goto out;
        }
        total += f.face[i].mem;
    }
    r.mem = mem;
    if (read_file(cluster, size, lba, max, buf, to_font, &r, why, why_n))
        goto out;
    for (int i = 0; i < f.faces; i++)
        if (lfont_make(&f.face[i], mem[i], why, why_n))
            goto out;
    lfont_attach(mem, &f);
    LOGI("%s: %d sizes, %d to %d px, %lu bytes", LANG_FONT_NAME, f.faces, f.face[0].px,
         f.face[f.faces - 1].px, (unsigned long)total);
    ok = 0;
out:
    if (ok)
        for (int i = 0; i < LFONT_FACES; i++)
            vPortFree(mem[i]);
    vPortFree(lba);
    return ok;
}

/* ------------------------------------------------------------ the words */

/* the file counted, then read into memory of the size it needs, taken
 * from the heap (kept for good if used): the strings used, or -1 (said
 * in the log). A translation with characters the built-in fonts lack has
 * its font read between the two; without it, English. */
static int read_in(struct lang_load *l, uint32_t cluster, uint32_t size, uint32_t *lba, int max, uint8_t *buf)
{
    char why[64] = "";
    uint32_t need;
    void *mem;
    int r = -1;

    if (lang_begin(l, 0, 0))
        return -1;                      /* in use already: never replaced */
    if (feed_file(l, cluster, size, lba, max, buf, why, sizeof why)) {
        LOGW(LANG_CARD_NAME ": %s: not used, English shown", why);
        return -1;
    }
    if (lang_end(l) < 0) {
        LOGW(LANG_CARD_NAME ": not used, English shown: %s", l->why);
        return -1;
    }
    need = LANG_MEM(l->used);
    if (!heap_room(need) || !(mem = pvPortMalloc(need))) {
        LOGW(LANG_CARD_NAME ": no room in the heap for its %lu bytes: not used, English shown",
             (unsigned long)need);
        return -1;
    }
    /* its letters before its words, so they never show as gaps. Once
     * attached the font is kept, even if the reading below fails (a card
     * error): the gui task may be drawing with it. */
    if (l->beyond && font_load(buf, why, sizeof why)) {
        LOGW(LANG_CARD_NAME ": its letters need " LANG_FONT_NAME ": %s: not used, English shown", why);
        vPortFree(mem);
        return -1;
    }
    why[0] = 0;
    if (lang_begin(l, mem, need) || feed_file(l, cluster, size, lba, max, buf, why, sizeof why) ||
        (r = lang_end(l)) < 0) {
        LOGW(LANG_CARD_NAME ": %s: not used, English shown", why[0] ? why : l->why);
        vPortFree(mem);
        return -1;
    }
    if (l->bad)
        LOGW(LANG_CARD_NAME ": %s, %d strings in %lu bytes; %d lines skipped (English for them), the first: %s",
             lang_str(STR_LANG_NAME), r, (unsigned long)need, l->bad, l->why);
    else
        LOGI(LANG_CARD_NAME ": %s, %d strings in %lu bytes", lang_str(STR_LANG_NAME), r, (unsigned long)need);
    return r;
}

static int state;                       /* LANG_C_*, this start's */

int lang_card_state(void)
{
    return state;
}

int lang_card_chosen(int saved)
{
    return saved == LANG_SAVED_CARD;
}

int lang_card_pick(int state_now, int card, int saved)
{
    if (!card)
        return 0;
    return state_now == LANG_C_NONE ? saved : LANG_SAVED_CARD;
}

int lang_card_load_if(int use)
{
    uint32_t cluster, size;

    if (use)
        return lang_card_load();
    state = ic705_dir && !fat_find_in(ic705_dir, LANG_CARD_NAME, 0, &cluster, &size) ? LANG_C_OFF : LANG_C_NONE;
    return 0;
}

int lang_card_load(void)
{
    uint32_t cluster, size, need;
    struct lang_load *l;
    uint32_t *lba;
    uint8_t *buf;
    int max, r = -1;

    state = LANG_C_NONE;
    if (!ic705_dir || fat_find_in(ic705_dir, LANG_CARD_NAME, 0, &cluster, &size))
        return 0;                       /* no file: English, nothing to say, nothing taken */
    state = LANG_C_BAD;                 /* until it is read and used */
    if (!size || size > LANG_CARD_MAX) {
        LOGW(LANG_CARD_NAME ": %lu bytes (at most %d): not used, English shown", (unsigned long)size,
             LANG_CARD_MAX);
        return 0;
    }
    max = (int)((size + 511) / 512) + 1;        /* clusters, at 512 bytes the least */
    need = sizeof *l + (uint32_t)max * 4 + CHUNK * 512 + 3 * 16;
    if (!heap_room(need)) {
        LOGW(LANG_CARD_NAME ": no room in the heap for %lu bytes to read it: not used, English shown",
             (unsigned long)need);
        return 0;
    }
    l = pvPortMalloc(sizeof *l);
    lba = pvPortMalloc((size_t)max * 4);
    buf = pvPortMalloc(CHUNK * 512);
    if (l && lba && buf)
        r = read_in(l, cluster, size, lba, max, buf);
    vPortFree(buf);
    vPortFree(lba);
    vPortFree(l);
    if (r > 0)
        state = LANG_C_ON;
    return r > 0;
}
