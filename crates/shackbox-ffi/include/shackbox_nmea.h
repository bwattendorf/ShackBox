/* GPS track logger, input side (shackbox-modes crates/nmea,
 * crates/shackbox-ffi/src/nmea_if.rs): NMEA 0183 bytes from the GPS in,
 * one checked fix a second out, each with the filter's verdict, plus the
 * rule for when a track file is full and its 8.3 name (TYYMMDDn.GPX).
 *
 * Only RMC and GGA are read (any talker: GP, GN, GL...); every sentence
 * must carry a good checksum. RMC and GGA of the same second are merged
 * (an RMC alone still gives a fix, without altitude). The filter refuses:
 * no fix, too few satellites or HDOP too high (when given), a time not
 * after the last accepted fix, and a jump faster than max_speed (5 jumps
 * in a row that agree with each other are taken as the new place).
 * Units are those of shackbox_track.h (branch cloud/gps-track): pass
 * accepted fixes to sbx_track_offer, and write its text where
 * sbx_gpslog_split_place says.
 *
 * PC-tested only, made-up NMEA; no real GPS receiver tried. One task;
 * integers and pointers only. */
#ifndef SHACKBOX_NMEA_H
#define SHACKBOX_NMEA_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_NMEA_VALID   1      /* flags: the receiver had a fix */
#define SBX_NMEA_HAS_ALT 2      /* flags: alt_dm is set */

#define SBX_NMEA_ACCEPT  0      /* verdicts */
#define SBX_NMEA_NOFIX   1
#define SBX_NMEA_POOR    2
#define SBX_NMEA_OLD     3
#define SBX_NMEA_JUMP    4

struct sbx_nmea_fix {
    uint32_t t;            /* UTC seconds since 1970 */
    int32_t  lat_e7;       /* 1e-7 degree, north positive */
    int32_t  lon_e7;       /* 1e-7 degree, east positive */
    int32_t  alt_dm;       /* decimetres above sea level (if HAS_ALT) */
    uint32_t speed_cms;    /* ground speed, cm/s */
    uint16_t ms;           /* milliseconds of the second */
    int16_t  course_cdeg;  /* 0..35999, -1 unknown */
    uint16_t hdop_x100;    /* 0xFFFF unknown */
    uint8_t  sats;         /* 0xFF unknown */
    uint8_t  flags;
    uint8_t  verdict;
    uint8_t  pad[3];
};                         /* 32 bytes */

/* Start again (each < 0: default HDOP 500 = 5.00, 4 sats, 10000 cm/s). */
void sbx_nmea_init(int max_hdop_x100, int min_sats, int max_speed_cms);
/* Feed n bytes; up to cap fixes to out. *used (may be NULL) gets the
 * bytes taken (fewer than n when out filled up: feed the rest next).
 * Returns the fixes written or -1. */
int  sbx_nmea_push(const uint8_t *bytes, int n, int *used, struct sbx_nmea_fix *out, int cap);
/* An RMC still waiting for its GGA. 1 if written. */
int  sbx_nmea_flush(struct sbx_nmea_fix *out);
/* lines, bad checksum, bad field, other sentences, too long, fixes */
void sbx_nmea_counts(uint32_t c[6]);

/* Track files: at most max_bytes (reserve kept for the end tags), a new
 * file each UTC day if per_day, .CSV names if csv else .GPX. Defaults
 * before the first call: 1000000, 64, per day, GPX. */
void sbx_gpslog_split_init(uint32_t max_bytes, uint32_t reserve, int per_day, int csv);
/* A piece of len bytes at time t is next. 0: append. 1: end the open
 * file, start name (13 bytes with the NUL), report its header's size with
 * sbx_gpslog_split_wrote, then write the piece. -1: name NULL. */
int  sbx_gpslog_split_place(uint32_t t, uint32_t len, char name[13]);
void sbx_gpslog_split_wrote(uint32_t n);
void sbx_gpslog_split_close(void);
/* After a restart: t's day file number index (0..35) is open with bytes. */
void sbx_gpslog_split_resume(uint32_t t, int index, uint32_t bytes);

#ifdef __cplusplus
}
#endif
#endif
