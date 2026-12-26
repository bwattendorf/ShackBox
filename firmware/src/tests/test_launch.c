/* lib/launch.c: the launch block between ShackBox and a card app. Round
 * trips of IN and OUT; every corruption ignored whole (each header byte,
 * each record byte, a size past the half, version 0, another start's seq);
 * unknown tags and longer or shorter records read both ways (an old app
 * with a new ShackBox and the other way round); records that do not fit
 * dropped; the settings write-back refused; and a fuzz of random blocks,
 * sealed and not, that never reads outside the block (built with the
 * address and undefined-behaviour checks). */
#include "host.h"
#include <stdlib.h>
#include "lib.h"
#include "launch.h"

static uint8_t block[LAUNCH_SIZE];

/* the text ends inside its @n bytes */
static int ends_in(const char *t, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        if (!t[i])
            return 1;
    return 0;
}

static void full_in(struct launch_in *in)
{
    launch_in_init(in);
    in->source = LAUNCH_SRC_CONSOLE;
    in->has_tune = 1;
    in->tune = (struct launch_tune){ 0, 14078000, 2 };
    in->has_cp = 1;
    in->cp = (struct launch_cp){ 146940000, 146340000, 0x80010203u, 1, 1, 2, 3, 4, 1, 1, 5, 6, 1, 0754 };
    CHECK_EQ(launch_in_add_arg(in, "call=W1AW"), 0);
    CHECK_EQ(launch_in_add_arg(in, "view=LOOKUP"), 0);
    CHECK_EQ(launch_in_add_arg(in, "empty="), 0);
}

static int same_in(const struct launch_in *a, const struct launch_in *b)
{
    return a->source == b->source && a->has_tune == b->has_tune && a->tune.rx == b->tune.rx &&
           a->tune.hz == b->tune.hz && a->tune.mode == b->tune.mode && a->n_args == b->n_args &&
           a->args_len == b->args_len && !memcmp(a->args, b->args, a->args_len) && a->has_cp == b->has_cp &&
           (!a->has_cp || !memcmp(&a->cp, &b->cp, sizeof a->cp));
}

/* a sealed IN half of @used bytes of records @rec, version @ver, @seq */
static void raw_half(uint8_t *half, unsigned size, uint32_t magic, int ver, uint32_t seq, const uint8_t *rec,
                     unsigned used)
{
    uint32_t crc = crc32(rec, used);

    memset(half, 0, size);
    memcpy(half + LAUNCH_HEAD, rec, used);
    half[0] = magic;
    half[1] = magic >> 8;
    half[2] = magic >> 16;
    half[3] = magic >> 24;
    half[4] = ver;
    half[5] = ver >> 8;
    half[6] = used;
    half[7] = used >> 8;
    half[8] = seq;
    half[9] = seq >> 8;
    half[10] = seq >> 16;
    half[11] = seq >> 24;
    half[12] = crc;
    half[13] = crc >> 8;
    half[14] = crc >> 16;
    half[15] = crc >> 24;
}

static uint32_t rnd_state = 12345;
static uint32_t rnd(void)
{
    rnd_state = rnd_state * 1103515245u + 12345u;
    return rnd_state >> 8;
}

/* @in's args are within their room, each ended */
static int texts_end(const struct launch_in *in)
{
    return in->args_len <= sizeof in->args && (!in->args_len || !in->args[in->args_len - 1]);
}

int main(void)
{
    struct launch_in in, got;
    struct launch_out o;
    struct launch_w w;
    uint8_t *ih = LAUNCH_IN(block), *oh = LAUNCH_OUT(block);
    const uint32_t seq = 0xC0FFEE01u;
    static uint8_t tail[300];

    CHECK_EQ(LAUNCH_IN_SIZE + LAUNCH_OUT_SIZE + LAUNCH_KEPT_SIZE, LAUNCH_SIZE);
    CHECK(LAUNCH_KEPT(block) == LAUNCH_OUT(block) + LAUNCH_OUT_SIZE);
    CHECK(LAUNCH_SIZE <= RAM_STACK - RAM_LAUNCH);       /* below the stacks */

    /* ---- nothing there: zeros, or the other half's magic */
    CHECK_EQ(launch_in_get(ih, seq, &got), LAUNCH_NONE);
    CHECK_EQ(got.has_tune, 0);
    CHECK_EQ(launch_out_get(oh, seq, &o), LAUNCH_NONE);

    /* ---- IN: a round trip of everything */
    full_in(&in);
    CHECK_EQ(launch_in_put(ih, seq, &in), 0);
    CHECK_EQ(launch_in_get(ih, seq, &got), LAUNCH_OK);
    CHECK(same_in(&in, &got));
    CHECK_EQ(got.unknown, 0);
    CHECK(host_same(launch_in_arg(&got, "call"), "W1AW"));
    CHECK(host_same(launch_in_arg(&got, "CALL"), "W1AW"));      /* the key's case ignored */
    CHECK(host_same(launch_in_arg(&got, "empty"), ""));
    CHECK(launch_in_arg(&got, "cal") == 0);
    CHECK(launch_in_arg(&got, "nope") == 0);
    CHECK_EQ(launch_out_get(ih, seq, &o), LAUNCH_NONE);         /* IN is not OUT */
    /* only what was set: an empty IN reads as empty */
    launch_in_init(&in);
    CHECK_EQ(launch_in_put(ih, seq, &in), 0);
    CHECK_EQ(launch_in_get(ih, seq, &got), LAUNCH_OK);
    CHECK(same_in(&in, &got));

    /* ---- the code plug channel: whole or not at all (a part of it this
     * side does not know could be the one that refuses) */
    {
        uint8_t rec[2 + LAUNCH_CP_LEN + 4];
        struct launch_cp c;
        static const uint8_t bytes[LAUNCH_CP_LEN] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20,
                                                      21, 22, 23, 24 };

        for (unsigned n = 0; n <= LAUNCH_CP_LEN + 4; n++) {
            memset(rec, 0, sizeof rec);
            launch_w_begin(&w, ih, LAUNCH_IN_SIZE);
            memcpy(rec, bytes, sizeof bytes);
            CHECK_EQ(launch_w_add(&w, LT_CP, rec, n), 0);
            launch_w_seal(&w, LAUNCH_IN_MAGIC, seq);
            CHECK_EQ(launch_in_get(ih, seq, &got), LAUNCH_OK);
            CHECK_EQ(got.has_cp, n == LAUNCH_CP_LEN);
        }
        CHECK_EQ(launch_cp_get(bytes, LAUNCH_CP_LEN, &c), 1);       /* each byte its place */
        CHECK_EQ(c.hz, 0x04030201u);
        CHECK_EQ(c.tx_hz, 0x08070605u);
        CHECK_EQ(c.id, 0x0C0B0A09u);
        CHECK_EQ(c.rx_only, 14);
        CHECK_EQ(c.rule, 15);
        launch_cp_put(rec, &c);
        CHECK(!memcmp(rec, bytes, LAUNCH_CP_LEN));
    }

    /* ---- the args: keys checked, room counted */
    launch_in_init(&in);
    CHECK_EQ(launch_in_add_arg(&in, "=x"), -1);
    CHECK_EQ(launch_in_add_arg(&in, "novalue"), -1);
    CHECK_EQ(launch_in_add_arg(&in, "bad key=x"), -1);
    CHECK_EQ(launch_in_add_arg(&in, "k=tab\there"), -1);
    CHECK_EQ(launch_in_add_arg(&in, "averyveryverylongkey=x"), -1);
    CHECK_EQ(launch_in_add_arg(&in, "peer_call-2=VE3XYZ"), 0);
    CHECK_EQ(in.n_args, 1);
    {
        char kv[LAUNCH_ARG_MAX + 2];
        int added = 0;

        memset(kv, 'v', sizeof kv);
        kv[0] = 'k';
        kv[1] = '=';
        kv[LAUNCH_ARG_MAX + 1] = 0;
        CHECK_EQ(launch_in_add_arg(&in, kv), -1);       /* one too long */
        kv[LAUNCH_ARG_MAX] = 0;
        for (int i = 0; i < 20; i++)
            if (!launch_in_add_arg(&in, kv))
                added++;
        CHECK(added >= 1);
        CHECK(in.args_len <= LAUNCH_ARGS_MAX);
        CHECK_EQ(added, (LAUNCH_ARGS_MAX - (int)strlen("peer_call-2=VE3XYZ") - 1) / (LAUNCH_ARG_MAX + 1));
    }
    /* as many args as there is room for, the longest and the shortest: IN holds them all */
    CHECK_EQ(launch_in_put(ih, seq, &in), 0);
    CHECK_EQ(launch_in_get(ih, seq, &got), LAUNCH_OK);
    CHECK(same_in(&in, &got));
    full_in(&in);
    while (!launch_in_add_arg(&in, "k="))
        ;
    CHECK(in.args_len > LAUNCH_ARGS_MAX - 3);
    CHECK_EQ(launch_in_put(ih, seq, &in), 0);
    CHECK_EQ(launch_in_get(ih, seq, &got), LAUNCH_OK);
    CHECK(same_in(&in, &got));
    /* more than IN holds (only args not made by launch_in_add_arg: empty
     * ones, two bytes of record each): what fitted written and sealed, -1 said */
    launch_in_init(&in);
    CHECK_EQ(launch_in_add_arg(&in, "peer_call-2=VE3XYZ"), 0);
    in.args_len = LAUNCH_ARGS_MAX;
    CHECK_EQ(launch_in_put(ih, seq, &in), -1);
    CHECK_EQ(launch_in_get(ih, seq, &got), LAUNCH_OK);
    CHECK_EQ(got.n_args, 1);
    CHECK(host_same(launch_in_arg(&got, "peer_call-2"), "VE3XYZ"));

    /* ---- every corruption: the whole half ignored */
    full_in(&in);
    CHECK_EQ(launch_in_put(ih, seq, &in), 0);
    {
        unsigned used = ih[6] | ih[7] << 8;
        int all = 1;

        for (unsigned i = 0; i < LAUNCH_HEAD + used; i++) {
            for (int bit = 0; bit < 8; bit++) {
                int r;

                ih[i] ^= 1u << bit;
                r = launch_in_get(ih, seq, &got);
                if (i == 4 || i == 5) {         /* the version: any >= 1 is read */
                    if (!((ih[4] | ih[5] << 8) == 0 ? r == LAUNCH_BAD_VERSION : r == LAUNCH_OK))
                        all = 0;
                } else if (r == LAUNCH_OK || got.has_tune || got.n_args || got.source) {
                    all = 0;
                }
                ih[i] ^= 1u << bit;
            }
        }
        CHECK(all);
        CHECK_EQ(launch_in_get(ih, seq, &got), LAUNCH_OK);
        CHECK_EQ(launch_in_get(ih, seq + 1, &got), LAUNCH_STALE);   /* another start's */
        CHECK_EQ(got.has_tune, 0);
        ih[6] = 0xFF;                                               /* used past the half */
        ih[7] = 0xFF;
        CHECK_EQ(launch_in_get(ih, seq, &got), LAUNCH_BAD_SIZE);
        ih[6] = used;
        ih[7] = used >> 8;
        ih[4] = ih[5] = 0;
        CHECK_EQ(launch_in_get(ih, seq, &got), LAUNCH_BAD_VERSION);
    }
    /* the same over the OUT half */
    launch_out_begin(&w, oh, seq);
    CHECK_EQ(launch_out_text(&w, seq, LT_MSG, "Saved 3 charts"), 0);
    {
        int all = 1;

        for (unsigned i = 0; i < LAUNCH_HEAD + 2 + 14; i++) {
            if (i == 4 || i == 5)
                continue;
            oh[i] ^= 0x10;
            if (launch_out_get(oh, seq, &o) == LAUNCH_OK || o.msg[0])
                all = 0;
            oh[i] ^= 0x10;
        }
        CHECK(all);
    }

    /* ---- OUT: a round trip; the last TUNED/MSG/NEXT counts; LOG in order */
    launch_out_begin(&w, oh, seq);
    CHECK_EQ(launch_out_get(oh, seq, &o), LAUNCH_OK);           /* begun: whole and empty */
    CHECK_EQ(o.n_log, 0);
    CHECK_EQ(o.has_tuned, 0);
    {
        struct launch_tune t1 = { 0, 7074000, 2 }, t2 = { 0, 14074000, 3 }, sub = { 1, 145500000, 7 };

        CHECK_EQ(launch_out_tuned(&w, seq, &t1), 0);
        CHECK_EQ(launch_out_text(&w, seq, LT_LOG, "<CALL:4>W1AW<QSO_DATE:8>20261224<TIME_ON:4>1200<MODE:3>FT8<EOR>"), 0);
        CHECK_EQ(launch_out_text(&w, seq, LT_MSG, "first"), 0);
        CHECK_EQ(launch_out_text(&w, seq, LT_LOG, "<CALL:5>VE3XX<QSO_DATE:8>20261224<TIME_ON:4>1201<MODE:2>CW<EOR>"), 0);
        CHECK_EQ(launch_out_text(&w, seq, LT_MSG, "second"), 0);
        CHECK_EQ(launch_out_tuned(&w, seq, &t2), 0);
        CHECK_EQ(launch_out_tuned(&w, seq, &sub), 0);   /* a second receiver's: not taken for the main one's */
        CHECK_EQ(launch_out_get(oh, seq, &o), LAUNCH_OK);
        CHECK(o.has_tuned);
        CHECK_EQ(o.tuned.hz, 14074000);
        CHECK_EQ(o.tuned.mode, 3);
        CHECK_EQ(o.tuned.rx, 0);
        CHECK(host_same(o.msg, "second"));
        CHECK_EQ(o.n_log, 2);
        CHECK_EQ(o.unknown, 0);
    }
    {
        char t[300];

        CHECK(launch_out_log(oh, seq, 1, t, sizeof t) > 0);
        CHECK(host_same(t, "<CALL:5>VE3XX<QSO_DATE:8>20261224<TIME_ON:4>1201<MODE:2>CW<EOR>"));
        CHECK(launch_out_log(oh, seq, 0, t, 10) == 9);          /* cut to fit, NUL-ended */
        CHECK(host_same(t, "<CALL:4>W"));
        CHECK_EQ(launch_out_log(oh, seq, 2, t, sizeof t), -1);
        CHECK_EQ(launch_out_log(oh, seq + 1, 0, t, sizeof t), -1);      /* stale: none */
    }
    /* an app's tags only (no record of any other kind: none for transmit,
       none for settings); too long or not printable text refused */
    for (int tag = -1; tag < 300; tag++)
        if (tag != LT_TUNED && tag != LT_LOG && tag != LT_MSG)
            CHECK_EQ(launch_out_add(&w, seq, tag, "x", 1), -1);
    CHECK_EQ(launch_out_text(&w, seq, LT_MSG, "two\nlines"), -1);
    CHECK_EQ(launch_out_text(&w, seq, LT_LOG, "caf\xC3\xA9"), -1);
    {
        char longmsg[LAUNCH_MSG_MAX + 2];

        memset(longmsg, 'm', sizeof longmsg - 1);
        longmsg[sizeof longmsg - 1] = 0;
        CHECK_EQ(launch_out_text(&w, seq, LT_MSG, longmsg), -1);
        longmsg[LAUNCH_MSG_MAX] = 0;
        CHECK_EQ(launch_out_text(&w, seq, LT_MSG, longmsg), 0);
    }
    /* a MSG that is not text, written by hand: not shown */
    CHECK_EQ(launch_w_add(&w, LT_MSG, "\x1b[2J", 4), 0);
    launch_w_seal(&w, LAUNCH_OUT_MAGIC, seq);
    CHECK_EQ(launch_out_get(oh, seq, &o), LAUNCH_OK);
    CHECK_EQ(o.msg[0], 'm');
    /* the OUT half fills: records dropped whole, the block stays whole, and
       what the programs keep behind it stays */
    CHECK_EQ(launch_kept_get(LAUNCH_KEPT(block)), 0);
    launch_kept_put(LAUNCH_KEPT(block), 3);
    launch_out_begin(&w, oh, seq);
    {
        int n = 0;
        char rec[LAUNCH_LOG_MAX + 1];

        memset(rec, 'L', LAUNCH_LOG_MAX);
        rec[LAUNCH_LOG_MAX] = 0;
        while (!launch_out_text(&w, seq, LT_LOG, rec))
            n++;
        CHECK_EQ(n, (int)((LAUNCH_OUT_SIZE - LAUNCH_HEAD) / (LAUNCH_LOG_MAX + 2)));
        CHECK(w.full);
        CHECK_EQ(launch_out_get(oh, seq, &o), LAUNCH_OK);
        CHECK_EQ(o.n_log, n);
    }
    memcpy(tail, oh + LAUNCH_OUT_SIZE - 300, sizeof tail);
    launch_clear(ih);
    launch_clear(oh);
    launch_in_put(ih, seq + 1, &in);
    CHECK_EQ(launch_kept_get(LAUNCH_KEPT(block)), 3);
    launch_kept_put(LAUNCH_KEPT(block), 0);
    CHECK_EQ(launch_kept_get(LAUNCH_KEPT(block)), 0);
    CHECK(!memcmp(tail, oh + LAUNCH_OUT_SIZE - 300, sizeof tail));      /* nor is a contact touched by it */
    /* the RAM as power-on leaves it */
    for (int i = 0; i < 2000; i++) {
        uint8_t k[LAUNCH_KEPT_SIZE];

        for (unsigned j = 0; j < sizeof k; j++)
            k[j] = (uint8_t)rnd();
        CHECK_EQ(launch_kept_get(k), 0);
        launch_kept_put(k, 7);
        CHECK_EQ(launch_kept_get(k), 7);
        k[i % 12] ^= (uint8_t)(1 << i % 8);
        CHECK_EQ(launch_kept_get(k), 0);
    }

    /* ---- version skew: a newer writer's block (version 2, tags this
       reader does not know, longer records) is read for what is known */
    {
        uint8_t rec[300];
        unsigned n = 0;

        rec[n++] = 0x30;                                /* a new tag, 3 bytes */
        rec[n++] = 3;
        rec[n++] = 1; rec[n++] = 2; rec[n++] = 3;
        rec[n++] = LT_TUNE;                             /* TUNE with 4 more bytes */
        rec[n++] = LAUNCH_TUNE_LEN + 4;
        launch_tune_put(rec + n, &(struct launch_tune){ 1, 145500000, 7 });
        n += LAUNCH_TUNE_LEN;
        rec[n++] = 0xAA; rec[n++] = 0xBB; rec[n++] = 0xCC; rec[n++] = 0xDD;
        rec[n++] = 0x7F;                                /* another, empty */
        rec[n++] = 0;
        rec[n++] = LT_ARG;
        rec[n++] = 5;
        memcpy(rec + n, "a=b c", 5);
        n += 5;
        rec[n++] = 0xFE;                                /* a new tag of 255 bytes */
        rec[n++] = 255;
        memset(rec + n, 0x5A, 255);
        n += 255;
        rec[n++] = LT_SOURCE;
        rec[n++] = 1;
        rec[n++] = LAUNCH_SRC_CONSOLE;
        raw_half(ih, LAUNCH_IN_SIZE, LAUNCH_IN_MAGIC, 2, seq, rec, n);
        CHECK_EQ(launch_in_get(ih, seq, &got), LAUNCH_OK);
        CHECK(got.has_tune);
        CHECK_EQ(got.tune.rx, 1);                       /* the second receiver */
        CHECK_EQ(got.tune.hz, 145500000);
        CHECK_EQ(got.tune.mode, 7);
        CHECK(host_same(launch_in_arg(&got, "a"), "b c"));
        CHECK_EQ(got.source, LAUNCH_SRC_CONSOLE);
        CHECK_EQ(got.unknown, 3);
        /* an older writer's shorter record: the fields it did not have 0 */
        n = 0;
        rec[n++] = LT_TUNE;
        rec[n++] = 5;                                   /* no mode */
        rec[n++] = 0;
        rec[n++] = 0x10; rec[n++] = 0xCF; rec[n++] = 0xD6; rec[n++] = 0;
        raw_half(ih, LAUNCH_IN_SIZE, LAUNCH_IN_MAGIC, 1, seq, rec, n);
        CHECK_EQ(launch_in_get(ih, seq, &got), LAUNCH_OK);
        CHECK(got.has_tune);
        CHECK_EQ(got.tune.hz, 0xD6CF10);
        CHECK_EQ(got.tune.mode, 0);
        /* a record cut short at the end: the ones before it kept */
        n = 0;
        rec[n++] = LT_SOURCE;
        rec[n++] = 1;
        rec[n++] = LAUNCH_SRC_MENU;
        rec[n++] = LT_ARG;
        rec[n++] = 50;                                  /* only 3 of them there */
        rec[n++] = 'a'; rec[n++] = '='; rec[n++] = 'c';
        raw_half(ih, LAUNCH_IN_SIZE, LAUNCH_IN_MAGIC, 1, seq, rec, n);
        CHECK_EQ(launch_in_get(ih, seq, &got), LAUNCH_OK);
        CHECK_EQ(got.source, LAUNCH_SRC_MENU);
        CHECK_EQ(got.n_args, 0);
        /* a MSG longer than its room (a newer writer): cut, still ended */
        n = 0;
        rec[n++] = LT_MSG;
        rec[n++] = 200;
        memset(rec + n, 'A', 200);
        n += 200;
        raw_half(oh, LAUNCH_OUT_SIZE, LAUNCH_OUT_MAGIC, 1, seq, rec, n);
        CHECK_EQ(launch_out_get(oh, seq, &o), LAUNCH_OK);
        CHECK_EQ(strlen(o.msg), LAUNCH_MSG_MAX);
        /* a newer OUT (a tag unknown) read by this APP.BIN */
        n = 0;
        rec[n++] = 0x60;
        rec[n++] = 2;
        rec[n++] = 0; rec[n++] = 0;
        rec[n++] = LT_MSG;
        rec[n++] = 2;
        rec[n++] = 'h'; rec[n++] = 'i';
        raw_half(oh, LAUNCH_OUT_SIZE, LAUNCH_OUT_MAGIC, 3, seq, rec, n);
        CHECK_EQ(launch_out_get(oh, seq, &o), LAUNCH_OK);
        CHECK(host_same(o.msg, "hi"));
        CHECK_EQ(o.unknown, 1);
    }

    /* ---- fuzz: random blocks, sealed (so the records are walked) or not;
       a mutated good block, sealed again; nothing read outside the half */
    {
        static uint8_t half[LAUNCH_OUT_SIZE];
        int ok_in = 0, ok_out = 0, ends = 1;

        for (int round = 0; round < 60000; round++) {
            unsigned used = rnd() % (LAUNCH_OUT_SIZE - LAUNCH_HEAD + 1);
            uint8_t rec[LAUNCH_OUT_SIZE];
            char t[64];
            int kind = round % 3;

            if (kind == 2) {                            /* a good block, bytes changed */
                full_in(&in);
                launch_in_put(half, seq, &in);
                used = half[6] | half[7] << 8;
                memcpy(rec, half + LAUNCH_HEAD, used);
                for (int k = 0; k < 1 + (int)(rnd() % 6); k++)
                    rec[rnd() % (used ? used : 1)] = (uint8_t)rnd();
            } else {
                for (unsigned i = 0; i < used; i++)
                    rec[i] = (uint8_t)rnd();
                if (kind == 1)                          /* tags mostly known */
                    for (unsigned i = 0; i + 1 < used; i += 2 + rec[i + 1] % 40) {
                        rec[i] = (uint8_t)(rnd() % 0x48);
                        rec[i + 1] = (uint8_t)(rec[i + 1] % 40);
                    }
            }
            if (round % 7 == 0) {                       /* not sealed: raw garbage */
                for (unsigned i = 0; i < sizeof half; i++)
                    half[i] = (uint8_t)rnd();
            } else {
                raw_half(half, LAUNCH_IN_SIZE, LAUNCH_IN_MAGIC, 1 + (int)(rnd() % 3), seq,
                         rec, used > LAUNCH_IN_SIZE - LAUNCH_HEAD ? LAUNCH_IN_SIZE - LAUNCH_HEAD : used);
            }
            if (launch_in_get(half, seq, &got) == LAUNCH_OK)
                ok_in++;
            if (!texts_end(&got))
                ends = 0;
            launch_in_arg(&got, "call");
            raw_half(half, sizeof half, LAUNCH_OUT_MAGIC, 1, seq, rec, used);
            if (launch_out_get(half, seq, &o) == LAUNCH_OK)
                ok_out++;
            if (!ends_in(o.msg, sizeof o.msg))
                ends = 0;
            for (int i = 0; i < 3; i++)
            {
                int n = launch_out_log(half, seq, i, t, sizeof t);

                if (n > 0)
                    launch_adif_ok(t, (unsigned)n);
            }
        }
        CHECK(ok_in > 1000);                            /* the sealed ones were walked */
        CHECK(ok_out > 1000);
        CHECK(ends);
    }
    /* ---- what may go into a log file */
    {
        static const char *const good[] = {
            "<CALL:4>W1AW<QSO_DATE:8>20261224<TIME_ON:4>1200<MODE:3>JS8<EOR>",
            "<qso_date:8>20261224 <call:7>VE3XX/P <comment:9>a <b> c:d <eor>",
        };
        static const char *const bad[] = {
            "", "<EOR>", "W1AW", "<CALL:4>W1AW<EOR>", "<QSO_DATE:8>20261224<EOR>",
            "<CALL:4>W1AW<QSO_DATE:8>20261224",                     /* no end */
            "<CALL:4>W1AW<QSO_DATE:8>20261224<EOR><CALL:4>W1AW",    /* more after it */
            "<CALL:4>W1AW<QSO_DATE:8>2026-2-4<EOR>",
            "<CALL:4>W1 W<QSO_DATE:8>20261224<EOR>",
            "<CALL:2>W1<QSO_DATE:8>20261224<EOR>",
            "<CALL:99>W1AW<QSO_DATE:8>20261224<EOR>",               /* past its end */
            "<CALL:>W1AW<QSO_DATE:8>20261224<EOR>",
            "<CALL:4>W1AW<CALL:4>W1AW<QSO_DATE:8>20261224<EOR>",
            "<CALL:4>W1AW<QSO_DATE:8>20261224<X:1>\n<EOR>",
        };

        for (unsigned i = 0; i < sizeof good / sizeof good[0]; i++)
            CHECK(launch_adif_ok(good[i], strlen(good[i])));
        for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++)
            CHECK(!launch_adif_ok(bad[i], strlen(bad[i])));
    }
    CHECK(launch_why(LAUNCH_BAD_CRC)[0] != 0);
    CHECK(launch_why(99)[0] != 0);
    return check_done("test_launch");
}
