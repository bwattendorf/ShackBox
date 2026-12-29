/* The one-file bug report (app/bug_report.c, app/bug_card.c), with
 * shackbox-modes' bugreport (its PC build): log lines with a private
 * word left out, IPv4 and MAC/Bluetooth addresses and long grids as
 * "***", our grid (even its 4 characters) never in the file, a password
 * line dropped; then SET > SD Card > Bug report on a FAT16 card image:
 * \SHACKBOX\BUGS\BUGRPT.TXT made, the folder made when missing, the last
 * one replaced, nothing of WIFI.TXT in it, no \SHACKBOX: not written.
 * Made-up values only (documentation addresses, a made-up grid). */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "rtos.h"
#include "errors.h"
#include "fat.h"
#include "sd_paths.h"
#include "settings.h"
#include "bug_report.h"
#include "../app/bug_card.c"           /* with rtos.h's heap */

/* @s in @t */
static const char *has(const char *t, const char *s)
{
    int n = (int)strlen(s);

    for (; *t; t++)
        if (!memcmp(t, s, n))
            return t;
    return 0;
}

char card_info[40] = "SDHC, FAT16";
uint32_t ic705_dir;

/* ---- the stand-ins bug_card.c reads */
static const char *log_lines[16];
static int n_log;

uint32_t log_head(void) { return (uint32_t)n_log; }
uint32_t log_oldest(void) { return 0; }

int log_read_line(uint32_t *from, char *out, int max)
{
    if ((int)*from >= n_log)
        return 0;
    format(out, max, "%s", log_lines[(*from)++]);
    return (int)strlen(out);
}

const char *menu_ui_page_before(void)
{
    return "DIGITAL > NAVTEX";
}

/* System Check's lines, the radio, the charger, the last screen capture */
struct radio_state radio;
struct radio_tx_state radio_tx;
int charger_power(void) { return CHARGER_ON_USB; }

int capture_state(int *result, char *name, int namesz)
{
    (void)result;
    format(name, namesz, "SCRN0007.BMP");
    return CAP_DONE;
}

void sys_check_now(struct sys_check_row row[SC_N])
{
    for (int i = 0; i < SC_N; i++) {
        row[i].state = i == SC_RX ? SC_BAD : SC_GOOD;
        format(row[i].text, SC_TEXT, "line %d", i);
    }
}

void settings_get(struct settings *s)
{
    memset(s, 0, sizeof *s);
    memcpy(s->ft8_grid, "RR73", 4);     /* made up */
}

static void keep(void)
{
    CHECK(bug_line_keep("12.000 I nav    opened NAVTEX"));
    CHECK(bug_line_keep("passband 2.4 kHz, keyer macro 1, W1BAW"));
    CHECK(!bug_line_keep("12.000 I gps    fix 42.1 -71.2"));
    CHECK(!bug_line_keep("Wi-Fi joined SSID M... (12 characters)"));
    CHECK(!bug_line_keep("bt: paired, addr masked"));
    CHECK(!bug_line_keep("radio Serial: 1234567"));
    CHECK(!bug_line_keep("my LAT 42.36"));
    CHECK(!bug_line_keep("console password set"));
    CHECK(!bug_line_keep("EEPROM backup written"));
}

static void scrub(const char *in, const char *want)
{
    char out[BUG_LINE_MAX];

    bug_line_scrub(in, out, sizeof out);
    CHECK_STR(out, want);
}

static void scrubs(void)
{
    scrub("joined, 192.0.2.20 given", "joined, *** given");
    scrub("to 198.51.100.7:7050", "to ***:7050");
    scrub("peer 00:11:22:33:44:55 up", "peer *** up");
    scrub("peer 00-11-22-33-44-55 up", "peer *** up");
    scrub("FN42ab heard, FN42ab12 too", "*** heard, *** too");
    scrub("FN42 heard", "FN42 heard");          /* 4 characters: as the library keeps them */
    scrub("v1.2.3.4.5 build", "v1.2.3.4.5 build");
    scrub("1.2.3.4.5 build", "1.2.3.4.5 build");
    scrub("300.1.1.1", "300.1.1.1");
    scrub("W1BAW 7.074 MHz", "W1BAW 7.074 MHz");
    {
        char out[8];

        bug_line_scrub("abcdefghijkl", out, sizeof out);
        CHECK_STR(out, "abcdefg");
    }
}

static int next(void *ctx, char *out, int max)
{
    int *i = ctx;

    if (*i >= n_log)
        return 0;
    format(out, max, "%s", log_lines[(*i)++]);
    return (int)strlen(out);
}

static void builds(void)
{
    static uint8_t buf[4096];
    struct bug_report_in in;
    int at = 0, n;

    n_log = 0;
    log_lines[n_log++] = "1.000 I nav    opened NAVTEX";
    log_lines[n_log++] = "2.000 I wifi   got 192.0.2.20 from the network";
    log_lines[n_log++] = "3.000 I gps    fix FN42ab";
    log_lines[n_log++] = "4.000 W dig    RR73 heard at RR73xy";
    log_lines[n_log++] = "5.000 E dig    stack overflow in task dig";
    memset(&in, 0, sizeof in);
    in.version = "ShackBox test";
    in.page = "DIGITAL > NAVTEX";
    in.set_key[0] = "Transmit";
    in.set_val[0] = "OFF";
    in.set_key[1] = "password";
    in.set_val[1] = "hunter22";
    in.n_set = 2;
    in.secret[0] = "RR73";
    in.n_secret = 1;
    in.next_line = next;
    in.ctx = &at;
    n = bug_report_build(&in, buf, sizeof buf - 1);
    CHECK(n > 0);
    if (n <= 0)
        return;
    buf[n] = 0;
    CHECK(!memcmp(buf, "SHACKBOX-BUGREPORT 1\n", 21));
    CHECK(has((char *)buf, "[VERSION]\nShackBox test\n") != 0);
    CHECK(has((char *)buf, "page: DIGITAL > NAVTEX") != 0);
    CHECK(has((char *)buf, "Transmit: OFF") != 0);
    CHECK(has((char *)buf, "opened NAVTEX") != 0);
    CHECK(has((char *)buf, "stack overflow in task dig") != 0);
    CHECK(has((char *)buf, "got *** from") != 0);
    CHECK(has((char *)buf, "1 log line left out") != 0);
    CHECK(!has((char *)buf, "hunter22"));
    CHECK(!has((char *)buf, "192.0.2"));
    CHECK(!has((char *)buf, "FN42"));
    CHECK(!has((char *)buf, "RR73"));
    CHECK(!has((char *)buf, "password"));
    at = 0;
    CHECK_EQ(bug_report_build(&in, buf, 64), -1);  /* no room: not a cut file */
}

static uint8_t image[16 << 20];
static uint32_t home;

static void make_card(int with_home)
{
    uint32_t old;
    FILE *fp;

    if (system("rm -f bugrpt.img; mkfs.vfat -C -F 16 bugrpt.img 16384 >/dev/null") ||
        !(fp = fopen("bugrpt.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, SDP_OLD_HOME, 0x5B87, 0, &old), 0);
    CHECK_EQ(fat_write(old, WIFI_FILE, (const uint8_t *)"SSID=MadeUpNet\nPASS=MadeUpPass9\n", 32, 0, 0), 0);
    if (with_home)
        CHECK_EQ(fat_mkdir(0, SDP_NEW_HOME, 0x5B87, 0, &home), 0);
}

static int report(char *out, int room)
{
    uint32_t dir, cl, size;

    if (fat_find_in(home, SDP_D_BUGS, 1, &dir, &size) || fat_find_in(dir, SDP_BUG_FILE, 0, &cl, &size) ||
        (int)size >= room || fat_load(cl, size, (uint8_t *)out, (uint32_t)room))
        return -1;
    out[size] = 0;
    return (int)size;
}

static void card(void)
{
    static char got[BUG_FILE_MAX + 1];
    int result = 1, n1;

    n_log = 0;
    log_lines[n_log++] = "1.000 I nav    opened NAVTEX";
    log_lines[n_log++] = "2.000 I wifi   joined, given 192.0.2.20";
    make_card(1);
    CHECK_EQ(bug_card_state(0), BUG_IDLE);
    bug_card_ask();
    CHECK_EQ(bug_card_state(0), BUG_BUSY);
    bug_card_poll();
    CHECK_EQ(bug_card_state(&result), BUG_DONE);
    CHECK_EQ(result, 0);
    n1 = report(got, sizeof got);
    CHECK(n1 > 0);
    CHECK(has(got, "opened NAVTEX") != 0);
    CHECK(has(got, "page: DIGITAL > NAVTEX") != 0);
    CHECK(has(got, "SD card: line 0") != 0);
    CHECK(has(got, "receiver: BAD: line 5") != 0);
    CHECK(has(got, "satellites: line 7") != 0);
    CHECK(has(got, "power: USB") != 0);
    CHECK(has(got, "last screen capture: SCRN0007.BMP") != 0);
    CHECK(!has(got, "MadeUpPass9"));
    CHECK(!has(got, "MadeUpNet"));
    CHECK(!has(got, "192.0.2"));
    CHECK(!has(got, "RR73"));
    /* the next one replaces it (the folder there now) */
    log_lines[n_log++] = "3.000 I nav    closed NAVTEX";
    bug_card_ask();
    bug_card_poll();
    CHECK_EQ(bug_card_state(&result), BUG_DONE);
    CHECK(report(got, sizeof got) > n1);
    CHECK(has(got, "closed NAVTEX") != 0);
    /* nothing polled, nothing asked: nothing done */
    bug_card_poll();
    CHECK_EQ(bug_card_state(0), BUG_DONE);
    /* no \SHACKBOX: not written, said */
    make_card(0);
    bug_card_ask();
    bug_card_poll();
    CHECK_EQ(bug_card_state(&result), BUG_FAILED);
    CHECK_EQ(result, E_NOFILE);
}

int main(void)
{
    keep();
    scrubs();
    builds();
    card();
    return check_done("test_bug_report");
}
