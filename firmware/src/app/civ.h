/* CI-V on the USB cable (docs/CIV.md): Icom's remote-control protocol, so
 * PC programs (wfview, hamlib's "Icom IC-705" in WSJT-X and fldigi, logging
 * programs) can read and tune the receiver.
 *
 * A frame (Icom's CI-V reference, protocol facts only; docs/PROVENANCE.md):
 *
 *   FE FE <to> <from> <cmd> [sub] [data] FD
 *
 * answered FE FE <from> <us> ... FD, or OK (FB) / NG (FA) for a command
 * that sets something. FC on the line is the jammer code (a collision on
 * the one-wire bus): the frame being received is dropped. Over USB there is
 * no bus and no echo, but the same rules are kept.
 *
 * Receive only, by construction. What is answered (all else NG, default
 * deny):
 *   03         read the frequency          05  set it (00: the same, no reply)
 *   04         read the mode and filter    06  set them (01: the same, no reply)
 *   07 [00]    VFO A (the only VFO)        15 01 squelch open   15 02 S-meter
 *   15 05      squelch open, the tone squelch counted (15 01 says the same here)
 *   14 01 AF, 14 02 RF gain, 14 03 SQL: read, or set to 0000..0255, as the
 *              AF/RF-SQL knob sets them
 *   19 00      the transceiver's address   1C 00 transmitting? (read only)
 *   1C 00 01/00  PTT, for PC TX (Bruce, 2026-12-18): handed to
 *              usb_tx_cat_ptt (usb_tx.h), which keys only when the
 *              operator turned CAT on on MENU > PACKET > PC TX, through
 *              gen_tx and tx_guard; OK when it takes it, else NG. Or, that CAT not
 *              on, to mod_in_pc_ptt (mod_in.h, Bruce, 2026-12-30): a PTT button
 *              beside the hand microphone's while SET > Function > MOD Input
 *              is USB
 * Every other command that keys or touches transmit (the tuner 1C 01, CW
 * 17, voice 28, VOX 16 46, RF POWER 14 0A, MIC GAIN 14 0B, split 0F, settings 1A 05, TX
 * band edges 1E ...) is NG: nothing else here can key the radio, and
 * nothing here changes the transmit switch, the power cap or the band
 * limits (tools/test_tx_paths.py). Tuning is radio_request(), the pages' own
 * receive tuning, inside radio_can_tune() and radio_mode_ok().
 *
 * civ_feed() takes bytes as they come, in any pieces; a reply goes out
 * whole through the writer, or not at all. Any task, one caller at a time
 * (the remote task: civ_usb.c). */
#ifndef CIV_H
#define CIV_H

#include <stdint.h>

#define CIV_ADDR_DEFAULT 0xA4           /* the IC-705's */
#define CIV_PREAMBLE     0xFE
#define CIV_EOM          0xFD
#define CIV_JAM          0xFC
#define CIV_OK           0xFB
#define CIV_NG           0xFA
/* bytes kept between the preamble and FD (to, from, cmd and the rest);
 * a longer frame is dropped whole */
#define CIV_MAX_FRAME    32
/* the longest reply, preamble to FD */
#define CIV_MAX_REPLY    16

/* @p, @n bytes, to the PC: n if it all went, else nothing went (0) */
typedef int (*civ_writer)(const void *p, int n);

struct civ_stats {
    uint32_t frames;                    /* to us, answered or acted on */
    uint32_t ok, ng;                    /* FB, FA sent */
    uint32_t other;                     /* for another address, or our own */
    uint32_t junk;                      /* too short or too long */
    uint32_t collisions;                /* FC: dropped */
    uint32_t dropped;                   /* replies the writer had no room for */
};

struct civ {
    uint8_t addr;                       /* ours */
    uint8_t st;                         /* the parser's state */
    uint8_t n;                          /* bytes in buf */
    uint8_t over;                       /* this frame is too long: dropped at FD */
    uint8_t buf[CIV_MAX_FRAME];
    civ_writer out;
    struct civ_stats stats;
};

void civ_init(struct civ *c, uint8_t addr, civ_writer out);
void civ_feed(struct civ *c, const uint8_t *p, int n);

/* an address a radio may have: 01..DF (00 is everyone, E0 and up the
 * controllers' and the framing bytes) */
int civ_addr_ok(int a);
/* 1 if command @cmd with first data byte @sub (-1: none) is one of stock's
 * undocumented service commands, 1A D0..EF (factory reset with no password,
 * service mode, ...; sq6emm's UNDOCUMENTED_CIV): refused with NG before
 * anything else looks at the frame, whatever 1A may answer some day */
int civ_service_sub(int cmd, int sub);
/* the saved byte (settings civ_addr) as the address: 0 (older files, a
 * reset) or not valid, CIV_ADDR_DEFAULT */
uint8_t civ_addr_of(int saved);
/* SET > Function > CI-V Address's next choice after @a (A4, then a few
 * other Icom radios' for programs that know only those) */
uint8_t civ_addr_next(uint8_t a);

/* the protocol's pieces, for the tests: the frequency's five BCD bytes,
 * least significant first (10 Hz|1 Hz, 1 kHz|100 Hz, ..., 1 GHz|100 MHz);
 * -1 for a byte that is not two decimal digits */
void civ_bcd_freq(uint32_t hz, uint8_t out[5]);
int64_t civ_freq_of(const uint8_t in[5]);
/* ours (radio.h RADIO_*) to Icom's mode code, and back (-1: none) */
int civ_mode_code(int mode);
int civ_mode_of(int code);
/* the S-meter field (radio.smeter) as CI-V's 0000 (S0) .. 0120 (S9) ..
 * 0241 (S9 + 60 dB), a number 0..241 */
int civ_smeter(int field);

#endif
