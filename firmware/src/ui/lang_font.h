/* A translation's own letters (docs/LANGUAGES.md, Fonts): the card's font
 * file, \IC-705\LANG.FNT, made by tools/lang_font.py with only the
 * characters a translation uses. The built-in fonts (ui/fonts) have
 * printable ASCII and a few signs; each of the six text fonts gets the
 * file's face of the nearest size as its LVGL fallback, so Latin text
 * keeps its look and the rest comes from the file. Loaded only with a
 * translation that needs it (app/lang_card.c), into heap memory, a block a
 * face, kept for good; none at all otherwise.
 *
 * The file, little-endian:
 *
 *   0   "SBXFONT1"            magic
 *   8   u32 size              the file's bytes
 *   12  u8 faces, 0, 0, 0     1 .. LFONT_FACES
 *   16  a face's entry each, 16 bytes:
 *         u8 px               the size it is for (6 .. 64)
 *         u8 bpp              bits a pixel: 1, 2, 4 or 8
 *         u8 line_height, u8 base_line   (base_line <= line_height)
 *         u16 glyphs, u16 0   1 .. LFONT_GLYPHS
 *         u32 bitmap          its bitmaps' bytes, a multiple of 4
 *         u32 0
 *   then each face's part, in turn:
 *         glyphs x 8 bytes    u32: bitmap index (bits 0-19), advance in
 *                             1/16 px (bits 20-31); u8 box_w, u8 box_h,
 *                             s8 ofs_x, s8 ofs_y (LVGL's glyph_dsc)
 *         glyphs x u16        their code points, rising, 0x20 .. 0xFFFF;
 *                             0 after them to a multiple of 4 bytes
 *         bitmap bytes        a glyph's box row by row, no row padding
 *                             (LV_FONT_FMT_TXT_PLAIN)
 *
 * A face's part is read straight into its block, where the glyphs' entries
 * become LVGL's in place; nothing is copied twice. lfont_make() checks
 * every entry before LVGL sees it: a glyph outside the bitmap, a box too
 * big, code points out of order, a wrong size: not used. */
#ifndef LANG_FONT_H
#define LANG_FONT_H

#include <stdint.h>

#define LFONT_MAGIC    "SBXFONT1"
#define LFONT_FACES    4                /* faces a file may have */
#define LFONT_HEAD(n)  (16u + 16u * (n))  /* the header with @n faces' entries */
#define LFONT_GLYPHS   8000             /* a face's glyphs at most */
#define LFONT_MAX      (512 * 1024)     /* a file's bytes at most */

struct lfont_face {
    uint8_t px, bpp, line_height, base_line;
    uint16_t glyphs;
    uint32_t bitmap;                    /* bytes */
    uint32_t at, len;                   /* its part in the file */
    uint32_t mem;                       /* the memory it takes (lfont_make) */
};

struct lfont_file {
    uint32_t size;
    int faces;
    struct lfont_face face[LFONT_FACES];
};

/* the header, the first @n bytes of a file of @size bytes, read into @f:
 * 0, or -1 with why in @why (the file is not used) */
int lfont_head(struct lfont_file *f, const uint8_t *data, uint32_t n, uint32_t size, char *why, int why_n);
/* @n bytes of the file from offset @pos, put into the faces' memory
 * (@mem[i], face i's lfont_face.mem bytes); the header's bytes are passed
 * over. Pieces of any size, in any order. */
void lfont_feed(const struct lfont_file *f, void *const mem[], uint32_t pos, const uint8_t *data, uint32_t n);
/* face @fc in @mem, its part fed in, made an LVGL font in place (the
 * lv_font_t at the start of @mem): 0, or -1 with why in @why, and @mem
 * then is not a font */
int lfont_make(const struct lfont_face *fc, void *mem, char *why, int why_n);
/* the faces of @f made (the lv_font_t at the start of each @mem[i]) the
 * fallback of the built-in text fonts: each gets the face with the largest
 * px not above its own size, else the smallest. Once, at start, before
 * the translation is used. */
void lfont_attach(void *const mem[], const struct lfont_file *f);
/* 1 once a fallback has been attached (lfont_attach): the card font pack
 * (app/card_packs.c) does not attach over a translation's own font */
int lfont_attached(void);
/* tests: the built-in fonts' fallbacks taken away */
void lfont_detach(void);

#endif
