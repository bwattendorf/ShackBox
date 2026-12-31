/* The host tests' stand-ins for the hardware and for what the radio's
 * programs link besides the file under test (host.h). The weak ones a test
 * may replace with its own. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "FreeRTOS.h"
#include "host.h"
#include "lib.h"
#include "log.h"

#define WEAK __attribute__((weak))

/* ---------------------------------------------------------- registers */

#define CELLS 1024

static struct { uint32_t addr, used; uint32_t value; } cells[CELLS];
static int cells_used;

volatile void *host_reg(uint32_t addr)
{
    unsigned i = (addr * 2654435761u) % CELLS;

    while (cells[i].used && cells[i].addr != addr)
        i = (i + 1) % CELLS;
    if (!cells[i].used) {
        if (++cells_used == CELLS) {
            printf("host_reg: more than %d register addresses\n", CELLS - 1);
            exit(2);
        }
        cells[i].used = 1, cells[i].addr = addr;
    }
    return &cells[i].value;
}

uint32_t host_ticks;
TickType_t host_rtos_ticks;         /* FreeRTOS.h */

/* --------------------------------------------------------------- text */

char host_text[4096];
static int text_len;

void host_text_clear(void)
{
    text_len = 0;
    host_text[0] = 0;
}

static void add_text(const char *fmt, va_list ap)
{
    if (text_len < (int)sizeof host_text - 1)
        text_len += vformat(host_text + text_len, sizeof host_text - text_len, fmt, ap);
}

int host_text_has(const char *s)
{
    for (const char *p = host_text; *p; p++) {
        int i = 0;

        while (s[i] && p[i] == s[i])
            i++;
        if (!s[i])
            return 1;
    }
    return !*s;
}

WEAK void say(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    add_text(fmt, ap);
    va_end(ap);
}

WEAK void fail(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    add_text(fmt, ap);
    va_end(ap);
}

WEAK void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    add_text(fmt, ap);
    va_end(ap);
}

/* the card, as remote/card.c has it */
WEAK uint32_t ic705_dir;
WEAK char card_info[40] = "not read";

/* ------------------------------------------------------- SD, EEPROM */

static uint8_t *card;
static uint32_t card_sectors;
static uint32_t fail_lo, fail_n;
static int fail_state;                  /* 0 none, 1 watching, 2 the next fails, 3 it has,
                                         * 4 counting writes to fail_lo */
static uint32_t rfail_lo, rfail_n;      /* a read error: the rfail_n'th read of rfail_lo */
static int rfail_done;
static uint32_t rfail_more;             /* ... and as many after it */
static int fail_written;                /* the failing write done all the same */
static int all_write_fail;              /* every write fails (writefail) */
static int all_read_fail;               /* every read fails (readfail) */

static long cut_after = -1, fail_one = -1, writes_n;

void host_card_cut_after(long n)
{
    cut_after = n;
    fail_one = -1;
    writes_n = 0;
}

void host_card_fail_one(long n)
{
    host_card_cut_after(-1);
    fail_one = n;
}

long host_card_writes(void)
{
    return writes_n;
}

void host_card(uint8_t *image, uint32_t size)
{
    card = image;
    card_sectors = size / 512;
    fail_state = 0;
    fail_written = 0;
    rfail_n = 0;
    rfail_done = 0;
    rfail_more = 0;
    all_write_fail = 0;
    host_card_cut_after(-1);
    all_read_fail = 0;
}

void host_card_all_write_fail(int on)
{
    all_write_fail = on;
}

void host_card_all_read_fail(int on)
{
    all_read_fail = on;
}

void host_card_fail_read(uint32_t sector, uint32_t nth)
{
    rfail_lo = sector;
    rfail_n = nth;
    rfail_done = 0;
    rfail_more = 0;
}

void host_card_fail_reads(uint32_t n)
{
    rfail_more = n ? n - 1 : 0;
}

int host_card_read_failed(void)
{
    return rfail_done;
}

void host_card_fail_after(uint32_t lo, uint32_t n)
{
    fail_lo = lo;
    fail_n = n;
    fail_state = n ? 1 : 0;
}

void host_card_fail_write(uint32_t sector, uint32_t nth)
{
    fail_lo = sector;
    fail_n = nth;
    fail_state = nth ? 4 : 0;
}

void host_card_fail_written(int on)
{
    fail_written = on;
}

int host_card_failed(void)
{
    return fail_state == 3;
}

WEAK int sd_read(uint32_t sector, uint32_t count, void *buffer)
{
    if (!card || sector + count > card_sectors)
        return -3;                      /* E_CARD */
    if (all_read_fail)
        return -3;                      /* a card gone bad: every read fails */
    if (rfail_n && sector <= rfail_lo && rfail_lo < sector + count && !--rfail_n) {
        rfail_done = 1;
        if (rfail_more) {
            rfail_more--;
            rfail_n = 1;
        }
        return -3;                      /* the read error */
    }
    memcpy(buffer, card + sector * 512, count * 512);
    return 0;
}

WEAK int sd_write(uint32_t sector, uint32_t count, const void *buffer)
{
    if (!card || sector + count > card_sectors)
        return -3;
    if (writes_n++ >= cut_after && cut_after >= 0)
        return -3;                      /* no power */
    if (fail_one >= 0 && writes_n == fail_one + 1)
        return -3;                      /* that write only */
    if (all_write_fail)
        return -3;                      /* a full, write-protected or dying card */
    if (fail_state == 2 || (fail_state == 4 && sector <= fail_lo && fail_lo < sector + count &&
                            !--fail_n)) {
        fail_state = 3;
        if (fail_written)
            memcpy(card + sector * 512, buffer, count * 512);
        return -3;                      /* the one write error */
    }
    if (fail_state == 1 && sector < fail_lo + fail_n && sector + count > fail_lo)
        fail_state = 2;
    memcpy(card + sector * 512, buffer, count * 512);
    return 0;
}

static const uint8_t *eeprom;

void host_eeprom(const uint8_t *image)
{
    eeprom = image;
}

WEAK int eeprom_read(uint32_t addr, uint8_t *buf, int n)
{
    if (!eeprom || addr + n > 0x40000)
        return -1;
    memcpy(buf, eeprom + addr, n);
    return 0;
}

/* ------------------------------------------------------------- checks */

int host_checks, host_failed;

int host_same(const char *a, const char *b)
{
    if (!a || !b)
        return a == b;
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

void host_say_failed(const char *file, int line, const char *what, const char *got)
{
    printf("%s:%d: failed: %s\n", file, line, what);
}

void host_say_str(const char *file, int line, const char *what, const char *got,
                  const char *want)
{
    printf("%s:%d: %s is \"%s\", not \"%s\"\n", file, line, what, got ? got : "(null)",
           want ? want : "(null)");
}

void host_say_differ(const char *file, int line, const char *what, long long got, long long want)
{
    printf("%s:%d: %s is %lld (%#llx), not %lld (%#llx)\n", file, line, what, got,
           (unsigned long long)got, want, (unsigned long long)want);
}

int check_done(const char *name)
{
    printf("%-14s %4d checks, %d failed\n", name, host_checks, host_failed);
    return host_failed != 0;
}
