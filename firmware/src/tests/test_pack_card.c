/* pack_card.c on a FAT16 card image: PACK.TXT in a pack folder read and
 * checked for a kind. A whole manifest of the kind wanted is used; a
 * missing file, an empty one, one too big, a bad manifest, and the wrong
 * kind each keep the built-in default with the reason given; no card
 * answers so; the heap is given back after every call (nothing kept). A
 * subfolder (one pack each, as \SHACKBOX\ICONS\<name>) is read the same. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/pack.c"
#include "../fs/pack_card.c"

static uint8_t image[16 << 20];

static uint32_t fonts_dir, icons_dir;

static void make_card(void)
{
    uint32_t sub;
    FILE *fp;

    if (system("rm -f pc.img; mkfs.vfat -C -F 16 pc.img 16384 >/dev/null") || !(fp = fopen("pc.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, SDP_D_FONTS, 0x5D91, 0, &fonts_dir), 0);
    CHECK_EQ(fat_mkdir(0, SDP_D_ICONS, 0x5D91, 0, &icons_dir), 0);
    CHECK_EQ(fat_mkdir(icons_dir, "ROOM", 0x5D91, 0, &sub), 0);
    (void)sub;
}

static void put(uint32_t dir, const char *name, const char *text)
{
    static uint8_t b[PACK_MAX + 64] __attribute__((aligned(4)));
    uint32_t n = (uint32_t)strlen(text);

    CHECK(n <= sizeof b);
    memcpy(b, text, n);
    CHECK_EQ(fat_write(dir, name, b, n, 0x5D91, 0), 0);
}

static const char fonts_pack[] =
    "# a UI font pack\n"
    "NAME=Big letters\n"
    "VERSION=1.0\n"
    "AUTHOR=Q0ABC\n"
    "LICENCE=CC-BY-4.0\n"
    "KIND=fonts\n";

static const char icons_pack[] =
    "NAME=Room look\nVERSION=2\nAUTHOR=Q0ABC\nLICENSE=CC0-1.0\nKIND=icons\n";

/* a call that keeps the heap balanced: blocks before == after */
static int read_at(uint32_t dir, enum pack_kind want, struct pack *p, char *why, int why_n)
{
    int before = host_heap_blocks, r = pack_card_read(dir, want, p, why, why_n);

    CHECK_EQ(host_heap_blocks, before);         /* nothing kept, whatever happened */
    return r;
}

/* the ROOM subfolder of ICONS, found again */
static uint32_t room_dir(void)
{
    uint32_t cl, size;

    CHECK_EQ(fat_find_in(icons_dir, "ROOM", 1, &cl, &size), 0);
    return cl;
}

int main(void)
{
    struct pack p;
    int r;
    char why[64];
    char big[PACK_MAX + 8];
    int bign = PACK_MAX + 1;                    /* one byte over the limit */

    make_card();

    /* no PACK.TXT yet: the default is kept */
    CHECK_EQ(read_at(fonts_dir, PACK_FONTS, &p, why, sizeof why), PACK_CARD_NONE);
    CHECK(!p.name[0]);
    CHECK(!strcmp(why, "no PACK.TXT"));

    /* a whole fonts manifest: used, and read */
    put(fonts_dir, SDP_PACK, fonts_pack);
    CHECK_EQ(read_at(fonts_dir, PACK_FONTS, &p, why, sizeof why), PACK_CARD_USE);
    CHECK(!strcmp(p.name, "Big letters"));
    CHECK(p.kind == PACK_FONTS);
    CHECK(!strcmp(why, "ok"));

    /* the same file, but the wrong kind wanted */
    CHECK_EQ(read_at(fonts_dir, PACK_ICONS, &p, why, sizeof why), PACK_CARD_WRONG);
    CHECK(!p.name[0]);

    /* a bad manifest (a key missing): kept */
    put(fonts_dir, SDP_PACK, "NAME=x\nVERSION=1\nKIND=fonts\n");
    CHECK_EQ(read_at(fonts_dir, PACK_FONTS, &p, why, sizeof why), PACK_CARD_BAD);
    CHECK(!p.name[0]);

    /* an empty PACK.TXT: kept, not a crash */
    put(fonts_dir, SDP_PACK, "");
    CHECK_EQ(read_at(fonts_dir, PACK_FONTS, &p, why, sizeof why), PACK_CARD_BAD);

    /* a KIND the parser does not know */
    put(fonts_dir, SDP_PACK, "NAME=x\nVERSION=1\nAUTHOR=Q0ABC\nLICENCE=MIT\nKIND=sounds\n");
    CHECK_EQ(read_at(fonts_dir, PACK_FONTS, &p, why, sizeof why), PACK_CARD_BAD);

    /* one byte over PACK_MAX: not read, kept */
    memset(big, '#', (size_t)bign);             /* comment bytes: parse would accept, but it is too big */
    big[bign] = 0;
    put(fonts_dir, SDP_PACK, big);
    CHECK_EQ(read_at(fonts_dir, PACK_FONTS, &p, why, sizeof why), PACK_CARD_BAD);

    /* an icon pack in a subfolder of ICONS */
    CHECK_EQ(read_at(room_dir(), PACK_ICONS, &p, why, sizeof why), PACK_CARD_NONE);
    put(room_dir(), SDP_PACK, icons_pack);
    CHECK_EQ(read_at(room_dir(), PACK_ICONS, &p, why, sizeof why), PACK_CARD_USE);
    CHECK(!strcmp(p.name, "Room look"));
    CHECK(p.kind == PACK_ICONS);

    /* the card gone while reading: the default is kept, not a crash
     * (E_CARD, so PACK_CARD_ERROR; a card the layer never opened would be
     * PACK_CARD_NOCARD). Either way the pack is not used. */
    host_card(0, 0);
    r = read_at(fonts_dir, PACK_FONTS, &p, why, sizeof why);
    CHECK(r == PACK_CARD_ERROR || r == PACK_CARD_NOCARD);
    CHECK(!p.name[0]);

    return check_done("test_pack_card");
}
