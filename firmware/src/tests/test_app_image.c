/* lib/app_image.c: an app's header and app block as ShackBox checks them
 * before it asks BOOT.BIN to start the app (docs/APPS.md), the file names
 * BOOT.BIN takes, and lib/handover.c: the hand-over kept in RAM between
 * ShackBox and an app. The header is made as tools/mkboot.py makes it
 * (tools/test_mkboot_app.py checks the tool against these same rules). */
#include "host.h"
#include "board.h"
#include "errors.h"

/* check_head (remote/card.c) with no card: the card's calls never made */
int sd_init(void) { return E_CARD; }
int sd_is_sdhc(void) { return 0; }
int fat_mount(void) { return E_CARD; }
int fat_find_in(uint32_t dir, const char *name, int want_dir, uint32_t *cluster, uint32_t *size)
{
    return E_CARD;
}
int fat_load(uint32_t cluster, uint32_t size, uint8_t *dest, uint32_t room) { return E_CARD; }
const char *fat_type(void) { return "?"; }

#include "../remote/card.c"
#include "../lib/app_image.c"
#include "../lib/handover.c"

#define LOAD   0x20010400u
#define IMAGE  4096u

static uint8_t file[512 + IMAGE];

/* put32: app_image.c's, included above */

/* the header as mkboot.py writes it, with the app block when @name */
static void make(const char *name, const char *version, uint32_t flags)
{
    memset(file, 0, sizeof file);
    for (uint32_t i = 0; i < IMAGE; i++)
        file[512 + i] = (uint8_t)(i * 7 + 3);
    memcpy(file, "IC705SDB", 8);
    put32(file + 8, 1);
    put32(file + 12, LOAD);
    put32(file + 16, IMAGE);
    put32(file + 20, LOAD + 64);
    put32(file + 24, crc32(file + 512, IMAGE));
    put32(file + 28, crc32(file, 28));
    if (name)
        CHECK_EQ(app_block_make(file + APP_BLOCK_AT, name, version, flags), 0);
}

static void reblock(void)                /* the app block's CRC again, after a change */
{
    put32(file + APP_BLOCK_AT + 44, crc32(file + APP_BLOCK_AT, 44));
}

static void test_good(void)
{
    struct app_info a;

    make("XARA", "0.1", APP_F_TX);
    CHECK(app_image_check(file, sizeof file, APP_MAX, &a) == 0);
    CHECK_STR(a.name, "XARA");
    CHECK_STR(a.version, "0.1");
    CHECK_EQ(a.flags, APP_F_TX);
    CHECK_EQ(a.knows, 0);               /* an app from before the word */
    file[APP_KNOWS_AT] = APP_K_CP;
    CHECK(app_image_check(file, sizeof file, APP_MAX, &a) == 0);
    CHECK_EQ(a.knows, APP_K_CP);
    file[APP_KNOWS_AT] = 1;             /* a development build's, before the channel was in the launch block */
    CHECK(app_image_check(file, sizeof file, APP_MAX, &a) == 0);
    CHECK_EQ(a.knows & APP_K_CP, 0);
    file[APP_KNOWS_AT] = 0;
    CHECK_EQ(a.load, LOAD);
    CHECK_EQ(a.size, IMAGE);
    CHECK_EQ(a.entry, LOAD + 64);
    /* the image's CRC is the caller's to add up: the header's value given */
    CHECK_EQ(a.image_crc, crc32(file + 512, IMAGE));
    /* the longest texts */
    make("ABCDEFGHIJKLMNO", "123456789012345", 0);
    CHECK(app_image_check(file, sizeof file, APP_MAX, &a) == 0);
    CHECK_STR(a.name, "ABCDEFGHIJKLMNO");
}

static void test_refused(void)
{
    struct app_info a;

    /* the header BOOT.BIN checks: as check_head says, word for word */
    make("XARA", "0.1", 0);
    CHECK(app_image_check(file, sizeof file - 1, APP_MAX, &a) != 0);    /* size differs */
    CHECK(app_image_check(file, 100, APP_MAX, &a) != 0);
    file[3] ^= 1;
    CHECK_STR(app_image_check(file, sizeof file, APP_MAX, &a), check_head(file, sizeof file, APP_MAX));
    make("XARA", "0.1", 0);
    file[29] ^= 1;                      /* the header's CRC */
    CHECK_STR(app_image_check(file, sizeof file, APP_MAX, &a), "header damaged");
    /* past the limit: APP.BIN's room, not BOOT.BIN's */
    make("XARA", "0.1", 0);
    CHECK(app_image_check(file, sizeof file, LOAD + IMAGE - 4, &a) != 0);
    /* APP.BIN or a BOOT.BIN: no app block */
    make(0, 0, 0);
    CHECK_STR(app_image_check(file, sizeof file, APP_MAX, &a), "not a ShackBox app (no app block)");
    /* a damaged block */
    make("XARA", "0.1", 0);
    file[APP_BLOCK_AT + 9] ^= 1;
    CHECK_STR(app_image_check(file, sizeof file, APP_MAX, &a), "app block damaged");
    /* texts: not printable, empty, not NUL padded, no NUL at all */
    make("XARA", "0.1", 0);
    file[APP_BLOCK_AT + 9] = 0x07;
    reblock();
    CHECK_STR(app_image_check(file, sizeof file, APP_MAX, &a), "app name or version not readable");
    make("XARA", "0.1", 0);
    file[APP_BLOCK_AT + 24] = 0;
    reblock();
    CHECK_STR(app_image_check(file, sizeof file, APP_MAX, &a), "app name or version not readable");
    make("XARA", "0.1", 0);
    file[APP_BLOCK_AT + 8 + 6] = 'X';   /* after the name's NUL */
    reblock();
    CHECK_STR(app_image_check(file, sizeof file, APP_MAX, &a), "app name or version not readable");
    make("XARA", "0.1", 0);
    memset(file + APP_BLOCK_AT + 8, 'A', 16);
    reblock();
    CHECK_STR(app_image_check(file, sizeof file, APP_MAX, &a), "app name or version not readable");
    /* a flag this build does not know: an app for a newer ShackBox */
    make("XARA", "0.1", APP_F_TX | 2);
    CHECK_STR(app_image_check(file, sizeof file, APP_MAX, &a), "made for a newer ShackBox");
    /* the block's maker refuses what the check would */
    uint8_t b[APP_BLOCK_SIZE];
    /* and makes the bytes tools/mkboot.py --app XARA --app-version 0.1
     * --app-tx makes (tools/test_mkboot_app.py checks the same 48) */
    static const uint8_t xara[APP_BLOCK_SIZE] = {
        0x53, 0x42, 0x58, 0x41, 0x50, 0x50, 0x31, 0x00, 0x58, 0x41, 0x52, 0x41, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0x30, 0x2e, 0x31, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0x01, 0, 0, 0, 0x5a, 0x56, 0xae, 0xe1,
    };
    CHECK_EQ(app_block_make(b, "XARA", "0.1", APP_F_TX), 0);
    CHECK(!memcmp(b, xara, sizeof b));
    CHECK_EQ(app_block_make(b, "", "1", 0), -1);
    CHECK_EQ(app_block_make(b, "ABCDEFGHIJKLMNOP", "1", 0), -1);
    CHECK_EQ(app_block_make(b, "X", "1\n", 0), -1);
}

/* the SDK's block (docs/SDK_PLAN.md): none, ours or an old file; the version
 * rule; the maker; never with the transmit mark */
static void sdk(int major, int minor)
{
    make("DEMO", "1.0", 0);
    CHECK_EQ(sdk_block_make(file + SDK_BLOCK_AT, "K1ABC", major, minor), 0);
}

static void test_sdk(void)
{
    struct app_info a;
    uint8_t *b = file + SDK_BLOCK_AT;
    /* the bytes tools/mkboot.py --maker K1ABC makes for SDK 1.0
     * (tools/test_mkboot_app.py checks the same 48) */
    static const uint8_t k1abc[44] = "SBXSDK1\0\1\0\0\0K1ABC";

    make("XARA", "0.1", APP_F_TX);      /* none: a file from before, as ever */
    memset(&a, 0x5A, sizeof a);
    CHECK(app_image_check(file, sizeof file, APP_MAX, &a) == 0);
    CHECK_STR(a.maker, "");
    CHECK_EQ(a.sdk_major, 0);
    sdk(SDK_MAJOR, SDK_MINOR);
    CHECK(app_image_check(file, sizeof file, APP_MAX, &a) == 0);
    CHECK_STR(a.maker, "K1ABC");
    CHECK_EQ(a.sdk_major, SDK_MAJOR);
    CHECK_EQ(a.sdk_minor, SDK_MINOR);
    sdk(1, 0);
    CHECK(!memcmp(b, k1abc, sizeof k1abc));
    /* newer than this ShackBox: a minor, a major, one that needs two bytes */
    sdk(SDK_MAJOR, SDK_MINOR + 1);
    CHECK_STR(app_image_check(file, sizeof file, APP_MAX, &a), "needs a newer ShackBox");
    sdk(SDK_MAJOR + 1, 0);
    CHECK_STR(app_image_check(file, sizeof file, APP_MAX, &a), "needs a newer ShackBox");
    sdk(SDK_MAJOR + 256, 0);
    CHECK_STR(app_image_check(file, sizeof file, APP_MAX, &a), "needs a newer ShackBox");
    sdk(SDK_OLDEST_MAJOR - 1, 9);
    CHECK_STR(app_image_check(file, sizeof file, APP_MAX, &a), "too old for this ShackBox: get a newer one");
    /* every byte of it changed: never taken for an app of ours */
    for (int i = 0; i < SDK_BLOCK_SIZE; i++) {
        sdk(SDK_MAJOR, SDK_MINOR);
        b[i] ^= 0x10;
        CHECK_STR(app_image_check(file, sizeof file, APP_MAX, &a), "SDK block damaged");
    }
    sdk(SDK_MAJOR, SDK_MINOR);          /* a maker with a control character, whatever its CRC */
    b[13] = '\n';
    put32(b + 44, crc32(b, 44));
    CHECK_STR(app_image_check(file, sizeof file, APP_MAX, &a), "SDK block damaged");
    /* receive only */
    make("DEMO", "1.0", APP_F_TX);
    CHECK_EQ(sdk_block_make(b, "K1ABC", SDK_MAJOR, SDK_MINOR), 0);
    CHECK_STR(app_image_check(file, sizeof file, APP_MAX, &a), "an SDK app is receive only");
    CHECK_EQ(sdk_block_make(b, "", 1, 0), -1);
    CHECK_EQ(sdk_block_make(b, "0123456789012345678901234567890", 1, 0), 0);
    CHECK_EQ(sdk_block_make(b, "01234567890123456789012345678901", 1, 0), -1);
    /* clear of the blocks before it, inside the header */
    CHECK(SDK_BLOCK_AT >= APP_KNOWS_AT + 4 && SDK_BLOCK_AT + SDK_BLOCK_SIZE <= 512);
}

static void test_names(void)
{
    static const char *const good[] = { "XARA.BIN", "HAMCLOCK.BIN", "A.BIN", "MY_APP-2.BIN" };
    static const char *const bad[] = { "APP.BIN", "BOOT.BIN", "xara.bin", "XARA.BI", "XARA.BINX",
                                       ".BIN", "NINECHARS.BIN", "XA RA.BIN", "XARA", "", "..\\X.BIN",
                                       "X/Y.BIN", "XARA.TXT" };

    for (unsigned i = 0; i < sizeof good / sizeof good[0]; i++)
        CHECK(app_image_name_ok(good[i]));
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK(!app_image_name_ok(bad[i]));
}

static void test_handover(void)
{
    struct handover h, got;
    uint8_t zero[sizeof h];

    memset(zero, 0, sizeof zero);
    /* garbage, as after a power-on: nothing taken, wiped */
    memset(&h, 0x5A, sizeof h);
    CHECK_EQ(handover_take(&h, &got), 0);
    CHECK(!memcmp(&h, zero, sizeof h));
    /* put, then taken once: the same back */
    CHECK_EQ(handover_put(&h, 14105000, 2, 63, "XARA.BIN", 0), 0);
    CHECK_EQ(handover_take(&h, &got), 1);
    CHECK_EQ(got.hz, 14105000);
    CHECK_EQ(got.mode, 2);
    CHECK_EQ(got.page, 63);
    CHECK_STR(got.app, "XARA.BIN");
    CHECK_EQ(handover_take(&h, &got), 0);       /* the second time: gone */
    /* ShackBox's UTC goes with it; the app peeks (it stays for the way
       back), ShackBox takes */
    CHECK_EQ(handover_put(&h, 14105000, 2, 63, "HAMCLOCK.BIN", 1797897600u), 0);
    memset(&got, 0, sizeof got);
    CHECK_EQ(handover_peek(&h, &got), 1);
    CHECK_EQ(got.utc, 1797897600u);
    CHECK_STR(got.app, "HAMCLOCK.BIN");
    memset(&got, 0, sizeof got);
    CHECK_EQ(handover_peek(&h, &got), 1);       /* still there */
    CHECK_EQ(handover_take(&h, &got), 1);
    CHECK_EQ(got.utc, 1797897600u);
    CHECK_EQ(got.hz, 14105000);
    CHECK_EQ(handover_peek(&h, &got), 0);       /* taken: gone */
    /* one bit changed anywhere: refused */
    for (unsigned i = 0; i < sizeof h; i++) {
        CHECK_EQ(handover_put(&h, 7074000, 1, 5, "XARA.BIN", 0), 0);
        ((uint8_t *)&h)[i] ^= 0x10;
        CHECK_EQ(handover_take(&h, &got), 0);
    }
    /* ShackBox's transmit state (#109 A1): written into a whole hand-over
       only, taken once by the app, the rest left for the way back */
    memset(&h, 0x5A, sizeof h);
    CHECK_EQ(handover_set_tx(&h, HANDOVER_TX_ON), -1);
    CHECK_EQ(handover_tx_take(&h), 0);
    CHECK_EQ(handover_put(&h, 14105000, 2, 63, "XARA.BIN", 1797897600u), 0);
    CHECK_EQ(h.tx, 0);                          /* none unless set */
    CHECK_EQ(handover_set_tx(&h, HANDOVER_TX_ON | HANDOVER_TX_FPGA | HANDOVER_TX_CP | 0xF0), 0);
    CHECK_EQ(h.tx, HANDOVER_TX_ON | HANDOVER_TX_FPGA | HANDOVER_TX_CP);  /* nothing else kept */
    CHECK_EQ(handover_peek(&h, &got), 1);       /* sealed again */
    CHECK_EQ(handover_tx_take(&h), HANDOVER_TX_ON | HANDOVER_TX_FPGA | HANDOVER_TX_CP);
    CHECK_EQ(handover_tx_take(&h), 0);          /* once */
    CHECK_EQ(handover_take(&h, &got), 1);       /* ShackBox's way back still there */
    CHECK_EQ(got.utc, 1797897600u);
    CHECK_EQ(got.tx, 0);
    /* another page for the way back (LOG SEND's key to WLAN Set): into a whole
       hand-over only, the rest as it was */
    memset(&h, 0x5A, sizeof h);
    CHECK_EQ(handover_set_page(&h, 9), -1);
    CHECK_EQ(h.page, 0x5A);
    CHECK_EQ(handover_put(&h, 14105000, 2, 63, "XARA.BIN", 1797897600u), 0);
    CHECK_EQ(handover_set_page(&h, 256), -1);
    CHECK_EQ(handover_set_page(&h, -1), -1);
    CHECK_EQ(handover_set_page(&h, 9), 63);     /* the one it was */
    CHECK_EQ(handover_take(&h, &got), 1);
    CHECK_EQ(got.page, 9);
    CHECK_EQ(got.hz, 14105000);
    CHECK_EQ(got.utc, 1797897600u);
    /* nothing written for a name BOOT.BIN would not take, or a bad page */
    memset(&h, 0, sizeof h);
    CHECK_EQ(handover_put(&h, 1, 1, 1, "APP.BIN", 0), -1);
    CHECK_EQ(handover_put(&h, 1, 1, 1, "TOOLONGNAME.BIN", 0), -1);
    CHECK_EQ(handover_put(&h, 1, 1, 256, "XARA.BIN", 0), -1);
    CHECK_EQ(handover_put(&h, 1, -1, 1, "XARA.BIN", 0), -1);
    CHECK(!memcmp(&h, zero, sizeof h));
    /* in the free RAM between the copy loop's words and the log */
    CHECK(RAM_HANDOVER >= RAM_TRAMP + 0x104 + REMOTE_WHY_SIZE);
    CHECK(RAM_HANDOVER + sizeof h <= RAM_LOG);
}

int main(void)
{
    test_good();
    test_refused();
    test_sdk();
    test_names();
    test_handover();
    return check_done("app_image");
}
