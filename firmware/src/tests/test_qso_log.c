/* The one whole-radio logbook (app/qso_log.c) on a FAT card image: the only
 * writer appends one record a line to BOOK\LOG.ADI; 1,000 saves read back;
 * a power cut at each write step leaves a readable file and loses at most
 * the record being written; the id continues after a restart; a full queue
 * reports; status lines to LOG.STA; the recent list; worked-before over a
 * CALLS.IDX. Calls made up (K1ABC, W1AW, N0CALL). Uses crates/logbook's C
 * interface (shackbox_logj.h) for the record bytes. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "shackbox_logj.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/qso_log.c"

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static char got[256 * 1024] __attribute__((aligned(4)));

static void reset_module(void)
{
    memset(pend, 0, sizeof pend);
    pend_n = 0;
    next_id = 1;
    id_known = 0;
    memset(&st, 0, sizeof st);
    memset(recent, 0, sizeof recent);
    recent_n = 0;
    memset(wb_cache, 0, sizeof wb_cache);
    wb_cache_at = 0;
    memset(&wb, 0, sizeof wb);
    jdir = jdir_of = 0;
    need_nl[0] = need_nl[1] = 0;
    failed = 0;
    want_scan = 1;
}

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    reset_module();
    if (system("rm -f ql.img; mkfs.vfat -C -F 16 ql.img 16384 >/dev/null") ||
        !(fp = fopen("ql.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &cluster), 0);
    ic705_dir = cluster;
    CHECK_EQ(sdp_start(), 0);
}

static void restart(void)
{
    uint32_t cluster, size;

    reset_module();
    cache_valid = 0;
    dirty = 0;
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_find_in(0, "IC-705", 1, &cluster, &size), 0);
    ic705_dir = cluster;
    CHECK_EQ(sdp_start(), 0);
}

/* file @name of kind @k into got[], NUL-ended; its size, -1 none */
static int file_in(int k, const char *name)
{
    uint32_t dir, cl, size;

    if (sdp_find(k, name, &dir, &cl, &size))
        return -1;
    if (size >= sizeof got)
        return -2;
    if (size)
        CHECK_EQ(fat_load(cl, size, (uint8_t *)got, sizeof got - 1), 0);
    got[size] = 0;
    return (int)size;
}

/* drive the card until every queued record is written (no failure) */
static void drain(void)
{
    for (int i = 0; i < 2 * QSO_PEND + 4; i++)
        qso_log_poll();
}

/* a made-up contact: call "K1AB<nn>", 20 m FT8 at UTC @hhmmss on 2026-11-02 */
static void a_contact(struct sbx_logj_entry *e, char *call, int n, uint32_t hhmmss)
{
    snprintf(call, 12, "K%04dAB", n);
    memset(e, 0, sizeof *e);
    e->call = call;
    e->date = 20261102;
    e->time = hhmmss;
    e->freq_hz = 14074000;
    e->mode = "FT8";
    e->rst_sent = "-08";
    e->rst_rcvd = "-12";
    e->tsrc = 'G';
}

/* count the records in got[0..size) and gather their ids (<= cap of them) */
static int ids_got[1100];
static int n_ids;
static void id_cb(const struct sbx_logj_entry *e, void *user)
{
    (void)user;
    if (n_ids < (int)(sizeof ids_got / sizeof ids_got[0]))
        ids_got[n_ids++] = (int)e->id;
}
static int count_records(int size, uint32_t *skipped)
{
    char lb[QSO_LINE_MAX];

    n_ids = 0;
    if (size <= 0)
        return 0;
    return sbx_logj_read((uint8_t *)got, (uint32_t)size, (uint8_t *)lb, sizeof lb, 0, id_cb, 0,
                         skipped);
}

/* ---- the tests ---- */

static void test_thousand(void)
{
    struct sbx_logj_entry e;
    char call[16];
    uint32_t sk = 0;
    int size, got_n;

    make_card();
    qso_log_poll();                     /* scan the (empty) tail: ids start at 1 */
    CHECK_EQ(id_known, 1);
    for (int i = 1; i <= 1000; i++) {
        a_contact(&e, call, i, (uint32_t)(100 + i));
        while (qso_save(&e) < 0)
            drain();
    }
    drain();
    size = file_in(SDP_BOOK, BOOK_LOG_FILE);
    CHECK(size > 0);
    got_n = count_records(size, &sk);
    CHECK_EQ(got_n, 1000);
    CHECK_EQ(sk, 0);
    /* the ids are 1..1000, each once */
    {
        static char seen[1001];
        int ok = n_ids == 1000;
        memset(seen, 0, sizeof seen);
        for (int i = 0; i < n_ids; i++)
            if (ids_got[i] >= 1 && ids_got[i] <= 1000 && !seen[ids_got[i]])
                seen[ids_got[i]] = 1;
            else
                ok = 0;
        for (int i = 1; i <= 1000; i++)
            if (!seen[i])
                ok = 0;
        CHECK(ok);
    }
}

static void test_restart_id(void)
{
    struct sbx_logj_entry e;
    char call[16];
    int id;

    make_card();
    qso_log_poll();
    for (int i = 1; i <= 5; i++) {
        a_contact(&e, call, i, (uint32_t)(100 + i));
        CHECK(qso_save(&e) == i);
    }
    drain();
    restart();
    qso_log_poll();                     /* scans the tail: last id 5 */
    CHECK_EQ(id_known, 1);
    CHECK_EQ(next_id, 6);
    a_contact(&e, call, 6, 60);
    id = qso_save(&e);
    CHECK_EQ(id, 6);                    /* the id continues, no reuse */
    drain();
    {
        uint32_t sk = 0;
        int size = file_in(SDP_BOOK, BOOK_LOG_FILE);
        CHECK_EQ(count_records(size, &sk), 6);
    }
}

static void test_power_cut(void)
{
    struct sbx_logj_entry e;
    char call[16];

    /* a write that fails part way (the bytes land but the error is seen):
     * the record is kept and written again, and the file still parses */
    for (int step = 1; step <= 6; step++) {
        uint32_t sk = 0, dir, cl, size;
        int size2, recs;

        make_card();
        qso_log_poll();
        for (int i = 1; i <= 3; i++) {  /* three good records first */
            a_contact(&e, call, i, (uint32_t)(100 + i));
            CHECK(qso_save(&e) > 0);
            drain();
        }
        /* queue a fourth, then fail the step'th sector write of the append */
        a_contact(&e, call, 4, 444);
        CHECK(qso_save(&e) > 0);
        CHECK_EQ(sdp_find(SDP_BOOK, BOOK_LOG_FILE, &dir, &cl, &size), 0);
        host_card_fail_write(0, (uint32_t)step);   /* the step'th write anywhere */
        host_card_fail_written(1);                 /* the bytes land, then the error */
        qso_log_poll();                            /* the append fails: record kept */
        host_card_fail_write(0, 0);                /* no more failures */
        /* the file as it is now still parses; at most the 4th is missing */
        size2 = file_in(SDP_BOOK, BOOK_LOG_FILE);
        if (size2 > 0) {
            recs = count_records(size2, &sk);
            CHECK(recs >= 3 && recs <= 4);
        }
        /* retry: the kept record is written, the log has all four */
        drain();
        size2 = file_in(SDP_BOOK, BOOK_LOG_FILE);
        CHECK(size2 > 0);
        recs = count_records(size2, &sk);
        CHECK_EQ(recs, 4);
    }
}

static void test_full_queue(void)
{
    struct sbx_logj_entry e;
    char call[16];
    struct qso_log_status s;
    int refused = 0;

    make_card();
    qso_log_poll();                     /* id_known, but do NOT drain */
    for (int i = 1; i <= QSO_PEND + 4; i++) {
        a_contact(&e, call, i, (uint32_t)(100 + i));
        if (qso_save(&e) < 0)
            refused++;
    }
    CHECK(refused == 4);                /* QSO_PEND accepted, the rest refused */
    qso_log_status(&s);
    CHECK_EQ(s.full, 1);                /* a save was refused (the flag is sticky) */
    CHECK_EQ(s.pend, QSO_PEND);
    drain();                            /* the queue empties; all QSO_PEND written */
    qso_log_status(&s);
    CHECK_EQ(s.pend, 0);
    /* a later successful save clears the refused flag */
    a_contact(&e, call, 99, 99);
    CHECK(qso_save(&e) > 0);
    qso_log_status(&s);
    CHECK_EQ(s.full, 0);
}

static void test_status_lines(void)
{
    uint32_t id = 0, rev = 0, day = 0;
    int svc = -1, state_ = -1, size;

    make_card();
    qso_log_poll();
    CHECK_EQ(qso_status(7, 0, 0 /*LOTW*/, 1 /*SENT*/, 20261102), 0);
    CHECK_EQ(qso_status(7, 0, 0, 5 /*CONFIRMED*/, 20261103), 0);
    drain();
    size = file_in(SDP_BOOK, BOOK_STA_FILE);
    CHECK(size > 0);
    /* the first line (to the first CR/LF) parses */
    {
        int l = 0;
        while (l < size && got[l] != '\r' && got[l] != '\n')
            l++;
        CHECK_EQ(sbx_logj_status_parse((uint8_t *)got, (uint32_t)l, &id, &rev, &svc, &state_, &day),
                 0);
        CHECK(id == 7 && svc == 0 && state_ == 1);
    }
    /* LOG.ADI was not touched by a status line */
    CHECK_EQ(file_in(SDP_BOOK, BOOK_LOG_FILE), -1);
}

static void test_recent(void)
{
    struct sbx_logj_entry e;
    char call[16];
    uint8_t lb[QSO_LINE_MAX];

    make_card();
    qso_log_poll();
    for (int i = 1; i <= QSO_RECENT_N + 3; i++) {
        a_contact(&e, call, i, (uint32_t)(1000 + i));
        CHECK(qso_save(&e) > 0);
        drain();                        /* each drain re-reads the tail -> recent refresh */
    }
    /* the newest is i = N+3 (time 1000 + N + 3); oldest kept is i = 4 */
    CHECK_EQ(qso_recent(0, &e, lb, sizeof lb), 1);
    CHECK_EQ(e.time, (uint32_t)(1000 + QSO_RECENT_N + 3));
    CHECK_EQ(qso_recent(QSO_RECENT_N - 1, &e, lb, sizeof lb), 1);
    CHECK_EQ(e.time, (uint32_t)(1000 + 4));
    CHECK_EQ(qso_recent(QSO_RECENT_N, &e, lb, sizeof lb), 0);   /* no older kept */
}

/* build a CALLS.IDX with @n calls (sorted by hash), each worked on band
 * @band class @cls, and write it to BOOK */
static void make_calls_idx(const char *const *calls, int n, int band, int cls)
{
    uint8_t ent[64][SBX_LOGJ_CALLTABLE_ENTRY];
    uint32_t h[64];
    uint32_t dir;

    for (int i = 0; i < n; i++) {
        h[i] = sbx_logj_call_hash32(calls[i]);
        memset(ent[i], 0, SBX_LOGJ_CALLTABLE_ENTRY);
        ent[i][0] = (uint8_t)h[i];
        ent[i][1] = (uint8_t)(h[i] >> 8);
        ent[i][2] = (uint8_t)(h[i] >> 16);
        ent[i][3] = (uint8_t)(h[i] >> 24);
        int bit = band * 4 + cls;
        ent[i][4 + bit / 8] |= (uint8_t)(1 << (bit % 8));
    }
    /* sort entries by hash ascending (small n: insertion) */
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && h[j - 1] > h[j]; j--) {
            uint32_t th = h[j]; h[j] = h[j - 1]; h[j - 1] = th;
            uint8_t tmp[SBX_LOGJ_CALLTABLE_ENTRY];
            memcpy(tmp, ent[j], SBX_LOGJ_CALLTABLE_ENTRY);
            memcpy(ent[j], ent[j - 1], SBX_LOGJ_CALLTABLE_ENTRY);
            memcpy(ent[j - 1], tmp, SBX_LOGJ_CALLTABLE_ENTRY);
        }
    CHECK_EQ(sdp_write_dir(SDP_BOOK, 0x5B87, 0, &dir), 0);
    CHECK_EQ(fat_write(dir, BOOK_CALLS_FILE, (const uint8_t *)ent,
                       (uint32_t)n * SBX_LOGJ_CALLTABLE_ENTRY, 0x5B87, 0),
             0);
}

static int worked_wait(const char *call, int band, int cls)
{
    int a;

    qso_worked_ask(call, band, cls);
    for (int i = 0; i < 64; i++) {
        a = qso_worked_answer(call, band, cls);
        if (a != QSO_WB_PENDING)
            return a;
        qso_log_poll();
    }
    return qso_worked_answer(call, band, cls);
}

static void test_worked_before(void)
{
    static const char *const calls[] = { "K1ABC", "W1AW", "N0CALL", "VE3XYZ", "G0ABC" };
    int band;

    make_card();
    qso_log_poll();
    band = sbx_logj_band_id(14074000);

    /* no CALLS.IDX: not known (a call not queried again, so no stale cache) */
    CHECK_EQ(worked_wait("T3ST", band, 3), QSO_WB_UNKNOWN);

    make_calls_idx(calls, 5, band, 3 /*DATA*/);
    /* worked on 20 m DATA */
    CHECK_EQ(worked_wait("K1ABC", band, 3), QSO_WB_WORKED);
    CHECK_EQ(worked_wait("G0ABC", band, 3), QSO_WB_WORKED);
    /* worked, but not on this class (CW) */
    CHECK_EQ(worked_wait("W1AW", band, 0 /*CW*/), QSO_WB_NOT);
    /* a call not in the table: never */
    CHECK_EQ(worked_wait("ZZ9ZZZ", band, 3), QSO_WB_NEVER);
}

int main(void)
{
    test_thousand();
    test_restart_id();
    test_power_cut();
    test_full_queue();
    test_status_lines();
    test_recent();
    test_worked_before();
    return check_done("test_qso_log");
}
