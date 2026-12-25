/* AIS's pure parts (ais_msg.c), no FreeRTOS or LVGL, so the host test
 * (tests/test_ais_msg.c) can take them apart:
 *
 * - the ships heard: a table of AIS_SHIPS by MMSI, each message's fields
 *   merged in (positions from types 1, 2, 3 and 18; name, call sign and
 *   ship type from 5 and 24); full, the one heard longest ago makes room;
 * - a ship as the list's row (MMSI, name, position, course, speed, age);
 * - where a ship goes on the radar: metres east and north of us, and
 *   pixels at a scale (flat-earth near us: good to a few tenths of a per
 *   cent at VHF ranges, no floats or libm);
 * - when AIS.TXT is full and goes to AIS1.TXT.
 *
 * The decoder (shackbox-modes, include/shackbox_ais.h) gives positions in
 * 1/10000 of a minute, speed in tenths of a knot, course in tenths of a
 * degree. Receive only: nothing here keys or transmits. */
#ifndef AIS_MSG_H
#define AIS_MSG_H

#include <stdint.h>
#include "shackbox_ais.h"

#define AIS_SHIPS     32                /* ships kept while the page is open */
#define AIS_NAME      21                /* 20 characters and the 0 */
#define AIS_CALL      8
#define AIS_FILE_MAX  (256u * 1024u)    /* AIS.TXT at most; then it becomes AIS1.TXT */
#define AIS_NMEA      200               /* one message's !AIVDM lines (type 5: two) */
#define AIS_A_HZ      161975000u        /* channel A (87B) */
#define AIS_B_HZ      162025000u        /* channel B (88B) */
#define AIS_NO_SOG    1023
#define AIS_NO_COG    3600
#define AIS_NO_HDG    511

struct ais_ship {
    uint32_t mmsi;                      /* 0: a free place */
    uint32_t heard;                     /* the caller's clock (s) when last heard */
    uint32_t msgs;                      /* messages heard from it */
    int32_t lat, lon;                   /* 1/10000 minute, with has_pos */
    uint16_t sog;                       /* 1/10 knot, AIS_NO_SOG none */
    uint16_t cog;                       /* 1/10 degree, AIS_NO_COG none */
    uint16_t heading;                   /* degrees, AIS_NO_HDG none */
    uint8_t has_pos;
    uint8_t status;                     /* navigational status, 15 none */
    uint8_t ship_type;                  /* 0 unknown */
    uint8_t cls;                        /* 'A', 'B' or '?' (a base station, an aid: other types) */
    uint8_t last_type;
    char name[AIS_NAME];
    char call[AIS_CALL];
};

struct ais_table {
    struct ais_ship s[AIS_SHIPS];
};

void ais_table_clear(struct ais_table *t);
/* a message in (heard at @now): its ship's index, -1 if it is not one (MMSI 0) */
int ais_table_put(struct ais_table *t, const struct sbx_ais_msg *m, uint32_t now);
/* the ships kept, newest first, into @order; how many */
int ais_table_order(const struct ais_table *t, uint8_t order[AIS_SHIPS]);

/* "44 39.123N 063 34.567W" ("" with no position) */
void ais_pos_text(char *out, int cap, int32_t lat, int32_t lon);
/* the list's row: MMSI (9 digits), name (or the call sign, or "-"),
 * position ("---" none), course in degrees and speed in knots ("123 12.3",
 * "---" unknown), age */
struct ais_cols {
    char mmsi[10], name[AIS_NAME], pos[24], course[12], age[8];
};
void ais_cols(struct ais_cols *c, const struct ais_ship *s, uint32_t now);
/* "45s", "12m", "3h", "2d" */
void ais_age_text(char *out, int cap, uint32_t s);

/* metres east (@e) and north (@n) of us (@own_lat_e6, @own_lon_e6:
 * degrees x 10^6, gps.h's) to a position in 1/10000 minute; 0, or -1
 * if it is too far for the flat earth (over 500 km) */
int ais_offset(int32_t own_lat_e6, int32_t own_lon_e6, int32_t lat, int32_t lon, int32_t *e, int32_t *n);
/* the cosine of a latitude (1/10000 minute) times 32768 */
int32_t ais_cos_q15(int32_t lat);
/* the distance of @e, @n metres */
uint32_t ais_dist(int32_t e, int32_t n);
/* its bearing, degrees true 0..359 (0 for 0, 0); within half a degree */
int ais_bearing(int32_t e, int32_t n);

/* 1: a file of @size bytes is to become AIS1.TXT before @add more are
 * appended (it would pass AIS_FILE_MAX; an empty one never) */
int ais_rotate_due(uint32_t size, uint32_t add);

#endif
