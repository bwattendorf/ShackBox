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
    static const int menus[] = { P_NONE, P_MENU1, P_MENU2, P_MENU3 };
    const struct app_tile *t;
    int n = 0, digi;

    for (; (t = app_tile_at(n)); n++) {
        CHECK(t->page > P_NONE && t->page < P_N);
        CHECK(app_tile(t->page) == t);                  /* once */
        CHECK(menu_nav_name((enum page)t->page) != 0);  /* a preset and "ui open" find it */
        CHECK(app_image_name_ok(t->file));
        CHECK(lang_str(t->title)[0] != 0);
        CHECK(app_tile(menu_nav_back((enum page)t->page)) == 0);
        CHECK_EQ(app_tile_of(t->file), n);
        CHECK(menu_nav_digi_page((enum page)t->page) >= 0);     /* a tile in a section */
        for (unsigned v = 0; v < sizeof menus / sizeof menus[0]; v++) {
            int from = app_tile_from(t->page, menus[v]);
            int back = app_tile_back(from, &digi);
            int want = menu_nav_back_via((enum page)t->page, (enum page)menus[v]);

            CHECK(from >= P_NONE && from < P_N && from < 256);  /* the hand-over's byte */
            CHECK_EQ(back, want);
            CHECK(app_tile(back) == 0);         /* never started again by itself */
            if (back == P_DIGI)
                CHECK_EQ(digi, menu_nav_digi_page((enum page)t->page));
        }
    }
    CHECK(n > 0);
    CHECK(app_tile_of(SDP_APP_FREEDV) >= 0);
    CHECK_EQ(menu_nav_digi_page(P_FREEDV), MENU_DIGI_DV);       /* the voice apps: under DV */
    CHECK_EQ(app_tile_back(P_FREEDV, &digi), P_DIGI);
    CHECK_EQ(digi, MENU_DIGI_DV);
    CHECK_EQ(menu_nav_digi_page(P_DPMR), MENU_DIGI_DV);
    CHECK_EQ(app_tile_back(app_tile_from(P_DPMR, P_DVM), &digi), P_DVM);    /* from SET > DV MODES: there again */
    CHECK_EQ(app_tile_of("MYAPP.BIN"), -1);
    CHECK_EQ(app_tile_of(0), -1);
    CHECK(app_tile_at(-1) == 0);
    CHECK(app_tile(P_NONE) == 0);
    CHECK(app_tile(P_DIGI) == 0);
    CHECK_EQ(app_tile_back(P_APPS, &digi), P_APPS);     /* START on APPS: APPS again */
    CHECK_EQ(app_tile_back(P_NONE, &digi), P_NONE);
    CHECK_EQ(app_tile_back(-1, &digi), P_NONE);
    CHECK_EQ(app_tile_back(P_N, &digi), P_NONE);
    CHECK_EQ(app_tile_back(255, &digi), P_NONE);
    return check_done("app_tiles");
}
