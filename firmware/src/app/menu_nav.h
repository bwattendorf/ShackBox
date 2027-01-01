/* The MENU pages and the way back from each (menu_nav.c): a table with no
 * LVGL in it, so the host test (tests/test_menu_nav.c) can walk it.
 *
 * menu_ui.c builds the pages; where EXIT and every page's return key go
 * is decided here only, so the two cannot differ. From any page, EXIT
 * pressed again and again reaches the radio's screen (P_NONE).
 *
 * SET's groups and MENU > DIGITAL's modes are here too: which page each
 * row opens, and the way back. */
#ifndef MENU_NAV_H
#define MENU_NAV_H

#include <stdint.h>

enum page { P_NONE, P_MENU1, P_MENU2, P_SET, P_QUICK, P_GPS, P_TIME, P_FUNC, P_REF, P_WLAN, P_BATT,
            P_MEM, P_SCAN, P_FT8, P_BT, P_OTHERS, P_DISP, P_METER, P_SWR, P_SD, P_DIGI, P_CW, P_RTTY,
            P_APRS, P_MPAD, P_LOG, P_STATION, P_TONE, P_CONN, P_AUDIO, P_REC, P_DVM, P_DVMODE, P_CS,
            P_DVMEM, P_DVSET, P_DVRPT, P_REPLY, P_DTMF, P_PIC, P_HOTSPOT, P_BBS, P_HELL, P_SSTV, P_HOME,
            P_WSPR, P_MYST, P_WORLD, P_DMM, P_PSK, P_NAVTEX, P_SAT, P_POTA, P_SCOUT, P_FOX, P_ACARS, P_CONTEST, P_EMG,
            P_POCSAG, P_AIS, P_DPMR, P_RPTDIR, P_VMEM, P_DR, P_KEYER, P_FD,
            P_KEYSET,                   /* MENU > KEYER in CW: KEYER SET (upstream's keyer, 9bd89ef) */
            P_OLIVIA, P_ARDOP, P_PCTX, P_WINLINK, P_WLGW, P_APPS, P_VOICE,
            P_MORSE,                    /* MENU > DIGITAL > MORSE: the Morse trainer (speaker only, never keys) */
            P_MENU3,                    /* MENU's third page: ShackBox's most used pages, a touch each */
            P_WEATHER,                  /* MENU > DIGITAL > WEATHER: the cached forecast and space weather (no fetching) */
            P_PRESETS,                  /* MENU > DIGITAL > PRESETS: one-tap presets (tune and open a page; never transmit) */
            P_SETUP,                    /* SET > Setup Wizard: the first-run setup wizard (setup_ui.h; never transmits) */
            P_SYSCHK,                   /* SET > System Check: the radio's parts, a line each (sys_check_ui.h) */
            P_UPDATE,                   /* SET > Online Update: check, download, install, go back (upd_ui.h; never transmits) */
            P_JS8,                      /* MENU > DIGITAL > JS8: JS8 receive; its send TX-locked (js8_ui.h) */
            /* card apps from the start (app_tiles.h), each a tile of DIGITAL's */
            P_CWSKIM, P_WEFAX, P_JT9, P_XARA, P_HAMCLOCK, P_FREEDV,
            P_MAP,                      /* MENU > DIGITAL > MAP: the offline street map app (apps/map) */
            P_PROP,                     /* MENU > DIGITAL > PROP: the HF propagation estimate (prop_ui.h; never transmits) */
            P_ROUTE,                    /* MENU > DIGITAL > ROUTE: repeaters along your route (route_ui.h; never transmits) */
            P_DXC,                      /* MENU > DIGITAL > DX CLUSTER: DX spots over Wi-Fi (dxc_ui.h; receive only) */
            P_CUBESAT,                  /* MENU > DIGITAL > CUBESAT: 1200 bps BPSK satellite telemetry (receive only) */
            P_P25TRUNK,                 /* MENU > DIGITAL > P25 TRUNK: P25 Phase 1 trunk follower (receive only) */
            P_PACKET,                   /* MENU > DIGITAL > PACKET: the packet monitor (packet_ui.h; receive only) */
            P_AWARDS,                   /* MENU > DIGITAL > AWARDS: award progress from the log (apps/awards; receive only) */
            P_LOGBOOK,                  /* MENU > DIGITAL > LOG: the one logbook, newest first (apps/log; receive only) */
            P_LOGSEND,                  /* MENU > DIGITAL > LOG SEND: load the LoTW certificate (apps/logsend; never transmits) */
            P_MESSAGES,                 /* MENU > DIGITAL > MESSAGES: radiogram and ICS-213 forms (messages_ui.h; never transmits) */
            P_NETS,                     /* MENU > DIGITAL > NETS: the net finder (apps/nets; never transmits) */
            P_WWV,                      /* MENU > DIGITAL > WWV: WWV/WWVH time signals (wwv_ui.h; receive only) */
            P_BEACONS,                  /* MENU > DIGITAL > BEACONS: the NCDXF/IARU HF beacon monitor (beacons_ui.h) */
            P_SELCAL,                   /* MENU > DIGITAL > SELCAL: airband SELCAL alert (apps/selcal), RX only */
            P_NWRSAME,                  /* MENU > DIGITAL > NWR SAME: NOAA Weather Radio alerts (apps/nwrsame, receive only) */
            P_ALE,                      /* MENU > DIGITAL > ALE: 2G ALE receive (ale_app.c; receive only) */
            P_CODEPLUG,                 /* MENU > DIGITAL > CODE PLUG: CODEPLUG.BIN's zones, channels, sites, stations (cp_ui.h) */
            P_DSC,                      /* MENU > DIGITAL > DSC: marine DSC receive (dsc_ui.h; receive only) */
            P_NETVOICE,                 /* MENU > DIGITAL > NET VOICE: pick a voice network/room, listen (net_voice_ui.h; no TX key) */
            P_TUNER,                    /* MENU > DIGITAL > TUNER: an antenna tuner on a carrier (tuner_ui.h; TX locked) */
            P_AWARDSEL,                 /* SET > Function > Awards to Flag: which awards the needed marks count (needed.h; receive only) */
            P_FILTERS,                  /* FUNCTION > FILTERS: NR, notches, CW peak, bass and treble (filter_ui.h; receive only) */
            P_TXEQ,                     /* SET > Tone Control/TBW > TX EQ: the microphone's ten bands in SSB (txeq_ui.h; keys nothing) */
            P_XVERT,                    /* SET > Function > Transverter: the card's transverters, ACCEPT, OFF (xvert_ui.h; keys nothing) */
            P_MESH,                     /* MENU > DIGITAL > MESHCORE: a mesh through your own LoRa board (apps/meshcore; never transmits) */
            P_HSPASS,                   /* SET > Hotspot Passwords: the networks' passwords, a server each (hsp_ui.h; links and keys nothing) */
            P_N };

/* SET's groups: stock's, in its order, then ours (menu_nav.c) */
extern const uint16_t menu_set_groups[];     /* string ids: tr_id() (lang.h) */
#define MENU_SET_N 21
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
#define SET_SETUP 17                    /* "Setup Wizard": its page (P_SETUP, setup_ui.c) */
#define SET_UPDATE 18                   /* "Online Update": its page (P_UPDATE, upd_ui.c) */
#define SET_SYSCHK 19                   /* "System Check": its page (P_SYSCHK, sys_check_ui.c) */
#define SET_HSPASS 20                   /* "Hotspot Passwords": its page (P_HSPASS, hsp_ui.c) */

/* MENU > DIGITAL: the digital modes, each its page (P_NONE: not here yet) */
struct menu_digi {
    uint16_t name, what;                /* string ids: tr_id() (lang.h) */
    enum page page;
};
extern const struct menu_digi menu_digi_modes[];
#define MENU_DIGI_N 66

/* MENU > DIGITAL's tiles: MENU_DIGI_PAGES pages of MENU_TILES (5 x 2, as
 * MENU's), each a page of menu_digi_modes (P_NONE: an empty place), a
 * group a page; every mode on one tile (tests/test_menu_nav.c) */
#define MENU_TILES 10
#define MENU_DIGI_PAGES 7
#define MENU_DIGI_DV 5                  /* the page of the digital voice modes and apps */
extern const uint8_t menu_digi_tiles[MENU_DIGI_PAGES][MENU_TILES];     /* enum page */
extern const uint16_t menu_digi_groups[MENU_DIGI_PAGES];               /* the pages' names: tr_id() */
/* the DIGITAL tile page with @p's tile, -1 none */
int menu_nav_digi_page(enum page p);

/* SET's group @group: the page or list it opens, P_NONE: none yet */
enum page menu_nav_set_page(int group);
/* EXIT on page @p, and its return key: the page it goes back to (P_NONE:
 * the radio's screen). A keyboard, list or viewer over the page closes
 * first (menu_ui.c), before this. */
enum page menu_nav_back(enum page p);
/* EXIT on page @p opened from MENU page @from's tile (MENU 3's: straight
 * to a DIGITAL mode; MENU 1's VOICE: VOICE MEM), else P_NONE: back to
 * that MENU page, not DIGITAL */
enum page menu_nav_back_via(enum page p, enum page from);
/* the row to pick on the list menu_nav_back(@p) goes to, -1: as it was */
int menu_nav_back_row(enum page p);
/* The console's `ui open NAME` (ui_cmd.c): the page called @name, as `ui
 * page` names it, or as its tile does ("DV GW", "DV A-RPLY", "WL GW";
 * "MENU": MENU 1; "DIGITAL N": DIGITAL's tile page N), case ignored, '_'
 * for a space. P_NONE: no such page. *@digi: the DIGITAL tile page (0 ..),
 * else 0. It only names a page: opening it (menu_ui_ask) is what a touch
 * on its tile does, and nothing on it is pressed. */
enum page menu_nav_find(const char *name, int *digi);
/* the names menu_nav_find takes, @i from 0; 0 past the last */
const char *menu_nav_open_name(int i);
/* the page's name, as its title bar says ("SET", "CLOCK"); "none": P_NONE */
const char *menu_nav_name(enum page p);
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
