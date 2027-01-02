/* Winlink gateway (RMS) list for ShackBox (crates/wlgw and
 * crates/shackbox-ffi/src/wlgw_if.rs; formats in docs/WINLINK_GATEWAYS.md).
 *
 * Get it: download Winlink's GatewayStatus answer (its web API, with
 * ShackBox's own access key) and pass the body through sbx_wlgw_import_*
 * as it arrives; the records come back to append to a new card file
 * (e.g. \SHACKBOX\CONFIG\WLGW.NEW after a 32-byte gap), the header last;
 * rename it over WLGW.BIN only when import_finish succeeds.
 * Use it: sbx_wlgw_query_begin at the GPS position, feed the card file
 * in any pieces, query_finish, then sbx_wlgw_get 0..n-1 (nearest first).
 * Show the list's age from the fetch time. Picking a gateway tunes
 * nothing by itself. No connecting, no transmitting here. Integers and
 * pointers only; one task. PC-tested only. */
#ifndef SHACKBOX_WLGW_H
#define SHACKBOX_WLGW_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* modem families (from the list's SupportedModes text) */
#define SBX_WLGW_PACKET        0
#define SBX_WLGW_PACTOR        1
#define SBX_WLGW_ARDOP         2
#define SBX_WLGW_VARA_HF       3
#define SBX_WLGW_VARA_FM       4
#define SBX_WLGW_ROBUST_PACKET 5
#define SBX_WLGW_WINMOR        6
#define SBX_WLGW_OTHER         7

/* flags */
#define SBX_WLGW_F_PUBLIC        1  /* open to everybody: service code PUBLIC, or only a modem's name */
#define SBX_WLGW_F_POS_FROM_GRID 2  /* placed at its grid square's centre */
#define SBX_WLGW_F_NO_POS        4  /* never returned by a search */
#define SBX_WLGW_F_FM            8  /* FM channel of an HF modem */
#define SBX_WLGW_F_CENTRE       16  /* SBX_WLGW_OTHER, freq_hz the signal's centre */

/* band_mask bits */
#define SBX_WLGW_BAND_160M (1u << 0)
#define SBX_WLGW_BAND_80M  (1u << 1)
#define SBX_WLGW_BAND_60M  (1u << 2)
#define SBX_WLGW_BAND_40M  (1u << 3)
#define SBX_WLGW_BAND_30M  (1u << 4)
#define SBX_WLGW_BAND_20M  (1u << 5)
#define SBX_WLGW_BAND_17M  (1u << 6)
#define SBX_WLGW_BAND_15M  (1u << 7)
#define SBX_WLGW_BAND_12M  (1u << 8)
#define SBX_WLGW_BAND_10M  (1u << 9)
#define SBX_WLGW_BAND_6M   (1u << 10)
#define SBX_WLGW_BAND_2M   (1u << 11)
#define SBX_WLGW_BAND_70CM (1u << 12)

#define SBX_WLGW_HEADER_LEN 32
#define SBX_WLGW_RECORD_LEN 56     /* written; files of 44 (before the modem's name) are read too */
#define SBX_WLGW_MODEM      13     /* a modem's name with its NUL */

struct sbx_wlgw {
    int32_t  lat_e7, lon_e7;
    uint32_t freq_hz;     /* as listed (signal centre for HF sound-card modes) */
    uint32_t dial_hz;     /* what to set the dial to */
    uint32_t last_seen;   /* Unix s UTC, 0 unknown */
    uint32_t dist_m;
    int32_t  bearing;     /* degrees true from the radio */
    int32_t  family;      /* SBX_WLGW_* */
    int32_t  param;       /* packet baud; ARDOP/VARA HF/WINMOR Hz; VARA FM 1 wide; Pactor top level */
    int32_t  mode_code;   /* the list's numeric Mode, -1 none */
    int32_t  flags;       /* SBX_WLGW_F_* */
    int32_t  hour_from, hour_to;  /* operating hours UTC, -1 unknown */
    char     call[13];    /* NUL-terminated */
    char     grid[7];
    char     modem[SBX_WLGW_MODEM];  /* ARDOP, VARA, PACKET ..; SBX_WLGW_OTHER: as the list gives it */
};

/* Import (records go out through emit, SBX_WLGW_RECORD_LEN bytes each) */
typedef void (*sbx_wlgw_emit)(void *ctx, const uint8_t *rec, int len);
void sbx_wlgw_import_begin(void);
int  sbx_wlgw_import_feed(const uint8_t *data, int len, sbx_wlgw_emit emit, void *ctx); /* records, or -1 */
/* records, or -1 not whole JSON, -2 no gateway list, -3 API error */
int  sbx_wlgw_import_finish(uint32_t fetched_unix, uint8_t header[SBX_WLGW_HEADER_LEN],
                            int *gateways, int *dropped);
int  sbx_wlgw_api_error(char *out, int cap);

/* Search (the 16 nearest kept) */
int  sbx_wlgw_query_begin(int32_t lat_e7, int32_t lon_e7, uint32_t max_km, uint32_t band_mask,
                          uint32_t family_mask, uint32_t now_unix, uint32_t max_age_s,
                          int public_only);   /* 0, or -1 bad position */
int  sbx_wlgw_query_modem(const char *name);   /* then, only this modem ("" any): 0, or -1 */
int  sbx_wlgw_query_feed(const uint8_t *data, int len);  /* 0, or -1 bad file */
/* found (0..16), or -1 cut short, -2 not a gateway file, -3 damaged, -4 too long */
int  sbx_wlgw_query_finish(uint32_t *fetched, int *total);
/* the i-th name of the list's SBX_WLGW_OTHER modems, for a filter: length, or -1 past the last */
int  sbx_wlgw_query_other(int i, char *out, int cap);
int  sbx_wlgw_get(int i, struct sbx_wlgw *out);   /* 0, or -1 */

/* Over the air: a catalog request message (To INQUIRY, Subject REQUEST,
 * this body). The reply's format is not published: not parsed yet. */
#define SBX_WLGW_INQUIRY    "INQUIRY"
#define SBX_WLGW_REQUEST    "REQUEST"
#define SBX_WLGW_PUB_PACTOR "PUB_PACTOR"
int  sbx_wlgw_catalog_body(const char *item, uint8_t *out, int cap);  /* length, -1 bad item, -2 too small */

#ifdef __cplusplus
}
#endif

#endif
