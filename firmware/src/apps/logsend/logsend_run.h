/* LOG SEND's work of sending (docs/LOGGING_DESIGN.md B4.6, C3): the log
 * looked through, the signed files made, sent, and their answers kept. The
 * jobs run in the app's worker (logsend_job.h), the card's part of them in
 * the remote task; the screens (logsend_sendui.c) start them and look at
 * ls_view() and ls_end().
 *
 * What makes that nothing goes twice: LOG.STA has "SENT", with the file's
 * name, before the first byte goes out, in one append of the card's; the
 * answer after. A contact with SENT and no answer is in doubt: it is never
 * put in a new file; the same file goes once more, an hour later at the
 * earliest, and then only when the operator says so. A file LoTW took is
 * never sent again.
 *
 * The passphrase and the opened key are here only from the operator's ENT
 * to the last signature: both gone before anything is connected. */
#ifndef LOGSEND_RUN_H
#define LOGSEND_RUN_H

#include <stdint.h>
#include "cert_flow.h"
#include "cert_logic.h"
#include "logsend_queue.h"

#define LS_PASS_MAX   129               /* as LOGSEND_PASS_MAX: 128 and its end */
#define LS_KEY_MAX    2048              /* the PKCS#8 key of a certificate */
#define LS_PER_FILE   100               /* contacts in a file: 64 kB at most (B4.6) */
#define LS_FILES_MAX  10                /* files signed at one press */
#define LS_AGAIN_S    3600              /* a file in doubt: not again before */
#define LS_HELD_MAX   60                /* of those held or refused, the list shows */

enum { LSV_NONE, LSV_READY, LSV_NO_LOG, LSV_NO_MEM, LSV_CARD, LSV_STOPPED };
#define LS_WHY_REFUSED 100              /* in the list, besides LSH_*: LoTW said no */
struct ls_view {
    int state;                          /* LSV_* */
    int waiting, doubt, taken, refused, held;       /* contacts */
    int due;                            /* files in doubt that may go again now */
    int later;                          /* ... and that may not yet, or wait for the operator */
    int signed_files;                   /* made, and not gone yet: no passphrase needed */
    int slot;                           /* the certificate of the first one waiting, -1 none */
    char call[17];
    int others;                         /* those waiting that are another certificate's */
    struct { char call[17], date[11]; uint8_t why; } list[LS_HELD_MAX];
    int listed;
};
const struct ls_view *ls_view(void);

/* how the last job ended */
enum {
    LSE_NONE,
    LSE_DONE,                           /* all of it sent and taken */
    LSE_SIGNED,                         /* the signing's: files made */
    LSE_PASS,                           /* a wrong passphrase, or the sealed file damaged */
    LSE_KEY,                            /* the key or the certificate can not be read */
    LSE_STOPPED,
    LSE_NO_NET, LSE_NOT_CHECKED,        /* no connection: nothing sent */
    LSE_DOUBT,                          /* sent, no answer */
    LSE_REFUSED,                        /* LoTW's no: @words */
    LSE_CARD,
    LSE_DAY,                            /* all of the day's file names used */
    LSE_OFF,                            /* a switch is OFF: nothing opened */
    LSE_GONE                            /* the file in doubt is not on the card any more */
};
struct ls_end {
    int why;                            /* LSE_* */
    int taken;                          /* contacts LoTW took, of this press */
    char words[72];                     /* the server's, plain ASCII */
};
const struct ls_end *ls_end(void);

/* where the job is, for the screen; any task */
enum { LSP_LOG, LSP_OPEN, LSP_SIGN, LSP_LINK, LSP_SEND, LSP_ANSWER };
void ls_progress(int *phase, uint32_t *done, uint32_t *of);

/* before a job: the time now (0 not known) and today good enough to say a
 * certificate is over (y 0 not); the master and LoTW's switch both ON;
 * the owner's allowance for a server not checked */
void ls_run_with(uint32_t utc, struct cert_date today, int on, int unchecked);
/* ls_job_start()'s work: */
void ls_run_look(void);                 /* the log and LOG.STA looked through: ls_view() */
void ls_run_sign(void);                 /* the files for ls_view()->slot made, under ls_run_pass()'s */
void ls_run_send(void);                 /* those in doubt that are due, then those made */
void ls_run_again(void);                /* the operator's TRY AGAIN: refused and in doubt may go again */

void ls_run_pass(const char *pass);     /* the gui task: the passphrase, for ls_run_sign */
void ls_run_stop(void);                 /* any task: no more; the job ends by itself, soon */
/* any task: the passphrase or the key is here */
int ls_run_secret(void);
/* the passphrase and the key gone. While the worker has them (from
 * ls_job_start on) it is ls_run_stop()'s and the worker's to do */
void ls_run_wipe(void);
#if SIM
void ls_run_demo(int work);             /* made-up counts for the pictures; @work: as if it signed */
#endif

#endif
