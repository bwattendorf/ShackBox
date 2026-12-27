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
 * SET > Function > Transmit is ON at a start only if both files are there,
 * good, and say so: the older one is the state before the last change, and
 * must not bring ON back when the newer one is deleted, damaged or written
 * over from outside. So a change of it writes both, one after the other
 * (the first is the one that counts from then on); any other change one.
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
#include "settings_own.h"
#include "tx_guard.h"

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
/* Open705's own files (from_open705): the bytes shared with ours, and where
 * its fields after them are (its settings.h, release 0.8.0) */
enum { UP_KEEP = 129, UP_CALL = 130, UP_NOTE = 139, UP_DMR = 144, UP_P25 = 148, UP_NXDN = 152, UP_RDS = 154,
       UP_KEYER = 213, UP_END = 223 };
#define V2_KEEP  728
#define V2_MORSE 760
#define HEADER  SETTINGS_HEADER
#define DATE    0x5B87                  /* 2025-12-07: no clock yet */

static const char *const names[2] = { SDP_SETTINGS, SDP_SETTINGS_B };

/* the fresh-install defaults (every other field 0: Transmit OFF, the
 * narrowest band plan, nothing saved). SET > Others > Reset goes back to
 * these (settings_reset) */
#define SETTINGS_DEFAULTS {             \
    .bt_af = 0x33,              /* stock's (its 52808033 at the start) */ \
    .fpga_choice = FPGA_CHOICE_DEFAULT, /* Open705's FPGA; a file's own byte over it */ \
}
static struct settings now = SETTINGS_DEFAULTS;
void (*volatile settings_card)(struct settings *s);
static int failing;                     /* the last save the card did not take: said once */
static int loaded;                      /* the card was read: saving is possible */
static volatile int ready;              /* ... and the settings hold what it had (settings_ready) */
static int from = -1;                   /* names[] it came from; -1 the defaults */
static uint32_t counts[2];              /* each file's count, 0 if none or bad */
static int says_on[2];                  /* each file is good and has Transmit left ON, as last read or written here */
static uint8_t buf[1536] __attribute__((aligned(4)));  /* one file (the header and the struct): whole sectors */
/* an older program refuses a file over its own buffer (512; 1024 from beta.0
 * to beta.4): it starts on its defaults, Transmit OFF (docs/SETTINGS_MAP.md).
 * So the jobs' block (settings.h, from JOBS on) is written only as far as it
 * is in use: none of it, and those read the file as before */
#define JOBS    (offsetof(struct settings, dstar_tx_msg) + sizeof ((struct settings *)0)->dstar_tx_msg)    /* 972 */
_Static_assert(HEADER + sizeof(struct settings) <= sizeof buf, "a settings file fits buf");
/* what the file loaded had after this program's struct (a newer program's
 * fields; ShackBox and its card apps share the file): saved back as it was */
static uint8_t more[sizeof buf - HEADER - sizeof(struct settings) + 1];
static uint32_t more_n;
static int held;                        /* the copy loaded: no change taken until the next start */
static int dirty;                       /* changed since the last save */
/* SET > Function > Transmit changed: saved at the remote task's next turn,
 * not SETTINGS_SAVE_DELAY_MS later (a battery pulled just after it was turned
 * OFF must not bring it back ON); a write the card refuses is tried again.
 * The tries left, 0 none */
static int tx_tries;
#define TX_SAVE_TRIES 5
static TickType_t changed;              /* when, the last time */

static int left_on(const struct settings *s)
{
    return s->tx_enable == TXG_SAVED_ON;
}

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

/* A version 1 file of @n bytes at @d: is it Open705's own (or its Sebradio
 * fork's), not a ShackBox build's? All three have the same names, mark and
 * version, and the same first UP_KEEP bytes, but what follows differs: the
 * fork's CTCSS choice is where our band plan choice is (tx_region). The
 * sizes each has written: Open705 156, 212, 216, 224 and 240, the fork
 * 260, 292, 312, 316 and 332 more. Early ShackBox builds (none released)
 * wrote 312 and 316 too: there Open705's call sign and note tell, a letter
 * or a digit first, where ours has the scope's REF (-20..20). With neither
 * set, the high byte of the fork's CTCSS tone (670..2541, so 2..9) tells,
 * where ours has scope_labels (0 or 1). */
static int is_open705(const uint8_t *d, uint32_t n)
{
    static const uint16_t sizes[] = { 156, 212, 216, 224, 240, 260, 292, 332 };

    for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; i++)
        if (n == sizes[i])
            return 1;
    if (n != 312 && n != 316)
        return 0;
    for (int i = UP_CALL; i < UP_DMR; i++)
        if (d[i])
            return i == UP_CALL && d[i] >= '0' && d[i] <= 'Z';
    return n == 316 && d[315] >= 2 && d[315] <= 9;
}

/* Open705's file of @n bytes at @d into our layout, V1_KEEP bytes: the shared bytes as
 * they are, the station's call and IDs, the keyer and the battery display
 * from where Open705 has them, and every other field as it is now (at a
 * start, the default: Transmit OFF; a copy loaded later never turns it ON,
 * settings_copy_load). */
static void from_open705(uint8_t *d, uint32_t n)
{
    uint8_t up[UP_END - UP_CALL];
    struct settings *s = (struct settings *)(void *)d;

    if (n < UP_END)
        memset(d + n, 0, UP_END - n);   /* fields newer than the file: not set */
    memcpy(up, d + UP_CALL, sizeof up);
    memcpy(d + UP_KEEP, (const uint8_t *)&now + UP_KEEP, V1_KEEP - UP_KEEP);
    memcpy(s->my_call, up, sizeof s->my_call);
    s->my_call[sizeof s->my_call - 1] = 0;
    memcpy(s->my_note, up + (UP_NOTE - UP_CALL), sizeof s->my_note);
    s->my_note[sizeof s->my_note - 1] = 0;
    s->dmr_id = le(up + (UP_DMR - UP_CALL), 4);
    s->p25_id = le(up + (UP_P25 - UP_CALL), 4);
    s->nxdn_id = (uint16_t)le(up + (UP_NXDN - UP_CALL), 2);
    s->rds_off = up[UP_RDS - UP_CALL];
    memcpy(&s->keyer_saved, up + (UP_KEYER - UP_CALL), UP_END - UP_KEYER);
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
    if (le(buf + 8, 2) < 2 && is_open705(buf + HEADER, n)) {
        from_open705(buf + HEADER, n);
        LOGI("%s is Open705's: its call, IDs and keyer kept, the rest at the defaults", name);
        n = V1_KEEP;
    }
    if (le(buf + 8, 2) < 2 && n > V1_KEEP)
        n = V1_KEEP;                    /* version 1: the layout every build shared, no more */
    else if (le(buf + 8, 2) == 2 && n > V2_KEEP && n != V2_MORSE)
        n = V2_KEEP;                    /* version 2: int16's layout, no branch's bytes after it */
    return n;
}

/* names[i] into buf, its data size; -1 if missing or not good. A card's
 * read error may pass: three tries */
static int read_file(int i, int *missing)
{
    int n = -1;

    *missing = 0;
    for (int k = 0; k < 3 && n < 0 && !*missing; k++)
        n = read_named(names[i], missing);
    return n;
}

/* buf's file (@n bytes of data) loaded: what it has after our struct kept.
 * Another layout version's is not */
static void keep_more(int n)
{
    more_n = le(buf + 8, 2) == VERSION && n > (int)sizeof(struct settings) ? n - sizeof(struct settings) : 0;
    memcpy(more, buf + HEADER + sizeof(struct settings), more_n);
}

/* v0.6.0-beta.0 wrote 864 bytes, and its 0 for Max TX Power was 1 %; since
 * beta.2 (972) 0 is 100 %. buf's file (@n bytes) into @s: 1 % kept */
static void keep_beta0_power(struct settings *s, int n)
{
    if (le(buf + 8, 2) == VERSION && n == 864 && !s->tx_max_pct)
        s->tx_max_pct = 1;
}

/* how much of @s is written: past JOBS nothing that is 0 to the end (what a
 * shorter file reads as); all of it with a newer program's fields after it */
static uint32_t file_size(const struct settings *s)
{
    const uint8_t *p = (const uint8_t *)s;
    uint32_t n = sizeof *s;

    while (!more_n && n > JOBS && !(p[n - 1] | p[n - 2] | p[n - 3] | p[n - 4]))
        n -= 4;
    return n;
}

/* @s, counted @count, into buf as a file; its size */
static uint32_t make_file(const struct settings *s, uint32_t count)
{
    uint32_t n = file_size(s);

    memcpy(buf, "IC705SET", 8);
    put_le(buf + 8, VERSION, 2);
    put_le(buf + 10, n + more_n, 2);
    put_le(buf + 12, count, 4);
    memcpy(buf + HEADER, s, n);
    memcpy(buf + HEADER + n, more, more_n);
    put_le(buf + 16, crc32(buf + HEADER, n + more_n), 4);
    return HEADER + n + more_n;
}

void settings_load(void)
{
    struct settings s = now;            /* the defaults under what is read */
    int n, missing;

    if (!ic705_dir)
        return;
    loaded = 1;
    more_n = 0;
    for (int i = 0; i < 2; i++) {
        n = read_file(i, &missing);
        counts[i] = n >= 0 ? le(buf + 12, 4) : 0;
        says_on[i] = n > (int)offsetof(struct settings, tx_enable) &&
                     left_on((const struct settings *)(const void *)(buf + HEADER));
    }
    if (counts[0] || counts[1]) {
        from = counts[1] > counts[0];
        n = read_file(from, &missing);
        if (n > 0) {                    /* read well the first time, not now (a card error): the defaults */
            memcpy(&s, buf + HEADER, n < (int)sizeof s ? n : (int)sizeof s);
            keep_more(n);
            keep_beta0_power(&s, n);
        }
    }
    /* ON only if both files say so (above). One missing or damaged may have
       been the newer one, saved with Transmit OFF (Bruce, 2026-12-26: a
       damaged file starts with Transmit OFF) */
    if (left_on(&s) && !(says_on[0] && says_on[1])) {
        LOGW("only one good settings file has Transmit ON: OFF");
        s.tx_enable = 0;
    }
    settings_dv_call_migrate(&s);       /* an older file's DV call kept or made to follow */
    s.starts++;
    taskENTER_CRITICAL();
    now.cp_ch = s.cp_ch;                /* the file's: settings_set keeps the ones in force, and all that is a */
    now.cp_crc = s.cp_crc;              /* channel's of a copy with another */
    taskEXIT_CRITICAL();
    settings_set(&s);
    dirty = 0;                          /* a start alone is not worth a write */
    tx_tries = 0;
    ready = 1;
}

int settings_ready(void)
{
    return ready;
}

/* a write of Transmit's change refused: again in SETTINGS_SAVE_DELAY_MS,
 * @tries more times at most */
static void tx_again(int tries)
{
    taskENTER_CRITICAL();
    if (tries > 0 && !tx_tries) {
        tx_tries = tries;
        dirty = 1;
        changed = xTaskGetTickCount();
    }
    taskEXIT_CRITICAL();
}

int settings_save(void)
{
    int to = counts[1] < counts[0];     /* the older one */
    uint32_t count = (counts[to ^ 1] > counts[to] ? counts[to ^ 1] : counts[to]) + 1;
    struct settings s;
    int r, tries;

    if (!loaded)
        return E_NOCARD;
    taskENTER_CRITICAL();
    s = now;
    if (settings_card && !held)
        settings_card(&s);              /* on a code plug channel: the operator's own */
    dirty = 0;                          /* a change from here on saves again */
    tries = tx_tries;
    tx_tries = 0;
    taskEXIT_CRITICAL();
    if ((r = fat_done(fat_write(ic705_dir, names[to], buf, make_file(&s, count), DATE, 0)))) {
        says_on[to] = 0;                /* not known: written again before it counts */
        tx_again(tries - 1);
        return r;
    }
    counts[to] = count;
    from = to;
    says_on[to] = left_on(&s);
    /* the other one too when its Transmit is another: above. Not done, it
       is no error of this save: OFF holds with one, ON not until both */
    to ^= 1;
    if (says_on[to] != left_on(&s)) {
        if ((r = fat_done(fat_write(ic705_dir, names[to], buf, make_file(&s, count + 1), DATE, 0)))) {
            LOGW("%s not saved: %s; Transmit's change is in one file only", names[to], error_name(r));
            tx_again(tries ? tries - 1 : TX_SAVE_TRIES - 1);
            return 0;
        }
        counts[to] = count + 1;
        from = to;
        says_on[to] = left_on(&s);
    }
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
    taskENTER_CRITICAL();
    s = now;
    if (settings_card && !held)
        settings_card(&s);
    s.cp_ch = 0;                        /* the VFO's: a channel is not part of a copy */
    s.cp_crc = 0;
    taskEXIT_CRITICAL();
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
        if (n >= (int)JOBS && n < (int)sizeof s)
            memset((uint8_t *)&s + n, 0, sizeof s - n);     /* not written: 0 (file_size) */
        s.starts = starts;
    }
    keep_more(n);
    keep_beta0_power(&s, n);
    settings_dv_call_migrate(&s);       /* an older copy's DV call kept or made to follow */
    taskENTER_CRITICAL();
    s.tx_enable = 0;                    /* a copy never turns Transmit ON: by hand, on the radio */
    s.cp_ch = 0;                        /* the VFO at the restart, whatever an older copy says */
    s.cp_crc = 0;
    now = s;
    held = 1;                           /* the running program's changes not over it */
    taskEXIT_CRITICAL();
    return settings_save();
}

int settings_reset(void)
{
    /* SET > Others > Reset: back to the fresh-install defaults. The start
     * count is not a setting, so it stays; Transmit is OFF (it is 0 in the
     * defaults, set again here so a reset can never leave it ON); the VFO's
     * code-plug channel is cleared. Saved at the remote task's next turn
     * (tx_tries), as a Transmit change is, so a battery pull right after
     * does not keep the old settings. RAM only here: it always succeeds. */
    taskENTER_CRITICAL();
    {
        uint32_t starts = now.starts;

        now = (struct settings)SETTINGS_DEFAULTS;
        now.starts = starts;
        now.tx_enable = 0;
        now.cp_ch = 0;
        now.cp_crc = 0;
    }
    held = 0;
    dirty = 1;
    tx_tries = TX_SAVE_TRIES;
    changed = xTaskGetTickCount();
    taskEXIT_CRITICAL();
    return 0;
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
    int tx;

    taskENTER_CRITICAL();
    tx = now.tx_enable;
    if (!held && fn(&now, arg)) {
        if (now.tx_enable != tx)
            tx_tries = TX_SAVE_TRIES;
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
    static struct settings old;         /* only under the lock below */
    uint32_t crc;
    uint16_t ch;

    memcpy(call, s->my_call, N);
    if (!s->dv_call_own)
        dv_follow(s->ft8_call, call);
    taskENTER_CRITICAL();
    if (!held && (memcmp(&now, s, AT) || memcmp(now.my_call, call, N) ||
                  memcmp((const char *)&now + AT + N, (const char *)s + AT + N, sizeof now - AT - N))) {
        /* never the code plug channel's number: @s may be older than a pick
           (settings_update's alone) */
        ch = now.cp_ch;
        crc = now.cp_crc;
        if (now.tx_enable != s->tx_enable)
            tx_tries = TX_SAVE_TRIES;
        if (s->cp_ch != ch)             /* from the other side of a pick or a leaving (another task's, between
                                           its get and its set): what they set stays, both ways */
            old = now;
        memcpy(&now, s, sizeof now);
        if (s->cp_ch != ch)
            put_own(&now, &old);
        now.cp_ch = ch;
        now.cp_crc = crc;
        memcpy(now.my_call, call, N);
        dirty = 1;
        changed = xTaskGetTickCount();
    }
    taskEXIT_CRITICAL();
}

void settings_poll(void)
{
    int r;

    if (!loaded || !dirty || (tx_tries != TX_SAVE_TRIES &&
                              xTaskGetTickCount() - changed < pdMS_TO_TICKS(SETTINGS_SAVE_DELAY_MS)))
        return;
    r = settings_save();
    if (r) {
        if (!failing)
            LOGW("not saved: %s", error_name(r));
        if (!tx_tries)                  /* (Transmit's change: tried again) */
            dirty = 0;                  /* not again and again; switching off tries once more */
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
