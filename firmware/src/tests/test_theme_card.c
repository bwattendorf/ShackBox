/* theme_card.c on a FAT16 card image in RAM: \SHACKBOX\THEMES listed (only
 * NAME.THM files with good names, a name in both folders once, at most
 * THEME_CARD_NAMES); a theme read and taken into use; a file that is not
 * a theme, a missing one and no card refused with Classic staged; bad
 * lines and too little contrast reported; a save written whole as
 * THEME.TMP then renamed (none left over), replacing the old one, and
 * read back the same; the start's theme from the settings (built-in,
 * card, missing card file, a bad name, a byte out of range); the heap
 * given back after every job. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../ui/theme_set.c"
#include "../app/theme_card.c"

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint8_t got[8192] __attribute__((aligned(4)));
static uint32_t themes_dir;

int card_open(void)
{
    return ic705_dir ? 0 : E_NOCARD;
}

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f thm.img; mkfs.vfat -C -F 16 thm.img 16384 >/dev/null") || !(fp = fopen("thm.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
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
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_new_dir(SDP_THEMES, &themes_dir), 0);
}

static void put_file(uint32_t dir, const char *name, const char *text)
{
    static uint8_t b[8192] __attribute__((aligned(4)));
    uint32_t n = (uint32_t)strlen(text);

    memcpy(b, text, n);
    CHECK_EQ(fat_write(dir, name, b, n, 0x5D91, 0), 0);
}

/* @name in THEMES into got[], NUL-ended: its size, -1 none */
static int file(const char *name)
{
    uint32_t cl, size;

    if (fat_find_in(themes_dir, name, 0, &cl, &size))
        return -1;
    if (size >= sizeof got)
        return -2;
    CHECK_EQ(fat_load(cl, size, got, sizeof got), 0);
    got[size] = 0;
    return (int)size;
}

/* the job asked done by the remote task's turn */
static int run(void)
{
    CHECK_EQ(theme_card_state(), THEME_C_BUSY);
    theme_card_poll();
    CHECK_EQ(host_heap_blocks, 0);      /* nothing kept from the heap */
    return theme_card_state();
}

static int listed_has(const char *name)
{
    for (int i = 0; i < theme_card_count(); i++)
        if (!strcmp(theme_card_name(i), name))
            return 1;
    return 0;
}

static void test_names(void)
{
    CHECK(theme_name_ok("NIGHT2"));
    CHECK(theme_name_ok("A"));
    CHECK(theme_name_ok("MY_THM-1"));
    CHECK(!theme_name_ok(""));
    CHECK(!theme_name_ok("TOOLONGNM"));
    CHECK(!theme_name_ok("night"));     /* the card's 8.3 names are upper case */
    CHECK(!theme_name_ok("A.B"));
    CHECK(!theme_name_ok("A B"));
    CHECK(!theme_name_ok("..\\X"));
}

static void test_list(void)
{
    char n[16];

    make_card();
    theme_card_list();
    CHECK_EQ(run(), THEME_C_LISTED);
    CHECK_EQ(theme_card_count(), 0);
    put_file(themes_dir, "NIGHT2.THM", "text=#FFFFFF\n");
    put_file(themes_dir, "README.TXT", "not a theme\n");
    put_file(themes_dir, "BIG.THM", "");
    put_file(ic705_dir, "NIGHT2.THM", "text=#FFFFFF\n");     /* in the old place too: once */
    put_file(ic705_dir, "OLDONE.THM", "text=#FFFFFF\n");
    theme_card_list();
    CHECK_EQ(run(), THEME_C_LISTED);
    CHECK_EQ(theme_card_count(), 3);    /* NIGHT2, BIG, OLDONE */
    CHECK(listed_has("NIGHT2"));
    CHECK(listed_has("OLDONE"));
    CHECK(listed_has("BIG"));
    CHECK(!listed_has("README"));
    CHECK_STR(theme_card_name(99), "");
    CHECK_STR(theme_card_name(-1), "");
    /* more than the list holds: THEME_CARD_NAMES */
    for (int i = 0; i < THEME_CARD_NAMES + 5; i++) {
        format(n, sizeof n, "T%d.THM", i);
        put_file(themes_dir, n, "text=#FFFFFF\n");
    }
    theme_card_list();
    CHECK_EQ(run(), THEME_C_LISTED);
    CHECK_EQ(theme_card_count(), THEME_CARD_NAMES);
    /* no card */
    ic705_dir = 0;
    theme_card_list();
    CHECK_EQ(run(), THEME_C_NOCARD);
    CHECK_EQ(theme_card_count(), 0);
}

static void test_read(void)
{
    make_card();
    put_file(themes_dir, "MINE.THM", "# mine\r\ntext=#FFFFFF\r\nbackground=#000000\r\naccent=#00FF80\r\n"
                                "oops\r\nwaterfall=green\r\n");
    ui_theme_use(&ui_themes[UI_THEME_CLASSIC]);
    theme_card_read("MINE");
    CHECK_EQ(run(), THEME_C_READ);
    CHECK_EQ(theme_card_result()->set, 4);
    CHECK_EQ(theme_card_result()->bad, 1);
    CHECK_EQ(theme_card_result()->first_bad, 5);
    CHECK_EQ(ui_th[UIR_CYAN], 0x40CEEC);    /* not in use until taken (the GUI task) */
    CHECK_EQ(theme_card_take(), 1);
    CHECK_EQ(theme_card_state(), THEME_C_IDLE);
    CHECK_EQ(ui_th[UIR_CYAN], 0x00FF80);
    CHECK_EQ(ui_th[UIR_FG], 0xFFFFFF);
    CHECK_EQ(ui_th[UIR_RED], 0xF45048);     /* not named: Classic's */
    CHECK_EQ(ui_th_wf, UI_WF_GREEN);
    CHECK_EQ(theme_card_take(), 0);         /* once */

    /* too little contrast: the roles mended, said */
    put_file(themes_dir, "DIM.THM", "text=#202020\ntx=#300000\n");
    theme_card_read("DIM");
    CHECK_EQ(run(), THEME_C_READ);
    CHECK_EQ(theme_card_result()->fixed, UI_FIX_TEXT | UI_FIX_TX);
    CHECK_EQ(theme_card_take(), 1);
    CHECK_EQ(ui_th[UIR_FG], 0xECF0F5);
    CHECK_EQ(ui_th[UIR_RED], 0xF45048);

    /* not themes: nothing staged to take */
    put_file(themes_dir, "EMPTY.THM", "");
    put_file(themes_dir, "JUNK.THM", "\x01\x02\x00\x03 binary");
    put_file(themes_dir, "NOROLE.THM", "# only\nsparkle=#123456\n");
    {
        static const char *const bad[] = { "EMPTY", "JUNK", "NOROLE" };

        for (int i = 0; i < 3; i++) {
            theme_card_read(bad[i]);
            CHECK_EQ(run(), THEME_C_NOTTHEME);
            CHECK_EQ(theme_card_take(), 0);
        }
    }
    {   /* too big */
        static char big[UI_THM_MAX + 100];

        memset(big, '#', sizeof big - 1);
        big[sizeof big - 1] = 0;
        put_file(themes_dir, "HUGE.THM", big);
        theme_card_read("HUGE");
        CHECK_EQ(run(), THEME_C_NOTTHEME);
    }
    theme_card_read("NONE");
    CHECK_EQ(run(), THEME_C_NOFILE);
    theme_card_read("bad name");        /* not asked */
    CHECK_EQ(theme_card_state(), THEME_C_NOFILE);
    ic705_dir = 0;
    theme_card_read("MINE");
    CHECK_EQ(run(), THEME_C_NOCARD);
    CHECK_EQ(theme_card_take(), 0);
    ui_theme_use(&ui_themes[UI_THEME_CLASSIC]);
}

static void test_save(void)
{
    struct ui_theme t = ui_themes[UI_THEME_PHOSPHOR], back;
    struct ui_thm_result r;
    int n;

    make_card();
    theme_card_save("SAVED", &t);
    CHECK_EQ(run(), THEME_C_SAVED);
    CHECK_EQ(file(SDP_THEME_TMP), -1);  /* renamed, none left */
    n = file("SAVED.THM");
    CHECK(n > 0);
    CHECK_EQ(ui_thm_parse((const char *)got, n, &back, &r), 0);
    CHECK(!memcmp(&back, &t, sizeof t));
    /* again: replaced */
    t = ui_themes[UI_THEME_NIGHT];
    theme_card_save("SAVED", &t);
    CHECK_EQ(run(), THEME_C_SAVED);
    CHECK_EQ(file(SDP_THEME_TMP), -1);
    n = file("SAVED.THM");
    CHECK_EQ(ui_thm_parse((const char *)got, n, &back, &r), 0);
    CHECK(!memcmp(&back, &t, sizeof t));
    /* read back through the module */
    theme_card_read("SAVED");
    CHECK_EQ(run(), THEME_C_READ);
    CHECK_EQ(theme_card_take(), 1);
    CHECK_EQ(ui_th[UIR_FG], ui_themes[UI_THEME_NIGHT].c[UIR_FG]);
    ui_theme_use(&ui_themes[UI_THEME_CLASSIC]);
    /* a bad name: nothing asked, nothing taken from the heap */
    theme_card_save("no", &t);
    CHECK(theme_card_state() != THEME_C_BUSY);
    CHECK_EQ(host_heap_blocks, 0);
    /* no room in the heap: said, nothing written */
    host_heap_largest = 100;
    theme_card_save("NOROOM", &t);
    CHECK_EQ(theme_card_state(), THEME_C_NOMEM);
    host_heap_largest = (size_t)-1;
    CHECK_EQ(host_heap_blocks, 0);
    CHECK_EQ(file("NOROOM.THM"), -1);
    /* no card */
    ic705_dir = 0;
    theme_card_save("SAVED", &t);
    CHECK_EQ(run(), THEME_C_NOCARD);
}

static void test_start(void)
{
    struct settings s;

    make_card();
    memset(&s, 0, sizeof s);
    CHECK_EQ(theme_card_start(&s), 0);          /* Classic: nothing to do */
    CHECK_EQ(theme_card_take(), 0);
    s.theme = UI_THEME_NIGHT;
    CHECK_EQ(theme_card_start(&s), 1);
    CHECK_EQ(theme_card_take(), 1);
    CHECK_EQ(ui_th[UIR_FG], ui_themes[UI_THEME_NIGHT].c[UIR_FG]);
    s.theme = 99;                               /* not a theme: Classic, nothing staged */
    CHECK_EQ(theme_card_start(&s), 0);
    CHECK_EQ(theme_card_take(), 0);
    put_file(themes_dir, "MINE.THM", "text=#FFFF00\n");
    s.theme = UI_THEME_CARD;
    memcpy(s.theme_card, "MINE\0\0\0\0", 8);
    CHECK_EQ(theme_card_start(&s), 1);
    CHECK_EQ(theme_card_take(), 1);
    CHECK_EQ(ui_th[UIR_FG], 0xFFFF00);
    CHECK_EQ(host_heap_blocks, 0);
    memcpy(s.theme_card, "GONE\0\0\0\0", 8);    /* the file is not there */
    CHECK_EQ(theme_card_start(&s), 0);
    CHECK_EQ(theme_card_take(), 0);
    memcpy(s.theme_card, "MINEMINE", 8);        /* 8 characters, no NUL: fine, not there */
    CHECK_EQ(theme_card_start(&s), 0);
    memcpy(s.theme_card, "a/b\0\0\0\0\0", 8);   /* not a name */
    CHECK_EQ(theme_card_start(&s), 0);
    memset(s.theme_card, 0xFF, 8);
    CHECK_EQ(theme_card_start(&s), 0);
    ic705_dir = 0;                              /* no card */
    memcpy(s.theme_card, "MINE\0\0\0\0", 8);
    CHECK_EQ(theme_card_start(&s), 0);
    CHECK_EQ(host_heap_blocks, 0);
    ui_theme_use(&ui_themes[UI_THEME_CLASSIC]);
}

/* the example themes shipped in sim/card (docs/THEMES.md): each reads
 * as a theme and passes the contrast rules as written, so the radio never
 * mends one silently (SUNSET's tx #FF3040 was 4.41 : 1 on panel_top) */
static void test_examples(void)
{
    static const char *const names[] = { "SUNSET", "TILES" };
    static char text[UI_THM_MAX + 1];

    make_card();
    for (int i = 0; i < (int)(sizeof names / sizeof names[0]); i++) {
        char path[96];
        FILE *fp;
        size_t n;

        format(path, sizeof path, "../../../sim/card/IC-705/%s.THM", names[i]);
        fp = fopen(path, "rb");
        CHECK(fp != 0);
        if (!fp)
            continue;
        n = fread(text, 1, sizeof text - 1, fp);
        fclose(fp);
        text[n] = 0;
        CHECK(n > 0 && n < sizeof text - 1);
        format(path, sizeof path, "%s.THM", names[i]);
        put_file(themes_dir, path, text);
        theme_card_read(names[i]);
        CHECK_EQ(run(), THEME_C_READ);
        CHECK(theme_card_result()->set > 0);
        CHECK_EQ(theme_card_result()->fixed, 0);    /* nothing mended */
        CHECK_EQ(theme_card_take(), 1);
    }
    ui_theme_use(&ui_themes[UI_THEME_CLASSIC]);
}

int main(void)
{
    test_names();
    test_list();
    test_read();
    test_save();
    test_start();
    test_examples();
    return check_done("test_theme_card");
}
