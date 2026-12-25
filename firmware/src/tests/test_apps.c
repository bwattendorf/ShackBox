/* apps: MENU > DIGITAL > APPS's card side (app/apps.c) on a pretend card:
 * the folder listed, each app checked whole (its header, its app block,
 * the CRC of every byte read in parts), the refused ones with why; START
 * checks again and writes the hand-over before it goes (and wipes it and
 * says why if it cannot go); the way back: the hand-over taken once at
 * the start, then gone. */
#include "host.h"
#include <stdio.h>
#include "board.h"
#include "errors.h"
#include "lib.h"
#include "fat.h"
#include "apps.h"

/* @t has @part in it */
static int has(const char *t, const char *part)
{
    for (; t && *t; t++) {
        int i = 0;

        while (part[i] && t[i] == part[i])
            i++;
        if (!part[i])
            return 1;
    }
    return 0;
}

static struct handover fake_ram;        /* RAM_HANDOVER, on the radio */
#undef HANDOVER
#define HANDOVER (&fake_ram)

/* ---- the pretend card: \IC-705 is cluster 2, its APPS folder 3 */
#define FILES 6
#define BIG   (512 + 10000)
static struct {
    const char *name;
    uint8_t data[BIG];
    uint32_t size;
    int is_dir;
} card[FILES];
static int n_files, apps_folder = 1, reads, boot_there = 1;

uint32_t ic705_dir = 2;
int card_result;
int card_open(void) { return 0; }
static int busy;
int remote_busy(void) { return busy; }

static int ran;
static char ran_file[16];
static struct handover ran_with;
void remote_task_run_app(const char *file)
{
    ran++;
    snprintf(ran_file, sizeof ran_file, "%s", file);
    ran_with = fake_ram;                /* what BOOT.BIN and the app would find */
}

int fat_find_in(uint32_t dir, const char *name, int want_dir, uint32_t *cluster, uint32_t *size)
{
    if (dir == 2 && want_dir && apps_folder && !strcmp(name, "APPS")) {
        *cluster = 3;
        *size = 0;
        return 0;
    }
    if (dir == 2 && !want_dir && boot_there && !strcmp(name, "BOOT.BIN")) {
        *cluster = 50;
        *size = 100000;
        return 0;
    }
    if (dir != 3)
        return E_NOFILE;
    for (int i = 0; i < n_files; i++)
        if (!strcmp(card[i].name, name) && card[i].is_dir == want_dir) {
            *cluster = 100 + (uint32_t)i;
            *size = card[i].size;
            return 0;
        }
    return E_NOFILE;
}

int fat_dir(uint32_t dir, void (*fn)(const char *name, uint32_t size, int is_dir, void *ctx), void *ctx)
{
    if (dir != 3)
        return E_NOFILE;
    for (int i = 0; i < n_files; i++)
        fn(card[i].name, card[i].size, card[i].is_dir, ctx);
    return 0;
}

void fat_reader_open(struct fat_reader *r, uint32_t cluster, uint32_t size)
{
    r->first = cluster;
    r->size = size;
}

int fat_read_at(struct fat_reader *r, uint32_t offset, uint8_t *dest, uint32_t n)
{
    int i = (int)r->first - 100;

    reads++;
    if (i < 0 || i >= n_files || offset + n > card[i].size || n > APPS_PART)
        return E_CARD;
    memcpy(dest, card[i].data + offset, n);
    return 0;
}

/* tx_enable.c's: ShackBox's Transmit and TX on Test FPGA now (tx_enable.h) */
static int fake_carry;
int tx_enable_carry(void) { return fake_carry; }
static int fake_saved = 1;
static int cp_closed, saved_closed;     /* picks stopped; and were they when the locks were saved */
void cp_tune_close(void) { cp_closed = 1; }
int cp_tune_saved(void)
{
    saved_closed = cp_closed;
    return fake_saved;
}

#include "../app/apps.c"
#include "../lib/app_image.c"
#include "../lib/handover.c"
/* check_head (remote/card.c) with its card calls never made */
int sd_init(void) { return E_CARD; }
int sd_is_sdhc(void) { return 0; }
int fat_mount(void) { return E_CARD; }
int fat_load(uint32_t cluster, uint32_t size, uint8_t *dest, uint32_t room) { return E_CARD; }
const char *fat_type(void) { return "?"; }
#define ic705_dir card_ic705_dir
#define card_result card_card_result
#define card_open card_card_open
#include "../remote/card.c"
#undef ic705_dir

#define LOAD 0x20010400u

/* file @i: an app image of @image bytes, as mkboot.py --app makes it */
static void make(int i, const char *file, const char *name, uint32_t image, uint32_t flags)
{
    uint8_t *f = card[i].data;

    memset(f, 0, BIG);
    for (uint32_t k = 0; k < image; k++)
        f[512 + k] = (uint8_t)(k * 13 + i);
    memcpy(f, "IC705SDB", 8);
    put32(f + 8, 1);
    put32(f + 12, LOAD);
    put32(f + 16, image);
    put32(f + 20, LOAD);
    put32(f + 24, crc32(f + 512, image));
    put32(f + 28, crc32(f, 28));
    if (name)
        CHECK_EQ(app_block_make(f + APP_BLOCK_AT, name, "0.1", flags), 0);
    card[i].name = file;
    card[i].size = 512 + image;
    card[i].is_dir = 0;
}

static void card_reset(void)
{
    memset(card, 0, sizeof card);
    n_files = 0;
    apps_folder = 1;
    boot_there = 1;
    busy = 0;
    memset(&s, 0, sizeof s);
    memset(&fake_ram, 0, sizeof fake_ram);
    ran = 0;
}

static void test_list(void)
{
    struct apps_entry e[APPS_MAX];
    int n;

    card_reset();
    make(0, "XARA.BIN", "XARA", 10000, APP_F_TX);      /* good, read in 3 parts */
    make(1, "OLD.BIN", 0, 100, 0);                       /* no app block */
    make(2, "BAD.BIN", "BAD", 600, 0);
    card[2].data[512 + 5] ^= 1;                          /* one byte damaged */
    make(3, "NOTES.TXT", "X", 10, 0);                    /* not .BIN: not listed */
    make(4, "APP.BIN", "SHACK", 10, 0);                  /* ShackBox's own name: refused */
    card[5].name = "SUB.BIN";                            /* a folder: not listed */
    card[5].is_dir = 1;
    n_files = 6;
    CHECK_EQ(apps_state(), APPS_IDLE);
    apps_scan();
    CHECK_EQ(apps_state(), APPS_SCANNING);
    busy = 1;                                            /* a transfer: not now */
    apps_card_poll();
    CHECK_EQ(apps_state(), APPS_SCANNING);
    busy = 0;
    reads = 0;
    apps_card_poll();
    CHECK_EQ(apps_state(), APPS_LISTED);
    n = apps_list(e, APPS_MAX);
    CHECK_EQ(n, 4);
    CHECK_STR(e[0].file, "XARA.BIN");
    CHECK(e[0].why == 0);
    CHECK_STR(e[0].name, "XARA");
    CHECK_STR(e[0].version, "0.1");
    CHECK_EQ(e[0].flags, APP_F_TX);
    CHECK_EQ(e[0].size, 10512u);
    CHECK_STR(e[1].file, "OLD.BIN");
    CHECK(e[1].why != 0);
    CHECK_STR(e[1].name, "");
    CHECK_STR(e[2].file, "BAD.BIN");
    CHECK(e[2].why != 0 && has(e[2].why, "checksum"));
    CHECK_STR(e[3].file, "APP.BIN");
    CHECK(e[3].why != 0);
    CHECK(reads >= 1 + 3 + 1 + 1 + 1);                  /* XARA's header and 3 parts at least */
    /* a list of @max only */
    CHECK_EQ(apps_list(e, 2), 2);
    /* no folder: an empty list, said */
    card_reset();
    apps_folder = 0;
    apps_scan();
    apps_card_poll();
    CHECK_EQ(apps_state(), APPS_LISTED);
    CHECK_EQ(apps_list(e, APPS_MAX), 0);
}

static void test_start(void)
{
    struct handover h;

    card_reset();
    make(0, "XARA.BIN", "XARA", 3000, APP_F_TX);
    n_files = 1;
    /* refused before the card is read: a bad name */
    CHECK_EQ(apps_start("xara.bin", 7074000, 1, 9, 0), -1);
    CHECK_EQ(apps_start("BOOT.BIN", 7074000, 1, 9, 0), -1);
    /* START: checked again, the hand-over written, then gone */
    host_rtos_ticks = 1000;
    CHECK_EQ(apps_start("XARA.BIN", 7074000, 1 /* USB */, 69, 1797897600u), 0);
    CHECK_EQ(apps_start("XARA.BIN", 7074000, 1, 69, 0), -1);  /* one at a time */
    CHECK_EQ(apps_state(), APPS_STARTING);
    host_rtos_ticks += 3000;                    /* the file checked again meanwhile (1 ms ticks) */
    apps_card_poll();
    CHECK_EQ(ran, 1);
    CHECK_STR(ran_file, "XARA.BIN");
    CHECK_EQ(ran_with.magic, HANDOVER_MAGIC);
    CHECK_EQ(ran_with.hz, 7074000u);
    CHECK_EQ(ran_with.mode, 2);         /* RADIO_x + 1 */
    CHECK_EQ(ran_with.page, 69);
    CHECK_STR(ran_with.app, "XARA.BIN");
    CHECK_EQ(ran_with.utc, 1797897600u + 3);    /* the time at the hand-over, not at START */
    CHECK_EQ(ran_with.tx, 0);           /* Transmit OFF in ShackBox: OFF in the app */
    /* (here, back from remote_task_run_app: BOOT.BIN could not be loaded)
       the hand-over wiped, why said once, the page listed again */
    CHECK_EQ(handover_take(HANDOVER, &h), 0);
    CHECK(has(apps_note(), "BOOT.BIN") != 0);
    CHECK_STR(apps_note(), "");
    CHECK_EQ(apps_state(), APPS_LISTED);
    /* Transmit ON and TX on Test FPGA allowed in ShackBox: in the hand-over
       the app finds (#109 A1), sealed with its CRC */
    fake_carry = HANDOVER_TX_ON | HANDOVER_TX_FPGA;
    ran = 0;
    CHECK_EQ(apps_start("XARA.BIN", 7074000, 1, 69, 0), 0);
    apps_card_poll();
    CHECK_EQ(ran, 1);
    CHECK_EQ(ran_with.tx, HANDOVER_TX_ON | HANDOVER_TX_FPGA);
    /* a code plug's locks or channels held, and an app from before they
       were (nothing in its header says it reads them): started, never with
       Transmit ON; one that says so, ON */
    fake_carry = HANDOVER_TX_ON | HANDOVER_TX_CP;
    ran = 0;
    CHECK(has(apps_note(), "BOOT.BIN") != 0);
    CHECK_EQ(apps_start("XARA.BIN", 7074000, 1, 69, 0), 0);
    apps_card_poll();
    CHECK_EQ(ran, 1);
    CHECK_EQ(ran_with.tx, HANDOVER_TX_CP);
    put32(card[0].data + APP_KNOWS_AT, APP_K_CP);
    CHECK_EQ(apps_start("XARA.BIN", 7074000, 1, 69, 0), 0);
    apps_card_poll();
    CHECK_EQ(ran, 2);
    CHECK_EQ(ran_with.tx, HANDOVER_TX_ON | HANDOVER_TX_CP);
    put32(card[0].data + APP_KNOWS_AT, 0);
    fake_carry = HANDOVER_TX_ON | HANDOVER_TX_FPGA;
    /* a code plug's receive-only locks not on the card (the save failed):
       the app would not know them, so it is not started */
    fake_saved = 0;
    ran = 0;
    CHECK(has(apps_note(), "BOOT.BIN") != 0);
    CHECK_EQ(apps_start("XARA.BIN", 7074000, 1, 69, 0), 0);
    apps_card_poll();
    CHECK_EQ(ran, 0);
    CHECK(has(apps_note(), "locks") != 0);
    CHECK_EQ(apps_state(), APPS_LISTED);
    fake_saved = 1;
    cp_closed = saved_closed = 0;
    CHECK_EQ(apps_start("XARA.BIN", 7074000, 1, 69, 0), 0);
    CHECK_EQ(cp_closed, 0);
    apps_card_poll();
    CHECK_EQ(ran, 1);
    CHECK_EQ(saved_closed, 1);          /* no code plug pick after what the card has */
    CHECK_EQ(handover_peek(&ran_with, &h), 1);
    CHECK_EQ(handover_take(HANDOVER, &h), 0);   /* not loaded: wiped, as before */
    CHECK(has(apps_note(), "BOOT.BIN") != 0);
    fake_carry = 0;
    ran = 1;
    /* no BOOT.BIN on the card: said before anything is stopped */
    boot_there = 0;
    CHECK_EQ(apps_start("XARA.BIN", 7074000, 1, 69, 0), 0);
    apps_card_poll();
    CHECK_EQ(ran, 1);
    CHECK(has(apps_note(), "BOOT.BIN is not on the card"));
    CHECK_EQ(handover_take(HANDOVER, &h), 0);
    boot_there = 1;
    /* the file damaged since the list: not started, the hand-over not written */
    card[0].data[600] ^= 0x80;
    ran = 0;
    CHECK_EQ(apps_start("XARA.BIN", 7074000, 1, 69, 0), 0);
    apps_card_poll();
    CHECK_EQ(ran, 0);
    CHECK(has(apps_note(), "checksum") != 0);
    CHECK_EQ(handover_take(HANDOVER, &h), 0);
    /* gone from the card */
    n_files = 0;
    CHECK_EQ(apps_start("XARA.BIN", 7074000, 1, 69, 0), 0);
    apps_card_poll();
    CHECK_EQ(ran, 0);
    CHECK(has(apps_note(), "not on the card") != 0);
}

static void test_back(void)
{
    struct handover h;

    /* power-on: nothing there */
    memset(&fake_ram, 0x5A, sizeof fake_ram);
    back_ok = 0;
    apps_back_take();
    CHECK_EQ(apps_back(&h), 0);
    /* back from an app: taken, kept for the tasks, and wiped in RAM */
    CHECK_EQ(handover_put(HANDOVER, 14105000, 1 + 1, 69, "XARA.BIN", 0), 0);
    apps_back_take();
    CHECK_EQ(apps_back(&h), 1);
    CHECK_EQ(h.hz, 14105000u);
    CHECK_EQ(h.mode, 2);
    CHECK_EQ(h.page, 69);
    CHECK_EQ(apps_back(0), 1);
    CHECK_EQ(fake_ram.magic, 0u);
    /* the next start (a power-on, or "restart"): not again */
    apps_back_take();
    CHECK_EQ(apps_back(&h), 0);
}

/* the APPS list's pictures (apps_icon): each known app its own, any other
 * file (and none) the generic one */
static void test_icons(void)
{
    CHECK_EQ(apps_icon("XARA.BIN"), APPS_ICON_XARA);
    CHECK_EQ(apps_icon("HAMCLOCK.BIN"), APPS_ICON_HAMCLOCK);
    CHECK_EQ(apps_icon("FREEDV.BIN"), APPS_ICON_FREEDV);
    CHECK(apps_icon("XARA.BIN") != apps_icon("HAMCLOCK.BIN"));
    CHECK(apps_icon("HAMCLOCK.BIN") != apps_icon("FREEDV.BIN"));
    CHECK(apps_icon("FREEDV.BIN") != apps_icon("XARA.BIN"));
    CHECK_EQ(apps_icon("JS8.BIN"), APPS_ICON_JS8);
    CHECK_EQ(apps_icon("CWSKIM.BIN"), APPS_ICON_CWSKIM);
    CHECK_EQ(apps_icon("WEFAX.BIN"), APPS_ICON_WEFAX);
    CHECK_EQ(apps_icon("JT9.BIN"), APPS_ICON_JT9);
    {                                   /* each app src/Makefile builds its own picture, none the generic one */
        static const char *const app[] = { "XARA.BIN", "HAMCLOCK.BIN", "FREEDV.BIN", "JS8.BIN", "CWSKIM.BIN",
                                           "WEFAX.BIN", "JT9.BIN" };
        const int n = (int)(sizeof app / sizeof app[0]);

        for (int i = 0; i < n; i++) {
            CHECK(apps_icon(app[i]) != APPS_ICON_APP);
            for (int j = i + 1; j < n; j++)
                CHECK(apps_icon(app[i]) != apps_icon(app[j]));
        }
    }
    CHECK_EQ(apps_icon("MYAPP.BIN"), APPS_ICON_APP);
    CHECK_EQ(apps_icon("XARA.BI"), APPS_ICON_APP);
    CHECK_EQ(apps_icon(""), APPS_ICON_APP);
    CHECK_EQ(apps_icon(0), APPS_ICON_APP);
}

int main(void)
{
    test_icons();
    test_list();
    test_start();
    test_back();
    return check_done("apps");
}
