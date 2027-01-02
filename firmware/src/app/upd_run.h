/* The online update in the running radio (upd_run.c): app/update.c with
 * the Wi-Fi transport (upd_net.h), the release keys (update_keys.h), the
 * radio's conditions, the work memory and the update's own task.
 *
 *  - At each start (upd_run_start, from main.c's card_ready in the remote
 *    task, right after sdp_start made \SHACKBOX and before anything else
 *    writes the card or the APP files are used further): a cut update,
 *    download or rollback is mended (upd_recover) and the radio restarted
 *    when files changed. A card with nothing to mend costs three directory
 *    lookups: no work memory, no task, no library.
 *  - SET > Online Update (upd_ui.c) asks for CHECK, DOWNLOAD, INSTALL or
 *    GO BACK (upd_run_ask, the gui task); the remote task, which owns the
 *    card, runs it at its next turn (upd_run_poll) in a task of its own
 *    (STACK: the signature check needs ~18 KB) and waits for it, feeding
 *    the watchdog, so the card has one user at a time. DOWNLOAD goes on in
 *    the background (Bruce, 2026-12-27): its task lends the card back while
 *    it waits for the network, any page may be open meanwhile, and a popup
 *    says when it is done (upd_ui_watch). Asked for by hand only: there is
 *    no background check (Bruce, 2026-12-24).
 *  - Never while transmitting, nor while SET > Function > Transmit is ON
 *    (the radio's "transmitting" for the planner: refused at the touch, a
 *    download stopped if it comes ON; and while a job changes the card
 *    tx_guard refuses every key-up, tx_guard_card_work), nor on a low battery
 *    (radio_vd_mv < BATT_CLEAR_MV). Nothing here keys, or can key.
 *  - Card files only (update.c's allow-list): never the radio's flash or
 *    EEPROM, Icom's files, settings, EEPROM backups, WIFI.TXT or logs.
 *
 * The trial of a new APP.BIN or DSPPROG.BIN (update.h). What it catches:
 * a new version that crashes, hangs or has to be cut off in UPD_TRIAL_BOOTS
 * starts in a row; the start after those puts the old version back. After a
 * crash BOOT.BIN waits with the reason on its screen, so each of these
 * starts is the owner's: POWER held for 1 s to switch off, then on.
 * Switching off, restarting or starting an app the normal way is a good
 * end, however soon, and takes the count back to none. The power pulled
 * cannot be told from a hang: it counts until the version is confirmed.
 * What it does NOT catch (a card reader, or GO BACK where the screen works):
 *  - a crash or a hang before upd_run_start, in main.c's start or in
 *    card_ready's lines above it: the count is never reached;
 *  - a version whose screen stays dark or frozen but that switches off
 *    normally: it is never confirmed, and never put back by itself either;
 *  - a crash after it was confirmed.
 *
 * Tried on a radio (2026-12-27): the module's TLS to shackbox.app, whole
 * downloads, INSTALL, the trial, GO BACK. Not yet: a power cut during one. */
#ifndef UPD_RUN_H
#define UPD_RUN_H

#include <stdint.h>
#include "shackbox_update.h"

enum { UPR_NONE, UPR_CHECK, UPR_GET, UPR_INSTALL, UPR_ROLLBACK, UPR_RECOVER, UPR_TRIAL };

/* A core-program install (APP.BIN / DSPPROG.BIN) is on trial (H1): after
 * UPD_TRIAL_BOOTS starts in a row that ended badly the next one puts the
 * old version back by itself. Three, not two: a radio run from a mains
 * supply that is switched off at the wall ends badly each time too. It is
 * confirmed (kept) once the radio has been up UPD_CONFIRM_MS and then the
 * screen's task and the radio's (the DSP started) are both seen running
 * UPD_PROOF_MS apart; until then it stays on trial. */
#define UPD_TRIAL_BOOTS 3
#define UPD_CONFIRM_MS  60000u
#define UPD_PROOF_MS    2000u
#define UPD_RETRY_MS    10000u          /* the card refused: asked again */

/* consent bits, as sbx_upd_start_in's */
#define UPR_OLDER   1                   /* the same or an older release agreed */
#define UPR_CHANNEL 2                   /* another channel agreed */

struct upd_run_status {
    int busy;                           /* a job asked or running */
    int op, result;                     /* the last job (UPR_*) and its result (update.h, < 0 failed) */
    int state, reason, card_err;        /* the planner's (upd_state, upd_reason), the card's */
    int net_err, http;                  /* the transport's last failure (upd_net.h), its HTTP status */
    int net_code;                       /* ... the Wi-Fi module's own code, 0 none */
    uint32_t net_addr;                  /* ... the address it went to (the first number highest), 0 none */
    int offered, downloaded;
    struct sbx_upd_info info;           /* the offer, when offered */
    char notes[68];                     /* its notes line ("" none) */
    uint32_t done, total;               /* bytes checked, in all, while downloading */
    int mended;                         /* this start mended a cut update (upd_recover 1) */
    int start_err;                      /* < 0: this start's recovery failed (left for the next) */
    int unread;                         /* ... no: the card could not be read, so it is not known if there is one */
    int mixed;                          /* a cut update was undone, but a file of the new version may be left */
    uint32_t ended;                     /* jobs ended since the start: a new number, a new result */
    int trial_err;                      /* < 0: the new version kept failing, and the old one could not be put back */
};

/* the gui task: ask for @op (UPR_CHECK ... UPR_ROLLBACK) with @consent;
 * 0 taken, -1 one is asked or running already */
int upd_run_ask(int op, int consent);
/* any task: what the update is doing, a copy */
void upd_run_status(struct upd_run_status *out);
/* the remote task, every turn (main.c card_poll): an asked job run */
void upd_run_poll(void);
/* the remote task, once the card is open (main.c card_ready), after
 * sdp_start: the start's recovery, and a trial boot's count/auto-revert */
/* 1: the card was changed and the radio is about to restart; else 0. Called
 * with SET > Function > Transmit still OFF (main.c: turned on again as left
 * only after it, and not when it says 1): a version that failed its trial
 * is not put back while Transmit is ON. */
int upd_run_start(void);
/* the remote task, every turn (main.c card_poll): once a core install's
 * trial has run well (UPD_CONFIRM_MS, UPD_PROOF_MS), keep the new version:
 * two small files deleted, no work memory, whatever the page holds. Cheap
 * until then (a tick compare). */
void upd_run_confirm_tick(void);
/* the screen's task and the radio's, every turn: still running */
enum { UPD_ALIVE_SCREEN, UPD_ALIVE_RADIO, UPD_ALIVE_N };
void upd_run_alive(int who);
/* switching off: wait up to @ms for a job's end (its card write whole; a
 * download ends by itself once Wi-Fi is off). 1 if none runs any more. */
int upd_run_off_wait(unsigned ms);
/* the program is ending as it should (main.c app_switch_off, app_leaving):
 * this start counts as good. Nothing when none was counted. */
void upd_run_leaving(void);

/* the running build's release number and channel (0 release, 1 beta):
 * update_keys.h's, set by the release build (Makefile UPD_SEQ, UPD_CHANNEL) */
uint32_t upd_run_seq(void);
int upd_run_channel(void);
/* BETA BUILDS (settings upd_beta, OFF as delivered): CHECK reads the beta
 * builds' folder. They are signed with the same key and checked, installed
 * and taken back as any release. */
int upd_run_beta(void);
/* the release keys built in (update_keys.h): 0 means nothing is accepted */
int upd_run_keys(void);

#endif
