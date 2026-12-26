/* The app's side of the launch block (lib/launch.h, docs/APP_PLATFORM.md):
 * what ShackBox told the app to do, and what the app hands back. Nothing
 * here can turn Transmit ON, raise a power or key the radio: an argument
 * is data, and an app that transmits still asks gen_tx and tx_guard after
 * the operator's own touch. */
#ifndef KIT_LAUNCH_H
#define KIT_LAUNCH_H

#include "launch.h"

/* main(), before the tasks: the block read (ignored whole if it is not
 * this start's), IN wiped, OUT begun empty */
void kit_launch_take(void);
/* any task: what ShackBox said (nothing set after a power-on, or from an
 * older ShackBox) */
const struct launch_in *kit_launch(void);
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
int kit_out_log(const char *adif);
int kit_out_tuned(int rx, uint32_t hz, int mode);

/* The one-touch LOG key of a card app: a contact it made into the one
 * whole-radio logbook. Builds one ADIF record from what the app knows and
 * hands it back through kit_out_log; the frequency is receiver 0's now, and
 * ShackBox stamps the UTC when it saves (a card app has no clock the logbook
 * trusts). @mode and @submode are ADIF ("PSK"/"BPSK31", "MFSK"/"JS8",
 * "RTTY", "HELL", "SSTV", "FREEDV" ...); @grid, @submode, @rst_sent and
 * @rst_rcvd may be 0 or "". 0, or -1 (no call/mode, or it would not fit).
 * Keys nothing. */
int kit_out_qso(const char *call, const char *grid, const char *mode, const char *submode,
                const char *rst_sent, const char *rst_rcvd);

#endif
