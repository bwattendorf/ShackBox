/* PSKReporter spotting for ShackBox (shackbox-modes, crates/pskreport
 * and crates/shackbox-ffi/src/pskrep_if.rs).
 *
 * Reports what ShackBox's own decoders hear (FT8, FT4, WSPR, JT65, JT9,
 * PSK, the CW skimmer, Olivia, RTTY, Scout's FT8 scans) to PSKReporter,
 * as a receiving station. The library builds the datagrams; the firmware
 * sends them: one UDP datagram per non-zero sbx_psk_rep_poll_in() to
 * SBX_PSK_REP_HOST port SBX_PSK_REP_PORT, always from the same source
 * port. Format and rules from https://pskreporter.info/pskdev.html (see
 * docs/cloud/pskreporter.md).
 *
 * OFF by default: nothing is queued or sent until the operator turns it
 * on (sbx_psk_rep_enable_in). It sends only the operator's call, the
 * locator they typed (4 or 6 characters, their choice), the antenna text
 * they typed and the software name; a locator from the GPS only if they
 * picked that (sbx_psk_rep_grid_from_e6). At most one datagram every five
 * minutes, timed from when it was turned on plus random delays; a call at
 * most once per five minutes, on the same band once an hour; at most as
 * many spots wait as the caller's queue holds (more are dropped). Nothing
 * goes while the radio's time is unknown. Report only live decodes: never
 * from played-back audio.
 *
 * MEMORY THE CALLER LENDS: the reporter lives in a "work" area the caller
 * gives (from its heap while reporting is on, say), not in this library's
 * static. sbx_psk_rep_work_size(queue, seen) is the bytes for a queue of
 * `queue` spots (1..SBX_PSK_REP_QUEUE_MAX) and a duplicate memory of `seen`
 * calls (1..SBX_PSK_REP_SEEN_MAX; a smaller one forgets calls sooner, so
 * a call may come again after five minutes even on the same band);
 * sbx_psk_rep_work_init makes the reporter there (OFF, no station; any
 * alignment): 0, -1 mem NULL, -2 len under the size, -10 counts out of
 * range. Every other call names the same work; sbx_psk_rep_work_done marks
 * it unused before it is freed (everything in it is gone: set the station
 * again in a new one). A work not made by init, or after done: the int
 * calls return SBX_PSK_REP_BAD_WORK (enabled_in 0, due_in_in -1), the void
 * ones do nothing.
 *
 * mono_s: seconds from any steady clock. unix_s / start_unix: real time
 * (GPS). Integers and pointers only; one task. PC-tested only. */
#ifndef SHACKBOX_PSKREPORT_H
#define SHACKBOX_PSKREPORT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_PSK_REP_HOST      "report.pskreporter.info"
#define SBX_PSK_REP_PORT      4739
/* PSKReporter's test listener (packet analysis on its site). */
#define SBX_PSK_REP_TEST_HOST "pskreporter.info"
#define SBX_PSK_REP_TEST_PORT 14739
/* Buffer for sbx_psk_rep_poll. */
#define SBX_PSK_REP_MAX_DATAGRAM 1400

/* Modes (sent as their ADIF names). */
#define SBX_PSK_REP_FT8    0  /* also Scout */
#define SBX_PSK_REP_FT4    1
#define SBX_PSK_REP_WSPR   2
#define SBX_PSK_REP_JT65   3
#define SBX_PSK_REP_JT9    4
#define SBX_PSK_REP_PSK31  5
#define SBX_PSK_REP_PSK63  6
#define SBX_PSK_REP_PSK125 7
#define SBX_PSK_REP_CW     8
#define SBX_PSK_REP_OLIVIA 9
#define SBX_PSK_REP_RTTY   10

#define SBX_PSK_REP_NO_SNR (-1000)

/* Results: 0 ok; -1 off, -2 no station set, -3 bad call, -4 bad locator,
 * -5 bad frequency, -6 bad time, -7 duplicate (not an error: already
 * reported), -8 queue full (dropped), -9 bad mode, -10 bad arguments or
 * text, -11 buffer too small, -12 bad work (SBX_PSK_REP_BAD_WORK). */

typedef struct {
    uint32_t queued, accepted, duplicates, dropped_full, dropped_old, sent_records, datagrams;
} sbx_psk_rep_stats_t;

#define SBX_PSK_REP_BAD_WORK  (-12)
#define SBX_PSK_REP_QUEUE_MAX 128
#define SBX_PSK_REP_SEEN_MAX  1024

uint32_t sbx_psk_rep_work_size(int queue, int seen);   /* 0: counts out of range */
int  sbx_psk_rep_work_init(void *mem, uint32_t len, int queue, int seen, uint32_t random_seed);
void sbx_psk_rep_work_done(void *work);
int  sbx_psk_rep_set_station_in(void *work, const char *call, const char *grid, const char *antenna_or_null,
                                const char *software);
void sbx_psk_rep_enable_in(void *work, int on, uint32_t mono_s);
int  sbx_psk_rep_enabled_in(void *work);
void sbx_psk_rep_set_test_in(void *work, int on);          /* informationSource test bit */
void sbx_psk_rep_set_snr_template_in(void *work, int on);  /* only with PSKReporter's OK */
void sbx_psk_rep_force_templates_in(void *work);           /* after a new socket/network */
int  sbx_psk_rep_add_in(void *work, uint32_t mono_s, const char *call, const char *grid_or_null, uint32_t freq_hz,
                        int mode, int snr_db, uint32_t start_unix);
int  sbx_psk_rep_poll_in(void *work, uint32_t mono_s, uint32_t unix_s, uint8_t *out, uint32_t cap);
int  sbx_psk_rep_due_in_in(void *work, uint32_t mono_s);   /* seconds, -1 while off */
int  sbx_psk_rep_stats_in(void *work, sbx_psk_rep_stats_t *out);
int  sbx_psk_rep_grid_from_e6(int32_t lat_e6, int32_t lon_e6, int chars, char out7[7]);

#ifdef __cplusplus
}
#endif

#endif
