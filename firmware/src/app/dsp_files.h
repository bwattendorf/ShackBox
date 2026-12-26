/* The DSP's files from the SD card (dsp_files.c): \IC-705\FPGA.BIN, the
 * FPGA's bitstream, as it is in the image flash after its 8-byte tag
 * (tools/dsp_split.py cuts it from a flash dump); \IC-705\DSPPROG.BIN, a
 * whole SHARC program behind its boot kernel: ours (src/dsp,
 * tools/sharc/build_dsp.py), or stock's. A file that is not there: from
 * the flash. */
#ifndef DSP_FILES_H
#define DSP_FILES_H

#include "dsp.h"

/* remote task, card open (and the settings read): @want_ours 1, SET >
 * Function > FPGA says Open705 (test), reads FPGATEST.BIN if it is there
 * instead of FPGA.BIN; 0 leaves it (only looks whether it is there) */
void dsp_files_load(int want_ours);
/* dsp task: waits (at most @ms) until dsp_files_load() is done, then the
 * files it found, 0 for one it did not */
void dsp_files_wait(uint32_t ms, const struct dsp_image **fpga, const struct dsp_image **prog);
/* remote task: \IC-705\@name (an FPGA image on trial, "fpga try") read
 * into FPGA.BIN's buffer, which is not needed once the FPGA is configured
 * at start-up; 0 if it is not there or too big */
const struct dsp_image *dsp_files_fpga(const char *name);
/* Open705's FPGA design, \IC-705\FPGATEST.BIN, read at start with the
 * others when asked (dsp_files_load @want_ours), into FPGA.BIN's buffer:
 * the radio starts on it then (app/main.c, app/fpga_choice.h), and
 * FPGA.BIN is not read (dsp_files_wait gives no FPGA image: stock's comes
 * from the flash); 0 if not read */
const struct dsp_image *dsp_files_ours(void);
/* 1: FPGATEST.BIN on the card, read or not: as seen at start, or at the
 * last look since (dsp_files_look) */
int dsp_files_ours_present(void);
/* Any task (SET > Function > FPGA, menu_ui.c): look again whether
 * FPGATEST.BIN is on the card, as it may have been put there since the
 * start (the console's "put"); the remote task looks at its next turn
 * (dsp_files_poll). Only dsp_files_ours_present and dsp_files_ours_release
 * change: read for its hash at most, nothing is started. Returns the ask's number (dsp_files_looked). The gui task
 * only (one writer). */
unsigned dsp_files_look(void);
/* the remote task, every turn: the look asked for, if one was and the
 * start's dsp_files_load has run */
void dsp_files_poll(void);
/* FPGATEST.BIN on the card is the release's design (fpga_choice.h), as of
 * the last look: 1, 0 another; -1 not looked at yet since the start */
int dsp_files_ours_release(void);
/* the last ask looked for (dsp_files_look's number, wrapping): an ask
 * @n is answered once (int)(dsp_files_looked() - @n) >= 0 */
unsigned dsp_files_looked(void);

#endif
