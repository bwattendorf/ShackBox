/* menu_nav.c: every page has a way back, and EXIT pressed again and again
 * reaches the radio's screen */
#include <string.h>
#include "host.h"
#include "../app/menu_nav.c"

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

/* where each kind of page goes back to */
static void back_to_where_it_came_from(void)
{
    CHECK_EQ(menu_nav_back(P_MENU1), P_NONE);
    CHECK_EQ(menu_nav_back(P_MENU2), P_NONE);
    CHECK_EQ(menu_nav_back(P_MENU3), P_NONE);
    CHECK_EQ(menu_nav_back(P_QUICK), P_NONE);
    CHECK_EQ(menu_nav_back(P_SET), P_MENU1);
    CHECK_EQ(menu_nav_back(P_DIGI), P_MENU2);
    /* every SET group's page or list: back to SET */
    for (int g = 0; g < MENU_SET_N; g++) {
        enum page p = menu_nav_set_page(g);

        CHECK(p != P_NONE);             /* every group opens something now */
        CHECK_EQ(menu_nav_back(p), P_SET);
    }
    CHECK_EQ(menu_nav_set_page(-1), P_NONE);
    CHECK_EQ(menu_nav_set_page(MENU_SET_N), P_NONE);
    /* MENU > DIGITAL's modes: back to the list; CLOCK straight to the radio */
    for (int i = 0; i < MENU_DIGI_N; i++) {
        enum page p = menu_digi_modes[i].page;

        CHECK(p != P_NONE);
        CHECK_EQ(menu_nav_back(p), p == P_WORLD ? P_NONE : P_DIGI);
    }
    CHECK_EQ(menu_nav_back(P_DMM), P_DIGI);
    CHECK_EQ(menu_nav_back(P_SAT), P_DIGI);
    CHECK_EQ(menu_nav_back(P_POTA), P_DIGI);
    CHECK_EQ(menu_nav_back(P_SCOUT), P_DIGI);
    CHECK_EQ(menu_nav_back(P_FOX), P_DIGI);
    CHECK_EQ(menu_nav_back(P_EMG), P_DIGI);
    CHECK_EQ(menu_nav_back(P_REF), P_FUNC);
    CHECK_EQ(menu_nav_back(P_DVMODE), P_DVM);
    {
        static const enum page m1[] = { P_MEM, P_SCAN, P_METER, P_SWR, P_MPAD, P_AUDIO, P_REC };
        static const enum page m2[] = { P_GPS, P_CS, P_DVMEM, P_REPLY, P_DTMF, P_PIC, P_HOTSPOT };

        for (unsigned i = 0; i < sizeof m1 / sizeof m1[0]; i++)
            CHECK_EQ(menu_nav_back(m1[i]), P_MENU1);
        for (unsigned i = 0; i < sizeof m2 / sizeof m2[0]; i++)
            CHECK_EQ(menu_nav_back(m2[i]), P_MENU2);
    }
}

/* every page is opened from somewhere: a SET group, a DIGITAL row, a MENU
 * tile or a DV MODES row (these, in menu_ui.c), or it is a list itself */
static void every_page_opens(void)
{
    static const enum page tiles[] = { P_MENU1, P_MENU2, P_MENU3, P_SET, P_QUICK, P_DIGI, P_GPS, P_MEM, P_SCAN,
                                       P_METER, P_SWR, P_MPAD, P_AUDIO, P_REC, P_CS, P_DVMEM, P_REPLY,
                                       P_DTMF, P_PIC, P_HOTSPOT, P_REF, P_DVMODE,
                                       P_AWARDSEL,      /* opened from SET > Function's Awards to Flag row */
                                       P_KEYSET,
                                       P_XVERT,         /* opened from SET > Function's Transverter row */
                                       P_TXEQ,          /* opened from SET > Tone Control/TBW */
                                       P_FILTERS };     /* FUNCTION > FILTERS; MENU 1's VOICE tile in CW (upstream's KEYER) */

    for (int p = P_NONE + 1; p < P_N; p++) {
        int found = 0;

        for (unsigned i = 0; i < sizeof tiles / sizeof tiles[0]; i++)
            found |= (int)tiles[i] == p;
        for (int g = 0; g < MENU_SET_N; g++)
            found |= (int)menu_nav_set_page(g) == p;
        for (int i = 0; i < MENU_DIGI_N; i++)
            found |= (int)menu_digi_modes[i].page == p;
        CHECK(found);
    }
}

/* @p's row in DIGITAL's list, -1 if it has none */
static int digi_row(enum page p)
{
    for (int i = 0; i < MENU_DIGI_N; i++)
        if (menu_digi_modes[i].page == p)
            return i;
    return -1;
}

/* back on a list, the row the page was opened from is picked (SET's
 * Time Set row after TIME SET, not SET's first row) */
static void back_on_its_row(void)
{
    for (int g = 0; g < MENU_SET_N; g++)
        CHECK_EQ(menu_nav_back_row(menu_nav_set_page(g)), g);
    for (int i = 0; i < MENU_DIGI_N; i++)
        if (menu_digi_modes[i].page != P_WORLD)
            CHECK_EQ(menu_nav_back_row(menu_digi_modes[i].page), i);
    CHECK_EQ(menu_nav_back_row(P_TIME), SET_TIME);
    CHECK_EQ(menu_nav_back_row(P_FUNC), SET_FUNC);
    CHECK_EQ(menu_nav_back_row(P_MYST), SET_MYST);
    CHECK_EQ(menu_nav_back_row(P_DVM), SET_DVM);
    CHECK_EQ(menu_nav_set_page(SET_VOICE), P_VOICE);   /* SET > Voice Modes */
    CHECK_EQ(menu_nav_back(P_VOICE), P_SET);
    CHECK_EQ(menu_nav_back_row(P_VOICE), SET_VOICE);
    /* SET > Setup Wizard, after Voice Modes (setup_ui.h) */
    CHECK_EQ(menu_nav_set_page(SET_SETUP), P_SETUP);
    CHECK_EQ(SET_VOICE, SET_SETUP - 1);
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
    CHECK_EQ(menu_nav_back_row(P_DMM), 11);         /* DIGITAL's DMM row */
    CHECK_EQ(menu_nav_back_row(P_PSK), 3);          /* .. PSK's, after RTTY */
    CHECK_EQ(menu_nav_back_row(P_NAVTEX), 12);      /* ... NAVTEX's */
    CHECK_EQ(menu_nav_back(P_NAVTEX), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_SAT), 13);         /* and SAT's */
    CHECK_EQ(menu_nav_back_row(P_POTA), 14);        /* and POTA's */
    CHECK_EQ(menu_nav_back_row(P_SCOUT), 15);       /* and SCOUT's */
    CHECK_EQ(menu_nav_back_row(P_FOX), 16);         /* and FOX's */
    CHECK_EQ(menu_nav_back_row(P_ACARS), 17);       /* and ACARS's */
    CHECK_EQ(menu_nav_back_row(P_CONTEST), 18);     /* and CONTEST's */
    CHECK_EQ(menu_nav_back(P_CONTEST), P_DIGI);
    CHECK_EQ(menu_nav_back(P_ACARS), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_EMG), 19);         /* and EMERGENCY's */
    CHECK_EQ(menu_nav_back(P_EMG), P_DIGI);
    CHECK(digi_row(P_POCSAG) > digi_row(P_ACARS));     /* after ACARS */
    CHECK_EQ(menu_nav_back_row(P_POCSAG), 20);      /* and POCSAG's */
    CHECK_EQ(menu_nav_back(P_POCSAG), P_DIGI);
    CHECK(digi_row(P_AIS) > digi_row(P_ACARS));     /* AIS after ACARS */
    CHECK_EQ(menu_nav_back_row(P_AIS), 21);         /* and AIS's */
    CHECK_EQ(menu_nav_back(P_AIS), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_RPTDIR), 22);      /* and RPT DIR's */
    CHECK_EQ(menu_nav_back(P_RPTDIR), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_VMEM), 23);        /* and VOICE MEM's */
    CHECK_EQ(menu_nav_back(P_VMEM), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_DR), 24);      /* and DR's */
    CHECK_EQ(menu_nav_back(P_DR), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_KEYER), 25);   /* and KEYER's */
    CHECK_EQ(menu_nav_back(P_KEYER), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_FD), 26);      /* and FIELD DAY's */
    CHECK_EQ(menu_nav_back(P_FD), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_OLIVIA), 27);  /* and OLIVIA's */
    CHECK_EQ(menu_nav_back(P_OLIVIA), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_ARDOP), 28);   /* and ARDOP's */
    CHECK_EQ(menu_nav_back(P_ARDOP), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_PCTX), 29);    /* and PC TX's */
    CHECK_EQ(menu_nav_back(P_PCTX), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_WINLINK), 30); /* and WINLINK's */
    CHECK_EQ(menu_nav_back(P_WINLINK), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_WLGW), 31);    /* and WL GATEWAYS' */
    CHECK_EQ(menu_nav_back(P_WLGW), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_APPS), 32);    /* and APPS' */
    CHECK_EQ(menu_nav_back(P_APPS), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_MORSE), 33);   /* and MORSE's */
    CHECK_EQ(menu_nav_back(P_MORSE), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_PRESETS), 34); /* and PRESETS' */
    CHECK_EQ(menu_nav_back(P_PRESETS), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_WEATHER), 35); /* and WEATHER's */
    CHECK_EQ(menu_nav_back(P_WEATHER), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_JS8), 36);     /* and JS8's */
    CHECK_EQ(menu_nav_back(P_JS8), P_DIGI);
    CHECK_EQ(menu_nav_back_row(P_CODEPLUG), 62);        /* after the card apps (+1 for LOG SEND): CODE PLUG's */
    CHECK_EQ(menu_nav_back(P_CODEPLUG), P_DIGI);
    CHECK_EQ(menu_nav_digi_page(P_CODEPLUG), 3);        /* the tools page */
    CHECK_EQ(menu_digi_tiles[3][6], P_WWV);             /* WWV sits before it on the tools page */
    CHECK_EQ(menu_digi_tiles[3][7], P_CODEPLUG);
    CHECK_EQ(menu_nav_back(P_FREEDV), P_DIGI);
    CHECK_EQ(menu_nav_back(P_MAP), P_DIGI);         /* MAP: a DIGITAL tile */
    CHECK_EQ(menu_nav_back(P_PROP), P_DIGI);        /* PROP (the HF propagation estimate) is a DIGITAL tile */
    CHECK_EQ(menu_nav_back(P_DXC), P_DIGI);     /* DX CLUSTER: a tile of DIGITAL, back there */
    CHECK_EQ(menu_nav_back(P_CUBESAT), P_DIGI);     /* CUBESAT: a tile of the card-app decoders */
    CHECK_EQ(menu_nav_digi_page(P_CUBESAT), 4);     /* the "more decoders" tile page */
    CHECK_EQ(menu_nav_back(P_PACKET), P_DIGI);      /* the packet monitor's */
    CHECK_EQ(menu_nav_back(P_AWARDS), P_DIGI);      /* AWARDS: a tile of the "what it counts for" page */
    CHECK_EQ(menu_nav_digi_page(P_AWARDS), 6);
    CHECK_EQ(menu_nav_back(P_MESSAGES), P_DIGI);    /* MESSAGES: a tile of the "what it counts for" page */
    CHECK_EQ(menu_nav_digi_page(P_MESSAGES), 6);    /* the where-to-go/what-is-on/counts group */
    CHECK_EQ(menu_nav_back(P_WWV), P_DIGI);        /* WWV: a tile of the Tools section */
    CHECK_EQ(menu_nav_digi_page(P_WWV), 3);

    CHECK_EQ(menu_nav_back(P_SELCAL), P_DIGI);      /* SELCAL: a tile of DIGITAL's "more decoders" */
    CHECK_EQ(menu_nav_digi_page(P_SELCAL), 4);

    CHECK_EQ(menu_nav_back(P_ALE), P_DIGI);         /* ALE: a card app, a tile of DIGITAL */
    CHECK_EQ(menu_nav_back(P_LOGBOOK), P_DIGI);     /* LOG: the logbook, a card app */
    CHECK_EQ(menu_nav_back(P_LOGSEND), P_DIGI);     /* LOG SEND: the certificate manager, a card app */
    CHECK_EQ(menu_nav_digi_page(P_LOGSEND), 6);     /* with LOG and AWARDS: the operating row */
    CHECK_EQ(menu_nav_back(P_MESH), P_DIGI);        /* MESHCORE: a card app, the last tile of the tools */
    CHECK_EQ(menu_nav_digi_page(P_MESH), 3);
    CHECK_EQ(MENU_DIGI_N, 66);
    CHECK_EQ(menu_nav_back_row(P_TUNER), 64);   /* TUNER's, the last */
    CHECK_EQ(menu_nav_back(P_TUNER), P_DIGI);
    CHECK_EQ(menu_nav_digi_page(P_TUNER), 3);   /* the tools page */
    CHECK_EQ(menu_nav_back_row(P_DSC), 51);     /* DSC's, the marine DSC card app */
    CHECK_EQ(menu_nav_back(P_DSC), P_DIGI);
    CHECK_EQ(menu_nav_digi_page(P_DSC), 4);
    CHECK_EQ(menu_nav_digi_page(P_BEACONS), 6);     /* with PROP and the DX cluster: what is on */
    CHECK_EQ(menu_nav_back(P_DPMR), P_DIGI);        /* dPMR: a tile of Digital voice */
    CHECK_EQ(menu_nav_digi_page(P_DPMR), MENU_DIGI_DV);
    CHECK_EQ(menu_nav_back_via(P_DPMR, P_DVM), P_DVM);      /* and SET > DV MODES's last row, back there */
    CHECK_EQ(menu_nav_back_via(P_FREEDV, P_DVM), P_DIGI);   /* that row's only */
    CHECK_EQ(menu_nav_back(P_DVM), P_SET);
    CHECK_EQ(menu_nav_back_row(P_WORLD), -1);       /* to the radio: no list */
    CHECK_EQ(menu_nav_back_row(P_MENU1), -1);
    CHECK_EQ(menu_nav_back_row(P_MEM), -1);         /* to MENU: tiles, no row */
    CHECK_EQ(menu_nav_back_row(P_NONE), -1);
}

/* MENU 3's tiles open DIGITAL's modes straight away: their way back is
 * MENU 3, as MENU 1's pages go back to MENU 1; CLOCK still to the radio;
 * opened from DIGITAL (or anywhere else) the way back is as it was */
static void back_to_menu3(void)
{
    for (int i = 0; i < MENU_DIGI_N; i++) {
        enum page p = menu_digi_modes[i].page;

        CHECK_EQ(menu_nav_back_via(p, P_MENU3), p == P_WORLD ? P_NONE : P_MENU3);
        CHECK_EQ(menu_nav_back_via(p, P_DIGI), menu_nav_back(p));
        CHECK_EQ(menu_nav_back_via(p, P_NONE), menu_nav_back(p));
    }
    for (int p = P_NONE; p < P_N; p++)          /* the others: as they always were */
        if (menu_nav_back((enum page)p) != P_DIGI)
            CHECK_EQ(menu_nav_back_via((enum page)p, P_MENU3), menu_nav_back((enum page)p));
    CHECK_STR(menu_nav_name(P_MENU3), "MENU 3");
}

/* MENU 1's VOICE tile opens DIGITAL's VOICE MEM (the voice memories: REC
 * MIC and SEND, stock's TX voice memories' place): EXIT goes back to MENU
 * 1, not to DIGITAL, as MENU 3's tiles go back to MENU 3 */
static void back_to_menu1(void)
{
    CHECK_EQ(menu_nav_back(P_VMEM), P_DIGI);
    CHECK_EQ(menu_nav_back_via(P_VMEM, P_MENU1), P_MENU1);
    CHECK_EQ(menu_nav_back_via(P_VMEM, P_MENU2), P_MENU2);
    CHECK_EQ(menu_nav_back_via(P_VMEM, P_NONE), P_DIGI);
    for (int p = P_NONE; p < P_N; p++)          /* the others: as they always were */
        if (menu_nav_back((enum page)p) != P_DIGI)
            CHECK_EQ(menu_nav_back_via((enum page)p, P_MENU1), menu_nav_back((enum page)p));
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
    }
    CHECK_STR(tr_id(menu_set_groups[SET_BT]), "Bluetooth Set");
    CHECK_STR(tr_id(menu_set_groups[SET_MYST]), "DV My Station");
    CHECK_STR(tr_id(menu_set_groups[SET_VOICE]), "Voice Modes");
    CHECK_STR(menu_nav_name(P_VOICE), "VOICE MODES");
    CHECK_STR(tr_id(menu_set_groups[SET_SETUP]), "Setup Wizard");
    CHECK_STR(menu_nav_name(P_SETUP), "SETUP WIZARD");
    CHECK_STR(tr_id(menu_set_groups[SET_UPDATE]), "Online Update");
    CHECK_STR(menu_nav_name(P_UPDATE), "ONLINE UPDATE");
    {
        int digi;

        CHECK_EQ(menu_nav_find("setup_wizard", &digi), P_SETUP);      /* the console's `ui open setup_wizard` */
        CHECK_EQ(menu_nav_find("online_update", &digi), P_UPDATE);    /* `ui open online_update` */
    }
    CHECK_STR(tr_id(menu_digi_modes[3].name), "PSK");
    CHECK_STR(tr_id(menu_digi_modes[10].name), "CLOCK");
    CHECK_STR(tr_id(menu_digi_modes[11].name), "DMM");
    CHECK_STR(menu_nav_name(P_PSK), "PSK");
    CHECK_STR(menu_nav_name(P_DMM), "DMM");
    CHECK_STR(tr_id(menu_digi_modes[12].name), "NAVTEX");
    CHECK_STR(menu_nav_name(P_NAVTEX), "NAVTEX");
    CHECK_STR(tr_id(menu_digi_modes[13].name), "SAT");
    CHECK_STR(menu_nav_name(P_SAT), "SAT");
    CHECK_STR(tr_id(menu_digi_modes[14].name), "POTA");
    CHECK_STR(menu_nav_name(P_POTA), "POTA");
    CHECK_STR(tr_id(menu_digi_modes[15].name), "SCOUT");
    CHECK_STR(menu_nav_name(P_SCOUT), "SCOUT");
    CHECK_STR(tr_id(menu_digi_modes[17].name), "ACARS");
    CHECK_STR(menu_nav_name(P_ACARS), "ACARS");
    CHECK_STR(tr_id(menu_digi_modes[18].name), "CONTEST");
    CHECK_STR(menu_nav_name(P_CONTEST), "CONTEST");
    CHECK_STR(tr_id(menu_digi_modes[26].name), "FIELD DAY");
    CHECK_STR(menu_nav_name(P_FD), "FIELD DAY");
    CHECK_STR(tr_id(menu_digi_modes[33].name), "MORSE");
    CHECK_STR(menu_nav_name(P_MORSE), "MORSE");
    CHECK_STR(tr_id(menu_digi_modes[16].name), "FOX");
    CHECK_STR(menu_nav_name(P_FOX), "FOX");
    CHECK_STR(tr_id(menu_digi_modes[19].name), "EMERGENCY");
    CHECK_STR(menu_nav_name(P_EMG), "EMERGENCY");
    CHECK(digi_row(P_POCSAG) >= 0);
    CHECK_STR(tr_id(menu_digi_modes[digi_row(P_POCSAG) < 0 ? 0 : digi_row(P_POCSAG)].name), "POCSAG");
    CHECK_STR(menu_nav_name(P_POCSAG), "POCSAG");
    CHECK(digi_row(P_AIS) >= 0);
    CHECK_STR(tr_id(menu_digi_modes[digi_row(P_AIS) < 0 ? 0 : digi_row(P_AIS)].name), "AIS");
    CHECK_STR(menu_nav_name(P_AIS), "AIS");
    CHECK_STR(menu_nav_name(P_DPMR), "dPMR");
    CHECK_STR(tr_id(menu_digi_modes[22].name), "RPT DIR");
    CHECK_STR(menu_nav_name(P_RPTDIR), "RPT DIR");
    CHECK_STR(tr_id(menu_digi_modes[23].name), "VOICE MEM");
    CHECK_STR(menu_nav_name(P_VMEM), "VOICE MEM");
    CHECK_STR(tr_id(menu_digi_modes[24].name), "DR");
    CHECK_STR(menu_nav_name(P_DR), "DR");
    CHECK_STR(tr_id(menu_digi_modes[25].name), "KEYER");
    CHECK_STR(menu_nav_name(P_KEYER), "KEYER");
    CHECK_STR(menu_nav_name(P_KEYSET), "KEYER SET");
    CHECK_EQ(menu_nav_back(P_KEYSET), P_MENU1);         /* upstream's: back to MENU */
    CHECK_EQ(menu_nav_back_row(P_KEYSET), -1);
    CHECK_STR(tr_id(menu_digi_modes[28].name), "ARDOP");
    CHECK_STR(menu_nav_name(P_ARDOP), "ARDOP");
    CHECK_STR(tr_id(menu_digi_modes[29].name), "PC TX");
    CHECK_STR(menu_nav_name(P_PCTX), "PC TX");
    CHECK_STR(tr_id(menu_digi_modes[30].name), "WINLINK");
    CHECK_STR(menu_nav_name(P_WINLINK), "WINLINK");
    CHECK_STR(tr_id(menu_digi_modes[31].name), "WL GATEWAYS");
    CHECK_STR(menu_nav_name(P_WLGW), "WL GATEWAYS");
}

/* MENU > DIGITAL's tiles: every mode the list had is on exactly one tile
 * (none lost, none twice), a tile is only ever one of DIGITAL's modes, each
 * page has a name, and the way back lands on the mode's own tile page */
static void digital_tiles(void)
{
    int on_tiles = 0;

    for (int i = 0; i < MENU_DIGI_N; i++) {
        enum page p = menu_digi_modes[i].page;
        int seen = 0;

        for (int g = 0; g < MENU_DIGI_PAGES; g++)
            for (int t = 0; t < MENU_TILES; t++)
                seen += menu_digi_tiles[g][t] == p;
        CHECK_EQ(seen, 1);
        CHECK(menu_nav_digi_page(p) >= 0 && menu_nav_digi_page(p) < MENU_DIGI_PAGES);
        CHECK(tr_id(menu_digi_modes[i].what)[0] != 0);  /* its status text, held on its tile */
    }
    for (int g = 0; g < MENU_DIGI_PAGES; g++) {
        int n = 0;

        CHECK(tr_id(menu_digi_groups[g])[0] != 0);
        for (int t = 0; t < MENU_TILES; t++) {
            enum page p = (enum page)menu_digi_tiles[g][t];

            if (p == P_NONE)
                continue;
            n++;
            CHECK(digi_row(p) >= 0);    /* a DIGITAL mode, its back is DIGITAL (or CLOCK's radio) */
            CHECK_EQ(menu_nav_digi_page(p), g);
        }
        CHECK(n > 0);                   /* no empty page */
        on_tiles += n;
    }
    CHECK_EQ(on_tiles, MENU_DIGI_N);
    CHECK_EQ(menu_nav_digi_page(P_NONE), -1);
    CHECK_EQ(menu_nav_digi_page(P_SET), -1);
    CHECK_EQ(menu_nav_digi_page(P_FT8), 0);             /* the decoders first */
    CHECK_EQ(menu_nav_digi_page(P_KEYER), 3);   /* KEYER: two touches from DIGITAL */
    CHECK_STR(tr_id(menu_digi_groups[0]), "Decoders");
    CHECK_EQ(menu_digi_tiles[4][0], P_JS8);             /* the card apps' decoders: a page of their own */
    CHECK_EQ(menu_nav_digi_page(P_FREEDV), MENU_DIGI_DV);       /* the voice apps under DV (Bruce, 12-25) */
    CHECK_STR(tr_id(menu_digi_groups[MENU_DIGI_DV]), "Digital voice");
    CHECK_STR(menu_nav_name(P_JS8), "JS8");
}

/* the console's `ui open NAME`: every page by the name `ui page` gives
 * it, and by its tile's name, in any case; unknown names refused; the
 * names it lists are all ones it takes. It only names a page: what it
 * can open is what a touch can (every_page_opens' pages), and a word that
 * would send or start anything opens nothing. */
static void open_by_name(void)
{
    static const enum page touchable[] = { P_MENU1, P_MENU2, P_MENU3, P_SET, P_QUICK, P_DIGI, P_GPS, P_MEM,
                                           P_SCAN, P_METER, P_SWR, P_MPAD, P_AUDIO, P_REC, P_CS, P_DVMEM,
                                           P_REPLY, P_DTMF, P_PIC, P_HOTSPOT, P_REF, P_DVMODE, P_AWARDSEL, P_KEYSET, P_FILTERS, P_TXEQ, P_XVERT };
    char low[48];
    int digi, n = 0;

    for (int p = P_NONE + 1; p < P_N; p++) {
        const char *name = menu_nav_name((enum page)p);
        unsigned i;

        CHECK_EQ(menu_nav_find(name, &digi), p);
        CHECK_EQ(digi, 0);
        for (i = 0; name[i] && i < sizeof low - 1; i++)     /* in small letters, '_' for a space */
            low[i] = name[i] == ' ' ? '_' : name[i] >= 'A' && name[i] <= 'Z' ? (char)(name[i] + 32) : name[i];
        low[i] = 0;
        CHECK_EQ(menu_nav_find(low, &digi), p);
    }
    for (int i = 0; i < MENU_DIGI_N; i++)       /* DIGITAL's tiles by their (English) names */
        CHECK_EQ(menu_nav_find(tr_id(menu_digi_modes[i].name), &digi), menu_digi_modes[i].page);
    CHECK_EQ(menu_nav_find("KEYER", &digi), P_KEYER);  /* DIGITAL's KEYER; KEYER SET by its own name */
    CHECK_EQ(menu_nav_find("keyer set", &digi), P_KEYSET);
    CHECK_EQ(menu_nav_find("MENU", &digi), P_MENU1);
    CHECK_EQ(menu_nav_find("Menu 3", &digi), P_MENU3);
    CHECK_EQ(menu_nav_find("DV GW", &digi), P_HOTSPOT);   /* MENU 2's tiles' names */
    CHECK_EQ(menu_nav_find("dv_a-rply", &digi), P_REPLY);
    CHECK_EQ(menu_nav_find("WL GW", &digi), P_WLGW);
    CHECK_EQ(menu_nav_find("CLOCK", &digi), P_WORLD);
    CHECK_EQ(menu_nav_find("digital", &digi), P_DIGI);
    CHECK_EQ(digi, 0);
    for (int g = 0; g < MENU_DIGI_PAGES; g++) {   /* "DIGITAL 1" .. "DIGITAL 7": a tile page */
        char t[16] = "DIGITAL 1";

        t[8] = (char)('1' + g);
        CHECK_EQ(menu_nav_find(t, &digi), P_DIGI);
        CHECK_EQ(digi, g);
    }
    /* refused: unknown, half a name, a page past the last, a key's or an action's word */
    {
        static const char *const bad[] = { "", "x", "FT", "FT8 ", " FT8", "FT88", "none", "?", "DIGITAL 0",
                                           "DIGITAL 8", "DIGITAL 12", "DIGITAL1", "DIGITAL x", "MENU 4", "SEND",
                                           "START", "TX", "PTT", "TRANSMIT", "TUNE", "CQ", "REPLY", "FT8 CQ",
                                           "PC TX START", "SCOPE", "CD", "VOICE", "history" };

        for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
            digi = 7;
            CHECK_EQ(menu_nav_find(bad[i], &digi), P_NONE);
            CHECK_EQ(digi, 0);
        }
        CHECK_EQ(menu_nav_find(0, &digi), P_NONE);
    }
    /* the list: each name taken, every page in it once */
    for (const char *name; (name = menu_nav_open_name(n)) != 0 && n < 200; n++) {
        enum page p = menu_nav_find(name, &digi);
        int touch = 0;

        CHECK(p != P_NONE);
        for (int i = 0; i < MENU_DIGI_N; i++)
            touch |= menu_digi_modes[i].page == p;
        for (int g = 0; g < MENU_SET_N; g++)
            touch |= menu_nav_set_page(g) == p;
        for (unsigned i = 0; i < sizeof touchable / sizeof touchable[0]; i++)
            touch |= touchable[i] == p;
        CHECK(touch);                   /* a page a touch opens too: nothing more */
        for (int j = 0; j < n; j++)     /* and no name twice */
            CHECK(strcmp(menu_nav_open_name(j), name) != 0);
    }
    CHECK_EQ(n, P_N - 1 + 4 + MENU_DIGI_PAGES);     /* the pages, MENU 2's / DIGITAL's tile names, DIGITAL's pages */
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
    back_on_its_row();
    names();
    digital_tiles();
    back_to_menu3();
    back_to_menu1();
    open_by_name();
    band_plan_row();
    af_knob_is_the_radios();
    return check_done("test_menu_nav");
}
