/* Time zone and daylight-saving lookup for ShackBox's automatic UTC
 * offset (shackbox-modes, crates/tz and crates/shackbox-ffi/src/tz_if.rs).
 *
 * TZ.BIN (crates/tz/data, made by tools/tzbake from Natural Earth's
 * public-domain maps, about 190 kB; format docs/TZ_FORMAT.md) goes on the
 * SD card. sbx_tz_open checks it once (reads it all for the CRC); a
 * lookup from the GPS position reads a few hundred bytes and gives the
 * standard offset and the daylight-saving rule; sbx_tz_offset gives the
 * offset in force at a UTC time. Built-in rules: US/Canada, EU,
 * south-east Australia, New Zealand; other places that change their
 * clocks give their standard offset with known = 0. The table is coarse
 * (about 10 km): near a zone line keep the manual offset available.
 * Tested on the PC only. Integers and pointers only; one task. */
#ifndef SHACKBOX_TZ_H
#define SHACKBOX_TZ_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sbx_tzsrc {
    uint32_t (*size)(void *ctx);                                           /* file size in bytes */
    uint32_t (*read)(void *ctx, uint32_t offset, uint8_t *buf, uint32_t n); /* bytes read */
    void *ctx;
};

#define SBX_TZ_RULE_NONE    0
#define SBX_TZ_RULE_US      1
#define SBX_TZ_RULE_EU      2
#define SBX_TZ_RULE_AU      3
#define SBX_TZ_RULE_NZ      4
#define SBX_TZ_RULE_UNKNOWN 255

struct sbx_tz_zone {
    int32_t std_min;   /* standard offset, minutes east of UTC */
    int32_t rule;      /* SBX_TZ_RULE_* */
};

struct sbx_tz_offset {
    int32_t minutes;   /* in force now, minutes east of UTC */
    int32_t dst;       /* 1 in summer time */
    int32_t known;     /* 0: the place's rule is not built in */
};

/* 0, or -1 not a table, -2 damaged, -3 read failed. */
int sbx_tz_open(const struct sbx_tzsrc *src);
/* Microdegrees. 0, or -3 read failed, -4 damaged row, -5 not opened. */
int sbx_tz_lookup(const struct sbx_tzsrc *src, int32_t lat_udeg, int32_t lon_udeg, struct sbx_tz_zone *out);
/* unix: seconds since 1970 UTC. 0, or -1 for a bad zone. */
int sbx_tz_offset(const struct sbx_tz_zone *zone, int64_t unix, struct sbx_tz_offset *out);

#ifdef __cplusplus
}
#endif

#endif
