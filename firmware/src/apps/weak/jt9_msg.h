/* JT9's contact, a message a press (jt9_msg.c): the standard messages made
 * from our call, grid and the other station's, which one comes next after
 * what was heard, and the band's usual JT9 dial. Pure: no radio, no screen,
 * no library; tests/test_jt9_tx.c.
 *
 * JT9 carries JT65's messages (72 bits, K1JT): two ordinary calls and a
 * grid, a report -01..-30 (R-NN with it), RRR or 73, or 13 characters of
 * free text. There is no RR73 in them: RRR is sent for it. */
#ifndef JT9_MSG_H
#define JT9_MSG_H

#include <stdint.h>

#define JT9_TEXT 24                     /* a message's bytes, its NUL counted */
#define JT9_OWN_N 14                    /* the operator's own text, its NUL counted */
#define JT9_CALL 12                     /* a call's bytes, its NUL counted */

enum jt9_step { JT9_CQ, JT9_ANSWER, JT9_REPORT, JT9_R_REPORT, JT9_RRR, JT9_73, JT9_OWN, JT9_STEPS };

struct jt9_qso {
    char call[JT9_CALL];                /* the other station, "" none picked */
    char got[8];                        /* its report of us ("-12"), "" none yet */
    int8_t snr;                         /* what we heard it at: our report, -30..-1 */
    int8_t parity;                      /* the minutes we send in: 0 even, 1 odd, -1 any */
    uint8_t step;                       /* enum jt9_step: the message TX sends */
};

/* the message of @q's step into @out: 0, or -1 (no call of ours, no grid
 * where it is needed, no station picked, no own text) */
int jt9_make(char out[JT9_TEXT], const struct jt9_qso *q, const char *me, const char *grid, const char *own);
/* the station that sent @text and the rest after both calls: 0, or -1 */
int jt9_from(const char *text, char call[JT9_CALL], char rest[8]);
/* @text heard at @snr in the minute that began at @slot_utc (Unix s). @tap
 * 1: the operator picked it: @q is that station's from here. 0: a new
 * decode: it moves @q on only when it is for us and from the picked
 * station, or from anyone while we call CQ, and never over the
 * operator's own text. 1 when @q changed */
int jt9_heard(struct jt9_qso *q, const char *text, int snr, uint32_t slot_utc, const char *me, int tap);
/* MSG: the next message that can be sent (@own: there is an own text) */
void jt9_next(struct jt9_qso *q, int own);

/* the usual JT9 dials (USB), and the one BAND goes to from @hz: this band's
 * if it is not on it, else the next one up, round. @can may be 0 */
extern const uint32_t jt9_dials[];
extern const int jt9_dials_n;
uint32_t jt9_dial_next(uint32_t hz, int (*can)(uint32_t hz));

#endif
