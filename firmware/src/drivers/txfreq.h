/* Where a key-up transmits (txfreq.c): dTX (XIT) and SPLIT, as the stock
 * IC-705 has them (its manual's dTX and SPLIT; behaviour only, from public
 * knowledge of the radio, issue #119). The decisions only, no hardware:
 * radio.c radio_tx_freq() asks txfreq_plan for the transmit frequency at
 * each key-up, retunes there before anything is keyed when it is not
 * where the receiver is, and tunes back to the receive frequency (RIT
 * included) once the transmitter is off. Host tests: tests/test_txfreq.c;
 * tools/test_tx_paths.py checks radio.c's use.
 *
 *   dTX   the transmit frequency moved by the RIT/dTX offset (+-9.99 kHz,
 *         RADIO_RIT_MAX). As stock, RIT and dTX share one offset: RIT moves
 *         the receiver, dTX the transmitter, both on moves both. Every
 *         mode that transmits.
 *   SPLIT the transmitter on the other VFO's frequency (split_hz), the
 *         receiver where it is; dTX on top when on. The TX frequency must
 *         lie in the same amateur allocation as the receive frequency
 *         (tx_guard_same_band; 60 m is one, in Canada's): no cross-band split (refused, TXF_SPLIT_BAND),
 *         but for one pair, when the operator has set it (txfreq_xband):
 *         2 m and 70 cm, one each, for satellites and transverters. HF and
 *         6 m stay out of it.
 *   none  the frequency shown (RIT moves only the receiver, as stock).
 *
 * DUPLEX (branch duplex, drivers/duplex.h): its key-up frequency, shown
 * -/+ the repeater offset, is the @base below; dTX is added to it. SPLIT
 * replaces the base (stock: split and duplex are not used together).
 *
 * SAFETY: every check before keying (the transmit path, the band plan of
 * the region with the mode's bandwidth at the edges, tx_guard_may_key) is
 * made by radio.c on the frequency this gives, never on the receive one,
 * so an emission that dTX or SPLIT puts over a band edge is refused there
 * (TXG_OUT_OF_BAND), never clamped. Nothing here keys or turns transmit
 * on. Transmit OFF, the power cap, the SWR trip, the time-out timer and
 * the watchdog are tx_guard's and unchanged.
 *
 * Who honours it (txfreq_src_ok): the operator's keying and the pages the
 * operator sends from (mic, BT, VOX, console "tx on", the KEY jack, the web
 * page's PTT, CW memories, voice memory, DTMF, DV memory, RTTY, PSK, Hell,
 * Feld Hell, Olivia, SSTV, FT8/FT4/JT65, PC TX). The unattended ones (the
 * APRS beacons and digipeater, the packet BBS, the DV automatic reply,
 * ARDOP, XARA, the hotspot, WSPR, the antenna sweep, an unknown source)
 * always transmit on the frequency shown, whatever dTX and SPLIT say.
 *
 * Any task may set (one word each); radio.c reads at key-up. */
#ifndef TXFREQ_H
#define TXFREQ_H

#include <stdint.h>

struct settings;

#define TXF_DTX_MAX 9990                /* +-9.99 kHz: RADIO_RIT_MAX, the shared offset */

/* -- the operator's switches (any task) */
void txfreq_set_dtx(int on);            /* dTX (XIT) on / off */
int txfreq_dtx(void);
void txfreq_set_split(int on);          /* SPLIT on / off */
int txfreq_split(void);
/* the other VFO's frequency, where SPLIT transmits: 0 done, -1 refused
 * (0 Hz, or over TXF_SPLIT_HZ_MAX), nothing changed */
#define TXF_SPLIT_HZ_MAX 470000000u     /* the radio's top; tx_guard holds the plan */
int txfreq_set_split_hz(uint32_t hz);
uint32_t txfreq_split_hz(void);         /* 0: not set yet */
/* SPLIT being turned on, the receiver at @shown: the other VFO kept if it
 * is set and in the same band (tx_guard_band_of) or an allowed cross-band
 * pair (txfreq_cross), else set to @shown (the
 * stock "A=B" before a quick split), so it starts simplex, never on a
 * frequency left over from another band or another branch's bytes */
void txfreq_split_from(uint32_t shown);

/* Cross-band split, SET > Function: OFF (the default), ON, or TRACK: the
 * transmit frequency moves with the receiver's dial, by as much (a linear
 * satellite that does not invert, as QO-100) */
enum { TXF_XB_OFF, TXF_XB_ON, TXF_XB_TRACK, TXF_XB_N };
void txfreq_set_xband(int how);
int txfreq_xband(void);
/* 1: receive on @rx, transmit on @tx is a cross-band pair that is allowed
 * now: not OFF, one in 2 m and the other in 70 cm, both in the region's
 * plan */
int txfreq_cross(uint32_t rx, uint32_t tx);
/* The dial went from @from to @to: with TRACK, SPLIT on and such a pair,
 * SPLIT's frequency goes along. Not past its band's edge, and not when the
 * step is over TXF_TRACK_MAX (a memory, another band typed in). 1 if moved */
#define TXF_TRACK_MAX 500000
int txfreq_track(uint32_t from, uint32_t to);

/* The transmitter's mode in a cross-band split: an inverting satellite is
 * heard in USB and sent to in LSB. RADIO_LSB or RADIO_USB; anything else
 * (-1): the receiver's mode, as ever. Turning SPLIT off forgets it, and it
 * is never saved. */
void txfreq_set_split_mode(int mode);
/* the mode a key-up sends in, the receiver at @rx in @mode, the transmitter
 * at @tx: @mode, but for the above (@mode LSB or USB itself, SPLIT on, the
 * two an allowed cross-band pair) */
int txfreq_tx_mode(int mode, uint32_t rx, uint32_t tx);

/* the sources that honour dTX and SPLIT (tx_guard.h TXG_SRC_*) */
int txfreq_src_ok(int src);

/* why a key-up's frequency cannot be had */
enum {
    TXF_OK,
    TXF_WRAP,                           /* the offset would go below 0 Hz or past 32 bits */
    TXF_SPLIT_UNSET,                    /* SPLIT on, no other-VFO frequency */
    TXF_SPLIT_BAND,                     /* SPLIT's TX frequency in another band than the receive one */
    TXF_N
};
/* "SPLIT: no TX frequency set" and so on, for the log and the screen */
const char *txfreq_why_text(int why);

/* For a key-up by @src in @mode, the display at @shown, @base where it
 * would transmit without dTX or SPLIT (@shown; with duplex, its offset
 * frequency), @dtx the shared RIT/dTX offset (Hz, held to +-TXF_DTX_MAX):
 * *@tx the transmit frequency, TXF_OK; else a TXF_* why and *@tx @base.
 * Sources that do not honour it: @base, TXF_OK. Always sets *@tx. */
int txfreq_plan(int src, int mode, uint32_t shown, uint32_t base, int dtx, uint32_t *tx);

/* -- the settings (rtos/settings.h bytes 940..947; docs/SETTINGS_MAP.md):
 * a byte that is not exactly TXF_SAVED_ON reads OFF, so an older file (0)
 * or another branch's byte there never moves the transmitter; a split
 * frequency of 0 or over TXF_SPLIT_HZ_MAX reads as not set */
#define TXF_SAVED_ON 0x5A
#define TXF_SAVED_TRACK 0x5B            /* byte 999 (split_xband): TRACK; TXF_SAVED_ON ON, else OFF */
void txfreq_load(const struct settings *s);
void txfreq_store(struct settings *s);

/* the power-on state (all off, nothing set); also the tests' fresh start */
void txfreq_init(void);

#endif
