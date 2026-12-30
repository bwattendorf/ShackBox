/* D-STAR position reports in the slow data (dprs.c): read, and our own line made (dprs_make).
 *
 * The slow data's "simple data" blocks (mini header 0x31..0x35: 1..5
 * characters, JARL D-STAR standard STD 7.0, 6.1.3 and 6.2) carry a
 * stream of text lines, each ended by a carriage return (line feeds
 * dropped). Two kinds give a position:
 *
 * - GPS-A, D-PRS (STD 7.0, 6.8; Pete Loveall AE5PL, "APRS and D-STAR =
 *   D-PRS", 2007): "$$CRCxxxx,SRC>DEST,PATH:payload", the CRC four hex
 *   digits of the CCITT CRC (as the radio header's P_FCS: reflected
 *   0x1021, from 0xFFFF, inverted) over everything after the comma up to
 *   and including the carriage return; the payload an APRS position
 *   (APRS Protocol Reference 1.0.1, chapters 8 and 9: '!', '=', '/', '@';
 *   plain or compressed).
 * - GPS (STD 7.0, 6.7; AE5PL): NMEA sentences as the GPS gave them
 *   ($xxGGA, $xxRMC, $xxGLL, each with its *hh XOR checksum), then the
 *   radio's identification line, "CALLSIGN,MESSAGE" (8 + 1 + 20).
 *
 * Nothing on the air checks these lines but their own CRC or checksum, so
 * a line is used only when that matches, and a line that frames were lost
 * from (dprs_gap) is dropped whole. Positions only: nothing here sends,
 * keeps or writes what it heard (sending: app/dprs_tx.h). Pure: no RTOS, no OS. */
#ifndef DPRS_H
#define DPRS_H

#include <stdint.h>

#define DPRS_LINE 128                   /* the longest line kept (an APRS line, NMEA's 82) */
#define DPRS_CALL 12                    /* 11 characters and the 0, as the world map's */

enum { DPRS_GPSA = 1, DPRS_NMEA = 2 };

struct dprs_pos {
    char call[DPRS_CALL];               /* the station: its header's MY call, else the report's */
    int32_t lat_e6, lon_e6;             /* degrees x 1e6, north and east positive */
    uint8_t kind;                       /* DPRS_GPSA, DPRS_NMEA */
    char sym[2];                        /* GPS-A: the APRS symbol's table and code; else 0 0 */
};

typedef struct {
    char line[DPRS_LINE];
    uint8_t n;                          /* characters in line */
    uint8_t bad;                        /* the line lost something: dropped at its end */
    /* GPS mode: a fix waiting for a call (no header, no identification line yet) */
    uint8_t fix;
    int32_t fix_lat, fix_lon;
    char ident[DPRS_CALL];              /* this transmission's identification line's call */
    /* counters */
    uint32_t lines, crc_bad, sum_bad, no_pos, gaps;
} dprs_rx;

void dprs_init(dprs_rx *d);
/* a new transmission (a header, the end, the signal lost): all forgotten */
void dprs_reset(dprs_rx *d);
/* voice frames were lost: the line being put together is dropped */
void dprs_gap(dprs_rx *d);
/* A 6-byte slow data block (its mini header first). @my_call: the
 * header's MY call ("" if no header was read). 1 and *out: a position
 * (the last, if the block ended two lines); else 0. */
int dprs_block(dprs_rx *d, const uint8_t blk[6], const char *my_call, struct dprs_pos *out);
/* the same for a character at a time (dprs_block's work) */
int dprs_char(dprs_rx *d, uint8_t c, const char *my_call, struct dprs_pos *out);

/* the pieces, for the tests: each 0 when good, else -1 */
uint16_t dprs_crc(const char *s, int n);                /* the GPS-A CRC */
/* a whole GPS-A line (no carriage return): the source call, the position */
int dprs_gpsa(const char *line, int n, char call[DPRS_CALL], int32_t *lat_e6, int32_t *lon_e6, char sym[2]);
/* an APRS information field: a position report's place and symbol */
int dprs_aprs_pos(const char *info, int n, int32_t *lat_e6, int32_t *lon_e6, char sym[2]);
/* an NMEA sentence ($ to the checksum): GGA, RMC or GLL with a fix */
int dprs_nmea(const char *s, int n, int32_t *lat_e6, int32_t *lon_e6);

/* Our own GPS-A line, as dprs_gpsa() reads it: "$$CRCxxxx,CALL>APZ705,
 * DSTAR*:!DDMM.mmN/DDDMM.mmW[comment" and the carriage return. @call: the
 * D-STAR MY call; spaces inside it become one '-' (AE5PL's way). @sym: the
 * symbol's table and code. @comment: "" none; what is not printable, a
 * space. The length (no NUL counted), or 0: a call D-PRS has no way to
 * write, a place off the globe, or longer than DPRS_TX_MAX. */
#define DPRS_TX_MAX 100                 /* two superframes of the slow data */
int dprs_make(char out[DPRS_TX_MAX + 1], const char *call, int32_t lat_e6, int32_t lon_e6, const char sym[2],
              const char *comment);

#endif
