/* LOG SEND's work of sending (docs/LOGGING_DESIGN.md B4.6, C3): the log
 * looked through, the signed files made, sent, and their answers kept. The
 * jobs run in the app's worker (logsend_job.h), the card's part of them in
 * the remote task; the screens (logsend_sendui.c) start them and look at
 * ls_view() and ls_end().
 *
 * What makes that nothing is signed or goes twice: a signed file and its
 * contacts are in LOG.STA ("SIGNED") as soon as it is on the card; "SENT"
 * before the first byte goes out, in one append of the card's; the answer
 * after. A contact in a signed file is never put in a new one; that file goes
 * at the next SEND, whenever that is, or the operator uploads it on a PC and
 * says so (BYHAND). One with SENT and no answer is in doubt: the same file
 * goes once more, an hour later at the earliest, and then only when the
 * operator says so. A file LoTW took is never sent again.
 *
 * The passphrase and the opened key are here only from the operator's ENT
 * to the last signature: both gone before anything is connected. */
#ifndef LOGSEND_RUN_H
#define LOGSEND_RUN_H

#include <stdint.h>
#include "cert_flow.h"
#include "cert_logic.h"
#include "logsend_net.h"
#include "logsend_queue.h"
#include "logsend_rows.h"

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
    int signed_, byhand;                /* in a file not sent yet; in one the operator uploaded */
    int due;                            /* files in doubt that may go again now */
    int later;                          /* ... and that may not yet, or wait for the operator */
    int signed_files;                   /* made, and not gone yet: no passphrase needed */
    int files;                          /* those that may go or be marked, of the list below */
    struct { char name[13]; uint8_t n, sent, gone; } file[LS_FILES];       /* sent: 1 in doubt, 0 never sent;
                                         * gone: not on the card any more */
    int slot;                           /* the certificate of the first one waiting, -1 none */
    char call[17];
    int others;                         /* those waiting that are another certificate's */
    int test;                           /* that certificate is a test one, not the ARRL's: signed to the card at most */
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
    LSE_GONE,                           /* the file is not on the card any more */
    LSE_CHANGED,                        /* it is not what this radio signed: not sent */
    LSE_TEST_FILE,                      /* it was signed with a test certificate: not sent */
    LSE_MARKED,                         /* the file is down as uploaded by hand */
    LSE_ANEW,                           /* a file that is gone: its contacts wait again */
    LSE_TEST,                           /* signed with a test certificate: a file to look at, in no journal, never sent */
    LSE_FULL,                           /* LS_FILES files are open: none signed */
    LSE_LINK, LSE_NO_LINK               /* CHECK LINK's: the server is LoTW's; no, or no link: @link */
};
struct ls_end {
    int why;                            /* LSE_* */
    int taken;                          /* contacts LoTW took, of this press */
    int signed_, files;                 /* contacts signed by it, and in how many files */
    char file[13];                      /* a signed file on the card that was not sent; LSE_GONE, LSE_CHANGED: that one; "" none */
    char words[72];                     /* the server's, plain ASCII */
    struct ls_link link;                /* LSE_NOT_CHECKED, LSE_NO_NET, LSE_LINK, LSE_NO_LINK */
};
const struct ls_end *ls_end(void);

/* where the job is, for the screen; any task */
enum { LSP_LOG, LSP_OPEN, LSP_SIGN, LSP_LINK, LSP_SEND, LSP_ANSWER, LSP_REC, LSP_SAVE };        /* the last two: logsend_rec.h's */
void ls_progress(int *phase, uint32_t *done, uint32_t *of);

/* before a job: the time now (0 not known) and today good enough to say a
 * certificate is over (y 0 not); the master and LoTW's switch both ON */
void ls_run_with(uint32_t utc, struct cert_date today, int on);
/* ls_job_start()'s work: */
void ls_run_look(void);                 /* the log and LOG.STA looked through: ls_view() */
void ls_run_sign(void);                 /* the files for ls_view()->slot made, under ls_run_pass()'s */
void ls_run_send(void);                 /* those signed and not sent, and those in doubt that are due */
void ls_run_one(void);                  /* the file ls_run_pick() named, now */
void ls_run_mark(void);                 /* it was uploaded by hand: never sent, its contacts never signed again */
void ls_run_anew(void);                 /* it is not on the card any more: its contacts wait again */
void ls_run_again(void);                /* the operator's TRY AGAIN: refused and in doubt may go again */
/* CHECK LINK: LoTW's server connected to and checked, and closed: nothing
 * is sent, so no switch, certificate or passphrase is asked for */
void ls_run_link(void);
const char *ls_run_link_line(void);     /* any task: how the last one ended, for the console and the log; "" none */

void ls_run_pick(const char *name);     /* the gui task, before ls_run_one, ls_run_mark: one of ls_view()->file[] */
void ls_run_pass(const char *pass);     /* the gui task: the passphrase, for ls_run_sign */
void ls_run_stop(void);                 /* any task: no more; the job ends by itself, soon */
/* any task: the passphrase or the key is here */
int ls_run_secret(void);
/* the passphrase and the key gone. While the worker has them (from
 * ls_job_start on) it is ls_run_stop()'s and the worker's to do */
void ls_run_wipe(void);
#if SIM
void ls_run_demo(int work);             /* made-up counts for the pictures; @work 1: as if it signed, 2 connects, 3 a test certificate's */
#endif

#endif
