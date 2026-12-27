/* LOG SEND's other sender: the log's contacts to QRZ, eQSL, Club Log, HamQTH
 * and Wavelog, one contact a request (docs/LOGGING_DESIGN.md C3, B2;
 * docs/cloud/rc1-15-log-uploads.md). The jobs run in the app's worker as
 * logsend_run.c's do; the screens (logsend_svcui.c) start them.
 *
 * Nothing goes twice. A contact is SENT in LOG.STA, on the card, before the
 * first byte of it goes out, and only after the module has checked the
 * server; then DONE, REFUSED, or back to WAITING when the service said that
 * it did not take it in. No answer: it stays SENT, in doubt, and the radio
 * never sends it again by itself: only after the operator's TRY AGAIN. One
 * the service has is not sent again when it is edited later: these services
 * would keep both.
 *
 * The logins are opened (logsend_login.h) for a press and gone when it is
 * over, whichever way. They have to be here while it sends, for each request
 * has one in it; the passphrase goes as soon as it has opened them. */
#ifndef LOGSEND_REC_H
#define LOGSEND_REC_H

#include <stdint.h>
#include "logsend_login.h"
#include "logsend_net.h"
#include "logsend_queue.h"
#include "logsend_run.h"
#include "logsend_send.h"

/* The key that Club Log gives a program, not a user. ShackBox has none yet:
 * without it nothing is ever sent to Club Log. A build that has one names it
 * on its command line, never in a file of this repository: Club Log blocks a
 * key that it finds published. */
#ifndef LS_CLUBLOG_KEY
#define LS_CLUBLOG_KEY ""
#endif
int ls_rec_has_key(int svc);            /* 0: the service has to give ShackBox a key first */
int ls_rec_may_log_only(int svc);       /* 1: the owner may let contacts over a repeater or the internet go there */
int ls_rec_may_old(int svc);            /* 1: the owner may let those of before he switched it ON go too */

#define LS_REC_PRESS 100                /* contacts a press and a service, at most */
#define LS_REC_PAUSE_MS 1000            /* between two requests */
#define LS_REC_REQ_MAX 8192             /* a request */

/* before a job: LOGSEND.CFG as it is now, over ls_run_with() */
void ls_rec_with(const struct ls_cfg *cfg);

/* one service's contacts, for its page */
struct ls_rec_view {
    int svc, state;                     /* LSV_* */
    int waiting, older, doubt, taken, refused, held, edited;
    int stopped;                        /* it said no to the login: nothing goes until TRY AGAIN, or a new login */
    struct { char call[17], date[11]; uint8_t why; } list[LS_HELD_MAX];     /* LSH_*, LS_WHY_* */
    int listed;
};
#define LS_WHY_DOUBT 101                /* sent, no answer */
const struct ls_rec_view *ls_rec_view(void);

/* how the last job ended, for each service it was for */
enum {
    LRE_NONE,                           /* not one of them */
    LRE_DONE,                           /* those of this press sent */
    LRE_NOTHING,                        /* none waits */
    LRE_OFF, LRE_NO_LOGIN, LRE_NO_KEY,  /* nothing opened */
    LRE_STOPPED_THERE,                  /* it had said no to the login before */
    LRE_LOGIN,                          /* it says no to it now: @words */
    LRE_REFUSED,                        /* no after no: stopped, @words */
    LRE_DOUBT,                          /* no answer */
    LRE_LATER,                          /* it takes none now: @words */
    LRE_LINK,                           /* no link, or its server not checked: @link; nothing sent */
    LRE_STOPPED, LRE_CARD, LRE_LOG,
    LRE_PASS,                           /* a wrong passphrase, or the file damaged */
    LRE_RANDOM, LRE_SAVED, LRE_OLD_KEPT, LRE_AGAIN
};
struct ls_rec_end {
    uint8_t why;                        /* LRE_* */
    int taken, refused, left;           /* @left: waiting, for the next press */
    char words[72];                     /* the service's, plain ASCII; never with the login in them */
    struct ls_link link;
};
const struct ls_rec_end *ls_rec_end(int svc);

/* any task, but not while a job is at work: which logins there are, as the
 * file says before it is opened. ls_rec_heads() reads it anew (any task but
 * the card's, and no job at work): ls_rec_logins_state()'s */
int ls_rec_heads(void);
const struct ls_logins_head *ls_rec_logins(void);
int ls_rec_logins_state(void);          /* 0 there are some, 1 none, -1 the card */

/* ls_job_start()'s work */
void ls_rec_run_look(void);             /* ls_rec_pick()'s service: its login file's head, the log: ls_rec_view() */
void ls_rec_run_send(void);             /* ls_rec_mask()'s services, one after another, under ls_run_pass()'s */
void ls_rec_run_again(void);            /* the operator's TRY AGAIN: refused and in doubt wait again */
void ls_rec_run_save(void);             /* ls_rec_draft() as the picked service's login, under ls_run_pass()'s */
void ls_rec_run_forget(void);           /* every login gone from the card */
void ls_rec_pick(int svc);              /* the gui task, before them */
void ls_rec_mask(uint32_t services);

/* what the operator types for a login: the gui task's until ls_rec_run_save */
struct ls_creds *ls_rec_draft(void);

/* any task: a login is here, opened or half typed */
int ls_rec_secret(void);
/* any task: a job reads them, or is about to (one that waits for its random
 * numbers has not, and will not once ls_run_stop() was) */
int ls_rec_reading(void);
/* all of them gone, the last request too. As ls_run_wipe(), which calls it */
void ls_rec_wipe(void);
#if SIM
void ls_rec_demo(int work);
void ls_rec_demo_svc(int svc);
#endif

#endif
