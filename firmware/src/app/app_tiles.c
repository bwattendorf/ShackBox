/* The tiles that are card apps: see app_tiles.h */
#include "app_tiles.h"
#include "lang.h"
#include "lib.h"
#include "menu_nav.h"
#include "sd_paths.h"

static const struct app_tile tiles[] = {
    { P_WLGW, SDP_APP_WLGW, STR_MENU_WLGW },
    { P_WINLINK, SDP_APP_WINLINK, STR_MENU_WINLINK },
    { P_ARDOP, SDP_APP_ARDOP, STR_MENU_ARDOP },
    { P_WEATHER, SDP_APP_WEATHER, STR_NAV_DIGI_WEATHER },
    { P_OLIVIA, SDP_APP_OLIVIA, STR_MENU_OLIVIA },
    { P_PSK, SDP_APP_PSK, STR_MENU_PSK },
    { P_RTTY, SDP_APP_RTTY, STR_MENU_RTTY },
    { P_DPMR, SDP_APP_DPMR, STR_MENU_DPMR },
    { P_AIS, SDP_APP_AIS, STR_NAV_DIGI_AIS },
    { P_POCSAG, SDP_APP_POCSAG, STR_NAV_DIGI_POCSAG },
    { P_PACKET, SDP_APP_PACKET, STR_NAV_DIGI_PACKET },
    { P_MORSE, SDP_APP_MORSE, STR_MENU_MORSE },
    { P_SSTV, SDP_APP_SSTV, STR_MENU_SSTV },
    { P_HELL, SDP_APP_HELL, STR_MENU_HELL },
    { P_SAT, SDP_APP_SAT, STR_MENU_SAT },
    { P_FOX, SDP_APP_FOX, STR_MENU_FOX },
    { P_ACARS, SDP_APP_ACARS, STR_MENU_ACARS },
    { P_NAVTEX, SDP_APP_NAVTEX, STR_MENU_NAVTEX },
    { P_DSC, SDP_APP_DSC, STR_MENU_DSC },
    { P_JS8, SDP_APP_JS8, STR_MENU_JS8 },
    { P_CWSKIM, SDP_APP_CWSKIM, STR_NAV_DIGI_CWSKIM },
    { P_WEFAX, SDP_APP_WEFAX, STR_NAV_DIGI_WEFAX },
    { P_JT9, SDP_APP_JT9, STR_NAV_DIGI_JT9 },
    { P_P25TRUNK, SDP_APP_P25TRUNK, STR_NAV_DIGI_P25TRUNK },
    { P_NWRSAME, SDP_APP_NWRSAME, STR_NAV_DIGI_NWRSAME },
    { P_ALE, SDP_APP_ALE, STR_NAV_DIGI_ALE },
    { P_XARA, SDP_APP_XARA, STR_NAV_DIGI_XARA },
    { P_HAMCLOCK, SDP_APP_HAMCLOCK, STR_NAV_DIGI_HAMCLOCK },
    { P_FREEDV, SDP_APP_FREEDV, STR_NAV_DIGI_FREEDV },
    { P_MAP, SDP_APP_MAP, STR_NAV_DIGI_MAP },
    { P_PROP, SDP_APP_PROP, STR_NAV_DIGI_PROP },
    { P_ROUTE, SDP_APP_ROUTE, STR_MENU_ROUTE },
    { P_DXC, SDP_APP_DXC, STR_NAV_DIGI_DXC },
    { P_MESH, SDP_APP_MESH, STR_NAV_DIGI_MESH },
    { P_CUBESAT, SDP_APP_CUBESAT, STR_NAV_DIGI_CUBESAT },
    { P_AWARDS, SDP_APP_AWARDS, STR_NAV_DIGI_AWARDS },
    { P_LOGBOOK, SDP_APP_LOG, STR_NAV_DIGI_LOG },
    { P_LOGSEND, SDP_APP_LOGSEND, STR_NAV_DIGI_LOGSEND },
    { P_MESSAGES, SDP_APP_MESSAGES, STR_NAV_DIGI_MESSAGES },
    { P_NETS, SDP_APP_NETS, STR_NAV_DIGI_NETS },
    { P_WWV, SDP_APP_WWV, STR_NAV_DIGI_WWV },
    { P_BEACONS, SDP_APP_BEACONS, STR_NAV_DIGI_BEACONS },
    { P_SELCAL, SDP_APP_SELCAL, STR_MENU_SELCAL },
};
_Static_assert(sizeof tiles / sizeof tiles[0] <= 64, "apps.c's set of the apps on the card is 64 bits");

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

int app_tile_of(const char *file)
{
    const struct app_tile *t;

    for (int i = 0; file && (t = app_tile_at(i)); i++)
        if (!strcmp(t->file, file))
            return i;
    return -1;
}

int app_tile_from(int page, int from)
{
    if (from == P_NONE)
        return P_NONE;                  /* opened from the radio's screen (FUNCTION's WX key): back there */
    if (from < 0 || from >= P_N || app_tile(from) || from == (int)menu_nav_back((enum page)page))
        return page;                    /* its own number: its folder, on its tile's page */
    return from;                        /* a list's row (DV MODES' dPMR), a tile moved to another page */
}

int app_tile_back_row(int page, const char *file)
{
    const struct app_tile *t = app_tile_at(app_tile_of(file));

    if (!t || page <= P_NONE || page >= P_N)
        return -1;
    for (int r = 0; r < menu_nav_links((enum page)page); r++)
        if ((int)menu_nav_link((enum page)page, r) == t->page)
            return r;
    return -1;
}

int app_tile_back(int page, int *sub)
{
    enum page back;
    int tp;

    *sub = 0;
    if (page <= P_NONE || page >= P_N)
        return P_NONE;
    if (!app_tile(page))
        return page;                    /* ShackBox's own */
    tp = menu_nav_item_tp(page);
    back = menu_nav_back((enum page)page);
    if (tp >= 0 && menu_nav_tp(back) >= 0)
        *sub = tp - menu_nav_tp(back);
    return app_tile(back) ? P_NONE : (int)back;
}
