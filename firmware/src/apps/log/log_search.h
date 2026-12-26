/* LOG.BIN's search: which contacts of the one logbook match a filter. Pure
 * (no card, no screen): the card driver resolves the log as for browse, and
 * keeps only the records a filter accepts. The filters are the order's: call,
 * a date range, band, mode, park, summit, not-confirmed, not-sent. Nothing
 * keys or tunes. Host-tested (tests/test_log_search.c). */
#ifndef LOG_SEARCH_H
#define LOG_SEARCH_H

#include <stdint.h>
#include "shackbox_logj.h"

#define LOG_F_CALL 16
#define LOG_F_REF  16

struct log_filter {
    char call[LOG_F_CALL];      /* the call contains this (upper-cased); "" any */
    uint32_t from, to;          /* UTC YYYYMMDD in [from, to]; 0 = that end open */
    int band;                   /* sbx_logj_band_id; -1 = any */
    int mode_class;             /* 0 CW, 1 PHONE, 2 IMAGE, 3 DATA; -1 = any */
    char park[LOG_F_REF];       /* their park reference contains this; "" any */
    char summit[LOG_F_REF];     /* their summit reference contains this; "" any */
    uint8_t unconfirmed;        /* 1: only contacts with no confirmation */
    uint8_t unsent;             /* 1: only contacts not yet uploaded (see @sent) */
};

/* Start a filter that matches everything. */
void log_filter_all(struct log_filter *f);

/* 1 if @f accepts the parsed contact @e. @sent is whether the contact has a
 * sent/done/confirmed status line (the caller reads LOG.STA); it matters only
 * when @f->unsent is set. */
int log_match(const struct sbx_logj_entry *e, const struct log_filter *f, int sent);

/* 1 if the filter is not "match everything" (so the page can say "search"). */
int log_filter_active(const struct log_filter *f);

#endif
