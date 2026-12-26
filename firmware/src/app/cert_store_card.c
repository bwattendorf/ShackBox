/* The firmware card driver behind cert_store (docs/LOGGING_DESIGN.md B5.3):
 * it fills a struct cert_io with fat.h calls over \SHACKBOX\CONFIG\TQ8, the
 * eight certificate slots Cn.CRT (public) and Cn.SEA (the sealed key). The
 * pure policy (which slot, the crash-safe add/replace order, zeros over the
 * old file first) is cert_store.c's; this is only the bytes-to-the-card
 * part, so it stays small and ports with the radio. It is the remote (card)
 * task's: the GUI asks through cert_store, this does the reads and writes.
 * Nothing here parses ADIF, reaches a network, keys or tunes.
 *
 * The folder is made on demand; a read of an absent store is simply "no
 * certificates". A wipe overwrites the file with zeros (up to CS_ZCAP, which
 * covers a sealed 1024-bit key and a Cn.CRT record) and then deletes it. */
#define LOG_TAG "certst"
#include "cert_store.h"

#include "errors.h"
#include "fat.h"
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
        return fat_mkdir(cfg, CS_DIR, CS_DATE, 0, dir);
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

/* "Cn.CRT" / "Cn.SEA" for @slot into @name (8 bytes enough) */
static void cs_name(char *name, int slot, int which)
{
    const char *ext = which == CERT_WHICH_SEA ? "SEA"
                      : which == CERT_WHICH_CER ? "DER"
                                                : "CRT";
    format(name, 12, "C%d.%s", slot, ext);
}

static int cs_read_which(int slot, int which, uint8_t *buf, uint32_t cap, uint32_t *len)
{
    uint32_t dir, cl, size;
    char name[12];
    int r;

    if ((r = cs_dir(0, &dir)) == E_NOFILE)
        return CERT_IO_NONE;
    if (r)
        return -1;
    cs_name(name, slot, which);
    if ((r = fat_find_in(dir, name, 0, &cl, &size)) == E_NOFILE)
        return CERT_IO_NONE;
    if (r)
        return -1;
    if (size > cap)
        return -1;
    if (fat_load(cl, size, buf, cap))
        return -1;
    *len = size;
    return CERT_IO_OK;
}

static int cs_read_der(void *ctx, int slot, uint8_t *buf, uint32_t cap, uint32_t *len)
{
    (void)ctx;
    return cs_read_which(slot, CERT_WHICH_CER, buf, cap, len);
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
    if (size > cap)
        return -1;
    if (fat_load(cl, size, buf, cap))
        return -1;
    *len = size;
    return CERT_IO_OK;
}

static int cs_wipe(void *ctx, int slot, int which)
{
    uint32_t dir, cl, size, z;
    char name[12];
    int r;

    (void)ctx;
    if ((r = cs_dir(0, &dir)) == E_NOFILE)
        return 0;                       /* nothing there to wipe */
    if (r)
        return -1;
    cs_name(name, slot, which);
    if ((r = fat_find_in(dir, name, 0, &cl, &size)) == E_NOFILE)
        return 0;                       /* already gone */
    if (r)
        return -1;
    /* zeros over the bytes we can reach, then delete (B5.5/B5.7). A card may
     * keep old data in places a program cannot reach; the file's own
     * passphrase is the real guard. */
    z = size < CS_ZCAP ? size : CS_ZCAP;
    memset(cs_buf, 0, z);
    if (z && (r = fat_done(fat_write(dir, name, (const uint8_t *)cs_buf, z, CS_DATE, 0))))
        return -1;
    r = fat_done(fat_delete(dir, name));
    return (r == 0 || r == E_NOFILE) ? 0 : -1;
}

static int cs_put(void *ctx, int slot, int which, const uint8_t *buf, uint32_t len)
{
    uint32_t dir;
    char name[12];
    int r;

    (void)ctx;
    if (len > CS_ZCAP)
        return -1;                      /* a key or record larger than we stage: refuse */
    if ((r = cs_dir(1, &dir)))
        return -1;
    cs_name(name, slot, which);
    memcpy(cs_buf, buf, len);       /* into the aligned scratch for fat_write */
    if (fat_done(fat_write(dir, name, (const uint8_t *)cs_buf, len, CS_DATE, 0)))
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
    io->ctx = 0;
}
