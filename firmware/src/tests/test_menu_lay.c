/* menu_lay.c: the operator's own MENU: moves, names, the file there and
 * back, SET never lost, a bad file never used */
#include <string.h>
#include "host.h"
#include "../app/menu_lay.c"

static struct menu_lay a, b;
static char text[ML_TEXT_MAX];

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
    CHECK(n > MENU_DIGI_N + MENU_SET_N);
    {
        uint8_t list[ML_ITEMS_MAX];

        ml_default(&a);
        ml_put(&a, 6, ML_NONE);                 /* SCAN on no page: before those that are */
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
    CHECK_EQ(ml_swap(&a, 0, 47), 0);            /* MENU 1's SCOPE into DIGITAL */
    CHECK_EQ(a.at[47], ML_SCOPE);
    CHECK_EQ(a.at[0], ml_default_at(47));
    CHECK(!ml_is_default(&a));
    round_trip();
    CHECK_EQ(ml_swap(&a, 0, 47), 0);
    CHECK(ml_is_default(&a));
    CHECK_EQ(ml_swap(&a, -1, 3), ML_E_BAD);
    CHECK_EQ(ml_swap(&a, 3, ML_SLOTS), ML_E_BAD);
    CHECK_EQ(ml_put(&a, ML_SLOTS, P_FT8), ML_E_BAD);
    CHECK_EQ(ml_put(&a, 0, P_REF), ML_E_BAD);   /* no tile's page */
    CHECK_EQ(ml_put(&a, 0, P_FUNC), 0);         /* a SET page as an icon */
    CHECK_EQ(ml_put(&a, 1, ML_NONE), 0);
    CHECK(!ml_placed(&a, P_AUDIO));
    round_trip();                               /* AUDIO stays hidden, not put back */
    CHECK(!ml_placed(&b, P_AUDIO));
}

static void set_stays(void)
{
    ml_default(&a);
    CHECK_EQ(ml_put(&a, 9, ML_NONE), 0);
    CHECK_EQ(ml_put(&a, 19, P_FT8), 0);
    CHECK_EQ(ml_put(&a, 29, ML_NONE), ML_E_SET);
    CHECK_EQ(a.at[29], P_SET);
    CHECK_EQ(ml_swap(&a, 29, 40), ML_E_SET);    /* DIGITAL does not count */
    CHECK_EQ(a.at[29], P_SET);
    CHECK_EQ(a.at[40], ml_default_at(40));
    CHECK_EQ(ml_swap(&a, 40, 29), ML_E_SET);
    CHECK_EQ(a.at[29], P_SET);
    CHECK_EQ(ml_swap(&a, 29, 29), 0);
    CHECK_EQ(ml_swap(&a, 29, 0), 0);
    CHECK_EQ(a.at[0], P_SET);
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
    CHECK_EQ(from("PAGE 1=SET\n"), ML_E_BAD);
    CHECK(ml_is_default(&a));
    CHECK_EQ(from("SHACKBOX-MENU 2\nPAGE 1=SET\n"), ML_E_BAD);
    CHECK_EQ(from("SHACKBOX-MENU 1\nPAGE 0=SET\n"), ML_E_BAD);
    CHECK_EQ(from("SHACKBOX-MENU 1\nPAGE 11=SET\n"), ML_E_BAD);
    CHECK_EQ(from("SHACKBOX-MENU 1\nPAGE 1=\nPAGE 2=\nPAGE 3=\n"), ML_E_SET);
    CHECK(ml_is_default(&a));
    CHECK_EQ(from("SHACKBOX-MENU 1"), 0);
    CHECK(ml_is_default(&a));
    /* a PC's edit: the mark, small letters, spaces, a word not known */
    CHECK_EQ(from("\xEF\xBB\xBFSHACKBOX-MENU 1\r\n; mine\r\nPAGE 1= ft8 , set,NEW THING,-\r\nNAME ft8=Go\r\n"), 0);
    CHECK_EQ(a.at[0], P_FT8);
    CHECK_EQ(a.at[1], P_SET);
    CHECK(known(a.at[2]));              /* the places left take what the file never named */
    CHECK_EQ(a.at[9], ML_NONE);
    for (int i = 0; i < ML_SLOTS; i++)
        CHECK(ml_default_at(i) == ML_NONE || ml_placed(&a, ml_default_at(i)));
    CHECK_STR(ml_name(&a, P_FT8), "Go");
    CHECK(ml_placed(&a, P_SCAN));       /* not HIDDEN: into DIGITAL's empty places */
    CHECK_EQ(from("SHACKBOX-MENU 1\nPAGE 1=SET\nHIDDEN=SCAN\n"), 0);
    CHECK(!ml_placed(&a, P_SCAN));
    /* cut anywhere, the text is taken or refused whole, SET always there */
    ml_default(&a);
    ml_swap(&a, 0, 47);
    ml_put(&a, 3, ML_NONE);
    ml_rename(&a, P_CW, "KEY");
    n = ml_write(&a, text, sizeof text);
    for (int i = 0; i <= n; i++) {
        int r = ml_parse(text, i, &b);

        CHECK(has_set(&b));
        CHECK(!r || ml_is_default(&b));
    }
    /* any byte changed: the same */
    for (int i = 0; i < n; i++) {
        char was = text[i];

        text[i] = (char)(was ^ (1 << i % 8));
        ml_parse(text, n, &b);
        CHECK(has_set(&b));
        for (int k = 0; k < ML_SLOTS; k++)
            CHECK(b.at[k] == ML_NONE || known(b.at[k]));
        text[i] = was;
    }
    CHECK_EQ(ml_write(&a, text, n), -1);        /* one byte short */
    CHECK_EQ(ml_write(&a, text, n + 1), n);
    CHECK_EQ(ml_write(&a, text, 0), -1);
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
