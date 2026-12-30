/* "Who heard my call" on the map (heard.c, heard_run.c; docs/cloud/
 * heard-fetch.md): the receiving stations that reported our own call to
 * wspr.live (WSPR) and PSKReporter (FT8 and the rest), drawn on the CLOCK
 * world map as a marker a station with a line from our position.
 *
 * shackbox-modes' crates/heardmap (include/shackbox_heard.h, sbx_heard_*)
 * builds the query the firmware sends and reads the answer into map spots;
 * it has NO network code and sends only our own call. This file is the
 * firmware's glue, in two parts:
 *
 *   heard.c      PURE (no RTOS, no socket, no library call): the enable
 *                byte, the fetch PLANNER (which source is due to query,
 *                paced to each site's limit), the card CACHE's format
 *                (\SHACKBOX\CONFIG\HEARD.BIN) and the DRAWING data
 *                (a spot to a pixel on the map and the line from us).
 *                Host tested (tests/test_heard.c).
 *   heard_run.c  the firmware: the remote task drives the planner, hands
 *                the built query to the HTTPS fetch and the answer to the
 *                library's parser, keeps the map's spots and caches them.
 *
 * Nothing here transmits or keys the radio: Wi-Fi only, receive-side
 * reports of what already went out. OFF by default (SET > Function > Heard
 * Map); nothing is fetched without our call, a locator, the Wi-Fi and the
 * time. */
#ifndef HEARD_H
#define HEARD_H

#include <stdint.h>
#include "shackbox_heard.h"             /* sbx_heard_spot, SBX_HEARD_SRC_* */

/* settings.heard (byte 873): exactly HEARD_SAVED_ON (0x5A) ON; anything
 * else OFF, the default (a new card, a reset, every older file, which is
 * too short to hold the byte and reads 0, and the heard-fetch branch's own
 * files, whose ON was 1 at byte 864). A damaged byte never turns fetching
 * on. */
#define HEARD_SAVED_ON 0x5A
int heard_on_of(int saved);

/* THE FETCH WIRED: heard_run.c fetches (net_get.h). A build with 0 has the
 * row SET > Function > Heard Map greyed "not yet", and an ON already saved
 * acts as OFF (heard_active): the row never says the map shows what it
 * cannot. */
#ifndef HEARD_FETCH_WIRED
#define HEARD_FETCH_WIRED 1
#endif
/* the saved byte as it acts: heard_on_of(@saved), and only when the
 * fetch is wired */
int heard_active(int saved);

/* how many receiving stations the map keeps and draws */
#define HEARD_MAX 48

/* the on-map fade of a spot by its age (like world_st.h's): full colour
 * to HEARD_FADE_S, down to HEARD_DIM by HEARD_AGE_S, gone after it */
#define HEARD_FADE_S (30 * 60)
#define HEARD_AGE_S  (2 * 3600)
#define HEARD_DIM    80

/* ------------------------------------------------- the fetch planner */
/* Which source (if any) a query is due for. The planner holds only the
 * times queries were sent, so it never calls the library or opens a
 * socket: heard_run.c reads the intervals from the library
 * (sbx_heard_wspr_min_interval_s / sbx_heard_psk_min_interval_s) and
 * builds the query. */
enum { HEARD_DO_NONE = 0, HEARD_DO_WSPR, HEARD_DO_PSK };

struct heard_plan {
    int64_t wspr_at;                    /* UTC second the last WSPR query was sent; INT64_MIN none yet */
    int64_t psk_at;                     /* ... the last PSKReporter query */
    uint8_t turn;                       /* which source to try first when both are due (alternates) */
};

/* what the station and the network are */
struct heard_in {
    int on;                             /* heard_on_of(settings.heard) */
    int ready;                          /* Wi-Fi joined, our call and a locator set */
    int64_t now_utc;                    /* UTC seconds; <= 0 not known (nothing is due then) */
    uint32_t wspr_min_s;                /* sbx_heard_wspr_min_interval_s() */
    uint32_t psk_min_s;                 /* sbx_heard_psk_min_interval_s() (300: the hard floor) */
};

void heard_plan_init(struct heard_plan *p);
/* which source is due to query now (HEARD_DO_*): HEARD_DO_NONE when off,
 * not ready, the time is not known, or neither source's interval has
 * passed. Does not change @p. */
int heard_plan_step(const struct heard_plan *p, const struct heard_in *in);
/* a query of @which (HEARD_DO_WSPR or HEARD_DO_PSK) was sent at @now_utc:
 * its time is recorded and the turn moves to the other source */
void heard_plan_sent(struct heard_plan *p, int which, int64_t now_utc);
/* seconds until a query of either source is allowed, 0 if one is allowed
 * now; -1 when nothing will be queried (off, not ready, or no time) */
int32_t heard_plan_wait_s(const struct heard_plan *p, const struct heard_in *in);

/* the wait before a source is asked again, with @fails failures in a row
 * behind it: @min_s doubled for each, an hour at most (never under @min_s) */
#define HEARD_WAIT_MAX_S 3600
uint32_t heard_plan_interval(uint32_t min_s, int fails);

/* @src's new answer @in (@n_in spots) into the map's @s (@n of HEARD_MAX):
 * the other source's spots stay, @src's old ones go, the newest first, the
 * oldest past HEARD_MAX dropped. The spots in @s after. */
int heard_merge(sbx_heard_spot *s, int n, const sbx_heard_spot *in, int n_in, int src);

/* ------------------------------------------------- the card cache */
/* \SHACKBOX\CONFIG\HEARD.BIN: a header, the spots copied raw (the
 * library's #[repr(C)] integer record, little endian as the radio and
 * this PC are), then a CRC-32 as zlib's. A short, long, wrong-magic,
 * wrong-version, wrong-spot-size, too-many-spots or bad-CRC file is
 * refused whole. */
#define HEARD_CACHE_MAGIC   "SBHEARD1"  /* 8 bytes */
#define HEARD_CACHE_VER     1
#define HEARD_CACHE_HEAD    32          /* magic(8) ver spot_size have_own rsv count(2) rsv2(2) lat(4) lon(4) as_of(8) */
#define HEARD_CACHE_CRC     4
/* the bytes a cache of @n spots takes (@n 0..HEARD_MAX) */
int heard_cache_bytes(int n);
/* the biggest cache written or read (HEARD_MAX spots) */
#define HEARD_CACHE_MAX (HEARD_CACHE_HEAD + (int)sizeof(sbx_heard_spot) * HEARD_MAX + HEARD_CACHE_CRC)

/* @n spots (0..HEARD_MAX) with our position and the time they are "as of"
 * into @out (@cap bytes): the length written, or -1 (too many spots, a
 * bad argument, or @cap too small) */
int heard_cache_write(uint8_t *out, int cap, const sbx_heard_spot *s, int n, int have_own, int32_t own_lat_e6,
                      int32_t own_lon_e6, int64_t as_of_utc);
/* @in (@n bytes) into @s (@cap spots) and the header fields (each pointer
 * may be 0): the spots read (0..cap), or -1 if the file is not a good
 * cache. Spots past @cap are dropped (the count read is still capped). */
int heard_cache_read(const uint8_t *in, uint32_t n, sbx_heard_spot *s, int cap, int *have_own,
                     int32_t *own_lat_e6, int32_t *own_lon_e6, int64_t *as_of_utc);

/* ------------------------------------------------- the drawing data */
/* one receiving station as the map draws it */
struct heard_mark {
    int16_t mx, my;                     /* the receiver's pixel on a @w x @h map */
    int16_t ox, oy;                     /* our pixel, the line's other end (only when has_line) */
    uint8_t opa;                        /* 0..255, the age fade */
    uint8_t has_line;                   /* 1: draw the line from us (our position is known) */
    uint8_t src;                        /* SBX_HEARD_SRC_* */
    uint8_t _pad;
};

/* a spot's opacity at @now_utc (255 to HEARD_FADE_S old, down to HEARD_DIM
 * by HEARD_AGE_S, 0 past it); a spot with no time reads full. @now_utc <= 0:
 * measured from @as_of_utc (when the spots were fetched) instead. */
int heard_fade(const sbx_heard_spot *s, int64_t now_utc, int64_t as_of_utc);

/* @s (@n spots, newest first) to marks on a @w x @h map, newest first,
 * dropping a spot that has faded to nothing; our pixel (the line's end)
 * from @own_lat_e6/@own_lon_e6 when @have_own. At most @cap marks; the
 * count written. */
int heard_draw_prep(const sbx_heard_spot *s, int n, int have_own, int32_t own_lat_e6, int32_t own_lon_e6,
                    int64_t now_utc, int64_t as_of_utc, int w, int h, struct heard_mark *out, int cap);

/* ------------------------------------------------- the reports in words */
/* the band of a spot's frequency, "20m"; "" outside them or not given */
const char *heard_band(uint64_t hz);
/* how old the report is at @now_utc (@as_of_utc when that is not known):
 * seconds, -1 no time */
int32_t heard_age(const sbx_heard_spot *s, int64_t now_utc, int64_t as_of_utc);
/* a cell of the CLOCK page's list */
enum { HEARD_C_CALL, HEARD_C_GRID, HEARD_C_BAND, HEARD_C_SNR, HEARD_C_FAR, HEARD_C_AGE, HEARD_COLS };
#define HEARD_CELL 16
void heard_cell(const sbx_heard_spot *s, int col, int64_t now_utc, int64_t as_of_utc, char out[HEARD_CELL]);
/* the report for the station page: "-12 dB  20m  5600 km  12 min" */
void heard_line(const sbx_heard_spot *s, int64_t now_utc, int64_t as_of_utc, char *out, int size);

/* GET /hamclock/heard.json (docs/HAMCLOCK_ENDPOINTS.md): the length, 0 if
 * not even an empty list fits; whole JSON at every size, the oldest left
 * out. @state HEARD_S_*; the ones past HEARD_AGE_S at @now_utc left out. */
enum { HEARD_S_OFF, HEARD_S_WAIT, HEARD_S_ON };
#define HEARD_JSON_MAX 8704             /* HEARD_MAX of the longest */
int heard_json(char *out, uint32_t cap, const sbx_heard_spot *s, int n, int state, int have_own, int32_t own_lat_e6,
               int32_t own_lon_e6, int64_t now_utc, int64_t as_of_utc);

#endif
