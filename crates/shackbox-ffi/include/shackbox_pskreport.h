/* PSKReporter spotting for ShackBox (shackbox-modes, crates/pskreport
 * and crates/shackbox-ffi/src/pskrep_if.rs).
 *
 * Reports what ShackBox's own decoders hear (FT8, FT4, WSPR, JT65, JT9,
 * PSK, the CW skimmer, Olivia, RTTY, Scout's FT8 scans) to PSKReporter,
 * as a receiving station. The library builds the datagrams; the firmware
 * sends them: one UDP datagram per non-zero sbx_psk_rep_poll() to
 * SBX_PSK_REP_HOST port SBX_PSK_REP_PORT, always from the same source
 * port. Format and rules from https://pskreporter.info/pskdev.html (see
 * docs/cloud/pskreporter.md).
 *
 * OFF by default: nothing is queued or sent until the operator turns it
 * on (sbx_psk_rep_enable). It sends only the operator's call, the
 * locator they typed (4 or 6 characters, their choice), the antenna text
 * they typed and the software name; a locator from the GPS only if they
 * picked that (sbx_psk_rep_grid_from_e6). At most one datagram every five
 * minutes, timed from when it was turned on plus random delays; a call at
 * most once per five minutes, on the same band once an hour; at most 128
 * spots wait (more are dropped). Nothing goes while the radio's time is
 * unknown. Report only live decodes: never from played-back audio.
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
 * text, -11 buffer too small. */

typedef struct {
    uint32_t queued, accepted, duplicates, dropped_full, dropped_old, sent_records, datagrams;
} sbx_psk_rep_stats_t;

void sbx_psk_rep_init(uint32_t random_seed);
int  sbx_psk_rep_set_station(const char *call, const char *grid, const char *antenna_or_null, const char *software);
void sbx_psk_rep_enable(int on, uint32_t mono_s);
int  sbx_psk_rep_enabled(void);
void sbx_psk_rep_set_test(int on);          /* informationSource test bit */
void sbx_psk_rep_set_snr_template(int on);  /* only with PSKReporter's OK */
void sbx_psk_rep_force_templates(void);     /* after a new socket/network */
int  sbx_psk_rep_add(uint32_t mono_s, const char *call, const char *grid_or_null, uint32_t freq_hz,
                     int mode, int snr_db, uint32_t start_unix);
int  sbx_psk_rep_poll(uint32_t mono_s, uint32_t unix_s, uint8_t *out, uint32_t cap);
int  sbx_psk_rep_due_in(uint32_t mono_s);   /* seconds, -1 while off */
int  sbx_psk_rep_stats(sbx_psk_rep_stats_t *out);
int  sbx_psk_rep_grid_from_e6(int32_t lat_e6, int32_t lon_e6, int chars, char out7[7]);

#ifdef __cplusplus
}
#endif

#endif
