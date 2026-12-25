/* The release public keys the online update trusts (app/update.c,
 * docs/UPDATE_MANIFEST.md "Keys", docs/RELEASE_KEY.md).
 *
 * The ShackBox release key, made by Bruce on 2026-12-24 with
 * `shackbox-sign keygen`: its PUBLIC half only. The secret half never
 * leaves Bruce's own PC (never the repository, the site, the radio or a
 * cloud machine); Bruce signs each release's MANIFEST.TXT with it
 * (docs/RELEASE_CHECKLIST.md). Never put a secret key here, and never the
 * host tests' TEST key (its secret is the SHA-256 of a public sentence:
 * anybody can sign with it; tools/test_update_keys.py fails the tests if
 * it is here). 1 to 4 keys, 32 bytes each, so a new key can be added
 * before an old one is retired.
 *
 * The release number and channel of this build: the release build sets
 * them (src/Makefile UPD_SEQ, UPD_CHANNEL; docs/RELEASE_CHECKLIST.md); a
 * build without them is release 0 on the beta channel, so any signed beta
 * release is offered to it as newer. */
#ifndef UPDATE_KEYS_H
#define UPDATE_KEYS_H

#include <stdint.h>

#define UPD_NKEYS 1
static const uint8_t upd_keys[32 * UPD_NKEYS] = {
    0x34, 0xcc, 0x22, 0x03, 0x1d, 0xcb, 0x5f, 0xfe, 0x31, 0x2c, 0x02, 0x0e, 0xe8, 0x62, 0xb4, 0x94,
    0xf9, 0xdb, 0x54, 0xce, 0x57, 0x79, 0xc2, 0x8d, 0xf4, 0x2c, 0xe5, 0x12, 0x88, 0xcf, 0x80, 0x07, /* ShackBox release key 34cc22031dcb5ffe */
};

#ifndef UPD_SEQ
#define UPD_SEQ 0
#endif
#ifndef UPD_CHAN
#define UPD_CHAN 1
#endif
#define UPD_INSTALLED_SEQ ((uint32_t)(UPD_SEQ))
#define UPD_CHANNEL (UPD_CHAN)          /* 0 release, 1 beta */

/* This build's radio model: a signed manifest for another model is refused
 * (M1, docs/UPDATE_MANIFEST.md). Only IC-705 today; an IC-7110 port sets
 * its own at build time. */
#ifndef UPD_MODEL
#define UPD_MODEL "IC-705"
#endif

#endif
