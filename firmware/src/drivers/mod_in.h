/* SET > Function > MOD Input: whose sound the radio's own PTT sends in SSB,
 * AM and FM. MIC, as shipped, or USB: what the PC plays into the radio's USB
 * sound card ("USB Audio CODEC", the SHARC's transmit source 3), so a
 * microphone on the PC can be used for voice, as with stock's MOD Input >
 * DATA OFF MOD = USB (issue #205).
 *
 * Only the sound changes. The PTT keys exactly as it does with the
 * microphone (radio.c tx_poll, TXG_SRC_MIC): Transmit, Max TX Power, the
 * band plan, the SWR trip, PTT Lock and the time-out timer, and it ends
 * when the PTT is let go, not in a pause. MIC GAIN, TX EQ and COMP work on
 * the PC's sound too. A Bluetooth headset's PTT sends the headset, VOX and
 * the digital voice modes the microphone, whatever is set.
 *
 * The PC may key it too (Bruce, 2026-12-30): with USB chosen, the PTT of the
 * CI-V USB port (1C 00 01 / 00, civ.c) is a second PTT button beside the hand
 * microphone's (radio.c ptt_poll), in the same four modes, under the same
 * checks and the same time-out timer. It is let go when the PC says so, when
 * the USB link goes, when the program closes the port (its DTR falls; one that
 * never raised DTR cannot be seen closing: the time-out timer ends it) and when
 * MOD Input is set back to MIC. Refused while
 * anything else is on the air or the PTT talks to a network. DTR and RTS key
 * nothing.
 *
 * MOD_USB_BENCHED 1: OPEN in the beta build for N6MUD's test and Bruce's own
 * (2026-12-30), before its bench check (docs/TX_STATUS.md). At 0 the PTT
 * sends the microphone and the PC's is refused; the USB console's "mod
 * unlock" opens it for the bench, not saved.
 */
#ifndef MOD_IN_H
#define MOD_IN_H

#include <stdint.h>

#ifndef MOD_USB_BENCHED
#define MOD_USB_BENCHED 1
#endif

#define MOD_IN_SAVED_USB 0x5A           /* settings byte 1021: USB; anything else MIC */

void mod_in_load(uint8_t saved);        /* from the settings; the lock as built */
uint8_t mod_in_saved(void);
void mod_in_set(int usb);
int mod_in_usb(void);                   /* USB chosen (locked or not) */
int mod_in_locked(void);
void mod_in_unlock(int on);             /* the bench */
/* the 7B word's source for the hand microphone's PTT in @mode: 3 the PC,
 * 0 the microphone (RADIO_TX_AUDIO_USB, _MIC) */
int mod_in_ptt_src(int mode);
/* the remote task: the PC's PTT. 0 taken (radio.c may still refuse the
 * key-up: tx_guard's note), -1 not: MIC, locked, Transmit OFF, the mode,
 * something else on the air */
int mod_in_pc_ptt(int on);
int mod_in_pc_held(void);               /* the radio task: the PC holds it, and its link is there */

#endif
