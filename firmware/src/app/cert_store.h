/* The LOG SEND certificate store on the card (docs/LOGGING_DESIGN.md B5.3):
 * up to 8 certificates in \SHACKBOX\CONFIG\TQ8, each as two files,
 *   Cn.CRT  the public fields (call, entity, dates, serial) and the name of
 *           its location profile -- not secret, so the list shows without
 *           unlocking;
 *   Cn.SEA  the private key, sealed under the passphrase (crates/tq8).
 *
 * This module is the pure, host-tested policy over that store: the Cn.CRT
 * record format, which slot a certificate takes (a free one, or the one it
 * replaces), and the add / replace / remove sequence -- in particular that
 * the OLD files are overwritten with zeros before a replace writes the new
 * ones or a remove deletes them (B5.5 Remove/Replace, B5.7). The card I/O
 * itself is a small vtable the firmware fills with fat.h (cert_store_card.c)
 * and a test fills with RAM (tests/test_cert_store.c), so the ordering is
 * checked without a formatted card. Nothing here parses ADIF, keys or tunes.
 */
#ifndef CERT_STORE_H
#define CERT_STORE_H

#include <stdint.h>
#include "cert_logic.h"         /* struct cert_fields */

#define CERT_SLOTS        8
#define CERT_SERIAL_MAX   24    /* the certificate serial, as text */
#define CERT_PROFILE_MAX  16    /* the location-profile name */
#define CERT_REC_MAX      256   /* a serialized Cn.CRT record fits in this */

/* One certificate's stored public record (its Cn.CRT). */
struct cert_rec {
    struct cert_fields f;               /* call, dxcc, the validity and QSO dates, issuer */
    char serial[CERT_SERIAL_MAX];       /* NUL-ended */
    char profile[CERT_PROFILE_MAX];     /* the location profile's name, NUL-ended */
};

/* Serialize @r into @out (at most @cap). Bytes written, or -1 if it will
 * not fit. The format is our own small text; cert_rec_parse reads it back. */
int cert_rec_write(const struct cert_rec *r, uint8_t *out, uint32_t cap);

/* Parse a Cn.CRT record from @data (@len). 0 and *@r filled, or -1 if the
 * record has no call (unusable). Unknown lines are ignored; missing fields
 * default (dates 0, dxcc -1, profile ""). */
int cert_rec_parse(const uint8_t *data, uint32_t len, struct cert_rec *r);

/* Which file of a slot. */
#define CERT_WHICH_CRT 0
#define CERT_WHICH_SEA 1
#define CERT_WHICH_CER 2       /* Cn.DER: the public certificate DER (not secret) */
#define CERT_DER_MAX   2048    /* its longest (an ARRL one is about 1200 bytes) */

/* read_crt result codes (besides a negative card error). */
#define CERT_IO_OK   0
#define CERT_IO_NONE 1          /* the slot is empty (no Cn.CRT) */
#define CERT_IO_BAD  2          /* a key is there, but its Cn.CRT can not be read */

/* what a slot holds (cert_io.state) */
#define CERT_AT_EMPTY 0
#define CERT_AT_KEY   1         /* a sealed key, whatever else */
#define CERT_AT_RESTS 2         /* files, but no key: a removal the power cut */

/* The card I/O the firmware or a test provides. All calls take the slot
 * 0..CERT_SLOTS-1. A negative return is a card error (E_ code). */
struct cert_io {
    /* Read slot's Cn.CRT into @buf: CERT_IO_OK and *@len, CERT_IO_NONE,
     * CERT_IO_BAD, or a negative error. */
    int (*read_crt)(void *ctx, int slot, uint8_t *buf, uint32_t cap, uint32_t *len);
    /* Read slot's Cn.DER (the public certificate DER) into @buf: CERT_IO_OK
     * and *@len, CERT_IO_NONE (not there), or a negative error. The sender
     * needs it for the .tq8 tCERT record (B4.2). May be null in an old
     * provider that predates it (then cert_store_read_der says CERT_IO_NONE). */
    int (*read_der)(void *ctx, int slot, uint8_t *buf, uint32_t cap, uint32_t *len);
    /* Overwrite slot's @which file with zeros (its whole current length)
     * and then delete it. 0, or a negative error. Deleting an absent file
     * is 0. This is the "zeros first" secure wipe. */
    int (*wipe)(void *ctx, int slot, int which);
    /* Write slot's @which file with @len bytes at @buf. 0, or a negative
     * error. */
    int (*put)(void *ctx, int slot, int which, const uint8_t *buf, uint32_t len);
    /* CERT_AT_*, or a negative error */
    int (*state)(void *ctx, int slot);
    void *ctx;
};

/* Finish what a power cut left half done: a slot with files but no key (the
 * key goes first) is a removal, or a replace's old one, and its other files
 * hold the ham's name: wiped. At each look at the store, before the list; the
 * card's task, as all of this. Returns how many slots, or -1 on a card error. */
int cert_store_tidy(const struct cert_io *io);

/* List the store: for each slot, @used[slot] = CERT_USED and @recs[slot]
 * filled if a Cn.CRT is there; CERT_DAMAGED if there is a key but its Cn.CRT
 * can not be read: it can sign nothing, only be removed, and its slot is not
 * free; else 0. Returns the number of slots taken, or -1 on a card error
 * (then *@err is the slot that failed). */
#define CERT_USED    1
#define CERT_DAMAGED 2
int cert_store_list(const struct cert_io *io, struct cert_rec recs[CERT_SLOTS],
                    int used[CERT_SLOTS], int *err);

/* The slot whose certificate has @call (upper-case, NUL-ended) and @dxcc and
 * is (@arrl) the ARRL's or a test one, or -1 if none; -2 on a card error. A
 * test certificate never takes the place of a real one. */
int cert_store_find(const struct cert_io *io, const char *call, int32_t dxcc, int arrl);

/* A free slot (0..CERT_SLOTS-1), or -1 if the store is full; -2 on a card
 * error. */
int cert_store_free_slot(const struct cert_io *io);

/* add_result codes (negative; a success returns the slot 0..7). */
#define CERT_ADD_FULL  -1      /* no free slot and nothing to replace */
#define CERT_ADD_IO    -2      /* a card error partway (see the log) */
#define CERT_ADD_OLD_KEPT 0x100 /* with the slot: the new one is stored, but the old key could not be erased */
#define CERT_ADD_SLOT(r) ((r) & 0xff)

/* Add or replace a certificate, crash-safe: a power cut at any step leaves
 * either the old certificate or the new one usable, never neither.
 *
 * The new certificate is always written into a FREE slot first -- its
 * Cn.SEA (the key, @sealed/@sealed_len), then its Cn.CRT -- and then read
 * back and checked before anything old is touched. Only once the new slot
 * is proven readable is the OLD slot (if @r's call and entity were already
 * loaded) wiped: its Cn.SEA (the key) then its Cn.CRT, zeros then deleted.
 * So at every moment at least one complete (Cn.SEA + Cn.CRT) certificate
 * for that call is on the card: before the new CRT lands only the old is
 * complete; from then on the new is; a crash while wiping the old leaves
 * the new complete. (A crash between the new landing and the old being
 * wiped leaves two certificates for the call briefly; the reader prefers
 * the later-issued one and the app offers to tidy -- never a lost key.)
 *
 * The public certificate DER @cert_der (@cert_der_len bytes) is written as
 * the slot's Cn.DER, after the key and before the record, so a complete
 * slot always has it (the sender signs the log with it, B4.2). It is public,
 * so it is not sealed and is not wiped as a secret -- only cleared with the
 * slot on remove/replace. Pass @cert_der_len 0 to skip it (not recommended;
 * LoTW then cannot be sent for that certificate).
 *
 * Needs a free slot even for a replace (the new is written before the old
 * goes). Returns the new slot (>= 0; with CERT_ADD_OLD_KEPT when the old
 * one's key could not be wiped: it may still be listed, for REMOVE), or
 * CERT_ADD_FULL (no free slot) or CERT_ADD_IO (a card error; the old
 * certificate, if any, is untouched). */
int cert_store_add(const struct cert_io *io, const struct cert_rec *r,
                   const uint8_t *cert_der, uint32_t cert_der_len,
                   const uint8_t *sealed, uint32_t sealed_len);

/* Read slot's public certificate DER (Cn.DER) into @buf (at most @cap):
 * CERT_IO_OK and *@len, CERT_IO_NONE (not there, e.g. a certificate loaded
 * before Cn.DER existed), or a negative card error. */
int cert_store_read_der(const struct cert_io *io, int slot, uint8_t *buf,
                        uint32_t cap, uint32_t *len);

/* Remove the certificate in @slot: its Cn.SEA (the key) then its Cn.CRT are
 * wiped (zeros, then deleted). 0, or a negative card error. */
int cert_store_remove(const struct cert_io *io, int slot);

/* Fill @io with the firmware card-backed store (\SHACKBOX\CONFIG\TQ8,
 * cert_store_card.c). The remote (card) task's; not host-tested here (no
 * FAT formatter in the cloud) -- exercised in the simulator through the app. */
void cert_store_card_io(struct cert_io *io);
/* the same card's Cn.SEA of @slot, as it is (sealed), into @buf: 0, or -1 */
int cert_store_card_key(int slot, uint8_t *buf, uint32_t cap, uint32_t *len);

/* the folder they are in (LOG SEND's sealed logins are there too): 0,
 * E_NOFILE (none yet, and not @make), or a card error */
int cert_store_card_dir(int make, uint32_t *dir);

#endif /* CERT_STORE_H */
