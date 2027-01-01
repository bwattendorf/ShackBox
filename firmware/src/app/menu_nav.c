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
    STR_NAV_SET_SETUP_WIZARD,                     /* not stock's: the first-run setup wizard again (P_SETUP) */
    STR_NAV_SET_ONLINE_UPDATE,                    /* not stock's: ShackBox's update over Wi-Fi (P_UPDATE) */
    STR_NAV_SET_SYSTEM_CHECK,                     /* not stock's: the radio's parts, a line each (P_SYSCHK) */
    STR_NAV_SET_HOTSPOT_PASS,                     /* not stock's: the DMR networks' passwords (P_HSPASS) */
};

const struct menu_digi menu_digi_modes[MENU_DIGI_N] = {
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

/* DIGITAL's tile pages: what each mode is for, so the one wanted is a
 * touch or two away (Bruce, 2026-12-19: the 34-row list took up to 33
 * steps of the MAIN dial) */
const uint8_t menu_digi_tiles[MENU_DIGI_PAGES][MENU_TILES] = {
    /* the decoders: receive (and the keyboard modes' TX lines, locked) */
    { P_FT8, P_CW, P_RTTY, P_PSK, P_OLIVIA, P_WSPR, P_HELL, P_SSTV, P_NAVTEX, P_ACARS },
    /* data and packet links */
    { P_APRS, P_AIS, P_POCSAG, P_BBS, P_ARDOP, P_WINLINK, P_WLGW, P_PCTX, P_XARA, P_HOME },
    /* maps, the sky and logs out in the field */
    { P_WORLD, P_SAT, P_POTA, P_SCOUT, P_FOX, P_HAMCLOCK, P_CONTEST, P_FD, P_EMG, P_WEATHER },
    /* the operator's tools */
    { P_KEYER, P_MORSE, P_VMEM, P_DMM, P_APPS, P_PRESETS, P_WWV, P_CODEPLUG, P_TUNER, P_MESH },
    /* more decoders: the card apps' */
    { P_JS8, P_JT9, P_CWSKIM, P_WEFAX, P_CUBESAT, P_PACKET, P_DSC, P_SELCAL, P_NWRSAME, P_ALE },
    /* MENU_DIGI_DV: digital voice, and the repeaters it is heard on */
    { P_FREEDV, P_DPMR, P_NETVOICE, P_DR, P_RPTDIR, P_P25TRUNK, P_NONE, P_NONE, P_NONE, P_NONE },
    /* where to go, what is on, and what it counts for */
    { P_MAP, P_ROUTE, P_PROP, P_DXC, P_AWARDS, P_LOGBOOK, P_LOGSEND, P_MESSAGES, P_NETS, P_BEACONS },
};
const uint16_t menu_digi_groups[MENU_DIGI_PAGES] = {
    STR_NAV_DIGI_GROUP_DECODERS, STR_NAV_DIGI_GROUP_DATA, STR_NAV_DIGI_GROUP_FIELD, STR_NAV_DIGI_GROUP_TOOLS,
    STR_NAV_DIGI_GROUP_MORE, STR_NAV_DIGI_GROUP_DV, STR_NAV_DIGI_GROUP_PLAN,
};

int menu_nav_digi_page(enum page p)
{
    for (int g = 0; g < MENU_DIGI_PAGES; g++)
        for (int i = 0; i < MENU_TILES; i++)
            if (p != P_NONE && menu_digi_tiles[g][i] == p)
                return g;
    return -1;
}

/* SET's groups and what each opens */
static const enum page set_opens[MENU_SET_N] = {
    [SET_TONE] = P_TONE, [SET_FUNC] = P_FUNC, [SET_STATION] = P_STATION, [SET_DVSET] = P_DVSET,
    [SET_DVRPT] = P_DVRPT, [SET_LOG] = P_LOG, [SET_CONN] = P_CONN, [SET_DISP] = P_DISP,
    [SET_TIME] = P_TIME, [SET_BT] = P_BT, [SET_WLAN] = P_WLAN, [SET_SD] = P_SD, [SET_OTHERS] = P_OTHERS,
    [SET_BATT] = P_BATT, [SET_DVM] = P_DVM, [SET_MYST] = P_MYST, [SET_VOICE] = P_VOICE,
    [SET_SETUP] = P_SETUP, [SET_UPDATE] = P_UPDATE, [SET_SYSCHK] = P_SYSCHK, [SET_HSPASS] = P_HSPASS,
};

enum page menu_nav_set_page(int group)
{
    return group >= 0 && group < MENU_SET_N ? set_opens[group] : P_NONE;
}

/* the SET group opening @p, -1 none */
static int set_group_of(enum page p)
{
    for (int i = 0; i < MENU_SET_N; i++)
        if (p != P_NONE && set_opens[i] == p)
            return i;
    return -1;
}

static int digi_row_of(enum page p)
{
    for (int i = 0; i < MENU_DIGI_N; i++)
        if (p != P_NONE && menu_digi_modes[i].page == p)
            return i;
    return -1;
}

enum page menu_nav_back(enum page p)
{
    if (p == P_WORLD)                   /* the world map: straight back to the radio */
        return P_NONE;
    if (set_group_of(p) >= 0)
        return P_SET;
    if (digi_row_of(p) >= 0)
        return P_DIGI;
    switch (p) {
    case P_SET:
    case P_MEM: case P_SCAN: case P_METER: case P_SWR: case P_MPAD: case P_AUDIO: case P_REC:
    case P_KEYSET:                      /* KEYER SET: MENU 1's VOICE tile in CW (upstream's) */
        return P_MENU1;
    case P_DIGI:
    case P_GPS: case P_CS: case P_DVMEM: case P_REPLY: case P_DTMF: case P_PIC: case P_HOTSPOT:
        return P_MENU2;
    case P_REF:
    case P_XVERT:
    case P_AWARDSEL:                    /* Awards to Flag: opened from FUNCTION */
        return P_FUNC;
    case P_TXEQ:
        return P_TONE;
    case P_DVMODE:
        return P_DVM;
    default:                            /* MENU's two pages, QUICK MENU: closed */
        return P_NONE;
    }
}

enum page menu_nav_back_via(enum page p, enum page from)
{
    enum page to = menu_nav_back(p);

    if (p == P_DPMR && from == P_DVM)
        return P_DVM;                   /* DV MODES's last row opens it too */
    return (from == P_MENU1 || from == P_MENU2 || from == P_MENU3) && to == P_DIGI ? from : to;
}

int menu_nav_back_row(enum page p)
{
    enum page to = menu_nav_back(p);

    if (to == P_SET)
        return set_group_of(p);
    if (to == P_DIGI)
        return digi_row_of(p);
    return -1;                          /* MENU's tiles, the radio, or as it was (P_REF, P_DVMODE) */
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
        [P_NONE] = "none", [P_MENU1] = "MENU 1", [P_MENU2] = "MENU 2", [P_SET] = "SET",
        [P_QUICK] = "QUICK MENU", [P_GPS] = "GPS", [P_TIME] = "TIME SET", [P_FUNC] = "FUNCTION",
        [P_REF] = "REF ADJUST", [P_WLAN] = "WLAN SET", [P_BATT] = "BATTERY", [P_MEM] = "MEMORY",
        [P_SCAN] = "SCAN", [P_FT8] = "FT8", [P_BT] = "BLUETOOTH SET", [P_OTHERS] = "OTHERS",
        [P_DISP] = "DISPLAY", [P_METER] = "METER", [P_SWR] = "SWR", [P_SD] = "SD CARD",
        [P_DIGI] = "DIGITAL", [P_CW] = "CW", [P_RTTY] = "RTTY", [P_APRS] = "APRS", [P_MPAD] = "MPAD",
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
        [P_MENU3] = "MENU 3",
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

/* `ui open`'s names besides menu_nav_name's: MENU 2's and DIGITAL's tiles
 * that say it another way */
static const struct {
    const char *name;
    enum page page;
} open_alias[] = {
    { "MENU", P_MENU1 }, { "DV A-RPLY", P_REPLY }, { "DV GW", P_HOTSPOT }, { "WL GW", P_WLGW },
};
#define OPEN_ALIAS_N (int)(sizeof open_alias / sizeof open_alias[0])
static const char *const digi_page_names[MENU_DIGI_PAGES] = { "DIGITAL 1", "DIGITAL 2", "DIGITAL 3", "DIGITAL 4",
                                                             "DIGITAL 5", "DIGITAL 6", "DIGITAL 7" };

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

enum page menu_nav_find(const char *name, int *digi)
{
    *digi = 0;
    if (!name)
        return P_NONE;
    for (int p = P_NONE + 1; p < P_N; p++)
        if (same_page_name(name, menu_nav_name((enum page)p)))
            return (enum page)p;
    for (int i = 0; i < OPEN_ALIAS_N; i++)
        if (same_page_name(name, open_alias[i].name))
            return open_alias[i].page;
    for (int g = 0; g < MENU_DIGI_PAGES; g++)
        if (same_page_name(name, digi_page_names[g])) {
            *digi = g;
            return P_DIGI;
        }
    return P_NONE;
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
    return i < MENU_DIGI_PAGES ? digi_page_names[i] : 0;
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
