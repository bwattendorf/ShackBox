/* Network Terminal mode (nt.c): MENU > DV > DV GW > TERM. The radio's own
 * microphone and PTT talk to the network the hotspot is linked to, over
 * Wi-Fi; the network is heard on the speaker as the hotspot already
 * plays it. NOTHING IS TRANSMITTED ON THE AIR: the PTT goes to Terminal
 * and never to the transmitter while TERM is on (radio.h radio_net_ptt,
 * drivers/ptt_route.h). docs/NET_TERMINAL.md.
 *
 * Who does what:
 *   - the radio task: the PTT's edges and a poll (nt_core.h decides), the
 *     DSP's microphone probe on and off (radio_src_stream), the probe's
 *     samples to 8 kHz (nt_mic_sample) into a ring;
 *   - the voc task: the ring through the network's encoder (nt_voc_run,
 *     in the RF modes' dv_area, unused while Terminal talks) into a queue
 *     of frames;
 *   - the hotspot task: the frames into the network's packets (nt_tx.h)
 *     and out of its socket (nt_net_run); it publishes who we are and the
 *     link (nt_publish).
 * Its buffers (about 5 KB) come from the heap the first time TERM is
 * turned on, and stay.
 *
 * Its own switch: "netterm unlock" on the USB console, never saved (shut
 * at every start). SET > Function > Transmit OFF refuses and stops it. A
 * talk ends after 3 min (nt_core.h). */
#ifndef NT_H
#define NT_H

#include <stdint.h>
#include "nt_core.h"
#include "nt_tx.h"

/* TERM (the gui task): on, or off (a talk in progress ends) */
void nt_set_on(int on);
int nt_is_on(void);
/* "netterm unlock|lock": @on 1 unlocks, only from the USB console
 * (@local, tx_guard_console_ok); 0 locks from anywhere. 0, or -1 refused */
int nt_unlock(int on, int local);
/* open at every start since the release candidate (Bruce, 2026-12-25:
 * "all turned on"); "netterm lock" shuts it until the next. Terminal
 * itself is still OFF at every start and needs Transmit ON */
#ifndef NT_TALK_OPEN
#define NT_TALK_OPEN 1
#endif
/* 1 while a talk goes to the network (any task: the hotspot mutes the
 * network's audio meanwhile) */
int nt_talking(void);

/* the hotspot task: who we are and the link, for the PTT's decision
 * (@x) and the packets (@t) */
void nt_publish(const struct nt_ctx *x, const struct nt_tx_ctx *t);
/* the hotspot task: the frames encoded since, out through @send */
void nt_net_run(nt_send_fn send, void *arg);

/* the radio task: a sample of the DSP's probe (48 kHz) */
void nt_mic_sample(int16_t s);
/* the voc task, before the RF modes' link: 1 while Terminal has it (the
 * mode's receiver then restarts from nothing afterwards) */
int nt_voc_run(void);

struct nt_status {
    uint8_t on, unlocked, talking, why, net, linked;
    uint32_t talk_s;                    /* the talk so far */
    uint32_t talks, refused, timeouts;
    uint32_t frames, packets, dropped;  /* frames encoded, packets sent, samples or frames lost */
};
void nt_status(struct nt_status *s);

/* the console: "netterm [on|off|unlock|lock]" */
int cmd_netterm(int argc, char **argv);

#endif
