/* update.c: the online update on the radio's side (docs/UPDATE_MANIFEST.md,
 * docs/cloud/update-radio.md). shackbox-modes' planner (shackbox_update.h,
 * sbx_upd_*) decides and checks every byte; this module does its card
 * actions through the FAT code (fs/fat.c) and feeds it what the firmware's
 * transport fetches. Card files only: never the radio's flash or EEPROM,
 * never Icom's files, settings, EEPROM backups, WIFI.TXT or logs (the
 * manifest's allow-list, and upd_path_allowed() here again).
 *
 * Every step leaves a card that the next start mends (upd_recover):
 *  - \SHACKBOX\UPDBUSY.TXT, empty (one directory sector, no cluster), is
 *    made before an update, rollback or recovery changes anything and
 *    deleted when it ends: while it is there a power cut may have left
 *    lost clusters, and upd_recover gives them back (upd_sweep.c);
 *  - \SHACKBOX\UPDATE\DOWNLOAD.TXT, the signed manifest of a download in
 *    progress: its temporary files are deleted at the next start;
 *  - PENDING.TXT (the planner's): the swap was cut, the old files go back.
 *  - KEPT.TXT (the planner's): what each file was that the last install
 *    replaced, so the way back is there from the first online update on
 *    and a kept copy is checked before it is used.
 * The update's own files carry one fixed date and time: a program file with
 * another, not known from the manifests or KEPT.TXT, is the owner's, copied
 * by hand, and nothing but his own touch (GO BACK, INSTALL) replaces it.
 * APP.BIN, BOOT.BIN and DSPPROG.BIN are never missing on the card, at any
 * card write: a file is replaced by one directory sector (fat_stream_end)
 * and an installed file is copied, not renamed, to its kept name. During
 * the swap the card may hold old and new files together until the next
 * start's upd_recover puts the old set back (the swap's last write makes
 * the new set the installed one).
 *
 * One task (the one that owns the card), nothing at interrupt time. Tested
 * on the PC only (tests/test_update.c); not wired into start-up, menus or
 * the Wi-Fi task. */
#ifndef UPDATE_H
#define UPDATE_H

#include <stdint.h>

/* What the firmware supplies. The transport fetches; it never writes the
 * card. All but fetch_manifest, file_open, file_read may be 0. */
struct upd_io {
    void *ctx;
    /* the manifest (at most UPD_MANIFEST_MAX bytes) into @buf; 0, or < 0 failed */
    int (*fetch_manifest)(void *ctx, uint8_t *buf, uint32_t room, uint32_t *len);
    /* file @index of the manifest, @card_path ("IC-705/APP.BIN") @size
     * bytes: 0 opened, < 0 failed */
    int (*file_open)(void *ctx, uint32_t index, const char *card_path, uint32_t size);
    /* > 0 bytes read into @buf, 0 the end, < 0 the connection failed */
    int (*file_read)(void *ctx, uint8_t *buf, uint32_t room);
    void (*file_close)(void *ctx);
    /* 0, or called as an unchanged file's bytes are taken from the card, not
     * asked for by file_open: the page's progress */
    void (*copied)(void *ctx, uint32_t n);
    /* the radio: 0 means battery_ok 1, transmitting 0 */
    int (*battery_ok)(void *ctx);
    int (*transmitting)(void *ctx);
    /* asked once an install, rollback or recovery has ended on the card */
    void (*restart)(void *ctx);
};

/* The work memory, lent for as long as the module is used (an update
 * session, or a recovery): at its head the library's planner
 * (upd_plan_size(): sbx_upd_work_size(), about 13 KB, made there by
 * upd_init and marked unused by upd_end), then three manifests (12 KB)
 * and a buffer of at least one cluster (the card's: up to 64 KB) for
 * copying and streaming; the lost-cluster sweep uses all of it but the
 * planner for two bitmaps of the card's clusters (2 bits each: 64 KB for
 * 256K clusters, a 8 GB card of 32 KB clusters). 4-byte aligned. */
#define UPD_MANIFEST_MAX 8192u
#define UPD_WORK_MIN     (3u * UPD_MANIFEST_MAX + 512u)

/* Results: >= 0 as said; < 0 one of these, or the planner's (-1..-29,
 * shackbox_update.h) */
enum {
    UPD_E_ARG = -40,            /* not initialised, or a bad argument */
    UPD_E_NOMEM = -41,          /* the work memory is too small for the card's clusters */
    UPD_E_CARD = -42,           /* a card action failed (upd_card_error() says which) */
    UPD_E_FETCH = -43,          /* the transport failed */
    UPD_E_FULL = -44,           /* not room enough on the card for this update */
    UPD_E_RECOVER = -45,        /* a cut update is on the card: upd_recover() first */
    UPD_E_NOTREADY = -46,       /* no \SHACKBOX folder (made at start) */
    UPD_E_STATE = -47,          /* not now (nothing offered, nothing downloaded ...) */
    UPD_E_FAILED = -48,         /* the update stopped, nothing installed: upd_reason() */
    UPD_E_BROKEN = -49,         /* a file could not be put back: the next start tries again (if that
                                 * keeps failing, a card reader) */
    UPD_E_TOOBIG = -50,         /* a file bigger than ShackBox can use (upd_file_fits): nothing written */
};

/* 1 if the update's file @path (as the manifest names it, "IC-705/BOOT.BIN")
 * of @size bytes can be used once installed; 0 not: a BOOT.BIN bigger than
 * restart.c reads into USB's window (include/stage_mem.h BOOT_FILE_MAX),
 * which no restart, app start or way back could start again */
int upd_file_fits(const char *path, uint32_t size);

/* @keys32: the trusted release public keys (1..4, 32 bytes each);
 * @installed_seq and @channel (0 release, 1 beta) the running release;
 * @model this build's radio model (UPD_MODEL, e.g. "IC-705"): a manifest
 * for another model is refused (M1). @work: @work_size bytes, at least
 * upd_plan_size() + UPD_WORK_MIN, the caller's until upd_end(). */
int upd_init(const struct upd_io *io, const uint8_t *keys32, int nkeys, uint32_t installed_seq,
             int channel, const char *model, uint8_t *work, uint32_t work_size);

/* 1 between upd_init and upd_end: the page (upd_run.c) and the console
 * (update_cmd.c) share the one planner, so neither starts over the other. */
int upd_in_use(void);

/* A job of the update runs in a task of its own while the remote task waits
 * (upd_run.c, update_cmd.c say so): it may be in the middle of a card write,
 * so nobody else writes the card (main.c app_switch_off). */
void upd_set_working(int on);
int upd_working(void);

/* 1 if a cut update was undone without a word of what the files were
 * (neither KEPT.TXT nor an earlier manifest), so that an app or a map of the
 * new version may be left: until the next install or way back. */
int upd_mixed(void);

/* 1 once an install or a way back is done and the restart is due: the
 * program running is not the card's any more. */
int upd_card_changed(void);
/* the card was opened again under a download (maybe another card): its open
 * file is let go as it is, nothing more is written or deleted, and the
 * marker stays on the card it was for: that card's next start mends it */
void upd_card_gone(void);

/* Bytes of the work memory the planner takes (a multiple of 4). */
uint32_t upd_plan_size(void);

/* The end of a session: the planner marked unused (sbx_upd_work_done) and
 * the module not initialised, so the caller may free the work memory. Every
 * call but upd_init then refuses (UPD_E_ARG). Not initialised: nothing. */
void upd_end(void);

/* At start, once the card is mounted, before anything else writes it:
 * 0 nothing to do; 1 a cut update, download or rollback was mended (the
 * restart already asked for when the files changed); < 0 an error (the
 * card left for the next start to try again). Runs whatever the battery. */
int upd_recover(void);
/* 1 if the card holds a cut update, download or rollback for upd_recover
 * to mend (\SHACKBOX\UPDBUSY.TXT, DOWNLOAD.TXT or PENDING.TXT there): only
 * looks, needs no upd_init and no library (the start's cheap test before
 * the work memory and the update's task are taken). The card mounted. */
int upd_recovery_needed(void);
/* a short wait before a read that failed is tried again (upd_sweep.c too) */
void upd_card_pause(void);

/* Fetch the manifest and offer it: the planner's verdict (0 newer, 1 same,
 * 2 older, 3 other channel, 4 too old) or < 0. Nothing on the card
 * changes. */
int upd_check(uint32_t now_s);

/* The operator's touch: download every file to its temporary name and
 * check it, then stop before anything installed is touched. @consent as
 * sbx_upd_start's. 0 all downloaded and checked; < 0 refused or failed
 * (every temporary file deleted). */
int upd_get(int consent);

/* upd_get if not done, then the swap and the restart. 0 installed (the
 * restart asked for); < 0 as upd_get, or UPD_E_FAILED when the old version
 * was put back after a card error, UPD_E_BROKEN. */
int upd_install(int consent);

/* Back to the previous version kept on the card (the restart asked for):
 * 0, or < 0 (-8 nothing to roll back; -30 a kept file missing or damaged,
 * UPD_E_FULL no room on the card: nothing changed; UPD_E_BROKEN a card
 * error on the way: the next start goes on). */
int upd_rollback(void);

/* --- the trial of a core-program install (APP.BIN / DSPPROG.BIN), H1 ---
 * After such an install the swap leaves SHACKBOX/UPDATE/TRIAL.TXT: the new
 * build is live but must prove it starts well. BOOT.BIN is never updated
 * online (card only), so the loader that starts APP.BIN is unchanged. */

/* 1 if a core install is on trial (TRIAL.TXT on the card and no cut
 * swap/rollback to mend first), UPD_E_CARD if that could not be read: only
 * looks, needs no library. */
int upd_trial_needed(void);
/* At start, when a trial is pending. TRYCOUNT.TXT counts the starts in a
 * row that did not end well: this start is written down as one, and
 * upd_trial_clean_end takes it off again when the program ends as it
 * should (switched off, restarted, an app started) or upd_confirm when it
 * has run well for a while. A crash, a hang or the power pulled leaves it.
 * With @budget of them on the card already, the old version is put back
 * (its restart asked for). If the owner has copied an APP.BIN or
 * DSPPROG.BIN of his own there since, the trial is dropped and his files
 * stay.
 * 0 on trial, no longer on trial, or put back (upd_trial_needed and the
 * restart asked say which); < 0 the old version could not be put back, or
 * the card could not be read: nothing given up, the next start tries
 * again. */
int upd_trial_boot(int budget);
/* The program is ending as it should: the starts before this and this one
 * count no more. Needs no upd_init. Only after upd_trial_boot counted this
 * start (upd_run.c). */
void upd_trial_clean_end(void);
/* The new build runs well: keep it, TRIAL.TXT and the count deleted. The
 * kept old version stays for a manual GO BACK. Needs no upd_init, and
 * leaves an offer or a download as it is. 0, or UPD_E_CARD: ask again. */
int upd_confirm(void);

/* the planner's state and reason (sbx_upd_state, sbx_upd_reason), and the
 * last card action's FAT error (0 none, E_FULL ...) */
struct sbx_upd_info;
/* what upd_check offered (shackbox_update.h): 0, or UPD_E_STATE none */
int upd_offer(struct sbx_upd_info *out);
/* the offered manifest's notes line (docs/UPDATE_MANIFEST.md) into @out:
 * its length, 0 none, -1 nothing offered */
int upd_notes(char *out, int room);
/* 1 when upd_get has every file downloaded and checked, the swap not begun */
int upd_downloaded(void);
/* the planner's bytes checked so far and in all, while downloading */
void upd_progress(uint32_t *done, uint32_t *total);
int upd_state(void);
int upd_reason(void);
int upd_card_error(void);
/* Lost clusters given back by the last sweep, FAT sectors made equal again */
void upd_sweep_counts(uint32_t *freed, uint32_t *mirrored);
/* one line for the console */
int upd_status(char *buf, int room);

/* 1 if @path (a card path, '/' between folders) is one the update may
 * write or delete at all: program files in \IC-705 (not Icom's, not
 * settings, EEPROM backups, WIFI.TXT, logs ...), maps and language packs
 * in \SHACKBOX, and \SHACKBOX\UPDATE's own files. */
int upd_path_allowed(const char *path);
/* the temporary name of manifest path @path ("IC-705/APP.BIN" ->
 * "IC-705/APP.NBI") into @out (UPD_PATH bytes) */
#define UPD_PATH 48
int upd_temp_path(const char *path, char *out);

/* The lost-cluster sweep (upd_sweep.c): FAT copies made equal to the
 * first (the one fs/fat.c reads and writes first), then every chain no
 * directory entry reaches, and no other chain runs into, given back
 * through fat_stream_cancel(). Read-only to the directories. A card it
 * cannot read whole and sure (a loop, a cluster number out of range, a
 * directory too deep) is left as it is: < 0. @mem: two bitmaps of the
 * card's clusters and 1 KB. 0 or an E_ code; counts into the two. Only
 * with fs/fat.c holding no changed sector (it has none after any of its
 * calls returned). */
int upd_sweep(uint8_t *mem, uint32_t room, uint32_t *freed, uint32_t *mirrored);
/* the memory upd_sweep needs for this card (mounted) */
uint32_t upd_sweep_need(void);

#endif
