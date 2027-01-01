/* The repeater list of MENU > DV > DV MEMORY (rpt.c): \SHACKBOX\CONFIG\RPT.CSV on the
 * card, a text file the user writes on a computer. Nothing in Open705
 * writes it, and none comes with it: without the file the page says "No
 * RPT.CSV on the card".
 *
 *   # comments, blank lines and the header line are skipped
 *   NAME,CALL,GATEWAY,FREQUENCY,DUPLEX,OFFSET,MODE,GROUP,LAT,LON
 *   Example DV,N0CALL B,N0CALL G,145.500000,-,0.600000,DV,Club,45.000000,-75.000000
 *   Example FM,,,146.940000,-,0.600000,FM,Club,,
 *   Hotspot,W1AW C,,438.012500,,,DV,Home
 *
 * One repeater a line, fields by commas, no quotes, no commas inside a
 * field; spaces around a field are dropped:
 *   NAME       up to RPT_NAME characters, not empty;
 *   CALL       R1, the repeater and its module ("N0CALL B", "W1AW C", or with the
 *              module in position 8, "W1AW   C"; dv_cs.h's rules). Needed
 *              for DV; for FM may be empty;
 *   GATEWAY    R2 ("N0CALL G"); empty: CALL's with G in position 8;
 *   FREQUENCY  what the repeater sends (we receive on it), in MHz
 *              ("145.500000") or Hz (no '.');
 *   DUPLEX     "-", "+" or empty (simplex); "DUP-", "DUP+", "OFF" too;
 *   OFFSET     MHz (or Hz, no '.'), empty: 0. Kept for transmit, which
 *              Open705 does not do from here;
 *   MODE       DV or FM;
 *   GROUP      up to RPT_GROUP characters; empty: no group;
 *   LAT, LON   decimal degrees, north and east positive, up to 6
 *              decimals ("45.123456", "-75.5"); both or neither; may be
 *              left off the line (8 fields).
 * A line that is not right is skipped and counted; past RPT_N repeaters
 * the rest are counted as dropped. The file is read when the page opens,
 * up to RPT_FILE_MAX bytes.
 *
 * rpt.c has no card or screen access (the host tests run it:
 * tests/test_rpt.c); rpt_file.c reads the file in the remote task. */
#ifndef RPT_H
#define RPT_H

#include <stdint.h>
#include "sd_paths.h"

#define RPT_N        100
#define RPT_NAME     16
#define RPT_GROUP    12
#define RPT_FILE_MAX (16 * 1024)
#define RPT_LINE_MAX 160                /* a longer line is skipped */

struct rpt {
    char name[RPT_NAME + 1];
    char call[9], gw[9];                /* R1, R2 as the header holds them; "" for FM without */
    char group[RPT_GROUP + 1];
    uint32_t hz;                        /* the repeater's output */
    uint32_t offset_hz;
    int8_t duplex;                      /* -1, 0, +1 */
    int8_t mode;                        /* RADIO_DV or RADIO_FM */
    uint8_t has_pos;
    int32_t lat_e6, lon_e6;             /* degrees x 10^6, as gps.h */
};

struct rpt_count {
    int found;                          /* repeaters taken */
    int bad;                            /* lines skipped */
    int first_bad;                      /* the first of them, a line number from 1; 0 none */
    int dropped;                        /* good lines past RPT_N */
};

/* what reading gave */
enum { RPT_OK, RPT_NOFILE, RPT_EMPTY };

/* @text (NUL ended; 0: no file) into @list (@max entries at most): RPT_OK
 * with a repeater or more; RPT_EMPTY with none (an empty file, or only
 * comments and bad lines); RPT_NOFILE for no text. @c counted either way. */
int rpt_parse(const char *text, struct rpt *list, int max, struct rpt_count *c);

/* one line (no line end; @len characters) into @r: 1 a repeater, 0
 * skipped quietly (comment, blank, the header), -1 not right */
int rpt_line(const char *s, int len, struct rpt *r);

/* "DD.dddddd" degrees into @e6 (degrees x 10^6) within -@limit..@limit
 * degrees: 1, or 0 if it is not one */
int rpt_parse_deg(const char *s, int len, int limit, int32_t *e6);

/* from (lat1, lon1) to (lat2, lon2), degrees x 10^6, in km (rounded); good
 * to a few % for the distances to repeaters (flat-earth, cos(lat) from a
 * table), so for the NEAR order */
uint32_t rpt_km(int32_t lat1, int32_t lon1, int32_t lat2, int32_t lon2);

/* the distance in metres (good to a percent or so within 1000 km), and
 * into *@point (may be 0) the way there: 0 N, 1 NE .. 7 NW */
uint32_t rpt_metres(int32_t lat1, int32_t lon1, int32_t lat2, int32_t lon2, int *point);
/* @n entries of @list in order of distance from (@lat, @lon) into @order
 * (indexes into @list): those with a position nearest first, then those
 * without in the file's order. @km (n entries) gets each one's distance,
 * 0xFFFFFFFF without a position. */
void rpt_near(const struct rpt *list, int n, int32_t lat, int32_t lon, uint8_t *order, uint32_t *km);

#endif
