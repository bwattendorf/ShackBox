/* The first-run setup wizard's rules (setup_wiz.c): no LVGL, no settings
 * file, no card here, so the host tests run them (tests/test_setup_wiz.c).
 * The page is setup_ui.c (SET > Setup Wizard).
 *
 * At a power-up with a settings file that has not seen it (settings byte
 * 939 setup_done not exactly SETUP_DONE_SAVED: a fresh install, and once
 * after an update from a build without the wizard), a few screens get a new user
 * going: the call sign and grid, the transmit band plan, Wi-Fi. What the
 * radio already holds is shown filled in, and only what is missing gets
 * a screen of its own:
 *
 *   WELCOME   always: what the wizard is for; Transmit stays OFF
 *   LANG      a card translation is there to choose (\IC-705\LANG.TXT): the
 *             screen language, ENGLISH or that file's, saved for the next
 *             start (SET > Display > Language's own byte). English-only: no
 *             screen. No text field; the password is never near here
 *   STATION   the call or the grid not saved (SET > My Station): the GPS's
 *             square offered for the grid, DV My Station's MY CALL for the
 *             call, else EDIT hands over to SET > My Station
 *   CLOCK     the UTC offset is Manual (Auto (GPS) not on): the clock from
 *             the GPS, the offset in force, AUTO (GPS) in one key, or TIME
 *             SET hands over to SET > Time Set
 *   PLAN      always: the transmit band plan in force, why it is that one
 *             (the radio's region and destination code, app/radio_region.c,
 *             or the operator's choice), and a NARROWER key. A wider plan
 *             is never offered here: it is the USB console's ("tx region",
 *             Transmit OFF), and the screen says so
 *   WIFI      no network chosen: hands over to SET > WLAN Set (the network
 *             and its password are typed there, masked) or names WIFI.TXT
 *   IDS       a DMR, NXDN or P25 ID not set: the three, and DV MY STATION
 *             hands over to SET > DV My Station, where they are typed
 *   KEYS      Call Lookup is OFF: which logins there are and where each one
 *             goes (LOOKUP.TXT, LOG SEND, the hotspot's page: HOTSPOT hands
 *             over to it). Words only: no login or password is read, shown
 *             or asked for here, and nothing is switched on
 *   CARD      always: the SD card checked, that it is there and ShackBox
 *             reads and writes its settings, with its size; a plain line
 *             when there is none or it could not be saved. Read-only: it
 *             makes nothing, formats nothing and never scans the whole card
 *   DONE      always: what is set, and that Transmit is OFF
 *
 * The wizard never turns Transmit on, never changes Max TX Power or RF
 * POWER, and never widens the band plan. Finished, skipped or left with
 * EXIT, it is not shown at a start again (SET > Setup Wizard runs it). */
#ifndef SETUP_WIZ_H
#define SETUP_WIZ_H

#include <stdint.h>
#include "settings.h"                   /* SETUP_DONE_SAVED: byte 939, setup_done */

enum setup_step { SW_WELCOME, SW_LANG, SW_STATION, SW_CLOCK, SW_PLAN, SW_WIFI, SW_IDS, SW_KEYS, SW_CARD, SW_DONE, SW_N };
#define SW_BIT(s) (1u << (s))
/* the screens every run shows */
#define SW_ALWAYS (SW_BIT(SW_WELCOME) | SW_BIT(SW_PLAN) | SW_BIT(SW_CARD) | SW_BIT(SW_DONE))

/* What the radio holds, as the page reads it (each NUL-ended) */
struct setup_have {
    char call[12];                      /* SET > My Station's call (settings ft8_call), "" none */
    char grid[6];                       /* its grid (ft8_grid), "" none */
    char dv_call[9];                    /* DV My Station's MY CALL (my_call), "" none */
    char gps[8];                        /* gps_grid(): the GPS's locator, "" without a fix */
    int wifi_net;                       /* 1: Wi-Fi has a network chosen */
    int lang_avail;                     /* 1: a card translation is there to choose (LANG screen) */
    uint32_t dmr_id, nxdn_id, p25_id;   /* SET > DV My Station's, 0 not set */
    int lookup;                         /* 1: SET > Function > Call Lookup is ON (KEYS screen: 0) */
    int clock_manual;                   /* 1: the UTC offset is Manual, not Auto (GPS) (CLOCK screen) */
};

/* At a power-up: 1 to open the wizard. @done the settings byte (above);
 * @ready the settings were read from the card (settings_ready: with no
 * card the byte could not be kept, and it would come back at every
 * start); @from_app the start is the return from an app (apps_back), not
 * a power-up. */
int setup_wiz_at_start(uint8_t done, int ready, int from_app);

/* the screens to show for @h: SW_BIT()s, SW_ALWAYS and STATION when the
 * call or the grid is missing (or not a good one), WIFI when no network
 * is chosen, LANG when a card translation is there to choose (lang_avail),
 * CLOCK when the UTC offset is Manual (clock_manual), IDS when one of the
 * three IDs is not set, KEYS when Call Lookup is OFF. Taken once when the
 * wizard opens, so a screen does not go away under the operator once its
 * value is set. */
unsigned setup_wiz_steps(const struct setup_have *h);
/* the screen after @at among @steps (SW_DONE the last: stays there) and
 * the one before (SW_WELCOME the first: stays there) */
int setup_wiz_next(int at, unsigned steps);
int setup_wiz_prev(int at, unsigned steps);
/* "2 of 4": @at's place among @steps from 1, and how many (*@n) */
int setup_wiz_place(int at, unsigned steps, int *n);

/* STATION's offers, each 0 and the value into @out, or -1 and "":
 *   call: no good call saved, and DV My Station's MY CALL is one
 *         (station_call) -> it (@out STATION_CALL_MAX + 1 bytes);
 *   grid: the GPS has a fix, and its square (station_grid) is not the
 *         one saved -> the square (@out STATION_GRID_LEN + 1 bytes). */
int setup_wiz_call_offer(const struct setup_have *h, char *out, int size);
int setup_wiz_grid_offer(const struct setup_have *h, char *out);

/* PLAN: why the plan in force is the one it is */
enum setup_plan_why {
    SWP_CHECKING,                       /* the region not decided yet (radio_region state 0) */
    SWP_HELD,                           /* the region could not be told: transmit refused until power-off */
    SWP_JAPAN,                          /* a J radio: Japan's, locked */
    SWP_CHOSEN,                         /* the operator's choice (saved, the console or the screen) */
    SWP_UNKNOWN,                        /* the destination code not recognised: the narrowest */
    SWP_CODE,                           /* the plan the radio's destination code gives */
};
/* @state, @verdict: struct radio_region's; @radio_plan tx_guard_radio_plan;
 * @cur tx_guard_region; @j_radio tx_guard_radio_jp */
int setup_wiz_plan_why(int state, int verdict, int radio_plan, int cur, int j_radio);

/* PLAN's NARROWER key: the plan menu_nav_region offers the screen (only
 * one inside the plan in force: tx_guard_region_may(r, 0)), chosen with
 * tx_guard_set_region(r, 0), as SET > Function > TX Band Plan does. The
 * plan taken (the caller saves tx_guard_region_saved of it, as that row
 * does), or -1 with nothing changed and *@note why: a J radio, or nothing
 * narrower (a wider plan is the USB console's). */
int setup_wiz_narrow(const char **note);

#endif
