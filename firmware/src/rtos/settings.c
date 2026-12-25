/* A program's own settings on the card, never in the radio's EEPROM
 * (docs/card.md, Settings). Two files of one layout, written in turn:
 *
 *   0   "IC705SET"
 *   8   u16 version     of the layout: 3 since int17 (below)
 *   10  u16 size        of the data after the header
 *   12  u32 count       saves so far; the higher one wins
 *   16  u32 crc32       of the data
 *   20  data            struct settings
 *
 * Saved when the program stops, and SETTINGS_SAVE_DELAY_MS after the last
 * change (a knob turned): a few writes, not one a step, to spare the card.
 * SETTINGS_COPY, a third file of the same layout, is written and read
 * only when asked (SET > SD Card). */
#define LOG_TAG "set"
#include <stddef.h>
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "settings.h"

/* Version 3: int17's layout (docs/SETTINGS_MAP.md). Version 1 files were
 * written by every build before int16, and by test branches that each put
 * their own fields from byte 424 (412 on some) on: so only a version 1
 * file's first V1_KEEP bytes are read (the common layout and upstream's
 * keyer, 412..423), and every field from 424 on starts at its default,
 * as for a shorter file: a test branch's byte can never turn on what an
 * int16 field there means (the hotspot's RELAY, RF TX).
 * Version 2 files were written by int16 (728 bytes) and by branches that
 * each appended their own fields from byte 728 (cloud/settings-voice2 744,
 * cloud/settings-digital2 884 bytes, other meanings there): so only a
 * version 2 file's first V2_KEEP bytes are read, int16's whole layout,
 * except the xmas-morse branch's 760-byte file, whose 728..759 are the
 * Start-up Morse bytes exactly as here (V2_MORSE). */
#define VERSION  3
#define V1_KEEP  424
#define V2_KEEP  728
#define V2_MORSE 760
#define HEADER  20
#define DATE    0x5B87                  /* 2025-12-07: no clock yet */

static const char *const names[2] = { SDP_SETTINGS, SDP_SETTINGS_B };

static struct settings now = {
    .starts = 0,
    .bt_af = 0x33,                      /* stock's (its 52808033 at the start) */
    .fpga_choice = FPGA_CHOICE_DEFAULT, /* Open705's FPGA; a file's own byte over it */
};
static int unread;                      /* a file there, not good, and no good one (settings_unread) */
static struct { uint32_t seq; uint8_t mark; } cp_in[2];     /* each file's cp_seq and cp_mark; 0 none or bad */
static volatile int cp_soon;            /* cp_seq to be saved at the next turn */
static int failing;                     /* the last save the card did not take: said once */
static int loaded;                      /* the card was read: saving is possible */
static volatile int ready;              /* ... and the settings hold what it had (settings_ready) */
static int from = -1;                   /* names[] it came from; -1 the defaults */
static uint32_t counts[2];              /* each file's count, 0 if none or bad */
static uint8_t buf[1024] __attribute__((aligned(4)));  /* one file (the header and the struct): whole sectors */
/* an older program (buffer 512) refuses a file this one saves: it starts on
 * its defaults, Transmit OFF (docs/SETTINGS_MAP.md) */
_Static_assert(HEADER + sizeof(struct settings) <= sizeof buf, "a settings file fits buf");
/* what the file loaded had after this program's struct (a newer program's
 * fields; ShackBox and its card apps share the file): saved back as it was */
static uint8_t more[sizeof buf - HEADER - sizeof(struct settings) + 1];
static uint32_t more_n;
static int held;                        /* the copy loaded: no change taken until the next start */
static int dirty;                       /* changed since the last save */
static TickType_t changed;              /* when, the last time */

static uint32_t le(const uint8_t *p, int n)
{
    uint32_t v = 0;

    while (n--)
        v = v << 8 | p[n];
    return v;
}

static void put_le(uint8_t *p, uint32_t v, int n)
{
    for (int i = 0; i < n; i++, v >>= 8)
        p[i] = v;
}

/* \IC-705\@name into buf, its data size; -1 if missing or not good, and
 * *@missing set if there is no such file */
static int read_named(const char *name, int *missing)
{
    uint32_t cluster, size, n;
    int r = fat_find_in(ic705_dir, name, 0, &cluster, &size);

    *missing = r == E_NOFILE;
    if (r || size < HEADER || size > sizeof buf || fat_load(cluster, size, buf, sizeof buf))
        return -1;
    n = le(buf + 10, 2);
    if (memcmp(buf, "IC705SET", 8) || HEADER + n != size ||
        crc32(buf + HEADER, n) != le(buf + 16, 4))
        return -1;
    if (le(buf + 8, 2) < 2 && n > V1_KEEP)
        n = V1_KEEP;                    /* version 1: the layout every build shared, no more */
    else if (le(buf + 8, 2) == 2 && n > V2_KEEP && n != V2_MORSE)
        n = V2_KEEP;                    /* version 2: int16's layout, no branch's bytes after it */
    return n;
}

/* names[i] into buf, its data size; -1 if missing or not good. A card's
 * read error may pass: three tries */
static int read_file(int i)
{
    int missing = 0, n = -1;

    for (int k = 0; k < 3 && n < 0 && !missing; k++)
        n = read_named(names[i], &missing);
    if (n < 0 && !missing)
        unread = 1;
    return n;
}

/* buf's file (@n bytes of data) loaded: what it has after our struct kept.
 * Another layout version's is not */
static void keep_more(int n)
{
    more_n = le(buf + 8, 2) == VERSION && n > (int)sizeof(struct settings) ? n - sizeof(struct settings) : 0;
    memcpy(more, buf + HEADER + sizeof(struct settings), more_n);
}

/* @s, counted @count, into buf as a file; its size */
static uint32_t make_file(const struct settings *s, uint32_t count)
{
    memcpy(buf, "IC705SET", 8);
    put_le(buf + 8, VERSION, 2);
    put_le(buf + 10, sizeof *s + more_n, 2);
    put_le(buf + 12, count, 4);
    memcpy(buf + HEADER, s, sizeof *s);
    memcpy(buf + HEADER + sizeof *s, more, more_n);
    put_le(buf + 16, crc32(buf + HEADER, sizeof *s + more_n), 4);
    return HEADER + sizeof *s + more_n;
}

void settings_load(void)
{
    struct settings s = now;            /* the defaults under what is read */
    int n;

    if (!ic705_dir)
        return;
    loaded = 1;
    more_n = 0;
    for (int i = 0; i < 2; i++) {
        enum { MARK = HEADER + offsetof(struct settings, cp_mark), SEQ = HEADER + offsetof(struct settings, cp_seq) };

        n = read_file(i);
        counts[i] = n >= 0 ? le(buf + 12, 4) : 0;
        cp_in[i].mark = HEADER + n > MARK ? buf[MARK] : 0;
        cp_in[i].seq = HEADER + n >= SEQ + 4 ? le(buf + SEQ, 4) : 0;
    }
    if (counts[0] || counts[1]) {
        unread = 0;                     /* one good file: what it says */
        from = counts[1] > counts[0];
        n = read_file(from);
        if (n > 0) {                    /* read well the first time, not now (a card error): the defaults */
            memcpy(&s, buf + HEADER, n < (int)sizeof s ? n : (int)sizeof s);
            keep_more(n);
        }
    }
    settings_dv_call_migrate(&s);       /* an older file's DV call kept or made to follow */
    s.starts++;
    settings_set(&s);
    taskENTER_CRITICAL();
    now.cp_mark = s.cp_mark;            /* the file's: settings_set keeps the ones in force */
    now.cp_seq = s.cp_seq;
    taskEXIT_CRITICAL();
    dirty = 0;                          /* a start alone is not worth a write */
    ready = 1;
}

int settings_unread(void)
{
    return unread;
}

void settings_cp_mark(int on)
{
    uint8_t m = on ? CP_MARK_SAVED : 0;

    taskENTER_CRITICAL();
    if (now.cp_mark != m) {
        now.cp_mark = m;
        dirty = 1;
        changed = xTaskGetTickCount();
    }
    taskEXIT_CRITICAL();
}

void settings_cp_seq(uint32_t seq, int soon)
{
    taskENTER_CRITICAL();
    if (now.cp_seq != seq) {
        now.cp_seq = seq;
        dirty = 1;
        changed = xTaskGetTickCount();
    }
    if (soon)
        cp_soon = 1;
    taskEXIT_CRITICAL();
}

/* file @i does not say what is in force of the code plug's locks file */
static int cp_lacks(int i)
{
    return cp_in[i].mark != now.cp_mark || cp_in[i].seq != now.cp_seq;
}

int settings_cp_unsaved(void)
{
    return from < 0 ? now.cp_mark || now.cp_seq : cp_lacks(from);
}

int settings_ready(void)
{
    return ready;
}

int settings_save(void)
{
    int to = counts[1] < counts[0];     /* the older one */
    uint32_t count = (counts[to ^ 1] > counts[to] ? counts[to ^ 1] : counts[to]) + 1;
    struct settings s;
    int r;

    if (!loaded)
        return E_NOCARD;
    taskENTER_CRITICAL();
    s = now;
    dirty = 0;                          /* a change from here on saves again */
    taskEXIT_CRITICAL();
    if ((r = fat_done(fat_write(ic705_dir, names[to], buf, make_file(&s, count), DATE, 0))))
        return r;
    counts[to] = count;
    cp_in[to].mark = s.cp_mark;
    cp_in[to].seq = s.cp_seq;
    from = to;
    return 0;
}

int settings_flush(void)
{
    return dirty && loaded ? settings_save() : 0;
}

int settings_copy_save(void)
{
    struct settings s;
    int missing;

    if (!loaded || !ic705_dir)
        return E_NOCARD;
    if (read_named(SETTINGS_COPY, &missing) < 0 && !missing)
        return E_UNUSABLE;              /* not ours: left alone */
    settings_get(&s);
    return fat_done(fat_write(ic705_dir, SETTINGS_COPY, buf,
                             make_file(&s, from < 0 ? 0 : counts[from]), DATE, 0));
}

int settings_copy_load(void)
{
    struct settings s;
    int n, missing;

    if (!loaded || !ic705_dir)
        return E_NOCARD;
    if ((n = read_named(SETTINGS_COPY, &missing)) < 0)
        return missing ? E_NOFILE : E_UNUSABLE;
    taskENTER_CRITICAL();
    s = now;                            /* under fields an older copy has not */
    taskEXIT_CRITICAL();
    {
        uint32_t starts = s.starts;     /* counted here, not in the copy */

        memcpy(&s, buf + HEADER, n < (int)sizeof s ? n : (int)sizeof s);
        s.starts = starts;
    }
    keep_more(n);
    settings_dv_call_migrate(&s);       /* an older copy's DV call kept or made to follow */
    taskENTER_CRITICAL();
    s.cp_mark = now.cp_mark;            /* a code plug's locks file as it is, not as it was at the copy */
    s.cp_seq = now.cp_seq;
    now = s;
    held = 1;                           /* the running program's changes not over it */
    taskEXIT_CRITICAL();
    return settings_save();
}

int settings_held(void)
{
    return held;
}

void settings_get(struct settings *s)
{
    taskENTER_CRITICAL();
    *s = now;
    taskEXIT_CRITICAL();
}

void settings_read(size_t off, void *dst, size_t n)
{
    if (off >= sizeof now)
        return;
    if (n > sizeof now - off)
        n = sizeof now - off;           /* never past the struct */
    taskENTER_CRITICAL();
    memcpy(dst, (const char *)&now + off, n);
    taskEXIT_CRITICAL();
}

void settings_update(int (*fn)(struct settings *s, void *arg), void *arg)
{
    taskENTER_CRITICAL();
    if (!held && fn(&now, arg)) {
        settings_dv_call_follow(&now);  /* the DV call as settings_set leaves it */
        dirty = 1;
        changed = xTaskGetTickCount();
    }
    taskEXIT_CRITICAL();
}

/* @ft8_call (up to 11 characters + NUL) as a DV call into @out (9 bytes):
 * it when 1 to 8 characters, a DV call being at most 8; else "" */
static void dv_follow(const char *ft8_call, char *out)
{
    int n = 0;

    while (n < 9 && ft8_call[n])         /* 9: enough to see it is too long */
        n++;
    if (n >= 1 && n <= 8) {
        for (int i = 0; i < n; i++)
            out[i] = ft8_call[i];
        out[n] = 0;
    } else {
        out[0] = 0;
    }
}

/* @c looks like a stored DV call (1 to 8 of A-Z 0-9 '/', NUL-ended):
 * enough to tell a real call from a damaged or 0xFF-filled field, so the
 * migration keeps a genuine DV call and does not read binary noise as one */
static int dv_call_textlike(const char *c)
{
    int n = 0;

    while (n < 9 && c[n]) {
        char ch = c[n];

        if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '/'))
            return 0;
        n++;
    }
    return n >= 1 && n <= 8;
}

/* @a and @b (NUL-ended DV calls, 8 characters at most) the same text */
static int call_eq(const char *a, const char *b)
{
    for (int i = 0; i < 9; i++) {
        if (a[i] != b[i])
            return 0;
        if (!a[i])
            return 1;
    }
    return 1;
}

void settings_dv_call_follow(struct settings *s)
{
    if (!s->dv_call_own)
        dv_follow(s->ft8_call, s->my_call);
}

void settings_dv_call_migrate(struct settings *s)
{
    char followed[9];

    if (s->dv_call_own)                  /* the operator's own: kept */
        return;
    dv_follow(s->ft8_call, followed);
    if (dv_call_textlike(s->my_call) && !call_eq(s->my_call, followed))
        s->dv_call_own = 1;              /* an older file's distinct DV call */
    else
        settings_dv_call_follow(s);
}

void settings_set(const struct settings *s)
{
    /* @s as settings_dv_call_follow would leave it, without a copy of the
     * whole struct on the caller's stack (876 bytes on top of the caller's
     * own struct settings: refcal's task went over its stack): only the
     * DV call is worked out apart, my_call mirroring ft8_call while
     * following */
    enum { AT = offsetof(struct settings, my_call), N = sizeof s->my_call };
    char call[N];
    uint32_t seq;
    uint8_t mark;

    memcpy(call, s->my_call, N);
    if (!s->dv_call_own)
        dv_follow(s->ft8_call, call);
    taskENTER_CRITICAL();
    if (!held && (memcmp(&now, s, AT) || memcmp(now.my_call, call, N) ||
                  memcmp((const char *)&now + AT + N, (const char *)s + AT + N, sizeof now - AT - N))) {
        /* never the code plug locks' mark and number: @s may be older than
           a pick or an UNLOCK (settings_cp_mark, settings_cp_seq) */
        mark = now.cp_mark;
        seq = now.cp_seq;
        memcpy(&now, s, sizeof now);
        now.cp_mark = mark;
        now.cp_seq = seq;
        memcpy(now.my_call, call, N);
        dirty = 1;
        changed = xTaskGetTickCount();
    }
    taskEXIT_CRITICAL();
}

void settings_poll(void)
{
    int r;

    if (!loaded || !(dirty || cp_lacks(0) || cp_lacks(1)) ||
        (!cp_soon && xTaskGetTickCount() - changed < pdMS_TO_TICKS(SETTINGS_SAVE_DELAY_MS)))
        return;
    cp_soon = 0;
    r = settings_save();
    changed = xTaskGetTickCount();      /* the code plug's part into the other file too, or again: after the delay */
    if (r) {
        if (!failing)
            LOGW("not saved: %s", error_name(r));
        dirty = 0;                      /* not again and again (that part is); switching off tries once more */
    }
    failing = r != 0;
}

void settings_info(void)
{
    struct settings s;

    settings_get(&s);
    if (!loaded)
        say("settings: the defaults, not saved (card: %s)\n", card_info);
    else if (from < 0)
        say("settings: the defaults, no file yet; started %lu times\n", s.starts);
    else
        say("settings: %s, saved %lu times, started %lu times\n", names[from],
            counts[from], s.starts);
}
