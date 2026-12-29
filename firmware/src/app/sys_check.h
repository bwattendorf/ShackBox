/* SET > System Check (#87): what the radio knows of its own parts, a line
 * each. sys_check.c is pure (struct sys_check_in in, the lines out);
 * sys_check_ui.c fills it from the drivers and draws it.
 *
 * It only looks at what the start-up and the drivers already found: it
 * sends nothing, keys nothing and writes nothing. SC_BAD is said only where
 * the radio itself got no answer or a wrong one; what may be quite normal
 * (no card, no battery, no satellites indoors) is SC_NOTE. */
#ifndef SYS_CHECK_H
#define SYS_CHECK_H

#include <stdint.h>

enum { SC_CARD, SC_FLASH, SC_FPGA, SC_DSP, SC_CODEC, SC_RX, SC_BATT, SC_GPS, SC_N };
enum { SC_WAIT, SC_GOOD, SC_NOTE, SC_BAD };

#define SC_TEXT 72
#define SC_START_MS 20000u              /* parts have answered by then, or they do not */

struct sys_check_in {
    uint32_t up_ms;                     /* since the start */
    int card_present, card_open, card_bad;  /* the slot; the card read; card_boot.h's check failed */
    const char *card_info;
    int dsp_state[3];                   /* flash, FPGA, SHARC: dsp.h DSP_* */
    const char *dsp_line[3];
    int dsp_ours;                       /* our DSPPROG.BIN runs, not the flash's program */
    int codec;                          /* the DB000025 answer: 1 got, 0 none, -1 not asked */
    uint32_t codec_word;
    uint32_t rx_words, rx_quiet_ms;     /* the scope's words from the receiver; since the last */
    int tx;                             /* transmitting: the receiver is quiet */
    int charger_ok, no_battery, percent, vbat_mv, r_mohm;   /* r_mohm: measured, -1 not yet */
    int gps_on, gps_answering, gps_fix, gps_sats;
};
struct sys_check_row {
    int state;                          /* SC_WAIT .. */
    char text[SC_TEXT];
};

void sys_check_rows(const struct sys_check_in *in, struct sys_check_row row[SC_N]);
/* rows that are SC_BAD, the first of them in *@first (-1 none) */
int sys_check_bad(const struct sys_check_row row[SC_N], int *first);

/* sys_check_ui.c, the gui task */
void sys_check_now(struct sys_check_row row[SC_N]);
/* once, SC_START_MS after the start: the note to show if a part failed, else 0 */
const char *sys_check_start_note(uint32_t now_ms);

#endif
