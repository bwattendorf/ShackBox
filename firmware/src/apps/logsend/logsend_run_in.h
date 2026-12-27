/* What LOG SEND's other sender (logsend_rec.c) uses of logsend_run.c's: the
 * app's one RAM, the log's and LOG.STA's readers, the one append, the
 * passphrase, STOP. The worker's alone, and only inside a job. */
#ifndef LOGSEND_RUN_IN_H
#define LOGSEND_RUN_IN_H

#include <stdint.h>
#include "logsend_queue.h"
#include "logsend_rows.h"

struct lsr_mem {
    uint8_t *pool; uint32_t pool_n;     /* the signed file's */
    uint8_t *body; uint32_t body_n;
    uint8_t *reply; uint32_t reply_n;
    uint8_t *add; uint32_t add_n;       /* what lsr_append() puts onto LOG.STA */
    struct ls_sent *sent; uint32_t sents;
};
/* 0, or -1: no memory. What ls_run_look() found is forgotten: look again
 * before anything goes to LoTW */
int lsr_begin(struct lsr_mem *m);
uint32_t lsr_utc(void);
uint32_t lsr_today(void);               /* YYYYMMDD, UTC; 0 not known */
const volatile int *lsr_stop(void);
char *lsr_pass(void);                   /* SECRET: ls_run_pass()'s */
void lsr_pass_gone(void);
void lsr_at(int phase, uint32_t of);    /* ls_progress() */
void lsr_done(uint32_t n);
int lsr_append(uint32_t n);             /* @add's @n bytes in one append: 0, or -1 nothing of it is there */
int lsr_sta(void (*fn)(const struct ls_sta_line *l, void *ctx), void *ctx);     /* 0; -1 the card, or stopped */
int lsr_log(void (*fn)(const uint8_t *rec, uint32_t n, void *user));            /* LSV_* */

#endif
