/* menu_lay.c: the operator's own MENU: moves, names, the file there and
 * back, SET never lost, a bad file never used */
#include <string.h>
#include "host.h"
#include "../app/menu_lay.c"

static struct menu_lay a, b;
static char text[ML_TEXT_MAX];

/* the first slot of some of the pages */
enum { RADIO = TP_RADIO * MENU_TILES, DV = TP_DV * MENU_TILES, DV2 = TP_DV2 * MENU_TILES,
       DIGITAL = TP_DIGITAL * MENU_TILES, TOOLS = TP_TOOLS * MENU_TILES };

static int same(const struct menu_lay *x, const struct menu_lay *y)
{
    if (memcmp(x->at, y->at, sizeof x->at))
        return 0;
    for (int i = 0, it; (it = ml_catalog(i)) != ML_NONE; i++) {
        const char *p = ml_name(x, it), *q = ml_name(y, it);

        if (!p != !q || (p && strcmp(p, q)))
            return 0;
    }
    return 1;
}

static void round_trip(void)
{
    int n = ml_write(&a, text, sizeof text);

    CHECK(n > 0);
    CHECK_EQ((int)strlen(text), n);
    CHECK_EQ(ml_parse(text, n, &b), 0);
    CHECK(same(&a, &b));
}

static void catalogue(void)
{
    int n = 0;

    for (int it; (it = ml_catalog(n)) != ML_NONE; n++) {
        CHECK(known(it));
        CHECK(strcmp(word_of(it), "?") != 0);
        CHECK(!strchr(word_of(it), ',') && !strchr(word_of(it), '='));
        CHECK_EQ(item_of(word_of(it), (int)strlen(word_of(it))), it);   /* its word is its own */
        for (int k = 0; k < n; k++)
            CHECK(ml_catalog(k) != it);
    }
    CHECK(n > MENU_MODES_N + MENU_SET_N);
    {
        uint8_t list[ML_ITEMS_MAX];

        ml_default(&a);
        CHECK_EQ(a.at[RADIO + 6], P_SCAN);
        ml_put(&a, RADIO + 6, ML_NONE);         /* SCAN on no page: before those that are */
        CHECK_EQ(ml_list(&a, list), n);
        for (int i = 0, was = 0; i < n; i++) {
            CHECK(known(list[i]));
            CHECK(was <= ml_placed(&a, list[i]));
            was = ml_placed(&a, list[i]);
            for (int k = 0; k < i; k++)
                CHECK(list[k] != list[i]);
        }
        CHECK(!ml_placed(&a, list[0]));
    }
    CHECK_EQ(ml_write(0, text, sizeof text), 17);       /* the built-in menu */
    CHECK_EQ(ml_parse(text, 17, &a), 0);
    CHECK(ml_is_default(&a));
    for (int i = 0; i < ML_SLOTS; i++)
        CHECK(ml_default_at(i) == ML_NONE || known(ml_default_at(i)));
    CHECK_EQ(ml_default_at(-1), ML_NONE);
    CHECK_EQ(ml_default_at(ML_SLOTS), ML_NONE);
}

static void moves(void)
{
    ml_default(&a);
    CHECK(ml_is_default(&a));
    round_trip();
    CHECK(ml_is_default(&b));
    CHECK_EQ(a.at[RADIO], ML_SCOPE);
    CHECK_EQ(ml_swap(&a, RADIO, DIGITAL + 7), 0);       /* RADIO's SCOPE into DIGITAL */
    CHECK_EQ(a.at[DIGITAL + 7], ML_SCOPE);
    CHECK_EQ(a.at[RADIO], ml_default_at(DIGITAL + 7));
    CHECK(!ml_is_default(&a));
    round_trip();
    CHECK_EQ(ml_swap(&a, RADIO, DIGITAL + 7), 0);
    CHECK(ml_is_default(&a));
    /* a folder's icon stays on MENU's page: into a folder (its own here) it would be out of reach */
    CHECK_EQ(ml_swap(&a, 2, DIGITAL), ML_E_FOLDER);     /* FT8 onto MENU, the DIGITAL folder's icon into it */
    CHECK(ml_is_default(&a));
    CHECK_EQ(ml_swap(&a, DIGITAL, 2), ML_E_FOLDER);
    CHECK_EQ(ml_swap(&a, 2, RADIO + 4), ML_E_FOLDER);   /* ... or into another folder */
    CHECK_EQ(ml_put(&a, RADIO + 4, P_F_DIGITAL), ML_E_FOLDER);
    CHECK(ml_is_default(&a));
    CHECK_EQ(ml_swap(&a, 2, 5), 0);                     /* on MENU's page it moves as any icon */
    CHECK_EQ(a.at[5], P_F_DIGITAL);
    CHECK_EQ(a.at[2], P_F_LISTEN);
    round_trip();
    CHECK_EQ(ml_swap(&a, 2, 5), 0);
    CHECK_EQ(ml_put(&a, 2, P_FT8), 0);                  /* FT8 onto MENU in a folder's place: the folder on no page */
    CHECK_EQ(a.at[2], P_FT8);
    CHECK_EQ(a.at[DIGITAL], ML_NONE);
    CHECK(!ml_placed(&a, P_F_DIGITAL));
    round_trip();
    CHECK(!ml_placed(&b, P_F_DIGITAL));
    ml_default(&a);
    CHECK_EQ(ml_swap(&a, -1, 3), ML_E_BAD);
    CHECK_EQ(ml_swap(&a, 3, ML_SLOTS), ML_E_BAD);
    CHECK_EQ(ml_put(&a, ML_SLOTS, P_FT8), ML_E_BAD);
    CHECK_EQ(ml_put(&a, RADIO, P_REF), ML_E_BAD);       /* no tile's page */
    CHECK_EQ(ml_put(&a, RADIO, P_FUNC), 0);             /* a SET page as an icon */
    CHECK_EQ(ml_put(&a, RADIO + 1, ML_NONE), 0);
    CHECK(!ml_placed(&a, P_AUDIO));
    round_trip();                               /* AUDIO stays hidden, not put back */
    CHECK(!ml_placed(&b, P_AUDIO));
    CHECK_EQ(ml_put(&a, 1, ML_NONE), 0);        /* a folder's tile taken off MENU: its own choice */
    CHECK(!ml_placed(&a, P_F_DV));
    round_trip();
    CHECK(!ml_placed(&b, P_F_DV));
    CHECK(ml_placed(&b, P_CS));                 /* what is in it stays on its pages */
    /* an icon already on a page, put on another: it moves, nothing has two tiles */
    ml_default(&a);
    CHECK_EQ(a.at[DIGITAL], P_FT8);
    CHECK_EQ(ml_put(&a, RADIO + 1, P_FT8), 0);  /* FT8 where RADIO's AUDIO was */
    CHECK_EQ(a.at[RADIO + 1], P_FT8);
    CHECK_EQ(a.at[DIGITAL], ML_NONE);           /* its own place: empty */
    CHECK(!ml_placed(&a, P_AUDIO));             /* what was there: on no page */
    {
        int n = 0;

        for (int i = 0; i < ML_SLOTS; i++)
            n += a.at[i] == P_FT8;
        CHECK_EQ(n, 1);
    }
    round_trip();
    CHECK_EQ(ml_put(&a, RADIO + 1, P_FT8), 0);  /* onto its own place: as it is */
    CHECK_EQ(a.at[RADIO + 1], P_FT8);
    CHECK_EQ(a.at[DIGITAL], ML_NONE);
}

/* SET is on MENU's own page, whatever is done */
static void set_stays(void)
{
    ml_default(&a);
    CHECK_EQ(a.at[9], P_SET);
    CHECK_EQ(ml_put(&a, 9, ML_NONE), ML_E_SET);
    CHECK_EQ(ml_put(&a, 9, P_FT8), ML_E_SET);
    CHECK_EQ(a.at[9], P_SET);
    CHECK_EQ(ml_swap(&a, 9, DIGITAL), ML_E_SET);        /* a folder's page does not count */
    CHECK_EQ(a.at[9], P_SET);
    CHECK_EQ(a.at[DIGITAL], ml_default_at(DIGITAL));
    CHECK_EQ(ml_swap(&a, DIGITAL, 9), ML_E_SET);
    CHECK_EQ(a.at[9], P_SET);
    CHECK_EQ(ml_swap(&a, 9, 9), 0);
    CHECK_EQ(ml_swap(&a, 9, 0), 0);             /* another place on MENU: fine */
    CHECK_EQ(a.at[0], P_SET);
    CHECK_EQ(a.at[9], P_F_RADIO);
    CHECK_EQ(ml_put(&a, 0, ML_NONE), ML_E_SET);
    /* put by name, SET moves as any icon does: within MENU's page yes, into a folder no; and an icon put
     * over it is refused with nothing moved */
    ml_default(&a);
    CHECK_EQ(ml_put(&a, DIGITAL + 3, P_SET), ML_E_SET);
    CHECK(ml_is_default(&a));
    CHECK_EQ(ml_put(&a, 9, P_FT8), ML_E_SET);
    CHECK(ml_is_default(&a));
    CHECK_EQ(ml_put(&a, 0, P_SET), 0);
    CHECK_EQ(a.at[0], P_SET);
    CHECK_EQ(a.at[9], ML_NONE);
    CHECK(!ml_placed(&a, P_F_RADIO));
}

static void names(void)
{
    ml_default(&a);
    CHECK(!ml_name(&a, P_FT8));
    CHECK_EQ(ml_rename(&a, P_FT8, " Digi = 1, "), 0);
    CHECK_STR(ml_name(&a, P_FT8), "Digi = 1,");
    round_trip();
    CHECK_EQ(ml_rename(&a, P_FT8, "DIGI"), 0);
    CHECK_STR(ml_name(&a, P_FT8), "DIGI");
    CHECK_EQ(ml_rename(&a, P_FT8, "12345678901"), ML_E_BAD);
    CHECK_EQ(ml_rename(&a, P_FT8, "a\nb"), ML_E_BAD);
    CHECK_STR(ml_name(&a, P_FT8), "DIGI");
    CHECK_EQ(ml_rename(&a, P_FT8, "  "), 0);
    CHECK(!ml_name(&a, P_FT8));
    CHECK(ml_is_default(&a));
    CHECK_EQ(ml_rename(&a, P_REF, "X"), ML_E_BAD);
    for (int i = 0; i < ML_NAMES; i++)
        CHECK_EQ(ml_rename(&a, ml_catalog(i), "1234567890"), 0);
    CHECK_EQ(ml_rename(&a, ml_catalog(ML_NAMES), "X"), ML_E_FULL);
    CHECK_EQ(ml_rename(&a, ml_catalog(3), "Y"), 0);     /* one there: changed */
    round_trip();
}

static int from(const char *s)
{
    return ml_parse(s, (int)strlen(s), &a);
}

static void files(void)
{
    int n;

    CHECK_EQ(from(""), ML_E_BAD);
    CHECK_EQ(from("PAGE MENU=SET\n"), ML_E_BAD);
    CHECK(ml_is_default(&a));
    CHECK_EQ(from("SHACKBOX-MENU 3\nPAGE MENU=SET\n"), ML_E_BAD);
    CHECK_EQ(from("SHACKBOX-MENU 2\nPAGE MENU\n"), ML_E_BAD);   /* no = */
    CHECK_EQ(from("SHACKBOX-MENU 2\nPAGE MENU=\n"), ML_E_SET);
    CHECK_EQ(from("SHACKBOX-MENU 2\nPAGE MENU=FT8\nPAGE MENU DV=SET\n"), ML_E_SET);     /* SET in a folder only */
    CHECK(ml_is_default(&a));
    CHECK_EQ(from("SHACKBOX-MENU 2"), 0);
    CHECK(ml_is_default(&a));
    /* a menu of before the folders (MENU 1 to 3, DIGITAL 1 to 7): not used, whatever it holds */
    CHECK_EQ(from("SHACKBOX-MENU 1"), ML_E_OLD);
    CHECK_EQ(from("SHACKBOX-MENU 1\r\nPAGE 1=METER,AUDIO,VOICE MEM,SCOPE,SWR,MEMORY,SCAN,MPAD,RECORD,SET\r\n"
                  "PAGE 4=FT8,CW\r\nNAME FT8=DIGI\r\nHIDDEN=FOX,AIS\r\n"), ML_E_OLD);
    CHECK(ml_is_default(&a));
    /* a PC's edit: the mark, small letters, spaces, a word not known */
    CHECK_EQ(from("\xEF\xBB\xBFSHACKBOX-MENU 2\r\n; mine\r\nPAGE menu= ft8 , set,NEW THING,-\r\nNAME ft8=Go\r\n"), 0);
    CHECK_EQ(a.at[0], P_FT8);
    CHECK_EQ(a.at[1], P_SET);
    CHECK_EQ(a.at[2], P_F_RADIO);       /* the places left take what the file never named: the folders first */
    CHECK_EQ(a.at[9], P_F_MAPS);
    CHECK(!ml_placed(&a, P_F_TOOLS));   /* the one MENU has no room for: on no page, never in a folder */
    for (int i = 0; i < ML_SLOTS; i++)
        CHECK(ml_default_at(i) == ML_NONE || ml_default_at(i) == P_F_TOOLS || ml_placed(&a, ml_default_at(i)));
    for (int i = MENU_TILES; i < ML_SLOTS; i++)
        CHECK(a.at[i] == ML_NONE || !menu_nav_folder((enum page)a.at[i]));
    for (int i = 0; i < ML_SLOTS; i++)          /* and none twice */
        for (int k = 0; k < i; k++)
            CHECK(a.at[i] == ML_NONE || a.at[i] != a.at[k]);
    CHECK_EQ(a.at[RADIO], ML_SCOPE);            /* a page the file never named: as it came */
    CHECK_EQ(a.at[RADIO + 9], P_PRESETS);
    CHECK_STR(ml_name(&a, P_FT8), "Go");
    CHECK(ml_placed(&a, P_SCAN));       /* not HIDDEN: on its own page */
    CHECK_EQ(from("SHACKBOX-MENU 2\nPAGE MENU=SET\nHIDDEN=SCAN\n"), 0);
    CHECK(!ml_placed(&a, P_SCAN));
    CHECK_EQ(a.at[RADIO + 6], P_MPAD);          /* (its page closed up) */
    /* a folder's pages by their names; its second one */
    CHECK_EQ(from("SHACKBOX-MENU 2\nPAGE MENU=SET\nPAGE MENU DV 2=FT8,-,CS\nPAGE menu tools=DMM\n"), 0);
    CHECK_EQ(a.at[DV2], P_FT8);
    CHECK_EQ(a.at[DV2 + 1], P_CODEPLUG);        /* the place left empty: the first of its own page's back */
    CHECK_EQ(a.at[DV2 + 2], P_CS);
    CHECK_EQ(a.at[TOOLS], P_DMM);
    /* a newer version's file: a page not known is passed over, the rest used */
    CHECK_EQ(from("SHACKBOX-MENU 2\nPAGE MENU=SET,MENU DV\nPAGE MENU SPACE=FT8,CW\nPAGE MENU DV=CS\n"), 0);
    CHECK_EQ(a.at[0], P_SET);
    CHECK_EQ(a.at[1], P_F_DV);
    CHECK_EQ(a.at[DV], P_CS);
    CHECK_EQ(a.at[DIGITAL], P_FT8);             /* (on its own page, as it came) */
    /* a folder's icon a PC put into a folder: taken off, and back on MENU's page while there is room */
    CHECK_EQ(from("SHACKBOX-MENU 2\nPAGE MENU=SET,MENU DV\nPAGE MENU DV=CS,MENU CW,MENU DV\n"), 0);
    CHECK_EQ(a.at[DV], P_CS);
    CHECK_EQ(a.at[1], P_F_DV);                  /* (named twice: MENU's first) */
    CHECK_EQ(a.at[DV + 1], ML_CD);              /* the places they left: what the file never named */
    CHECK_EQ(a.at[DV + 2], P_DR);
    for (int i = MENU_TILES; i < ML_SLOTS; i++)
        CHECK(a.at[i] == ML_NONE || !menu_nav_folder((enum page)a.at[i]));
    CHECK(ml_placed(&a, P_F_CW));
    /* an icon on two places: the first stays */
    CHECK_EQ(from("SHACKBOX-MENU 2\nPAGE MENU=SET,FT8\nPAGE MENU DIGITAL=FT8,FT8,JS8\n"), 0);
    CHECK_EQ(a.at[1], P_FT8);
    CHECK_EQ(a.at[DIGITAL + 2], P_JS8);
    for (int i = 0, ft8 = 0; i < ML_SLOTS; i++)
        CHECK((ft8 += a.at[i] == P_FT8) <= 1);
    /* cut anywhere, the text is taken or refused whole, SET always there */
    ml_default(&a);
    ml_swap(&a, RADIO, DIGITAL + 7);
    ml_put(&a, RADIO + 3, ML_NONE);
    ml_rename(&a, P_CW, "KEY");
    n = ml_write(&a, text, sizeof text);
    for (int i = 0; i <= n; i++) {
        int r = ml_parse(text, i, &b);

        CHECK(has_set(&b));
        CHECK_EQ(wrong(&b), 0);
        CHECK(!r || ml_is_default(&b));
    }
    /* any byte changed: the same */
    for (int i = 0; i < n; i++) {
        char was = text[i];

        text[i] = (char)(was ^ (1 << i % 8));
        ml_parse(text, n, &b);
        CHECK(has_set(&b));
        CHECK_EQ(wrong(&b), 0);                 /* ... and no folder's icon in a folder */
        for (int k = 0; k < ML_SLOTS; k++)
            CHECK(b.at[k] == ML_NONE || known(b.at[k]));
        for (int k = 0; k < ML_SLOTS; k++)      /* nothing twice */
            for (int m = 0; m < k; m++)
                CHECK(b.at[k] == ML_NONE || b.at[k] != b.at[m]);
        text[i] = was;
    }
    CHECK_EQ(ml_write(&a, text, n), -1);        /* one byte short */
    CHECK_EQ(ml_write(&a, text, n + 1), n);
    CHECK_EQ(ml_write(&a, text, 0), -1);
    /* every page has its own name in the file, and the file says them all */
    ml_default(&a);
    ml_swap(&a, RADIO, RADIO + 1);
    n = ml_write(&a, text, sizeof text);
    CHECK(strstr(text, "SHACKBOX-MENU 2\r\nPAGE MENU=MENU RADIO,MENU DV,MENU DIGITAL,") == text);
    CHECK(strstr(text, "\r\nPAGE MENU RADIO=AUDIO,SCOPE,VOICE MEM,") != 0);
    CHECK(strstr(text, "\r\nPAGE MENU DV=CS,CD,DR,") != 0);
    CHECK(strstr(text, "\r\nPAGE MENU DV 2=CODE PLUG,FREEDV,dPMR,P25 TRUNK,-,-,-,-,-,-\r\n") != 0);
    CHECK(strstr(text, "\r\nPAGE MENU TOOLS=LOG,") != 0);
    for (int p = 0; p < ML_PAGES; p++) {
        char w[24], q[24];

        page_word(p, w);
        CHECK_EQ(page_of(w, (int)strlen(w)), p);
        for (int k = 0; k < p; k++) {
            page_word(k, q);
            CHECK(strcmp(w, q) != 0);
        }
    }
    CHECK_EQ(page_of("MENU 1", 6), -1);
    CHECK_EQ(page_of("", 0), -1);
}

int main(void)
{
    catalogue();
    moves();
    set_stays();
    names();
    files();
    return check_done("test_menu_lay");
}
