/* Load the font and icon packs from the card at start: see card_packs.h */
#undef LOG_TAG
#define LOG_TAG "pack"
#include "FreeRTOS.h"
#include "card_packs.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "lang_font.h"
#include "lib.h"
#include "log.h"
#include "pack.h"
#include "pack_card.h"
#include "sd_paths.h"

#define FCHUNK 4                        /* sectors read at a time (2 KB) */

static int fonts_state = CPACK_NONE;
static int icons_state = CPACK_NONE;

static char icon_name[CPACK_ICONS_MAX][CPACK_NAME_MAX + 1];
static int icon_n;

int card_packs_fonts_state(void) { return fonts_state; }
int card_packs_icons_state(void) { return icons_state; }
int card_packs_icons_found(void) { return icon_n; }

const char *card_packs_icon_name(int i)
{
    return (i >= 0 && i < icon_n) ? icon_name[i] : "";
}

/* ------------------------------------------------------------ the font */

/* UI.FNT in @dir made the built-in fonts' fallback (kept for good): 0, or
 * -1 with why in @why (nothing kept). @buf: FCHUNK sectors, borrowed. */
static int ui_font_load(uint32_t dir, uint8_t *buf, char *why, int why_n)
{
    static struct lfont_file f;         /* ~100 bytes, off the task's stack */
    void *mem[LFONT_FACES] = { 0 };
    struct fat_reader rd;
    uint32_t cluster, size, head_n;
    int r, ok = -1;

    if (fat_find_in(dir, SDP_FONT_FILE, 0, &cluster, &size)) {
        format(why, why_n, "no " SDP_FONT_FILE);
        return -1;
    }
    if (!size || size > LFONT_MAX) {
        format(why, why_n, "%lu bytes (at most %d)", (unsigned long)size, LFONT_MAX);
        return -1;
    }
    fat_reader_open(&rd, cluster, size);
    head_n = size < 512 ? size : 512;   /* fat_read_at rounds up to a sector in buf */
    if ((r = fat_read_at(&rd, 0, buf, head_n))) {
        format(why, why_n, "the card failed (%s)", error_name(r));
        return -1;
    }
    if (lfont_head(&f, buf, head_n, size, why, why_n))
        return -1;
    for (int i = 0; i < f.faces; i++) {
        if (!heap_room(f.face[i].mem) || !(mem[i] = pvPortMalloc(f.face[i].mem))) {
            format(why, why_n, "no heap for its %d sizes", f.faces);
            goto out;
        }
    }
    for (uint32_t off = 0; off < size; off += FCHUNK * 512) {
        uint32_t left = size - off;
        uint32_t valid = left < FCHUNK * 512 ? left : FCHUNK * 512;

        if ((r = fat_read_at(&rd, off, buf, valid))) {      /* exact bytes; rounded up in buf */
            format(why, why_n, "the card failed (%s)", error_name(r));
            goto out;
        }
        lfont_feed(&f, mem, off, buf, valid);
    }
    for (int i = 0; i < f.faces; i++)
        if (lfont_make(&f.face[i], mem[i], why, why_n))
            goto out;
    lfont_attach(mem, &f);              /* kept: the gui task may draw with it */
    LOGI(SDP_FONT_FILE ": %d sizes, %d to %d px", f.faces, f.face[0].px, f.face[f.faces - 1].px);
    ok = 0;
out:
    if (ok)
        for (int i = 0; i < LFONT_FACES; i++)
            vPortFree(mem[i]);
    return ok;
}

static void fonts_start(const struct settings *s, uint32_t dir)
{
    struct pack p;
    char why[48];
    uint8_t *buf;
    int r;

    if (!dir)                           /* no \SHACKBOX\FONTS (an old card) */
        return;
    if (s->pad_j12[1]) {                /* turned off: built-in only */
        fonts_state = CPACK_OFF;
        return;
    }
    if (lfont_attached()) {             /* a translation's own font wins */
        LOGI("FONTS pack skipped: a language font is in use");
        return;
    }
    r = pack_card_read(dir, PACK_FONTS, &p, why, sizeof why);
    if (r == PACK_CARD_NONE || r == PACK_CARD_NOCARD)
        return;                         /* no pack: built-in, nothing to say */
    if (r != PACK_CARD_USE) {
        LOGW("FONTS pack: %s; built-in", why);
        fonts_state = CPACK_BAD;
        return;
    }
    if (!heap_room(FCHUNK * 512) || !(buf = pvPortMalloc(FCHUNK * 512))) {
        LOGW("FONTS pack \"%s\": no heap to read it; built-in", p.name);
        fonts_state = CPACK_BAD;
        return;
    }
    if (ui_font_load(dir, buf, why, sizeof why)) {
        LOGW("FONTS pack \"%s\": %s; built-in", p.name, why);
        fonts_state = CPACK_BAD;
    } else {
        LOGI("FONTS pack \"%s\" in use", p.name);
        fonts_state = CPACK_ON;
    }
    vPortFree(buf);
}

/* ------------------------------------------------------------ the icons */

struct scan {
    char name[CPACK_ICONS_MAX][CPACK_NAME_MAX + 1];
    int n;                              /* subfolders collected (capped) */
    int over;                           /* more than fit */
};

static void collect(const char *name, uint32_t size, int is_dir, void *ctx)
{
    struct scan *sc = ctx;
    int k = 0;

    (void)size;
    if (!is_dir || name[0] == '.')
        return;
    if (sc->n >= CPACK_ICONS_MAX) {
        sc->over = 1;
        return;
    }
    for (; name[k] && k < CPACK_NAME_MAX; k++)
        sc->name[sc->n][k] = name[k];
    sc->name[sc->n][k] = 0;
    sc->n++;
}

static void icons_start(uint32_t dir)
{
    static struct scan sc;              /* ~110 bytes, off the stack */
    int r;

    icon_n = 0;
    if (!dir)                           /* no \SHACKBOX\ICONS (an old card) */
        return;
    sc.n = sc.over = 0;
    if (fat_dir(dir, collect, &sc) == E_NOCARD)
        return;
    for (int i = 0; i < sc.n; i++) {
        uint32_t cluster, size;
        struct pack p;
        char why[48];

        if (fat_find_in(dir, sc.name[i], 1, &cluster, &size))
            continue;
        r = pack_card_read(cluster, PACK_ICONS, &p, why, sizeof why);
        if (r == PACK_CARD_USE) {
            format(icon_name[icon_n], sizeof icon_name[icon_n], "%s", sc.name[i]);
            icon_n++;
        } else if (r != PACK_CARD_NONE) {
            LOGW("ICONS\\%s: %s; skipped", sc.name[i], why);
        }
    }
    if (icon_n) {
        LOGI("ICONS: %d pack%s found (not drawn yet)", icon_n, icon_n == 1 ? "" : "s");
        icons_state = CPACK_ON;
    }
    if (sc.over)
        LOGW("ICONS: more than %d folders; the rest not checked", CPACK_ICONS_MAX);
}

void card_packs_start(const struct settings *s, uint32_t fonts, uint32_t icons)
{
    fonts_state = icons_state = CPACK_NONE;
    icon_n = 0;
    fonts_start(s, fonts);
    icons_start(icons);
}
