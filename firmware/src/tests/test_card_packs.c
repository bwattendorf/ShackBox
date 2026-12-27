/* card_packs.c on a FAT16 card image, with the real lfont machinery: a
 * whole \SHACKBOX\FONTS pack with a good UI.FNT makes the built-in fonts'
 * fallback (CPACK_ON); turned off by pad_j12[1], or with a language font
 * already attached, it is left alone; a bad pack, a missing UI.FNT and a
 * broken UI.FNT keep the built-in fonts (CPACK_BAD/NONE, nothing
 * attached); \SHACKBOX\ICONS's subfolders are checked and the valid icon
 * packs listed (bad ones skipped), none of it stopping the start; the
 * heap is given back on every path but the one that keeps the font. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include "host.h"
#include "log.h"
#include "lang_font_host.h"
#include "theme.h"

static char logbuf[256];
void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    va_list ap;
    (void)level; (void)tag;
    va_start(ap, fmt);
    vsnprintf(logbuf, sizeof logbuf, fmt, ap);
    va_end(ap);
    if (getenv("CP_DEBUG"))
        fprintf(stderr, "LOG: %s\n", logbuf);
}

/* the heap (heap_room.h), counted, with the blocks kept so they can be
 * given back between cases (the font that is attached is kept on purpose) */
static int heap_live, fail_call, heap_calls;
static size_t heap_free = 512 * 1024;
static void *blocks[16];
static void *pvPortMalloc(size_t n)
{
    void *p;

    if (++heap_calls == fail_call)
        return 0;
    heap_live++;
    p = malloc(n);
    for (int i = 0; i < 16; i++)
        if (!blocks[i]) {
            blocks[i] = p;
            break;
        }
    return p;
}
static void vPortFree(void *p)
{
    if (p)
        heap_live--;
    for (int i = 0; i < 16; i++)
        if (p && blocks[i] == p)
            blocks[i] = 0;
    free(p);
}
typedef struct {
    size_t xAvailableHeapSpaceInBytes, xSizeOfLargestFreeBlockInBytes;
} HeapStats_t;
static size_t xPortGetFreeHeapSize(void) { return heap_free; }
static void vPortGetHeapStats(HeapStats_t *s)
{
    s->xAvailableHeapSpaceInBytes = s->xSizeOfLargestFreeBlockInBytes = xPortGetFreeHeapSize();
}

#include "../fs/fat.c"
#include "../fs/pack.c"
#include "../fs/pack_card.c"
#include "../app/card_packs.c"

static uint8_t image[16 << 20];
static uint8_t fontbuf[LFONT_MAX + 1024] __attribute__((aligned(4)));

static uint32_t fonts_dir, icons_dir;

/* a small but whole UI.FNT (two sizes) */
static const struct lfont_spec faces[] = {
    { 12, 3, { 0x41, 0x42, 0x43 } },
    { 16, 3, { 0x41, 0x42, 0x43 } },
};

static void make_card(void)
{
    FILE *fp;

    if (system("rm -f cp.img; mkfs.vfat -C -F 16 cp.img 16384 >/dev/null") || !(fp = fopen("cp.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, SDP_D_FONTS, 0x5D91, 0, &fonts_dir), 0);
    CHECK_EQ(fat_mkdir(0, SDP_D_ICONS, 0x5D91, 0, &icons_dir), 0);
}

static void put(uint32_t dir, const char *name, const void *data, uint32_t n)
{
    CHECK_EQ(fat_write(dir, name, data, n, 0x5D91, 0), 0);
}

static void put_txt(uint32_t dir, const char *name, const char *text)
{
    put(dir, name, text, (uint32_t)strlen(text));
}

static void del(uint32_t dir, const char *name)
{
    fat_delete(dir, name);
}

static const char fonts_pack[] = "NAME=Big\nVERSION=1\nAUTHOR=Q0ABC\nLICENCE=MIT\nKIND=fonts\n";
static const char icons_pack[] = "NAME=Room\nVERSION=1\nAUTHOR=Q0ABC\nLICENCE=CC0-1.0\nKIND=icons\n";

static int font_on(void)                /* a built-in font now has a fallback */
{
    return ui_font_semi_12.fallback != 0 || ui_font_bold_16.fallback != 0;
}

static void reset(void)                 /* a clean start: fonts detached, blocks freed */
{
    lfont_detach();
    for (int i = 0; i < 16; i++)
        if (blocks[i]) {
            vPortFree(blocks[i]);
            blocks[i] = 0;
        }
    heap_live = heap_calls = fail_call = 0;
    heap_free = 512 * 1024;
}

int main(void)
{
    struct settings s;
    uint32_t fn, room, bad, empty, sub;
    uint32_t cl, size;

    make_card();
    fn = lfont_build(fontbuf, faces, 2);
    memset(&s, 0, sizeof s);

    /* a whole fonts pack with a good UI.FNT: the fallback is attached */
    reset();
    put_txt(fonts_dir, SDP_PACK, fonts_pack);
    put(fonts_dir, SDP_FONT_FILE, fontbuf, fn);
    card_packs_start(&s, fonts_dir, 0);
    CHECK_EQ(card_packs_fonts_state(), CPACK_ON);
    CHECK(font_on());
    CHECK(lfont_attached());

    /* turned off (pad_j12[1] != 0): nothing attached */
    reset();
    s.pad_j12[1] = 1;
    card_packs_start(&s, fonts_dir, 0);
    CHECK_EQ(card_packs_fonts_state(), CPACK_OFF);
    CHECK(!font_on());
    s.pad_j12[1] = 0;

    /* a language font already attached: the pack is left alone */
    reset();
    {
        struct lfont_file lf;
        void *mem[LFONT_FACES] = { 0 };
        CHECK_EQ(lfont_head(&lf, fontbuf, 512, fn, 0, 0), 0);
        for (int i = 0; i < lf.faces; i++)
            mem[i] = pvPortMalloc(lf.face[i].mem);
        lfont_feed(&lf, mem, 0, fontbuf, fn);
        for (int i = 0; i < lf.faces; i++)
            CHECK_EQ(lfont_make(&lf.face[i], mem[i], 0, 0), 0);
        lfont_attach(mem, &lf);         /* stands in for lang_card's font */
    }
    CHECK(lfont_attached());
    card_packs_start(&s, fonts_dir, 0);
    CHECK(card_packs_fonts_state() != CPACK_ON);        /* skipped */

    /* a valid pack but no UI.FNT: built-in kept, nothing attached */
    reset();
    del(fonts_dir, SDP_FONT_FILE);
    card_packs_start(&s, fonts_dir, 0);
    CHECK_EQ(card_packs_fonts_state(), CPACK_BAD);
    CHECK(!font_on());

    /* a broken UI.FNT (random bytes): built-in kept */
    reset();
    memset(fontbuf, 0xA5, 300);
    put(fonts_dir, SDP_FONT_FILE, fontbuf, 300);
    card_packs_start(&s, fonts_dir, 0);
    CHECK_EQ(card_packs_fonts_state(), CPACK_BAD);
    CHECK(!font_on());
    fn = lfont_build(fontbuf, faces, 2);        /* rebuild for later */

    /* a bad PACK.TXT (a key missing): built-in kept */
    reset();
    put_txt(fonts_dir, SDP_PACK, "NAME=x\nKIND=fonts\n");
    put(fonts_dir, SDP_FONT_FILE, fontbuf, fn);
    card_packs_start(&s, fonts_dir, 0);
    CHECK_EQ(card_packs_fonts_state(), CPACK_BAD);
    CHECK(!font_on());

    /* no FONTS folder at all (an old card): nothing happens, no crash */
    reset();
    card_packs_start(&s, 0, 0);
    CHECK_EQ(card_packs_fonts_state(), CPACK_NONE);

    /* icons: ROOM valid, BADP a bad manifest, EMPTY no PACK.TXT */
    reset();
    CHECK_EQ(fat_mkdir(icons_dir, "ROOM", 0x5D91, 0, &room), 0);
    CHECK_EQ(fat_mkdir(icons_dir, "BADP", 0x5D91, 0, &bad), 0);
    CHECK_EQ(fat_mkdir(icons_dir, "EMPTY", 0x5D91, 0, &empty), 0);
    (void)room; (void)bad; (void)empty;
    CHECK_EQ(fat_find_in(icons_dir, "ROOM", 1, &cl, &size), 0);
    put_txt(cl, SDP_PACK, icons_pack);
    CHECK_EQ(fat_find_in(icons_dir, "BADP", 1, &cl, &size), 0);
    put_txt(cl, SDP_PACK, "NOPE\n");
    CHECK_EQ(fat_find_in(icons_dir, "EMPTY", 1, &sub, &size), 0);
    (void)sub;
    card_packs_start(&s, 0, icons_dir);
    CHECK_EQ(card_packs_icons_found(), 1);
    CHECK(!strcmp(card_packs_icon_name(0), "ROOM"));
    CHECK_EQ(card_packs_icons_state(), CPACK_ON);
    CHECK(!strcmp(card_packs_icon_name(1), ""));        /* past the last */

    /* no ICONS folder: none found, no crash */
    reset();
    card_packs_start(&s, 0, 0);
    CHECK_EQ(card_packs_icons_found(), 0);

    reset();                            /* free the kept font, if any */
    return check_done("test_card_packs");
}
