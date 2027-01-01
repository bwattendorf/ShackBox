/* Repeater directory by GPS for ShackBox (shackbox-modes, crates/repeaters
 * and crates/shackbox-ffi/src/rptdir_if.rs). The user's own repeater list,
 * a CSV file on the card (format: docs/REPEATERS.md; no list is shipped),
 * is fed one line at a time; the 16 nearest to the radio's position are
 * kept, optionally only chosen bands and modes, within a distance, and
 * ahead of the course. Read only: picking a repeater tunes nothing by
 * itself. PC-tested only. Integers and pointers only; one task. */
#ifndef SHACKBOX_RPTDIR_H
#define SHACKBOX_RPTDIR_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_RPT_FM    0
#define SBX_RPT_NFM   1
#define SBX_RPT_DV    2   /* D-STAR */
#define SBX_RPT_DMR   3
#define SBX_RPT_YSF   4   /* C4FM */
#define SBX_RPT_P25   5
#define SBX_RPT_NXDN  6
#define SBX_RPT_M17   7
#define SBX_RPT_OTHER 8

#define SBX_RPT_BAND_10M  (1u << 0)
#define SBX_RPT_BAND_6M   (1u << 1)
#define SBX_RPT_BAND_2M   (1u << 2)
#define SBX_RPT_BAND_125CM (1u << 3)
#define SBX_RPT_BAND_70CM (1u << 4)

#define SBX_RPT_NO_DIST 0xFFFFFFFFu

struct sbx_rpt {
    uint32_t out_khz;     /* what the radio listens to */
    int32_t  offset_khz;  /* input - output */
    int32_t  tone_dhz;    /* CTCSS, 0.1 Hz; 0 none */
    int32_t  dcs;         /* 0 none */
    int32_t  mode;        /* SBX_RPT_* */
    int32_t  lat_e7, lon_e7;  /* nothing when dist_m is SBX_RPT_NO_DIST */
    uint32_t dist_m;      /* SBX_RPT_NO_DIST: the list gives no position; these come last */
    int32_t  bearing;     /* degrees true from the radio */
    char     call[11];    /* NUL-terminated */
    char     name[25];
};

int  sbx_rptdir_begin(int32_t lat_e7, int32_t lon_e7, uint32_t max_km, uint32_t band_mask,
                      uint32_t mode_mask, int course_deg, int cone_deg);  /* 0, or -1 */
void sbx_rptdir_line(const char *line, int n);
int  sbx_rptdir_count(void);
int  sbx_rptdir_get(int i, struct sbx_rpt *out);   /* 0, or -1 */
void sbx_rptdir_stats(int *lines, int *errors);

#ifdef __cplusplus
}
#endif

#endif
