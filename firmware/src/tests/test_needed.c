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

/* the heap the module lends from: plain malloc here */
void *pvPortMalloc(unsigned long n) { return malloc(n); }
void vPortFree(void *p) { free(p); }

#include "../app/needed.c"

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
    return check_done("test_needed");
}

#else /* no library */
int main(void)
{
    printf("test_needed: skipped (needs SBX_MODES_HOST_LIB)\n");
    return check_done("test_needed");
}
#endif
