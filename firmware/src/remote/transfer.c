/* Commands with data after them, sent or received a part at a time from
 * remote_poll(), so that nothing waits:
 *
 *   put NAME SIZE CRC [DATE TIME]   SIZE bytes after "ready" to \IC-705\NAME
 *                                   (or a file of in_dir[], below: SAT\TLE.TXT;
 *                                   or APPS\NAME.BIN, an app: docs/APPS.md;
 *                                   or SHACKBOX\MORSE\NAME.TXT, docs/MORSE.md;
 *                                   or SHACKBOX\MAPS\NAME.O7M, SHACKBOX\BBS\NAME.Z3;
 *                                   or CONFIG\MEMORY.CSV, CONFIG\MEMEXT.CSV,
 *                                   CONFIG\CODEPLUG.BIN)
 *   load ADDR SIZE CRC              SIZE bytes after "ready" into RAM at ADDR
 *   shot                            "shot 480 272 RGB565 N", then N bytes
 *   get NAME [OFFSET [LEN]]         "get NAME SIZE OFFSET N", then N bytes of
 *                                   the file from OFFSET, then "crc C" (their
 *                                   CRC-32) or "error: ..." (the rest zeros)
 *
 * get sends a file of \IC-705, or FOLDER\NAME of a folder the card layout
 * names (sd_paths.h: LOGS\SCANLOG.CSV, POTA\A261217.ADI; SAT\TLE.TXT), read
 * from the card a part at a time into the staging area as it goes out:
 * never the whole file in RAM, and the remote task's other work waits only
 * as for a put. Never WIFI.TXT (the Wi-Fi and console passwords); over the
 * network (Wi-Fi console, web page) only the log, LOG.TXT and LOG1..3.TXT:
 * the rest needs the cable. Not while transmitting: refused, and a
 * transmission that starts part way stops the card reads (the rest sent as
 * zeros, then the error, so the stream stays whole for the host).
 *
 * put, rm and load over the network need CONSOLE_PASSWORD set
 * (net_write_refused): without one, USB only.
 *
 * Received data wait in the staging area (put) or go straight to RAM (load)
 * and are checked against their CRC-32 at the end; a file reaches the card
 * only if it is right, and BOOT.BIN and APP.BIN only with a valid header.
 * A put bigger than the program's room in the staging area (STAGE_ROOM,
 * stage_mem.h: APP.BIN's is USB's 768 KB window, its buffers after it;
 * BOOT.BIN's and an app's all 1.5 MB; the ID database, any APP.BIN) goes
 * to the card a piece at a time (at most that room) as it arrives, to clusters of
 * its own that become the file only at the end, if the CRC is right: one
 * directory sector written, so that the old file stays whole until then.
 * A big BOOT.BIN or APP.BIN is checked as it goes, its header in the first
 * piece and its image CRC piece by piece; with a bad header the rest is
 * taken in (not left for the command line) but not written.
 *
 * An app, APPS\NAME.BIN (docs/APPS.md: 1 to 8 of A-Z 0-9 _ -, then .BIN,
 * not APP.BIN or BOOT.BIN), goes to \IC-705\APPS (made if missing) only
 * if all of it checks as the APPS page and BOOT.BIN check it
 * (app_image_check: the header and the app block; the image's CRC): a
 * small one in the staging area, a big one streamed like a big APP.BIN,
 * so never a half-written or unchecked app under its name.
 *
 * A Morse trainer's training file, SHACKBOX\MORSE\NAME.TXT (\ or /, any
 * case, a leading one or not; NAME as morse_name_ok: 1 to 8 of A-Z 0-9 _
 * -, not SCORES), goes where the trainer reads it (sdp_write_dir: in
 * \SHACKBOX\MORSE, or \IC-705\MORSE on a card without \SHACKBOX): .TXT
 * only, so never the trainer's own TRAINER.SET, PROGRESS.BIN or
 * SCORES.TXT; not empty, at most MORSE_FILE_MAX bytes (what it reads),
 * and only text (printable ASCII, CR, LF), else taken in but not written.
 *
 * A street map, SHACKBOX\MAPS\NAME.O7M (docs/MAP_FORMAT.md; spelled as a
 * training file's name is), at most MAP_PUT_MAX: tens of MB, streamed; its
 * header checked in the first piece (map_why), so a file that is no map is
 * never written. The APRS page's map looks at the folder again after it.
 * A story file for the BBS, SHACKBOX\BBS\NAME.Z3 (version 3, what
 * app/bbs_game.c plays), and its licence, NAME.LIC (text): nothing else
 * there, so never a message, a caller's file or the BBS's settings.
 *
 * The memory channels, CONFIG\MEMORY.CSV and its extras CONFIG\MEMEXT.CSV
 * (app/memory.h; web/memories.html sends them), go where the radio keeps
 * them, only if every line is right, and not while a change made on the
 * radio waits to be saved. MEMORY.CSV puts both in use at once: send
 * MEMEXT.CSV first.
 *
 * The code plug, CONFIG\CODEPLUG.BIN (docs/CODEPLUG.md; web/codeplug.html
 * makes and sends it), at most PLUG_PUT_MAX, streamed as a map is, to
 * \SHACKBOX\CONFIG, the only place it is read from; its header checked in
 * the first piece (plug_why). The radio looks at it at once after it
 * (app/cp_card.c), and checks the rest as it does any new one.
 *
 * Never Icom's files (tools/release.py's rules, docs/LICENSES.md): not by
 * name (FPGA.BIN, made from Icom's package on the user's computer; any
 * *.DAT, an update package), refused before "ready"; not by content, any
 * name (an update package's first bytes; the SHA-256 of Icom's FPGA.BIN
 * and DSPPROG.BIN), taken in but not written. FPGATEST.BIN (VA3BPF's FPGA
 * design: not ours to read) and DSPPROG.BIN only by the size dsp_files.c
 * reads, and not empty. */
#include "app_image.h"
#include "board.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "radio.h"
#include "remote.h"
#include "sd_paths.h"
#include "settings.h"
#include "stage_mem.h"
#include "../apps/morse/morse_card.h"
#include "../app/sha256.h"
#include "../app/memory.h"
#include "../app/zmach.h"

/* BOOT.BIN has this console too, but no memory channels: 0 there */
int memory_unsaved(void) __attribute__((weak));
const char *memory_file_why(int ext, char *text) __attribute__((weak));
int memory_file_put(int ext, const uint8_t *text, uint32_t n, uint16_t date, uint16_t time) __attribute__((weak));
/* nor the APRS page's street map (app/aprs_map_card.h) */
void aprs_map_card_rescan(void) __attribute__((weak));
/* nor the code plug's reader (app/cp_card.h) */
void cp_card_rescan(void) __attribute__((weak));

#define GIVE_UP  (5 * TICKS_PER_SEC)    /* no data for this long: the host left */
#define GET_PART 4096u                  /* get: read from the card this much at a time */
#define DEFAULT_DATE 0x5B87             /* 2025-12-07, for a put without one */
#define GR2_BASE REG32(0xFCFF770C)      /* VDC5: the frame buffer on show */
/* a big put: written this much at a time, or the room (stage_mem.h). The
 * remote task, and with it the USB console, waits for the card meanwhile:
 * by his figures about 0.1 s a piece, not most of a second (F4JGF's size,
 * github.com/Sebradio/Open705 a051c386, MIT) */
#define PIECE_MAX 0x20000u

/* Icom's files, checked by their SHA-256 only when held whole (icom_data),
 * fit the smallest room, APP.BIN's USB window */
_Static_assert(SDP_FPGA_MAX <= STAGE_USB_SIZE && SDP_DSPPROG_MAX <= STAGE_USB_SIZE,
               "Icom's FPGA.BIN and DSPPROG.BIN held whole by put");

/* a big put's piece: at most the program's room in the staging area (a
 * whole number of clusters on any card: 128 KB is 2 of 64 KB) */
static uint32_t piece(void)
{
    return STAGE_ROOM < PIECE_MAX ? STAGE_ROOM : PIECE_MAX;
}

static struct {
    int active;
    int to_card;                        /* put: to the card; load: RAM only */
    uint8_t *dest;
    char name[32];                      /* "APP.BIN", "SAT\TLE.TXT" (in_dir), "APPS\XARA.BIN", "SHACKBOX\MORSE\CALLS.TXT" */
    int sub;                            /* put: in_dir[sub]'s file; PUT_HOME, PUT_APPS, PUT_MORSE, PUT_MEM(EXT), PUT_MAPS, PUT_BBS, PUT_PLUG */
    uint32_t size, crc, got, last;
    uint16_t date, time;
    int big;                            /* bigger than the room in the staging area (STAGE_ROOM) */
    uint32_t fill, run;                 /* big: in STAGE now; the CRC so far */
    uint32_t limit;                     /* big BOOT.BIN, APP.BIN, app: where it must end; else 0 */
    uint32_t image;                     /* big, limit: the image's CRC so far */
    const char *why;                    /* big: why it is not written (its header, the card) */
    struct header head;                 /* big, limit: its header */
    struct fat_stream stream;           /* big: on the card so far */
} rx;

static struct {
    const uint8_t *p;
    uint32_t left, last;
    int shot;                           /* @p is in the LCD's own buffer, drawn meanwhile */
} tx;

enum { GET_TX = 1 };                    /* get.err: a transmission began; else an E_ code */

static struct {
    int active;                         /* its parts go out through tx */
    struct fat_reader file;
    uint32_t at, end;                   /* the next byte to send, the end */
    uint32_t crc;                       /* of what was sent */
    int err;                            /* 0, or why the rest are zeros */
    uint32_t err_at;                    /* the first byte not read */
} get;

int transfer_busy(void)
{
    return rx.active || tx.left || get.active;
}

void transfer_cancel(void)
{
    rx.active = 0;
    tx.left = 0;
    get.active = 0;
}

static void receive_start(uint8_t *dest)
{
    rx.dest = dest;
    rx.got = 0;
    rx.fill = 0;
    rx.run = 0;
    rx.image = 0;
    rx.why = 0;
    rx.last = ticks();
    rx.active = 1;
    say("ready\n");
}

/* an 8.3 name of letters, digits, '_' and '-' */
static int good_name(const char *s)
{
    int base = 0, ext = -1;

    for (; *s; s++) {
        int ok = (*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') ||
                 (*s >= '0' && *s <= '9') || *s == '_' || *s == '-';

        if (*s == '.' && ext < 0) {
            ext = 0;
            continue;
        }
        if (!ok)
            return 0;
        if (ext < 0)
            base++;
        else
            ext++;
    }
    return base >= 1 && base <= 8 && ext <= 3 && ext != 0;
}

/* The only files a put writes in a folder of \IC-705 rather than in it,
 * each up to its size: the SAT page's (docs/SAT.md), refreshed weekly
 * without a card reader. Any other folder, any other name in this one,
 * "..", a second level: refused, as every name with a slash always was.
 * The folder is made if missing, once the data are right. */
static const struct {
    const char *dir, *name;
    uint32_t max;
} in_dir[] = {
    { SDP_SAT_DIR, SDP_SAT_TLE,  SDP_SAT_TLE_MAX },
    { SDP_SAT_DIR, SDP_SAT_SATS, SDP_SAT_SATS_MAX },
};
#define N_IN_DIR ((int)(sizeof in_dir / sizeof in_dir[0]))

/* @s, FOLDER\NAME or FOLDER/NAME in any case, as "FOLDER\NAME" into @out
 * (13 bytes) if it is one of in_dir[]: its index; else -1 */
static int in_dir_file(const char *s, char *out)
{
    char up[13], want[24];
    int n;

    for (n = 0; s[n]; n++) {
        if (n == (int)sizeof up - 1)
            return -1;                  /* longer than any of them */
        up[n] = s[n] == '/' ? '\\' : s[n] >= 'a' && s[n] <= 'z' ? s[n] - 32 : s[n];
    }
    up[n] = 0;
    for (int i = 0; i < N_IN_DIR; i++) {
        format(want, sizeof want, "%s\\%s", in_dir[i].dir, in_dir[i].name);
        if (same_text(up, want)) {
            format(out, 13, "%s", want);
            return i;
        }
    }
    return -1;
}

/* rx.sub: \IC-705 itself; \IC-705\APPS; the trainer's; the memory channels and their extras */
enum { PUT_HOME = -1, PUT_APPS = -2, PUT_MORSE = -3, PUT_MEM = -4, PUT_MEMEXT = -5,
       PUT_MAPS = -6, PUT_BBS = -7, PUT_PLUG = -8 };
#define PUT_IS_MEM (rx.sub == PUT_MEM || rx.sub == PUT_MEMEXT)
#define MEM_PUT_MAX 14151u              /* what memory.c reads of MEMEXT.CSV; MEMORY.CSV's 100 lines fit */
#define APPS_AT ((int)sizeof SDP_APPS_DIR)  /* rx.name + this: an app's own name */
#define MORSE_PUT SDP_NEW_HOME "\\" SDP_D_MORSE   /* "SHACKBOX\MORSE" */
#define MORSE_AT ((int)sizeof MORSE_PUT)    /* rx.name + this: a training file's own name */

#define MAPS_PUT SDP_NEW_HOME "\\" SDP_D_MAPS     /* "SHACKBOX\MAPS" */
#define MAPS_AT ((int)sizeof MAPS_PUT)
#define MAP_PUT_MAX (512u << 20)            /* a big US state is about 50 MB */
#define MAP_HEAD 136u                       /* a version 2 header (docs/MAP_FORMAT.md) */
#define BBS_PUT SDP_NEW_HOME "\\" SDP_D_BBS       /* "SHACKBOX\BBS" */
#define BBS_AT ((int)sizeof BBS_PUT)
#define PLUG_PUT "CONFIG\\" CODEPLUG_FILE
#define PLUG_AT ((int)sizeof "CONFIG")      /* rx.name + this: CODEPLUG.BIN */
#define PLUG_PUT_MAX (128u << 20)           /* every DMR user there is: about 40 MB */
#define LIC_PUT_MAX 32768u                  /* a story's licence */

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

/* 1 if upper-case @name ends in upper-case @ext (".P12") */
static int name_ends(const char *name, const char *ext)
{
    int n = 0, e = 0;

    while (name[n])
        n++;
    while (ext[e])
        e++;
    return n > e && same_text(name + n - e, ext);
}

/* @s in @folder (MAPS_PUT, BBS_PUT; \ or /, any case, one leading or not):
 * "FOLDER\NAME" in upper case into @out (rx.name's size, a longer one cut),
 * and 1 if NAME is an 8.3 name ending in @ext or @ext2, -1 if not; 0 if @s
 * is not in @folder. No second folder, no "..": not 8.3 names. */
static int folder_file(const char *s, const char *folder, const char *ext, const char *ext2, char *out)
{
    const char *leaf;
    int i;

    if (*s == '\\' || *s == '/')
        s++;
    for (i = 0; folder[i]; i++)
        if ((s[i] == '/' ? '\\' : upper(s[i])) != folder[i])
            return 0;
    if (s[i] != '\\' && s[i] != '/')
        return 0;
    leaf = out + i + 1;
    for (i = 0; s[i] && i < (int)sizeof rx.name - 1; i++)
        out[i] = s[i] == '/' ? '\\' : upper(s[i]);
    out[i] = 0;
    return !s[i] && good_name(leaf) && (name_ends(leaf, ext) || name_ends(leaf, ext2)) ? 1 : -1;
}

static uint32_t le32_at(const uint8_t *d)
{
    return d[0] | d[1] << 8 | d[2] << 16 | (uint32_t)d[3] << 24;
}

/* why @d, the first bytes of a @size-byte file (all of it, or at least
 * MAP_HEAD), is not a street map (docs/MAP_FORMAT.md, versions 1 and 2;
 * the reader, crates/mapfile, checks the rest as it opens it): 0 if it is */
static const char *map_why(const uint8_t *d, uint32_t size)
{
    if (size < 40 || memcmp(d, "O7MP", 4))
        return "not a street map (docs/MAP_FORMAT.md)";
    if (d[4] == 1)
        return le32_at(d + 32) == size - 40 ? 0 : "the map's length is not what its header says";
    if (d[4] != 2)
        return "a map for a newer ShackBox";
    if (size <= MAP_HEAD || crc32(d, 132) != le32_at(d + 132))
        return "the map's header is damaged";
    return le32_at(d + 28) < size - MAP_HEAD ? 0 : "the map is cut short";
}

/* why @d, the first bytes of a @size-byte file, is not a code plug
 * (docs/CODEPLUG.md: "SBCP", its length in blocks): 0 if it is */
static const char *plug_why(const uint8_t *d, uint32_t size)
{
    if (size < 512 || memcmp(d, "SBCP", 4))
        return "not a code plug (docs/CODEPLUG.md)";
    return size % 512 || le32_at(d + 8) != size / 512 ? "the code plug's length is not what its header says" : 0;
}

/* why @n bytes of @d are not a story file bbs_game.c would open: 0 if they are */
static const char *story_why(const uint8_t *d, uint32_t n)
{
    uint32_t len;

    if (n < 64 || d[0] != 3)
        return "not a version 3 story file";
    len = 2u * (d[26] << 8 | d[27]);    /* 0 in some old ones: not said */
    return len > n ? "the story file is cut short" : 0;
}

/* @s in folder APPS (APPS\NAME or APPS/NAME, any case): "APPS\NAME" in
 * upper case into @out (24 bytes, a longer one cut), and 1 if NAME is an
 * app's file name (app_image_name_ok), -1 if not; 0 if @s is not in APPS */
static int apps_file(const char *s, char *out)
{
    int i;

    for (i = 0; i < APPS_AT - 1; i++)
        if (upper(s[i]) != SDP_APPS_DIR[i])
            return 0;
    if (s[i] != '\\' && s[i] != '/')
        return 0;
    for (i = 0; s[i] && i < 23; i++)
        out[i] = s[i] == '/' ? '\\' : upper(s[i]);
    out[i] = 0;
    return !s[i] && app_image_name_ok(out + APPS_AT) ? 1 : -1;
}

/* @s in folder SHACKBOX\MORSE (\ or /, any case, one leading or not):
 * "SHACKBOX\MORSE\NAME.TXT" in upper case into @out (rx.name's size, a
 * longer one cut), and 1 if NAME.TXT is a training file's (morse_name_ok,
 * .TXT), -1 if not; 0 if @s is not in SHACKBOX\MORSE */
static int morse_file(const char *s, char *out)
{
    char base[MORSE_NAME_MAX + 1];
    const char *leaf;
    int i, n;

    if (*s == '\\' || *s == '/')
        s++;
    for (i = 0; i < MORSE_AT - 1; i++)
        if ((s[i] == '/' ? '\\' : upper(s[i])) != MORSE_PUT[i])
            return 0;
    if (s[i] != '\\' && s[i] != '/')
        return 0;
    for (i = 0; s[i] && i < (int)sizeof rx.name - 1; i++)
        out[i] = s[i] == '/' ? '\\' : upper(s[i]);
    out[i] = 0;
    if (s[i])
        return -1;
    leaf = out + MORSE_AT;
    for (n = 0; leaf[n] && leaf[n] != '.' && n < MORSE_NAME_MAX; n++)
        base[n] = leaf[n];
    base[n] = 0;
    return leaf[n] == '.' && same_text(leaf + n + 1, SDP_MORSE_EXT) && morse_name_ok(base) ? 1 : -1;
}

/* PUT_MEM or PUT_MEMEXT if @s is that file (\ or /, any case), its name
 * into @out; else 0 */
static int mem_file(const char *s, char *out)
{
    static const char *const names[] = { "CONFIG\\MEMORY.CSV", "CONFIG\\MEMEXT.CSV" };

    for (int k = 0; k < 2; k++) {
        int i = 0;

        while (s[i] && (s[i] == '/' ? '\\' : upper(s[i])) == names[k][i])
            i++;
        if (!s[i] && !names[k][i]) {
            format(out, sizeof rx.name, "%s", names[k]);
            return k ? PUT_MEMEXT : PUT_MEM;
        }
    }
    return 0;
}

/* 1 if @s is the code plug (\ or /, any case), its name into @out */
static int plug_file(const char *s, char *out)
{
    int i = 0;

    while (s[i] && (s[i] == '/' ? '\\' : upper(s[i])) == PLUG_PUT[i])
        i++;
    if (s[i] || PLUG_PUT[i])
        return 0;
    format(out, sizeof rx.name, "%s", PLUG_PUT);
    return 1;
}

/* why @n bytes of @d are not a training file's text (printable ASCII,
 * CR, LF): 0 if they are */
static const char *morse_text_why(const uint8_t *d, uint32_t n)
{
    static char why[80];

    for (uint32_t i = 0; i < n; i++)
        if ((d[i] < 0x20 || d[i] > 0x7E) && d[i] != '\r' && d[i] != '\n') {
            format(why, sizeof why, "byte %lu is %u: not text (printable ASCII, CR, LF)", i, d[i]);
            return why;
        }
    return 0;
}

/* ---------------------------------------------- never Icom's files */

#define ICOM_PACKAGE "D\0wU"            /* the first bytes of 705E140.dat (release.py ICOM_PACKAGE_MAGIC) */

/* the SHA-256 of what tools/dsp_split.py cuts from 705E140.dat
 * (release.py ICOM_SHA256; tools/test_release.py checks the two agree) */
static const char *const icom_sha[][2] = {
    { "723e9067ac935e7d73299377912a5f04b4f18525837e3b3cabea482c96cda240", "Icom's FPGA.BIN (705E140)" },
    { "00ff825b4fccbe3793020d003db910aa27ade0e3e568c85ec41db1f8b108fe47", "Icom's DSPPROG.BIN (705E140)" },
#ifdef ICOM_SHA_TEST
    { ICOM_SHA_TEST, "Icom's (the test's stand-in)" },
#endif
};

/* why \IC-705\@name (upper case), @size bytes, is never put: 0 if it may be */
static const char *home_refused(const char *name, uint32_t size)
{
    static char why[96];
    uint32_t n = strlen(name), max = 0;

    if (same_text(name, SDP_FPGA))
        return "made from Icom's firmware (shackbox-setup makes it on your computer from your own "
               "package): never put; copy it with a card reader";
    if (n >= 4 && same_text(name + n - 4, ".DAT"))
        return "an Icom update package's name (*.DAT): never put; ShackBox's package for the "
               "updater goes in " SDP_OLD_PATH "\\Firmware with a card reader";
    if (same_text(name, SDP_FPGATEST))
        max = SDP_FPGA_MAX;
    else if (same_text(name, SDP_DSPPROG))
        max = SDP_DSPPROG_MAX;
    if (max && !size)
        return "empty";
    if (max && size > max) {
        format(why, sizeof why, "%lu bytes; it takes at most %lu (what ShackBox reads)", size, max);
        return why;
    }
    /* restart.c reads BOOT.BIN into USB's window (load_boot): a bigger one
     * on the card could not be started again from ShackBox or an app */
    if (same_text(name, SDP_BOOT) && size > BOOT_FILE_MAX) {
        format(why, sizeof why, "%lu bytes; it takes at most %lu (what restart reads, stage_mem.h)",
               size, (uint32_t)BOOT_FILE_MAX);
        return why;
    }
    return 0;
}

/* why @n bytes of @d are Icom's, whatever their name: 0 if not seen to be */
static const char *icom_data(const uint8_t *d, uint32_t n)
{
    static const char hexd[] = "0123456789abcdef";
    uint8_t h[32];
    char hex[65];

    if (n >= 4 && !memcmp(d, ICOM_PACKAGE, 4))
        return "it starts as an Icom update package does";
    sha256(d, n, h);
    for (int i = 0; i < 32; i++) {
        hex[2 * i] = hexd[h[i] >> 4];
        hex[2 * i + 1] = hexd[h[i] & 15];
    }
    hex[64] = 0;
    for (int i = 0; i < (int)(sizeof icom_sha / sizeof icom_sha[0]); i++)
        if (same_text(hex, icom_sha[i][0]))
            return icom_sha[i][1];
    return 0;
}

/* a card error after the new entry (or the deletion) was written: the
 * file is right, its old clusters lost until a PC's disk check */
static void not_freed(const char *name)
{
    say("warning: card error freeing the old %s's space; a disk check on a PC"
        " (chkdsk /f, fsck.fat -a) gets it back\n", name);
}

/* Writing the card or RAM over the network (the Wi-Fi console, the web
 * page) needs CONSOLE_PASSWORD set: without one anyone on the network, or
 * a web page in a browser on it (a request to port 7050 or 80), could put
 * a BOOT.BIN or APP.BIN of their own, which nothing then holds to the
 * transmit rules, or delete ShackBox's files. Set by netcon_config. */
static volatile int net_password;

void remote_set_net_password(int set)
{
    net_password = set != 0;
}

/* "error: ..." and 1 when @what may not be done on this link */
static int net_write_refused(const char *what)
{
    if (remote_local() || net_password)
        return 0;
    say("error: %s: over the network only with CONSOLE_PASSWORD set in WIFI.TXT;"
        " or use the USB cable\n", what);
    return 1;
}

int cmd_rm(int argc, char **argv)
{
    int r;

    if (!good_name(argv[0]))
        return CMD_USAGE;
    if (net_write_refused("rm"))
        return CMD_OK;
    if (!ic705_dir && card_open()) {
        say("error: card: %s\n", card_info);
        return CMD_OK;
    }
    if ((r = fat_delete(ic705_dir, argv[0])) && r != E_NOTFREED)
        say("error: %s: %s\n", argv[0], error_name(r));
    else
        say("ok %s deleted\n", argv[0]);
    if (r == E_NOTFREED)
        not_freed(argv[0]);
    return CMD_OK;
}

volatile int remote_stage_lent;

/* put and load write the staging area or RAM a program may have lent */
static int stage_refused(void)
{
    if (!remote_stage_lent)
        return 0;
    say("error: not while an app runs: its memory is in the staging area (\"exit\" first)\n");
    return 1;
}

int cmd_put(int argc, char **argv)
{
    int ok1, ok2, ok3 = 1, ok4 = 1, i, app, morse, mem, maps, bbs, plug;
    const char *why;

    if (stage_refused() || net_write_refused("put"))
        return CMD_OK;

    rx.size = parse_number(argv[1], 10, &ok1);
    rx.crc = parse_number(argv[2], 16, &ok2);
    rx.date = DEFAULT_DATE;
    rx.time = 0;
    if (argc >= 5) {
        rx.date = parse_number(argv[3], 16, &ok3);
        rx.time = parse_number(argv[4], 16, &ok4);
    }
    app = apps_file(argv[0], rx.name);
    morse = app ? 0 : morse_file(argv[0], rx.name);
    mem = app || morse ? 0 : mem_file(argv[0], rx.name);
    maps = app || morse || mem ? 0 : folder_file(argv[0], MAPS_PUT, ".O7M", ".O7M", rx.name);
    bbs = app || morse || mem || maps ? 0 : folder_file(argv[0], BBS_PUT, ".Z3", ".LIC", rx.name);
    plug = app || morse || mem || maps || bbs ? 0 : plug_file(argv[0], rx.name);
    rx.sub = good_name(argv[0]) ? PUT_HOME : app ? PUT_APPS : morse ? PUT_MORSE : mem ? mem :
             maps ? PUT_MAPS : bbs ? PUT_BBS : plug ? PUT_PLUG : in_dir_file(argv[0], rx.name);
    if ((rx.sub == PUT_HOME && !good_name(argv[0])) || !ok1 || !ok2 || !ok3 || !ok4)
        return CMD_USAGE;
    if (app < 0) {
        say("error: %s: not an app's file name (APPS\\NAME.BIN, NAME 1 to 8 of A-Z 0-9 _ -;"
            " not APP.BIN or BOOT.BIN)\n", rx.name);
        return CMD_OK;
    }
    if (morse < 0) {
        say("error: %s: not a Morse training file's name (SHACKBOX\\MORSE\\NAME.TXT, NAME 1 to 8"
            " of A-Z 0-9 _ -; not the trainer's own TRAINER.SET, PROGRESS.BIN, SCORES.TXT)\n", rx.name);
        return CMD_OK;
    }
    if (rx.sub == PUT_MORSE && !rx.size) {
        say("error: %s: empty\n", rx.name);
        return CMD_OK;
    }
    if (rx.sub == PUT_MORSE && rx.size > MORSE_FILE_MAX) {
        say("error: %s: %lu bytes; it takes at most %lu (what the trainer reads)\n",
            rx.name, rx.size, (uint32_t)MORSE_FILE_MAX);
        return CMD_OK;
    }
    if (maps < 0 || bbs < 0) {
        say("error: %s: not %s, NAME 1 to 8 of A-Z 0-9 _ -\n", rx.name,
            maps ? "a street map's name (" MAPS_PUT "\\NAME.O7M)"
                 : "a story file's name (" BBS_PUT "\\NAME.Z3, or its licence NAME.LIC)");
        return CMD_OK;
    }
    if (maps || bbs) {
        uint32_t max = maps ? MAP_PUT_MAX : name_ends(rx.name, ".Z3") ? ZM_SIZE_MAX : LIC_PUT_MAX;

        if (!rx.size || rx.size > max) {
            say("error: %s: %lu bytes; it takes 1 to %lu\n", rx.name, rx.size, max);
            return CMD_OK;
        }
    }
    if (plug && (!rx.size || rx.size > PLUG_PUT_MAX)) {
        say("error: %s: %lu bytes; it takes 1 to %lu\n", rx.name, rx.size, PLUG_PUT_MAX);
        return CMD_OK;
    }
    if (mem && !memory_file_put) {
        say("error: %s: only while ShackBox itself runs\n", rx.name);
        return CMD_OK;
    }
    if (mem && (!rx.size || rx.size > MEM_PUT_MAX)) {
        say("error: %s: %lu bytes; it takes 1 to %lu\n", rx.name, rx.size, (uint32_t)MEM_PUT_MAX);
        return CMD_OK;
    }
    if (rx.sub >= 0 && rx.size > in_dir[rx.sub].max) {
        say("error: %s: %lu bytes; it takes at most %lu\n", rx.name, rx.size, in_dir[rx.sub].max);
        return CMD_OK;
    }
    rx.big = rx.size > STAGE_ROOM;     /* stage_mem.h: APP.BIN keeps to USB's window */
    if (rx.stream.first)                /* a big one cancelled part way */
        fat_stream_cancel(&rx.stream);
    if (!ic705_dir && card_open()) {
        say("error: card: %s\n", card_info);
        return CMD_OK;
    }
    for (i = 0; rx.sub == PUT_HOME && argv[0][i]; i++)
        rx.name[i] = upper(argv[0][i]);
    if (rx.sub == PUT_HOME)
        rx.name[i] = 0;
    if (rx.sub == PUT_HOME && (why = home_refused(rx.name, rx.size))) {
        say("error: %s: %s\n", rx.name, why);
        return CMD_OK;
    }
    rx.limit = !rx.big ? 0 : rx.sub == PUT_APPS ? APP_MAX :
               same_text(rx.name, SDP_BOOT) ? BOOT_MAX : same_text(rx.name, SDP_APP) ? APP_MAX : 0;
    rx.to_card = 1;
    remote_event(REMOTE_PROGRESS, "Receiving %s, %lu bytes", rx.name, rx.size);
    receive_start(STAGE);
    return CMD_OK;
}

/* the program running now, from its link.ld: BOOT.BIN or APP.BIN */
extern char __image_start[], __bss_end[];
/* what the program running keeps past the staging area while it runs
 * (its link script's __kept_start..__kept_end): APP.BIN's (rtos/app.ld)
 * the copy loop, REMOTE_STAY and REMOTE_WHY, the hand-over, .midbss, the
 * log and .highram, 0x209C0000..0x209E7FFF; BOOT.BIN and an app none */
#ifndef KEPT_LO
extern char __kept_start[], __kept_end[];
#define KEPT_LO ((uint32_t)__kept_start)
#define KEPT_HI ((uint32_t)__kept_end)
#endif

/* RAM code may use: not the hook's, not BOOT.BIN's, not the program
 * running now (APP.BIN's code and heap, its buffers in the staging area,
 * stage_mem.h, and what it keeps after it), not the stack */
static int ram_free(uint32_t a, uint32_t n)
{
    uint32_t e = a + n;

    if (e < a || a < APP_MIN || e > RAM_STACK)
        return 0;
    if (a < (uint32_t)__bss_end && e > (uint32_t)__image_start)
        return 0;
    if (a < STAGE_MEM_HI && e > STAGE_MEM_LO)
        return 0;
    if (a < KEPT_HI && e > KEPT_LO)
        return 0;
    return e <= APP_MAX || a >= BOOT_MAX;
}

int cmd_load(int argc, char **argv)
{
    int ok1, ok2, ok3;
    uint32_t a = parse_number(argv[0], 16, &ok1);

    if (stage_refused())
        return CMD_OK;
    rx.size = parse_number(argv[1], 10, &ok2);
    rx.crc = parse_number(argv[2], 16, &ok3);
    if (!ok1 || !ok2 || !ok3 || !rx.size)
        return CMD_USAGE;
    if (net_write_refused("load") || !remote_may_leave("load"))     /* what it loads is meant for "go" */
        return CMD_OK;
    if (!ram_free(a, rx.size)) {
        say("error: %08lx..%08lx is not free RAM (%08lx..%08lx, %08lx..%08lx,"
            " not this program's %08lx..%08lx)\n", a, a + rx.size - 1,
            APP_MIN, APP_MAX - 1, BOOT_MAX, RAM_STACK - 1,
            (uint32_t)__image_start, (uint32_t)__bss_end - 1);
        if (STAGE_MEM_HI > STAGE_MEM_LO)
            say("error: nor its buffers in the staging area, %08lx..%08lx\n",
                STAGE_MEM_LO, STAGE_MEM_HI - 1);
        if (KEPT_HI > KEPT_LO)
            say("error: nor what it keeps after them, %08lx..%08lx\n", KEPT_LO, KEPT_HI - 1);
        return CMD_OK;
    }
    rx.name[0] = 0;
    rx.to_card = 0;
    rx.big = 0;
    receive_start((uint8_t *)a);
    return CMD_OK;
}

/* what is wrong with @head (the first 512 bytes of a @size-byte file) as
 * an app: its header and app block (not the image's CRC); 0 if nothing */
static const char *app_why(const uint8_t *head, uint32_t size)
{
    struct app_info info;

    return app_image_check(head, size, APP_MAX, &info);
}

/* the folder the put's file goes in into *@dir: \IC-705 itself, or its
 * SAT or APPS, or the trainer's (sdp_write_dir), found or made; the
 * file's name there. 0 (and fail()ed) if the folder can be neither found
 * nor made. */
static const char *put_target(uint32_t *dir)
{
    const char *folder = rx.sub >= 0 ? in_dir[rx.sub].dir : rx.sub == PUT_APPS ? SDP_APPS_DIR : 0;
    int r;

    *dir = ic705_dir;
    if (rx.sub == PUT_MAPS || rx.sub == PUT_BBS) {
        const char *leaf = rx.name + (rx.sub == PUT_MAPS ? MAPS_AT : BBS_AT);
        int k = rx.sub == PUT_MAPS ? SDP_MAPS : SDP_BBS;
        uint32_t c, n;

        /* where it is already (a card made by setup has its stories in
           \IC-705\BBS), else where new ones go */
        if ((r = sdp_find(k, leaf, dir, &c, &n)) && (r = sdp_write_dir(k, rx.date, rx.time, dir))) {
            fail("the folder: %s; %s not written", r == E_UNUSABLE ? "a file has that name" : error_name(r),
                 rx.name);
            return 0;
        }
        return leaf;
    }
    if (rx.sub == PUT_PLUG) {           /* cp_card.c reads it from the new layout's folder only */
        uint32_t at;

        if ((r = sdp_write_dir(SDP_CONFIG, rx.date, rx.time, dir)) || (r = sdp_new_dir(SDP_CONFIG, &at))) {
            fail("the folder \\" SDP_NEW_HOME "\\CONFIG: %s; %s not written", error_name(r), rx.name);
            return 0;
        }
        *dir = at;
        return rx.name + PLUG_AT;
    }
    if (rx.sub == PUT_MORSE) {
        if ((r = sdp_write_dir(SDP_MORSE, rx.date, rx.time, dir))) {
            fail("the Morse trainer's folder: %s; %s not written",
                 r == E_UNUSABLE ? "a file has that name" : error_name(r), rx.name);
            return 0;
        }
        return rx.name + MORSE_AT;
    }
    if (!folder)
        return rx.name;
    if ((r = fat_mkdir(ic705_dir, folder, rx.date, rx.time, dir))) {
        fail("%s\\%s: %s; %s not written", SDP_OLD_PATH, folder,
             r == E_UNUSABLE ? "a file has that name" : error_name(r), rx.name);
        return 0;
    }
    return rx.sub >= 0 ? in_dir[rx.sub].name : rx.name + APPS_AT;
}

/* a new street map or code plug is on the card: what was kept of where the
 * old file's clusters were is out of date */
static void file_there(void)
{
    if (rx.sub == PUT_MAPS && aprs_map_card_rescan)
        aprs_map_card_rescan();
    if (rx.sub == PUT_PLUG && cp_card_rescan)
        cp_card_rescan();
}

/* all of it has arrived */
static void receive_done(void)
{
    uint32_t crc = rx.big ? rx.run : crc32(rx.dest, rx.size), dir;
    const char *why = 0, *leaf;
    int r;

    rx.active = 0;
    if (rx.big) {
        if (crc != rx.crc) {
            fat_stream_cancel(&rx.stream);
            fail("%s CRC %08lx, expected %08lx", rx.name, crc, rx.crc);
        } else if (rx.why) {            /* nothing of it written */
            fail("%s: %s; not written", rx.name, rx.why);
        } else if (rx.limit && rx.image != rx.head.image_crc) {
            fat_stream_cancel(&rx.stream);
            fail("%s: image CRC wrong; not written", rx.name);
        } else if (!(leaf = put_target(&dir))) {
            fat_stream_cancel(&rx.stream);
        } else if ((r = fat_stream_end(&rx.stream, dir, leaf, rx.date, rx.time)) &&
                   r != E_NOTFREED) {
            fail("writing %s: %s", rx.name, error_name(r));
        } else {
            file_there();
            say("ok %s %lu bytes written\n", rx.name, rx.size);
            if (r)
                not_freed(rx.name);
            remote_event(REMOTE_DONE, "%s updated, %lu bytes", rx.name, rx.size);
        }
        return;
    }
    if (crc != rx.crc) {
        fail("%s CRC %08lx, expected %08lx", rx.to_card ? rx.name : "data", crc, rx.crc);
        return;
    }
    if (!rx.to_card) {
        say("ok %lu bytes at %08lx\n", rx.size, (uint32_t)rx.dest);
        return;
    }
    if ((why = icom_data(STAGE, rx.size)))
        ;                               /* never written, whatever its name */
    else if (same_text(rx.name, SDP_BOOT))
        why = check_header(STAGE, rx.size, BOOT_MAX);
    else if (same_text(rx.name, SDP_APP))
        why = check_header(STAGE, rx.size, APP_MAX);
    else if (rx.sub == PUT_APPS && !(why = app_why(STAGE, rx.size)))
        why = check_header(STAGE, rx.size, APP_MAX);    /* and the image's CRC */
    else if (rx.sub == PUT_MORSE)
        why = morse_text_why(STAGE, rx.size);
    else if (rx.sub == PUT_MAPS)
        why = map_why(STAGE, rx.size);
    else if (rx.sub == PUT_PLUG)
        why = plug_why(STAGE, rx.size);
    else if (rx.sub == PUT_BBS)
        why = name_ends(rx.name, ".Z3") ? story_why(STAGE, rx.size) : morse_text_why(STAGE, rx.size);
    else if (PUT_IS_MEM && !(why = morse_text_why(STAGE, rx.size))) {
        STAGE[rx.size] = 0;             /* MEM_PUT_MAX is far below STAGE_ROOM */
        why = memory_unsaved() ? "a memory was just changed on the radio: read them again first" :
              memory_file_why(rx.sub == PUT_MEMEXT, (char *)STAGE);
    }
    if (why) {
        fail("%s: %s; not written", rx.name, why);
        return;
    }
    if (PUT_IS_MEM) {
        r = memory_file_put(rx.sub == PUT_MEMEXT, STAGE, rx.size, rx.date, rx.time);
        if (r && r != E_NOMEM) {
            fail("writing %s: %s", rx.name, error_name(r));
            return;
        }
        say("ok %s %lu bytes written\n", rx.name, rx.size);
        if (r)
            say("note: in use from the radio's next start\n");
        remote_event(REMOTE_DONE, "%s updated, %lu bytes", rx.name, rx.size);
        return;
    }
    if (!(leaf = put_target(&dir)))     /* SAT\TLE.TXT, APPS\XARA.BIN: the folder found, or made */
        return;
    if (settings_put(STAGE, rx.size))
        say("note: Transmit is OFF in it as written: turn it on at the radio (SET > Function)\n");
    r = fat_write(dir, leaf, STAGE, rx.size, rx.date, rx.time);
    if (r && r != E_NOTFREED) {
        fail("writing %s: %s", rx.name, error_name(r));
        return;
    }
    file_there();
    say("ok %s %lu bytes written\n", rx.name, rx.size);
    if (r)
        not_freed(rx.name);
    if (rx.sub >= 0) {                  /* sat_trk.c reads the files as the page opens */
        say("note: MENU > DIGITAL > SAT reads it the next time the page opens\n");
        remote_event(REMOTE_DONE, "%s updated, %lu bytes; reopen SAT to use it",
                     rx.name, rx.size);
        return;
    }
    if (rx.sub == PUT_APPS)             /* apps_ui.c reads the folder as the page opens */
        say("note: MENU > DIGITAL > APPS lists it the next time the page opens\n");
    if (rx.sub == PUT_MORSE)            /* morse_run.c lists the folder as the page opens */
        say("note: MENU > DIGITAL > MORSE lists it the next time the page opens\n");
    remote_event(REMOTE_DONE, "%s updated, %lu bytes", rx.name, rx.size);
}

/* big: STAGE full, or the end: to the card */
static void piece_out(void)
{
    static char card_why[64];
    const uint8_t *image = STAGE;
    uint32_t n = rx.fill;
    int r;

    rx.run = crc32_more(rx.run, STAGE, rx.fill);
    if (rx.got == rx.fill && rx.fill >= 4 && !memcmp(STAGE, ICOM_PACKAGE, 4))
        rx.why = "it starts as an Icom update package does";    /* nothing of it written */
    if (rx.sub == PUT_MAPS && rx.got == rx.fill && !rx.why)
        rx.why = map_why(STAGE, rx.size);
    if (rx.sub == PUT_PLUG && rx.got == rx.fill && !rx.why)
        rx.why = plug_why(STAGE, rx.size);
    if (rx.limit) {
        if (rx.got == rx.fill) {        /* the first piece (piece()): the header */
            const char *why = rx.sub == PUT_APPS ? app_why(STAGE, rx.size) :
                              check_head(STAGE, rx.size, rx.limit);

            if (!rx.why)
                rx.why = why;
            memcpy(&rx.head, STAGE, sizeof rx.head);
            image += 512;
            n -= 512;
        }
        rx.image = crc32_more(rx.image, image, n);
    }
    if (!rx.why && (r = fat_stream_add(&rx.stream, STAGE, rx.fill))) {
        /* a full card, or a failing one: the rest is taken in, not left for
           the command line (a map's bytes are no commands), not written
           (the failed add gave its clusters back) */
        format(card_why, sizeof card_why, "writing: %s", error_name(r));
        rx.why = card_why;
    }
    rx.fill = 0;
    rx.last = ticks();                  /* writing is not the host's silence */
}

static void receive(void)
{
    uint32_t want = rx.size - rx.got;
    int k;

    if (rx.big && want > piece() - rx.fill)
        want = piece() - rx.fill;
    k = remote_read(rx.big ? STAGE + rx.fill : rx.dest + rx.got, want);
    if (k) {
        rx.got += k;
        rx.fill += k;
        rx.last = ticks();
        if (rx.big && (rx.fill == piece() || rx.got >= rx.size))
            piece_out();
    } else if (ticks() - rx.last > GIVE_UP || !remote_open()) {
        rx.active = 0;
        if (rx.big)
            fat_stream_cancel(&rx.stream);
        fail("%lu of %lu bytes, then nothing", rx.got, rx.size);
        say(PROMPT);
        return;
    }
    if (rx.got >= rx.size) {
        receive_done();
        say(PROMPT);
    }
}

/* 1 while a password may be on the screen: ui/secret_kbd.c's, in an app that
 * links it (apps/logsend); never here */
__attribute__((weak)) int ui_private(void)
{
    return 0;
}

/* what the LCD shows, whoever drew it: little-endian RGB565, row by row
 * from the top left; nothing while a password is typed */
int cmd_shot(int argc, char **argv)
{
    uint32_t fb = GR2_BASE;

    if (!fb) {
        say("error: the LCD is off\n");
        return CMD_OK;
    }
    if (ui_private()) {
        say("error: hidden while a password is typed\n");
        return CMD_OK;
    }
    tx.shot = 1;
    tx.p = (const uint8_t *)fb;
    tx.left = LCD_W * LCD_H * 2;
    tx.last = ticks();
    say("shot %u %u RGB565 %lu\n", LCD_W, LCD_H, tx.left);
    return CMD_OK;
}

/* ------------------------------------------------------------ get */

enum { GET_HOME = -1, GET_SAT = -2 };   /* a get's folder: \IC-705, \IC-705\SAT; else a kind */

/* @s, NAME or FOLDER\NAME (or FOLDER/NAME), FOLDER one the card layout
 * names: the folder into *@kind, NAME in upper case into @name (13
 * bytes), and what was asked, tidied, into @shown (24 bytes); 0 if @s is
 * none of these (a second folder, "..", a name not 8.3) */
static int get_name(const char *s, int *kind, char *name, char *shown)
{
    char folder[13];
    int n, i;

    for (i = 0; s[i] && s[i] != '\\' && s[i] != '/'; i++) {
        if (i >= (int)sizeof folder - 1)
            return 0;                   /* longer than any folder's name */
        folder[i] = s[i] >= 'a' && s[i] <= 'z' ? s[i] - 32 : s[i];
    }
    folder[i] = 0;
    if (s[i]) {                         /* FOLDER\NAME */
        s += i + 1;
        *kind = same_text(folder, SDP_SAT_DIR) ? GET_SAT : sdp_kind_named(folder);
        if (*kind == -1)
            return 0;
    } else {
        *kind = GET_HOME;
    }
    if (!good_name(s))                  /* 8.3, no second folder, no ".." */
        return 0;
    for (n = 0; s[n]; n++)
        name[n] = s[n] >= 'a' && s[n] <= 'z' ? s[n] - 32 : s[n];
    name[n] = 0;
    if (*kind == GET_HOME)
        format(shown, 24, "%s", name);
    else
        format(shown, 24, "%s\\%s", folder, name);
    return 1;
}

/* why file @name (upper case) of folder @kind may not be sent on this
 * link (@local: the USB cable); 0 if it may */
static const char *get_refused(int kind, const char *name, int local)
{
    static const char *const logs[] = { SDP_LOG0, SDP_LOG1, SDP_LOG2, SDP_LOG3 };

    if (same_text(name, WIFI_FILE))     /* in any folder: CONFIG\ falls back to \IC-705 */
        return "it holds the Wi-Fi and console passwords: never sent (read it with a card reader)";
    if (same_text(name, LOOKUP_TXT_FILE))
        return "it holds the QRZ and HamQTH passwords: never sent (read it with a card reader)";
    /* a logbook certificate: the loaded .p12, the sealed key (CONFIG\TQ8\
     * *.SEA), its record (*.CRT) and the certificate itself (*.DER: the
     * ham's name and e-mail are in it) hold or guard the private key and never
     * leave the radio over any link (docs/LOGGING_DESIGN.md B5.7). The USB
     * cable is no exception: a card reader is the only way out. */
    if (name_ends(name, ".P12") || name_ends(name, ".SEA") || name_ends(name, ".CRT") ||
        name_ends(name, ".DER"))
        return "it is part of a logbook certificate (its private key): never sent "
               "(read it with a card reader)";
    if (local)
        return 0;
    for (int i = 0; kind == GET_HOME && i < (int)(sizeof logs / sizeof logs[0]); i++)
        if (same_text(name, logs[i]))
            return 0;
    return "over the network only the log is sent (" SDP_LOG0 ", " SDP_LOG1 ".." SDP_LOG3
           "); other files over the USB cable";
}

int cmd_get(int argc, char **argv)
{
    char name[13], shown[24];
    uint32_t dir, cluster, size, off = 0, len = 0xFFFFFFFFu;
    int kind, ok1 = 1, ok2 = 1, r;
    const char *why;

    if (stage_refused())
        return CMD_OK;
    if (argc > 3 || !get_name(argv[0], &kind, name, shown))
        return CMD_USAGE;
    if (argc > 1)
        off = parse_number(argv[1], 10, &ok1);
    if (argc > 2)
        len = parse_number(argv[2], 10, &ok2);
    if (!ok1 || !ok2)
        return CMD_USAGE;
    if ((why = get_refused(kind, name, remote_local()))) {
        say("error: %s: %s\n", shown, why);
        return CMD_OK;
    }
    if (radio_tx.on) {
        say("error: not while transmitting\n");
        return CMD_OK;
    }
    if (!ic705_dir && card_open()) {
        say("error: card: %s\n", card_info);
        return CMD_OK;
    }
    if (kind == GET_HOME) {
        r = fat_find_in(ic705_dir, name, 0, &cluster, &size);
    } else if (kind == GET_SAT) {
        r = fat_find_in(ic705_dir, SDP_SAT_DIR, 1, &dir, &size);
        if (!r)
            r = fat_find_in(dir, name, 0, &cluster, &size);
    } else {
        r = sdp_find(kind, name, &dir, &cluster, &size);
    }
    if (r) {
        say("error: %s: %s\n", shown, error_name(r));
        return CMD_OK;
    }
    if (off > size) {
        say("error: %s is %lu bytes: no byte %lu\n", shown, size, off);
        return CMD_OK;
    }
    if (len > size - off)
        len = size - off;
    fat_reader_open(&get.file, cluster, size);
    get.at = off;
    get.end = off + len;
    get.crc = 0;
    get.err = 0;
    get.active = 1;
    tx.left = 0;
    tx.last = ticks();
    say("get %s %lu %lu %lu\n", shown, size, off, len);
    return CMD_OK;
}

/* the next part of a get into the staging area, for send(); 0 once all
 * of it went (its last line and the prompt said) */
static int get_part(void)
{
    uint32_t start = get.at & ~511u, skip = get.at - start, n = get.end - get.at;
    int r;

    if (!n) {
        get.active = 0;
        if (get.err)
            say("error: %s at byte %lu; the rest were zeros\n",
                get.err == GET_TX ? "transmitting" : error_name(get.err), get.err_at);
        else
            say("crc %08lx\n", get.crc);
        say(PROMPT);
        return 0;
    }
    if (n > GET_PART - skip)
        n = GET_PART - skip;
    if (!get.err) {
        if (radio_tx.on)
            get.err = GET_TX;           /* no card reads while transmitting */
        else if ((r = fat_read_at(&get.file, start, STAGE, skip + n)))
            get.err = r;
        get.err_at = get.at;
    }
    if (get.err)
        memset(STAGE + skip, 0, n);
    get.crc = crc32_more(get.crc, STAGE + skip, n);
    get.at += n;
    tx.shot = 0;
    tx.p = STAGE + skip;
    tx.left = n;
    return 1;
}

static void send(void)
{
    static const uint8_t black[1024];
    int k;

    if (!tx.left && get.active && !get_part())
        return;
    if (tx.shot && ui_private())        /* a password's keys opened since the shot began */
        k = remote_send(black, tx.left > sizeof black ? sizeof black : tx.left);
    else
        k = remote_send(tx.p, tx.left > 4096 ? 4096 : tx.left);
    if (k) {
        tx.p += k;
        tx.left -= k;
        tx.last = ticks();
    } else if (!remote_open() || ticks() - tx.last > GIVE_UP) {
        tx.left = 0;                    /* the host left: nothing more */
        get.active = 0;
    }
    if (!tx.left && !get.active)
        say(PROMPT);
}

void transfer_poll(void)
{
    if (rx.active)
        receive();
    else if (tx.left || get.active)
        send();
}
