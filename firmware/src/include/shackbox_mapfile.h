/* Baked street-map files for ShackBox (shackbox-modes, crates/mapfile and
 * crates/shackbox-ffi/src/mapfile_if.rs; format: docs/MAP_FORMAT.md).
 *
 * Two sets of calls. The *2 / *_in calls (below) take both file versions,
 * including version 2 (tiled: zoom levels, coastline, a CRC per tile, made
 * by `mapbake --tiles`), and use working memory the caller lends; use them
 * in new code. The first three calls are version 1 only (a version 2 file
 * is refused with -3) and use about 1.3 kB of static memory.
 *
 * A map file is made on a PC by tools/mapbake from OpenStreetMap data and
 * copied to the SD card. The firmware gives size and read callbacks over the
 * file (FAT), checks it once with sbx_mapfile_open (header, length and a
 * CRC-32 over all of it), picks the file that covers the GPS position, and
 * draws it through the window set with sbx_map_set_view: each visible line
 * piece arrives already clipped and in screen pixels. A bad or cut file is
 * a negative code, never a crash.
 *
 * The map data is (c) OpenStreetMap contributors (ODbL): the screen showing
 * it must say so. Integers and pointers only. One task; the callbacks must
 * not call back into this interface. */
#ifndef SHACKBOX_MAPFILE_H
#define SHACKBOX_MAPFILE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sbx_mapsrc {
    uint32_t (*size)(void *ctx);                                           /* file size in bytes */
    uint32_t (*read)(void *ctx, uint32_t offset, uint8_t *buf, uint32_t n); /* bytes read */
    void *ctx;
};

struct sbx_mapinfo {
    int32_t  min_lat_e6, min_lon_e6, max_lat_e6, max_lon_e6;   /* the area, microdegrees */
    uint32_t step_e6;                                          /* microdegrees per grid unit */
    uint32_t records;
    uint32_t payload_len;
};

/* Line kinds in the segment callback (coast: version 2 files only, land on
 * the left of the line's direction). */
enum { SBX_MAP_ROAD_MINOR = 0, SBX_MAP_ROAD_MAJOR = 1, SBX_MAP_HIGHWAY = 2, SBX_MAP_WATER = 3, SBX_MAP_COAST = 4 };

/* Label kinds in the label callback: 0 a place of no stated size (version 1
 * files), 2 city, 3 town, 4 village, 5 hamlet (version 2). */
enum { SBX_MAP_LABEL_PLACE = 0, SBX_MAP_LABEL_CITY = 2, SBX_MAP_LABEL_TOWN = 3, SBX_MAP_LABEL_VILLAGE = 4, SBX_MAP_LABEL_HAMLET = 5 };

/* 0 and *info filled; or -1 short or cut, -2 not a map file, -3 unknown
 * version, -4 bad header, -5 checksum, -6 bad record, -7 bad arguments. */
int sbx_mapfile_open(const struct sbx_mapsrc *src, struct sbx_mapinfo *info);

/* Of n opened files, the smallest that covers the position: its index, or
 * -1. An entry that failed to open should have records == 0 (skipped). */
int sbx_mapfile_pick(const struct sbx_mapinfo *infos, uint32_t n, int32_t lat_e6, int32_t lon_e6);

/* Draw an opened file through the window of sbx_map_set_view. segment is
 * called for each visible line piece, label for each place name inside the
 * window (text is ASCII, not NUL-terminated, valid during the call only).
 * Either callback may be NULL. 0, or negative as above (-8: no window set).
 * A file that lies outside the window is not read at all. */
int sbx_mapfile_draw(const struct sbx_mapsrc *src, const struct sbx_mapinfo *info, void *ctx,
                      void (*segment)(void *ctx, uint8_t kind, int16_t x0, int16_t y0, int16_t x1, int16_t y1),
                      void (*label)(void *ctx, uint8_t kind, int16_t x, int16_t y, const uint8_t *text, uint8_t len));

/* ---- Both versions, working memory lent by the caller ---------------- */

/* A file of either version, as sbx_mapfile_open2 fills it. */
struct sbx_mapinfo2 {
    int32_t  min_lat_e6, min_lon_e6, max_lat_e6, max_lon_e6;   /* the area, microdegrees */
    uint32_t step_e6;                                          /* microdegrees per grid unit */
    uint8_t  version;                                          /* 1 or 2; 0 = not opened */
    uint8_t  nlevels;                                          /* zoom levels (1 for version 1) */
    uint8_t  credit_len;
    uint8_t  reserved;
    uint32_t level_min_m_per_px[4];                            /* a level is used from this scale up */
    uint8_t  level_shift[4];                                   /* tile side = 1 << shift grid units */
    uint8_t  level_kinds[4];                                   /* line kinds held (bit n = kind n) */
    uint8_t  level_labels[4];                                  /* label kinds held */
    uint32_t index_len, data_len;                              /* version 2 */
    uint32_t records, payload_len;                             /* version 1 */
    uint8_t  credit[64];                                       /* credit_len bytes of ASCII, not NUL-terminated */
};

/* What a draw did. */
struct sbx_mapstats {
    uint32_t level;    /* the zoom level drawn */
    uint32_t tiles;    /* tiles with data read */
    uint32_t bytes;    /* tile bytes checked and walked */
    uint32_t reads;    /* calls to the read callback */
};

/* Least working memory for the _in calls (1280 bytes). More is a bigger
 * read-ahead: a tile that fits is read from the card once, not twice. */
uint32_t sbx_mapfile_work_min(void);

/* Open a file of either version. Version 1: header, length and CRC over all
 * of it. Version 2: header (its CRC) and index (its CRC, offsets in order),
 * not the tiles; each tile is checked when it is read. 0 and *info filled,
 * or negative as sbx_mapfile_open. Show info->credit with the map. */
int sbx_mapfile_open2(const struct sbx_mapsrc *src, struct sbx_mapinfo2 *info);

/* Of n files, the smallest that covers the position: its index, or -1.
 * Entries with version == 0 (not opened) are skipped. */
int sbx_mapfile_pick2(const struct sbx_mapinfo2 *infos, uint32_t n, int32_t lat_e6, int32_t lon_e6);

/* The zoom level a window of m_per_px uses (0 for version 1). */
int sbx_mapfile_level(const struct sbx_mapinfo2 *info, uint32_t m_per_px);

/* Draw through the window of sbx_map_set_view, with work_len bytes at work
 * (at least sbx_mapfile_work_min(); not used by anything else during the
 * call). Version 2 reads only the tiles the window touches, at the level for
 * its scale, and refuses a damaged tile (-5) before drawing any of it
 * (pieces of earlier tiles may already have been drawn: redraw or show the
 * error). Callbacks as sbx_mapfile_draw, either may be NULL; stats may be
 * NULL. 0, or negative as above (-8 no window set, -9 work memory missing or
 * too small). */
int sbx_mapfile_draw_in(void *work, uint32_t work_len,
                        const struct sbx_mapsrc *src, const struct sbx_mapinfo2 *info, void *ctx,
                        void (*segment)(void *ctx, uint8_t kind, int16_t x0, int16_t y0, int16_t x1, int16_t y1),
                        void (*label)(void *ctx, uint8_t kind, int16_t x, int16_t y, const uint8_t *text, uint8_t len),
                        struct sbx_mapstats *stats);

/* Check every tile of a version 2 file (CRC and records); reads the whole
 * file, so do it once when a new file appears, not at every start. Version
 * 1 files were checked whole when opened. 0 or negative as above. */
int sbx_mapfile_verify_in(void *work, uint32_t work_len, const struct sbx_mapsrc *src, const struct sbx_mapinfo2 *info);

#ifdef __cplusplus
}
#endif
#endif
