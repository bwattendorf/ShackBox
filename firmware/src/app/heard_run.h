/* "Who heard my call" in the firmware (heard_run.c): the remote task drives
 * the fetch planner (app/heard.h) and keeps the receiving stations the
 * CLOCK world map draws. The pure parts (the planner, the cache, the
 * drawing) are in heard.c; this is the radio glue. See docs/cloud/
 * heard-fetch.md.
 *
 * Nothing here transmits or keys the radio: it reads, over Wi-Fi, who
 * already heard our own call. OFF by default (SET > Function > Heard Map).
 */
#ifndef HEARD_RUN_H
#define HEARD_RUN_H

#include <stdint.h>
#include "heard.h"

/* HEARD IN THE FIRMWARE: 1 links it, 0 leaves it out (heard_run_poll does
 * nothing, the console's "heard" says why, SET > Function > Heard Map is
 * greyed; the setting byte stays). */
#ifndef HEARD_BUILD
#define HEARD_BUILD 1
#endif

#ifndef SHACKBOX_VERSION
#define SHACKBOX_VERSION "beta"
#endif
#define HEARD_USER_AGENT "ShackBox"     /* the User-Agent sent: nothing personal */

/* the spots the CLOCK map draws: the stations that reported our own call,
 * with our position (the lines' other end) and the time they were fetched.
 * The remote task keeps it; the GUI task copies it (heard_run_snapshot). */
struct heard_map {
    sbx_heard_spot s[HEARD_MAX];
    int n;
    int have_own;
    int32_t own_lat_e6, own_lon_e6;
    int64_t as_of_utc;                  /* when the spots were fetched (or fed) */
    uint32_t seq;                       /* moves on with every change */
};

/* the settings heard_run_poll reads: these two fields, not a whole struct
 * settings (heard_run_settings fills it) */
struct heard_run_set {
    char ft8_call[12];                  /* settings.ft8_call */
    uint8_t heard;                      /* settings.heard */
};

/* any task: @out from the settings now */
void heard_run_settings(struct heard_run_set *out);

/* the remote task, every turn (it owns the card): the settings and the
 * network into the planner once a second, a due query over a checked link
 * (net_get.h) a step a turn, the answer into the map and HEARD.BIN. The
 * station page's LOOK UP goes before it. OFF: one byte read a second */
void heard_run_poll(uint32_t now_ms);

/* any task: replace the map's spots (@n capped at HEARD_MAX, copied): the
 * fetch's, and the simulator's made-up ones */
void heard_run_feed(const sbx_heard_spot *s, int n, int have_own, int32_t own_lat_e6, int32_t own_lon_e6,
                    int64_t as_of_utc);

/* the GUI task: the map now into @out, under a brief lock */
void heard_run_snapshot(struct heard_map *out);
/* the map's seq (to redraw only on a change); any task */
uint32_t heard_run_seq(void);

/* any task: how it stands, HEARD_S_* */
int heard_run_state(void);
/* any task: the newest report of @call's (as it is written there) into
 * @out and when they were fetched: 1, 0 none */
int heard_run_find(const char *call, sbx_heard_spot *out, int64_t *as_of_utc);
/* the Wi-Fi task: the HamClock web page's /hamclock/heard.json (heard_json)
 * into @out: its length, or <= 0 */
int heard_run_json(char *out, uint32_t cap);

/* the console's "heard": a line of what it is doing */
void heard_run_info(void);

#endif
