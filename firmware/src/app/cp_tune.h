/* A code plug channel picked (MENU > DIGITAL > CODE PLUG, cp_ui.c;
 * docs/CODEPLUG.md "How a channel sets each mode"): the radio set to it
 * through its own setters, as the operator would on its pages:
 *   - the frequency and mode (radio_request; NFM: FM's narrow filter);
 *   - the shift: the channel's own (tx_guard_cp_channel), in force on the
 *     channel alone (duplex.h); the operator's DUP, SPLIT and dTX turned
 *     off by the pick, their offsets and frequency never changed;
 *   - FM: the tone (TONE, TSQL or DTCS);
 *   - DMR colour code, slot and talk group or contact; YSF DG-ID sent and
 *     listened for; P25 NAC and talk group; NXDN RAN and group; M17 CAN
 *     and destination (dv_tx_set / dv_tx_set_text, dv_tx_store; the
 *     receive filters dv_filter, dvf_store), each only in the radio's own
 *     range;
 *   - D-STAR UR, RPT1 and RPT2 (dv_cs_take, dv_cs_pair), RPT1 chosen
 *     as the DR page would (dr_access_set).
 * Everything saved at once (settings_update), the locks and channels in
 * their own file (cp_state.h). Nothing else changes.
 *
 * TRANSMIT: a code plug only ever narrows (tx_guard.h "A code plug channel
 * picked"). From the pick until the radio is on the channel every key-up
 * is refused; a request refused or overtaken: until what the pick had set
 * is put back (cp_tune_watch). A channel is receive only if its TX is off
 * (its TX OFF flag, or no TX frequency), or if any part of it cannot be
 * had: a TX in another band, a tone (a tone to listen for but none to
 * send: the radio sends the one it listens for), D-STAR's route or a
 * D-STAR repeater whose input is on another frequency, FM narrow, a DV code or destination, a DMR repeater (its slot cannot be
 * set), or a DV mode still bench-locked that would send other codes
 * (dv_tx_effective). Then tx_guard refuses every key-up there, whatever
 * tunes the radio there and whatever is picked after it, after a restart
 * and in the apps too, until the operator lets it go (cp_tune_unlock). On
 * any other channel a key-up goes out on its TX frequency with its codes,
 * its tone, its width and its D-STAR route, or not at all (what a later
 * pick or the operator set instead is refused, not sent), and is held to everything tx_guard holds a key-up to (the
 * band plan on the transmit frequency, the power cap, Transmit ON/OFF,
 * which this never turns on).
 * A pick is refused while the radio transmits or a transmission is asked
 * or under way (cp_tune_keying). */
#ifndef CP_TUNE_H
#define CP_TUNE_H

#include <stdint.h>
#include "settings.h"
#include "shackbox_codeplug.h"

/* what could not be set, as the radio has it (cp_tune's *not_set) */
#define CPT_N_SHIFT  0x01               /* the TX in another band */
#define CPT_N_TONE   0x02               /* a tone or DCS code the radio does not have, or none to send */
#define CPT_N_DV     0x04               /* a DV code, slot, talk group or destination the radio cannot send */
#define CPT_N_ROUTE  0x08               /* D-STAR's UR, RPT1, RPT2 */
#define CPT_N_NARROW 0x10               /* FM narrow (no FM filter to choose) */
#define CPT_N_RPT    0x20               /* a D-STAR repeater whose input is elsewhere: D-STAR duplex is not checked yet (dr.h) */
#define CPT_N_PARTS  0x3F               /* any of those: the channel receive only */
#define CPT_RX_ONLY  0x100              /* receive only (its TX off, or a part not set) */
#define CPT_STILL    0x200              /* TX on, but where a receive-only channel is locked: it stays */

/* the GUI task: the radio set to @c. 0 tuned (*@not_set CPT_*); nothing
 * changed: -1 the radio cannot receive it, -2 the radio transmits (or is
 * about to), -3 the last pick still under way, or another program about to
 * start (cp_tune_close), -4 no place for one more receive-only channel */
int cp_tune(const struct sbx_cp_channel *c, unsigned *not_set);

/* a transmission under way or asked: no pick then (any task) */
int cp_tune_keying(void);

/* CODE PLUG's UNLOCK key touched: what tx_guard_cp_unlocks says let go by
 * the operator, and nothing else: never by a touch that is not a
 * hand's on the panel (@hand 0, lv_port_hand: the console's "ui touch",
 * the web page's), never by one touch, nor by a run of quick ones (a slip
 * from the MORE key above it): a second touch CP_UNLOCK_MIN_MS to
 * CP_UNLOCK_MAX_MS after the last, for the same one. @u: the page's,
 * zeroed at anything else touched there; @u->lo, @u->hi: the one asked
 * about, @u->what its TXG_CP_U_*. @now_ms: any running ms count. CPU_* */
#define CP_UNLOCK_MIN_MS 700
#define CP_UNLOCK_MAX_MS 5000
struct cp_unlock {
    uint32_t at, lo, hi;
    int what;
};
enum { CPU_NONE,                        /* no lock */
       CPU_AGAIN,                       /* asked: touch it again */
       CPU_DONE,                        /* let go */
       CPU_MORE,                        /* let go, but another receive-only range is still there */
       CPU_BUSY,                        /* a pick under way, or leaving: not now */
       CPU_HAND };                      /* not a hand's touch: nothing */
int cp_tune_unlock(struct cp_unlock *u, uint32_t now_ms, int hand);

/* the radio task (radio.c radio_tx_dv): what a key-up by @src in DV mode
 * @mode would send now, as the code plug's channels say it (dv_tx_sends;
 * D-STAR dr_id). 0 not a channel's: a reply to a caller (the hotspot's own
 * frames: radio.c does not ask) */
uint32_t cp_tune_sends(int mode, int src);

/* the remote task, every turn: a pick the radio did not carry out put
 * back (not what was changed by hand since); the locks and channels to
 * the card as soon as they change (cp_state.h) */
void cp_tune_watch(void);

/* the remote task, before another program starts ("restart", "boot", an
 * app): no pick or UNLOCK from here on, so none misses the card; until
 * cp_tune_watch is called again */
void cp_tune_close(void);

/* the remote task, before an app starts (apps.c): the locks and channels
 * are on the card, where the app reads them (0: not, so no start; 1 with
 * none too) */
int cp_tune_saved(void);

#endif
