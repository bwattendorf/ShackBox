/* LOG SEND, from the log to what LoTW gets of it (docs/LOGGING_DESIGN.md
 * B4.3, B5.5, C1.1): what LOG.STA says was sent, which contact may go and
 * why another may not, the certificate and the place it goes with. No card,
 * no screen, no network (tests/test_logsend_run.c): logsend_run.c reads the
 * files and hands the records over one by one.
 *
 * What is held is worked out anew each time and never written: put a place
 * into LOCS.TXT, or load the certificate, and its contacts are ready. */
#ifndef LOGSEND_ROWS_H
#define LOGSEND_ROWS_H

#include <stdint.h>
#include "cert_logic.h"
#include "cert_store.h"
#include "log_locs.h"
#include "logsend_queue.h"
#include "shackbox_tq8.h"

/* ---- what LOG.STA says of LoTW (or of one other service: ls_state.svc), a
 * contact a slot ---- */

struct ls_sent {
    uint32_t id;                        /* 0: a free slot */
    uint32_t sum;                       /* what was sent (a K line); 0 not known */
    uint16_t rev, sum_rev;
    uint8_t state;                      /* LSQ_* of its last line; LSQ_SIGNED, LSQ_BYHAND too */
};

#define LS_FILES 32                     /* the signed files kept in mind: the newest, and all not settled */
struct ls_state {
    struct ls_sent *at;                 /* the caller's; @room slots */
    uint32_t room, used;
    int full;                           /* 1: more contacts than slots: nothing may be sent by it */
    struct ls_sta_file file[LS_FILES];
    int files;
    int run;                            /* contacts of the file whose line comes next */
    uint8_t svc;                        /* LSVC_*: whose lines; LoTW's from ls_state_start on */
};
void ls_state_start(struct ls_state *s, struct ls_sent *mem, uint32_t room);
void ls_state_line(struct ls_state *s, const struct ls_sta_line *l);
const struct ls_sent *ls_state_of(const struct ls_state *s, uint32_t id);
/* the file named, or 0 */
struct ls_sta_file *ls_state_file(struct ls_state *s, const char *name);
/* 1 while a file may still go, or be marked: signed, or in doubt */
int ls_file_open(const struct ls_sta_file *f);

/* May contact (@id, @rev), whose content sums to @sum, be put into a new
 * file? 1 yes; 0 no: it was sent (or refused, or nobody knows), and is the
 * same still */
int ls_state_new(const struct ls_sent *was, uint16_t rev, uint32_t sum);

/* ---- a contact, ready for the signer ---- */

#define LS_NONE 0xff
struct ls_row {
    uint32_t id, sum;
    uint16_t rev;
    uint8_t slot;                       /* its certificate's place, LS_NONE */
    uint8_t loc;                        /* its place in LOCS.TXT, LS_NONE */
    uint8_t why;                        /* LSH_*: held; LSH_NONE it may go */
    char call[17], band[8], band_rx[8], freq[14], freq_rx[14], mode[14], prop[10], sat[14];
    char date[11], time[10];            /* "2026-12-26", "18:05:22Z" */
};

/* what a contact is measured by */
struct ls_with {
    struct cert_rec cert[CERT_SLOTS];
    int used[CERT_SLOTS];
    int has_der[CERT_SLOTS];            /* Cn.DER is there */
    struct log_loc loc[LOG_LOCS_MAX];
    int locs;
    struct cert_date today;             /* y 0: not known well enough to say one is over */
    char station[17];                   /* the call of contacts logged without one */
};

/* record @rec (@n bytes, one of the log's own) as LoTW gets it into @r, and
 * why it is held: 1, or 0 when it is no record */
int ls_row_from(const uint8_t *rec, uint32_t n, const struct ls_with *w, struct ls_row *r);

/* where a contact was made from: the place in LOCS.TXT the certificate
 * names, if the contact's grid (and state) is that one's; else the one
 * other place of that grid; else -1: it is held, not signed with a wrong
 * place */
int ls_place(const struct log_loc *l, int n, const char *named, const char *grid, const char *state);

/* @r with place @l and entity @dxcc for the signer: the item points into
 * both, and into @z (a place's zones as text) */
struct ls_zones { char cq[4], itu[4]; };
void ls_item(const struct ls_row *r, const struct log_loc *l, int32_t dxcc, struct ls_zones *z, sbx_tq8_item *out);

/* "T261226A.TQ8": the @k-th file of day @yyyymmdd (0..LS_DAY_FILES-1) */
#define LS_DAY_FILES 35
void ls_file_name(char out[13], uint32_t yyyymmdd, int k);

#endif
