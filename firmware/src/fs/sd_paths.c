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
    [SDP_DSC]     = { SDP_D_DSC,     DSC_DIR,    TOP },
    [SDP_BOOK]    = { SDP_D_BOOK,    SDP_D_BOOK, SDP_LOGS },
    [SDP_IMPORT]  = { SDP_D_IMPORT,  SDP_D_IMPORT, SDP_LOGS },
    [SDP_TQ8]     = { SDP_D_TQ8,     "",         SDP_CONFIG },
    [SDP_FONTS]   = { SDP_D_FONTS,   "",         TOP },
    [SDP_ICONS]   = { SDP_D_ICONS,   "",         TOP },
    [SDP_SCAN]    = { SDP_D_SCAN,    "",         SDP_CONFIG },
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
    [SDF_TRANSVERT] = { TRANSVERT_FILE, SDP_CONFIG, 0 },
    [SDF_WEATHER] = { WEATHER_FILE,  SDP_CONFIG, 0 },
    [SDF_LOOKUP]  = { LOOKUPS_FILE,  SDP_CONFIG, 0 },
    [SDF_MEMEXT]  = { MEMEXT_FILE,   SDP_CONFIG, 0 },
    [SDF_STATIONS] = { STATIONS_FILE, SDP_CONFIG, 1 },
    [SDF_HEARD]   = { HEARD_FILE,    SDP_CONFIG, 0 },
    [SDF_REFL]    = { REFL_FILE,     SDP_CONFIG, 1 },
    [SDF_DVDIR]   = { DVDIR_FILE,    SDP_CONFIG, 1 },
    [SDF_ROUTE_GPX] = { ROUTE_FILE,  SDP_CONFIG, 1 },
    [SDF_ROUTE_WPT] = { ROUTEW_FILE, SDP_CONFIG, 1 },
    [SDF_DXC]     = { DXC_FILE,      SDP_CONFIG, 0 },
    [SDF_MESH]    = { MESH_FILE,     SDP_CONFIG, 0 },
    [SDF_MESHMSG] = { MESHMSG_FILE,  SDP_CONFIG, 0 },
    [SDF_NETS]    = { NETS_FILE,     SDP_CONFIG, 0 },
    [SDF_NETVOICE] = { NETVOICE_FILE, SDP_CONFIG, 0 },
    [SDF_ALLSTAR] = { ALLSTAR_FILE,  SDP_CONFIG, 0 },
    [SDF_ECHOLINK] = { ECHOLINK_FILE, SDP_CONFIG, 0 },
    [SDF_HOTSETS] = { HOTSETS_FILE, SDP_CONFIG, 0 },
    [SDF_JS8INBOX] = { JS8_INBOX_FILE, SDP_CONFIG, 0 },
    [SDF_LOOKUP_TXT] = { LOOKUP_TXT_FILE, SDP_CONFIG, 0 },
    [SDF_MENU]    = { MENU_FILE,     SDP_CONFIG, 0 },
};

static uint32_t ready;                  /* bit k: kind k's new folder, after sdp_start */
static volatile uint8_t file_new[SDF_FILES];   /* 1: file f last found in its new folder */

static int bad_kind(int k)
{
    return k < 0 || k >= SDP_KINDS;
}

/* the folders made at start that are no kind's (sdp_folder_path's last) */
enum { IN_OLD, IN_HOME };
static const struct {
    const char *name;
    int in;                             /* IN_OLD: in \IC-705; IN_HOME: in \SHACKBOX */
} extra[] = {
    { SDP_APPS_DIR, IN_OLD },           /* the apps: BOOT.BIN, MENU > TOOLS > APPS (docs/APPS.md) */
    { SDP_SAT_DIR,  IN_OLD },           /* TLE.TXT, SATS.TXT (docs/SAT.md) */
    { SDP_D_XARA,   IN_HOME },          /* XARA.BIN's card queue (apps/xara/xara_q.h) */
};
#define EXTRAS ((int)(sizeof extra / sizeof extra[0]))

int sdp_folders(void)
{
    return 1 + SDP_KINDS + EXTRAS;      /* \SHACKBOX, the kinds', the others */
}

int sdp_folder_path(int i, char *out, int size)
{
    if (i == 0)
        return format(out, size, "%s", SDP_NEW_PATH);
    if (i >= 1 && i <= SDP_KINDS)
        return sdp_path(i - 1, SDP_AT_NEW, out, size);
    i -= 1 + SDP_KINDS;
    if (i >= 0 && i < EXTRAS)
        return format(out, size, "%s\\%s", extra[i].in == IN_OLD ? SDP_OLD_PATH : SDP_NEW_PATH, extra[i].name);
    return format(out, size, "?");
}

/* sdp_folder_path's folder @i, @name in folder @in, made where missing
 * (room for @entries): 0 and *@made; 1 if a file has the name (one W
 * line, the file left as it is); else the card's E_ code (one W line) */
static int make(int i, uint32_t in, const char *name, uint32_t entries, uint32_t *made)
{
    uint32_t s;
    char t[40];
    int r = fat_find_in(in, name, 1, made, &s);

    if (!r)
        return 0;                       /* there: a card set up is only read */
    /* (a file looked for before anything is written: after a failed
       write, a read would try that write again first) */
    if (r == E_NOFILE && !(r = fat_find_in(in, name, 0, made, &s))) {
        sdp_folder_path(i, t, sizeof t);
        LOGW("%s not made: a file has that name (left as it is)%s", t,
             i <= SDP_KINDS ? "; its files stay in " SDP_OLD_PATH : "");
        return 1;
    }
    if (r == E_NOFILE && !(r = fat_mkdir_n(in, name, entries, MADE_ON, 0, made)))
        return 0;
    sdp_folder_path(i, t, sizeof t);
    LOGW("%s not made: %s; it and the folders after it %s", t, error_name(r),
         i <= SDP_KINDS ? "stay in " SDP_OLD_PATH : "not made");
    return r;
}

int sdp_start(void)
{
    uint32_t home = 0, made[SDP_KINDS], d;
    int r, home_ok, in_way;

    ready = 0;
    if (!ic705_dir)
        return E_NOCARD;                /* no card, or not ours: said already (card_open) */
    /* the first card failure ends it: a card that fails once may fail each
     * time, after its time-out, and the start would wait for each. A file
     * in a folder's place is no failure: the folders not in it are made. */
    /* \SHACKBOX: room for all its folders and more even where a cluster is
       512 bytes (16 entries: int16.1's 15 folders and "." ".." did not fit) */
    if ((r = make(0, 0, SDP_NEW_HOME, SDP_HOME_ENTRIES, &home)) < 0)
        return r;
    home_ok = !r;
    in_way = r;
    for (int k = 0; k < SDP_KINDS; k++) {
        int p = kinds[k].parent;        /* (a parent comes before its folders in kinds[]) */

        if (p == TOP ? !home_ok : !sdp_ready(p))
            continue;                   /* its folder is a file: said already */
        if ((r = make(1 + k, p == TOP ? home : made[p], kinds[k].name, SDP_DIR_ENTRIES, &made[k])) < 0)
            return r;
        if (r)
            in_way = 1;
        else
            ready |= 1u << k;
    }
    for (int i = 0; i < EXTRAS; i++) {
        if (extra[i].in == IN_HOME && !home_ok)
            continue;
        if ((r = make(1 + SDP_KINDS + i, extra[i].in == IN_OLD ? ic705_dir : home, extra[i].name,
                      SDP_DIR_ENTRIES, &d)) < 0)
            return r;
        in_way |= r;
    }
    return in_way ? E_UNUSABLE : 0;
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

void sdp_book_backup_name(char *out, uint32_t yyyymmdd)
{
    if (yyyymmdd)
        format(out, 13, "L%06u.ADI", (unsigned)(yyyymmdd % 1000000u));
    else
        format(out, 13, "LOGBKUP.ADI");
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

/* (only the remote task writes file_new, a byte a file: the others only read it) */
static void found_at(int f, int is_new)
{
    file_new[f] = is_new != 0;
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
    if (file_new[f])
        return format(out, size, "%s\\%s\\%s", SDP_NEW_PATH, kinds[file_tab[f].kind].name, file_tab[f].name);
    return format(out, size, "%s\\%s", SDP_OLD_PATH, file_tab[f].name);
}

#undef LOG_TAG
