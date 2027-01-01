/* Digital-voice network directory for ShackBox (shackbox-modes, crates/dvdir
 * and crates/shackbox-ffi/src/dvdir_if.rs): a browsable directory of DMR
 * masters, XLX, YSF, FCS, M17, P25, NXDN and D-STAR reflectors (plus D-STAR
 * repeaters and talk-group names) for the hotspot (MENU > DV > DV GW) and D-STAR
 * DR mode, so the operator picks a network instead of typing hosts.
 *
 * The firmware loads a validated DVDIR.BIN into a buffer it keeps alive,
 * then browses, searches, finds the nearest D-STAR repeaters and keeps
 * favourites. Read only: picking fills NET/SERVER/PORT/MODULE; nothing here
 * links a reflector or keys the radio, and the directory never holds a
 * password (the operator types it). Integers and pointers only; one task. */
#ifndef SHACKBOX_DVDIR_H
#define SHACKBOX_DVDIR_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Network/record kinds (must equal dvdir::Kind codes). */
#define SBX_DV_DMR        0   /* DMR master */
#define SBX_DV_XLX        1
#define SBX_DV_YSF        2
#define SBX_DV_M17        3
#define SBX_DV_P25        4
#define SBX_DV_NXDN       5
#define SBX_DV_XRF        6   /* D-STAR DExtra (the link ShackBox builds) */
#define SBX_DV_REF        7   /* D-STAR DPlus (not supported yet) */
#define SBX_DV_DCS        8   /* D-STAR DCS (not supported yet) */
#define SBX_DV_REPEATER   9   /* D-STAR repeater */
#define SBX_DV_TG         10  /* talk-group name */
#define SBX_DV_FCS        11  /* FCS (C4FM) reflector room (not supported yet) */

/* A kind's bit for a kind mask in sbx_dvdir_filter(). */
#define SBX_DV_BIT(kind)  (1u << (kind))

#define SBX_DVDIR_MAX_MATCH 256
#define SBX_DVDIR_MAX_NEAR  16
#define SBX_DVDIR_MAX_FAV   64

struct sbx_dv_entry {
    int32_t  kind;        /* SBX_DV_* */
    int32_t  supported;   /* 1 if ShackBox can link it, else grey it out */
    uint32_t number;      /* reflector/master/TG number, 0 if none */
    int32_t  port;        /* 0 = use the protocol's default port */
    int32_t  module;      /* D-STAR repeater module letter, else 0 */
    int32_t  lat_e7, lon_e7;
    int32_t  has_pos;     /* 1 if lat/lon are set */
    uint32_t dist_m;      /* set by a nearest search */
    int32_t  bearing;     /* degrees true, set by a nearest search */
    char     name[25];    /* NUL-terminated */
    char     host[65];
    char     loc[25];     /* location / country / description */
};

/* Open a DVDIR.BIN. Returns the entry count, or -1 for a bad file. `data`
 * must stay valid until the next open/close. */
int  sbx_dvdir_open(const char *data, int n);
void sbx_dvdir_close(void);
int  sbx_dvdir_count(void);
uint32_t sbx_dvdir_built_unix(void);         /* file age (Unix seconds), 0 unknown */
int  sbx_dvdir_get(int i, struct sbx_dv_entry *out);  /* 0, or -1 */

/* Set the filter; returns how many entries match (capped). kind_mask bits
 * are SBX_DV_BIT(SBX_DV_*) (0 = any). name/country are case-insensitive
 * substrings (NULL/empty = any). supported_only != 0 keeps linkable kinds. */
int  sbx_dvdir_filter(uint32_t kind_mask, const char *name, int name_n,
                      const char *country, int country_n, int supported_only);
int  sbx_dvdir_filtered_get(int j, struct sbx_dv_entry *out);  /* 0, or -1 */
int  sbx_dvdir_filtered_index(int j);   /* whole-directory index, or -1 */

/* Nearest D-STAR repeaters to a position (1e-7 deg). Returns the count
 * kept (<= SBX_DVDIR_MAX_NEAR), or -1. */
int  sbx_dvdir_nearest(int32_t lat_e7, int32_t lon_e7);
int  sbx_dvdir_nearest_get(int i, struct sbx_dv_entry *out);  /* 0, or -1 */

/* Favourites (DVFAV.BIN), by whole-directory entry index. */
int  sbx_dvfav_load(const char *data, int n);  /* count, or -1 */
void sbx_dvfav_clear(void);
int  sbx_dvfav_count(void);
int  sbx_dvfav_contains(int i);   /* 1/0, or -1 */
int  sbx_dvfav_toggle(int i);     /* 1 starred / 0 not, or -1 (full/bad) */
int  sbx_dvfav_write(char *buf, int cap);  /* bytes written, or -1 */

#ifdef __cplusplus
}
#endif

#endif
