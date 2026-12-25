/* lang_card.c with Open705's fat.c on a FAT16 card image in RAM: no file
 * takes no memory; a file takes heap memory of just the size it needs and
 * keeps it; no memory, a bad file or a card error leaves English, nothing
 * kept, and one W line. A translation whose letters the built-in fonts
 * lack: used only with its font (LANG.FNT), read into a block a size and
 * attached; without it, or with a bad one, English and nothing kept. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "log.h"
#include "lang_font_host.h"
#include "theme.h"

/* the heap (heap_room.h), counted: blocks live, the last one's size; a
 * pvPortMalloc that fails (0) at call @fail_call; the card's reads fail
 * once the call @reads_fail_call has been made */
static int heap_live, heap_calls, fail_call, reads_fail_call, reads_fail;
static size_t heap_free = 512 * 1024, last_size;
static void *blocks[16];                /* the blocks live, to give back between cases */
static void *pvPortMalloc(size_t n)
{
    void *p;

    heap_calls++;
    if (heap_calls == reads_fail_call)
        reads_fail = 1;
    if (heap_calls == fail_call)
        return 0;
    heap_live++;
    last_size = n;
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
static size_t xPortGetFreeHeapSize(void)
{
    return heap_free;
}
static void vPortGetHeapStats(HeapStats_t *s)
{
    s->xAvailableHeapSpaceInBytes = s->xSizeOfLargestFreeBlockInBytes = xPortGetFreeHeapSize();
}

#include "../fs/fat.c"
#include "../ui/lang.c"
/* str_en_base.c, not str_en.c: this is lang_card.c as ShackBox's APP.BIN
 * runs it (the GUI links the base table; a card app links the whole one).
 * So lang_str_n is STR_N_BASE and the table LANG_MEM(0) asks for is the
 * base one, the one whose size the LANG_ARENA/8 check below is about. */
#include "../ui/lang/str_en_base.c"
#include "../app/lang_card.c"

/* the log: W lines counted */
static int warnings, infos;
void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    va_list ap;

    (void)tag;
    warnings += level == LOG_WARN;
    infos += level == LOG_INFO;
    host_text_clear();
    va_start(ap, fmt);
    vformat(host_text, sizeof host_text, fmt, ap);
    va_end(ap);
}

static uint8_t image[16 << 20];

int sd_read(uint32_t sector, uint32_t count, void *buffer)
{
    if (reads_fail || (sector + count) * 512 > sizeof image)
        return E_CARD;
    memcpy(buffer, image + sector * 512, count * 512);
    return 0;
}

static uint8_t zeros[64 * 512] __attribute__((aligned(4)));

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f lang_card.img; mkfs.vfat -C -F 16 lang_card.img 16384 >/dev/null") ||
        !(fp = fopen("lang_card.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    remove("lang_card.img");
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_write(0, "IC-705", zeros, 512 * v.spc, 0x5B87, 0), 0);
    for (uint32_t i = 0; i < v.root_sectors * 512; i += 32) {
        uint8_t *e = image + v.root_lba * 512 + i;

        if (!memcmp(e, "IC-705     ", 11)) {
            e[11] = 0x10;
            e[28] = e[29] = e[30] = e[31] = 0;
        }
    }
    cache_valid = 0;
    CHECK_EQ(fat_find_in(0, "IC-705", 1, &cluster, &size), 0);
    ic705_dir = cluster;
}

static uint8_t file[64 * 1024] __attribute__((aligned(4)));

static void put(const char *text)
{
    uint32_t n = (uint32_t)strlen(text);

    memcpy(file, text, n);
    fat_delete(ic705_dir, LANG_CARD_NAME);
    CHECK_EQ(fat_write(ic705_dir, LANG_CARD_NAME, file, n, 0x5B87, 0), 0);
}

/* the font file: @n bytes of @data as LANG.FNT, or none (@data 0) */
static uint8_t font[LFONT_MAX + 1024] __attribute__((aligned(4)));

static void put_font(const uint8_t *data, uint32_t n)
{
    fat_delete(ic705_dir, LANG_FONT_NAME);
    if (data)
        CHECK_EQ(fat_write(ic705_dir, LANG_FONT_NAME, data, n, 0x5B87, 0), 0);
}

/* a clean start: English, no font attached, the last translation's and
 * font's memory given back, the counts at 0 */
static void reset(void)
{
    lang_forget();
    lfont_detach();
    for (int i = 0; i < 16; i++)
        if (blocks[i])
            vPortFree(blocks[i]);
    heap_live = heap_calls = fail_call = reads_fail_call = reads_fail = 0;
    warnings = infos = 0;
    last_size = 0;
    heap_free = 512 * 1024;
}

static int load(void)
{
    reset();
    return lang_card_load();
}

static const char good[] = "# a test\nLANG_NAME=Test\nMENU_TILE_SET=SETTE\nNO_SUCH=x\n";

/* 日本語, 設定: letters the built-in fonts lack */
static const char ja[] = "LANG_NAME=\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\n"
                         "MENU_TILE_SET=\xe8\xa8\xad\xe5\xae\x9a\n";
static const struct lfont_spec ja_faces[] = {
    { 12, 5, { 0x5B9A, 0x65E5, 0x672C, 0x8A2D, 0x8A9E } },
    { 16, 5, { 0x5B9A, 0x65E5, 0x672C, 0x8A2D, 0x8A9E } },
};

/* English, nothing kept, no font attached, one W line saying @why */
static void english(const char *why)
{
    CHECK(!lang_active());
    CHECK_STR(tr(STR_MENU_TILE_SET), "SET");
    CHECK_EQ(heap_live, 0);
    CHECK(ui_font_semi_14.fallback == 0 && ui_font_bold_16.fallback == 0);
    CHECK_EQ(warnings, 1);
    CHECK(host_text_has(LANG_FONT_NAME));
    CHECK(host_text_has(why));
}

static void fonts(void)
{
    uint32_t n = lfont_build(font, ja_faces, 2);
    lv_font_glyph_dsc_t g;

    /* no font on the card: English */
    reset();                            /* the card readable again */
    put(ja);
    put_font(0, 0);
    CHECK_EQ(load(), 0);
    english("not on the card");

    /* its font: one block for the words, one a size; both attached */
    put_font(font, n);
    CHECK_EQ(load(), 1);
    CHECK(lang_active());
    CHECK_STR(tr(STR_MENU_TILE_SET), "\xe8\xa8\xad\xe5\xae\x9a");
    CHECK_EQ(heap_live, 3);
    CHECK_EQ(warnings, 0);
    CHECK_EQ(infos, 2);                 /* the font's line, the words' line */
    CHECK(ui_font_semi_12.fallback != 0 && ui_font_bold_16.fallback != 0);
    CHECK(ui_font_semi_12.fallback != ui_font_bold_16.fallback);
    CHECK(lv_font_get_glyph_dsc(&ui_font_semi_14, &g, 0x8A2D, 0));
    CHECK(g.resolved_font == ui_font_semi_12.fallback);
    CHECK(!lv_font_get_glyph_dsc(&ui_font_semi_14, &g, 0x4E00, 0));     /* in neither */

    /* a plain translation: no font read or taken, even a bad one there */
    memcpy(font, "JUNKJUNK", 8);
    put_font(font, n);
    put(good);
    CHECK_EQ(load(), 1);
    CHECK_EQ(heap_calls, 4);
    CHECK_EQ(heap_live, 1);
    CHECK(ui_font_semi_14.fallback == 0);

    /* a wrong magic, a font cut short, one too big: English */
    put(ja);
    CHECK_EQ(load(), 0);
    english("not a ShackBox font");
    n = lfont_build(font, ja_faces, 2);
    put_font(font, n - 100);
    CHECK_EQ(load(), 0);
    english("cut short");
    memset(font, 0x20, LFONT_MAX + 1);
    put_font(font, LFONT_MAX + 1);
    CHECK_EQ(load(), 0);
    english("at most");
    /* a bad glyph inside: read, refused, its memory given back */
    n = lfont_build(font, ja_faces, 2);
    font[LFONT_HEAD(2) + 4] = 200;      /* the first glyph's box */
    put_font(font, n);
    CHECK_EQ(load(), 0);
    english("box");

    /* no room for its second size: the first given back too */
    n = lfont_build(font, ja_faces, 2);
    put_font(font, n);
    reset();
    fail_call = 7;                      /* the line, the clusters, the buffer, the words, the
                                         * font's clusters, its first size, its second */
    CHECK_EQ(lang_card_load(), 0);
    CHECK_EQ(heap_calls, 7);
    english("no room in the heap");
    /* the card failing while the font is read: all given back */
    reset();
    reads_fail_call = 7;
    CHECK_EQ(lang_card_load(), 0);
    english("the card failed");
}

/* SET > Display > Language (lang_card_load_if, _state, _pick, _chosen):
 * English chosen reads nothing and takes nothing, but says whether a file
 * is there; chosen, the file is read as lang_card_load reads it; the row
 * cannot pick a language with no file */
static void chooser(void)
{
    CHECK_EQ(lang_card_chosen(LANG_SAVED_CARD), 1);
    CHECK_EQ(lang_card_chosen(0), 0);
    CHECK_EQ(lang_card_chosen(1), 0);
    CHECK_EQ(lang_card_chosen(0xA5), 0);
    CHECK_EQ(lang_card_pick(LANG_C_NONE, 1, 0), 0);                 /* no file: English stays */
    CHECK_EQ(lang_card_pick(LANG_C_OFF, 1, 0), LANG_SAVED_CARD);
    CHECK_EQ(lang_card_pick(LANG_C_BAD, 1, 0), LANG_SAVED_CARD);    /* a fixed file at the next start */
    CHECK_EQ(lang_card_pick(LANG_C_ON, 0, LANG_SAVED_CARD), 0);     /* English, always */
    CHECK_EQ(lang_card_pick(LANG_C_NONE, 0, LANG_SAVED_CARD), 0);

    make_card();                        /* no file */
    reset();
    CHECK_EQ(lang_card_load_if(0), 0);
    CHECK_EQ(lang_card_state(), LANG_C_NONE);
    reset();
    CHECK_EQ(lang_card_load_if(1), 0);
    CHECK_EQ(lang_card_state(), LANG_C_NONE);
    CHECK_EQ(heap_calls, 0);

    put(good);                          /* a file, English chosen: looked for, not read */
    reset();
    CHECK_EQ(lang_card_load_if(0), 0);
    CHECK_EQ(lang_card_state(), LANG_C_OFF);
    CHECK_EQ(heap_calls, 0);
    CHECK_EQ(warnings + infos, 0);
    CHECK(!lang_active());
    CHECK_STR(tr(STR_MENU_TILE_SET), "SET");

    reset();                            /* chosen: read and used */
    CHECK_EQ(lang_card_load_if(1), 1);
    CHECK_EQ(lang_card_state(), LANG_C_ON);
    CHECK_STR(tr(STR_MENU_TILE_SET), "SETTE");
    reset();
}

int main(void)
{
    chooser();
    /* no card open: nothing read, no memory, nothing said */
    ic705_dir = 0;
    CHECK_EQ(load(), 0);
    CHECK_EQ(heap_calls, 0);
    CHECK_EQ(warnings + infos, 0);

    /* no file: the same */
    make_card();
    CHECK_EQ(load(), 0);
    CHECK_EQ(heap_calls, 0);
    CHECK_EQ(warnings + infos, 0);
    CHECK_STR(tr(STR_MENU_TILE_SET), "SET");

    /* a file: one block kept, just the size its text needs */
    put(good);
    CHECK_EQ(load(), 1);
    CHECK_EQ(heap_live, 1);
    CHECK_EQ(last_size, LANG_MEM(sizeof "Test" + sizeof "SETTE"));
    CHECK(last_size < LANG_MEM(0) + 64);         /* the table and the few bytes of text: never the arena */
    CHECK(LANG_MEM(0) < LANG_ARENA / 8);        /* the table: a small part of what the static arena was */
    CHECK_STR(tr(STR_MENU_TILE_SET), "SETTE");
    CHECK_STR(tr(STR_LANG_NAME), "Test");
    CHECK_EQ(warnings, 1);              /* NO_SUCH: one line skipped, said once */
    CHECK_EQ(infos, 0);
    CHECK(host_text_has("1 lines skipped") && host_text_has("line 4:"));
    CHECK(lang_active());
    put("LANG_NAME=Test\nMENU_TILE_SET=SETTE\n");
    CHECK_EQ(load(), 1);
    CHECK_EQ(warnings, 0);
    CHECK_EQ(infos, 1);

    /* no memory for the translation: English, nothing kept, one W */
    put(good);
    reset();
    fail_call = 4;                      /* the line, the clusters, the buffer, then its memory */
    CHECK_EQ(lang_card_load(), 0);
    CHECK_EQ(heap_calls, 4);
    CHECK_EQ(heap_live, 0);
    CHECK_EQ(warnings, 1);
    CHECK(host_text_has("no room in the heap"));
    CHECK(!lang_active());
    CHECK_STR(tr(STR_MENU_TILE_SET), "SET");

    /* no room in the heap at all: English, nothing taken, one W */
    reset();
    heap_free = 16 * 1024;              /* under heap_room's margin */
    CHECK_EQ(lang_card_load(), 0);
    CHECK_EQ(heap_calls, 0);
    CHECK_EQ(warnings, 1);
    CHECK(!lang_active());

    /* a file it will not use: counted only, no memory for it */
    put("LANG_NAME=x\nNOPE=1\nNOPE2=2\n");
    CHECK_EQ(load(), 0);
    CHECK_EQ(heap_live, 0);
    CHECK_EQ(heap_calls, 3);            /* the reading's three, given back */
    CHECK_EQ(warnings, 1);
    CHECK(host_text_has("more bad lines"));
    CHECK(!lang_active());

    /* the card failing while it is read into its memory: that memory
     * given back, English, one W */
    put(good);
    reset();
    reads_fail_call = 4;
    CHECK_EQ(lang_card_load(), 0);
    CHECK_EQ(heap_calls, 4);
    CHECK_EQ(heap_live, 0);
    CHECK_EQ(warnings, 1);
    CHECK(host_text_has("the card failed"));
    CHECK(!lang_active());
    CHECK_STR(tr(STR_MENU_TILE_SET), "SET");

    fonts();
    reset();
    return check_done("test_lang_card");
}
