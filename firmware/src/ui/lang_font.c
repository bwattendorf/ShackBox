/* A translation's own letters: see lang_font.h */
#include "lib.h"
#include "lang_font.h"
#include "theme.h"

/* a face in its block: the font, its description, one sparse cmap, the
 * glyphs' entries (0 unused, as LVGL counts from 1), then the code points
 * (made offsets from the first) and the bitmaps */
struct lfont_mem {
    lv_font_t font;
    lv_font_fmt_txt_dsc_t dsc;
    lv_font_fmt_txt_cmap_t cmap;
    lv_font_fmt_txt_glyph_dsc_t glyph[];
};

_Static_assert(sizeof(lv_font_fmt_txt_glyph_dsc_t) == 8, "a glyph's entry: 8 bytes, as in the file");
_Static_assert(sizeof(struct lfont_mem) % 4 == 0, "the glyphs' entries 4-aligned");

/* the built-in text fonts, each with its size */
static lv_font_t *const ui_fonts[] = {
    &ui_font_semi_10, &ui_font_semi_12, &ui_font_semi_14,
    &ui_font_bold_16, &ui_font_bold_18, &ui_font_bold_28,
};
static const uint8_t ui_px[] = { 10, 12, 14, 16, 18, 28 };

static int attached;                    /* a fallback is set (lfont_attached) */

static uint32_t get16(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8;
}

static uint32_t get32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int bad(char *why, int why_n, const char *what)
{
    format(why, why_n, "%s", what);
    return -1;
}

/* the bytes of the cps' part: 2 a glyph, to a multiple of 4 */
static uint32_t cps_len(uint32_t glyphs)
{
    return (glyphs * 2 + 3) & ~3u;
}

int lfont_head(struct lfont_file *f, const uint8_t *data, uint32_t n, uint32_t size, char *why, int why_n)
{
    uint32_t at;
    int faces;

    memset(f, 0, sizeof *f);
    if (size > LFONT_MAX)
        return bad(why, why_n, "too big");
    if (n < 16 || size < 16)
        return bad(why, why_n, "too short for its header");
    if (memcmp(data, LFONT_MAGIC, 8))
        return bad(why, why_n, "not a ShackBox font (its first bytes)");
    if (get32(data + 8) != size)
        return bad(why, why_n, "its size is not the file's: cut short, or added to");
    faces = data[12];
    if (faces < 1 || faces > LFONT_FACES || data[13] || data[14] || data[15])
        return bad(why, why_n, "a bad count of sizes");
    if (n < LFONT_HEAD(faces) || size < LFONT_HEAD(faces))
        return bad(why, why_n, "too short for its header");
    at = LFONT_HEAD(faces);
    for (int i = 0; i < faces; i++) {
        const uint8_t *e = data + 16 + 16 * i;
        struct lfont_face *fc = &f->face[i];

        fc->px = e[0];
        fc->bpp = e[1];
        fc->line_height = e[2];
        fc->base_line = e[3];
        fc->glyphs = (uint16_t)get16(e + 4);
        fc->bitmap = get32(e + 8);
        if (fc->px < 6 || fc->px > 64 || (fc->bpp != 1 && fc->bpp != 2 && fc->bpp != 4 && fc->bpp != 8) ||
            !fc->line_height || fc->base_line > fc->line_height || get16(e + 6) || get32(e + 12))
            return bad(why, why_n, "a size's entry is bad");
        if (!fc->glyphs || fc->glyphs > LFONT_GLYPHS || fc->bitmap % 4 || fc->bitmap >= 1u << 20)
            return bad(why, why_n, "a size's glyphs or bitmap are out of bounds");
        fc->at = at;
        fc->len = fc->glyphs * 8u + cps_len(fc->glyphs) + fc->bitmap;
        if (fc->len > size - at)
            return bad(why, why_n, "shorter than its sizes say");
        at += fc->len;
        fc->mem = (uint32_t)sizeof(struct lfont_mem) + 8u + fc->len;
    }
    if (at != size)
        return bad(why, why_n, "longer than its sizes say");
    f->size = size;
    f->faces = faces;
    return 0;
}

static uint8_t *part(void *mem)
{
    return (uint8_t *)&((struct lfont_mem *)mem)->glyph[1];
}

void lfont_feed(const struct lfont_file *f, void *const mem[], uint32_t pos, const uint8_t *data, uint32_t n)
{
    for (int i = 0; i < f->faces; i++) {
        const struct lfont_face *fc = &f->face[i];
        uint32_t from = pos > fc->at ? pos : fc->at;
        uint32_t to = pos + n < fc->at + fc->len ? pos + n : fc->at + fc->len;

        if (from < to && mem[i])
            memcpy(part(mem[i]) + (from - fc->at), data + (from - pos), to - from);
    }
}

int lfont_make(const struct lfont_face *fc, void *mem, char *why, int why_n)
{
    struct lfont_mem *m = mem;
    uint8_t *p = part(mem);
    uint16_t *cps = (uint16_t *)(p + fc->glyphs * 8u);
    const uint8_t *bitmap = p + fc->glyphs * 8u + cps_len(fc->glyphs);
    uint32_t first = cps[0], box_max = fc->px * 2u;

    /* the code points: rising, printable, in the Basic Multilingual Plane
     * (one sparse cmap of 16-bit offsets holds them all) */
    for (uint32_t i = 0; i < fc->glyphs; i++)
        if (cps[i] < 0x20 || (i && cps[i] <= cps[i - 1]))
            return bad(why, why_n, "its characters are out of order");
    /* the glyphs' entries, made LVGL's in place: entry i of the file is
     * where glyph i + 1 goes, read whole before it is written */
    for (uint32_t i = 0; i < fc->glyphs; i++) {
        const uint8_t *e = p + i * 8u;
        uint32_t w = get32(e), index = w & 0xFFFFF, adv = w >> 20;
        uint8_t bw = e[4], bh = e[5];
        int8_t ox = (int8_t)e[6], oy = (int8_t)e[7];
        uint32_t bytes = (bw * bh * fc->bpp + 7u) / 8u;

        if (bw > box_max || bh > box_max || ox < -(int)box_max || ox > (int)box_max ||
            oy < -(int)box_max || oy > (int)box_max || adv > 16u * 4 * fc->px)
            return bad(why, why_n, "a glyph's box is out of bounds");
        if (index > fc->bitmap || bytes > fc->bitmap - index)
            return bad(why, why_n, "a glyph is outside the bitmap");
        m->glyph[i + 1] = (lv_font_fmt_txt_glyph_dsc_t){
            .bitmap_index = index, .adv_w = adv, .box_w = bw, .box_h = bh, .ofs_x = ox, .ofs_y = oy,
        };
    }
    m->glyph[0] = (lv_font_fmt_txt_glyph_dsc_t){ 0 };
    for (uint32_t i = 0; i < fc->glyphs; i++)
        cps[i] = (uint16_t)(cps[i] - first);
    m->cmap = (lv_font_fmt_txt_cmap_t){
        .range_start = first, .range_length = (uint16_t)(cps[fc->glyphs - 1] + 1), .glyph_id_start = 1,
        .unicode_list = cps, .glyph_id_ofs_list = NULL, .list_length = fc->glyphs,
        .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY,
    };
    m->dsc = (lv_font_fmt_txt_dsc_t){
        .glyph_bitmap = bitmap, .glyph_dsc = m->glyph, .cmaps = &m->cmap, .kern_dsc = NULL,
        .kern_scale = 0, .cmap_num = 1, .bpp = fc->bpp, .kern_classes = 0,
        .bitmap_format = LV_FONT_FMT_TXT_PLAIN,
    };
    m->font = (lv_font_t){
        .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt, .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,
        .line_height = fc->line_height, .base_line = fc->base_line, .subpx = LV_FONT_SUBPX_NONE,
        .underline_position = -1, .underline_thickness = 1, .dsc = &m->dsc, .fallback = NULL,
    };
    return 0;
}

void lfont_attach(void *const mem[], const struct lfont_file *f)
{
    for (unsigned u = 0; u < sizeof ui_fonts / sizeof ui_fonts[0]; u++) {
        int best = -1, small = -1;

        for (int i = 0; i < f->faces; i++) {
            uint8_t px = f->face[i].px;

            if (!mem[i])
                continue;
            if (px <= ui_px[u] && (best < 0 || px > f->face[best].px))
                best = i;
            if (small < 0 || px < f->face[small].px)
                small = i;
        }
        if (best < 0)
            best = small;
        if (best < 0)
            continue;
        __asm__ volatile("" ::: "memory");      /* the face whole before the gui task can see it */
        ui_fonts[u]->fallback = &((struct lfont_mem *)mem[best])->font;
        attached = 1;
    }
}

int lfont_attached(void)
{
    return attached;
}

void lfont_detach(void)
{
    for (unsigned u = 0; u < sizeof ui_fonts / sizeof ui_fonts[0]; u++)
        ui_fonts[u]->fallback = NULL;
    attached = 0;
}
