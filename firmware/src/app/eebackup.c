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
 * again and compared stripe by stripe; only two equal reads are written.
 * Files already on the card are never replaced, so the first copy is the
 * one kept. Runs from the remote task, which owns the card.
 *
 * Weekly copies: once a boot, when the GPS has the date, each chip is
 * compared (CRC-32) with its newest copy on the card; if it changed and the
 * newest dated copy of that chip is at least 7 days old (or there is none
 * yet), it is saved as a dated copy, A<YYMMDD>.BIN for IC705 and
 * B<YYMMDD>.BIN for IC706 (e.g. A261216.BIN), with that date on the file.
 * The first copy is never touched; dated copies are never deleted.
 *
 * The weekly check reads both chips again (some 26 s), so it is made at
 * most once a week: EECHECK.TXT holds the GPS date of the last one that
 * found each chip saved (unchanged, a dated copy made, or its first copy
 * made this boot), and while that is less than 7 days ago the chips are
 * not read. A chip whose first copy was made this boot was just read
 * twice: its weekly read is left out.
 *
 * Time: the pins are driven by hand at about 100 kHz (i2c.c), some 95 us a
 * byte, so a 64-byte stripe takes about 6.5 ms and a whole chip some 13 s
 * of busy waiting. So the work goes a stripe at a time, EEBACKUP_SLICE_MS
 * of it a call, then as long again for the other tasks of the remote
 * task's priority (and the remote task's own: USB, the console, the other
 * card polls); not before the radio has started (eebackup_hold). The chip
 * being read (128 KB) is in the heap only while it is read and written. */
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "eebackup.h"
#include "eeprom.h"
#include "errors.h"
#include "fat.h"
#include "gps.h"
#include "lib.h"
#define LOG_TAG "card"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"

#define CHIP_SIZE (EEPROM_SIZE / 2)
#define STRIPE    64
#define DATE      0x5B87                /* no clock yet: as settings.c */
#define SLICE     pdMS_TO_TICKS(EEBACKUP_SLICE_MS)

enum { FIRST, WEEKLY };
enum { UNKNOWN, KEPT, SAVED, UNCHANGED, FAILED, JUST_SAVED };

volatile int eebackup_hold;

static const char *const names[2] = { SDP_EEPR705, SDP_EEPR706 };
static const char checked_name[] = SDP_EECHECK;
static int checked_written;             /* EECHECK.TXT written this boot */
static int not_due;                     /* the weekly check skipped: EECHECK.TXT's date ... */
static int last_y, last_m, last_d;      /* ... this, less than a week ago */
static uint8_t *chip_buf;               /* CHIP_SIZE from the heap while a chip is read */
static int done, weekly_done;
static unsigned todo;                   /* bit c: chip c's first copy; bit 2 + c: its weekly check */
static int note;                        /* EEPROM.TXT, once both first copies are made */
static uint32_t first_crc[2];
static int wk_y, wk_m, wk_d;            /* the GPS date the weekly check took; wk_y 26 for 2026 */
static TickType_t rested;               /* when the last slice ended */
static int resting;                     /* the other tasks' turn, from @rested */
static int no_room_said, room_wait;   /* no room for the buffer: asked again a second on */

static struct {
    int on, kind, chip, pass, differ;   /* pass 1: into chip_buf; 2: compared with it */
    uint32_t at, crc, last;             /* the next stripe; pass 1's CRC; the copy's */
    char name[13];                      /* the newest copy (weekly) */
} job;

/* for "info" */
static int state[2], weekly_state[2];
static char dated[13];                  /* the last dated copy made this boot */
static TickType_t began, ended;

/* days since a fixed day (civil calendar); only differences are used */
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
        fat_load(cl, size, chip_buf, CHIP_SIZE))
        return -1;
    *crc = crc32(chip_buf, CHIP_SIZE);
    return 0;
}

/* the FAT date of the weekly check's GPS date (from 1980) */
static uint16_t wk_date(void)
{
    return (uint16_t)((wk_y + 20) << 9 | wk_m << 5 | wk_d);
}

/* EECHECK.TXT's date (YYMMDD at its start) into last_y/m/d: 0, or -1 if
 * there is none or it is not one */
static __attribute__((noinline)) int read_checked(void)
{
    uint8_t text[512] __attribute__((aligned(4)));  /* fat_load: whole sectors */
    uint32_t cl, size;
    int y, m, d;

    if (fat_find_in(ic705_dir, checked_name, 0, &cl, &size) || size < 6 || size > sizeof text ||
        fat_load(cl, size, text, sizeof text))
        return -1;
    y = two((char *)text), m = two((char *)text + 2), d = two((char *)text + 4);
    if (y < 0 || m < 1 || m > 12 || d < 1 || d > 31)
        return -1;
    last_y = y, last_m = m, last_d = d;
    return 0;
}

/* EECHECK.TXT with the weekly check's date: both chips found saved */
static void write_checked(void)
{
    char text[64] __attribute__((aligned(4)));
    int n = format(text, sizeof text, "%02d%02d%02d\r\nIC-705 EEPROM backup last checked (ShackBox)\r\n",
                   wk_y, wk_m, wk_d);
    int r = fat_done(fat_write(ic705_dir, checked_name, (const uint8_t *)text, (uint32_t)n, wk_date(), 0));

    if (r)
        LOGW("eebackup: %s not written (%d)", checked_name, r);
}

static void give_back(void)
{
    if (chip_buf)
        vPortFree(chip_buf);
    chip_buf = 0;
}

/* the job over: its bit off todo, the buffer given back */
static void end_job(void)
{
    todo &= ~(1u << (job.kind == WEEKLY ? 2 + job.chip : job.chip));
    job.on = 0;
    give_back();
    if (!todo)
        ended = xTaskGetTickCount();
}

/* the first copies: what is on the card already */
static void plan_first(void)
{
    uint32_t cl, size;

    note = 1;
    for (int c = 0; c < 2; c++) {
        if (!fat_find_in(ic705_dir, names[c], 0, &cl, &size) && size == CHIP_SIZE) {
            state[c] = KEPT;
            note = 0;
            LOGI("eebackup: %s kept (on the card already)", names[c]);
        } else {
            todo |= 1u << c;
        }
    }
}

static void write_note(void)
{
    char text[256] __attribute__((aligned(4)));
    int n = format(text, sizeof text,
                   "IC-705 EEPROM backup (ShackBox)\r\n"
                   "EEPR705.BIN %lu bytes CRC-32 %08lx\r\n"
                   "EEPR706.BIN %lu bytes CRC-32 %08lx\r\n"
                   "Keep copies off the radio. Read only; never written to the chips.\r\n",
                   (unsigned long)CHIP_SIZE, (unsigned long)first_crc[0],
                   (unsigned long)CHIP_SIZE, (unsigned long)first_crc[1]);

    fat_done(fat_write(ic705_dir, SDP_EEPROM_TXT, (const uint8_t *)text, (uint32_t)n, DATE, 0));
}

/* the next job of todo under way: 1; 0 if none is left (those not needed
 * were dropped); 2 if there is no room for the buffer now */
static int start_job(void)
{
    for (;;) {
        struct newest n;
        int b, c;

        if (!todo)
            return 0;
        for (b = 0; !(todo >> b & 1); b++)
            ;
        c = b & 1;
        memset(&job, 0, sizeof job);
        job.kind = b < 2 ? FIRST : WEEKLY;
        job.chip = c;
        if (job.kind == WEEKLY && state[c] == SAVED) {
            weekly_state[c] = JUST_SAVED;   /* read twice this boot already */
            end_job();
            continue;
        }
        if (job.kind == WEEKLY) {
            n.letter = (char)('A' + c), n.day = -1, n.name[0] = 0;
            fat_dir(ic705_dir, find_newest, &n);
            if (n.day >= 0 && days(wk_y, wk_m, wk_d) - n.day < 7) {
                end_job();              /* a dated copy this week already */
                continue;
            }
            memcpy(job.name, n.day >= 0 ? n.name : names[c], 12);
            job.name[12] = 0;
        }
        if (!chip_buf) {
            if (!heap_room(CHIP_SIZE)) {
                if (!no_room_said)
                    LOGW("eebackup: no room for %u bytes now (%u free); trying again",
                         (unsigned)CHIP_SIZE, (unsigned)xPortGetFreeHeapSize());
                no_room_said = room_wait = 1;
                return 2;
            }
            if (!(chip_buf = pvPortMalloc(CHIP_SIZE))) {
                room_wait = 1;
                return 2;
            }
            room_wait = 0;
        }
        if (job.kind == WEEKLY && file_crc(job.name, &job.last)) {
            end_job();                  /* nothing to compare with */
            continue;
        }
        if (!began)
            began = xTaskGetTickCount();
        job.on = 1;
        job.pass = 1;
        return 1;
    }
}

/* one stripe of the job; 0, or -1 if the EEPROM did not answer */
static int step(void)
{
    uint32_t a = (job.at >> 6) << 7 | (uint32_t)job.chip << 6;
    uint8_t s[STRIPE] __attribute__((aligned(4)));

    if (job.pass == 1) {
        if (eeprom_read(a, chip_buf + job.at, STRIPE))
            return -1;
        job.crc = crc32_more(job.crc, chip_buf + job.at, STRIPE);
    } else {
        if (eeprom_read(a, s, STRIPE))
            return -1;
        job.differ |= memcmp(s, chip_buf + job.at, STRIPE) != 0;
    }
    job.at += STRIPE;
    return 0;
}

/* a pass at its end: the next, or the job's end; 0 or an E_ code */
static int pass_done(void)
{
    char name[13];
    uint16_t fdate;
    int r;

    job.at = 0;
    if (job.kind == WEEKLY && job.pass == 1 && job.crc == job.last) {
        weekly_state[job.chip] = UNCHANGED;     /* as its newest copy: nothing to save */
        end_job();
        return 0;
    }
    if (job.pass == 1) {
        job.pass = 2;
        return 0;
    }
    if (job.differ) {
        if (job.kind == FIRST) {
            LOGW("eebackup: two reads of %s differ, nothing saved", names[job.chip]);
            state[job.chip] = FAILED;
            todo &= ~3u, note = 0;
        } else {
            LOGW("eebackup: weekly read of chip %c failed, nothing saved", 'A' + job.chip);
            weekly_state[job.chip] = FAILED;
            todo &= ~12u;
        }
        end_job();
        return E_NOFILE;
    }
    if (job.kind == FIRST) {
        if ((r = fat_done(fat_write(ic705_dir, names[job.chip], chip_buf, CHIP_SIZE, DATE, 0)))) {
            LOGW("eebackup: %s not written (%d)", names[job.chip], r);
            state[job.chip] = FAILED;
            todo &= ~3u, note = 0;
            end_job();
            return r;
        }
        first_crc[job.chip] = job.crc;
        state[job.chip] = SAVED;
        LOGI("eebackup: %s saved, %u bytes, CRC %08lx", names[job.chip], (unsigned)CHIP_SIZE,
             (unsigned long)job.crc);
        end_job();
        if (note && !(todo & 3u)) {
            write_note();
            note = 0;
        }
        return 0;
    }
    format(name, sizeof name, "%c%02d%02d%02d.BIN", 'A' + job.chip, wk_y % 100, wk_m, wk_d);
    fdate = wk_date();
    if ((r = fat_done(fat_write(ic705_dir, name, chip_buf, CHIP_SIZE, fdate, 0)))) {
        LOGW("eebackup: %s not written (%d)", name, r);
        weekly_state[job.chip] = FAILED;
        todo &= ~12u;
        end_job();
        return r;
    }
    weekly_state[job.chip] = SAVED;
    memcpy(dated, name, sizeof dated);
    LOGI("eebackup: dated copy %s, %u bytes, CRC %08lx (changed since %s)", name,
         (unsigned)CHIP_SIZE, (unsigned long)job.crc, job.name);
    end_job();
    return 0;
}

/* chip @c found saved by this boot's weekly check */
static int weekly_ok(int c)
{
    return weekly_state[c] == UNCHANGED || weekly_state[c] == SAVED || weekly_state[c] == JUST_SAVED;
}

int eebackup_poll(void)
{
    TickType_t t0 = xTaskGetTickCount();

    if (!ic705_dir)
        return E_NOFILE;
    if (eebackup_hold && t0 < pdMS_TO_TICKS(EEBACKUP_HOLD_MS))
        return 1;                       /* the radio is starting */
    if (resting && t0 - rested < SLICE)
        return 1;                       /* the other tasks' turn */
    resting = 0;
    if (room_wait && t0 - rested < pdMS_TO_TICKS(1000))
        return 1;                       /* no room for the buffer a moment ago */
    if (!done) {
        done = 1;
        plan_first();
    }
    if (!weekly_done && gps.time_ok && gps.year >= 2026 && gps.year < 2100 && gps.month >= 1 &&
        gps.month <= 12 && gps.day >= 1 && gps.day <= 31) {
        weekly_done = 1;
        /* gps.year is 2000 + (gps.h); wk_y the two digits, as the file
         * names, days() and the FAT date (from 1980: + 20) take it */
        wk_y = gps.year - 2000, wk_m = gps.month, wk_d = gps.day;
        weekly_state[0] = weekly_state[1] = UNKNOWN;
        checked_written = 0;
        not_due = !read_checked() && days(wk_y, wk_m, wk_d) - days(last_y, last_m, last_d) >= 0 &&
                  days(wk_y, wk_m, wk_d) - days(last_y, last_m, last_d) < 7;
        if (not_due)
            LOGI("eebackup: weekly check not due (last 20%02d-%02d-%02d)", last_y, last_m, last_d);
        else
            todo |= 12u;
    }
    for (;;) {
        int r;

        if (!job.on && (r = start_job()) != 1) {
            if (!r && weekly_done && !not_due && !checked_written && weekly_ok(0) && weekly_ok(1)) {
                checked_written = 1;
                write_checked();
            }
            rested = xTaskGetTickCount();
            return r == 2 ? 1 : 0;      /* no room yet: later; or all done */
        }
        if (step()) {
            if (job.kind == FIRST) {
                LOGW("eebackup: the EEPROM did not answer, nothing saved");
                state[job.chip] = FAILED;
                todo &= ~3u, note = 0;
            } else {
                LOGW("eebackup: weekly read of chip %c failed, nothing saved", 'A' + job.chip);
                weekly_state[job.chip] = FAILED;
                todo &= ~12u;
            }
            end_job();
            return E_NOFILE;
        }
        if (job.at == CHIP_SIZE && (r = pass_done()))
            return r;
        if ((job.on || todo) && xTaskGetTickCount() - t0 >= SLICE) {
            rested = xTaskGetTickCount();
            resting = 1;
            return 1;
        }
    }
}

void eebackup_info(void)
{
    static const char *const word[] = { "not looked at", "kept", "saved", "unchanged", "failed",
                                        "first copy just made" };

    say("EEPROM backup: %s %s, %s %s", names[0], word[state[0]], names[1], word[state[1]]);
    if (weekly_done && not_due) {
        say("; weekly check not due (GPS date 20%02d-%02d-%02d, last 20%02d-%02d-%02d)", wk_y, wk_m,
            wk_d, last_y, last_m, last_d);
    } else if (weekly_done) {
        say("; weekly check (GPS date 20%02d-%02d-%02d):", wk_y, wk_m, wk_d);
        for (int c = 0; c < 2; c++)
            say("%s %c %s", c ? "," : "", 'A' + c,
                todo >> (2 + c) & 1 ? "to do" : weekly_state[c] ? word[weekly_state[c]] : "not due");
    }
    if (dated[0])
        say("; dated copy %s", dated);
    if (job.on)
        say("; reading %s, pass %d, %lu%%", job.kind == FIRST ? names[job.chip] : "for the weekly copy",
            job.pass, (unsigned long)(job.at * 100 / CHIP_SIZE));
    else if (eebackup_hold)
        say("; waiting for the radio to start");
    if (began)
        say("; %s %lu s", job.on || todo ? "at work for" : "took",
            (unsigned long)(((job.on || todo ? xTaskGetTickCount() : ended) - began) /
                            pdMS_TO_TICKS(1000)));
    say("\n");
}
