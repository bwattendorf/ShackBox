/* ShackBox apps: programs on the card that BOOT.BIN loads in place of
 * APP.BIN, from \IC-705\APPS (docs/APPS.md). An app image is a BOOT.BIN-
 * style program (tools/mkboot.py's 512-byte header: magic IC705SDB,
 * version 1, load, size, entry, the image's CRC-32, the header's CRC-32,
 * remote.h struct header) with an app block in the same header at byte
 * APP_BLOCK_AT, made by tools/mkboot.py --app:
 *
 *   magic    8 bytes  "SBXAPP1\0"
 *   name    16 bytes  what the APPS page shows: printable ASCII, NUL padded
 *   version 16 bytes  the same
 *   flags    4 bytes  APP_F_*
 *   crc      4 bytes  CRC-32 of the 44 bytes before it
 *
 * and after it, at byte APP_KNOWS_AT, a word of APP_K_*: what the app
 * holds itself to beyond the flags. 0 in an app made before 2026-12-25;
 * an older ShackBox does not look at it, so it starts a newer app as ever.
 *
 * An app made with the SDK (docs/SDK_PLAN.md) has an SDK block too, at byte
 * SDK_BLOCK_AT:
 *
 *   magic    8 bytes  "SBXSDK1\0"
 *   major    2 bytes  the SDK version it was built for (lib/sdk_version.h)
 *   minor    2 bytes
 *   maker   32 bytes  who made it: 1 to 31 printable ASCII, NUL padded
 *   crc      4 bytes  CRC-32 of the 44 bytes before it
 *
 * All zeros there: one of ShackBox's own apps, or a file from before the
 * SDK. The maker is a label, not proof of who made the file.
 *
 * Little-endian, as the header. BOOT.BIN checks only the header it checks
 * for APP.BIN (remote/card.c check_header); ShackBox checks all of it
 * before it asks BOOT.BIN to start one (app/apps.c), and says why not.
 *
 * Pure: no card, no RAM addresses (the host tests run it). */
#ifndef APP_IMAGE_H
#define APP_IMAGE_H

#include <stdint.h>

#define APP_BLOCK_AT   64               /* bytes into the header */
#define APP_BLOCK_SIZE 48
#define APP_MAGIC      "SBXAPP1"        /* and its NUL: 8 bytes */
#define APP_TEXT_MAX   15               /* name and version, without the NUL */
#define APP_FILE_MAX   12               /* an 8.3 name: "XARA.BIN" */

#define APP_F_TX       1u               /* it has a transmit path (bench-locked, tx_guard) */
#define APP_F_KNOWN    APP_F_TX

#define APP_KNOWS_AT   112              /* bytes into the header */
/* bit 0 is spent: earlier development builds set it for another
 * rule (no channel in the launch block), so it is never read or set again */
#define APP_K_CP       2u               /* it holds a key-up to the code plug channel ShackBox is on (app/cp_kit.h) */

#define SDK_BLOCK_AT   128              /* bytes into the header */
#define SDK_BLOCK_SIZE 48
#define SDK_MAGIC      "SBXSDK1"        /* and its NUL: 8 bytes */
#define SDK_MAKER_MAX  31               /* without the NUL */

struct app_info {
    char name[APP_TEXT_MAX + 1];
    char version[APP_TEXT_MAX + 1];
    char maker[SDK_MAKER_MAX + 1];          /* "" one of ours, or from before the SDK */
    uint16_t sdk_major, sdk_minor;          /* 0, 0: the same */
    uint32_t flags, knows;
    uint32_t load, size, entry, image_crc;  /* from the header */
};

/* What is wrong with @head (an app file's first 512 bytes; the file is
 * @file_size bytes) as an app that must end below @limit (board.h
 * APP_MAX), or 0 with @out filled. The header as BOOT.BIN checks it
 * (check_head: magic, version, its CRC, the size, the load address and
 * entry) and the app block. The image's own CRC is not read here: the
 * caller adds up the rest of the file (crc32_more) and compares it with
 * out->image_crc. */
const char *app_image_check(const uint8_t *head, uint32_t file_size, uint32_t limit,
                            struct app_info *out);

/* 1 if @name is an app's file name: 1 to 8 of A-Z 0-9 _ -, then ".BIN"
 * (upper case, as FAT's 8.3 directory keeps it), not "APP.BIN" or
 * "BOOT.BIN"; 0 otherwise. BOOT.BIN takes no other. */
int app_image_name_ok(const char *name);

/* The app block for @name, @version and @flags into @out
 * (APP_BLOCK_SIZE bytes), as tools/mkboot.py --app writes it (the tests
 * make their images with it). 0, or -1 if a text is empty, too long or
 * not printable. */
int app_block_make(uint8_t *out, const char *name, const char *version, uint32_t flags);

/* The SDK block for @maker, built for SDK @major.@minor, into @out
 * (SDK_BLOCK_SIZE bytes), as tools/mkboot.py --maker writes it. 0, or -1
 * if @maker is empty, too long or not printable. */
int sdk_block_make(uint8_t *out, const char *maker, int major, int minor);

#endif
