/* The MENU pages and the way back from each: see menu_nav.h */
#include "dials.h"
#include "input.h"
#include "keys.h"
#include "menu_nav.h"
#include "tx_guard.h"
#include "lang.h"

const uint16_t menu_set_groups[MENU_SET_N] = {
    STR_NAV_SET_TONE_CONTROL_TBW, STR_NAV_SET_FUNCTION, STR_NAV_SET_MY_STATION, STR_NAV_SET_DV_SET, STR_NAV_SET_DV_REPEATER_MONITOR_SET,
    STR_NAV_SET_QSO_RX_LOG, STR_NAV_SET_CONNECTORS, STR_NAV_SET_DISPLAY, STR_NAV_SET_TIME_SET, STR_NAV_SET_BLUETOOTH_SET, STR_NAV_SET_WLAN_SET, STR_NAV_SET_SD_CARD, STR_NAV_SET_OTHERS,
    STR_NAV_SET_BATTERY,                          /* not stock's: charging while on, what the charger measures */
    STR_NAV_SET_DV_MODES,                         /* not stock's: DMR, YSF, P25, NXDN, M17, dPMR (P_DVM) */
    /* not stock's: upstream's "My Station" (the DV modes' call sign and
     * IDs, P_MYST); stock's "My Station" above is ours (P_STATION) */
    STR_NAV_SET_DV_MY_STATION,
    STR_NAV_SET_VOICE_MODES,                      /* not stock's: SSB / AM / FM's AGC, filters, NB/NR kept (P_VOICE) */
    STR_NAV_SET_KEYER_SET,                        /* not stock's place: CW's keyer (P_KEYSET; stock has it in MENU in CW) */
    STR_NAV_SET_APP_SETTINGS,                     /* not stock's: the pages' and apps' own setup views (P_APPSET) */
    STR_NAV_SET_SETUP_WIZARD,                     /* not stock's: the first-run setup wizard again (P_SETUP) */
    STR_NAV_SET_ONLINE_UPDATE,                    /* not stock's: ShackBox's update over Wi-Fi (P_UPDATE) */
    STR_NAV_SET_SYSTEM_CHECK,                     /* not stock's: the radio's parts, a line each (P_SYSCHK) */
    STR_NAV_SET_HOTSPOT_PASS,                     /* not stock's: the DMR networks' passwords (P_HSPASS) */
};

const struct menu_mode menu_modes[MENU_MODES_N] = {
    { STR_NAV_DIGI_FT8, STR_NAV_DIGI_FT8_RECEIVE_SEND_LOCKED, P_FT8 },
    { STR_NAV_DIGI_CW, STR_NAV_DIGI_CW_DECODER, P_CW },
    { STR_NAV_DIGI_RTTY, STR_NAV_DIGI_RTTY_DECODER, P_RTTY },
    { STR_NAV_DIGI_PSK, STR_NAV_DIGI_PSK_PSK31_PSK63_RECEIVE, P_PSK },
    { STR_NAV_DIGI_WSPR, STR_NAV_DIGI_WSPR_RECEIVE_2_MIN_SLOTS, P_WSPR },
    { STR_NAV_DIGI_APRS, STR_NAV_DIGI_APRS_RECEIVE_144_390, P_APRS },
    { STR_NAV_DIGI_BBS, STR_NAV_DIGI_BBS_MONITOR_MAIL_TX_LOCKE, P_BBS },
    { STR_NAV_DIGI_HELL, STR_NAV_DIGI_HELL_FELD_HELL_RECEIVE, P_HELL },
    { STR_NAV_DIGI_SSTV, STR_NAV_DIGI_SSTV_MARTIN_RECEIVE_SEND, P_SSTV },
    { STR_NAV_DIGI_HOME, STR_NAV_DIGI_HOME_DTMF_TO_WI_FI, P_HOME },
    { STR_NAV_DIGI_CLOCK, STR_NAV_DIGI_CLOCK_WORLD_MAP_GRAY_LINE, P_WORLD },
    { STR_NAV_DIGI_DMM, STR_NAV_DIGI_DMM_MULTIMETER_VIA_WI_FI, P_DMM },
    { STR_NAV_DIGI_NAVTEX, STR_NAV_DIGI_NAVTEX_518_490_4209_5, P_NAVTEX },
    { STR_NAV_DIGI_SAT, STR_NAV_DIGI_SAT_PASSES_SKY_PLOT_DOPPL, P_SAT },
    { STR_NAV_DIGI_POTA, STR_NAV_DIGI_POTA_POTA_SOTA_LOG_SPOTS, P_POTA },
    { STR_NAV_DIGI_SCOUT, STR_NAV_DIGI_SCOUT_FT8_BAND_WATCH, P_SCOUT },
    { STR_NAV_DIGI_FOX, STR_NAV_DIGI_FOX_FOX_HUNT_STRENGTH_MAP, P_FOX },
    { STR_NAV_DIGI_ACARS, STR_NAV_DIGI_ACARS_AIRBAND_MESSAGES, P_ACARS },
    { STR_NAV_DIGI_CONTEST, STR_NAV_DIGI_CONTEST_FIELD_DAY_LOG, P_CONTEST },
    { STR_NAV_DIGI_EMERGENCY, STR_NAV_DIGI_EMERGENCY_GO_KIT, P_EMG },
    { STR_NAV_DIGI_POCSAG, STR_NAV_DIGI_POCSAG_PAGER_MESSAGES, P_POCSAG },
    { STR_NAV_DIGI_AIS, STR_NAV_DIGI_AIS_SHIPS, P_AIS },
    { STR_NAV_DIGI_RPTDIR, STR_NAV_DIGI_RPTDIR_NEARBY_FROM_YOUR_LIST, P_RPTDIR },
    { STR_NAV_DIGI_VMEM, STR_NAV_DIGI_VMEM_RX_CLIPS_ON_THE_CARD, P_VMEM },
    { STR_NAV_DIGI_DR, STR_NAV_DIGI_DR_D_STAR_FROM_TO_ROUTES, P_DR },
    { STR_NAV_DIGI_KEYER, STR_NAV_DIGI_KEYER_CW_MEMORIES, P_KEYER },
    { STR_NAV_DIGI_FIELD_DAY, STR_NAV_DIGI_FIELD_DAY_SHARED_LOG, P_FD },
    { STR_NAV_DIGI_OLIVIA, STR_NAV_DIGI_OLIVIA_RECEIVE_SEND, P_OLIVIA },
    { STR_NAV_DIGI_ARDOP, STR_NAV_DIGI_ARDOP_ARQ_SESSION, P_ARDOP },
    { STR_NAV_DIGI_PCTX, STR_NAV_DIGI_PCTX_PC_SOUND, P_PCTX },
    { STR_NAV_DIGI_WINLINK, STR_NAV_DIGI_WINLINK_MAIL, P_WINLINK },
    { STR_NAV_DIGI_WLGW, STR_NAV_DIGI_WLGW_NEAREST, P_WLGW },
    { STR_NAV_DIGI_APPS, STR_NAV_DIGI_APPS_PROGRAMS, P_APPS },
    { STR_NAV_DIGI_MORSE, STR_NAV_DIGI_MORSE_TRAINER_AND_GAME, P_MORSE },
    { STR_NAV_DIGI_PRESETS, STR_NAV_DIGI_PRESETS_ONE_TAP, P_PRESETS },
    { STR_NAV_DIGI_WEATHER, STR_NAV_DIGI_WEATHER_CACHED, P_WEATHER },
    { STR_NAV_DIGI_JS8, STR_NAV_DIGI_JS8_RECEIVE_SEND, P_JS8 },
    { STR_NAV_DIGI_CWSKIM, STR_NAV_DIGI_CWSKIM_WHAT, P_CWSKIM },
    { STR_NAV_DIGI_WEFAX, STR_NAV_DIGI_WEFAX_WHAT, P_WEFAX },
    { STR_NAV_DIGI_JT9, STR_NAV_DIGI_JT9_WHAT, P_JT9 },
    { STR_NAV_DIGI_BEACONS, STR_NAV_DIGI_BEACONS_WHAT, P_BEACONS },
    { STR_NAV_DIGI_NWRSAME, STR_NAV_DIGI_NWRSAME_WHAT, P_NWRSAME },
    { STR_NAV_DIGI_XARA, STR_NAV_DIGI_XARA_WHAT, P_XARA },
    { STR_NAV_DIGI_HAMCLOCK, STR_NAV_DIGI_HAMCLOCK_WHAT, P_HAMCLOCK },
    { STR_NAV_DIGI_FREEDV, STR_NAV_DIGI_FREEDV_WHAT, P_FREEDV },
    { STR_NAV_DIGI_MAP, STR_NAV_DIGI_MAP_WHAT, P_MAP },
    { STR_NAV_DIGI_ROUTE, STR_NAV_DIGI_ROUTE_WHAT, P_ROUTE },
    { STR_NAV_DIGI_P25TRUNK, STR_NAV_DIGI_P25TRUNK_WHAT, P_P25TRUNK },
    { STR_NAV_DIGI_PACKET, STR_NAV_DIGI_PACKET_WHAT, P_PACKET },
    { STR_NAV_DIGI_SELCAL, STR_NAV_DIGI_SELCAL_WHAT, P_SELCAL },
    { STR_NAV_DIGI_ALE, STR_NAV_DIGI_ALE_WHAT, P_ALE },
    { STR_NAV_DIGI_DSC, STR_NAV_DIGI_DSC_WHAT, P_DSC },
    { STR_DVM_DPMR, STR_DVM_DPMR_WHAT, P_DPMR },
    { STR_NAV_DIGI_PROP, STR_NAV_DIGI_PROP_WHAT, P_PROP },
    { STR_NAV_DIGI_DXC, STR_NAV_DIGI_DXC_WHAT, P_DXC },
    { STR_NAV_DIGI_CUBESAT, STR_NAV_DIGI_CUBESAT_WHAT, P_CUBESAT },
    { STR_NAV_DIGI_AWARDS, STR_NAV_DIGI_AWARDS_WHAT, P_AWARDS },
    { STR_NAV_DIGI_LOG, STR_NAV_DIGI_LOG_WHAT, P_LOGBOOK },
    { STR_NAV_DIGI_LOGSEND, STR_NAV_DIGI_LOGSEND_WHAT, P_LOGSEND },
    { STR_NAV_DIGI_MESSAGES, STR_NAV_DIGI_MESSAGES_WHAT, P_MESSAGES },
    { STR_NAV_DIGI_NETS, STR_NAV_DIGI_NETS_WHAT, P_NETS },
    { STR_NAV_DIGI_WWV, STR_NAV_DIGI_WWV_WHAT, P_WWV },
    { STR_NAV_DIGI_CODEPLUG, STR_NAV_DIGI_CODEPLUG_PICK, P_CODEPLUG },
    { STR_NAV_DIGI_NETVOICE, STR_NAV_DIGI_NETVOICE_WHAT, P_NETVOICE },
    { STR_NAV_DIGI_TUNER, STR_NAV_DIGI_TUNER_WHAT, P_TUNER },
    { STR_NAV_DIGI_MESH, STR_NAV_DIGI_MESH_WHAT, P_MESH },
};

/* MENU, and its folders' tile pages: what each thing is for, so the one
 * wanted is two touches from MENU (Bruce, 2027-01-01: folders, nothing
 * twice; 2026-12-19: the 34-row list took up to 33 steps of the MAIN dial).
 * A folder's settings tile is its last (DV's SETTINGS, CW's KEY SET), as
 * SET is MENU's. */
const uint8_t menu_tiles[MENU_TP_N][MENU_TILES] = {
    [TP_MENU] = { P_F_RADIO, P_F_DV, P_F_DIGITAL, P_F_CW, P_F_PACKET, P_F_LISTEN, P_F_FIELD, P_F_MAPS, P_F_TOOLS, P_SET },
    /* the radio's own pages: stock's first MENU page, PRESETS in SET's place */
    [TP_RADIO] = { MI_SCOPE, P_AUDIO, P_VMEM, P_METER, P_SWR, P_MEM, P_SCAN, P_MPAD, P_REC, P_PRESETS },
    /* digital voice: who and where, the networks, and its settings */
    [TP_DV] = { P_CS, MI_CD, P_DR, P_DVMEM, P_RPTDIR, P_HOTSPOT, P_NETVOICE, P_REPLY, P_PIC, P_DVSETS },
    /* ... the code plug and the voice apps */
    [TP_DV2] = { P_CODEPLUG, P_FREEDV, P_DPMR, P_P25TRUNK, P_NONE, P_NONE, P_NONE, P_NONE, P_NONE, P_NONE },
    /* the keyboard and weak-signal modes, and pictures */
    [TP_DIGITAL] = { P_FT8, P_JS8, P_JT9, P_WSPR, P_RTTY, P_PSK, P_OLIVIA, P_HELL, P_SSTV, P_WEFAX },
    /* Morse: the decoder, the memories, the skimmer, the trainer; the keyer's settings */
    [TP_CW] = { P_CW, P_KEYER, P_CWSKIM, P_MORSE, P_NONE, P_NONE, P_NONE, P_NONE, P_NONE, P_KEYSET },
    /* packet and the message links */
    [TP_PACKET] = { P_APRS, P_PACKET, P_BBS, P_MESSAGES, P_MESH, P_WINLINK, P_WLGW, P_ARDOP, P_XARA, P_PCTX },
    /* the receive-only decoders */
    [TP_LISTEN] = { P_NAVTEX, P_ACARS, P_AIS, P_POCSAG, P_DSC, P_SELCAL, P_NWRSAME, P_ALE, P_WWV, P_CUBESAT },
    /* out operating */
    [TP_FIELD] = { P_POTA, P_CONTEST, P_FD, P_EMG, P_FOX, P_SAT, P_NETS, P_NONE, P_NONE, P_NONE },
    /* where you are, the weather, and what the bands are doing */
    [TP_MAPS] = { P_WORLD, P_HAMCLOCK, P_MAP, P_ROUTE, P_GPS, P_WEATHER, P_PROP, P_DXC, P_SCOUT, P_BEACONS },
    /* the logbook and what it counts for, the programs on the card, the bench */
    [TP_TOOLS] = { P_LOGBOOK, P_LOGSEND, P_AWARDS, P_APPS, P_DMM, P_HOME, P_TUNER, P_DTMF, P_NONE, P_NONE },
};

const struct menu_folder menu_folders[MENU_FOLDERS_N] = {
    { P_F_RADIO, TP_RADIO, 1, STR_NAV_FOLDER_RADIO, STR_NAV_FOLDER_RADIO_WHAT },
    { P_F_DV, TP_DV, 2, STR_NAV_FOLDER_DV, STR_NAV_FOLDER_DV_WHAT },
    { P_F_DIGITAL, TP_DIGITAL, 1, STR_NAV_FOLDER_DIGITAL, STR_NAV_FOLDER_DIGITAL_WHAT },
    { P_F_CW, TP_CW, 1, STR_NAV_FOLDER_CW, STR_NAV_FOLDER_CW_WHAT },
    { P_F_PACKET, TP_PACKET, 1, STR_NAV_FOLDER_PACKET, STR_NAV_FOLDER_PACKET_WHAT },
    { P_F_LISTEN, TP_LISTEN, 1, STR_NAV_FOLDER_LISTEN, STR_NAV_FOLDER_LISTEN_WHAT },
    { P_F_FIELD, TP_FIELD, 1, STR_NAV_FOLDER_FIELD, STR_NAV_FOLDER_FIELD_WHAT },
    { P_F_MAPS, TP_MAPS, 1, STR_NAV_FOLDER_MAPS, STR_NAV_FOLDER_MAPS_WHAT },
    { P_F_TOOLS, TP_TOOLS, 1, STR_NAV_FOLDER_TOOLS, STR_NAV_FOLDER_TOOLS_WHAT },
};

const struct menu_folder *menu_nav_folder(enum page p)
{
    for (int i = 0; i < MENU_FOLDERS_N; i++)
        if (p != P_NONE && menu_folders[i].page == p)
            return &menu_folders[i];
    return 0;
}

int menu_nav_tp(enum page p)
{
    const struct menu_folder *f = menu_nav_folder(p);

    return p == P_MENU ? TP_MENU : f ? f->tp : -1;
}

int menu_nav_tp_n(enum page p)
{
    const struct menu_folder *f = menu_nav_folder(p);

    return p == P_MENU ? 1 : f ? f->n_tp : 0;
}

enum page menu_nav_tp_page(int tp)
{
    if (tp == TP_MENU)
        return P_MENU;
    for (int i = 0; i < MENU_FOLDERS_N; i++)
        if (tp >= menu_folders[i].tp && tp < menu_folders[i].tp + menu_folders[i].n_tp)
            return (enum page)menu_folders[i].page;
    return P_NONE;
}

int menu_nav_item_tp(int item)
{
    for (int tp = 0; tp < MENU_TP_N; tp++)
        for (int i = 0; i < MENU_TILES; i++)
            if (item != MI_NONE && menu_tiles[tp][i] == item)
                return tp;
    return -1;
}

/* SET's groups and what each opens */
static const enum page set_opens[MENU_SET_N] = {
    [SET_TONE] = P_TONE, [SET_FUNC] = P_FUNC, [SET_STATION] = P_STATION, [SET_DVSET] = P_DVSET,
    [SET_DVRPT] = P_DVRPT, [SET_LOG] = P_LOG, [SET_CONN] = P_CONN, [SET_DISP] = P_DISP,
    [SET_TIME] = P_TIME, [SET_BT] = P_BT, [SET_WLAN] = P_WLAN, [SET_SD] = P_SD, [SET_OTHERS] = P_OTHERS,
    [SET_BATT] = P_BATT, [SET_DVM] = P_DVM, [SET_MYST] = P_MYST, [SET_VOICE] = P_VOICE, [SET_KEYSET] = P_KEYSET,
    [SET_APPSET] = P_APPSET, [SET_SETUP] = P_SETUP, [SET_UPDATE] = P_UPDATE, [SET_SYSCHK] = P_SYSCHK,
    [SET_HSPASS] = P_HSPASS,
};

enum page menu_nav_set_page(int group)
{
    return group >= 0 && group < MENU_SET_N ? set_opens[group] : P_NONE;
}

struct link {
    uint8_t page, view;                 /* MENU_VIEW_* */
    uint16_t name;                      /* 0: @text, or the page's own */
    const char *text;
};

/* the settings that are a view of a page or of an app (menu_nav.h) */
#define L_DVGW     { P_HOTSPOT, MENU_VIEW_SETUP, 0, 0 }                 /* DV GW's SETUP: the networks, RF, the links */
#define L_ALLSTAR  { P_NETVOICE, MENU_VIEW_ALLSTAR, 0, "AllStar" }      /* NET VOICE's AllStar: the node, its password */
#define L_ECHOLINK { P_NETVOICE, MENU_VIEW_ECHOLINK, 0, "EchoLink" }    /* ... EchoLink: the call, the password */

/* MENU > DV > SETTINGS: digital voice's settings pages, SET's own rows,
 * then the setups of the folder's own pages */
static const struct link dv_sets[] = {
    { P_DVSET, 0, STR_NAV_SET_DV_SET, 0 }, { P_DVM, 0, STR_NAV_SET_DV_MODES, 0 },
    { P_MYST, 0, STR_NAV_SET_DV_MY_STATION, 0 }, { P_DVRPT, 0, STR_NAV_SET_DV_REPEATER_MONITOR_SET, 0 },
    L_DVGW, L_ALLSTAR, L_ECHOLINK,
};
#define DV_SETS_N (int)(sizeof dv_sets / sizeof dv_sets[0])

/* SET > App Settings: every page and app with a setup view of its own, in
 * the folders' order (DV, CW, PACKET, MAPS) */
static const struct link app_sets[] = {
    L_DVGW, L_ALLSTAR, L_ECHOLINK,
    { P_MORSE, MENU_VIEW_SETUP, 0, 0 }, /* the trainer's SET tab */
    /* (not APRS: its TX+ box switches SmartBeaconing and the digipeater on
     * for as long as the page is open, and keeps nothing) */
    { P_BBS, MENU_VIEW_SETUP, 0, 0 },   /* the BBS' and packet's limits (its SET view) */
    { P_MESH, MENU_VIEW_SETUP, 0, 0 },  /* MESHCORE's SETUP: the board's address */
    { P_WLGW, MENU_VIEW_SETUP, 0, 0 },  /* WL GW's SETUP: the Winlink key, the refresh */
    { P_DXC, MENU_VIEW_SETUP, 0, 0 },   /* DX CLUSTER's SETUP: the server */
};
#define APP_SETS_N (int)(sizeof app_sets / sizeof app_sets[0])

static const struct link *links_of(enum page list, int *n)
{
    *n = list == P_DVSETS ? DV_SETS_N : list == P_APPSET ? APP_SETS_N : 0;
    return list == P_DVSETS ? dv_sets : list == P_APPSET ? app_sets : 0;
}

int menu_nav_links(enum page list)
{
    int n;

    if (list == P_SET)
        return MENU_SET_N;
    links_of(list, &n);
    return n;
}

enum page menu_nav_link(enum page list, int row)
{
    int n;
    const struct link *l = links_of(list, &n);

    if (row < 0 || row >= menu_nav_links(list))
        return P_NONE;
    return list == P_SET ? set_opens[row] : (enum page)l[row].page;
}

uint16_t menu_nav_link_name(enum page list, int row)
{
    int n;
    const struct link *l = links_of(list, &n);

    if (row < 0 || row >= menu_nav_links(list))
        return 0;
    return list == P_SET ? menu_set_groups[row] : l[row].name;
}

const char *menu_nav_link_text(enum page list, int row)
{
    int n;
    const struct link *l = links_of(list, &n);

    return l && row >= 0 && row < n ? l[row].text : 0;
}

int menu_nav_link_view(enum page list, int row)
{
    int n;
    const struct link *l = links_of(list, &n);

    return l && row >= 0 && row < n ? l[row].view : MENU_VIEW_NONE;
}

int menu_nav_setups(enum page p)
{
    int n = 0;

    for (int i = 0; i < APP_SETS_N; i++)
        n += p != P_NONE && app_sets[i].page == p;
    return n;
}

int menu_nav_setup_view(enum page p, int i)
{
    for (int r = 0; r < APP_SETS_N; r++)
        if (p != P_NONE && app_sets[r].page == p && !i--)
            return app_sets[r].view;
    return MENU_VIEW_NONE;
}

/* the row of @list that opens @p, -1 none */
static int link_row(enum page list, enum page p)
{
    for (int i = 0; i < menu_nav_links(list); i++)
        if (p != P_NONE && menu_nav_link(list, i) == p)
            return i;
    return -1;
}

/* the pages opened from a SET group's page: each, and the page it is
 * opened from (its way back when nothing more is known) */
static const struct {
    uint8_t page, from;
} set_under[] = {
    { P_REF, P_FUNC }, { P_XVERT, P_FUNC },
    { P_AWARDSEL, P_FUNC },             /* Awards to Flag: opened from FUNCTION */
    { P_TXEQ, P_TONE }, { P_DVMODE, P_DVM },
};
#define SET_UNDER_N (int)(sizeof set_under / sizeof set_under[0])

static enum page set_under_of(enum page p)
{
    for (int i = 0; i < SET_UNDER_N; i++)
        if (p != P_NONE && set_under[i].page == p)
            return (enum page)set_under[i].from;
    return P_NONE;
}

int menu_nav_is_setting(enum page p)
{
    return link_row(P_SET, p) >= 0 || set_under_of(p) != P_NONE;
}

int menu_nav_closes(enum page p)
{
    return p == P_WORLD;                /* the world map: straight back to the radio */
}

enum page menu_nav_back(enum page p)
{
    int tp;

    if (menu_nav_closes(p))
        return P_NONE;
    if (p == P_SET || menu_nav_folder(p))
        return P_MENU;
    if (link_row(P_SET, p) >= 0)        /* a settings page: SET's list, also when a folder has its tile */
        return P_SET;
    if (set_under_of(p) != P_NONE)
        return set_under_of(p);
    if ((tp = menu_nav_item_tp(p)) >= 0)        /* a folder's tile: the folder */
        return menu_nav_tp_page(tp);
    return P_NONE;                      /* MENU, QUICK MENU, FILTERS (the FUNCTION popup's): closed */
}

enum page menu_nav_back_at(enum page p, int *sub)
{
    enum page back = menu_nav_back(p);
    int tp = menu_nav_item_tp(p), first = menu_nav_tp(back);

    *sub = tp >= 0 && first >= 0 && tp >= first ? tp - first : 0;
    return back;
}

int menu_nav_back_row(enum page p)
{
    return link_row(menu_nav_back(p), p);       /* -1: tiles, the radio, or as it was (P_REF, P_DVMODE) */
}

/* ------------------------------------------------------------ where from */

void menu_hist_clear(struct menu_hist *h)
{
    h->n = 0;
}

/* 1: @to was gone through on the way here: it, and what came after it, forgotten */
static int hist_step_back(struct menu_hist *h, enum page to)
{
    for (int i = 0; i < h->n; i++)
        if (to != P_NONE && h->at[i].page == to) {
            h->n = (uint8_t)i;
            return 1;
        }
    return 0;
}

void menu_hist_at(struct menu_hist *h, enum page to)
{
    hist_step_back(h, to);
}

const struct menu_at *menu_hist_top(const struct menu_hist *h)
{
    return h->n ? &h->at[h->n - 1] : 0;
}

int menu_hist_from(const struct menu_hist *h)
{
    return h->n ? h->at[h->n - 1].page : -1;
}

void menu_hist_open(struct menu_hist *h, const struct menu_at *from, enum page to)
{
    if (to == (enum page)from->page || hist_step_back(h, to))
        return;
    if (from->page == P_NONE)
        h->n = 0;                       /* from the radio's screen: a new start */
    if (h->n == MENU_HIST) {            /* full: the oldest goes (from there on, the table) */
        for (int i = 1; i < MENU_HIST; i++)
            h->at[i - 1] = h->at[i];
        h->n--;
    }
    h->at[h->n++] = *from;
}

int menu_hist_back(struct menu_hist *h, struct menu_at *to)
{
    if (!h->n)
        return 0;
    *to = h->at[--h->n];
    return 1;
}

int menu_nav_region(int cur, int j_radio, unsigned may, const char **value, int *to, const char **note)
{
    /* the touch's order, widest first */
    static const uint8_t order[] = { TXG_REGION_US, TXG_REGION_CA, TXG_REGION_JP, TXG_REGION_UK, TXG_REGION_EU,
                                     TXG_REGION_NARROW };
    static const enum str_id names[TXG_REGION_N] = {
        [TXG_REGION_US] = STR_NAV_REGION_US, [TXG_REGION_JP] = STR_NAV_REGION_JAPAN,
        [TXG_REGION_UK] = STR_NAV_REGION_UK, [TXG_REGION_EU] = STR_NAV_REGION_EU,
        [TXG_REGION_NARROW] = STR_NAV_REGION_NARROW, [TXG_REGION_CA] = STR_NAV_REGION_CANADA,
    };
    int n = (int)(sizeof order / sizeof order[0]), at = 0;

    *note = 0;
    *to = -1;
    if (j_radio) {
        *value = tr(STR_NAV_REGION_JAPAN_LOCKED);
        *note = tr(STR_NAV_REGION_TX_BAND_PLAN_LOCKED);
        return 1;
    }
    *value = cur >= 0 && cur < TXG_REGION_N ? tr_id(names[cur]) : "?";
    for (int i = 0; i < n; i++)
        if (order[i] == cur)
            at = i;
    for (int k = 1; k < n; k++) {
        int r = order[(at + k) % n];

        if (r != cur && (may & MENU_REGION_MAY(r))) {
            *to = r;                    /* narrowing: as tx_guard says */
            return 0;
        }
    }
    *note = tr(STR_NAV_REGION_US_FROM_THE_USB);     /* widening: the USB console's */
    return 0;
}

int menu_nav_region_first(int j_radio, int held, int tx_on, int by_hand)
{
    if (j_radio || held || !by_hand)
        return MNR_STEP;
    return tx_on ? MNR_TX_FIRST : MNR_PICK;
}

const char *menu_nav_name(enum page p)
{
    static const char *const names[P_N] = {
        [P_NONE] = "none", [P_MENU] = "MENU", [P_SET] = "SET",
        [P_QUICK] = "QUICK MENU", [P_GPS] = "GPS", [P_TIME] = "TIME SET", [P_FUNC] = "FUNCTION",
        [P_REF] = "REF ADJUST", [P_WLAN] = "WLAN SET", [P_BATT] = "BATTERY", [P_MEM] = "MEMORY",
        [P_SCAN] = "SCAN", [P_FT8] = "FT8", [P_BT] = "BLUETOOTH SET", [P_OTHERS] = "OTHERS",
        [P_DISP] = "DISPLAY", [P_METER] = "METER", [P_SWR] = "SWR", [P_SD] = "SD CARD",
        [P_CW] = "CW", [P_RTTY] = "RTTY", [P_APRS] = "APRS", [P_MPAD] = "MPAD",
        [P_LOG] = "QSO/RX LOG", [P_STATION] = "MY STATION", [P_TONE] = "TONE CONTROL/TBW",
        [P_CONN] = "CONNECTORS", [P_AUDIO] = "AUDIO", [P_REC] = "RECORD", [P_DVM] = "DV MODES",
        [P_DVMODE] = "DV MODE", [P_CS] = "CS", [P_DVMEM] = "DV MEMORY", [P_DVSET] = "DV SET",
        [P_DVRPT] = "DV REPEATER MONITOR", [P_REPLY] = "DV AUTO REPLY", [P_DTMF] = "DTMF",
        [P_PIC] = "PICTURE", [P_HOTSPOT] = "HOTSPOT", [P_BBS] = "BBS", [P_HELL] = "HELL",
        [P_SSTV] = "SSTV", [P_HOME] = "HOME", [P_WSPR] = "WSPR", [P_MYST] = "DV MY STATION",
        [P_WORLD] = "CLOCK", [P_DMM] = "DMM", [P_PSK] = "PSK", [P_NAVTEX] = "NAVTEX", [P_SAT] = "SAT", [P_POTA] = "POTA", [P_SCOUT] = "SCOUT",
        [P_FOX] = "FOX", [P_ACARS] = "ACARS", [P_CONTEST] = "CONTEST", [P_EMG] = "EMERGENCY",
        [P_POCSAG] = "POCSAG", [P_AIS] = "AIS", [P_DPMR] = "dPMR", [P_RPTDIR] = "RPT DIR",
        [P_VMEM] = "VOICE MEM", [P_DR] = "DR", [P_KEYER] = "KEYER",
        [P_FD] = "FIELD DAY", [P_KEYSET] = "KEYER SET", [P_OLIVIA] = "OLIVIA", [P_ARDOP] = "ARDOP", [P_PCTX] = "PC TX",
        [P_WINLINK] = "WINLINK", [P_WLGW] = "WL GATEWAYS", [P_APPS] = "APPS", [P_VOICE] = "VOICE MODES",
        [P_MORSE] = "MORSE",
        /* the folders: "MENU" and the tile's word, for CW and PACKET are pages too */
        [P_F_RADIO] = "MENU RADIO", [P_F_DV] = "MENU DV", [P_F_DIGITAL] = "MENU DIGITAL", [P_F_CW] = "MENU CW",
        [P_F_PACKET] = "MENU PACKET", [P_F_LISTEN] = "MENU LISTEN", [P_F_FIELD] = "MENU FIELD",
        [P_F_MAPS] = "MENU MAPS", [P_F_TOOLS] = "MENU TOOLS",
        [P_DVSETS] = "DV SETTINGS",
        [P_APPSET] = "APP SETTINGS",
        [P_PRESETS] = "PRESETS",
        [P_WEATHER] = "WEATHER",
        [P_SETUP] = "SETUP WIZARD",
        [P_UPDATE] = "ONLINE UPDATE", [P_SYSCHK] = "SYSTEM CHECK",
        [P_JS8] = "JS8",
        [P_CODEPLUG] = "CODE PLUG",
        [P_CWSKIM] = "CW SKIM", [P_WEFAX] = "WEFAX", [P_JT9] = "JT9", [P_XARA] = "XARA",
        [P_HAMCLOCK] = "HAMCLOCK", [P_FREEDV] = "FREEDV", [P_MAP] = "MAP",
        [P_PROP] = "PROP",
        [P_ROUTE] = "ROUTE",
        [P_DXC] = "DX CLUSTER", [P_MESH] = "MESHCORE",
        [P_CUBESAT] = "CUBESAT",
        [P_P25TRUNK] = "P25 TRUNK",
        [P_PACKET] = "PACKET",
        [P_AWARDS] = "AWARDS",
        [P_LOGBOOK] = "LOG",
        [P_LOGSEND] = "LOG SEND",
        [P_MESSAGES] = "MESSAGES",
        [P_NETS] = "NETS",
        [P_WWV] = "WWV",
        [P_BEACONS] = "BEACONS",
        [P_SELCAL] = "SELCAL",
        [P_NWRSAME] = "NWR SAME",
        [P_ALE] = "ALE",
        [P_DSC] = "DSC",
        [P_NETVOICE] = "NET VOICE",
        [P_TUNER] = "TUNER",
        [P_AWARDSEL] = "AWARDS FLAG",
        [P_FILTERS] = "FILTERS", [P_TXEQ] = "TX EQ", [P_XVERT] = "TRANSVERTER",
        [P_HSPASS] = "HOTSPOT PASSWORDS",
    };

    return (unsigned)p < P_N && names[p] ? names[p] : "?";
}

/* `ui open`'s names besides menu_nav_name's: tiles that say it another way,
 * DIGITAL as it was called before it was a folder */
static const struct {
    const char *name;
    enum page page;
} open_alias[] = {
    { "DV A-RPLY", P_REPLY }, { "DV GW", P_HOTSPOT }, { "WL GW", P_WLGW }, { "DIGITAL", P_F_DIGITAL },
};
#define OPEN_ALIAS_N (int)(sizeof open_alias / sizeof open_alias[0])
/* a folder's tile pages after its first: the folder's name and the page's number */
static const struct {
    const char *name;
    enum page page;
    uint8_t sub;
} open_sub[] = {
    { "MENU DV 2", P_F_DV, 1 },
};
#define OPEN_SUB_N (int)(sizeof open_sub / sizeof open_sub[0])

/* @typed is @name, case ignored, '_' for a space */
static int same_page_name(const char *typed, const char *name)
{
    for (; *typed && *name; typed++, name++) {
        char a = *typed == '_' ? ' ' : *typed, b = *name;

        if (a >= 'a' && a <= 'z')
            a = (char)(a - 32);
        if (b >= 'a' && b <= 'z')
            b = (char)(b - 32);
        if (a != b)
            return 0;
    }
    return !*typed && !*name;
}

enum page menu_nav_find(const char *name, int *sub)
{
    *sub = 0;
    if (!name)
        return P_NONE;
    for (int p = P_NONE + 1; p < P_N; p++)
        if (same_page_name(name, menu_nav_name((enum page)p)))
            return (enum page)p;
    for (int i = 0; i < OPEN_ALIAS_N; i++)
        if (same_page_name(name, open_alias[i].name))
            return open_alias[i].page;
    for (int i = 0; i < OPEN_SUB_N; i++)
        if (same_page_name(name, open_sub[i].name)) {
            *sub = open_sub[i].sub;
            return open_sub[i].page;
        }
    return P_NONE;
}

const char *menu_nav_name_at(enum page p, int sub)
{
    for (int i = 0; i < OPEN_SUB_N && sub > 0; i++)
        if (open_sub[i].page == p && open_sub[i].sub == sub)
            return open_sub[i].name;
    return menu_nav_name(p);
}

const char *menu_nav_open_name(int i)
{
    if (i < 0)
        return 0;
    if (i < P_N - 1)
        return menu_nav_name((enum page)(i + 1));
    i -= P_N - 1;
    if (i < OPEN_ALIAS_N)
        return open_alias[i].name;
    i -= OPEN_ALIAS_N;
    return i < OPEN_SUB_N ? open_sub[i].name : 0;
}

int menu_nav_radios(int type, int id)
{
    return (type == INPUT_DIAL && id == DIAL_AF) || (type == INPUT_KEY && id == KEY_AF_PUSH);
}

int menu_nav_tile_step(int slot, int by, int first, int n, int (*there)(int slot))
{
    int way = by < 0 ? -1 : 1;

    for (; by; by -= way) {
        int to = slot + way;

        while (to >= first && to < first + n && !there(to))
            to += way;
        if (to < first || to >= first + n)
            break;
        slot = to;
    }
    return slot;
}
