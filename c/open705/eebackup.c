/* A backup of the two settings/calibration EEPROMs (IC705 and IC706, 128 KB
 * each) to \IC-705 on the SD card, made at start when the card has none.
 *
 * MIT licence, W1BAW (ShackBox, on Open705). Read only: it uses Open705's
 * eeprom_read() (drivers/eeprom.c), which never writes the chips.
 *
 *   EEPR705.BIN, EEPR706.BIN   each chip's own bytes, in chip address order
 *                              (what a programmer writes back)
 *   EEPROM.TXT                 what was saved: sizes and CRC-32s
 *
 * The stock firmware's 256 KB space is 64-byte stripes, IC705 and IC706 in
 * turn: logical address A is chip (A >> 6) & 1, chip address
 * (A >> 7) << 6 | (A & 63) (eeprom.c). Each chip is read into RAM, then read
 * again and compared by CRC-32; only two equal reads are written. Files
 * already on the card are never replaced, so the first copy (taken before
 * anything else ran) is the one kept. Runs from the remote task, which owns
 * the card.
 *
 * Weekly copies: once a boot, when the GPS has the date, each chip is
 * compared (CRC-32) with its newest copy on the card; if it changed and the
 * newest dated copy of that chip is at least 7 days old (or there is none
 * yet), it is saved as a dated copy, A<YYMMDD>.BIN for IC705 and
 * B<YYMMDD>.BIN for IC706 (e.g. A261216.BIN), with that date on the file.
 * The first copy is never touched; dated copies are never deleted. */
#include "eebackup.h"
#include "eeprom.h"
#include "errors.h"
#include "fat.h"
#include "gps.h"
#include "lib.h"
#include "remote.h"

#define CHIP_SIZE (EEPROM_SIZE / 2)
#define STRIPE    64
#define DATE      0x5B87                /* no clock yet: as settings.c */

static const char *const names[2] = { "EEPR705.BIN", "EEPR706.BIN" };
static uint8_t chip_buf[CHIP_SIZE] __attribute__((aligned(4)));
static int done, weekly_done;

/* chip @c's bytes into chip_buf; its CRC-32 in *crc; 0 or -1 */
static int read_chip(int c, uint32_t *crc)
{
    for (uint32_t at = 0; at < CHIP_SIZE; at += STRIPE) {
        uint32_t a = (at >> 6) << 7 | (uint32_t)c << 6;

        if (eeprom_read(a, chip_buf + at, STRIPE))
            return -1;
    }
    *crc = crc32(chip_buf, CHIP_SIZE);
    return 0;
}

/* chip @c read again, a stripe at a time, without touching chip_buf */
static int crc_again(int c, uint32_t *crc)
{
    uint8_t s[STRIPE];
    uint32_t r = 0;

    for (uint32_t at = 0; at < CHIP_SIZE; at += STRIPE) {
        uint32_t a = (at >> 6) << 7 | (uint32_t)c << 6;

        if (eeprom_read(a, s, STRIPE))
            return -1;
        r = crc32_more(r, s, STRIPE);
    }
    *crc = r;
    return 0;
}

static int first_copy(void)
{
    uint32_t cl, size, crc[2];
    int have = 0, r;
    char text[256] __attribute__((aligned(4)));

    for (int c = 0; c < 2; c++)
        if (!fat_find_in(ic705_dir, names[c], 0, &cl, &size) && size == CHIP_SIZE)
            have |= 1 << c;
    for (int c = 0; c < 2; c++) {
        uint32_t again;

        if (have >> c & 1)
            continue;
        if (read_chip(c, &crc[c]) || crc_again(c, &again)) {
            say("EEPROM backup: the EEPROM did not answer, nothing saved\n");
            return E_NOFILE;
        }
        if (again != crc[c]) {
            say("EEPROM backup: two reads of %s differ, nothing saved\n", names[c]);
            return E_NOFILE;
        }
        if ((r = fat_write(ic705_dir, names[c], chip_buf, CHIP_SIZE, DATE, 0))) {
            say("EEPROM backup: %s not written (%d)\n", names[c], r);
            return r;
        }
        say("EEPROM backup: %s saved, CRC-32 %08lx\n", names[c], (unsigned long)crc[c]);
    }
    if (have == 0) {
        int n = format(text, sizeof text,
                       "IC-705 EEPROM backup (ShackBox)\r\n"
                       "EEPR705.BIN %lu bytes CRC-32 %08lx\r\n"
                       "EEPR706.BIN %lu bytes CRC-32 %08lx\r\n"
                       "Keep copies off the radio. Read only; never written to the chips.\r\n",
                       (unsigned long)CHIP_SIZE, (unsigned long)crc[0],
                       (unsigned long)CHIP_SIZE, (unsigned long)crc[1]);
        fat_write(ic705_dir, "EEPROM.TXT", (const uint8_t *)text, (uint32_t)n, DATE, 0);
    }
    return 0;
}

/* days since 2000-03-01 style civil count; only differences are used */
static long days(int y, int m, int d)
{
    y += 2000;
    if (m <= 2)
        y--, m += 12;
    return 365L * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + d;
}

struct newest {
    char letter;
    long day;                           /* -1: no dated copy */
    char name[13];
};

static int two(const char *p)
{
    if (p[0] < '0' || p[0] > '9' || p[1] < '0' || p[1] > '9')
        return -1;
    return (p[0] - '0') * 10 + (p[1] - '0');
}

static void find_newest(const char *name, uint32_t size, int is_dir, void *ctx)
{
    struct newest *n = ctx;
    int y, m, d;

    if (is_dir || size != CHIP_SIZE || name[0] != n->letter || strlen(name) != 11 ||
        memcmp(name + 7, ".BIN", 4))
        return;
    y = two(name + 1), m = two(name + 3), d = two(name + 5);
    if (y < 0 || m < 1 || m > 12 || d < 1 || d > 31)
        return;
    if (days(y, m, d) > n->day) {
        n->day = days(y, m, d);
        memcpy(n->name, name, 12);
    }
}

/* the CRC-32 of file @name in \IC-705 (loaded through chip_buf); 0 or -1 */
static int file_crc(const char *name, uint32_t *crc)
{
    uint32_t cl, size;

    if (fat_find_in(ic705_dir, name, 0, &cl, &size) || size != CHIP_SIZE ||
        fat_load(cl, size, chip_buf, sizeof chip_buf))
        return -1;
    *crc = crc32(chip_buf, CHIP_SIZE);
    return 0;
}

static int weekly_copy(void)
{
    long today = days(gps.year, gps.month, gps.day);
    uint16_t fdate = (uint16_t)((gps.year + 20) << 9 | gps.month << 5 | gps.day);

    for (int c = 0; c < 2; c++) {
        struct newest n = { (char)('A' + c), -1, "" };
        uint32_t last, now, again;
        char name[13];
        int r;

        fat_dir(ic705_dir, find_newest, &n);
        if (n.day >= 0 && today - n.day < 7)
            continue;                   /* a dated copy this week already */
        if (file_crc(n.day >= 0 ? n.name : names[c], &last))
            continue;                   /* nothing to compare with */
        if (read_chip(c, &now) || crc_again(c, &again) || again != now) {
            say("EEPROM backup: weekly read of chip %c failed, nothing saved\n", n.letter);
            return E_NOFILE;
        }
        if (now == last)
            continue;                   /* unchanged since the newest copy */
        format(name, sizeof name, "%c%02d%02d%02d.BIN", n.letter, gps.year % 100, gps.month,
               gps.day);
        if ((r = fat_write(ic705_dir, name, chip_buf, CHIP_SIZE, fdate, 0))) {
            say("EEPROM backup: %s not written (%d)\n", name, r);
            return r;
        }
        say("EEPROM backup: changed since the last copy, %s saved\n", name);
    }
    return 0;
}

int eebackup_poll(void)
{
    int r = 0;

    if (!ic705_dir)
        return E_NOFILE;
    if (!done) {
        done = 1;
        if ((r = first_copy()))
            return r;
    }
    if (!weekly_done && gps.time_ok && gps.year >= 26 && gps.month >= 1 && gps.month <= 12 &&
        gps.day >= 1 && gps.day <= 31) {
        weekly_done = 1;
        r = weekly_copy();
    }
    return r;
}
