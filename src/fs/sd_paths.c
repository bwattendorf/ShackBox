/* Where each kind of file lives on the card: see sd_paths.h */
#undef LOG_TAG                          /* (a host test may include this with a module) */
#define LOG_TAG "card"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"

#define MADE_ON 0x5D90                  /* 2026-12-16: the folders are made before any clock */

#define TOP (-1)                        /* a kind's folder right in \SHACKBOX */

static const struct {
    const char *name;                   /* in \SHACKBOX, or in its parent's folder */
    const char *old;                    /* in \IC-705; "": \IC-705 itself */
    int parent;                         /* TOP, or the kind whose folder holds it (made before it) */
} kinds[SDP_KINDS] = {
    [SDP_MAPS]    = { SDP_D_MAPS,    "",         TOP },
    [SDP_SPLASH]  = { SDP_D_SPLASH,  "",         TOP },
    [SDP_SSTV]    = { SDP_D_SSTV,    SSTV_DIR,   TOP },
    [SDP_RECORD]  = { SDP_D_RECORD,  REC_DIR,    TOP },
    [SDP_PICTURE] = { SDP_D_PICTURE, PIC_DIR,    TOP },
    [SDP_NAVTEX]  = { SDP_D_NAVTEX,  NAVTEX_DIR, TOP },
    [SDP_BBS]     = { SDP_D_BBS,     BBS_DIR,    TOP },
    [SDP_ACARS]   = { SDP_D_ACARS,   ACARS_DIR,  TOP },
    [SDP_POCSAG]  = { SDP_D_POCSAG, POCSAG_DIR, TOP },
    [SDP_AIS]     = { SDP_D_AIS,     AIS_DIR,    TOP },
    [SDP_CONFIG]  = { SDP_D_CONFIG,  "",         TOP },
    [SDP_LOGS]    = { SDP_D_LOGS,    "",         TOP },
    [SDP_DMM]     = { SDP_D_DMM,     DMM_DIR,    SDP_LOGS },
    [SDP_POTA]    = { SDP_D_POTA,    POTA_DIR,   SDP_LOGS },
    [SDP_FOX]     = { SDP_D_FOX,     FOX_DIR,    SDP_LOGS },
    [SDP_THEMES]  = { SDP_D_THEMES,  "",         TOP },
    [SDP_TRACK]   = { SDP_D_TRACK,   TRACK_DIR,  SDP_LOGS },
    [SDP_WINLINK] = { SDP_D_WINLINK, WL_DIR,     TOP },
    [SDP_MORSE]   = { SDP_D_MORSE,   MORSE_DIR,  TOP },
};

static const struct {
    const char *name;
    int kind;                           /* its folder: SDP_CONFIG or SDP_LOGS */
    int moved;                          /* copied from \IC-705 once (sdp_move) */
} file_tab[SDF_FILES] = {
    [SDF_MEMORY]  = { MEM_FILE,      SDP_CONFIG, 1 },
    [SDF_MPAD]    = { MPAD_FILE,     SDP_CONFIG, 1 },
    [SDF_DTMF]    = { DTMF_FILE,     SDP_CONFIG, 1 },
    [SDF_CALLLOG] = { CALL_LOG_FILE, SDP_CONFIG, 1 },
    [SDF_CHIRP]   = { CHIRP_FILE,    SDP_CONFIG, 1 },
    [SDF_HOME]    = { HOME_FILE,     SDP_CONFIG, 1 },
    [SDF_RPT]     = { RPT_FILE,      SDP_CONFIG, 1 },
    [SDF_DMM_CFG] = { DMM_FILE,      SDP_CONFIG, 1 },
    [SDF_SCANNER] = { SCAN_FILE,     SDP_CONFIG, 1 },
    [SDF_LAYOUT]  = { LAYOUT_FILE,   SDP_CONFIG, 1 },
    [SDF_KEYER]   = { KEYER_FILE,    SDP_CONFIG, 0 },
    [SDF_SCANLOG] = { SCAN_LOG,      SDP_LOGS,   0 },
    [SDF_REPEATER] = { REPEATER_FILE, SDP_CONFIG, 1 },
    [SDF_WINLINK] = { WINLINK_FILE,  SDP_CONFIG, 0 },
    [SDF_WLGW]    = { WLGW_FILE,     SDP_CONFIG, 0 },
    [SDF_PRESETS] = { PRESETS_FILE,  SDP_CONFIG, 0 },
    [SDF_WEATHER] = { WEATHER_FILE,  SDP_CONFIG, 0 },
    [SDF_LOOKUP]  = { LOOKUPS_FILE,  SDP_CONFIG, 0 },
};

static uint32_t ready;                  /* bit k: kind k's new folder, after sdp_start */
static volatile uint32_t file_new;      /* bit f: file f last found in its new folder */

static int bad_kind(int k)
{
    return k < 0 || k >= SDP_KINDS;
}

int sdp_start(void)
{
    uint32_t home, made[SDP_KINDS];
    int r;

    ready = 0;
    if (!ic705_dir)
        return E_NOCARD;                /* no card, or not ours: said already (card_open) */
    /* room for all its folders and more even where a cluster is 512 bytes
       (16 entries: int16.1's 15 folders and "." ".." did not fit) */
    if ((r = fat_mkdir_n(0, SDP_NEW_HOME, SDP_HOME_ENTRIES, MADE_ON, 0, &home))) {
        LOGW("%s not made: %s; files stay in %s", SDP_NEW_PATH, error_name(r), SDP_OLD_PATH);
        return r;
    }
    for (int k = 0; k < SDP_KINDS; k++) {
        /* (a parent comes before its folders in kinds[], so it was made) */
        uint32_t in = kinds[k].parent == TOP ? home : made[kinds[k].parent];
        char t[32];

        /* the first failure ends it: a card that fails once may fail each
         * time, after its time-out, and the start would wait for each */
        if ((r = fat_mkdir(in, kinds[k].name, MADE_ON, 0, &made[k]))) {
            sdp_path(k, SDP_AT_NEW, t, sizeof t);
            LOGW("%s not made: %s; it and the folders after it stay in %s", t, error_name(r), SDP_OLD_PATH);
            return r;
        }
        ready |= 1u << k;
    }
    return 0;
}

int sdp_ready(int k)
{
    return !bad_kind(k) && (ready >> k & 1);
}

int sdp_new_dir(int k, uint32_t *dir)
{
    uint32_t in, size;
    int r;

    if (bad_kind(k))
        return E_UNUSABLE;
    if (!ic705_dir)
        return E_NOCARD;
    if (kinds[k].parent != TOP)
        r = sdp_new_dir(kinds[k].parent, &in);
    else
        r = fat_find_in(0, SDP_NEW_HOME, 1, &in, &size);
    if (r)
        return r;
    return fat_find_in(in, kinds[k].name, 1, dir, &size);
}

int sdp_old_dir(int k, uint32_t *dir)
{
    uint32_t size;

    if (bad_kind(k))
        return E_UNUSABLE;
    if (!ic705_dir)
        return E_NOCARD;
    if (!kinds[k].old[0]) {
        *dir = ic705_dir;
        return 0;
    }
    return fat_find_in(ic705_dir, kinds[k].old, 1, dir, &size);
}

int sdp_write_dir(int k, uint16_t date, uint16_t time, uint32_t *dir)
{
    int r = sdp_new_dir(k, dir);

    if (r != E_NOFILE)
        return r;                       /* there (0), or no card, or the card failed */
    if (!kinds[k].old[0]) {
        *dir = ic705_dir;
        return 0;
    }
    return fat_mkdir(ic705_dir, kinds[k].old, date, time, dir);    /* as before there was \SHACKBOX */
}

int sdp_find(int k, const char *name, uint32_t *dir, uint32_t *cluster, uint32_t *size)
{
    uint32_t d;
    int r;

    if (!sdp_new_dir(k, &d) && !fat_find_in(d, name, 0, cluster, size)) {
        *dir = d;
        return 0;
    }
    if ((r = sdp_old_dir(k, &d)))
        return r;
    if ((r = fat_find_in(d, name, 0, cluster, size)))
        return r;
    *dir = d;
    return 0;
}

int sdp_each(int k, void (*fn)(const char *name, uint32_t size, int is_dir, void *ctx), void *ctx)
{
    uint32_t d;
    int r, listed = 0, first = 0;

    if (bad_kind(k))
        return E_UNUSABLE;
    if (!ic705_dir)
        return E_NOCARD;
    for (int at = 0; at < 2; at++) {
        r = at ? sdp_old_dir(k, &d) : sdp_new_dir(k, &d);
        if (r == E_NOFILE)
            continue;
        if (!r && !(r = fat_dir(d, fn, ctx)))
            listed++;
        else if (!first)
            first = r;
    }
    return listed ? 0 : first ? first : E_NOFILE;
}

int sdp_path(int k, int at, char *out, int size)
{
    if (bad_kind(k))
        return format(out, size, "?");
    if (at == SDP_AT_WRITE)
        at = sdp_ready(k) ? SDP_AT_NEW : SDP_AT_OLD;
    if (at == SDP_AT_NEW && kinds[k].parent != TOP)
        return format(out, size, "%s\\%s\\%s", SDP_NEW_PATH, kinds[kinds[k].parent].name, kinds[k].name);
    if (at == SDP_AT_NEW)
        return format(out, size, "%s\\%s", SDP_NEW_PATH, kinds[k].name);
    if (kinds[k].old[0])
        return format(out, size, "%s\\%s", SDP_OLD_PATH, kinds[k].old);
    return format(out, size, "%s", SDP_OLD_PATH);
}

/* @a is @b (upper case), @a in any case */
static int same_upper(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a >= 'a' && *a <= 'z' ? *a - 32 : *a) != *b)
            return 0;
    return *a == *b;
}

int sdp_kind_named(const char *name)
{
    for (int k = 0; name && k < SDP_KINDS; k++)
        if (same_upper(name, kinds[k].name))
            return k;
    return -1;
}

/* ---- single files (CONFIG, LOGS) */

static int bad_file(int f)
{
    return f < 0 || f >= SDF_FILES;
}

const char *sdp_file_name(int f)
{
    return bad_file(f) ? "?" : file_tab[f].name;
}

int sdp_file_moved(int f)
{
    return !bad_file(f) && file_tab[f].moved;
}

int sdp_file_kind(int f)
{
    return bad_file(f) ? -1 : file_tab[f].kind;
}

/* (only the remote task writes file_new, a word: the others only read it) */
static void found_at(int f, int is_new)
{
    uint32_t bit = 1u << f;

    file_new = is_new ? file_new | bit : file_new & ~bit;
}

int sdp_file_dir(int f, uint32_t *dir)
{
    uint32_t d, c, s;
    int r, is_new;

    if (bad_file(f))
        return E_UNUSABLE;
    if (!ic705_dir)
        return E_NOCARD;
    r = sdp_new_dir(file_tab[f].kind, &d);
    if (r && r != E_NOFILE)
        return r;                       /* the card failed */
    is_new = !r;
    if (is_new && file_tab[f].moved) {
        r = fat_find_in(d, file_tab[f].name, 0, &c, &s);
        if (r == E_NOFILE) {            /* not in the new folder: still in \IC-705? */
            r = fat_find_in(ic705_dir, file_tab[f].name, 0, &c, &s);
            if (!r)
                is_new = 0;             /* not moved (the card was full, or failed): used there */
            else if (r != E_NOFILE)
                return r;
        } else if (r) {
            return r;
        }
    }
    *dir = is_new ? d : ic705_dir;
    found_at(f, is_new);
    return 0;
}

int sdp_file_path(int f, char *out, int size)
{
    if (bad_file(f))
        return format(out, size, "?");
    if (file_new >> f & 1)
        return format(out, size, "%s\\%s\\%s", SDP_NEW_PATH, kinds[file_tab[f].kind].name, file_tab[f].name);
    return format(out, size, "%s\\%s", SDP_OLD_PATH, file_tab[f].name);
}

#undef LOG_TAG
