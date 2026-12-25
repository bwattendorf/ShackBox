/* Repeaters along a route for ShackBox (shackbox-modes, crates/route and
 * crates/shackbox-ffi/src/route_if.rs). Build a route from a GPX track, a
 * waypoint list or points added one at a time, then feed the user's
 * repeater CSV (docs/REPEATERS.md; no list is shipped) one line at a time
 * and read the repeaters near the route, in travel order, each with its
 * distance from the route and its position along it. Read only: a repeater
 * may be written out as a one-tap preset line, which only tunes and opens a
 * page and never transmits. PC-tested only. Integers and pointers only;
 * one task. The state lives in memory the caller lends. */
#ifndef SHACKBOX_ROUTE_H
#define SHACKBOX_ROUTE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Mode codes: the same as the repeater directory (shackbox_rptdir.h). */
#define SBX_ROUTE_FM    0
#define SBX_ROUTE_NFM   1
#define SBX_ROUTE_DV    2   /* D-STAR */
#define SBX_ROUTE_DMR   3
#define SBX_ROUTE_YSF   4   /* C4FM */
#define SBX_ROUTE_P25   5
#define SBX_ROUTE_NXDN  6
#define SBX_ROUTE_M17   7
#define SBX_ROUTE_OTHER 8

/* A work pointer not made by sbx_route_work_init (or after _done). */
#define SBX_ROUTE_BAD_WORK (-99)

/* Caps (keep in step with route_if.rs SBX_ROUTE_MAX_PTS and SBX_ROUTE_MAX):
 * the most route points kept (a GPX track; the caller decimates a longer
 * one) and the most repeaters kept (the nearest in travel order). */
#define SBX_ROUTE_MAX_PTS 2000
#define SBX_ROUTE_MAX     64

struct sbx_route_rpt {
    uint32_t out_khz;     /* what the radio listens to */
    int32_t  offset_khz;  /* input - output */
    int32_t  tone_dhz;    /* CTCSS, 0.1 Hz; 0 none */
    int32_t  dcs;         /* 0 none */
    int32_t  mode;        /* SBX_ROUTE_* */
    int32_t  lat_e7, lon_e7;
    uint32_t dist_m;      /* shortest distance from the route */
    uint64_t along_m;     /* position along the route of the nearest approach */
    char     call[11];    /* NUL-terminated */
    char     name[25];
};

uint32_t sbx_route_work_size(void);
int  sbx_route_work_init(void *mem, uint32_t len);   /* 0, -1 NULL, -2 small */
void sbx_route_work_done(void *work);
void sbx_route_clear_in(void *work);

/* Build the route. */
int  sbx_route_point_in(void *work, int32_t lat_e7, int32_t lon_e7);  /* 0, -1 work, -2 full, -3 bad */
int  sbx_route_gpx_in(void *work, const char *bytes, int n);          /* points added */
int  sbx_route_waypoints_in(void *work, const char *bytes, int n);    /* points added */

/* Search: begin (keep within max_m metres, 0 = no limit), feed CSV, read. */
int  sbx_route_begin_in(void *work, uint32_t max_m);   /* point count, -1 empty */
void sbx_route_line_in(void *work, const char *line, int n);
int  sbx_route_count_in(void *work);
uint64_t sbx_route_len_m_in(void *work);
void sbx_route_stats_in(void *work, int *lines, int *errors, int *matched);
int  sbx_route_get_in(void *work, int i, struct sbx_route_rpt *out);  /* 0, -1 */
int  sbx_route_preset_line_in(void *work, int i, char *out, int cap); /* length, 0 none, -1 */

#ifdef __cplusplus
}
#endif

#endif
