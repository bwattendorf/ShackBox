/* FT8 contact sequencer for ShackBox (shackbox-modes, crates/ft8/src/qso.rs
 * and crates/shackbox-ffi/src/ft8q_if.rs): who answers whom. Once per 15 s
 * slot: pass every decoded message to sbx_ft8q_hear, then ask
 * sbx_ft8q_next_tx what to send in our slot and hand that to
 * sbx_ft8_set_message (shackbox_ft8.h). Choosing whom to answer and which
 * slot parity to transmit on is the caller's job. A finished contact can be
 * put in the log (shackbox_log.h) with sbx_ft8q_log_done. Not tested on a
 * radio. Integers and pointers only. */
#ifndef SHACKBOX_FT8Q_H
#define SHACKBOX_FT8Q_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int  sbx_ft8q_init(const char *call, const char *grid4);   /* 0, or -1 */
void sbx_ft8q_call_cq(void);
void sbx_ft8q_answer(const char *call, int snr_db);
void sbx_ft8q_abort(void);
int  sbx_ft8q_hear(const char *text, int snr_db);          /* 1 if it moved the contact on */
int  sbx_ft8q_next_tx(uint8_t *out, uint32_t cap);         /* length, 0 = nothing to send */
int  sbx_ft8q_state(void);          /* 0 idle, 1 CQ, 2 sent grid, 3 report, 4 R+report, 5 RR73, 6 73 */
int  sbx_ft8q_done_waiting(void);
/* Logs the finished contact as FT8 with the reports exchanged. 0, 1 if none,
 * or the log's negative error (kept for another try). */
int  sbx_ft8q_log_done(uint32_t date, uint32_t time, uint32_t freq_hz);
/* Reads the finished contact's fields without logging it (for the entry
 * card): the call, the four-character grid (or ""), the two reports ("-09")
 * into @sent and @rcvd (8 bytes each). 1 if one waits, 0 none. */
int  sbx_ft8q_result(char *call, uint32_t call_cap, char *grid, uint32_t grid_cap,
                     char *sent, char *rcvd);
/* Discards the finished contact without logging it (logged another way). */
void sbx_ft8q_done_drop(void);

#ifdef __cplusplus
}
#endif
#endif
