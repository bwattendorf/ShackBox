/* Fox hunting, the hound's side (fox_log.c): the readings and their sums,
 * apart from LVGL, the RTOS and the card for the host tests
 * (tests/test_fox_log.c). Receive only: nothing here keys or transmits.
 *
 * A reading is taken about once a second while the page runs: the
 * S-meter in dB over S9 (radio_smeter_db), the band scope's level at the
 * tuned frequency, the GPS's position (or none) and UTC. The track keeps
 * the last FOX_PTS for the map; the card gets every one (fox_card.h).
 *
 * The map: the operator in the middle, north up, a flat local projection
 * (east = dlon x cos(lat), north = dlat, on a sphere of 6371 km): within a
 * metre or so at fox-hunt distances (tens of km), not for hundreds.
 *
 * The best guess (fox_guess): the strength-weighted centroid of the
 * FOX_TOP strongest readings that have a position (of the whole run, not
 * only those still on the map), each weighed by its
 * power over the weakest of them (10^(dB/10), at most 30 dB). It can
 * only land among the places walked: where the track went round the
 * transmitter it lands near it; where the track only passed by on one
 * side it lands on the track, as far off as the track was. Reflections,
 * the body's shadow, the antenna's pattern and the S-meter's 1 dB steps
 * move it too. A hint where to walk next, not a fix.
 *
 * Bearings (fox_cross): the operator's marks, each a direction from where
 * it was dropped. Every two that cross in front of both (not parallel,
 * not behind, within FOX_CROSS_MAX m) give a point; the crossing is their
 * mean. */
#ifndef FOX_LOG_H
#define FOX_LOG_H

#include <stdint.h>

#define FOX_PTS       1024              /* readings kept for the map (the card has all) */
#define FOX_MARKS     8                 /* bearings kept; the oldest makes room */
#define FOX_PERIOD_MS 1000              /* a reading a second */
#define FOX_TOP       8                 /* the strongest readings the guess uses */
#define FOX_TOP_MIN   3                 /* fewer with a position: no guess */
#define FOX_CROSS_MAX 50000             /* m: crossings farther are left out */
#define FOX_NO_LEVEL  (-128)            /* no scope level */

struct fox_pt {
    uint32_t sod;                       /* UTC seconds of the day; with @date */
    uint32_t t_ms;                      /* since the run started */
    int32_t lat, lon;                   /* degrees x 10^6; with @fix */
    uint16_t date;                      /* FAT date (rec_fat_date); 0: no UTC */
    int8_t db;                          /* S-meter, dB over S9 (-54 S0 .. +60) */
    int8_t scope;                       /* the scope's level, dB over its floor; FOX_NO_LEVEL none */
    uint8_t fix, att;                   /* a position; ATT on */
    uint8_t rf;                         /* RF gain 0..255 */
    uint8_t pad;
};

struct fox_mark {
    uint32_t sod, t_ms;
    int32_t lat, lon;
    uint16_t date;
    int16_t deg;                        /* 0..359, true */
};

struct fox_log {
    struct fox_pt pt[FOX_PTS];
    uint32_t n;                         /* readings so far; pt[i % FOX_PTS] */
    struct fox_mark mark[FOX_MARKS];
    uint32_t n_marks;                   /* marks so far */
    /* the FOX_TOP strongest readings with a position of the whole run,
     * strongest first (the guess's: kept when the track wraps) */
    struct fox_pt top[FOX_TOP];
    int n_top;
    uint32_t next_ms;                   /* the next reading is due then */
    uint32_t start_ms;                  /* the run's start */
    int running;
    int no_fix;                         /* readings without a position, this run */
};

/* the log emptied, not running */
void fox_log_init(struct fox_log *l);
/* RUN: readings from @now_ms on (the first at once) */
void fox_log_run(struct fox_log *l, int on, uint32_t now_ms);
/* 1: a reading is due at @now_ms (and the next one set a period on;
 * missed periods are not made up). 0 while not running. */
int fox_log_due(struct fox_log *l, uint32_t now_ms);
/* a reading added (@p->t_ms set from @now_ms); returns it as kept */
const struct fox_pt *fox_log_add(struct fox_log *l, const struct fox_pt *p, uint32_t now_ms);
/* the readings kept (at most FOX_PTS) and the @i-th, 0 the oldest kept */
uint32_t fox_log_kept(const struct fox_log *l);
const struct fox_pt *fox_log_get(const struct fox_log *l, uint32_t i);
/* a bearing @deg (any; kept 0..359) from @lat, @lon; returns it as kept */
const struct fox_mark *fox_log_mark(struct fox_log *l, int32_t lat, int32_t lon, int deg, uint16_t date,
                                    uint32_t sod, uint32_t now_ms);
uint32_t fox_log_marks(const struct fox_log *l);
const struct fox_mark *fox_log_get_mark(const struct fox_log *l, uint32_t i);
/* the strongest and weakest dB kept (with a position or not); 0 if none */
int fox_log_range(const struct fox_log *l, int *lo, int *hi);

/* ---- the local map ---- */
struct fox_view {
    int32_t lat0, lon0;                 /* the middle */
    int32_t k_lon;                      /* m a degree of longitude here, x 1000 */
};
#define FOX_M_PER_DEG 111195            /* a degree of latitude, m (6371 km sphere) */

void fox_view_init(struct fox_view *v, int32_t lat0, int32_t lon0);
/* @lat, @lon as metres east and north of the middle */
void fox_view_xy(const struct fox_view *v, int32_t lat, int32_t lon, int32_t *east, int32_t *north);
/* and back */
void fox_view_pos(const struct fox_view *v, int32_t east, int32_t north, int32_t *lat, int32_t *lon);
/* metres and the bearing (0..359 true) of @east, @north from the middle */
uint32_t fox_dist(int32_t east, int32_t north);
int fox_bearing(int32_t east, int32_t north);
/* @dir (0..359) as east and north parts, x 32768 */
void fox_dir(int deg, int32_t *e, int32_t *n);

/* ---- the best guess ---- */
struct fox_guess {
    int ok;                             /* fewer than FOX_TOP_MIN readings with a position: 0 */
    int used;                           /* readings in it */
    int32_t lat, lon;
    uint32_t spread_m;                  /* the weighted spread of those readings about it */
    int best_db;                        /* the strongest reading */
    int32_t best_lat, best_lon;         /* ... and where */
};
void fox_guess(const struct fox_log *l, struct fox_guess *g);

/* ---- bearings crossing ---- */
struct fox_cross {
    int pairs;                          /* pairs that crossed; 0 none */
    int32_t lat, lon;                   /* their mean */
};
/* two rays from (e1, n1) at @d1 degrees and (e2, n2) at @d2, metres: 1 and
 * the crossing in *@e, *@n if they cross in front of both within
 * FOX_CROSS_MAX of each; 0 parallel (within 2 degrees), behind, too far */
int fox_rays_cross(int32_t e1, int32_t n1, int d1, int32_t e2, int32_t n2, int d2, int32_t *e, int32_t *n);
void fox_cross(const struct fox_log *l, struct fox_cross *c);

/* ---- what the map draws ---- */
#define FOX_COLOURS 6                   /* weak .. strong */
/* @db's colour 0 (weakest) .. FOX_COLOURS - 1 (strongest) between @lo and @hi */
int fox_colour(int db, int lo, int hi);

/* the band scope's level at @hz: the highest of the bins within +-2 of it
 * in @line (@bins, the lowest frequency first, 0..255 over 60 dB) of the
 * window @lo_hz .. @lo_hz + @span_hz, as dB over the bottom (0..60);
 * FOX_NO_LEVEL if @hz is outside it or there is no window */
int fox_scope_level(const uint8_t *line, int bins, uint32_t lo_hz, uint32_t span_hz, uint32_t hz);

/* ---- the card's lines (CSV) ----
 * kind,utc,t_s,lat,lon,s_db,scope_db,att,rf,bearing_deg
 * S,2026-12-16T14:46:55Z,12.0,41.714000,-72.727000,-12,34,0,255,
 * B,2026-12-16T14:47:10Z,27.0,41.714100,-72.727000,,,,,135
 * No UTC: utc empty; no position: lat and lon empty; no scope level:
 * scope_db empty. */
#define FOX_CSV_HEAD "kind,utc,t_s,lat,lon,s_db,scope_db,att,rf,bearing_deg\r\n"
#define FOX_LINE 96                     /* a line's room, its CR LF and 0 */
/* the line for a reading or a mark into @out (FOX_LINE): its length */
int fox_csv_pt(char *out, const struct fox_pt *p);
int fox_csv_mark(char *out, const struct fox_mark *m);
/* a line back (no CR LF needed): 'S' into *@p, 'B' into *@m, 0 the head
 * or not a line of ours */
int fox_csv_parse(const char *line, struct fox_pt *p, struct fox_mark *m);

#endif
