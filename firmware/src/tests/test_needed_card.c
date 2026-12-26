/* The card owner's side of the needed flags (app/needed_card.c) over a fake
 * card: a made-up BOOK\LOG.ADI with a re-logged contact and a deleted one is
 * rebuilt into the store (newest revision wins, a deletion counts for
 * nothing), BOOK\NEEDED.BIN is written and then loaded, and a store built
 * for an older log is brought up to date. Then what happens while the radio
 * runs: contacts, edits and deletions logged, a card that fails, another
 * card, a log of 50,000 contacts. The card is as strict as the real one:
 * whole sectors, aligned buffers. Needs the library (SBX_MODES_HOST_LIB);
 * without it the test says so and does not run. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"

#ifndef NEEDED_NO_LIB

#include "rtos.h"
#include "errors.h"
#include "fat.h"
#include "qso_log.h"

/* ---- a tiny fake card: three files in RAM ---- */
#define F_LOG 1
#define F_NEEDED 2
#define F_AWARDS 3
#define F_STA 4
#define F_AWDLOG 5
static uint8_t f_sta[256 * 1024];
static uint32_t f_sta_len;    /* 0 = no LOG.STA yet */
static uint8_t f_log[20 * 1024 * 1024];
static uint32_t f_log_len;
static uint8_t f_awdlog[256 * 1024];
static uint32_t f_awdlog_len; /* 0 = no AWDLOG.ADI yet (awards-only imports) */
static uint8_t f_needed[65536];
static uint32_t f_needed_len; /* 0 = no NEEDED.BIN yet */
static uint8_t f_awards[2048];
static uint32_t f_awards_len;
static uint32_t g_next_id;
static uint32_t g_written;    /* the log's writer: records appended */
static int g_marks_on;        /* the "Needed marks" setting the card owner reads */
static int card_asks;         /* every call to the card */
static int fail_at;           /* the log's read this many from now fails (0 none) */
static int fail_sta;          /* the same for LOG.STA */
static int full_reads;        /* times the log was read from its start */
static uint32_t log_bytes;    /* read of the log */
static int needed_writes, awards_writes;
uint32_t ic705_dir = 5;

void qso_log_status(struct qso_log_status *s)
{
    memset(s, 0, sizeof *s);
    s->next_id = g_next_id;
    s->written = g_written;
}

int sdp_find(int k, const char *name, uint32_t *dir, uint32_t *cl, uint32_t *size)
{
    (void)k;
    card_asks++;
    *dir = 0;
    if (strcmp(name, "LOG.ADI") == 0) {
        if (!f_log_len)
            return E_NOFILE;
        *cl = F_LOG;
        *size = f_log_len;
        return 0;
    }
    if (strcmp(name, "LOG.STA") == 0) {
        if (!f_sta_len)
            return E_NOFILE;
        *cl = F_STA;
        *size = f_sta_len;
        return 0;
    }
    if (strcmp(name, "NEEDED.BIN") == 0) {
        if (!f_needed_len)
            return E_NOFILE;
        *cl = F_NEEDED;
        *size = f_needed_len;
        return 0;
    }
    if (strcmp(name, "AWARDS.TXT") == 0 && f_awards_len) {
        *cl = F_AWARDS;
        *size = f_awards_len;
        return 0;
    }
    if (strcmp(name, "AWDLOG.ADI") == 0) {
        if (!f_awdlog_len)
            return E_NOFILE;
        *cl = F_AWDLOG;
        *size = f_awdlog_len;
        return 0;
    }
    return E_NOFILE;
}
int sdp_write_dir(int k, uint16_t date, uint16_t time, uint32_t *dir)
{
    (void)k; (void)time;
    CHECK(date != 0);         /* a FAT date of 0 is no date */
    *dir = 0;
    return 0;
}
/* fat.c's rule: whole sectors into @dest, @room for them all */
int fat_load(uint32_t cluster, uint32_t size, uint8_t *dest, uint32_t room)
{
    const uint8_t *src = cluster == F_LOG ? f_log : cluster == F_NEEDED ? f_needed : f_awards;
    uint32_t whole = (size + 511) / 512 * 512;

    card_asks++;
    CHECK(((uintptr_t)dest & 3) == 0);
    if (!size)
        return E_EMPTY;
    if (whole > room)
        return E_TOOBIG;
    memset(dest, 0xEE, whole);
    memcpy(dest, src, size);
    return 0;
}
void fat_reader_open(struct fat_reader *r, uint32_t cluster, uint32_t size)
{
    r->first = r->cluster = cluster;
    r->size = size;
    r->index = 0;
}
int fat_read_at(struct fat_reader *r, uint32_t offset, uint8_t *dest, uint32_t n)
{
    card_asks++;
    if ((offset & 511) || offset > r->size || n > r->size - offset)
        return E_TOOBIG;
    CHECK(((uintptr_t)dest & 3) == 0);
    CHECK(r->first == F_LOG || r->first == F_STA || r->first == F_AWDLOG);
    if (r->first == F_STA) {
        CHECK_EQ(r->size, f_sta_len);
        if (fail_sta && !--fail_sta)
            return -5;
        memset(dest, 0xEE, (n + 511) / 512 * 512);
        memcpy(dest, f_sta + offset, n);
        return 0;
    }
    if (r->first == F_AWDLOG) {
        CHECK_EQ(r->size, f_awdlog_len);
        memset(dest, 0xEE, (n + 511) / 512 * 512);
        memcpy(dest, f_awdlog + offset, n);
        return 0;
    }
    if (fail_at && !--fail_at)
        return -5;
    if (!offset && n > 1024)
        full_reads++;
    log_bytes += n;
    memset(dest, 0xEE, (n + 511) / 512 * 512);
    memcpy(dest, f_log + offset, n);
    return 0;
}
int fat_write(uint32_t dir, const char *name, const uint8_t *data, uint32_t size,
              uint16_t date, uint16_t time)
{
    (void)dir; (void)date; (void)time;
    card_asks++;
    CHECK(((uintptr_t)data & 3) == 0);
    if (strcmp(name, "NEEDED.BIN") == 0 && size <= sizeof f_needed) {
        memcpy(f_needed, data, size);
        f_needed_len = size;
        needed_writes++;
        return 0;
    }
    if (strcmp(name, "AWARDS.TXT") == 0 && size <= sizeof f_awards) {
        memcpy(f_awards, data, size);
        f_awards_len = size;
        awards_writes++;
        return 0;
    }
    return -1;
}
int fat_done(int r) { return r; }

#ifndef NC_IDS_MIN
#define NC_IDS_MIN 64u        /* small tables: the growing and the overflow are reached */
#define NC_IDS_MAX 1024u
#endif
#define NC_STA_IDS 4096u
#include "../app/needed.c"
#include "../app/needed_card.c"

static char last_warning[200];
static int warnings;
void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    va_list ap;

    (void)tag;
    if (level != LOG_WARN)
        return;
    warnings++;
    va_start(ap, fmt);
    vsnprintf(last_warning, sizeof last_warning, fmt, ap);
    va_end(ap);
}
/* the card owner reads the "Needed marks" switch and the clock */
void settings_get(struct settings *s) { memset(s, 0, sizeof *s); s->needed_marks = g_marks_on ? 0x5A : 0; }
int qso_time_now(uint32_t *date, uint32_t *time, char *src)
{ if (date) *date = 20250601; if (time) *time = 120000; if (src) src[0] = 0; return 1; }

/* @ms of the radio's life: a poll a millisecond */
static void run(int ms)
{
    while (ms-- > 0) {
        host_rtos_ticks++;
        needed_card_poll();
    }
}

/* turn the setting on/off and let the card owner act, as a radio does */
static void marks(int on)
{
    g_marks_on = on;
    needed_card_recheck();
    run(20);
}

/* ---- a tiny ADIF record builder ---- */
static char *fld(char *p, const char *tag, const char *val)
{
    p += sprintf(p, "<%s:%u>%s", tag, (unsigned)strlen(val), val);
    return p;
}
/* add a record to the fake LOG.ADI */
static void add(const char *call, int dxcc, const char *state, const char *conf,
                uint32_t id, uint32_t rev, int del)
{
    char *p = (char *)f_log + f_log_len;
    char n[12];
    if (call) {
        p = fld(p, "CALL", call);
        p = fld(p, "QSO_DATE", "20250601");
        p = fld(p, "TIME_ON", "120000");
        p = fld(p, "BAND", "20M");
        p = fld(p, "MODE", "FT8");
    }
    if (dxcc) { sprintf(n, "%d", dxcc); p = fld(p, "DXCC", n); }
    if (state) p = fld(p, "STATE", state);
    if (conf) p = fld(p, "LOTW_QSL_RCVD", conf);
    sprintf(n, "%lu", (unsigned long)id); p = fld(p, "APP_SHACKBOX_ID", n);
    sprintf(n, "%lu", (unsigned long)rev); p = fld(p, "APP_SHACKBOX_REV", n);
    if (del) p = fld(p, "APP_SHACKBOX_DEL", "1");
    p += sprintf(p, "<EOR>\r\n");
    f_log_len = (uint32_t)((uint8_t *)p - f_log);
}
/* add a record to the fake AWDLOG.ADI (an "awards only" import's file) */
static void add_awd(const char *call, int dxcc, const char *conf, uint32_t id)
{
    char *p = (char *)f_awdlog + f_awdlog_len;
    char n[12];

    p = fld(p, "CALL", call);
    p = fld(p, "QSO_DATE", "20250601");
    p = fld(p, "TIME_ON", "120000");
    p = fld(p, "BAND", "20M");
    p = fld(p, "MODE", "FT8");
    if (dxcc) { sprintf(n, "%d", dxcc); p = fld(p, "DXCC", n); }
    if (conf) p = fld(p, "LOTW_QSL_RCVD", conf);
    sprintf(n, "%lu", (unsigned long)id); p = fld(p, "APP_SHACKBOX_ID", n);
    p = fld(p, "APP_SHACKBOX_REV", "0");
    p += sprintf(p, "<EOR>\r\n");
    f_awdlog_len = (uint32_t)((uint8_t *)p - f_awdlog);
}

/* the log's writer has appended it, as qso_log.c does, and says so */
static void logged(const char *call, int dxcc, uint32_t id, uint32_t rev, int del)
{
    add(call, dxcc, NULL, NULL, id, rev, del);
    g_written++;
    if (id >= g_next_id)
        g_next_id = id + 1;
}

static struct needed_extra ex_dxcc(int d)
{
    struct needed_extra e;
    memset(&e, 0, sizeof e);
    e.dxcc = (uint16_t)d;
    return e;
}

/* is entity @d a new one? 1, 0, or -1 no answer (not indexed) */
static int is_new(int d)
{
    struct needed_extra e = ex_dxcc(d);
    struct needed_result r;

    needed_flag("N0CALL", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
    return !r.on ? -1 : r.flag == SBX_FLAG_NEW_ENTITY;
}

#define USA 291
#define GERMANY 230
#define JAPAN 339
#define FRANCE 227
#define ITALY 248

static void test_first(void)
{
    struct needed_result r;

    /* a logbook: K1ABC (USA 291) logged then re-logged (rev 1 confirmed);
     * DL1ABC (Germany 230) logged then DELETED (rev 1) */
    add("K1ABC", 291, "MA", NULL, 1, 0, 0);
    add("K1ABC", 291, "MA", "Y", 1, 1, 0);
    add("DL1ABC", 230, NULL, NULL, 2, 0, 0);
    add("DL1ABC", 230, NULL, NULL, 2, 1, 1); /* deleted */
    g_next_id = 3;                            /* newest id = 2 */

    /* the setting turns the flags on; the card owner lends the heap and
     * rebuilds (no AWARDS.TXT on the fake card: the default all-awards mask) */
    run(5);
    CHECK(!needed_is_on());
    marks(1);
    CHECK(needed_is_on());             /* the card owner turned it on */
    CHECK(needed_is_indexed());        /* rebuilt from LOG.ADI */
    CHECK(f_needed_len > 0);           /* NEEDED.BIN was saved */

    /* USA worked (newest revision) -> not a new entity */
    struct needed_extra e = ex_dxcc(291);
    needed_flag("K1XYZ", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
    CHECK(r.on && r.flag != SBX_FLAG_NEW_ENTITY);
    /* Germany was DELETED -> it is NOT worked -> a new entity */
    e = ex_dxcc(230);
    needed_flag("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
    CHECK(r.on && r.flag == SBX_FLAG_NEW_ENTITY);

    /* the setting off gives the heap back; on again LOADS the saved
     * NEEDED.BIN (not a rebuild) */
    marks(0);
    CHECK(!needed_is_on());
    full_reads = 0;
    marks(1);
    CHECK(needed_is_indexed());        /* loaded from NEEDED.BIN */
    CHECK_EQ(full_reads, 0);
    e = ex_dxcc(230);
    needed_flag("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
    CHECK(r.flag == SBX_FLAG_NEW_ENTITY); /* same answer after a load */

    /* the log grew while they were off: the store built before is STALE;
     * what came since is read */
    marks(0);
    add("JA1ABC", JAPAN, NULL, NULL, 7, 0, 0);
    g_next_id = 8;
    marks(1);
    CHECK(needed_is_indexed());        /* good for the newer log */
    CHECK_EQ(is_new(JAPAN), 0);
    CHECK_EQ(is_new(GERMANY), 1);

    /* an empty logbook is still a valid (empty) index */
    marks(0);
    f_log_len = 0;
    f_needed_len = 0;
    g_next_id = 1;
    marks(1);
    CHECK(needed_is_indexed());
    needed_flag("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
    CHECK(r.flag == SBX_FLAG_NEW_ENTITY); /* nothing worked: a new entity */
}

/* contacts, edits and deletions logged while the marks are on */
static void test_while_on(void)
{
    uint32_t g;

    logged("K1ABC", USA, 1, 0, 0);      /* the first contact ever: the file is new */
    run(5);
    CHECK_EQ(is_new(USA), 0);
    CHECK_EQ(is_new(GERMANY), 1);
    for (uint32_t i = 200; i < 220; i++)
        logged("K1ABC", USA, i, 0, 0);
    run(5);
    full_reads = 0;
    log_bytes = 0;
    g = needed_gen();
    logged("DL1ABC", GERMANY, 2, 0, 0);
    run(5);
    CHECK_EQ(is_new(GERMANY), 0);       /* at once */
    CHECK(needed_gen() != g);           /* the lists draw their marks again */
    CHECK(log_bytes <= 1024);           /* the new record only, no rebuild */

    /* an edit: it was France. France at once, Germany forgotten once quiet */
    logged("F1ABC", FRANCE, 2, 1, 0);
    needed_writes = 0;
    run(5);
    CHECK_EQ(is_new(FRANCE), 0);
    CHECK(needed_is_indexed());
    run(25000);
    CHECK_EQ(needed_writes, 0);         /* no file that claims to be good for this log */
    full_reads = 0;
    for (int i = 0; i < 10000; i++) {
        run(1);
        if (!needed_is_indexed())
            break;
    }
    CHECK(needed_is_indexed());         /* never blank meanwhile */
    CHECK_EQ(is_new(GERMANY), 1);
    CHECK_EQ(is_new(FRANCE), 0);
    CHECK_EQ(full_reads, 2);            /* one rebuild: its two passes */
    run(1000);
    CHECK_EQ(needed_writes, 1);

    /* a burst of deletions and contacts, one every 5 s: one rebuild after it */
    for (uint32_t i = 10; i < 30; i++) {
        logged("I1ABC", ITALY, i, 0, 0);
    }
    run(5);
    CHECK_EQ(is_new(ITALY), 0);
    full_reads = 0;
    for (uint32_t i = 10; i < 30; i++) {
        logged(NULL, 0, i, 1, 1);
        run(5000);
    }
    CHECK_EQ(full_reads, 0);
    CHECK_EQ(is_new(ITALY), 0);         /* not yet */
    run(31000);
    CHECK_EQ(full_reads, 2);
    CHECK_EQ(is_new(ITALY), 1);
    CHECK_EQ(is_new(FRANCE), 0);

    /* one that never ends: 5 minutes after the first at the latest */
    logged("I1ABC", ITALY, 40, 0, 0);
    logged(NULL, 0, 40, 1, 1);
    full_reads = 0;
    for (int i = 0; i < 31; i++) {
        run(10000);
        logged("K1ABC", USA, 50 + (uint32_t)i, 0, 0);
    }
    run(100);
    CHECK_EQ(full_reads, 2);
    CHECK_EQ(is_new(ITALY), 1);
    run(60000);
}

/* A deletion does not raise the newest contact number, so a store judged by
 * that number passes for good: switched off right after one, the next start
 * must not count the deleted contact. */
static void test_stale_after_deletion(void)
{
    logged("I1ABC", ITALY, 90, 0, 0);
    run(30000);                         /* saved with Italy worked */
    logged(NULL, 0, 90, 1, 1);
    run(3);
    marks(0);                           /* the power, before any rebuild */
    marks(1);
    run(31000);
    CHECK_EQ(is_new(ITALY), 1);
    CHECK_EQ(is_new(FRANCE), 0);
    /* deleted while the marks were off */
    logged("I1ABC", ITALY, 91, 0, 0);
    run(30000);
    marks(0);
    logged(NULL, 0, 91, 1, 1);
    marks(1);
    run(31000);
    CHECK_EQ(is_new(ITALY), 1);
}

/* a write cut short, then a whole record; another card with another log */
static void test_torn_and_other(void)
{
    static uint8_t keep[65536];
    uint32_t keep_len;

    run(60000);
    memcpy(f_log + f_log_len, "<CALL:6>I1AB", 12);
    f_log_len += 12;
    run(5);
    CHECK_EQ(is_new(ITALY), 1);
    marks(0);
    marks(1);
    CHECK_EQ(is_new(FRANCE), 0);        /* a torn end is no reason to start again */
    f_log_len -= 12;

    run(60000);
    keep_len = f_needed_len;
    memcpy(keep, f_needed, keep_len);
    ic705_dir = 0;                      /* the card out: no log, no marks */
    run(5);
    CHECK_EQ(is_new(FRANCE), -1);
    f_log_len = 0;
    for (int i = 0; i < 400; i++)       /* longer than the other's log */
        add("JA1ABC", JAPAN, NULL, NULL, 1 + (uint32_t)i, 0, 0);
    memcpy(f_needed, keep, keep_len);
    f_needed_len = keep_len;
    ic705_dir = 9;
    run(100);
    CHECK_EQ(is_new(JAPAN), 0);
    CHECK_EQ(is_new(FRANCE), 1);        /* the other card's NEEDED.BIN not believed */
    run(100);
    f_needed[100] ^= 1;                 /* damaged: built again */
    marks(0);
    marks(1);
    run(50);
    CHECK_EQ(is_new(JAPAN), 0);
}

/* the card fails half way: no marks, the reason logged, again later */
static void test_card_error(void)
{
    int blocks, w;

    marks(0);
    blocks = host_heap_blocks;
    f_needed_len = 0;
    fail_at = 4;
    w = warnings;
    marks(1);
    run(50);
    CHECK_EQ(is_new(JAPAN), -1);
    CHECK(!needed_is_indexed());
    CHECK_EQ(warnings, w + 1);
    CHECK(strstr(last_warning, "not indexed") != NULL);
    full_reads = 0;
    run(9000);
    CHECK_EQ(full_reads, 0);            /* not at once again */
    run(1500);
    CHECK_EQ(is_new(JAPAN), 0);
    CHECK_EQ(warnings, w + 1);

    /* in reading a new contact back */
    fail_at = 1;
    logged("VK1ABC", 150, 500, 0, 0);
    run(5);
    CHECK_EQ(is_new(JAPAN), -1);
    run(11000);
    CHECK_EQ(is_new(150), 0);

    /* no room in the heap: said, off the marks, and again later */
    marks(0);
    host_heap_largest = 20000;
    w = warnings;
    marks(1);
    CHECK_EQ(is_new(JAPAN), -1);
    CHECK_EQ(warnings, w + 1);
    run(5000);
    CHECK_EQ(warnings, w + 1);
    host_heap_largest = (size_t)-1;
    run(7000);
    CHECK_EQ(is_new(JAPAN), 0);
    marks(0);
    CHECK_EQ(host_heap_blocks, blocks); /* nothing kept */
    CHECK_EQ(host_heap_full, 0);
}

/* more edited contacts than the largest table: said */
static void test_many_edits(void)
{
    int w;

    f_log_len = f_needed_len = 0;
    for (uint32_t i = 1; i <= 700; i++) {
        add("JA1ABC", JAPAN, NULL, NULL, i, 0, 0);
        add("F1ABC", FRANCE, NULL, NULL, i, 1, 0);
    }
    w = warnings;
    marks(1);
    run(500);                           /* 700 in 1024: the table grew, nothing to say */
    CHECK_EQ(warnings, w);
    CHECK_EQ(is_new(JAPAN), 1);
    CHECK_EQ(is_new(FRANCE), 0);
    marks(0);
    f_needed_len = 0;
    for (uint32_t i = 701; i <= 1100; i++)
        add("F1ABC", FRANCE, NULL, NULL, i, 1, 0);
    marks(1);
    run(500);
    CHECK(needed_is_indexed());
    CHECK_EQ(warnings, w + 1);
    CHECK(strstr(last_warning, "edited or deleted") != NULL);
    marks(0);
}

/* 50,000 contacts: nothing longer than a window a poll, little heap */
static void test_big(void)
{
    char call[12], note[160];
    uint32_t most = 0, was;
    size_t heap0, peak = 0;
    int polls = 0;

    f_log_len = f_needed_len = 0;
    memset(note, 'x', sizeof note - 1);
    note[sizeof note - 1] = 0;
    for (uint32_t i = 1; i <= 50000; i++) {
        snprintf(call, sizeof call, "%c%c%u%c%c", 'A' + i % 26, 'A' + i / 26 % 26, (unsigned)(i % 10),
                 'A' + i / 7 % 26, 'A' + i / 11 % 26);
        add(call, i == 49999 ? ITALY : i % 2 ? USA : JAPAN, note, NULL, i, 0, 0);
        if (i % 100 == 0)
            add(call, FRANCE, NULL, NULL, i, 1, 0);
    }
    add(NULL, 0, NULL, NULL, 49999, 1, 1);      /* the only Italian, deleted */
    CHECK(f_log_len > 12u * 1024 * 1024);
    heap0 = host_heap_used;
    g_marks_on = 1;
    needed_card_recheck();
    log_bytes = was = 0;
    while (!needed_is_indexed() && polls < 20000) {
        run(1);
        polls++;
        if (log_bytes - was > most)
            most = log_bytes - was;
        was = log_bytes;
        if (host_heap_used - heap0 > peak)
            peak = host_heap_used - heap0;
    }
    printf("50,000 contacts, %u bytes: %d polls, at most %u bytes read in one, %u bytes of heap\n",
           (unsigned)f_log_len, polls, (unsigned)most, (unsigned)peak);
    CHECK(needed_is_indexed());
    CHECK(most <= 9 * 1024);
    CHECK(peak < 64 * 1024);
    CHECK_EQ(is_new(USA), 0);
    CHECK_EQ(is_new(FRANCE), 0);
    CHECK_EQ(is_new(ITALY), 1);
    run(100);
    /* the next start: the file, not the log */
    marks(0);
    log_bytes = 0;
    marks(1);
    CHECK(needed_is_indexed());
    CHECK(log_bytes <= 2048);
    marks(0);
}

/* the "Awards I flag" page: the screen's side never touches the card */
static void test_awards(void)
{
    int asks;

    f_awards_len = 0;
    ic705_dir = 11;
    run(5);
    asks = card_asks;
    CHECK_EQ(needed_card_awards(), 0xFFFFFFFFu);        /* marks off too */
    CHECK_EQ(card_asks, asks);
    awards_writes = 0;
    marks(1);
    needed_card_set_awards(1u << SBX_NA_DXCC_CW);
    asks = card_asks;
    needed_card_set_awards(1u << SBX_NA_DXCC_MIXED);
    CHECK_EQ(needed_card_awards(), 1u << SBX_NA_DXCC_MIXED);
    CHECK_EQ(card_asks, asks);
    run(5);
    CHECK_EQ(needed_awards_mask(), 1u << SBX_NA_DXCC_MIXED);    /* the marks at once */
    CHECK_EQ(awards_writes, 0);
    run(3000);
    CHECK_EQ(awards_writes, 1);
    /* none at all is an answer too: not "all" at the next start */
    needed_card_set_awards(0);
    run(3000);
    CHECK_EQ(awards_writes, 2);
    CHECK_EQ(is_new(USA), -1);
    ic705_dir = 12;
    run(20);
    CHECK_EQ(needed_card_awards(), 0);
    /* a file with nothing in it we know: all, as with none */
    strcpy((char *)f_awards, "hello\n");
    f_awards_len = 6;
    ic705_dir = 13;
    run(20);
    CHECK_EQ(needed_card_awards(), 0xFFFFFFFFu);
    marks(0);
}

/* ---- LOG.STA ---- */
static void sta(uint32_t id, int service, int state)
{
    uint8_t *p = f_sta + f_sta_len;
    int n = sbx_logj_status_write(id, 0, service, state, 20250602, p, 80);

    CHECK(n > 0);
    f_sta_len += (uint32_t)n;           /* as qso_status() has it */
    f_sta[f_sta_len++] = '\r';
    f_sta[f_sta_len++] = '\n';
}
enum { LOTW = 0, QRZ = 1, EQSL = 3, SENT = 1, DONE = 2, REFUSED = 3, CONFIRMED = 5 };

static const char *mark(const char *call)
{
    static char m[8];

    needed_mark(call, "20M", "FT8", NULL, NEEDED_PATH_DIRECT, NULL, m, sizeof m);
    return m;
}

static void fresh_card(uint32_t dir)
{
    f_log_len = f_needed_len = f_sta_len = f_awards_len = 0;
    g_next_id = 1;
    ic705_dir = dir;
}

/* "?" goes when LOG.STA says LoTW has confirmed the contact */
static void test_confirmed(void)
{
    int blocks;

    fresh_card(20);
    for (uint32_t i = 1; i <= 9; i++) {
        static const char *const who[] = { "DL1ABC", "F1ABC", "I1ABC", "JA1ABC", "VE3ABC", "OZ1ABC", "SM5ABC", "ON4ABC", "OH2ABC" };

        logged(who[i - 1], 0, i, 0, 0);
    }
    sta(1, LOTW, SENT);
    sta(1, LOTW, CONFIRMED);            /* DL */
    sta(2, LOTW, DONE);                 /* F: only stored there */
    sta(3, QRZ, CONFIRMED);             /* I: no award here counts that */
    sta(4, LOTW, CONFIRMED);            /* JA: taken back, the last line stands */
    sta(4, LOTW, REFUSED);
    sta(5, LOTW, CONFIRMED);            /* VE: spoilt below */
    f_sta[f_sta_len - 4] ^= 1;
    sta(400000, LOTW, CONFIRMED);       /* a number no contact has */
    marks(1);
    needed_card_set_awards(1u << SBX_NA_DXCC_MIXED);
    run(3000);
    CHECK_STR(mark("DL9XYZ"), "");
    CHECK_STR(mark("F9XYZ"), "? ");
    CHECK_STR(mark("I9XYZ"), "? ");
    CHECK_STR(mark("JA9XYZ"), "? ");
    CHECK_STR(mark("VE9XYZ"), "? ");
    CHECK_STR(mark("W1ABC"), "E ");

    /* one more, while the marks are up: once the log is quiet */
    run(60000);
    full_reads = 0;
    sta(2, LOTW, CONFIRMED);
    g_written++;
    run(5);
    CHECK_STR(mark("F9XYZ"), "? ");
    run(31000);
    CHECK_STR(mark("F9XYZ"), "");
    CHECK_STR(mark("DL9XYZ"), "");
    CHECK_EQ(full_reads, 2);
    /* the upload's other lines ask for no rebuild */
    full_reads = 0;
    sta(6, LOTW, SENT);
    sta(6, LOTW, DONE);
    g_written += 2;
    run(60000);
    CHECK_EQ(full_reads, 0);

    /* confirmed while the marks were off: NEEDED.BIN is from before */
    marks(0);
    sta(6, LOTW, CONFIRMED);
    f_sta[f_sta_len++] = 'S';           /* and the next line cut short */
    full_reads = 0;
    marks(1);
    run(31000);
    CHECK_STR(mark("OZ9XYZ"), "");
    CHECK_EQ(full_reads, 2);
    run(60000);
    marks(0);
    full_reads = 0;
    marks(1);                           /* nothing new: just loaded */
    run(31000);
    CHECK_STR(mark("OZ9XYZ"), "");
    CHECK_EQ(full_reads, 0);

    /* LOG.STA of another card, or made anew: not what the store was built with */
    marks(0);
    f_sta_len = 0;
    sta(7, LOTW, CONFIRMED);
    marks(1);
    run(31000);
    CHECK_STR(mark("SM9XYZ"), "");
    CHECK_STR(mark("DL9XYZ"), "? ");

    /* a store from before this table of entities, or without its end: built anew */
    run(60000);
    marks(0);
    f_needed[f_needed_len - 8] ^= 1;    /* dxcc */
    full_reads = 0;
    marks(1);
    CHECK_EQ(full_reads, 2);
    marks(0);
    f_needed_len -= 20;
    full_reads = 0;
    marks(1);
    CHECK_EQ(full_reads, 2);

    /* LOG.STA can not be read: no marks, and later again */
    marks(0);
    f_needed_len = 0;
    blocks = host_heap_blocks;
    fail_sta = 1;
    marks(1);
    CHECK_STR(mark("SM9XYZ"), "");
    CHECK(!needed_is_indexed());
    run(12000);
    CHECK(needed_is_indexed());
    CHECK_STR(mark("DL9XYZ"), "? ");
    marks(0);
    CHECK_EQ(host_heap_blocks, blocks);

    /* a longer file than a window; the numbers past the table's end */
    f_sta_len = 0;
    for (uint32_t i = 0; i < 3000; i++)
        sta(i % 2 ? 8 : 9, LOTW, i > 2990 ? CONFIRMED : SENT);
    memset(f_sta + 20000, 'x', 20000);  /* and a hole in it */
    f_needed_len = 0;
    marks(1);
    run(50);
    CHECK_STR(mark("ON9XYZ"), "");
    CHECK_STR(mark("OH9XYZ"), "");
    marks(0);
    logged("PA1ABC", 0, 3000, 0, 0);    /* the table grows; what it had stays */
    sta(3000, LOTW, CONFIRMED);
    logged("LA1ABC", 0, NC_STA_IDS + 5u, 0, 0);
    sta(NC_STA_IDS + 5u, LOTW, CONFIRMED);
    f_needed_len = 0;
    warnings = 0;
    marks(1);
    run(50);
    CHECK_STR(mark("LA9XYZ"), "? ");
    CHECK_STR(mark("PA9XYZ"), "");
    CHECK_STR(mark("ON9XYZ"), "");
    CHECK_EQ(warnings, 1);
    marks(0);
    CHECK_EQ(host_heap_blocks, blocks);
    CHECK_EQ(host_heap_full, 0);
}

/* "awards only" import: AWDLOG.ADI is folded into the marks without its
 * contacts being in the browsable log; a confirmation in an AWDLOG record
 * counts; a change to AWDLOG.ADI makes the store rebuild, not just load */
static void test_awards_only(void)
{
    marks(0);
    f_log_len = f_needed_len = f_awdlog_len = 0;
    g_next_id = 1;

    add("K1ABC", USA, "MA", NULL, 1, 0, 0);     /* only USA is in the log */
    g_next_id = 2;
    marks(1);
    CHECK(needed_is_indexed());
    CHECK_EQ(is_new(USA), 0);                   /* USA worked (logged) */
    CHECK_EQ(is_new(GERMANY), 1);               /* Germany not worked yet */
    CHECK_EQ(is_new(JAPAN), 1);

    /* an awards-only import brings Germany (confirmed) and Japan; the log is
     * untouched, so needed re-reads only when AWDLOG.ADI changes the store. A
     * rebuild re-saves NEEDED.BIN; a pure load does not (needed_writes). */
    add_awd("DL1ABC", GERMANY, "Y", 1);
    add_awd("JA1ABC", JAPAN, NULL, 2);
    marks(0);
    {
        int w0 = needed_writes;
        marks(1);                               /* load_store sees AWDLOG grew -> rebuild */
        CHECK(needed_is_indexed());
        CHECK(needed_writes > w0);              /* it rebuilt (folded AWDLOG) and re-saved */
    }
    CHECK_EQ(is_new(GERMANY), 0);               /* now worked via the awards-only log */
    CHECK_EQ(is_new(JAPAN), 0);
    CHECK_EQ(is_new(FRANCE), 1);                 /* still not worked */

    /* unchanged AWDLOG.ADI: the store LOADS, no rebuild, no re-save */
    marks(0);
    {
        int w0 = needed_writes;
        marks(1);
        CHECK(needed_is_indexed());
        CHECK_EQ(needed_writes, w0);            /* loaded from NEEDED.BIN, nothing re-saved */
    }
    CHECK_EQ(is_new(GERMANY), 0);               /* still worked after a plain load */

    f_awdlog_len = 0;                            /* leave the card clean for later tests */
}

int main(void)
{
    test_first();
    test_while_on();
    test_stale_after_deletion();
    test_torn_and_other();
    test_card_error();
    test_many_edits();
    test_big();
    test_awards();
    test_awards_only();
    test_confirmed();
    CHECK(!needed_is_on());
    return check_done("test_needed_card");
}

#else
int main(void)
{
    printf("test_needed_card: skipped (needs SBX_MODES_HOST_LIB)\n");
    return check_done("test_needed_card");
}
#endif
