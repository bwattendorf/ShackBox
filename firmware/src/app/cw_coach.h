/* The CW page's COACH (cw_coach_ui.c): what the other station just sent, in
 * plain words, and what comes next in a contact. This file only reads the
 * decoded text and picks the advice: no LVGL, no RTOS, nothing that sends.
 * Host tested (tests/test_cw_coach.c).
 *
 * What was heard is kept for the whole contact (the call, the report, the
 * name, the QTH: the newest of each); who is called, CQ, AGN and the end
 * belong to the newest over, which begins with the first word after a K, BK,
 * KN or SK, or with a CQ. A word counts only once the space after it is there
 * (the decoder may still be adding to it). A bad fist's words are put right
 * first (cw_fix.h). */
#ifndef CW_COACH_H
#define CW_COACH_H

#define CWC_CALL 12
#define CWC_TEXT 16

struct cw_coach_heard {
    char call[CWC_CALL];                /* the station sending ("DE K1ABC"), "" not known */
    unsigned char guess;                /* .. put together from two garbled readings: check it */
    char rst[4];                        /* the report they gave, 5NN as 599 */
    char name[CWC_TEXT], qth[CWC_TEXT];
    /* the newest over */
    unsigned char cq;                   /* a CQ */
    unsigned char to_me, to_other;      /* sent to our call; to another's */
    unsigned char report;               /* a report in it */
    unsigned char agn, qrs, end;        /* asks for a repeat; for slower; 73, SK or TU */
    unsigned char ended, kn;            /* it ended (K, BK, KN, SK): their turn is over; with KN */
    unsigned char words;                /* its words, at most 255 */
    char last[8];                       /* the newest word of it, for its meaning */
    /* the caller's: nothing new for a while (cw_coach_quiet_ms) */
    unsigned char quiet;
};

/* a new contact: nothing heard */
void cw_coach_clear(struct cw_coach_heard *h);
/* the page's decoded text (all of it, as it is now) read into @h; @mycall
 * ours, "" not set */
void cw_coach_read(struct cw_coach_heard *h, const char *mycall, const char *text);
/* no new text for so long: they stopped, whether or not a K was heard; at
 * @wpm, 0 not known */
int cw_coach_quiet_ms(int wpm);
/* @w (@n characters) looks like a call sign: a prefix with a letter, a
 * digit, one to four letters, and /P and the like */
int cw_coach_is_call(const char *w, int n);
/* the meaning of @word in @table ("AGN=again|KN=only the station called may
 * answer|..."), into @out: 1, or 0 (not there: "") */
int cw_coach_meaning(const char *table, const char *word, char *out, int cap);
/* the honest report for a tone @snr_db over the noise: "599".."339" */
const char *cw_coach_rst(int snr_db);

/* the contact as the page has it: the library's scripts (shackbox_cwassist.h),
 * three messages: my call (or CQ), the report, 73 */
struct cw_coach_qso {
    int answer;                         /* 1 we answer a CQ, 0 we call CQ */
    int step;                           /* 0..2 the message next, 3 all sent */
    const char *call;                   /* the station we work, "" none taken yet */
    int waiting;                        /* 1: our message went out, nothing heard since */
};

enum {
    CWA_NO_CALL_OF_MINE,                /* SET > My Station first */
    CWA_LISTEN,                         /* ANSWER: nobody calls CQ yet */
    CWA_TAKE,                           /* somebody calls: touch CALL */
    CWA_HOLD,                           /* they are still sending: wait for K */
    CWA_SEND_CALL,                      /* they listen now: send my call */
    CWA_BUSY,                           /* they work somebody else */
    CWA_SEND_REPORT,                    /* they came back to me: my report */
    CWA_SEND_73,                        /* the report is in: thanks and 73 */
    CWA_BYE,                            /* they said goodbye: my 73 */
    CWA_WAIT,                           /* the CQ is out: a call comes next */
    CWA_WAIT_REPORT,                    /* sent: my call and a report come next */
    CWA_WAIT_73,                        /* sent: thanks and 73 come next */
    CWA_QUIET,                          /* no K heard, but they stopped: my turn? */
    CWA_GO_NEXT,                        /* they are a step ahead (I sent by hand): NEXT */
    CWA_NO_ANSWER,                      /* nothing for me yet: BACK sends it again */
    CWA_RUN_CQ,                         /* CQ: listen first, then send it */
    CWA_AGAIN,                          /* they ask for a repeat: BACK, SEND */
    CWA_SLOWER,                         /* they ask for slower: KEY SPEED down */
    CWA_DONE,                           /* log it; NEW */
    CWA_N
};
/* our message went out (or was sent by hand): @m remembers the over as it
 * was then, so what they said before it is not taken for the answer.
 * cw_coach_answered: 1 once something new was heard */
struct cw_coach_mark {
    unsigned char words, ended;
};
void cw_coach_mark(struct cw_coach_mark *m, const struct cw_coach_heard *h);
int cw_coach_answered(const struct cw_coach_mark *m, const struct cw_coach_heard *h);
/* how strong they are: the best of @snr_db while their text came in
 * (@best kept by the caller, 0 at the start; the tone's reading falls away as
 * soon as they stop); starts afresh with another call */
void cw_coach_level(int *best, char was[CWC_CALL], const struct cw_coach_heard *h, int snr_db);
int cw_coach_advice(const struct cw_coach_heard *h, const struct cw_coach_qso *q, const char *mycall);

#endif
