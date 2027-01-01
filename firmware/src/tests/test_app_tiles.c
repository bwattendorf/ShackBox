/* The tiles that are card apps (app/app_tiles.c): each a page of MENU's
 * with an app's file name, once; EXIT comes back to where the tile is, and
 * never to a page that would start the app again. */
#include "host.h"
#include "app_image.h"
#include "lib.h"
#include "lang.h"
#include "menu_nav.h"
#include "../app/app_tiles.c"

const char *check_head(const uint8_t *file, uint32_t size, uint32_t limit) { return "not here"; }

int main(void)
{
    static const int froms[] = { -1, P_NONE, P_MENU, P_F_DV, P_F_DIGITAL, P_F_TOOLS, P_DVM, P_APPS, P_JS8, P_N, 999 };
    const struct app_tile *t;
    int n = 0, sub;

    for (; (t = app_tile_at(n)); n++) {
        enum page folder = menu_nav_back((enum page)t->page);

        CHECK(t->page > P_NONE && t->page < P_N);
        CHECK(app_tile(t->page) == t);                  /* once */
        CHECK(menu_nav_name((enum page)t->page) != 0);  /* a preset and "ui open" find it */
        CHECK(app_image_name_ok(t->file));
        CHECK(lang_str(t->title)[0] != 0);
        CHECK(app_tile(folder) == 0);
        CHECK_EQ(app_tile_of(t->file), n);
        CHECK(menu_nav_folder(folder) != 0);            /* a tile in a section: one of MENU's folders */
        CHECK(menu_nav_item_tp(t->page) > TP_MENU);
        for (unsigned v = 0; v < sizeof froms / sizeof froms[0]; v++) {
            int from = app_tile_from(t->page, froms[v]);
            int back = app_tile_back(from, &sub);

            CHECK(from >= P_NONE && from < P_N && from < 256);  /* the hand-over's byte */
            CHECK(app_tile(back) == 0);         /* never started again by itself */
            if (froms[v] == P_NONE) {
                CHECK_EQ(back, P_NONE);         /* from the radio's screen: there again */
            } else if (froms[v] < 0 || froms[v] >= P_N || app_tile(froms[v]) || froms[v] == (int)folder) {
                CHECK_EQ(back, folder);         /* not known, or its own folder: its tile's page */
                CHECK_EQ(sub, menu_nav_item_tp(t->page) - menu_nav_tp(folder));
            } else {
                CHECK_EQ(back, froms[v]);       /* wherever else it was opened from */
                CHECK_EQ(sub, 0);
            }
        }
    }
    CHECK(n > 0);
    CHECK(app_tile_of(SDP_APP_FREEDV) >= 0);
    CHECK_EQ(menu_nav_back(P_FREEDV), P_F_DV);          /* the voice apps: under DV */
    CHECK_EQ(app_tile_back(P_FREEDV, &sub), P_F_DV);
    CHECK_EQ(sub, 1);                                   /* on the DV folder's second page */
    CHECK_EQ(menu_nav_back(P_DPMR), P_F_DV);
    CHECK_EQ(app_tile_back(app_tile_from(P_DPMR, P_DVM), &sub), P_DVM);     /* from SET > DV MODES: there again */
    CHECK_EQ(app_tile_back(app_tile_from(P_JS8, P_F_DIGITAL), &sub), P_F_DIGITAL);
    CHECK_EQ(sub, 0);
    CHECK_EQ(app_tile_back(app_tile_from(P_JS8, P_MENU), &sub), P_MENU);    /* its tile moved onto MENU: there */
    CHECK_EQ(app_tile_back(app_tile_from(P_WEATHER, P_NONE), &sub), P_NONE);        /* FUNCTION's WX key: the radio */
    CHECK_EQ(app_tile_of("MYAPP.BIN"), -1);
    CHECK_EQ(app_tile_of(0), -1);
    CHECK(app_tile_at(-1) == 0);
    CHECK(app_tile(P_NONE) == 0);
    CHECK(app_tile(P_F_DIGITAL) == 0);
    CHECK_EQ(app_tile_back(P_APPS, &sub), P_APPS);     /* START on APPS: APPS again */
    CHECK_EQ(app_tile_back(P_NONE, &sub), P_NONE);
    CHECK_EQ(app_tile_back(-1, &sub), P_NONE);
    CHECK_EQ(app_tile_back(P_N, &sub), P_NONE);
    CHECK_EQ(app_tile_back(255, &sub), P_NONE);
    return check_done("app_tiles");
}
