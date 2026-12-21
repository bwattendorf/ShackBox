/* One-tap activity presets for ShackBox (shackbox-modes, crates/presets
 * and crates/shackbox-ffi/src/preset_if.rs; file format in
 * docs/PRESETS.md). The preset file (\SHACKBOX\CONFIG\PRESETS.TXT) is fed
 * one line at a time; bad lines are skipped and reported by line number.
 * A preset only tunes (frequency, mode, filter, a few mode settings) and
 * names the page to open: struct sbx_preset has NO transmit, PTT, power or
 * transmit-enable field, and applying one must never touch them.
 * PC-tested only. Integers and pointers only; one task.
 *
 * The list lives in a "work" area the caller lends (sbx_preset_work_size()
 * bytes, about 3 kB, any alignment; from its heap while the PRESETS page is
 * open), not in this library's static. sbx_preset_work_init makes it an
 * empty list (0, -1 mem is NULL, -2 len too short); sbx_preset_work_done
 * before it is freed. A work not made, or done: the int calls return
 * SBX_PRESET_BAD_WORK (sbx_preset_stats_in gives 0 and 0), the void ones
 * do nothing. */
#ifndef SHACKBOX_PRESETS_H
#define SHACKBOX_PRESETS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_PRESET_MAX 32

/* mode: the firmware's RADIO_* codes (drivers/radio.h) */
#define SBX_PRESET_MODE_LSB    0
#define SBX_PRESET_MODE_USB    1
#define SBX_PRESET_MODE_CW     2
#define SBX_PRESET_MODE_CWR    3
#define SBX_PRESET_MODE_RTTY   4
#define SBX_PRESET_MODE_AM     5
#define SBX_PRESET_MODE_FM     6
#define SBX_PRESET_MODE_WFM    7
#define SBX_PRESET_MODE_DV     8   /* D-STAR */
#define SBX_PRESET_MODE_DMR    9
#define SBX_PRESET_MODE_YSF    10
#define SBX_PRESET_MODE_P25    11
#define SBX_PRESET_MODE_M17    12
#define SBX_PRESET_MODE_NXDN48 13
#define SBX_PRESET_MODE_NXDN96 14

/* page opened */
#define SBX_PRESET_PAGE_MAIN    0
#define SBX_PRESET_PAGE_FT8     1
#define SBX_PRESET_PAGE_FT4     2
#define SBX_PRESET_PAGE_WSPR    3
#define SBX_PRESET_PAGE_KEYER   4
#define SBX_PRESET_PAGE_RTTY    5
#define SBX_PRESET_PAGE_PSK     6
#define SBX_PRESET_PAGE_APRS    7
#define SBX_PRESET_PAGE_WINLINK 8
#define SBX_PRESET_PAGE_POTA    9
#define SBX_PRESET_PAGE_SSTV    10
#define SBX_PRESET_PAGE_RPTDIR  11
#define SBX_PRESET_PAGE_SAT     12
#define SBX_PRESET_PAGE_SCANNER 13
#define SBX_PRESET_PAGE_CLOCK   14
#define SBX_PRESET_PAGE_DV      15

/* why a line was refused (returned negated) */
#define SBX_PRESET_E_TOO_LONG      1
#define SBX_PRESET_E_FIELDS        2
#define SBX_PRESET_E_NAME          3
#define SBX_PRESET_E_FREQ          4
#define SBX_PRESET_E_MODE          5
#define SBX_PRESET_E_FILTER        6
#define SBX_PRESET_E_PAGE          7
#define SBX_PRESET_E_SETTING       8   /* not key=value */
#define SBX_PRESET_E_UNKNOWN_KEY   9   /* tx=, power=, ptt= ... are never known */
#define SBX_PRESET_E_VALUE         10
#define SBX_PRESET_E_REPEATED      11
#define SBX_PRESET_E_DUPLICATE     12
#define SBX_PRESET_E_FULL          13

/* why sbx_preset_check refused (returned negated); refused, never clamped */
#define SBX_PRESET_R_NO_LIMITS     1
#define SBX_PRESET_R_OUT_OF_BAND   2
#define SBX_PRESET_R_INPUT_OUT     3   /* repeater input (freq + duplex) */
#define SBX_PRESET_BAD_ARG       (-100)
#define SBX_PRESET_BAD_WORK      (-99)  /* a work not made, or done */

struct sbx_preset {
    uint32_t freq_hz;
    int32_t  mode;           /* SBX_PRESET_MODE_* */
    int32_t  filter;         /* 1..3 */
    int32_t  page;           /* SBX_PRESET_PAGE_* */
    int32_t  ft8_offset_hz;  /* -1 not set */
    int32_t  cw_wpm;         /* -1 not set */
    int32_t  cw_pitch_hz;    /* -1 not set */
    int32_t  duplex_hz;      /* 0 not set; repeater input minus output */
    int32_t  tone_dhz;       /* 0 not set; CTCSS in 0.1 Hz */
    int32_t  dcs;            /* 0 not set; 23 = code 023 */
    char     name[25];       /* NUL-terminated */
    char     aprs_path[41];  /* NUL-terminated, "" not set */
};

uint32_t sbx_preset_work_size(void);
int  sbx_preset_work_init(void *mem, uint32_t len);
void sbx_preset_work_done(void *work);

void sbx_preset_clear_in(void *work);
int  sbx_preset_defaults_in(void *work);              /* how many */
int  sbx_preset_line_in(void *work, const char *line, int n); /* 1 added, 0 comment/blank, -SBX_PRESET_E_* */
int  sbx_preset_count_in(void *work);
void sbx_preset_stats_in(void *work, int *lines, int *errors);
int  sbx_preset_report_in(void *work, int k, int *line, int *code); /* k-th refused line (k < 8): 0, or -1 */
int  sbx_preset_get_in(void *work, int i, struct sbx_preset *out);  /* 0, or -1 */
int  sbx_preset_set_in(void *work, int i, const struct sbx_preset *p); /* i == count appends: 0, or -SBX_PRESET_E_* */
int  sbx_preset_remove_in(void *work, int i);         /* 0, or -1 */
int  sbx_preset_write_in(void *work, int i, char *out, int cap); /* one file line, NUL-terminated: length, or -1 */
int  sbx_preset_header(char *out, int cap);            /* the file's first line: length, or -1 */
/* limits: n pairs {lo_hz, hi_hz}, inclusive, at most 32 */
int  sbx_preset_check_in(void *work, int i, const uint32_t *limits, int n); /* 0, -SBX_PRESET_R_*, or SBX_PRESET_BAD_ARG */
int  sbx_preset_add_nearest_in(void *work, int max);  /* from the last sbx_rptdir search: how many added */

#ifdef __cplusplus
}
#endif

#endif
