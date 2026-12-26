/* The needed-flags firmware module (app/needed.c) over shackbox-modes' PC
 * build (crates/needed): a prepared logbook folded in, then the flag each
 * list would show for a set of made-up stations (K1ABC and the like), the
 * letter and shape for each, the grey-scale test (shapes and letters tell
 * every flag apart, not colour), 60 m and the repeater/hotspot path all
 * "-", a stale store as "not indexed", the memory freed when off, the alert
 * sound rules, and the English and Japanese text for every reason.
 *
 * Needs the library (SBX_MODES_HOST_LIB); without it the test says so and
 * does not run (as test_awards_app and test_weak_app do). Nothing here
 * keys, tunes or touches the card. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"

#ifndef NEEDED_NO_LIB

/* the heap the module lends from, counted, and the lock (tests/host/rtos.h) */
#include "rtos.h"
#include "shackbox_needed.h"

/* the other task, run in the middle of an answer (the store being read) */
static void (*in_answer)(void);
static int answers, adds;
static int an_answer(void)
{
    void (*f)(void) = in_answer;

    answers++;
    in_answer = 0;
    if (f)
        f();
    return 0;
}
#define sbx_needed_evaluate(...) (an_answer(), sbx_needed_evaluate(__VA_ARGS__))
#define sbx_needed_add(...) (adds++, sbx_needed_add(__VA_ARGS__))

#include "../app/needed.c"

/* what the remote task may do at any moment: here while the screen's answer
 * is half worked out. On the radio it waits; here its take fails at once, so
 * nothing may have happened to the store */
static int blocks_then, adds_then, freed_under, added_under, dropped_under;
static void other_task(void)
{
    static const char late[] = "<CALL:6>ZL1ABC<QSO_DATE:8>20250601<TIME_ON:6>120000<BAND:3>20M<MODE:3>FT8<EOR>";
    void *w = g_work;

    blocks_then = host_heap_blocks;
    adds_then = adds;
    needed_after_save(late, sizeof late - 1);
    added_under = adds != adds_then;
    needed_index_drop();
    dropped_under = !needed_is_indexed();
    needed_set_on(0, 0);
    freed_under = host_heap_blocks < blocks_then || g_work != w;
}

/* ---- a tiny ADIF record builder (made-up calls only) ---- */
static char *fld(char *p, const char *tag, const char *val)
{
    p += sprintf(p, "<%s:%u>%s", tag, (unsigned)strlen(val), val);
    return p;
}
static int rec(char *buf, const char *call, const char *band, const char *mode,
               int dxcc, const char *state, const char *conf)
{
    char *p = buf;
    char d[8];
    sprintf(d, "%d", dxcc);
    p = fld(p, "CALL", call);
    p = fld(p, "QSO_DATE", "20250601");
    p = fld(p, "TIME_ON", "120000");
    p = fld(p, "BAND", band);
    p = fld(p, "MODE", mode);
    if (dxcc)
        p = fld(p, "DXCC", d);
    if (state && state[0])
        p = fld(p, "STATE", state);
    if (conf && conf[0])
        p = fld(p, "LOTW_QSL_RCVD", conf); /* "Y" = confirmed */
    p += sprintf(p, "<EOR>\n");
    return (int)(p - buf);
}

static struct needed_extra ex_dxcc(int dxcc)
{
    struct needed_extra e;
    memset(&e, 0, sizeof e);
    e.dxcc = (uint16_t)dxcc;
    return e;
}
static struct needed_extra ex_state(int dxcc, const char *st)
{
    struct needed_extra e = ex_dxcc(dxcc);
    e.state = st;
    e.state_sure = 1;
    return e;
}

/* letter+shape together, for the asserts */
static void shot(struct needed_result *r, char *tag, int cap)
{
    const char *sh = r->shape == NEEDED_SHAPE_SOLID    ? "solid"
                     : r->shape == NEEDED_SHAPE_HOLLOW ? "hollow"
                     : r->shape == NEEDED_SHAPE_DOTTED ? "dotted"
                                                       : "none";
    snprintf(tag, cap, "%s/%s", r->letter[0] ? r->letter : "(blank)", sh);
}

/* one contact into a store being built or a good one */
static void log1(const char *call, const char *grid, const char *more)
{
    char b[300];
    int n = sprintf(b, "<CALL:%u>%s<QSO_DATE:8>20250601<TIME_ON:6>120000<BAND:3>20M<MODE:3>FT8<GRIDSQUARE:%u>%s%s<EOR>",
                    (unsigned)strlen(call), call, (unsigned)strlen(grid), grid, more);

    needed_index_add_adif(b, n);
}

/* logged now, the index being good */
static void log1w(const char *call, const char *more)
{
    char b[200];
    int n = sprintf(b, "<CALL:%u>%s<QSO_DATE:8>20250601<TIME_ON:6>120000<BAND:3>20M<MODE:3>FT8%s<EOR>",
                    (unsigned)strlen(call), call, more);

    needed_after_save(b, n);
}

static const char *mark(const char *call, const char *grid)
{
    static char m[8];
    struct needed_extra x;

    memset(&x, 0, sizeof x);
    x.grid = grid;
    needed_mark(call, "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &x, m, sizeof m);
    return m;
}

/* (m) nobody gives the entity, neither for the station heard nor in the
 *     log: both are looked up by the call, by one rule (dxcc.h) */
static void from_the_call(void)
{
    const uint32_t dxcc = 1u << SBX_NA_DXCC_MIXED, waz = 1u << SBX_NA_WAZ,
                   wac = (2u << SBX_NA_WAC_SAT) - (1u << SBX_NA_WAC_PHONE);
    struct needed_result r;
    char buf[600];

    needed_set_on(1, dxcc);
    needed_index_begin(0);
    needed_index_done();
    CHECK_STR(mark("DL1ABC", 0), "E ");
    CHECK_STR(mark("DL1ABC/P", 0), "E ");
    CHECK_STR(mark("DL1ABC/MM", 0), "- ");      /* at sea counts for no entity */
    CHECK_STR(mark("KH6ABC", 0), "E? ");        /* likely Hawaii */
    CHECK_STR(mark("KH6ABC", "BL11"), "E ");
    needed_flag("KH6ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, NULL, &r);
    CHECK_EQ(r.flag, NEEDED_FLAG_MAYBE_ENTITY);
    CHECK_EQ(r.shape, NEEDED_SHAPE_HOLLOW);
    CHECK_EQ(needed_sound(1, r.flag, "KH6ABC", 0, 5000000), NEEDED_SOUND_NONE);
    CHECK(needed_line("KH6ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, NULL, 0, buf, sizeof buf) > 0);
    CHECK_STR(buf, "maybe a new entity");
    CHECK(needed_line("KH6ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, NULL, 1, buf, sizeof buf) > 0);
    CHECK((uint8_t)buf[0] == 0xE6);
    needed_detail_text("KH6ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, NULL, 0, buf, sizeof buf);
    CHECK_STR(buf, "E DXCC Mixed: the call alone does not tell\n");
    CHECK_STR(mark("QA1ABC", 0), "");

    /* logged without DXCC=: worked all the same */
    needed_index_begin(0);
    log1("DL2ABC", "", "");
    log1("KH6ABC", "", "<LOTW_QSL_RCVD:1>Y");
    log1("SM5ABC", "", "<DXCC:3>221");          /* the record's word: Denmark */
    needed_index_done();
    CHECK_STR(mark("DL1ABC", 0), "? ");
    CHECK_STR(mark("OZ1ABC", 0), "? ");
    CHECK_STR(mark("SM5XYZ", 0), "E ");
    /* one that may have been Hawaii or the USA: neither is "new", nor confirmed */
    CHECK_STR(mark("KH6XYZ", "BL11"), "? ");
    CHECK_STR(mark("W1ABC", 0), "? ");
    CHECK_STR(mark("KH6XYZ", 0), "");

    /* zones and continents the same way */
    needed_set_awards(waz);
    CHECK_STR(mark("DL1ABC", 0), "? ");         /* 14 */
    CHECK_STR(mark("JA1ABC", 0), "Z ");
    CHECK_STR(mark("VE3ABC", 0), "? ");         /* 4: the American may have been there */
    CHECK_STR(mark("W1ABC", 0), "");            /* its zone is not known */
    CHECK_STR(mark("KH6XYZ", "BL11"), "? ");
    log1w("W1XYZ", "<DXCC:3>202");              /* Puerto Rico, says the record: zone 8 */
    CHECK_STR(mark("KP4XYZ", "FK68"), "? ");
    CHECK_STR(mark("HI8ABC", 0), "? ");
    needed_set_awards(wac);
    CHECK_STR(mark("JA1ABC", 0), "Z ");
    CHECK_STR(mark("F1ABC", 0), "? ");
    log1("JA2ABC", "", "");                     /* (no store being built: nothing) */
    CHECK_STR(mark("JA1ABC", 0), "Z ");
    log1w("JA2ABC", "");
    CHECK_STR(mark("JA1ABC", 0), "? ");
    needed_set_on(0, 0);
}

int main(void)
{
    char adif[256];
    int n;
    struct needed_result r;
    char tag[32];

    /* on, with a spread of awards */
    uint32_t mask = (1u << SBX_NA_DXCC_MIXED) | (1u << SBX_NA_WAS_PHONE) |
                    (1u << SBX_NA_WAS_MIXED);
    CHECK(needed_set_on(1, mask) == 1);
    CHECK(needed_is_on());
    CHECK(!needed_is_indexed()); /* nothing folded yet */

    /* flags are blank until the store is indexed */
    struct needed_extra e = ex_dxcc(230);
    needed_flag("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
    CHECK(!r.on && r.letter[0] == 0);

    /* index a logbook: worked USA (291) confirmed on 20 m FT8 */
    needed_index_begin(100);
    n = rec(adif, "K1ABC", "20M", "FT8", 291, "MA", "Y");
    needed_index_add_adif(adif, n);
    needed_index_done();
    CHECK(needed_is_indexed());

    /* (a) a NEW ENTITY: Germany, never worked -> "E" solid */
    e = ex_dxcc(230);
    needed_flag("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
    shot(&r, tag, sizeof tag);
    CHECK(r.on);
    CHECK_STR(tag, "E/solid");

    /* (a2) needed_mark: the row prefix is the letter and a space */
    {
        char m[8];
        int mw = needed_mark("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, m, sizeof m);
        CHECK_STR(m, "E ");
        CHECK_EQ(mw, 2);
        /* a repeater contact that counts for nothing is marked "- " */
        mw = needed_mark("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_REPEATER, &e, m, sizeof m);
        CHECK_STR(m, "- ");
        CHECK_EQ(mw, 2);
    }

    /* (b) 60 m counts for nothing: every award "-" */
    needed_flag("DL1ABC", "60M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
    shot(&r, tag, sizeof tag);
    CHECK_STR(tag, "-/none");
    CHECK_EQ(r.reason, SBX_REASON_SIXTY_METERS);

    /* (c) a new STATE on Phone, simplex -> "S" solid; via a repeater -> "-" */
    struct needed_extra es = ex_state(291, "WA");
    needed_flag("W7XYZ", "2M", "FM", NULL, NEEDED_PATH_DIRECT, &es, &r);
    shot(&r, tag, sizeof tag);
    CHECK_STR(tag, "S/solid");
    needed_flag("W7XYZ", "2M", "FM", NULL, NEEDED_PATH_REPEATER, &es, &r);
    shot(&r, tag, sizeof tag);
    CHECK_STR(tag, "-/none");
    CHECK_EQ(r.reason, SBX_REASON_VIA_REPEATER);
    /* via a hotspot -> "-" with the link reason */
    needed_flag("W7XYZ", "2M", "DSTAR", NULL, NEEDED_PATH_HOTSPOT, &es, &r);
    CHECK(r.letter[0] == '-');
    CHECK_EQ(r.reason, SBX_REASON_VIA_LINK);

    /* (d) worked USA entity again, new band/mode on CW (DXCC Mixed cares
     *     about band only for the Challenge; Mixed is one credit, so this
     *     is "worked, not new" -> blank or worked-not-confirmed).  We only
     *     require it is NOT a "new entity". */
    e = ex_dxcc(291);
    needed_flag("K1XYZ", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
    CHECK(strcmp(r.letter, "E") != 0); /* USA already worked+confirmed */
    /* a worked+confirmed station with nothing new gets no row mark */
    {
        char m[8];
        if (r.letter[0] == 0) {
            int mw = needed_mark("K1XYZ", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, m, sizeof m);
            CHECK_STR(m, "");
            CHECK_EQ(mw, 0);
        }
    }

    /* (e) the grey-scale test: a set of distinct meanings must have
     *     distinct (letter, shape) pairs -- no two the same. */
    {
        const char *tags[8];
        int k = 0;
        /* new entity */
        e = ex_dxcc(230);
        needed_flag("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
        static char t0[32]; shot(&r, t0, sizeof t0); tags[k++] = t0;
        /* new state */
        es = ex_state(291, "WA");
        needed_flag("W7XYZ", "2M", "FM", NULL, NEEDED_PATH_DIRECT, &es, &r);
        static char t1[32]; shot(&r, t1, sizeof t1); tags[k++] = t1;
        /* does not count (60 m) */
        e = ex_dxcc(230);
        needed_flag("DL1ABC", "60M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
        static char t2[32]; shot(&r, t2, sizeof t2); tags[k++] = t2;
        /* a guessed state */
        struct needed_extra eg = ex_dxcc(291);
        eg.state = NULL; eg.state_sure = 0; eg.maybe_states = "WA,OR,NV";
        needed_flag("K0GUESS", "2M", "FM", NULL, NEEDED_PATH_DIRECT, &eg, &r);
        static char t3[32]; shot(&r, t3, sizeof t3); tags[k++] = t3;
        int i, j, same = 0;
        for (i = 0; i < k; i++)
            for (j = i + 1; j < k; j++)
                if (strcmp(tags[i], tags[j]) == 0)
                    same = 1;
        CHECK(!same); /* every meaning distinguishable without colour */
        /* and the guess is a hollow bar, never solid (not a "new" bar) */
        CHECK(r.shape == NEEDED_SHAPE_HOLLOW || r.shape == NEEDED_SHAPE_NONE);
    }

    /* (f) a stale store is "not indexed": load bytes good for log 50 while
     *     the logbook is at 100 */
    {
        static uint8_t buf[70000];
        int len = needed_store_save(buf, sizeof buf);
        CHECK(len > 0);
        /* the saved store was built for log 100; ask to load it as if the
         *     logbook were at 50 -> refused as stale */
        CHECK(needed_store_load(buf, (uint32_t)len, 50) == 0);
        CHECK(!needed_is_indexed());
        needed_flag("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
        CHECK(!r.on); /* not indexed -> blank */
        /* load it as of 100 -> good again */
        CHECK(needed_store_load(buf, (uint32_t)len, 100) == 1);
        CHECK(needed_is_indexed());
    }

    /* (f2) the remote task switches it off, drops the index, adds a contact
     *      in the middle of an answer: the store is not touched under it */
    e = ex_dxcc(230);
    in_answer = other_task;
    needed_flag("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
    CHECK(!in_answer);
    CHECK(!freed_under);
    CHECK(!added_under);
    CHECK(!dropped_under);
    CHECK(r.on && r.flag == SBX_FLAG_NEW_ENTITY);
    CHECK(needed_is_on() && needed_is_indexed());
    {   /* and the other way about: a question while the remote task has the
         * store gets no mark, does not wait for ever, and is asked again */
        char m[8];
        uint32_t g = needed_gen();

        CHECK_EQ(xSemaphoreTake(g_lock, 0), pdTRUE);
        needed_flag("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
        CHECK(!r.on);
        CHECK_EQ(needed_mark("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, m, sizeof m), 0);
        xSemaphoreGive(g_lock);
        CHECK(needed_gen() != g);
        CHECK_EQ(needed_mark("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, m, sizeof m), 2);
    }

    /* (f3) a list drawn again and again works a row out once, until something
     *      changed; every part of the question counts */
    {
        char m[8];
        int a0;
        struct needed_extra g = ex_dxcc(230);

        needed_mark("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, m, sizeof m);
        a0 = answers;
        for (int i = 0; i < 100; i++)
            needed_mark("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, m, sizeof m);
        CHECK_EQ(answers, a0);
        CHECK_STR(m, "E ");
        needed_mark("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_REPEATER, &e, m, sizeof m);
        CHECK_STR(m, "- ");
        needed_mark("DL1ABC", "60M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, m, sizeof m);
        CHECK_STR(m, "- ");
        g.dxcc = 291;
        needed_mark("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &g, m, sizeof m);
        CHECK(m[0] != 'E' || m[1] != ' ');
        needed_mark("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, m, sizeof m);
        CHECK_STR(m, "E ");
        {   /* the contact logged: the mark follows at once */
            uint32_t was = needed_gen();
            n = rec(adif, "DL1ABC", "20M", "FT8", 230, NULL, NULL);
            needed_after_save(adif, n);
            CHECK(needed_gen() != was);
            needed_mark("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, m, sizeof m);
            CHECK(strcmp(m, "E ") != 0);
        }
    }

    /* (f4) not known is not "counts for nothing": no entity known, no mark
     *      (the words still say why); no amateur band, no answer */
    {
        char m[8];
        struct needed_extra none;

        memset(&none, 0, sizeof none);
        needed_set_awards(1u << SBX_NA_DXCC_MIXED);
        needed_flag("QA1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &none, &r);  /* (no country has Q) */
        CHECK(r.on && r.letter[0] == 0);
        CHECK_EQ(r.reason, SBX_REASON_NOT_THIS_UNIT);
        needed_set_awards(0xFFFFFFFFu);
        needed_flag("DL1ABC", NULL, "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
        CHECK(!r.on);
        CHECK_EQ(needed_mark("DL1ABC", NULL, "FT8", NULL, NEEDED_PATH_DIRECT, &e, m, sizeof m), 0);
    }

    /* (f5) a rebuild: the old answers until it is done; with no room for a
     *      second store, blank until then */
    needed_index_begin(200);
    n = rec(adif, "JA1ABC", "20M", "FT8", 339, NULL, NULL);
    needed_index_add_adif(adif, n);
    CHECK(needed_is_indexed());
    needed_flag("K1XYZ", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &(struct needed_extra){ .dxcc = 291 }, &r);
    CHECK(r.on && r.flag != SBX_FLAG_NEW_ENTITY);       /* the USA, still worked */
    needed_index_done();
    needed_flag("K1XYZ", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &(struct needed_extra){ .dxcc = 291 }, &r);
    CHECK(r.on && r.flag == SBX_FLAG_NEW_ENTITY);       /* only Japan in the new one */
    {
        int b0 = host_heap_blocks;

        host_heap_largest = 1000;
        needed_index_begin(200);
        CHECK(!needed_is_indexed());
        CHECK_EQ(host_heap_blocks, b0);
        needed_index_drop();            /* a card error half way */
        CHECK(!needed_is_indexed());
        host_heap_largest = (size_t)-1;
        needed_index_begin(200);
        needed_index_done();
        needed_index_begin(200);        /* good again, and one given up: nothing kept */
        CHECK_EQ(host_heap_blocks, b0 + 1);
        needed_index_drop();
        CHECK_EQ(host_heap_blocks, b0);
        CHECK(!needed_is_indexed());
    }
    CHECK_EQ(host_heap_full, 0);        /* never the malloc-failed hook: it stops the radio */

    /* (g) off gives the memory back and answers blank */
    needed_set_on(0, mask);
    CHECK(!needed_is_on());
    needed_flag("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
    CHECK(!r.on && r.letter[0] == 0);
    {   /* a list mark is blank while off: a list that always calls it is safe */
        char m[8] = "x";
        CHECK_EQ(needed_mark("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, m, sizeof m), 0);
        CHECK_STR(m, "");
    }
    /* back on and re-indexed works */
    CHECK(needed_set_on(1, mask) == 1);
    needed_index_begin(100);
    n = rec(adif, "K1ABC", "20M", "FT8", 291, "MA", "Y");
    needed_index_add_adif(adif, n);
    needed_index_done();

    /* (h) the alert sound */
    {
        uint32_t t = 1000000;
        /* a new one sounds a two-tone the first time */
        CHECK_EQ(needed_sound(1, SBX_FLAG_NEW_ENTITY, "DL1ABC", 0, t), NEEDED_SOUND_NEW);
        /* the same call again inside ten minutes: silent */
        CHECK_EQ(needed_sound(1, SBX_FLAG_NEW_ENTITY, "DL1ABC", 0, t + 60000), NEEDED_SOUND_NONE);
        /* after ten minutes: sounds again */
        CHECK_EQ(needed_sound(1, SBX_FLAG_NEW_ENTITY, "DL1ABC", 0, t + 11u * 60000u), NEEDED_SOUND_NEW);
        /* new on band/mode is a single tick */
        CHECK_EQ(needed_sound(1, SBX_FLAG_NEW_ENTITY_BM, "OZ1AA", 0, t), NEEDED_SOUND_BM);
        /* a guess never sounds */
        CHECK_EQ(needed_sound(1, SBX_FLAG_MAYBE_STATE, "K0GUESS", 0, t), NEEDED_SOUND_NONE);
        /* worked-not-confirmed never sounds */
        CHECK_EQ(needed_sound(1, SBX_FLAG_WORKED_NOT_CONFIRMED, "K9ZZZ", 0, t), NEEDED_SOUND_NONE);
        /* off never sounds */
        CHECK_EQ(needed_sound(0, SBX_FLAG_NEW_ENTITY, "VK2AA", 0, t), NEEDED_SOUND_NONE);
        /* never while transmitting */
        CHECK_EQ(needed_sound(1, SBX_FLAG_NEW_ENTITY, "ZL1AA", 1, t), NEEDED_SOUND_NONE);
    }

    /* (i) every reason has English and Japanese text, both non-empty */
    {
        int code;
        for (code = 0; code <= SBX_REASON_BAD_CONTACT; code++) {
            CHECK(reason_str(code, 0)[0] != 0); /* English */
            CHECK(reason_str(code, 1)[0] != 0); /* Japanese */
        }
        int st;
        for (st = SBX_STATUS_NEW; st <= SBX_STATUS_CONFIRMED; st++) {
            CHECK(status_str(st, 0)[0] != 0);
            CHECK(status_str(st, 1)[0] != 0);
        }
        uint32_t a;
        for (a = 0; a < SBX_NA_COUNT; a++) {
            CHECK(needed_award_name(a, 0) != NULL);
            CHECK(needed_award_key(a) != NULL);
        }
    }

    /* (j) a row's detail text lists a line per on-award, in both languages */
    {
        char buf[512];
        e = ex_dxcc(230);
        int lines = needed_detail_text("DL1ABC", "20M", "FT8", NULL,
                                       NEEDED_PATH_DIRECT, &e, 0, buf, sizeof buf);
        CHECK(lines == 3); /* DXCC-MIXED, WAS-PHONE, WAS-MIXED are on */
        CHECK(strstr(buf, "DXCC Mixed") != NULL);
        lines = needed_detail_text("DL1ABC", "20M", "FT8", NULL,
                                   NEEDED_PATH_DIRECT, &e, 1, buf, sizeof buf);
        CHECK(lines == 3); /* Japanese build too */
        CHECK(buf[0] != 0);
    }

    /* (k) the entry card's one line */
    {
        char buf[128];
        e = ex_dxcc(230);
        int w = needed_line("DL1ABC", "20M", "FT8", NULL,
                                NEEDED_PATH_DIRECT, &e, 0, buf, sizeof buf);
        CHECK(w > 0);
        CHECK(strstr(buf, "new entity") != NULL);
    }

    from_the_call();
    needed_set_on(1, mask);

    /* (l) AWARDS.TXT round-trips the mask */
    {
        char txt[1024];
        int w = needed_awards_save(mask, txt, sizeof txt);
        CHECK(w > 0);
        uint32_t back = needed_awards_load((const uint8_t *)txt, (uint32_t)w);
        CHECK_EQ(back, mask);
        /* a damaged file never crashes and turns on what it can */
        const char *bad = "garbage\nDXCC ON\n#c\nWAS MAYBE\n";
        uint32_t m2 = needed_awards_load((const uint8_t *)bad, (uint32_t)strlen(bad));
        CHECK(m2 & (1u << SBX_NA_DXCC_MIXED)); /* whole DXCC family on */
        CHECK(!(m2 & (1u << SBX_NA_WAS_MIXED)));
    }

    needed_set_on(0, 0);
    CHECK_EQ(host_heap_blocks, 1);      /* all given back but the lock */
    return check_done("test_needed");
}

#else /* no library */
int main(void)
{
    printf("test_needed: skipped (needs SBX_MODES_HOST_LIB)\n");
    return check_done("test_needed");
}
#endif
