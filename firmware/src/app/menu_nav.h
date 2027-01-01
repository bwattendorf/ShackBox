/* The MENU pages and the way back from each (menu_nav.c): tables with no
 * LVGL in them, so the host test (tests/test_menu_nav.c) can walk them.
 *
 * MENU is one page of folders (RADIO, DV, DIGITAL, CW, PACKET, LISTEN,
 * FIELD, MAPS, TOOLS) and SET. A folder is a page of tiles, two when it
 * holds more than ten; every mode, app and tool is on one tile of one
 * folder, none twice (Bruce, 2027-01-01: "more folder like ... DV for
 * digital voice has all of the digital voice modes and apps ... less but
 * more organized menus"). SET lists every settings page; a folder with
 * settings of its own has a tile that opens them too (DV's SETTINGS, CW's
 * KEY SET).
 *
 * menu_ui.c builds the pages. EXIT and every page's return key go back to
 * the page this one was opened from (struct menu_hist: the DV folder, SET's
 * list, the radio's screen), and where nothing is known of that (the
 * console's "ui open", back from a card app) to the page this table says
 * (menu_nav_back). From any page, EXIT pressed again and again reaches the
 * radio's screen (P_NONE). */
#ifndef MENU_NAV_H
#define MENU_NAV_H

#include <stdint.h>

/* A page's number is kept from version to version (a card app built
 * earlier hands P_WLAN back by its number, apps/kit/kit_page.c): new pages
 * go at the end, and the numbers MENU's old second and third pages had are
 * two of the folders' now. */
enum page { P_NONE,
            P_MENU,                     /* MENU: its folders, and SET (MENU 1's number) */
            P_F_DV,                     /* MENU > DV: digital voice (MENU 2's number) */
            P_SET, P_QUICK, P_GPS, P_TIME, P_FUNC, P_REF, P_WLAN, P_BATT,
            P_MEM, P_SCAN, P_FT8, P_BT, P_OTHERS, P_DISP, P_METER, P_SWR, P_SD,
            P_F_DIGITAL,                /* MENU > DIGITAL: the keyboard and weak-signal modes (DIGITAL's number) */
            P_CW, P_RTTY,
            P_APRS, P_MPAD, P_LOG, P_STATION, P_TONE, P_CONN, P_AUDIO, P_REC, P_DVM, P_DVMODE, P_CS,
            P_DVMEM, P_DVSET, P_DVRPT, P_REPLY, P_DTMF, P_PIC, P_HOTSPOT, P_BBS, P_HELL, P_SSTV, P_HOME,
            P_WSPR, P_MYST, P_WORLD, P_DMM, P_PSK, P_NAVTEX, P_SAT, P_POTA, P_SCOUT, P_FOX, P_ACARS, P_CONTEST, P_EMG,
            P_POCSAG, P_AIS, P_DPMR, P_RPTDIR, P_VMEM, P_DR, P_KEYER, P_FD,
            P_KEYSET,                   /* SET > Keyer Set, MENU > CW > KEY SET: KEYER SET (upstream's keyer, 9bd89ef) */
            P_OLIVIA, P_ARDOP, P_PCTX, P_WINLINK, P_WLGW, P_APPS, P_VOICE,
            P_MORSE,                    /* MENU > CW > MORSE: the Morse trainer (speaker only, never keys) */
            P_F_RADIO,                  /* MENU > RADIO: the radio's own pages, stock's first MENU page (MENU 3's number) */
            P_WEATHER,                  /* MENU > MAPS > WEATHER: the cached forecast and space weather (no fetching) */
            P_PRESETS,                  /* MENU > RADIO > PRESETS: one-tap presets (tune and open a page; never transmit) */
            P_SETUP,                    /* SET > Setup Wizard: the first-run setup wizard (setup_ui.h; never transmits) */
            P_SYSCHK,                   /* SET > System Check: the radio's parts, a line each (sys_check_ui.h) */
            P_UPDATE,                   /* SET > Online Update: check, download, install, go back (upd_ui.h; never transmits) */
            P_JS8,                      /* MENU > DIGITAL > JS8: JS8 receive; its send TX-locked (js8_ui.h) */
            /* card apps from the start (app_tiles.h), each a tile of its folder's */
            P_CWSKIM, P_WEFAX, P_JT9, P_XARA, P_HAMCLOCK, P_FREEDV,
            P_MAP,                      /* MENU > MAPS > MAP: the offline street map app (apps/map) */
            P_PROP,                     /* MENU > MAPS > PROP: the HF propagation estimate (prop_ui.h; never transmits) */
            P_ROUTE,                    /* MENU > MAPS > ROUTE: repeaters along your route (route_ui.h; never transmits) */
            P_DXC,                      /* MENU > MAPS > DX CLUSTER: DX spots over Wi-Fi (dxc_ui.h; receive only) */
            P_CUBESAT,                  /* MENU > LISTEN > CUBESAT: 1200 bps BPSK satellite telemetry (receive only) */
            P_P25TRUNK,                 /* MENU > DV > P25 TRUNK: P25 Phase 1 trunk follower (receive only) */
            P_PACKET,                   /* MENU > PACKET > MONITOR: the packet monitor (packet_ui.h; receive only) */
            P_AWARDS,                   /* MENU > TOOLS > AWARDS: award progress from the log (apps/awards; receive only) */
            P_LOGBOOK,                  /* MENU > TOOLS > LOG: the one logbook, newest first (apps/log; receive only) */
            P_LOGSEND,                  /* MENU > TOOLS > LOG SEND: load the LoTW certificate (apps/logsend; never transmits) */
            P_MESSAGES,                 /* MENU > PACKET > MESSAGES: radiogram and ICS-213 forms (messages_ui.h; never transmits) */
            P_NETS,                     /* MENU > FIELD > NETS: the net finder (apps/nets; never transmits) */
            P_WWV,                      /* MENU > LISTEN > WWV: WWV/WWVH time signals (wwv_ui.h; receive only) */
            P_BEACONS,                  /* MENU > MAPS > BEACONS: the NCDXF/IARU HF beacon monitor (beacons_ui.h) */
            P_SELCAL,                   /* MENU > LISTEN > SELCAL: airband SELCAL alert (apps/selcal), RX only */
            P_NWRSAME,                  /* MENU > LISTEN > NWR SAME: NOAA Weather Radio alerts (apps/nwrsame, receive only) */
            P_ALE,                      /* MENU > LISTEN > ALE: 2G ALE receive (ale_app.c; receive only) */
            P_CODEPLUG,                 /* MENU > DV > CODE PLUG: CODEPLUG.BIN's zones, channels, sites, stations (cp_ui.h) */
            P_DSC,                      /* MENU > LISTEN > DSC: marine DSC receive (dsc_ui.h; receive only) */
            P_NETVOICE,                 /* MENU > DV > NET VOICE: pick a voice network/room, listen (net_voice_ui.h; no TX key) */
            P_TUNER,                    /* MENU > TOOLS > TUNER: the antenna and its tuner, tested and set up (tuner_ui.h; TUNE TX locked) */
            P_AWARDSEL,                 /* SET > Function > Awards to Flag: which awards the needed marks count (needed.h; receive only) */
            P_FILTERS,                  /* FUNCTION > FILTERS: NR, notches, CW peak, bass and treble (filter_ui.h; receive only) */
            P_TXEQ,                     /* SET > Tone Control/TBW > TX EQ: the microphone's ten bands in SSB (txeq_ui.h; keys nothing) */
            P_XVERT,                    /* SET > Function > Transverter: the card's transverters, ACCEPT, OFF (xvert_ui.h; keys nothing) */
            P_MESH,                     /* MENU > PACKET > MESHCORE: a mesh through your own LoRa board (apps/meshcore; never transmits) */
            P_HSPASS,                   /* SET > Hotspot Passwords: the networks' passwords, a server each (hsp_ui.h; links and keys nothing) */
            /* the rest of MENU's folders */
            P_F_CW, P_F_PACKET, P_F_LISTEN, P_F_FIELD, P_F_MAPS, P_F_TOOLS,
            P_DVSETS,                   /* MENU > DV > SETTINGS: digital voice's settings pages, a row each (SET has them too) */
            P_APPSET,                   /* SET > App Settings: the setup views of the pages and apps that have one, a row each */
            P_N };

/* SET's groups: stock's, in its order, then ours (menu_nav.c). Every
 * settings page is a row here, or a row of a list that is one (DV MODES'
 * modes, FUNCTION's REF Adjust): tests/test_menu_nav.c settings_in_set */
extern const uint16_t menu_set_groups[];     /* string ids: tr_id() (lang.h) */
#define MENU_SET_N 23
#define SET_TONE 0                      /* "Tone Control/TBW": its page (P_TONE, tone_ui.c) */
#define SET_FUNC 1                      /* "Function": its list (P_FUNC) */
#define SET_STATION 2                   /* "My Station": its page (P_STATION, station_ui.c) */
#define SET_DVSET 3                     /* "DV Set": its page (P_DVSET, dv_set_ui.c) */
#define SET_DVRPT 4                     /* "DV Repeater Monitor Set": its page (P_DVRPT) */
#define SET_LOG 5                       /* "QSO/RX Log": its page (P_LOG, log_ui.c) */
#define SET_CONN 6                      /* "Connectors": its page (P_CONN, conn_ui.c) */
#define SET_DISP 7                      /* "Display": its page (P_DISP, display_ui.c) */
#define SET_TIME 8                      /* "Time Set": its list (P_TIME) */
#define SET_BT 9                        /* "Bluetooth Set": its page (P_BT, bt_ui.c) */
#define SET_WLAN 10                     /* "WLAN Set": its page (P_WLAN, wifi_ui.c) */
#define SET_SD 11                       /* "SD Card": its page (P_SD, sdcard_ui.c) */
#define SET_OTHERS 12                   /* "Others": its page (P_OTHERS, others_ui.c) */
#define SET_BATT 13                     /* "Battery": its page (P_BATT, battery_ui.c) */
#define SET_DVM 14                      /* "DV Modes": its list (P_DVM), a page a mode (P_DVMODE), dPMR last (P_DPMR) */
#define SET_MYST 15                     /* "DV My Station": its list (P_MYST) */
#define SET_VOICE 16                    /* "Voice Modes": its page (P_VOICE, voice_ui.c) */
#define SET_KEYSET 17                   /* "Keyer Set": its list (P_KEYSET), CW's keyer; MENU > CW's KEY SET tile too */
#define SET_APPSET 18                   /* "App Settings": its list (P_APPSET), the setup views of pages and apps (below) */
#define SET_SETUP 19                    /* "Setup Wizard": its page (P_SETUP, setup_ui.c) */
#define SET_UPDATE 20                   /* "Online Update": its page (P_UPDATE, upd_ui.c) */
#define SET_SYSCHK 21                   /* "System Check": its page (P_SYSCHK, sys_check_ui.c) */
#define SET_HSPASS 22                   /* "Hotspot Passwords": its page (P_HSPASS, hsp_ui.c) */

/* The modes, apps and tools that are tiles of MENU's folders: each its
 * page, its name and what it is (shown when its tile is held) */
struct menu_mode {
    uint16_t name, what;                /* string ids: tr_id() (lang.h) */
    enum page page;
};
extern const struct menu_mode menu_modes[];
#define MENU_MODES_N 66

/* What a tile opens: a page (enum page: a folder's too), or one of the
 * two tiles that open none */
#define MI_NONE  0                      /* an empty place */
#define MI_SCOPE 0xC0                   /* SCOPE: closes the menu, the scope is under it */
#define MI_CD    0xC1                   /* CD: the RX history */

/* The tile pages, MENU_TILES each (5 x 2): MENU's own, then each folder's,
 * two for a folder of more than ten. A tile page's number is its place in
 * the operator's own menu too (menu_lay.h). */
#define MENU_TILES 10
enum { TP_MENU, TP_RADIO, TP_DV, TP_DV2, TP_DIGITAL, TP_CW, TP_PACKET, TP_LISTEN, TP_FIELD, TP_MAPS, TP_TOOLS,
       MENU_TP_N };
extern const uint8_t menu_tiles[MENU_TP_N][MENU_TILES];        /* each an item: MI_*, or an enum page */

/* MENU's folders, in MENU's order: each its page, its name (its tile's,
 * and its page's title) and what is in it (its tile held) */
struct menu_folder {
    uint8_t page;                       /* enum page, P_F_* */
    uint8_t tp, n_tp;                   /* its first tile page, and how many */
    uint16_t name, what;                /* string ids: tr_id() */
};
#define MENU_FOLDERS_N 9
extern const struct menu_folder menu_folders[MENU_FOLDERS_N];
/* @p's line of menu_folders, 0 if it is no folder */
const struct menu_folder *menu_nav_folder(enum page p);
/* the first tile page of MENU (P_MENU) or of folder @p, -1 if @p has none;
 * and how many it has (0 none) */
int menu_nav_tp(enum page p);
int menu_nav_tp_n(enum page p);
/* the page (P_MENU or a folder) tile page @tp is of, P_NONE none */
enum page menu_nav_tp_page(int tp);
/* the tile page with @item's tile in the built-in menu, -1 none */
int menu_nav_item_tp(int item);

/* The lists whose rows each open a page: SET (its groups), MENU > DV >
 * SETTINGS (P_DVSETS) and SET > App Settings (P_APPSET). How many rows
 * @list has (0: it is no such list), the page row @row opens (P_NONE
 * none) and the row's name: a string's number (tr_id()), or 0, and then
 * menu_nav_link_text()'s, a name that is the same in every language
 * ("AllStar"), or, that 0 too, the page's own as on its tile */
int menu_nav_links(enum page list);
enum page menu_nav_link(enum page list, int row);
uint16_t menu_nav_link_name(enum page list, int row);
const char *menu_nav_link_text(enum page list, int row);
/* A page or an app with settings in a view of its own (DV GW's SETUP, an
 * app's SETUP) is a row of SET > App Settings, and of its folder's
 * settings list where it has one (DV's): the row opens the page on that
 * view, so that every setting is found from SET (Bruce, 2027-01-01: "all
 * setting pages for any app is also a field in the settings page"). EXIT
 * there goes back to the list, as from any page (menu_hist).
 * menu_nav_link_view: the view row @row opens its page on. */
enum { MENU_VIEW_NONE,                  /* the page as its tile opens it */
       MENU_VIEW_SETUP,                 /* on its settings */
       MENU_VIEW_ALLSTAR,               /* NET VOICE: on AllStar's SETUP */
       MENU_VIEW_ECHOLINK };            /* ... on EchoLink's */
int menu_nav_link_view(enum page list, int row);
/* how many views of @p are rows of SET > App Settings (0: it has no
 * settings of its own there), and the @i-th of them */
int menu_nav_setups(enum page p);
int menu_nav_setup_view(enum page p, int i);

/* SET's group @group: the page or list it opens, P_NONE: none yet */
enum page menu_nav_set_page(int group);
/* 1: @p is a settings page: a SET group's, or one opened from a SET
 * group's page (a DV mode, REF Adjust, TX EQ ...). Its home is SET, also
 * when a folder has a tile for it. */
int menu_nav_is_setting(enum page p);
/* EXIT on page @p, and its return key, when it is not known where the
 * page was opened from (menu_hist_back): the page it goes back to (P_NONE:
 * the radio's screen). A folder's tile: the folder; a settings page: SET's
 * list. A keyboard, list or viewer over the page closes first (menu_ui.c),
 * before this. */
enum page menu_nav_back(enum page p);
/* ... and, when that is a folder, which of its pages of tiles @p's tile is
 * on (@sub, 0 the first; 0 for every other page): CODE PLUG goes back to
 * "MENU DV 2" */
enum page menu_nav_back_at(enum page p, int *sub);
/* 1: EXIT on @p is always the radio's screen, wherever it was opened from
 * (CLOCK: the world map is a home screen of its own) */
int menu_nav_closes(enum page p);
/* the row to pick on the list menu_nav_back(@p) goes to, -1: as it was */
int menu_nav_back_row(enum page p);

/* Where the pages were opened from (menu_ui.c keeps one): EXIT goes back
 * there, to the same tile page or the same row. The pages in it are all
 * different and none is the page open, so going back again and again ends
 * on the radio's screen. */
#define MENU_HIST 8
struct menu_at {
    uint8_t page;                       /* enum page; P_NONE: the radio's screen */
    uint8_t sub;                        /* a folder: its tile page shown (0 ..) */
    int16_t sel, top;                   /* a list: its choice and the first row shown */
};
struct menu_hist {
    uint8_t n;
    struct menu_at at[MENU_HIST];
};
void menu_hist_clear(struct menu_hist *h);
/* page @to is opened while @from was open (its page P_NONE: the radio's
 * screen): @from is where EXIT on @to goes back to. If @to is a page gone
 * through on the way here, that is a step back instead: it and what was
 * opened after it are forgotten. Nothing for a page opened from itself. */
void menu_hist_open(struct menu_hist *h, const struct menu_at *from, enum page to);
/* page @to is shown, not opened from the page before (EXIT's own step, a
 * folder's page in EDIT): if it was gone through on the way here, it and
 * what was opened after it are forgotten */
void menu_hist_at(struct menu_hist *h, enum page to);
/* EXIT on the page open: 1 and *@to where it was opened from (taken out),
 * 0 if that is not known (menu_nav_back then) */
int menu_hist_back(struct menu_hist *h, struct menu_at *to);
/* where the page open was opened from, not taken out; 0 if that is not
 * known */
const struct menu_at *menu_hist_top(const struct menu_hist *h);
/* the page the one open was opened from (P_NONE: the radio's screen), -1
 * not known */
int menu_hist_from(const struct menu_hist *h);

/* The console's `ui open NAME` (ui_cmd.c): the page called @name, as `ui
 * page` names it ("FT8", "MENU DV": a folder), or as its tile does ("DV
 * GW", "DV A-RPLY", "WL GW"; "DIGITAL": MENU DIGITAL; "MENU DV 2": the DV
 * folder's second tile page), case ignored, '_' for a space. P_NONE: no
 * such page. *@sub: the folder's tile page (0 ..), else 0. It only names a
 * page: opening it (menu_ui_ask) is what a touch on its tile does, and
 * nothing on it is pressed. */
enum page menu_nav_find(const char *name, int *sub);
/* the names menu_nav_find takes, @i from 0; 0 past the last */
const char *menu_nav_open_name(int i);
/* the page's name, as `ui page` says it ("SET", "CLOCK", "MENU DV"); "none": P_NONE */
const char *menu_nav_name(enum page p);
/* the same with a folder on its tile page @sub: the name menu_nav_find
 * takes for that page ("MENU DV 2"), the folder's own on its first */
const char *menu_nav_name_at(enum page p, int sub);
/* 1: an input (@type an enum input_type, @id its enum dial or enum key)
 * that is the radio screen's on every page, so menu_ui_input passes it
 * on: the AF/RF-SQL knob, turned (volume, or RF GAIN / SQL, with the level
 * bar over the page) or pushed (AF <-> RF GAIN / SQL), as on the main
 * screen. No page uses that knob itself. */
int menu_nav_radios(int type, int id);
/* MULTI turned on the tiles: the slot @by tiles after @slot (before: @by
 * below 0) of the @n slots from @first, empty places (@there gives 0)
 * passed over, the last and the first one with a tile staying */
int menu_nav_tile_step(int slot, int by, int first, int n, int (*there)(int slot));

/* SET > Function > TX Band Plan, the transmit band plan (drivers/
 * tx_guard.h TXG_REGION_*), decided here with no LVGL so the host test can
 * check it. The row shows the plan in force; a touch steps to the next
 * plan tx_guard lets the screen choose (@may, bit r: tx_guard_region_may(r,
 * 0) == 0: only narrower ones), in the order US, Japan, UK, EU, narrowest,
 * round from the one now. None: a note that wider plans are the USB
 * console's ("tx region us|uk|eu|jp"). A J radio is held to Japan's.
 *   @cur      the plan in force (tx_guard_region)
 *   @j_radio  a J radio (tx_guard_radio_jp)
 * The row's value into *@value; the plan a touch chooses (and saves) into
 * *@to, or -1 and only *@note shown (0 otherwise). Returns 1 when the row
 * is greyed (locked). */
#define MENU_REGION_MAY(r) (1u << (r))
int menu_nav_region(int cur, int j_radio, unsigned may, const char **value, int *to, const char **note);
/* What a touch on that row does first: the owner picks the country of the
 * licence (tx_guard_choose_region; the picker shows what it offers).
 *   MNR_STEP      no picker: the step above (a J radio, the region held, or
 *                 a touch that was not a hand's on the radio, @by_hand 0)
 *   MNR_TX_FIRST  Transmit is ON: a note, turn it OFF first
 *   MNR_PICK      the picker */
enum { MNR_STEP, MNR_TX_FIRST, MNR_PICK };
int menu_nav_region_first(int j_radio, int held, int tx_on, int by_hand);

#endif
