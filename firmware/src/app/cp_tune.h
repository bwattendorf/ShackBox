/* A code plug channel picked (MENU > DIGITAL > CODE PLUG, cp_ui.c;
 * docs/CODEPLUG.md "On a channel and off it", "How a channel sets each
 * mode"). The radio is on ONE channel or on the operator's own VFO.
 *
 * ON: the radio set to the channel through its own setters, as the
 * operator would on its pages:
 *   - the frequency and mode (radio_request; NFM: FM's narrow filter);
 *   - the shift: the channel's own (tx_guard_cp_at, duplex.h); DUP, SPLIT
 *     and dTX off, their offsets and frequency never changed;
 *   - FM: the tone (TONE, TSQL or DTCS);
 *   - DMR colour code, slot and talk group or contact; YSF DG-ID sent and
 *     listened for; P25 NAC and talk group; NXDN RAN and group; M17 CAN
 *     and destination (dv_tx_set / dv_tx_set_text, dv_tx_store; the
 *     receive filters dv_filter, dvf_store), each only in the radio's own
 *     range;
 *   - D-STAR UR, RPT1 and RPT2 (dv_cs_take, dv_cs_pair), RPT1 chosen
 *     as the DR page would (dr_access_set).
 * What the operator had there before is kept (the settings listed in
 * cp_tune.c own[], and the VFO's mode); another channel picked from a
 * channel keeps those, not the first channel's. Something changed by hand
 * on a channel (radio_cp_hand) is that channel's until the next pick, and
 * in no file.
 *
 * LEAVING: the radio on another frequency, however it got there: that
 * frequency kept, with the mode its source asked for (none: the VFO's
 * own), and all of the operator's own settings back, in the radio task
 * between two key-ups (radio_cp_leave), so none sees one's frequency with
 * the other's settings. A page that sets a route of its own with its
 * frequency (DR, DV MEMORY) calls cp_tune_leave first, so its own wins, or
 * the page says why not (transmitting) and sets nothing.
 * RIT, XFC held and what is tuned to the same frequency do not leave it.
 *
 * TRANSMIT: a channel only ever narrows (tx_guard.h "A code plug
 * channel"). It is receive only if its TX is off (its TX OFF flag, or no
 * TX frequency), or if any part of it cannot be had: a TX in another band,
 * a tone (a tone to listen for but none to send: the radio sends the one
 * it listens for), D-STAR's route or a D-STAR repeater whose input is on
 * another frequency, FM narrow, a DV code or destination, a DMR repeater
 * (its slot cannot be set), or a DV mode still bench-locked that would
 * send other codes (dv_tx_effective). Everything tx_guard holds a key-up
 * to elsewhere holds on a channel as well (the band plan on the transmit
 * frequency, the power cap, Transmit ON/OFF, which this never turns on).
 *
 * THE CARD: the settings file never has a channel's values: it has the
 * operator's own, his VFO's frequency and mode, and the channel's number
 * and a CRC of it (settings.h cp_ch, cp_crc). At a start the radio is on
 * his VFO, every key-up refused until the channel is read from CODEPLUG.BIN
 * and picked again as any pick is (cp_tune_home_poll); not there, or not
 * the same any more: his VFO, and the screen says so. */
#ifndef CP_TUNE_H
#define CP_TUNE_H

#include <stdint.h>
#include "launch.h"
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

/* the GUI task: the radio set to @c. 0 tuned (*@not_set CPT_*); nothing
 * changed: -1 the radio cannot receive it, -2 the radio transmits (or is
 * about to), -3 not now: the last pick still under way, a channel being
 * left, or another program about to start (cp_tune_close) */
int cp_tune(const struct sbx_cp_channel *c, unsigned *not_set);

/* a transmission under way or asked: no pick then (any task) */
int cp_tune_keying(void);

/* the channel whose rules a key-up is held to, as it was picked, also one a
 * page has left but the radio has not (a refused retune); 0 on the VFO (or a
 * pick under way). The GUI task */
const struct sbx_cp_channel *cp_tune_channel(void);

/* the GUI task, before a page sets something of its own (D-STAR's route)
 * and tunes to @hz in @mode: off the channel first, if it is on one and
 * @hz is not its frequency. 0: radio_request(@hz, @mode) must follow. Else
 * nothing changed, and the page must save and tune nothing (the VFO's own
 * settings would go over its): -1 the radio cannot receive @hz, -2 it
 * transmits or is about to, -3 a pick is under way, a channel being left, or
 * a leaving the radio refused is being taken back */
int cp_tune_leave(uint32_t hz, int mode);

/* the GUI task, before a page changes one of the settings a channel has of
 * its own (settings_own.h) without tuning: 0 it is the VFO's, or by hand the
 * channel's. Else change nothing: the VFO's or the pick's own would go over
 * it as soon as the radio has moved. -2 a retune is waiting for the end of a
 * transmission, -3 a pick is under way or a channel being left */
int cp_tune_stay(void);
/* the same for another task (the console's commands), or a change of what
 * was read before: @now is cp_tune_now() from before the reading, so a pick
 * or a leaving since then is -3 too. In one step, checked, set, saved; not
 * 0: nothing changed, and the command must say so */
struct tone_cfg;
unsigned cp_tune_now(void);
int cp_tune_tone(const struct tone_cfg *c, unsigned now);       /* FM's tone (tone_sql.h) */
/* one frequency's own offset, not saved (duplex_once): 0, or -1, -2 as cp_tune_dup; *@r 0 taken, -1 refused */
int cp_tune_dup_once(uint32_t hz, uint32_t off, unsigned now, int *r);
int cp_tune_dup(int argc, char **argv, unsigned now, int *r);   /* "dup"'s words: *@r duplex_cmd's answer */
int cp_tune_dup_rev(int mode, uint32_t to, int dir, unsigned now);      /* duplex_reverse's @to and @dir, tuned */

/* the radio task (radio.c radio_tx_dv): what a key-up by @src in DV mode
 * @mode would send now, as the code plug's channels say it (dv_tx_sends;
 * D-STAR dr_id). 0 not a channel's: a reply to a caller (the hotspot's own
 * frames: radio.c does not ask). @look: 0 the radio task's, 1 the TX
 * mark's (the GUI task): each its own buffer */
uint32_t cp_tune_sends(int mode, int src, int look);
/* the radio task (radio.c radio_tx_cc): the color code a DMR key-up would
 * send now (dv_tx_effective), the one COLOR CODE FREE listens for */
int cp_tune_sends_cc(void);

/* -- coming back to a channel */
/* the remote task, once the settings are read: every key-up refused until
 * the channel they name is picked again, or known not to be there. @moved:
 * an app left the radio on another frequency (apps_back_moved): off it */
void cp_tune_load(const struct settings *s, int moved);
void cp_tune_forget(void);              /* none to come back to */
int cp_tune_homing(void);               /* one to come back to, not there yet */
/* the GUI task, every turn. HOME_BACK: on it; HOME_LOST: not in the code
 * plug any more, or changed: the VFO. The operator tuned first: it is let go
 * only when the radio has really moved (a refused retune leaves it on its
 * way home; to a start's channel not read from the card yet, it is let go
 * all the same: the VFO, or the channel the radio is still on). A leaving
 * the radio refused comes back here to its channel. A settings copy loaded
 * meanwhile (no channel can be set until the restart): his VFO; but after a
 * refused leaving with his VFO on the channel's own frequency, nothing: the
 * channel's rules stay until he tunes away */
enum { CPT_HOME_NONE, CPT_HOME_BACK, CPT_HOME_LOST };
int cp_tune_home_poll(void);
/* a page that takes the radio to other frequencies by itself and puts it
 * back (the antenna sweep, EMERGENCY, the scout, the reference check, the
 * DV repeater monitor): cp_tune_from before (the channel, one it is on its
 * way to as well; c.ch 0 on the VFO), then cp_tune_home(that, @hz, @mode)
 * in radio_request's place to go back: 1 the radio on its way to the
 * channel, wherever it was by then; 0 nothing done (the VFO was its, or @hz
 * is not where it was). With another page's way home not done yet the radio
 * goes to that one's channel, by its rules; with a pick under way, to the
 * pick's. Each page keeps its own way home (static, not on a stack): two may have the radio at once, from two channels, and end in any
 * order (the reference check goes on when its page is closed) */
struct cp_tune_way {
    struct sbx_cp_channel c;            /* the channel, all of it; c.ch 0: none */
    uint32_t hz;                        /* where the radio was, and its mode: read in one step with @c */
    int mode;
    uint32_t at;                        /* the same, if it is not @c's frequency: a pick was under way; 0 */
    uint32_t to;                        /* a page was leaving a channel for here, in @to_mode; 0 */
    int to_mode;
    uint32_t vfo_hz;                    /* the VFO's under the channel */
    uint8_t vfo_mode;
    uint8_t unread;                     /* one to come back to after a start, not read yet: @c only its number and */
    uint32_t crc;                       /* frequency, and its cp_tune_crc */
};
void cp_tune_from(struct cp_tune_way *w);
int cp_tune_home(const struct cp_tune_way *w, uint32_t hz, int mode);
uint32_t cp_tune_crc(const struct sbx_cp_channel *c);

/* -- another program ("restart", "boot", an app; the remote task) */
/* before it starts: no pick from here on, until cp_tune_open (it did not) */
void cp_tune_close(void);
void cp_tune_open(void);
/* the channel the radio is on for the app's launch block (launch.h): 1;
 * 0 on the VFO; -1 one being set or left, so no app now */
int cp_tune_carry(struct launch_cp *o);

#endif
