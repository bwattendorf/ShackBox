/* The GNSS receiver (gps.c). */
#ifndef GPS_H
#define GPS_H

#include <stdint.h>

/* a satellite, from GSV (where it is, how well it is heard) and GSA
 * (used for the position) */
enum { GPS_SYS_GPS, GPS_SYS_GLONASS, GPS_SYS_GALILEO, GPS_SYS_BEIDOU, GPS_SYS_QZSS, GPS_SYS_N };
struct gps_sat {
    uint16_t prn;               /* its number as NMEA gives it (GLONASS 65.., QZSS 193..) */
    uint16_t az;                /* azimuth, degrees from north */
    uint8_t sys;                /* GPS_SYS_* */
    uint8_t el;                 /* elevation, degrees */
    int8_t snr;                 /* dB-Hz; < 0 not heard */
    uint8_t used;               /* in the position */
};
#define GPS_SATS 40

struct gps_state {
    int on;                     /* powered, its UART on and the start commands sent */
    int answering;              /* it answered them */
    char version[40];           /* its answer to @GVI */
    /* from the NMEA sentences */
    int fix;                    /* RMC's status A: a position */
    int quality;                /* GGA's fix quality: 0 none, 1 GNSS, 2 DGNSS */
    int sats;                   /* GGA's satellites in use */
    int32_t lat_e6, lon_e6;     /* degrees x 10^6, north and east positive */
    int32_t alt_dm;             /* GGA's altitude above sea level, decimetres */
    uint32_t speed_cms;         /* RMC's speed over ground, cm/s; 0 when it gives none */
    int course_cdeg;            /* RMC's course over ground, 0.01 degree true; -1 none */
    int fix_type;              /* GSA: 1 none, 2 2D, 3 3D */
    int hdop_x10;               /* GGA's HDOP x 10; < 0 none */
    struct gps_sat sat[GPS_SATS];   /* the last second's satellites */
    int n_sat;
    unsigned cycle;             /* counts the seconds published (sat[] changed) */
    int in_view[5], heard[5];   /* GSV: satellites in view, with an SNR; GPS GLONASS Galileo BeiDou QZSS */
    int best_snr, best_snr_now; /* the strongest SNR, dB-Hz, of the last second (and this one) */
    int time_ok;                /* the time and date below are the receiver's */
    int hh, mm, ss;             /* UTC, from RMC */
    int day, month, year;       /* year 2000 + */
    uint32_t rmc_ms;            /* when the last RMC came, task ticks in ms */
    /* the last position good enough to send (gps_place) */
    int place;                  /* 0 none, 1 from up to 30 s ago, 2 now's */
    int32_t place_lat_e6, place_lon_e6;
    uint32_t place_ms;          /* when, task ticks in ms */
    /* counters, for "gps" */
    unsigned lines, bad_sums, overruns, rx_bytes;
    int raw;                    /* log every line it sends ("gps raw on") */
};

extern struct gps_state gps;

/* A position good enough to send: a 3D fix from five satellites or more. A
 * 2D fix assumes the height, and with three or four weak satellites nothing
 * shows that one is wrong: indoors three gave a place about 60 km off, with
 * an HDOP of 2.9 [radio, 2026-12-30]. */
#define GPS_GOOD_SATS 5
#define GPS_NOW_MS    2500              /* a second's place, one late sentence allowed */
#define GPS_HELD_MS   30000             /* the last good one: a weak fix comes and goes every few seconds */

static inline int gps_good(const struct gps_state *g)
{
    return g->on && g->fix && g->fix_type == 3 && g->sats >= GPS_GOOD_SATS;
}

/* time went on: @g's place is no longer now's, then too old */
static inline void gps_place_age(struct gps_state *g, uint32_t now)
{
    uint32_t age = now - g->place_ms;

    if (g->place)
        g->place = age > GPS_HELD_MS ? 0 : age > GPS_NOW_MS ? 1 : g->place;
}

/* a second's sentences are all in: its position kept, if it is good */
static inline void gps_place_step(struct gps_state *g, uint32_t now)
{
    if (gps_good(g)) {
        g->place_lat_e6 = g->lat_e6;
        g->place_lon_e6 = g->lon_e6;
        g->place_ms = now;
        g->place = 2;
    } else if (g->place) {
        g->place = 1;
        gps_place_age(g, now);
    }
}

static inline int gps_place_of(int least, int32_t *lat, int32_t *lon)
{
    const volatile struct gps_state *p = &gps;     /* the GPS task writes it */

    for (int k = 0; k < 3; k++) {
        int32_t la = p->place_lat_e6, lo = p->place_lon_e6;

        if (!p->on || p->place < least)
            return -1;
        if (la == p->place_lat_e6 && lo == p->place_lon_e6) {
            if ((la == 0 && lo == 0) || la < -90000000 || la > 90000000 || lo < -180000000 || lo > 180000000)
                return -1;
            *lat = la;
            *lon = lo;
            return 0;
        }
    }
    return -1;
}

/* its position for something that is sent, both words from one good fix: 0,
 * or -1 (off, no good fix now, off the globe, 0/0, or moving under us: ask
 * again) */
static inline int gps_place(int32_t *lat, int32_t *lon)
{
    return gps_place_of(2, lat, lon);
}

/* the same, or the last good one of up to GPS_HELD_MS ago */
static inline int gps_place_held(int32_t *lat, int32_t *lon)
{
    return gps_place_of(1, lat, lon);
}

void gps_init(void);            /* the GPS task (once, from APP.BIN); it waits for gps_set_on() */
void gps_set_on(int on);        /* switch the receiver on (started) or off (stopped, saved, unpowered) */
int gps_wanted(void);           /* what gps_set_on() last asked */
void gps_grid(char *out);       /* the Maidenhead locator, 6 characters ("FN03ab"); "" without a fix */
int gps_request(const char *cmd);   /* "@cmd" to it from another task; < 0: busy */
void gps_off_wait(uint32_t ms);  /* for the radio's power-off: positioning stopped and saved */
int gps_utc_minutes(void);      /* UTC minutes of the day, < 0 unknown */

#endif
