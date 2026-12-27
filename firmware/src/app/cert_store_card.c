/* The firmware card driver behind cert_store (docs/LOGGING_DESIGN.md B5.3):
 * it fills a struct cert_io with fat.h calls over \SHACKBOX\CONFIG\TQ8, the
 * eight certificate slots Cn.CRT (the record), Cn.DER (the certificate as the
 * signed file wants it; public) and Cn.SEA (the sealed key). The
 * pure policy (which slot, the crash-safe add/replace order, zeros over the
 * old file first) is cert_store.c's; this is only the bytes-to-the-card
 * part, so it stays small and ports with the radio. It is the remote (card)
 * task's: the GUI asks through cert_store, this does the reads and writes.
 * Nothing here parses ADIF, reaches a network, keys or tunes.
 *
 * The folder is made on demand; a read of an absent store is simply "no
 * certificates". A wipe overwrites the file's own sectors with zeros and then
 * deletes it (fat_wipe.h: a fat_write() of zeros would only leave the old
 * bytes in clusters given back).
 *
 * A slot is a certificate only when both files are there and Cn.SEA begins as
 * a sealed key does (crates/tq8 seal.rs): a wipe or a replace that a power cut
 * stopped half way (its key goes first) does not list as one whose key is
 * gone. */
#define LOG_TAG "certst"
#include "cert_store.h"

#include "errors.h"
#include "fat.h"
#include "fat_wipe.h"
#include "lib.h"
#include "log.h"
#include "sd_paths.h"

#define CS_DIR    SDP_D_TQ8             /* \SHACKBOX\CONFIG\TQ8 (sd_paths.h) */
#define CS_ZCAP   2048u                 /* an aligned scratch; a sealed key and a Cn.CRT both fit */
#define CS_DATE   0x5D97                /* a file date without a clock (as awards_card.c) */

static uint32_t cs_buf[CS_ZCAP / 4];    /* 4-byte aligned, for fat_write */

/* the \SHACKBOX\CONFIG\TQ8 directory. @make: create it (and CONFIG) if it
 * is not there; else only find it. 0 and *@dir, E_NOFILE (no store yet, when
 * !make), or a card error. */
static int cs_dir(int make, uint32_t *dir)
{
    uint32_t cfg;
    int r;

    if (make) {
        if ((r = sdp_write_dir(SDP_CONFIG, CS_DATE, 0, &cfg)))
            return r;
        /* 8 times three files, "." and "..", one written beside an old one, and
         * the logins' two (logsend_login.c): more than a 512-byte cluster's 16 (fat.c makes no folder longer) */
        return fat_mkdir_n(cfg, CS_DIR, 32, CS_DATE, 0, dir);
    }
    if ((r = sdp_new_dir(SDP_CONFIG, &cfg)) && (r = sdp_old_dir(SDP_CONFIG, &cfg)))
        return r;
    {
        uint32_t cl, size;
        if ((r = fat_find_in(cfg, CS_DIR, 1, &cl, &size)))
            return r;                   /* E_NOFILE: no store yet */
        *dir = cl;
        return 0;
    }
}

int cert_store_card_dir(int make, uint32_t *dir)
{
    return cs_dir(make, dir);
}

/* "Cn.CRT" / "Cn.SEA" for @slot into @name (8 bytes enough) */
static void cs_name(char *name, int slot, int which)
{
    const char *ext = which == CERT_WHICH_SEA ? "SEA"
                      : which == CERT_WHICH_CER ? "DER"
                                                : "CRT";
    format(name, 12, "C%d.%s", slot, ext);
}

/* 1: slot's Cn.SEA is there and begins as a sealed key; 0 not; -1 the card */
static int cs_has_key(uint32_t dir, int slot)
{
    static uint32_t sec[512 / 4];
    const uint8_t *b = (const uint8_t *)sec;
    struct fat_reader rd;
    uint32_t cl, size;
    char name[12];
    int r;

    cs_name(name, slot, CERT_WHICH_SEA);
    if ((r = fat_find_in(dir, name, 0, &cl, &size)) == E_NOFILE)
        return 0;
    if (r)
        return -1;
    if (size < 4 || size > CS_ZCAP)
        return 0;
    fat_reader_open(&rd, cl, size);
    if (fat_read_at(&rd, 0, (uint8_t *)sec, 4))
        return -1;
    return b[0] == 'S' && b[1] == 'B' && b[2] == 'X' && b[3] == 'K';
}

static int cs_read_crt(void *ctx, int slot, uint8_t *buf, uint32_t cap, uint32_t *len)
{
    uint32_t dir, cl, size;
    char name[12];
    int r;

    (void)ctx;
    if ((r = cs_dir(0, &dir)) == E_NOFILE)
        return CERT_IO_NONE;            /* no TQ8 folder: the store is empty */
    if (r)
        return -1;
    cs_name(name, slot, CERT_WHICH_CRT);
    if ((r = fat_find_in(dir, name, 0, &cl, &size)) == E_NOFILE)
        return CERT_IO_NONE;
    if (r)
        return -1;
    if ((r = cs_has_key(dir, slot)) <= 0)
        return r ? -1 : CERT_IO_NONE;
    if (!size || size > cap || size > CS_ZCAP)
        return CERT_IO_BAD;             /* not one of ours, but the key beside it may be */
    if (fat_load(cl, size, (uint8_t *)cs_buf, sizeof cs_buf))   /* whole sectors: @buf is shorter than one */
        return -1;
    memcpy(buf, cs_buf, size);
    *len = size;
    return CERT_IO_OK;
}

static int cs_state(void *ctx, int slot)
{
    uint32_t dir, cl, size;
    char name[12];
    int r;

    (void)ctx;
    if ((r = cs_dir(0, &dir)))
        return r == E_NOFILE ? CERT_AT_EMPTY : -1;
    if ((r = cs_has_key(dir, slot)))
        return r < 0 ? -1 : CERT_AT_KEY;
    for (int which = CERT_WHICH_CRT; which <= CERT_WHICH_CER; which++) {
        cs_name(name, slot, which);
        if (!(r = fat_find_in(dir, name, 0, &cl, &size)))
            return CERT_AT_RESTS;
        if (r != E_NOFILE)
            return -1;
    }
    return CERT_AT_EMPTY;
}

/* the sealed key of @slot, for the sender: it is opened in RAM only, under
 * the passphrase typed then */
int cert_store_card_key(int slot, uint8_t *buf, uint32_t cap, uint32_t *len)
{
    uint32_t dir, cl, size;
    char name[12];

    if (cs_dir(0, &dir))
        return -1;
    cs_name(name, slot, CERT_WHICH_SEA);
    if (fat_find_in(dir, name, 0, &cl, &size) || !size || size > cap || size > CS_ZCAP ||
        fat_load(cl, size, (uint8_t *)cs_buf, sizeof cs_buf))
        return -1;
    memcpy(buf, cs_buf, size);
    *len = size;
    return 0;
}

/* the certificate itself, for the signed file (B4.2). A slot of a build
 * before it has none: that certificate has to be loaded again to sign */
static int cs_read_der(void *ctx, int slot, uint8_t *buf, uint32_t cap, uint32_t *len)
{
    uint32_t dir, cl, size;
    char name[12];
    int r;

    (void)ctx;
    if ((r = cs_dir(0, &dir)) == E_NOFILE)
        return CERT_IO_NONE;
    if (r)
        return -1;
    cs_name(name, slot, CERT_WHICH_CER);
    if ((r = fat_find_in(dir, name, 0, &cl, &size)) == E_NOFILE)
        return CERT_IO_NONE;
    if (r)
        return -1;
    if (!size || size > cap || size > CS_ZCAP)
        return CERT_IO_NONE;            /* not one of ours */
    if (fat_load(cl, size, (uint8_t *)cs_buf, sizeof cs_buf))   /* whole sectors, aligned: @buf need not be */
        return -1;
    memcpy(buf, cs_buf, size);
    if (buf[0] != 0x30)                 /* a DER SEQUENCE: a wipe cut short left zeros */
        return CERT_IO_NONE;
    *len = size;
    return CERT_IO_OK;
}

static int cs_wipe(void *ctx, int slot, int which)
{
    uint32_t dir;
    char name[12];
    int r;

    (void)ctx;
    if ((r = cs_dir(0, &dir)) == E_NOFILE)
        return 0;                       /* nothing there to wipe */
    if (r)
        return -1;
    /* its own sectors zeros, then deleted (B5.5/B5.7). A card may keep old
     * data in places a program cannot reach; the file's own passphrase is
     * the real guard. */
    cs_name(name, slot, which);
    r = fat_wipe(dir, name);
    return (r == 0 || r == E_NOFILE) ? 0 : -1;
}

static int cs_put(void *ctx, int slot, int which, const uint8_t *buf, uint32_t len)
{
    static uint8_t cs_back[CS_ZCAP] __attribute__((aligned(4)));
    uint32_t dir, cl, size;
    char name[12];
    int r;

    (void)ctx;
    if (len > CS_ZCAP)
        return -1;                      /* a key or record larger than we stage: refuse */
    if ((r = cs_dir(1, &dir)))
        return -1;
    cs_name(name, slot, which);
    /* what a power cut left of an older one there: gone first, not only
     * given back */
    if ((r = fat_wipe(dir, name)) && r != E_NOFILE && r != E_TOOBIG)
        return -1;                      /* (E_TOOBIG: a file of that name, but none of ours) */
    memcpy(cs_buf, buf, len);           /* into the aligned scratch for fat_write */
    if (fat_done(fat_write(dir, name, (const uint8_t *)cs_buf, len, CS_DATE, 0)))
        return -1;
    /* read back: cert_store_add() wipes the certificate this one replaces
     * next, and itself reads only the Cn.CRT again */
    if (fat_find_in(dir, name, 0, &cl, &size) || size != len ||
        fat_load(cl, size, cs_back, sizeof cs_back) || memcmp(cs_back, buf, len))
        return -1;
    return 0;
}

/* Fill @io with the card-backed certificate store. */
void cert_store_card_io(struct cert_io *io)
{
    io->read_crt = cs_read_crt;
    io->read_der = cs_read_der;
    io->wipe = cs_wipe;
    io->put = cs_put;
    io->state = cs_state;
    io->ctx = 0;
}
