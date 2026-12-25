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
#include "radio.h"
#include "sd_paths.h"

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
static uint8_t fake_block[LAUNCH_SIZE]; /* RAM_LAUNCH, on the radio */
#undef LAUNCH_BLOCK
#define LAUNCH_BLOCK fake_block
/* the radio's own rules, simply: 30 kHz up to 200 MHz, WFM above 76 MHz only */
int radio_can_tune(uint32_t hz) { return hz >= 30000 && hz < 200000000; }
int radio_mode_ok(int mode, uint32_t hz)
{
    return mode >= 0 && mode < RADIO_MODES && radio_can_tune(hz) && (mode != RADIO_WFM || hz >= 76000000);
}
/* the logs' folder: what was appended to it */
static char logged[4096];
static int logged_n, append_fails, appends;
int sdp_write_dir(int k, uint16_t date, uint16_t time, uint32_t *dir)
{
    CHECK_EQ(k, SDP_LOGS);
    *dir = 70;
    return 0;
}
int fat_append(uint32_t dir, const char *name, const uint8_t *data, uint32_t n, uint16_t date, uint16_t time)
{
    CHECK_EQ(dir, 70);
    CHECK_STR(name, "APPLOG.ADI");
    appends++;
    if (append_fails)
        return E_CARD;
    CHECK(logged_n + n < sizeof logged);
    memcpy(logged + logged_n, data, n);
    logged_n += (int)n;
    logged[logged_n] = 0;
    return 0;
}
int fat_done(int r) { return r; }

/* ---- the pretend card: \IC-705 is cluster 2, its APPS folder 3 */
#define FILES 10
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
static uint8_t ran_block[LAUNCH_SIZE];
void remote_task_run_app(const char *file)
{
    ran++;
    snprintf(ran_file, sizeof ran_file, "%s", file);
    ran_with = fake_ram;                /* what BOOT.BIN and the app would find */
    memcpy(ran_block, fake_block, sizeof ran_block);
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
    if (dir == 70)
        return logged_n ? 0 : E_NOFILE;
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

#include "../app/apps.c"
#include "../lib/app_image.c"
#include "../lib/handover.c"
#include "../lib/launch.c"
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

/* app_tiles.c's: the pages that are apps, started by their tiles */
int app_tile_own(const char *file) { return !strcmp(file, "NAVTEX.BIN"); }

static void test_many(void)
{
    static const char *const names[] = { "A1.BIN", "NAVTEX.BIN", "A2.BIN", "A3.BIN", "A4.BIN", "A5.BIN", "A6.BIN",
                                         "A7.BIN", "A8.BIN", "A9.BIN" };
    struct apps_entry e[APPS_MAX];

    card_reset();
    for (int i = 0; i < 10; i++)
        make(i, names[i], "X", 10, 0);
    n_files = 10;
    apps_scan();
    apps_card_poll();
    CHECK_EQ(apps_list(e, APPS_MAX), 9);                /* more than eight; a page's own app left out */
    CHECK_STR(e[1].file, "A2.BIN");
    CHECK_STR(e[8].file, "A9.BIN");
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

/* START's arguments in the launch block, tied to its hand-over; wiped if
 * ShackBox stays */
static void test_launch_in(void)
{
    struct launch_in in, got;
    struct handover h;

    card_reset();
    make(0, "JT9.BIN", "JT9", 3000, 0);
    n_files = 1;
    host_rtos_ticks = 0x1000000;                /* the number's 24 bits all 0: still one */
    launch_in_init(&in);
    in.source = LAUNCH_SRC_CONSOLE;
    in.has_tune = 1;
    in.tune = (struct launch_tune){ 0, 14078000, RADIO_USB + 1 };
    CHECK_EQ(launch_in_add_arg(&in, "peer=W1AW"), 0);
    CHECK_EQ(apps_start_with("JT9.BIN", 7074000, RADIO_LSB, 9, 0, &in), 0);
    apps_card_poll();
    CHECK_EQ(ran, 1);
    CHECK(handover_peek(&ran_with, &h));
    CHECK(handover_seq(&h) != 0);
    CHECK_EQ(launch_in_get(LAUNCH_IN(ran_block), handover_seq(&h), &got), LAUNCH_OK);
    CHECK_EQ(got.tune.hz, 14078000);
    CHECK_STR(launch_in_arg(&got, "peer"), "W1AW");
    CHECK_EQ(h.hz, 7074000u);                   /* the way back is still where ShackBox was */
    CHECK_EQ(launch_in_get(LAUNCH_IN(fake_block), handover_seq(&h), &got), LAUNCH_NONE);   /* stayed: wiped */
    /* the next START without arguments: none of the last one's */
    host_rtos_ticks += 5000;
    CHECK_EQ(apps_start("JT9.BIN", 7074000, RADIO_LSB, 9, 0), 0);
    apps_card_poll();
    CHECK(handover_peek(&ran_with, &h));
    CHECK_EQ(launch_in_get(LAUNCH_IN(ran_block), handover_seq(&h), &got), LAUNCH_OK);
    CHECK_EQ(got.n_args, 0);
    CHECK_EQ(got.has_tune, 0);
}

/* what an app left: a hand-over numbered @seq and its OUT half begun */
static void left(struct launch_w *w, uint32_t seq)
{
    memset(fake_block, 0, sizeof fake_block);
    CHECK_EQ(handover_put(HANDOVER, 14105000, RADIO_USB + 1, 69, "JT9.BIN", 0), 0);
    CHECK_EQ(handover_set_seq(HANDOVER, seq), 0);
    launch_out_begin(w, LAUNCH_OUT(fake_block), seq);
}

#define ADIF1 "<CALL:4>W1AW<QSO_DATE:8>20261224<MODE:3>JT9<EOR>"
#define ADIF2 "<CALL:5>VE3XX<QSO_DATE:8>20261224<MODE:3>JT9<EOR>"

static void test_launch_out(void)
{
    struct launch_tune t = { 0, 7078000, RADIO_LSB + 1 };
    struct launch_w w;
    struct launch_out o;
    struct handover h;

    card_reset();
    /* a frequency, a line, two contacts */
    left(&w, 77);
    CHECK_EQ(launch_out_tuned(&w, 77, &t), 0);
    CHECK_EQ(launch_out_text(&w, 77, LT_MSG, "2 contacts"), 0);
    CHECK_EQ(launch_out_text(&w, 77, LT_LOG, ADIF1), 0);
    CHECK_EQ(launch_out_text(&w, 77, LT_LOG, "not a contact"), 0);      /* a bad one: left out alone */
    CHECK_EQ(launch_out_text(&w, 77, LT_LOG, ADIF2), 0);
    apps_back_take();
    CHECK_EQ(apps_back(&h), 1);
    CHECK_EQ(h.hz, 7078000u);
    CHECK_EQ(h.mode, RADIO_LSB + 1);
    CHECK_EQ(h.page, 69);
    CHECK_STR(apps_back_msg(), "2 contacts");
    CHECK_STR(apps_back_msg(), "");
    append_fails = 1;                           /* the card busy: tried again */
    apps_card_poll();
    append_fails = 0;
    for (int i = 0; i < 6; i++)
        apps_card_poll();
    CHECK(has(logged, "<EOH>\n" ADIF1 "\n" ADIF2 "\n"));                  /* a head once, both, once each */
    CHECK_EQ(launch_out_get(LAUNCH_OUT(fake_block), 77, &o), LAUNCH_NONE);  /* and wiped */
    /* again to the file that is there: no second head */
    left(&w, 78);
    CHECK_EQ(launch_out_text(&w, 78, LT_LOG, ADIF1), 0);
    apps_back_take();
    apps_card_poll();
    CHECK(has(logged, ADIF2 "\n" ADIF1 "\n"));
    /* a card that never takes it: given up, not for ever */
    left(&w, 79);
    CHECK_EQ(launch_out_text(&w, 79, LT_LOG, ADIF1), 0);
    apps_back_take();
    append_fails = 1;
    appends = 0;
    for (int i = 0; i < 20; i++)
        apps_card_poll();
    append_fails = 0;
    CHECK(appends > 0 && appends < 10);
    CHECK_EQ(launch_out_get(LAUNCH_OUT(fake_block), 79, &o), LAUNCH_NONE);

    /* another app started at once: the contacts first, then the start */
    make(0, "JT9.BIN", "JT9", 3000, 0);
    n_files = 1;
    left(&w, 85);
    CHECK_EQ(launch_out_text(&w, 85, LT_LOG, ADIF1), 0);
    CHECK_EQ(launch_out_text(&w, 85, LT_LOG, ADIF2), 0);
    apps_back_take();
    logged_n = ran = 0;
    CHECK_EQ(apps_start("JT9.BIN", 7074000, RADIO_LSB, 9, 0), 0);
    for (int i = 0; i < 5; i++)
        apps_card_poll();
    CHECK(has(logged, ADIF1 "\n" ADIF2 "\n"));
    CHECK_EQ(ran, 1);

    /* a frequency or a mode the radio has not: where ShackBox was */
    t = (struct launch_tune){ 0, 900000000, RADIO_FM + 1 };
    left(&w, 80);
    CHECK_EQ(launch_out_tuned(&w, 80, &t), 0);
    apps_back_take();
    CHECK_EQ(apps_back(&h), 1);
    CHECK_EQ(h.hz, 14105000u);
    t = (struct launch_tune){ 0, 7078000, RADIO_WFM + 1 };
    left(&w, 81);
    CHECK_EQ(launch_out_tuned(&w, 81, &t), 0);
    apps_back_take();
    apps_back(&h);
    CHECK_EQ(h.hz, 14105000u);
    /* another start's block, a damaged one, none, and one with no hand-over */
    t = (struct launch_tune){ 0, 7078000, RADIO_LSB + 1 };
    for (int k = 0; k < 4; k++) {
        left(&w, 82);
        CHECK_EQ(launch_out_tuned(&w, 82, &t), 0);
        CHECK_EQ(launch_out_text(&w, 82, LT_MSG, "x"), 0);
        CHECK_EQ(launch_out_text(&w, 82, LT_LOG, ADIF1), 0);
        if (k == 0)
            handover_set_seq(HANDOVER, 83);
        else if (k == 1)
            LAUNCH_OUT(fake_block)[20] ^= 1;
        else if (k == 2)
            memset(fake_block, 0xFF, sizeof fake_block);
        else
            memset(&fake_ram, 0, sizeof fake_ram);
        logged_n = 0;
        apps_back_take();
        CHECK_EQ(apps_back(&h), k < 3);
        if (k < 3)
            CHECK_EQ(h.hz, 14105000u);
        CHECK_STR(apps_back_msg(), "");
        for (int i = 0; i < 4; i++)
            apps_card_poll();
        CHECK_EQ(logged_n, 0);
        CHECK_EQ(launch_out_get(LAUNCH_OUT(fake_block), 82, &o), LAUNCH_NONE);
    }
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
    test_many();
    test_start();
    test_back();
    test_launch_in();
    test_launch_out();
    return check_done("apps");
}
