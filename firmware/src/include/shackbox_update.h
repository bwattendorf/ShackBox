/* Online update checks for ShackBox (shackbox-modes, crates/update and
 * crates/shackbox-ffi/src/update_if.rs; format in docs/UPDATE_MANIFEST.md).
 *
 * The firmware fetches the manifest and the files over Wi-Fi and does the
 * card actions; this library decides and checks:
 *  - the manifest is used only if it is signed (Ed25519, RFC 8032) by one
 *    of the release public keys built into the firmware, and it may only
 *    name the program files (APP.BIN, BOOT.BIN, DSPPROG.BIN, FPGATEST.BIN,
 *    WORLD.MAP, IC-705/APPS/ *.BIN, maps, language packs): never Icom's
 *    .dat files, settings, EEPROM backups, WIFI.TXT, logs or user files;
 *  - nothing starts without the operator's touch (sbx_upd_start_in), never
 *    on low battery or while transmitting; the daily check is OFF by
 *    default;
 *  - every file is downloaded to a temporary name and its size and
 *    SHA-256 checked as it arrives; one bad, short or long file and every
 *    temporary file is deleted and nothing is installed;
 *  - BOOT.BIN (the loader) is NEVER updated online: a manifest that lists
 *    IC-705/BOOT.BIN is refused (-31). An APP.BIN / DSPPROG.BIN install is
 *    done on trial: the swap leaves SHACKBOX/UPDATE/TRIAL.TXT, and the new
 *    build must start well and call sbx_upd_confirm_in; if it does not, the
 *    firmware puts the old version back (sbx_upd_rollback_in);
 *  - then the files are swapped in, the replaced ones kept to go back to
 *    (sbx_upd_rollback_in); a power cut is undone at the next start
 *    (sbx_upd_recover_in when SHACKBOX/UPDATE/PENDING.TXT is on the card).
 * The loop: sbx_upd_next_in -> do the action -> sbx_upd_done_in (or, for a
 * download, sbx_upd_data_in ... sbx_upd_file_end_in / sbx_upd_download_failed_in)
 * -> sbx_upd_next_in ... until it returns SBX_UPD_NONE.
 *
 * The planner (about 7 kB) lives in memory the caller lends, not in a
 * static: sbx_upd_work_size() bytes, from the heap while the update page
 * is open, say. Call sbx_upd_work_init once, then sbx_upd_init_in with the
 * keys, then the other *_in calls on that same pointer, then
 * sbx_upd_work_done before freeing it. One task only.
 * Tested on the PC only. Integers and pointers only. */
#ifndef SHACKBOX_UPDATE_H
#define SHACKBOX_UPDATE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_UPD_PATH 48

/* Action kinds (see crates/update/src/plan.rs Kind for the exact rules). */
#define SBX_UPD_NONE        0
#define SBX_UPD_DOWNLOAD    1 /* file `index`, `size` bytes, written to path */
#define SBX_UPD_DELETE      2 /* delete path if there; done(1) also if not */
#define SBX_UPD_RENAME      3 /* delete path2 if there, rename path -> path2 */
#define SBX_UPD_MOVE_IF     4 /* as RENAME if path is there, else nothing, done(1) */
#define SBX_UPD_EXISTS      5 /* done(1) if path is there, done(0) if not */
#define SBX_UPD_SAVE_PENDING 6 /* write the offered manifest's bytes to path, flush */
#define SBX_UPD_RESTART     7
#define SBX_UPD_VERIFY      8 /* re-read file `index` from the card at path, feed every
                               * byte to sbx_upd_verify_data_in, then sbx_upd_verify_end_in
                               * (or sbx_upd_verify_failed_in on a card error) (H2) */
#define SBX_UPD_HASH        9 /* read the file at path, whatever its size, and feed it as for
                               * VERIFY; sbx_upd_verify_missing_in if it is not there */
#define SBX_UPD_OURS       10 /* done(1) if the updater itself wrote the file at path (the date
                               * and time it gives its files), done(0) if anybody else did,
                               * sbx_upd_verify_failed_in if that cannot be read */
#define SBX_UPD_SAVE_KEPT  11 /* write sbx_upd_kept_text_in's text to path, flush */
#define SBX_UPD_COPY       12 /* copy path over path2 in one step, path stays; done(0) if path
                               * is missing or anything fails */

struct sbx_upd_action {
    int32_t  kind;
    uint32_t index;
    uint32_t size;
    char     path[SBX_UPD_PATH];   /* card path, '/' between folders, NUL */
    char     path2[SBX_UPD_PATH];
};

struct sbx_upd_info {
    uint32_t seq;
    uint32_t min_seq;
    int32_t  channel;  /* 0 release, 1 beta */
    int32_t  verdict;  /* as sbx_upd_offer_in */
    uint32_t nfiles;
    uint32_t total;    /* bytes */
    char     label[36];
};

/* Errors: -1 busy, -2 no offer, -3 too old, -4 needs older/same consent,
 * -5 needs other-channel consent, -6 low battery, -7 transmitting,
 * -8 nothing to roll back, -9 unexpected call, -10 bad argument, bad work
 * area or not initialised, -11 the manifest is for another radio model;
 * manifest: -20 size, -21 no signature, -22 bad signature, -23 unknown
 * format, -24 format, -25 bad path, -26 forbidden path, -27 duplicate,
 * -28 file count, -29 file size, -31 BOOT.BIN is not updated online
 * (install it from the card). */

/* Bytes the caller must lend (about 7 kB). */
uint32_t sbx_upd_work_size(void);
/* Make the update state in `mem` (`len` >= sbx_upd_work_size()). 0, -1
 * mem NULL, -2 len too small. The planner is not built until
 * sbx_upd_init_in. */
int  sbx_upd_work_init(void *mem, uint32_t len);
/* Mark the work area unused before the caller frees it. */
void sbx_upd_work_done(void *work);

/* model/model_len: this build's radio model (e.g. "IC-705"), so a release
 * signed for another model is refused (M1). */
int  sbx_upd_init_in(void *work, const uint8_t *keys32, int32_t nkeys, uint32_t installed_seq, int32_t channel, int32_t auto_check,
                     const uint8_t *model, uint32_t model_len);
/* Stateless (no work area). */
int  sbx_upd_ed25519_verify(const uint8_t *pk32, const uint8_t *msg, uint32_t len, const uint8_t *sig64);
void sbx_upd_set_auto_in(void *work, int32_t on);
int  sbx_upd_check_due_in(void *work, uint32_t now_s);
/* Returns 0 newer, 1 same, 2 older, 3 other channel, 4 too old, or < 0. */
int  sbx_upd_offer_in(void *work, const uint8_t *manifest, uint32_t len, const uint8_t *installed_or_null, uint32_t ilen, uint32_t now_s);
int  sbx_upd_error_line_in(void *work);
int  sbx_upd_offer_info_in(void *work, struct sbx_upd_info *out);
int  sbx_upd_file_info_in(void *work, uint32_t i, char *path48_out, uint32_t *size_out);
/* consent: bit 0 older or same release agreed, bit 1 other channel agreed */
int  sbx_upd_start_in(void *work, int32_t battery_ok, int32_t transmitting, int32_t consent);
int  sbx_upd_next_in(void *work, int32_t battery_ok, int32_t transmitting, struct sbx_upd_action *out);
int  sbx_upd_done_in(void *work, int32_t ok);
int  sbx_upd_data_in(void *work, const uint8_t *data, uint32_t len, int32_t battery_ok, int32_t transmitting);
int  sbx_upd_is_downloading_in(void *work);
int  sbx_upd_file_end_in(void *work);
int  sbx_upd_download_failed_in(void *work);
/* SBX_UPD_VERIFY: re-read a card file and check it against the manifest (H2) */
int  sbx_upd_verify_data_in(void *work, const uint8_t *data, uint32_t len);
int  sbx_upd_is_verifying_in(void *work);
int  sbx_upd_verify_end_in(void *work);
int  sbx_upd_verify_failed_in(void *work);
/* SBX_UPD_HASH: no such file */
int  sbx_upd_verify_missing_in(void *work);
/* SHACKBOX/UPDATE/KEPT.TXT: what the files were that an install replaced
 * (size and SHA-256, or none), so there is a way back also without
 * PREVIOUS.TXT. The text to write for SBX_UPD_SAVE_KEPT: its length, or
 * -10; and the card's text, given before a rollback or a recovery: 1
 * taken, 0 not a whole one. */
#define SBX_UPD_KEPT_MAX 2816
int  sbx_upd_kept_text_in(void *work, uint8_t *out, uint32_t cap);
int  sbx_upd_set_kept_in(void *work, const uint8_t *text, uint32_t len);
int  sbx_upd_abort_in(void *work);
/* previous may be NULL when KEPT.TXT was given. Refused with -8 (an offer
 * stays as it was) when neither says that a file was another before. */
int  sbx_upd_rollback_in(void *work, const uint8_t *installed, uint32_t ilen, const uint8_t *previous, uint32_t plen,
                         int32_t battery_ok, int32_t transmitting);
/* A start with TRIAL.TXT on the card (its bytes): are APP.BIN and
 * DSPPROG.BIN still that release's? Run the actions; then sbx_upd_reason_in
 * is 0 yes, 9 no (the owner copied others there: the marks dropped, the
 * files left), 6 a card error. 0, or < 0. */
int  sbx_upd_trial_check_in(void *work, const uint8_t *trial, uint32_t len);
/* The rollback without the operator: the release on trial did not start
 * well. Files the owner replaced by hand since are left. */
int  sbx_upd_trial_rollback_in(void *work, const uint8_t *installed, uint32_t ilen, const uint8_t *previous, uint32_t plen,
                               int32_t battery_ok, int32_t transmitting);
/* The new build started well (a core install's trial): keep it, drop the
 * TRIAL marker; the kept old version stays for a manual GO BACK. 0, < 0. */
int  sbx_upd_confirm_in(void *work);
int  sbx_upd_recover_in(void *work, const uint8_t *pending, uint32_t plen, const uint8_t *installed_or_null, uint32_t ilen,
                        const uint8_t *previous_or_null, uint32_t prevlen);
/* 0 idle, 1 offer, 2 busy, 3 failed, 4 done (restart), 5 rolled back,
 * 6 broken (the next start tries again; if it keeps failing, copy the card
 * with a card reader; hold POWER for stock) */
int  sbx_upd_state_in(void *work);
/* 0 none, 1 bad hash, 2 too long, 3 cut, 4 low battery, 5 transmitting,
 * 6 card error, 7 aborted, 8 not restorable, 9 the owner replaced the
 * files by hand (they are left as they are), 10 mended, but a file of the
 * new release may be left (nothing said what was there before) */
int  sbx_upd_reason_in(void *work);
void sbx_upd_progress_in(void *work, uint32_t *done, uint32_t *total);

#ifdef __cplusplus
}
#endif

#endif
