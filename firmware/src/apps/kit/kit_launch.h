/* The app's side of the launch block (lib/launch.h, docs/APP_PLATFORM.md):
 * what ShackBox told the app to do, and what the app hands back. Nothing
 * here can turn Transmit ON, raise a power or key the radio: an argument
 * is data. */
#ifndef KIT_LAUNCH_H
#define KIT_LAUNCH_H

/* SDK: private */
#include "launch.h"

/* main(), before the tasks: the block read (ignored whole if it is not
 * this start's), IN wiped, OUT begun empty */
void kit_launch_take(void);
/* any task: what ShackBox said (nothing set after a power-on, or from an
 * older ShackBox) */
const struct launch_in *kit_launch(void);
/* SDK: public */
/* the argument @key's value ("peer=W1AW"), 0 if not given */
const char *kit_launch_arg(const char *key);

/* any task, any time before the end: 0, or -1 (nothing handed back) if
 * there is no hand-over to answer, it does not fit, or it is not what it
 * should be. A line for ShackBox's screen (LAUNCH_MSG_MAX, the last one
 * counts); a contact, one ADIF record (launch_adif_ok), appended to
 * \SHACKBOX\LOGS\APPLOG.ADI by ShackBox; receiver @rx (0 the main one)
 * left on @hz in @mode (radio.h RADIO_*, -1 as it was): ShackBox comes
 * back there and not where it was (app_def keep_tune does it by itself) */
int kit_out_msg(const char *t);
/* SDK: private */
int kit_out_log(const char *adif);
/* SDK: public */
int kit_out_tuned(int rx, uint32_t hz, int mode);

/* SDK: private */
/* The one-touch LOG key of a card app: a contact it made into the one
 * whole-radio logbook. Builds one ADIF record from what the app knows and
 * hands it back through kit_out_log; the frequency is receiver 0's now, and
 * ShackBox stamps the UTC when it saves (a card app has no clock the logbook
 * trusts). @mode and @submode are ADIF ("PSK"/"BPSK31", "MFSK"/"JS8",
 * "RTTY", "HELL", "SSTV", "FREEDV" ...); @grid, @submode, @rst_sent and
 * @rst_rcvd may be 0 or "". 0, or -1 (no call/mode, or it would not fit).
 * Keys nothing.
 *
 * TIME: a card app has no clock the logbook trusts, so the record carries
 * the time LOG was PRESSED, not the time the app is left. If a real UTC is
 * known (an app with rx_clock registers it with kit_launch_set_utc_src),
 * the record is stamped here from it. Otherwise the record's own clock (the
 * task tick at the press) is noted, and kit_launch_finalize() at the
 * hand-back writes each record's age in seconds into it, so ShackBox stamps
 * it with the UTC it has now minus that age (docs/LOGGING_DESIGN.md). */
int kit_out_qso(const char *call, const char *grid, const char *mode, const char *submode,
                const char *rst_sent, const char *rst_rcvd);

/* register a source of the real UTC now (*date YYYYMMDD, *time HHMMSS;
 * returns 1 when known, 0 when not), or 0 to clear it. A page app whose
 * rx_clock has the time sets this so its contacts carry the exact press
 * time; without it the age path above is used. */
void kit_launch_set_utc_src(int (*fn)(uint32_t *date, uint32_t *time));

/* the hand-back (app_kit, just before going to ShackBox): fill the age of
 * every kit_out_qso record whose time was not known at the press, and
 * re-seal the block. Safe to call when there is nothing to fill. */
void kit_launch_finalize(void);

/* contacts kit_out_qso has handed back this session (reset at kit_launch_take),
 * and whether the hand-back block is full (the last record would not fit).
 * The confirm card (kit_qso.c) shows these so no contact is dropped silently.
 * kit_out_qso's own 0/-1 return is unchanged. */
int kit_log_count(void);
int kit_log_full(void);
/* SDK: public */

#endif
