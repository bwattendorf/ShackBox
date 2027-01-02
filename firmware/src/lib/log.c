/* The log (log.h): lines in a ring of LOG_SIZE bytes in RAM at RAM_LOG,
 * the oldest overwritten. The ring and its header live outside every
 * program's own memory, so BOOT.BIN and APP.BIN share them and a restart
 * keeps them. Interrupts are off while a line goes in, so any task and any
 * interrupt may write.
 *
 * The header also keeps how far the lines have reached the card
 * (log_card.c): a power-on that finds a sound ring from before (a restart
 * by the chip's own reset, a hang and a quick power cycle) keeps it, and
 * what of it never reached the card goes there first. */
#include <stdarg.h>
#include "board.h"
#include "lib.h"
#include "log.h"

#define LOG_MAGIC 0x32474F4Cu           /* "LOG2": with saved and urgent */

struct log {
    uint32_t magic, check;              /* check: ~magic ^ base_lo, a sound header */
    uint32_t head;                      /* bytes ever written */
    uint32_t base_lo, base_hi;          /* the clock when this run began */
    uint32_t hi, last;                  /* the clock's wraps, its last count */
    uint32_t saved;                     /* the bytes before this are on the card */
    uint32_t urgent;                    /* the end of the last E or W line */
};

#ifdef __arm__
#define LOG ((struct log *)RAM_LOG)
#define RING ((char *)(RAM_LOG + 64))

static uint32_t irq_save(void)
{
    uint32_t cpsr;

    __asm__ volatile("mrs %0, cpsr\n\tcpsid i" : "=r"(cpsr) :: "memory");
    return cpsr;
}

static void irq_restore(uint32_t cpsr)
{
    __asm__ volatile("msr cpsr_c, %0" :: "r"(cpsr) : "memory");
}
#else                                   /* the host tests: RAM of their own, kept as RAM_LOG is */
static uint32_t host_log_ram[(64 + LOG_SIZE) / 4];
#define LOG ((struct log *)host_log_ram)
#define RING ((char *)host_log_ram + 64)
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t cpsr) { (void)cpsr; }
#endif

/* The secrets (log_secret): never into the ring; each occurrence in a line
 * becomes stars */
static char secrets[LOG_SECRETS][LOG_SECRET_MAX + 1];

/* the clock, 64 bits: the count with the wraps above it (interrupts off) */
static uint64_t now(void)
{
    uint32_t t = ticks();

    if (t < LOG->last)
        LOG->hi++;
    LOG->last = t;
    return (uint64_t)LOG->hi << 32 | t;
}

/* the clock begins again: the times of lines from here on (interrupts off) */
static void new_base(void)
{
    uint64_t t;

    LOG->hi = 0;
    LOG->last = ticks();
    t = now();
    LOG->base_lo = (uint32_t)t;
    LOG->base_hi = (uint32_t)(t >> 32);
    LOG->check = ~LOG_MAGIC ^ LOG->base_lo;
}

/* the first whole line kept (interrupts off) */
static uint32_t oldest(void)
{
    uint32_t at;

    if (LOG->head <= LOG_SIZE)
        return 0;
    at = LOG->head - LOG_SIZE;          /* likely in the middle of a line */
    while (at != LOG->head && RING[at % LOG_SIZE] != '\n')
        at++;
    return at == LOG->head ? at : at + 1;
}

/* Lines, not what a power cut or another program left in RAM: no NUL (no
 * line has one), and hardly a control character but the line's end */
static int is_text(uint32_t from, uint32_t to)
{
    uint32_t bad = 0;

    for (uint32_t at = from; at != to; at++) {
        unsigned char c = (unsigned char)RING[at % LOG_SIZE];

        if (!c)
            return 0;
        if ((c < ' ' && c != '\n' && c != '\t' && c != '\r') || c == 0x7F)
            bad++;
    }
    return bad <= (to - from) / 64;
}

int log_ring_sound(void)
{
    uint32_t cpsr = irq_save();
    int ok = LOG->magic == LOG_MAGIC && LOG->check == (~LOG_MAGIC ^ LOG->base_lo) &&
             LOG->saved <= LOG->head && is_text(oldest(), LOG->head);

    irq_restore(cpsr);
    return ok;
}

static void put(const char *s, int n)  /* interrupts off */
{
    for (int i = 0; i < n; i++)
        RING[LOG->head++ % LOG_SIZE] = s[i];
}

void log_init(int fresh)
{
    int sound = log_ring_sound();
    uint32_t cpsr = irq_save();

    if (!sound) {                       /* a new log */
        LOG->head = LOG->saved = LOG->urgent = 0;
        LOG->magic = LOG_MAGIC;
        new_base();
    } else if (fresh) {
        /* After power-on, a sound ring is from a run that ended without
         * the power going (the chip's reset, a hang and a quick cycle): kept,
         * the part not yet on the card to go there (log_card.c). Its last
         * line ended if it was cut; the times begin again. */
        if (LOG->head && RING[(LOG->head - 1) % LOG_SIZE] != '\n')
            put("\n", 1);
        static const char mark[] = "----- power-on: the lines above are from before -----\n";

        put(mark, sizeof mark - 1);
        new_base();
    }
    irq_restore(cpsr);
}

void log_tick(void)
{
    uint32_t cpsr = irq_save();

    (void)now();
    irq_restore(cpsr);
}

uint64_t log_clock(uint32_t *run)
{
    uint32_t cpsr = irq_save();
    uint64_t t = now();

    *run = LOG->base_lo;
    irq_restore(cpsr);
    return t;
}

void log_secret(int slot, const char *text)
{
    uint32_t cpsr;
    int n = 0;

    if (slot < 0 || slot >= LOG_SECRETS)
        return;
    if (text)
        while (text[n] && n < LOG_SECRET_MAX)
            n++;
    cpsr = irq_save();
    for (int i = 0; i < n; i++)
        secrets[slot][i] = text[i];
    secrets[slot][n] = 0;
    irq_restore(cpsr);
}

const char *log_mask_name(char *out, int size, const char *name)
{
    int n = 0;

    if (size < 1)
        return out;
    if (!name || !name[0]) {
        format(out, size, "(none)");
        return out;
    }
    while (name[n])
        n++;
    /* not printable (an SSID is any bytes): '?', never a control
     * character into the ring */
    out[0] = name[0] >= 32 && name[0] < 127 ? name[0] : '?';
    if (size > 1)
        format(out + 1, size - 1, "... (%d characters)", n);
    else
        out[0] = 0;
    return out;
}

/* every secret's every occurrence in @s (@n bytes) to stars */
static void mask_secrets(char *s, int n)
{
    for (int k = 0; k < LOG_SECRETS; k++) {
        char want[LOG_SECRET_MAX + 1];
        uint32_t cpsr = irq_save();
        int len = 0;

        while ((want[len] = secrets[k][len]) != 0)
            len++;
        irq_restore(cpsr);
        if (len < LOG_SECRET_MIN)
            continue;
        for (int i = 0; i + len <= n; i++) {
            int j = 0;

            while (j < len && s[i + j] == want[j])
                j++;
            if (j == len) {
                for (j = 0; j < len; j++)
                    s[i + j] = '*';
                i += len - 1;
            }
        }
    }
}

void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    static const char letter[] = "EWID";
    char s[LOG_LINE_MAX];               /* 128 bytes in hex, with room */
    va_list ap;
    uint32_t cpsr, ms;
    int n;

    if (LOG->magic != LOG_MAGIC)        /* log_init() not called yet */
        log_init(1);
    cpsr = irq_save();
    ms = (uint32_t)((now() - ((uint64_t)LOG->base_hi << 32 | LOG->base_lo)) / TICKS_PER_MS);
    irq_restore(cpsr);

    n = format(s, sizeof s - 1, "%5u.%03u %c %6s ", (unsigned)(ms / 1000), (unsigned)(ms % 1000),
               letter[level & 3], tag);
    va_start(ap, fmt);
    n += vformat(s + n, sizeof s - 1 - n, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof s - 2)
        n = sizeof s - 2;
    while (n && s[n - 1] == '\n')       /* the log ends the line itself */
        n--;
    s[n++] = '\n';
    mask_secrets(s, n);

    cpsr = irq_save();
    put(s, n);
    if (level <= LOG_WARN)              /* to the card at once (log_card.c) */
        LOG->urgent = LOG->head;
    irq_restore(cpsr);
}

uint32_t log_oldest(void)
{
    uint32_t cpsr = irq_save(), at = oldest();

    irq_restore(cpsr);
    return at;
}

int log_read_line(uint32_t *from, char *out, int max)
{
    uint32_t cpsr = irq_save();
    int n = 0;

    if (LOG->head - *from > LOG_SIZE)   /* overwritten meanwhile */
        *from = oldest();
    while (*from != LOG->head) {
        char ch = RING[(*from)++ % LOG_SIZE];

        if (n < max - 1)
            out[n++] = ch;
        if (ch == '\n')
            break;
    }
    irq_restore(cpsr);
    out[n] = 0;
    return n;
}

uint32_t log_head(void)
{
    return LOG->head;
}

uint32_t log_saved(void)
{
    return LOG->saved;
}

void log_set_saved(uint32_t at)
{
    uint32_t cpsr = irq_save();

    if (at - LOG->saved <= LOG->head - LOG->saved)  /* forward, not past the head */
        LOG->saved = at;
    irq_restore(cpsr);
}

int log_urgent(void)
{
    uint32_t cpsr = irq_save();
    int u = LOG->urgent - LOG->saved - 1 < LOG->head - LOG->saved;   /* saved < urgent <= head */

    irq_restore(cpsr);
    return u;
}

enum log_level log_line_level(const char *line)
{
    /* "%5u.%03u %c": the letter after the time */
    const char *p = line;

    while (*p == ' ')
        p++;
    while (*p && *p != ' ')
        p++;
    switch (p[0] ? p[1] : 0) {
    case 'E': return LOG_ERROR;
    case 'W': return LOG_WARN;
    case 'D': return LOG_DEBUG;
    default:  return LOG_INFO;
    }
}
