/* CW operating helpers for ShackBox's CW and skimmer pages (shackbox-modes,
 * crates/cwassist and crates/shackbox-ffi/src/cwassist_if.rs).
 *
 * - Wanted calls: an alert the first time one is decoded, again only after
 *   two minutes unheard; also an alert for a call the awards call new
 *   (pass the bits from sbx_awards_new_one).
 * - A station list (32) ranked strongest, newest or unworked first, aged
 *   out, with a "next" key that walks it without repeating.
 * - A pile-up guess: where a split DX probably listens next, from the
 *   frequencies of the callers' 599/5NN reports.
 * - A step-by-step contact helper: sbx_cwa_qso_prepare shows the next text
 *   and a ticket and changes nothing; sbx_cwa_qso_confirm(ticket) is the
 *   operator's SEND press, handing out that exact text once and moving one
 *   step. Any change in between makes the ticket stale (-3). No timer:
 *   nothing moves by itself.
 *
 * Text only: nothing here keys the radio. Text from confirm goes to the
 * keyer (cw_key_send), which asks tx_guard (Transmit OFF by default, power
 * cap, SWR trip, watchdog). Tested on the PC only. Integers and pointers
 * only; one task. */
#ifndef SHACKBOX_CWASSIST_H
#define SHACKBOX_CWASSIST_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sbx_cwa_spot {
    char     call[12];          /* NUL-terminated */
    uint32_t freq_hz;
    int16_t  snr_db;
    uint8_t  wpm;
    uint8_t  flags;             /* 1 wanted, 2 worked on this band */
    uint32_t first_ms, last_ms;
    uint32_t new_bits;          /* as sbx_awards_new_one */
};

struct sbx_cwa_guess {
    uint32_t previous_hz, last_hz, next_hz;
    int32_t  step_hz;           /* from last to next */
    int      pattern;           /* 0 fixed, 1 up, 2 down, 3 back and forth */
};

#define SBX_CWA_ORDER_STRONGEST 0
#define SBX_CWA_ORDER_NEWEST    1
#define SBX_CWA_ORDER_UNWORKED  2

#define SBX_CWA_QSO_RUN     0   /* I call CQ */
#define SBX_CWA_QSO_ANSWER  1   /* I answer a CQ */
#define SBX_CWA_QSO_CONTEST 2

void sbx_cwa_reset(void);

/* Wanted calls. want: 0, -1 not a call, -2 full. */
int  sbx_cwa_want(const char *call);
int  sbx_cwa_unwant(const char *call);            /* 1 removed, 0 not there */
void sbx_cwa_want_clear(void);
int  sbx_cwa_live(const char *call, uint32_t now_ms);
void sbx_cwa_alert_mask(uint32_t new_bits_mask);  /* default NEW_DXCC */

/* A decoded call: 0 no alert, 1 wanted-call alert, 2 new-one alert,
 * -1 not a call. worked: 1 if a dupe on this band. */
int  sbx_cwa_heard(const char *call, uint32_t freq_hz, int snr_db, int wpm,
                   uint32_t t_ms, uint32_t new_bits, int worked);
void sbx_cwa_set_worked(const char *call, int worked);
void sbx_cwa_max_age(uint32_t ms);                /* default 600000 */
int  sbx_cwa_count(void);
/* 1 filled, 0 empty, -1 bad argument. */
int  sbx_cwa_next(int order, uint32_t now_ms, struct sbx_cwa_spot *out);
void sbx_cwa_restart(void);

/* Pile-up. dx_hz 0 = not known. report: 1 counted, 0 not. guess: 1, 0
 * not enough marks, -1 bad argument. */
void sbx_cwa_pile_clear(void);
void sbx_cwa_pile_dx(uint32_t dx_hz);
int  sbx_cwa_pile_report(uint32_t hz, uint32_t t_ms);
int  sbx_cwa_has_report(const char *text);
int  sbx_cwa_pile_guess(uint32_t now_ms, struct sbx_cwa_guess *out);

/* Contact helper. cut: 0 none, 1 0 as T and 9 as N, 2 all.
 * Errors: -1 not started, -2 finished, -3 stale ticket, -4 a field is
 * empty, cannot be sent or does not fit, -5 not a call, -6 unusable
 * setting, -7 unknown kind, -8 bad buffer. */
int  sbx_cwa_qso_station(const char *mycall, const char *rst, const char *name,
                         uint32_t serial, int cut);
int  sbx_cwa_qso_start(int kind);
int  sbx_cwa_qso_call(const char *call);
void sbx_cwa_qso_again(void);
void sbx_cwa_qso_cancel(void);
void sbx_cwa_qso_back(void);
void sbx_cwa_qso_skip(void);
int  sbx_cwa_qso_step(void);
int  sbx_cwa_qso_heard(const char *text);         /* 1 my call, 2 theirs, 4 report, 8 end */
int  sbx_cwa_qso_prepare(char *out, int cap, uint32_t *ticket);
int  sbx_cwa_qso_confirm(uint32_t ticket, char *out, int cap);

#ifdef __cplusplus
}
#endif

#endif
