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
 *    the watchdog, so the card has one user at a time. Manual only: there
 *    is no background check (Bruce, 2026-12-24).
 *  - Never while transmitting, nor while SET > Function > Transmit is ON
 *    (the radio's "transmitting" for the planner: refused at the touch, a
 *    download stopped if it comes ON), nor on a low battery
 *    (radio_vd_mv < BATT_CLEAR_MV). Nothing here keys, or can key.
 *  - Card files only (update.c's allow-list): never the radio's flash or
 *    EEPROM, Icom's files, settings, EEPROM backups, WIFI.TXT or logs.
 *
 * NOT YET TRIED ON A RADIO: the module's TLS to shackbox.app, a whole
 * download and swap over Wi-Fi, a power cut during one. */
#ifndef UPD_RUN_H
#define UPD_RUN_H

#include <stdint.h>
#include "shackbox_update.h"

enum { UPR_NONE, UPR_CHECK, UPR_GET, UPR_INSTALL, UPR_ROLLBACK, UPR_RECOVER, UPR_TRIAL, UPR_CONFIRM };

/* A core-program install (APP.BIN / DSPPROG.BIN) is on trial (H1): the new
 * build gets UPD_TRIAL_BOOTS starts to run well; after that many
 * un-confirmed boots the old version is put back by itself. It is
 * confirmed (kept) once the radio has been up UPD_CONFIRM_MS without a
 * crash since the trial boot. */
#define UPD_TRIAL_BOOTS 2
#define UPD_CONFIRM_MS  60000u

/* consent bits, as sbx_upd_start_in's */
#define UPR_OLDER   1                   /* the same or an older release agreed */
#define UPR_CHANNEL 2                   /* another channel agreed */

struct upd_run_status {
    int busy;                           /* a job asked or running */
    int op, result;                     /* the last job (UPR_*) and its result (update.h, < 0 failed) */
    int state, reason, card_err;        /* the planner's (upd_state, upd_reason), the card's */
    int net_err, http;                  /* the transport's last failure (upd_net.h), its HTTP status */
    int offered, downloaded;
    struct sbx_upd_info info;           /* the offer, when offered */
    char notes[68];                     /* its notes line ("" none) */
    uint32_t done, total;               /* bytes checked, in all, while downloading */
    int mended;                         /* this start mended a cut update (upd_recover 1) */
    int start_err;                      /* < 0: this start's recovery failed (left for the next) */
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
void upd_run_start(void);
/* the remote task, every turn (main.c card_poll): once a core install's
 * trial has run cleanly for UPD_CONFIRM_MS, keep the new version (confirm,
 * dropping TRIAL.TXT). Cheap until then (a tick compare). */
void upd_run_confirm_tick(void);

/* the running build's release number and channel (0 release, 1 beta):
 * update_keys.h's, set by the release build (Makefile UPD_SEQ, UPD_CHANNEL) */
uint32_t upd_run_seq(void);
int upd_run_channel(void);
/* the release keys built in (update_keys.h): 0 means nothing is accepted */
int upd_run_keys(void);

#endif
