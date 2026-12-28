/* The link to the sub-CPU (sublink.c). Any task: one frame at a time. */
#ifndef SUBLINK_H
#define SUBLINK_H

#include <stdint.h>

#define SUBLINK_REGS 64                 /* its block as it reports it */

void sublink_start(void);               /* what the stock firmware sends at power-on */
void sublink_radio_init(void);          /* its radio init (LMX2571 reset and table) again */
void sublink_write(unsigned first, const uint8_t *v, int n);  /* its registers @first.. */
void sublink_command(uint8_t c);
void sublink_recent(void);              /* log the frames sent lately */
/* if it has something for us: fetch it into the block; 1 if something came */
int sublink_poll(void);
const uint8_t *sublink_regs(void);      /* its block as last reported */

/* Two of its readings, each as ONE word (read from any task, never half
 * old and half new as two bytes of the block can be): how many reports of
 * it came so far (1..65535, round), << 16 | its 10 bits; 0 none yet. The
 * count changes with every report, also when the value is the same, so it
 * says whether a reading is new. 0x3FF: the sub-CPU has no sample yet.
 * Register 12 bits 1 and 2 ask for them (SUBCPU.md 8). */
uint32_t sublink_vdl(void);             /* 0x29, 0x2A: the PA's supply */
uint32_t sublink_thml(void);            /* 0x2B, 0x2C: the PA's thermistor */
/* how long ago the last report of each came, ms. Asked AFTER the word: then
 * it is that word's age, or a still newer one's */
uint32_t sublink_vdl_age(void);
uint32_t sublink_thml_age(void);
#define SUBLINK_ASK_VDL_THML 0x06       /* register 12: both */

struct sublink_stats {
    unsigned sent, acked;               /* frames to it, and those it acknowledged */
    unsigned received, bad;             /* frames from it, and those not understood */
    unsigned idle;                      /* times it asked but had nothing ready */
    unsigned blocks;                    /* whole blocks from it (0x00.., its version
                                           included): it does so after a start-up */
    unsigned resets;                    /* SCRES pulses (sublink_start) */
    volatile unsigned starts;           /* sublink_start()s done, every frame of them sent */
    unsigned radio_inits;               /* radio inits asked again (sublink_radio_init) */
};
const struct sublink_stats *sublink_stats(void);

/* held while a frame goes out or comes in; nests. Also for a caller whose
 * read-then-write must not be split (radio_sub2_send). */
void sublink_lock(void);
void sublink_unlock(void);

#endif
