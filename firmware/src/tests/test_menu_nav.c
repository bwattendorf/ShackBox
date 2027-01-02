/* menu_nav.c: MENU is folders with nothing on two tiles, SET lists every
 * settings page, every page has a way back, and EXIT pressed again and
 * again reaches the radio's screen */
#include <string.h>
#include "host.h"
#include "../app/menu_nav.c"

static int is_folder(enum page p)
{
    return menu_nav_folder(p) != 0;
}

/* how many tiles of the built-in menu open @item */
static int tiles_of(int item)
{
    int n = 0;

    for (int tp = 0; tp < MENU_TP_N; tp++)
        for (int i = 0; i < MENU_TILES; i++)
            n += item != MI_NONE && menu_tiles[tp][i] == item;
    return n;
}

/* the row of SET > App Settings that opens @p on @view, -1 none */
static int app_set_row(enum page p, int view)
{
    for (int r = 0; r < menu_nav_links(P_APPSET); r++)
        if (menu_nav_link(P_APPSET, r) == p && menu_nav_link_view(P_APPSET, r) == view)
            return r;
    return -1;
}

static int mode_row(enum page p)
{
    for (int i = 0; i < MENU_MODES_N; i++)
        if (menu_modes[i].page == p)
            return i;
    return -1;
}

/* from every page, P_NONE within four EXITs (DV MODE > DV MODES > SET >
 * MENU > the radio), never round in a circle */
static void reaches_the_radio(void)
{
    for (int p = P_NONE + 1; p < P_N; p++) {
        enum page at = (enum page)p;
        int steps = 0;

        while (at != P_NONE && steps < P_N) {
            at = menu_nav_back(at);
            steps++;
        }
        CHECK_EQ(at, P_NONE);
        CHECK(steps <= 4);
        CHECK(menu_nav_back((enum page)p) != (enum page)p);     /* EXIT always moves */
    }
    CHECK_EQ(menu_nav_back(P_NONE), P_NONE);
}

/* where each kind of page goes back to, when it is not known where it was
 * opened from */
static void back_to_where_it_came_from(void)
{
    CHECK_EQ(menu_nav_back(P_MENU), P_NONE);
    CHECK_EQ(menu_nav_back(P_QUICK), P_NONE);
    CHECK_EQ(menu_nav_back(P_SET), P_MENU);
    for (int f = 0; f < MENU_FOLDERS_N; f++)
        CHECK_EQ(menu_nav_back((enum page)menu_folders[f].page), P_MENU);
    /* every SET group's page or list: back to SET */
    for (int g = 0; g < MENU_SET_N; g++) {
        enum page p = menu_nav_set_page(g);

        CHECK(p != P_NONE);             /* every group opens something now */
        CHECK_EQ(menu_nav_back(p), P_SET);
    }
    CHECK_EQ(menu_nav_set_page(-1), P_NONE);
    CHECK_EQ(menu_nav_set_page(MENU_SET_N), P_NONE);
    /* a folder's tile: back to the folder; CLOCK straight to the radio; a
     * settings page that is a folder's tile too (KEY SET): SET */
    for (int tp = TP_MENU + 1; tp < MENU_TP_N; tp++)
        for (int i = 0; i < MENU_TILES; i++) {
            int it = menu_tiles[tp][i];

            if (it == MI_NONE || it >= MI_SCOPE)
                continue;
            CHECK_EQ(menu_nav_back((enum page)it), menu_nav_closes((enum page)it) ? P_NONE
                     : menu_nav_is_setting((enum page)it) ? P_SET : menu_nav_tp_page(tp));
        }
    CHECK(menu_nav_closes(P_WORLD));
    for (int p = P_NONE; p < P_N; p++)
        CHECK_EQ(menu_nav_closes((enum page)p), p == P_WORLD);  /* CLOCK alone */
    CHECK_EQ(menu_nav_back(P_FT8), P_F_DIGITAL);
    CHECK_EQ(menu_nav_back(P_CW), P_F_CW);
    CHECK_EQ(menu_nav_back(P_APRS), P_F_PACKET);
    CHECK_EQ(menu_nav_back(P_NAVTEX), P_F_LISTEN);
    CHECK_EQ(menu_nav_back(P_POTA), P_F_FIELD);
    CHECK_EQ(menu_nav_back(P_EMG), P_F_FIELD);
    CHECK_EQ(menu_nav_back(P_SCOUT), P_F_MAPS);
    CHECK_EQ(menu_nav_back(P_GPS), P_F_MAPS);
    CHECK_EQ(menu_nav_back(P_DMM), P_F_TOOLS);
    CHECK_EQ(menu_nav_back(P_DTMF), P_F_TOOLS);
    CHECK_EQ(menu_nav_back(P_APPS), P_F_TOOLS);
    CHECK_EQ(menu_nav_back(P_VMEM), P_F_RADIO);
    CHECK_EQ(menu_nav_back(P_REF), P_FUNC);
    CHECK_EQ(menu_nav_back(P_XVERT), P_FUNC);
    CHECK_EQ(menu_nav_back(P_AWARDSEL), P_FUNC);
    CHECK_EQ(menu_nav_back(P_TXEQ), P_TONE);
    CHECK_EQ(menu_nav_back(P_DVMODE), P_DVM);
    CHECK_EQ(menu_nav_back(P_DVM), P_SET);
    CHECK_EQ(menu_nav_back(P_KEYSET), P_SET);           /* SET > Keyer Set; CW's tile too */
    CHECK_EQ(menu_nav_back(P_DVSETS), P_F_DV);          /* DV's SETTINGS list: the DV folder */
    CHECK_EQ(menu_nav_back(P_FILTERS), P_NONE);         /* the FUNCTION popup's: the radio */
    {
        static const enum page radio[] = { P_MEM, P_SCAN, P_METER, P_SWR, P_MPAD, P_AUDIO, P_REC, P_PRESETS };
        static const enum page dv[] = { P_CS, P_DVMEM, P_REPLY, P_PIC, P_HOTSPOT, P_DR, P_RPTDIR, P_NETVOICE,
                                        P_CODEPLUG, P_FREEDV, P_DPMR, P_P25TRUNK };

        for (unsigned i = 0; i < sizeof radio / sizeof radio[0]; i++)
            CHECK_EQ(menu_nav_back(radio[i]), P_F_RADIO);
        for (unsigned i = 0; i < sizeof dv / sizeof dv[0]; i++)
            CHECK_EQ(menu_nav_back(dv[i]), P_F_DV);
    }
}

/* every page is opened from somewhere: a tile of the built-in menu, a SET
 * group or another list's row, a SET page's key, or one of these (a key, a
 * popup) */
static void every_page_opens(void)
{
    static const enum page other[] = { P_MENU,          /* the MENU key */
                                       P_QUICK,         /* the QUICK key */
                                       P_FILTERS };     /* FUNCTION > FILTERS; SET > Tone Control/TBW's key */

    for (int p = P_NONE + 1; p < P_N; p++) {
        int found = tiles_of(p) > 0 || menu_nav_is_setting((enum page)p);

        for (unsigned i = 0; i < sizeof other / sizeof other[0]; i++)
            found |= (int)other[i] == p;
        for (int r = 0; r < menu_nav_links(P_DVSETS); r++)
            found |= (int)menu_nav_link(P_DVSETS, r) == p;
        CHECK(found);
    }
}

/* MENU is folders: one page, a folder a tile and SET; each folder a page
 * of tiles or two; nothing on two tiles, nothing lost (Bruce, 2027-01-01:
 * "clean up the menus so everything is not duplicated but is more folder
 * like") */
static void folders_and_nothing_twice(void)
{
    int on_tiles = 0, at = TP_MENU + 1;

    /* MENU's own page: every folder once, in the table's order, then SET */
    for (int f = 0; f < MENU_FOLDERS_N; f++) {
        const struct menu_folder *d = &menu_folders[f];

        CHECK_EQ(menu_tiles[TP_MENU][f], d->page);
        CHECK(menu_nav_folder((enum page)d->page) == d);
        CHECK(tr_id(d->name)[0] != 0);
        CHECK(strlen(tr_id(d->name)) <= 7);     /* a tile's name in the large letters */
        CHECK(tr_id(d->what)[0] != 0);          /* what is in it, its tile held */
        CHECK_EQ(d->tp, at);                    /* the tile pages: one folder's after the other's */
        CHECK(d->n_tp >= 1 && d->n_tp <= 2);
        CHECK_EQ(menu_nav_tp((enum page)d->page), d->tp);
        CHECK_EQ(menu_nav_tp_n((enum page)d->page), d->n_tp);
        for (int k = 0; k < d->n_tp; k++)
            CHECK_EQ(menu_nav_tp_page(d->tp + k), d->page);
        at += d->n_tp;
    }
    CHECK_EQ(at, MENU_TP_N);                    /* every tile page is some folder's */
    CHECK_EQ(MENU_FOLDERS_N, MENU_TILES - 1);
    CHECK_EQ(menu_tiles[TP_MENU][MENU_TILES - 1], P_SET);       /* SET: MENU's last tile, as stock's */
    CHECK_EQ(menu_nav_tp(P_MENU), TP_MENU);
    CHECK_EQ(menu_nav_tp_n(P_MENU), 1);                 /* MENU is one page */
    CHECK_EQ(menu_nav_tp_page(TP_MENU), P_MENU);
    CHECK_EQ(menu_nav_tp_page(-1), P_NONE);
    CHECK_EQ(menu_nav_tp_page(MENU_TP_N), P_NONE);
    CHECK_EQ(menu_nav_tp(P_FT8), -1);
    CHECK_EQ(menu_nav_tp_n(P_FT8), 0);
    CHECK(menu_nav_folder(P_NONE) == 0 && menu_nav_folder(P_MENU) == 0 && menu_nav_folder(P_SET) == 0);
    /* nothing twice: an item is on one tile at the most, on all the pages */
    for (int it = 1; it < 256; it++)
        CHECK(tiles_of(it) <= 1);
    /* a tile is a page, SCOPE or CD; a folder's tile is on MENU only; SET too */
    for (int tp = 0; tp < MENU_TP_N; tp++) {
        int n = 0;

        for (int i = 0; i < MENU_TILES; i++) {
            int it = menu_tiles[tp][i];

            if (it == MI_NONE)
                continue;
            n++;
            CHECK(it == MI_SCOPE || it == MI_CD || (it > P_NONE && it < P_N));
            CHECK_EQ(menu_nav_item_tp(it), tp);
            if (tp != TP_MENU)
                CHECK(it != P_SET && it != P_MENU && !is_folder((enum page)it));
        }
        CHECK(n > 0);                   /* no empty page */
        on_tiles += n;
    }
    CHECK_EQ(menu_nav_item_tp(MI_NONE), -1);
    CHECK_EQ(menu_nav_item_tp(P_QUICK), -1);
    /* nothing lost: every mode, app and tool is on exactly one tile, in a folder */
    for (int i = 0; i < MENU_MODES_N; i++) {
        enum page p = menu_modes[i].page;

        CHECK(p != P_NONE);
        CHECK_EQ(tiles_of(p), 1);
        CHECK(menu_nav_item_tp(p) > TP_MENU);
        CHECK(tr_id(menu_modes[i].name)[0] != 0);
        CHECK(tr_id(menu_modes[i].what)[0] != 0);       /* its status text, held on its tile */
        for (int k = 0; k < i; k++)
            CHECK(menu_modes[k].page != p);
    }
    {   /* stock's MENU tiles: each once too, in the folder it belongs to */
        static const uint8_t radio[] = { MI_SCOPE, P_AUDIO, P_METER, P_SWR, P_MEM, P_SCAN, P_MPAD, P_REC };
        static const uint8_t dv[] = { P_DVMEM, P_CS, MI_CD, P_REPLY, P_HOTSPOT, P_PIC };

        for (unsigned i = 0; i < sizeof radio; i++)
            CHECK_EQ(menu_nav_item_tp(radio[i]), TP_RADIO);
        for (unsigned i = 0; i < sizeof dv; i++)
            CHECK_EQ(menu_nav_tp_page(menu_nav_item_tp(dv[i])), P_F_DV);
        CHECK_EQ(menu_nav_item_tp(P_GPS), TP_MAPS);
        CHECK_EQ(menu_nav_item_tp(P_DTMF), TP_TOOLS);
    }
    /* the tiles: the modes, stock's 16 of MENU, the folders, SET, and the
     * folders' settings tiles (DV's SETTINGS, CW's KEY SET) */
    CHECK_EQ(MENU_MODES_N, 66);
    CHECK_EQ(on_tiles, MENU_MODES_N + 16 + MENU_FOLDERS_N + 1 + 2);
}

/* DV has all of the digital voice modes and apps (Bruce, 2027-01-01; the
 * voice apps under DV, 2026-12-25), and its settings */
static void dv_has_all_of_digital_voice(void)
{
    static const uint8_t dv[] = { P_CS, MI_CD, P_DR, P_DVMEM, P_RPTDIR, P_HOTSPOT, P_NETVOICE, P_REPLY, P_PIC,
                                  P_DVSETS, P_CODEPLUG, P_FREEDV, P_DPMR, P_P25TRUNK };
    int n = 0;

    for (unsigned i = 0; i < sizeof dv; i++)
        CHECK_EQ(menu_nav_tp_page(menu_nav_item_tp(dv[i])), P_F_DV);
    for (int tp = TP_DV; tp <= TP_DV2; tp++)
        for (int i = 0; i < MENU_TILES; i++)
            n += menu_tiles[tp][i] != MI_NONE;
    CHECK_EQ(n, (int)sizeof dv);                /* and nothing that is not */
    CHECK_STR(tr_id(menu_nav_folder(P_F_DV)->name), "DV");
    /* its settings: the folder's last tile of its first page, as SET is MENU's */
    CHECK_EQ(menu_tiles[TP_DV][MENU_TILES - 1], P_DVSETS);
    CHECK_EQ(menu_tiles[TP_CW][MENU_TILES - 1], P_KEYSET);
    /* DV's SETTINGS: every DV settings page SET has, each a row, each back to it when opened there ... */
    CHECK_EQ(menu_nav_links(P_DVSETS), 7);
    {
        static const enum page rows[] = { P_DVSET, P_DVM, P_MYST, P_DVRPT };

        for (int r = 0; r < 4; r++) {
            CHECK_EQ(menu_nav_link(P_DVSETS, r), rows[r]);
            CHECK(menu_nav_is_setting(rows[r]));
            CHECK(tr_id(menu_nav_link_name(P_DVSETS, r))[0] != 0);
            CHECK_EQ(menu_nav_link_view(P_DVSETS, r), MENU_VIEW_NONE);
            CHECK(menu_nav_link_text(P_DVSETS, r) == 0);
        }
    }
    /* ... then the setups of the folder's own pages: DV GW's, and NET VOICE's AllStar and EchoLink */
    {
        static const struct {
            enum page page;
            int view;
            const char *text;
        } rows[] = { { P_HOTSPOT, MENU_VIEW_SETUP, 0 }, { P_NETVOICE, MENU_VIEW_ALLSTAR, "AllStar" },
                     { P_NETVOICE, MENU_VIEW_ECHOLINK, "EchoLink" } };

        for (int r = 0; r < 3; r++) {
            CHECK_EQ(menu_nav_link(P_DVSETS, 4 + r), rows[r].page);
            CHECK_EQ(menu_nav_link_view(P_DVSETS, 4 + r), rows[r].view);
            CHECK_EQ(menu_nav_back(rows[r].page), P_F_DV);      /* a page of this folder */
            CHECK(app_set_row(rows[r].page, rows[r].view) >= 0);        /* SET has it too */
            CHECK_EQ(menu_nav_link_name(P_DVSETS, 4 + r), 0);   /* no string of its own: */
            if (rows[r].text)                                   /* a name the same in every language, */
                CHECK_STR(menu_nav_link_text(P_DVSETS, 4 + r), rows[r].text);
            else                                                /* or the page's, as on its tile */
                CHECK(menu_nav_link_text(P_DVSETS, 4 + r) == 0);
        }
    }
    CHECK_EQ(menu_nav_link(P_DVSETS, 7), P_NONE);
    CHECK_EQ(menu_nav_link_view(P_DVSETS, 7), MENU_VIEW_NONE);
    CHECK(menu_nav_link_text(P_DVSETS, 7) == 0);
    CHECK_EQ(menu_nav_link(P_DVSETS, -1), P_NONE);
    CHECK_EQ(menu_nav_link_view(P_DVSETS, -1), MENU_VIEW_NONE);
    CHECK_EQ(menu_nav_links(P_FT8), 0);
    CHECK_EQ(menu_nav_link(P_FT8, 0), P_NONE);
    for (int g = 0; g < MENU_SET_N; g++) {              /* SET's rows are its groups */
        CHECK_EQ(menu_nav_link(P_SET, g), menu_nav_set_page(g));
        CHECK_EQ(menu_nav_link_name(P_SET, g), menu_set_groups[g]);
    }
    CHECK_EQ(menu_nav_links(P_SET), MENU_SET_N);
}

/* 1: @p is reached from SET's list: a group's page, or a page opened from
 * one (two steps at the most) */
static int under_set(enum page p)
{
    for (int steps = 0; steps < 3 && p != P_NONE; steps++, p = menu_nav_back(p))
        if (p == P_SET)
            return 1;
    return 0;
}

/* SET lists every settings page (Bruce, 2027-01-01: "all setting pages
 * for any app is also a field in the settings page"): a page whose name
 * says SET, SETUP or SETTINGS is reached from SET's list; a folder's tile
 * that is a settings page is in SET too; a list of settings (DV's) holds
 * only pages SET has */
static void settings_in_set(void)
{
    for (int p = P_NONE + 1; p < P_N; p++) {
        const char *n = menu_nav_name((enum page)p);
        int says = 0;

        for (const char *w = n; (w = strstr(w, "SET")) != 0; w += 3) {
            int starts = w == n || w[-1] == ' ';

            says |= starts && (!w[3] || w[3] == ' ' || !strcmp(w + 3, "UP") || !strncmp(w + 3, "UP ", 3) ||
                               !strcmp(w + 3, "TINGS"));
        }
        if (!says || p == P_SET)
            continue;
        if (p == P_DVSETS) {            /* the folder's own list of them: pages SET has, and setups App Settings has */
            for (int r = 0; r < menu_nav_links(P_DVSETS); r++)
                CHECK(menu_nav_link_view(P_DVSETS, r) != MENU_VIEW_NONE
                      ? app_set_row(menu_nav_link(P_DVSETS, r), menu_nav_link_view(P_DVSETS, r)) >= 0
                      : under_set(menu_nav_link(P_DVSETS, r)));
            continue;
        }
        CHECK(menu_nav_is_setting((enum page)p));
        CHECK(under_set((enum page)p));
    }
    for (int p = P_NONE + 1; p < P_N; p++)
        if (menu_nav_is_setting((enum page)p))
            CHECK(under_set((enum page)p));
    CHECK(menu_nav_is_setting(P_KEYSET));       /* CW's keyer: SET > Keyer Set, not only a tile in CW */
    CHECK_EQ(menu_nav_set_page(SET_KEYSET), P_KEYSET);
    CHECK_STR(tr_id(menu_set_groups[SET_KEYSET]), "Keyer Set");
    CHECK(!menu_nav_is_setting(P_FT8) && !menu_nav_is_setting(P_MENU) && !menu_nav_is_setting(P_SET) &&
          !menu_nav_is_setting(P_F_DV) && !menu_nav_is_setting(P_DVSETS) && !menu_nav_is_setting(P_NONE));
}

/* SET > App Settings: the settings that are a view of a page or of an app
 * (DV GW's SETUP, an app's SETUP), a row each, so that SET has every
 * setting (Bruce, 2027-01-01). A row opens the page on those settings;
 * the page's home stays its folder. */
static void app_settings_in_set(void)
{
    int n = menu_nav_links(P_APPSET);

    CHECK_EQ(menu_nav_set_page(SET_APPSET), P_APPSET);
    CHECK_STR(tr_id(menu_set_groups[SET_APPSET]), "App Settings");
    CHECK_EQ(SET_APPSET, SET_KEYSET + 1);               /* after the last page of settings, before the wizard */
    CHECK_STR(menu_nav_name(P_APPSET), "APP SETTINGS");
    CHECK_EQ(menu_nav_back(P_APPSET), P_SET);
    CHECK_EQ(menu_nav_back_row(P_APPSET), SET_APPSET);
    CHECK(menu_nav_is_setting(P_APPSET));
    CHECK_EQ(tiles_of(P_APPSET), 0);                    /* SET's row alone: not a tile too */
    CHECK_EQ(n, 8);
    {
        static const struct {
            enum page page;
            int view;
        } rows[] = { { P_HOTSPOT, MENU_VIEW_SETUP }, { P_NETVOICE, MENU_VIEW_ALLSTAR },
                     { P_NETVOICE, MENU_VIEW_ECHOLINK }, { P_MORSE, MENU_VIEW_SETUP }, { P_BBS, MENU_VIEW_SETUP },
                     { P_MESH, MENU_VIEW_SETUP }, { P_WLGW, MENU_VIEW_SETUP }, { P_DXC, MENU_VIEW_SETUP } };

        for (int r = 0; r < 8 && r < n; r++) {
            CHECK_EQ(menu_nav_link(P_APPSET, r), rows[r].page);
            CHECK_EQ(menu_nav_link_view(P_APPSET, r), rows[r].view);
        }
    }
    for (int r = 0; r < n; r++) {
        enum page p = menu_nav_link(P_APPSET, r);
        int view = menu_nav_link_view(P_APPSET, r);

        CHECK(p != P_NONE && view != MENU_VIEW_NONE);   /* a page, on its settings */
        CHECK_EQ(tiles_of(p), 1);                       /* a page with a tile: */
        CHECK(menu_nav_folder(menu_nav_back(p)) != 0);  /* its home is still its folder, */
        CHECK(!menu_nav_is_setting(p));                 /* it is no page of SET's, */
        CHECK_EQ(menu_nav_back_row(p), -1);             /* and not knowing better, EXIT goes to its tile */
        CHECK_EQ(app_set_row(p, view), r);              /* once in the list */
        CHECK_EQ(menu_nav_link_name(P_APPSET, r), 0);   /* named as its tile, or by a name of its own */
        if (menu_nav_setups(p) > 1)                     /* two settings of one page: each its own name */
            CHECK(menu_nav_link_text(P_APPSET, r) != 0 && menu_nav_link_text(P_APPSET, r)[0] != 0);
    }
    /* a page's settings counted, and listed in the list's order */
    CHECK_EQ(menu_nav_setups(P_HOTSPOT), 1);
    CHECK_EQ(menu_nav_setup_view(P_HOTSPOT, 0), MENU_VIEW_SETUP);
    CHECK_EQ(menu_nav_setup_view(P_HOTSPOT, 1), MENU_VIEW_NONE);
    CHECK_EQ(menu_nav_setups(P_NETVOICE), 2);
    CHECK_EQ(menu_nav_setup_view(P_NETVOICE, 0), MENU_VIEW_ALLSTAR);
    CHECK_EQ(menu_nav_setup_view(P_NETVOICE, 1), MENU_VIEW_ECHOLINK);
    CHECK_EQ(menu_nav_setup_view(P_NETVOICE, 2), MENU_VIEW_NONE);
    CHECK_EQ(menu_nav_setup_view(P_NETVOICE, -1), MENU_VIEW_NONE);
    CHECK_EQ(menu_nav_setups(P_FT8), 0);
    CHECK_EQ(menu_nav_setup_view(P_FT8, 0), MENU_VIEW_NONE);
    CHECK_EQ(menu_nav_setups(P_APRS), 0);               /* its TX+ box arms, it keeps nothing */
    CHECK_EQ(menu_nav_setups(P_NONE), 0);
    CHECK_EQ(menu_nav_setups(P_SET), 0);
    {
        int all = 0;

        for (int p = P_NONE + 1; p < P_N; p++)
            all += menu_nav_setups((enum page)p);
        CHECK_EQ(all, n);                               /* every row is some page's */
    }
    /* outside the list: nothing */
    CHECK_EQ(menu_nav_link(P_APPSET, n), P_NONE);
    CHECK_EQ(menu_nav_link(P_APPSET, -1), P_NONE);
    CHECK_EQ(menu_nav_link_view(P_APPSET, n), MENU_VIEW_NONE);
    CHECK_EQ(menu_nav_link_view(P_APPSET, -1), MENU_VIEW_NONE);
    CHECK(menu_nav_link_text(P_APPSET, n) == 0 && menu_nav_link_text(P_APPSET, -1) == 0);
    CHECK_EQ(menu_nav_link_name(P_APPSET, n), 0);
    /* SET's own rows open their pages as they are, under their own names */
    for (int g = 0; g < MENU_SET_N; g++) {
        CHECK_EQ(menu_nav_link_view(P_SET, g), MENU_VIEW_NONE);
        CHECK(menu_nav_link_text(P_SET, g) == 0);
        CHECK(menu_nav_link_name(P_SET, g) != 0);
    }
    CHECK_EQ(menu_nav_link_view(P_FT8, 0), MENU_VIEW_NONE);     /* no list at all */
    CHECK(menu_nav_link_text(P_FT8, 0) == 0);
}

/* back on a list, the row the page was opened from is picked (SET's
 * Time Set row after TIME SET, not SET's first row) */
static void back_on_its_row(void)
{
    for (int g = 0; g < MENU_SET_N; g++)
        CHECK_EQ(menu_nav_back_row(menu_nav_set_page(g)), g);
    CHECK_EQ(menu_nav_back_row(P_TIME), SET_TIME);
    CHECK_EQ(menu_nav_back_row(P_FUNC), SET_FUNC);
    CHECK_EQ(menu_nav_back_row(P_MYST), SET_MYST);
    CHECK_EQ(menu_nav_back_row(P_DVM), SET_DVM);
    CHECK_EQ(menu_nav_set_page(SET_VOICE), P_VOICE);   /* SET > Voice Modes */
    CHECK_EQ(menu_nav_back(P_VOICE), P_SET);
    CHECK_EQ(menu_nav_back_row(P_VOICE), SET_VOICE);
    CHECK_EQ(SET_KEYSET, SET_VOICE + 1);               /* SET > Keyer Set, after Voice Modes */
    CHECK_EQ(menu_nav_back_row(P_KEYSET), SET_KEYSET);
    /* SET > Setup Wizard, after it and App Settings (setup_ui.h) */
    CHECK_EQ(menu_nav_set_page(SET_SETUP), P_SETUP);
    CHECK_EQ(SET_APPSET, SET_SETUP - 1);
    /* SET > Online Update, after the wizard (upd_ui.h) */
    CHECK_EQ(menu_nav_set_page(SET_UPDATE), P_UPDATE);
    CHECK_EQ(SET_UPDATE, SET_SYSCHK - 1);
    /* SET > System Check, after it (sys_check_ui.h) */
    CHECK_EQ(menu_nav_set_page(SET_SYSCHK), P_SYSCHK);
    CHECK_EQ(SET_SYSCHK, MENU_SET_N - 2);
    /* SET > Hotspot Passwords, the last (hsp_ui.h, #267) */
    CHECK_EQ(menu_nav_set_page(SET_HSPASS), P_HSPASS);
    CHECK_EQ(SET_HSPASS, MENU_SET_N - 1);
    CHECK_EQ(menu_nav_back(P_HSPASS), P_SET);
    CHECK_EQ(menu_nav_back_row(P_HSPASS), SET_HSPASS);
    CHECK_EQ(menu_nav_back(P_SYSCHK), P_SET);
    CHECK_EQ(menu_nav_back_row(P_SYSCHK), SET_SYSCHK);
    CHECK_EQ(SET_SETUP, SET_UPDATE - 1);
    CHECK_EQ(menu_nav_back(P_UPDATE), P_SET);
    CHECK_EQ(menu_nav_back_row(P_UPDATE), SET_UPDATE);
    CHECK_EQ(menu_nav_back(P_SETUP), P_SET);
    CHECK_EQ(menu_nav_back_row(P_SETUP), SET_SETUP);
    CHECK_EQ(menu_nav_back_row(P_WORLD), -1);       /* to the radio: no list */
    CHECK_EQ(menu_nav_back_row(P_MENU), -1);
    CHECK_EQ(menu_nav_back_row(P_MEM), -1);         /* to a folder: tiles, no row */
    CHECK_EQ(menu_nav_back_row(P_FT8), -1);
    CHECK_EQ(menu_nav_back_row(P_REF), -1);         /* FUNCTION: as it was */
    CHECK_EQ(menu_nav_back_row(P_NONE), -1);
    /* back to a folder: on the page of tiles with its tile (CODE PLUG:
     * DV's second, "MENU DV 2"); every other way back: no page number */
    for (int tp = 0; tp < MENU_TP_N; tp++)
        for (int i = 0; i < MENU_TILES; i++) {
            int item = menu_tiles[tp][i], sub = -1;
            enum page back;

            if (item == MI_NONE || item >= P_N || menu_nav_folder((enum page)item) || item == P_SET)
                continue;               /* no page of its own, or MENU's own tiles */
            back = menu_nav_back_at((enum page)item, &sub);
            if (menu_nav_closes((enum page)item) || menu_nav_is_setting((enum page)item)) {
                CHECK_EQ(sub, 0);       /* CLOCK: the radio; KEY SET: SET's list */
                continue;
            }
            CHECK_EQ(back, menu_nav_tp_page(tp));
            CHECK_EQ(menu_nav_tp(back) + sub, tp);
        }
    {
        int sub = -1;

        CHECK_EQ(menu_nav_back_at(P_CODEPLUG, &sub), P_F_DV);
        CHECK_EQ(sub, 1);
        CHECK_STR(menu_nav_name_at(P_F_DV, sub), "MENU DV 2");
        CHECK_EQ(menu_nav_back_at(P_CS, &sub), P_F_DV);
        CHECK_EQ(sub, 0);
        CHECK_EQ(menu_nav_back_at(P_TIME, &sub), P_SET);    /* a list: no page of tiles */
        CHECK_EQ(sub, 0);
        CHECK_EQ(menu_nav_back_at(P_F_DV, &sub), P_MENU);
        CHECK_EQ(sub, 0);
        CHECK_EQ(menu_nav_back_at(P_MENU, &sub), P_NONE);
        CHECK_EQ(sub, 0);
    }
}

/* ---- where a page was opened from (struct menu_hist) */

static struct menu_at at_of(enum page p, int sub, int sel, int top)
{
    struct menu_at a = { (uint8_t)p, (uint8_t)sub, (int16_t)sel, (int16_t)top };

    return a;
}

/* EXIT on @*at with @h: where it goes (the history, else the table), as menu_ui.c's go_back */
static enum page exit_from(struct menu_hist *h, enum page at, struct menu_at *to)
{
    memset(to, 0, sizeof *to);
    if (menu_nav_closes(at)) {
        menu_hist_clear(h);
        return P_NONE;
    }
    if (menu_hist_back(h, to))
        return (enum page)to->page;
    return menu_nav_back(at);
}

/* the settings page's back goes to the page you were on (Bruce,
 * 2027-01-01: "if you went to the settings page from the dv screen it
 * goes there but if you were in the settings menu then it goes back
 * there") */
static void back_where_you_came_from(void)
{
    struct menu_hist h;
    struct menu_at from, to;

    /* MENU > DV > SETTINGS > DV Set: back to DV's SETTINGS on its row, then the DV folder, MENU, the radio */
    menu_hist_clear(&h);
    from = at_of(P_NONE, 0, 0, 0);
    menu_hist_open(&h, &from, P_MENU);
    from = at_of(P_MENU, 0, 0, 0);
    menu_hist_open(&h, &from, P_F_DV);
    from = at_of(P_F_DV, 0, 0, 0);
    menu_hist_open(&h, &from, P_DVSETS);
    from = at_of(P_DVSETS, 0, 2, 0);
    menu_hist_open(&h, &from, P_MYST);
    CHECK_EQ(exit_from(&h, P_MYST, &to), P_DVSETS);
    CHECK_EQ(to.sel, 2);
    CHECK_EQ(exit_from(&h, P_DVSETS, &to), P_F_DV);
    CHECK_EQ(exit_from(&h, P_F_DV, &to), P_MENU);
    CHECK_EQ(exit_from(&h, P_MENU, &to), P_NONE);
    CHECK_EQ(h.n, 0);
    /* MENU > SET > DV My Station: back to SET, on the row and the list's page it was left on */
    menu_hist_clear(&h);
    from = at_of(P_NONE, 0, 0, 0);
    menu_hist_open(&h, &from, P_MENU);
    from = at_of(P_MENU, 0, 0, 0);
    menu_hist_open(&h, &from, P_SET);
    from = at_of(P_SET, 0, SET_MYST, 12);
    menu_hist_open(&h, &from, P_MYST);
    CHECK_EQ(exit_from(&h, P_MYST, &to), P_SET);
    CHECK_EQ(to.sel, SET_MYST);
    CHECK_EQ(to.top, 12);
    CHECK_EQ(exit_from(&h, P_SET, &to), P_MENU);
    /* a folder's second tile page: back on it */
    menu_hist_clear(&h);
    from = at_of(P_F_DV, 1, 0, 0);
    menu_hist_open(&h, &from, P_FREEDV);
    CHECK_EQ(exit_from(&h, P_FREEDV, &to), P_F_DV);
    CHECK_EQ(to.sub, 1);
    /* an app's settings from SET (MENU > SET > App Settings > DV GW): back to App Settings on its row,
     * then SET on its own; the same settings from the DV folder's list: back there, not to SET */
    menu_hist_clear(&h);
    from = at_of(P_NONE, 0, 0, 0);
    menu_hist_open(&h, &from, P_MENU);
    from = at_of(P_MENU, 0, 0, 0);
    menu_hist_open(&h, &from, P_SET);
    from = at_of(P_SET, 0, SET_APPSET, 16);
    menu_hist_open(&h, &from, P_APPSET);
    from = at_of(P_APPSET, 0, 2, 0);
    menu_hist_open(&h, &from, P_NETVOICE);
    CHECK_EQ(exit_from(&h, P_NETVOICE, &to), P_APPSET);
    CHECK_EQ(to.sel, 2);
    CHECK_EQ(exit_from(&h, P_APPSET, &to), P_SET);
    CHECK_EQ(to.sel, SET_APPSET);
    CHECK_EQ(to.top, 16);
    CHECK_EQ(exit_from(&h, P_SET, &to), P_MENU);
    from = at_of(P_MENU, 0, 0, 0);
    menu_hist_open(&h, &from, P_F_DV);
    from = at_of(P_F_DV, 0, 0, 0);
    menu_hist_open(&h, &from, P_DVSETS);
    from = at_of(P_DVSETS, 0, 4, 4);
    menu_hist_open(&h, &from, P_HOTSPOT);
    CHECK_EQ(exit_from(&h, P_HOTSPOT, &to), P_DVSETS);
    CHECK_EQ(to.sel, 4);
    CHECK_EQ(to.top, 4);
    CHECK_EQ(exit_from(&h, P_DVSETS, &to), P_F_DV);
    /* and from its tile: the folder */
    from = at_of(P_F_DV, 0, 0, 0);
    menu_hist_open(&h, &from, P_HOTSPOT);
    CHECK_EQ(exit_from(&h, P_HOTSPOT, &to), P_F_DV);
    /* opened from the radio's screen (the SCAN key): back to the radio's screen, not to MENU */
    menu_hist_clear(&h);
    from = at_of(P_NONE, 0, 0, 0);
    menu_hist_open(&h, &from, P_SCAN);
    CHECK_EQ(h.n, 1);
    CHECK_EQ(exit_from(&h, P_SCAN, &to), P_NONE);
    /* nothing known (the console's "ui open", back from a card app): the table */
    menu_hist_clear(&h);
    CHECK_EQ(exit_from(&h, P_SCAN, &to), P_F_RADIO);
    CHECK_EQ(exit_from(&h, P_MYST, &to), P_SET);
    /* CLOCK: always the radio's screen, and what was before it forgotten */
    from = at_of(P_F_MAPS, 0, 0, 0);
    menu_hist_open(&h, &from, P_WORLD);
    CHECK_EQ(exit_from(&h, P_WORLD, &to), P_NONE);
    CHECK_EQ(h.n, 0);
    /* a page opened from itself (built again): nothing */
    from = at_of(P_DISP, 0, 0, 0);
    menu_hist_open(&h, &from, P_DISP);
    CHECK_EQ(h.n, 0);
    /* a page opened that was gone through on the way: a step back, no circle
     * (SET > Setup Wizard > My Station > the wizard again > EXIT: SET) */
    from = at_of(P_SET, 0, SET_SETUP, 16);
    menu_hist_open(&h, &from, P_SETUP);
    from = at_of(P_SETUP, 0, 0, 0);
    menu_hist_open(&h, &from, P_STATION);
    CHECK_EQ(h.n, 2);
    from = at_of(P_STATION, 0, 0, 0);
    menu_hist_open(&h, &from, P_SETUP);
    CHECK_EQ(h.n, 1);
    CHECK_EQ(exit_from(&h, P_SETUP, &to), P_SET);
    CHECK_EQ(to.sel, SET_SETUP);
    /* from the radio's screen: what was before is forgotten */
    from = at_of(P_F_DV, 0, 0, 0);
    menu_hist_open(&h, &from, P_CS);
    from = at_of(P_NONE, 0, 0, 0);
    menu_hist_open(&h, &from, P_MPAD);
    CHECK_EQ(h.n, 1);
    CHECK_EQ(exit_from(&h, P_MPAD, &to), P_NONE);
    /* a page shown that was not opened from the one before (a folder in EDIT): a step back if it was gone
     * through, else nothing changes; and the page the one open was opened from */
    menu_hist_clear(&h);
    CHECK_EQ(menu_hist_from(&h), -1);
    CHECK(menu_hist_top(&h) == 0);
    from = at_of(P_NONE, 0, 0, 0);
    menu_hist_open(&h, &from, P_MENU);
    CHECK_EQ(menu_hist_from(&h), P_NONE);
    from = at_of(P_MENU, 0, 7, 4);
    menu_hist_open(&h, &from, P_F_DV);
    CHECK_EQ(menu_hist_from(&h), P_MENU);
    /* looked at, it stays: EXIT takes it out */
    CHECK(menu_hist_top(&h) && menu_hist_top(&h)->page == P_MENU && menu_hist_top(&h)->sel == 7 &&
          menu_hist_top(&h)->top == 4);
    CHECK_EQ(h.n, 2);
    menu_hist_at(&h, P_F_CW);
    CHECK_EQ(h.n, 2);
    menu_hist_at(&h, P_MENU);
    CHECK_EQ(h.n, 1);
    CHECK_EQ(exit_from(&h, P_MENU, &to), P_NONE);
    /* more steps than it holds: the oldest forgotten, the newest kept */
    menu_hist_clear(&h);
    for (int p = P_SET; p < P_SET + MENU_HIST + 3; p++) {
        from = at_of((enum page)p, 0, p, 0);
        menu_hist_open(&h, &from, (enum page)(p + 1));
    }
    CHECK_EQ(h.n, MENU_HIST);
    CHECK_EQ(exit_from(&h, (enum page)(P_SET + MENU_HIST + 3), &to), P_SET + MENU_HIST + 2);
    CHECK_EQ(to.sel, P_SET + MENU_HIST + 2);
}

/* whatever is opened from whatever, the pages remembered are all
 * different and never the one open, and EXIT pressed again and again
 * reaches the radio's screen */
static void exit_always_ends(void)
{
    uint32_t seed = 12345;
    struct menu_hist h;
    struct menu_at from, to;
    enum page at = P_NONE;

    menu_hist_clear(&h);
    for (int step = 0; step < 20000; step++) {
        enum page next;

        seed = seed * 1664525u + 1013904223u;
        next = (enum page)(seed >> 16) % P_N;
        if (seed >> 8 & 3) {            /* three times in four: another page opened from this one */
            if (next == P_NONE || next == at)
                continue;
            from = at_of(at, 0, 0, 0);
            menu_hist_open(&h, &from, next);
            at = next;
        } else {                        /* EXIT, all the way */
            int presses = 0;

            while (at != P_NONE) {
                enum page was = at;

                at = exit_from(&h, at, &to);
                CHECK(at != was);
                CHECK(++presses <= MENU_HIST + 4);
            }
            CHECK_EQ(h.n, 0);
        }
        CHECK(h.n <= MENU_HIST);
        for (int i = 0; i < h.n; i++) {
            CHECK(h.at[i].page != at);
            CHECK(i == 0 || h.at[i].page != P_NONE);    /* the radio's screen: the first only */
            for (int k = 0; k < i; k++)
                CHECK(h.at[k].page != h.at[i].page);
        }
    }
}

static void names(void)
{
    CHECK_STR(menu_nav_name(P_NONE), "none");
    CHECK_STR(menu_nav_name(P_WORLD), "CLOCK");
    CHECK_STR(menu_nav_name(P_BT), "BLUETOOTH SET");
    CHECK_STR(menu_nav_name(P_N), "?");
    for (int p = 0; p < P_N; p++) {
        CHECK(strcmp(menu_nav_name((enum page)p), "?") != 0);
        CHECK(strchr(menu_nav_name((enum page)p), ' ') != menu_nav_name((enum page)p));
        CHECK(!strchr(menu_nav_name((enum page)p), ',') && !strchr(menu_nav_name((enum page)p), '='));  /* MENU.TXT's */
        for (int k = 0; k < p; k++)
            CHECK(strcmp(menu_nav_name((enum page)k), menu_nav_name((enum page)p)) != 0);
    }
    CHECK_STR(menu_nav_name(P_MENU), "MENU");
    /* a folder: MENU and its tile's word (CW and PACKET are pages too) */
    for (int f = 0; f < MENU_FOLDERS_N; f++) {
        char want[24] = "MENU ";

        strcat(want, tr_id(menu_folders[f].name));
        CHECK_STR(menu_nav_name((enum page)menu_folders[f].page), want);
    }
    CHECK_STR(menu_nav_name(P_CW), "CW");
    CHECK_STR(menu_nav_name(P_F_CW), "MENU CW");
    CHECK_STR(menu_nav_name(P_DVSETS), "DV SETTINGS");
    CHECK_STR(tr_id(menu_set_groups[SET_BT]), "Bluetooth Set");
    CHECK_STR(tr_id(menu_set_groups[SET_MYST]), "DV My Station");
    CHECK_STR(tr_id(menu_set_groups[SET_VOICE]), "Voice Modes");
    CHECK_STR(menu_nav_name(P_VOICE), "VOICE MODES");
    CHECK_STR(tr_id(menu_set_groups[SET_SETUP]), "Setup Wizard");
    CHECK_STR(menu_nav_name(P_SETUP), "SETUP WIZARD");
    CHECK_STR(tr_id(menu_set_groups[SET_UPDATE]), "Online Update");
    CHECK_STR(menu_nav_name(P_UPDATE), "ONLINE UPDATE");
    {
        int sub;

        CHECK_EQ(menu_nav_find("setup_wizard", &sub), P_SETUP);      /* the console's `ui open setup_wizard` */
        CHECK_EQ(menu_nav_find("online_update", &sub), P_UPDATE);    /* `ui open online_update` */
    }
    /* a mode's name in the table is its page's (a few tiles shorten it: menu_ui.c) */
    CHECK(mode_row(P_PSK) >= 0 && mode_row(P_WORLD) >= 0 && mode_row(P_POCSAG) >= 0 && mode_row(P_AIS) >= 0);
    CHECK_STR(tr_id(menu_modes[mode_row(P_PSK)].name), "PSK");
    CHECK_STR(tr_id(menu_modes[mode_row(P_WORLD)].name), "CLOCK");
    CHECK_STR(tr_id(menu_modes[mode_row(P_DMM)].name), "DMM");
    CHECK_STR(tr_id(menu_modes[mode_row(P_FD)].name), "FIELD DAY");
    CHECK_STR(tr_id(menu_modes[mode_row(P_EMG)].name), "EMERGENCY");
    CHECK_STR(tr_id(menu_modes[mode_row(P_POCSAG)].name), "POCSAG");
    CHECK_STR(tr_id(menu_modes[mode_row(P_AIS)].name), "AIS");
    CHECK_STR(tr_id(menu_modes[mode_row(P_RPTDIR)].name), "RPT DIR");
    CHECK_STR(tr_id(menu_modes[mode_row(P_VMEM)].name), "VOICE MEM");
    CHECK_STR(tr_id(menu_modes[mode_row(P_WLGW)].name), "WL GATEWAYS");
    CHECK_STR(menu_nav_name(P_DPMR), "dPMR");
    CHECK_STR(menu_nav_name(P_KEYER), "KEYER");
    CHECK_STR(menu_nav_name(P_KEYSET), "KEYER SET");
    CHECK_STR(menu_nav_name(P_JS8), "JS8");
}

/* the console's `ui open NAME`: every page by the name `ui page` gives
 * it, and by its tile's name, in any case; unknown names refused; the
 * names it lists are all ones it takes. It only names a page: what it
 * can open is what a touch can (every_page_opens' pages), and a word that
 * would send or start anything opens nothing. */
static void open_by_name(void)
{
    static const enum page touchable[] = { P_MENU, P_QUICK, P_FILTERS };
    char low[48];
    int sub, n = 0;

    for (int p = P_NONE + 1; p < P_N; p++) {
        const char *name = menu_nav_name((enum page)p);
        unsigned i;

        CHECK_EQ(menu_nav_find(name, &sub), p);
        CHECK_EQ(sub, 0);
        for (i = 0; name[i] && i < sizeof low - 1; i++)     /* in small letters, '_' for a space */
            low[i] = name[i] == ' ' ? '_' : name[i] >= 'A' && name[i] <= 'Z' ? (char)(name[i] + 32) : name[i];
        low[i] = 0;
        CHECK_EQ(menu_nav_find(low, &sub), p);
    }
    for (int i = 0; i < MENU_MODES_N; i++)      /* the modes' tiles by their (English) names */
        CHECK_EQ(menu_nav_find(tr_id(menu_modes[i].name), &sub), menu_modes[i].page);
    CHECK_EQ(menu_nav_find("KEYER", &sub), P_KEYER);    /* CW's KEYER; KEYER SET by its own name */
    CHECK_EQ(menu_nav_find("keyer set", &sub), P_KEYSET);
    CHECK_EQ(menu_nav_find("MENU", &sub), P_MENU);
    CHECK_EQ(menu_nav_find("Menu dv", &sub), P_F_DV);
    CHECK_EQ(sub, 0);
    CHECK_EQ(menu_nav_find("menu_dv_2", &sub), P_F_DV);         /* the folder's second tile page */
    CHECK_EQ(sub, 1);
    /* ... which `ui page` names so, and `ui open` takes back: every tile page of every folder has a name */
    CHECK(!strcmp(menu_nav_name_at(P_F_DV, 0), "MENU DV"));
    CHECK(!strcmp(menu_nav_name_at(P_F_DV, 1), "MENU DV 2"));
    CHECK(!strcmp(menu_nav_name_at(P_FT8, 1), "FT8"));          /* no folder: its own name, whatever the tile page */
    CHECK(!strcmp(menu_nav_name_at(P_NONE, 0), "none"));
    for (int tp = 0; tp < MENU_TP_N; tp++) {
        enum page f = menu_nav_tp_page(tp);
        int at = tp - menu_nav_tp(f), got;

        CHECK_EQ(menu_nav_find(menu_nav_name_at(f, at), &got), f);
        CHECK_EQ(got, at);
        for (int other = 0; other < tp; other++)            /* and a name of its own */
            CHECK(strcmp(menu_nav_name_at(f, at), menu_nav_name_at(menu_nav_tp_page(other),
                                                                    other - menu_nav_tp(menu_nav_tp_page(other)))));
    }
    CHECK_EQ(menu_nav_find("MENU CW", &sub), P_F_CW);           /* the folder; CW is the decoder's page */
    CHECK_EQ(menu_nav_find("CW", &sub), P_CW);
    CHECK_EQ(menu_nav_find("MENU PACKET", &sub), P_F_PACKET);
    CHECK_EQ(menu_nav_find("PACKET", &sub), P_PACKET);
    CHECK_EQ(menu_nav_find("DV GW", &sub), P_HOTSPOT);          /* the tiles' names */
    CHECK_EQ(menu_nav_find("dv_a-rply", &sub), P_REPLY);
    CHECK_EQ(menu_nav_find("WL GW", &sub), P_WLGW);
    CHECK_EQ(menu_nav_find("CLOCK", &sub), P_WORLD);
    CHECK_EQ(menu_nav_find("digital", &sub), P_F_DIGITAL);      /* as it was called before the folders */
    CHECK_EQ(sub, 0);
    CHECK_EQ(menu_nav_find("dv settings", &sub), P_DVSETS);
    /* refused: unknown, half a name, a page past the last, the pages of before the folders, a key's or an
     * action's word */
    {
        static const char *const bad[] = { "", "x", "FT", "FT8 ", " FT8", "FT88", "none", "?", "DIGITAL 0",
                                           "DIGITAL 1", "DIGITAL 7", "DIGITAL 8", "DIGITAL1", "DIGITAL x",
                                           "MENU 1", "MENU 2", "MENU 3", "MENU 4", "MENU DV 1", "MENU DV 3",
                                           "MENU RADIO 2", "MENU X", "RADIO", "DV", "LISTEN", "TOOLS", "SEND",
                                           "START", "TX", "PTT", "TRANSMIT", "TUNE", "CQ", "REPLY", "FT8 CQ",
                                           "PC TX START", "SCOPE", "CD", "VOICE", "history" };

        for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
            sub = 7;
            CHECK_EQ(menu_nav_find(bad[i], &sub), P_NONE);
            CHECK_EQ(sub, 0);
        }
        CHECK_EQ(menu_nav_find(0, &sub), P_NONE);
    }
    /* the list: each name taken, every page in it once */
    for (const char *name; (name = menu_nav_open_name(n)) != 0 && n < 400; n++) {
        enum page p = menu_nav_find(name, &sub);
        int touch = 0;

        CHECK(p != P_NONE);
        touch |= tiles_of(p) > 0 || menu_nav_is_setting(p);
        for (unsigned i = 0; i < sizeof touchable / sizeof touchable[0]; i++)
            touch |= touchable[i] == p;
        CHECK(touch);                   /* a page a touch opens too: nothing more */
        CHECK(sub >= 0 && sub < (menu_nav_tp_n(p) ? menu_nav_tp_n(p) : 1));
        for (int j = 0; j < n; j++)     /* and no name twice */
            CHECK(strcmp(menu_nav_open_name(j), name) != 0);
    }
    {   /* the pages, the tiles' other names, and a name a tile page after a folder's first */
        int more = 0;

        for (int f = 0; f < MENU_FOLDERS_N; f++)
            more += menu_folders[f].n_tp - 1;
        CHECK_EQ(n, P_N - 1 + 4 + more);
    }
    CHECK(menu_nav_open_name(-1) == 0);
}

/* SET > Function > TX Band Plan: the plan's name; a touch steps only to a
 * plan tx_guard lets the screen choose (narrower ones), in the order US,
 * Japan, UK, EU, narrowest, round from the one now; none, a note naming
 * the console word; a J radio locked. Also against tx_guard's own rules:
 * from each plan, the touch lands on a plan inside it. */
static void band_plan_row(void)
{
    static const char *const names[TXG_REGION_N] = {
        [TXG_REGION_US] = "US", [TXG_REGION_JP] = "Japan", [TXG_REGION_UK] = "UK",
        [TXG_REGION_EU] = "EU (CEPT)", [TXG_REGION_NARROW] = "Narrowest", [TXG_REGION_CA] = "Canada",
    };
    const unsigned all = (1u << TXG_REGION_N) - 1;
    const char *v, *note;
    int to;

    /* each plan's name, whatever the screen may choose */
    for (int r = 0; r < TXG_REGION_N; r++) {
        CHECK_EQ(menu_nav_region(r, 0, 0, &v, &to, &note), 0);
        CHECK_STR(v, names[r]);
        CHECK_EQ(to, -1);               /* nothing allowed: only the note */
        CHECK(note != 0 && strstr(note, "USB console") && strstr(note, "tx region us"));
        CHECK(note != 0 && strstr(note, "on the radio"));       /* the picker, for a hand (#225, #251) */
    }
    /* the next allowed one, round from the one now, never itself */
    /* a touch by hand: the owner's country, whether the radio's code is known or not */
    CHECK_EQ(menu_nav_region_first(0, 0, 0, 1), MNR_PICK);
    CHECK_EQ(menu_nav_region_first(0, 0, 1, 1), MNR_TX_FIRST);
    CHECK_EQ(menu_nav_region_first(0, 0, 0, 0), MNR_STEP);     /* the console's "ui touch" */
    CHECK_EQ(menu_nav_region_first(1, 0, 0, 1), MNR_STEP);     /* a J radio */
    CHECK_EQ(menu_nav_region_first(0, 1, 0, 1), MNR_STEP);     /* held */
    CHECK_EQ(menu_nav_region(TXG_REGION_US, 0, all, &v, &to, &note), 0);
    CHECK_EQ(to, TXG_REGION_CA);
    CHECK_EQ(menu_nav_region(TXG_REGION_CA, 0, all, &v, &to, &note), 0);
    CHECK_EQ(to, TXG_REGION_JP);
    CHECK(note == 0);
    CHECK_EQ(menu_nav_region(TXG_REGION_US, 0, MENU_REGION_MAY(TXG_REGION_EU) | MENU_REGION_MAY(TXG_REGION_NARROW),
                             &v, &to, &note), 0);
    CHECK_EQ(to, TXG_REGION_EU);
    CHECK_EQ(menu_nav_region(TXG_REGION_NARROW, 0, all, &v, &to, &note), 0);
    CHECK_EQ(to, TXG_REGION_US);        /* round: only if tx_guard allowed it */
    CHECK_EQ(menu_nav_region(TXG_REGION_EU, 0, MENU_REGION_MAY(TXG_REGION_EU), &v, &to, &note), 0);
    CHECK_EQ(to, -1);
    CHECK(note != 0);
    /* with tx_guard's answers from the screen (@local 0): every step a
     * narrowing, every plan reached from US by steps, and the last one,
     * the narrowest, offers none */
    for (int r = 0; r < TXG_REGION_N; r++) {
        unsigned may = 0;
        int steps = 0;

        tx_guard_init();
        tx_guard_set_region(r, 1);      /* the USB console, Transmit OFF */
        CHECK_EQ(tx_guard_region(), r);
        for (;;) {
            int was = tx_guard_region();

            may = 0;
            for (int k = 0; k < TXG_REGION_N; k++)
                if (!tx_guard_region_may(k, 0))
                    may |= MENU_REGION_MAY(k);
            menu_nav_region(was, 0, may, &v, &to, &note);
            if (to < 0)
                break;
            CHECK(tx_guard_plan_within(to, was));
            CHECK_EQ(tx_guard_set_region(to, 0), 0);
            CHECK(++steps < TXG_REGION_N);
        }
        CHECK_EQ(tx_guard_region(), TXG_REGION_NARROW);
    }
    tx_guard_init();
    /* a J radio: greyed, locked, never a change, whatever else is said */
    for (int r = 0; r < TXG_REGION_N; r++) {
        CHECK_EQ(menu_nav_region(r, 1, all, &v, &to, &note), 1);
        CHECK(strstr(v, "locked") != 0);
        CHECK_EQ(to, -1);
        CHECK(note != 0 && strstr(note, "locked"));
    }
}

/* the AF/RF-SQL knob on a page: turned and pushed, the radio screen's
 * (volume and the AF GAIN bar, RF GAIN / SQL), as on the main screen; a
 * page took the turn once, so the volume did not move under MENU / SET /
 * QUICK (Bruce, 2026-12-16). MAIN, MULTI and PBT stay the pages'. */
static void af_knob_is_the_radios(void)
{
    CHECK(menu_nav_radios(INPUT_DIAL, DIAL_AF));
    CHECK(menu_nav_radios(INPUT_KEY, KEY_AF_PUSH));
    CHECK(!menu_nav_radios(INPUT_DIAL, DIAL_MAIN));
    CHECK(!menu_nav_radios(INPUT_DIAL, DIAL_MULTI));
    CHECK(!menu_nav_radios(INPUT_DIAL, DIAL_PBT));
    for (int k = KEY_NONE; k < KEY_COUNT; k++)
        CHECK_EQ(menu_nav_radios(INPUT_KEY, k), k == KEY_AF_PUSH);
    CHECK(!menu_nav_radios(INPUT_TOUCH, DIAL_AF));      /* a touch's id is not a dial */
    CHECK(!menu_nav_radios(INPUT_TOUCH, KEY_AF_PUSH));
}

/* MULTI over the tiles: a tile a click, the empty places passed over,
 * the first and the last staying */
static int some_there(int slot)
{
    return slot != 12 && slot != 13 && slot != 19;
}

static int none_there(int slot)
{
    (void)slot;
    return 0;
}

static void multi_on_the_tiles(void)
{
    CHECK_EQ(menu_nav_tile_step(9, 1, 0, 20, some_there), 10);     /* on to the next page */
    CHECK_EQ(menu_nav_tile_step(10, -1, 0, 20, some_there), 9);
    CHECK_EQ(menu_nav_tile_step(11, 1, 0, 20, some_there), 14);
    CHECK_EQ(menu_nav_tile_step(14, -1, 0, 20, some_there), 11);
    CHECK_EQ(menu_nav_tile_step(10, 3, 0, 20, some_there), 15);
    CHECK_EQ(menu_nav_tile_step(18, 1, 0, 20, some_there), 18);    /* 19 is empty: the last is 18 */
    CHECK_EQ(menu_nav_tile_step(3, 400, 0, 20, some_there), 18);
    CHECK_EQ(menu_nav_tile_step(3, -400, 0, 20, some_there), 0);
    CHECK_EQ(menu_nav_tile_step(10, -1, 10, 10, some_there), 10);  /* never out of its own slots */
    CHECK_EQ(menu_nav_tile_step(9, 1, 10, 10, some_there), 10);    /* before the first: the first */
    CHECK_EQ(menu_nav_tile_step(5, 0, 0, 20, some_there), 5);
    CHECK_EQ(menu_nav_tile_step(-1, 1, 0, 20, none_there), -1);
}

int main(void)
{
    multi_on_the_tiles();
    reaches_the_radio();
    back_to_where_it_came_from();
    every_page_opens();
    folders_and_nothing_twice();
    dv_has_all_of_digital_voice();
    settings_in_set();
    app_settings_in_set();
    back_on_its_row();
    back_where_you_came_from();
    exit_always_ends();
    names();
    open_by_name();
    band_plan_row();
    af_knob_is_the_radios();
    return check_done("test_menu_nav");
}
