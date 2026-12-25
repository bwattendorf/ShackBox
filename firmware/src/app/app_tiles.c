/* The tiles that are card apps: see app_tiles.h */
#include "app_tiles.h"
#include "lang.h"
#include "lib.h"
#include "menu_nav.h"
#include "sd_paths.h"

static const struct app_tile tiles[] = {
    { P_SAT, SDP_APP_SAT, STR_MENU_SAT, 0 },
    { P_FOX, SDP_APP_FOX, STR_MENU_FOX, 0 },
    { P_ACARS, SDP_APP_ACARS, STR_MENU_ACARS, 0 },
    { P_NAVTEX, SDP_APP_NAVTEX, STR_MENU_NAVTEX, 0 },
    { P_JS8, SDP_APP_JS8, STR_MENU_JS8, STR_JS8_GO_ABOUT },
};

const struct app_tile *app_tile_at(int i)
{
    return i >= 0 && i < (int)(sizeof tiles / sizeof tiles[0]) ? &tiles[i] : 0;
}

const struct app_tile *app_tile(int page)
{
    const struct app_tile *t;

    for (int i = 0; (t = app_tile_at(i)); i++)
        if (t->page == page)
            return t;
    return 0;
}

int app_tile_own(const char *file)
{
    const struct app_tile *t;

    for (int i = 0; (t = app_tile_at(i)); i++)
        if (!t->about && !strcmp(t->file, file))
            return 1;
    return 0;
}

int app_tile_from(int page, int via)
{
    enum page back = menu_nav_back_via((enum page)page, (enum page)via);

    return back == P_DIGI ? page : (int)back;   /* its own number: which tile of DIGITAL's */
}

int app_tile_back(int page, int *digi)
{
    const struct app_tile *t = app_tile(page);

    *digi = 0;
    if (page <= P_NONE || page >= P_N)
        return P_NONE;
    if (!t || t->about)
        return page;                    /* ShackBox's own, or one that waits for START */
    page = menu_nav_back((enum page)page);
    if (page == P_DIGI && menu_nav_digi_page((enum page)t->page) >= 0)
        *digi = menu_nav_digi_page((enum page)t->page);
    return app_tile(page) ? P_NONE : page;
}
