/* The release public keys the online update trusts (app/update.c,
 * docs/UPDATE_MANIFEST.md "Keys", docs/RELEASE_KEY.md on cloud/shackbox-sign).
 *
 * NONE yet: no release key has been made. Until Bruce makes one (on an
 * offline PC) and its PUBLIC half is put here, the console's "update"
 * refuses to start and no manifest is accepted. Never put a secret key
 * here, and never the tests' TEST key (anybody can sign with it). 1 to 4
 * keys, 32 bytes each:
 *
 *   #define UPD_NKEYS 1
 *   static const uint8_t upd_keys[32 * 1] = { 0x.., ... };
 *
 * The release number and channel of this build: 0 and beta until each
 * APP.BIN carries its own (docs/cloud/update-radio.md, for the laptop). */
#ifndef UPDATE_KEYS_H
#define UPDATE_KEYS_H

#include <stdint.h>

#define UPD_NKEYS 0
static const uint8_t upd_keys[32] = { 0 };

#define UPD_INSTALLED_SEQ 0
#define UPD_CHANNEL 1                   /* 0 release, 1 beta */

#endif
