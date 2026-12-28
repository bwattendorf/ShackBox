/* AllStar Link on the radio (as_run.c): the task that runs as_node.h, its
 * socket (udp_peer.h, one of its own), the registration's HTTPS request
 * (net_get.h, a checked link only), the microphone and the speaker.
 *
 * Who does what:
 *   - the radio task: the PTT's edges (as Network Terminal's, nt.h: they
 *     come here and NOT to the transmitter), the DSP's microphone probe on
 *     and off, its samples to 8 kHz (nt_mic.h) into a ring;
 *   - the Wi-Fi task: each datagram into a ring (rx);
 *   - this task, every 10 ms: everything else;
 *   - the voc task: what was heard, 8 kHz, to the speaker (as_voc_pull).
 *
 * The PTT is AllStar's from the moment the operator connects until they
 * END it, also while the link is down in between: a link that breaks never
 * turns the PTT into the transmitter's by itself.
 * Its buffers (about 30 KB) come from the heap at the first use, and stay. */
#ifndef AS_RUN_H
#define AS_RUN_H

#include <stdint.h>
#include "as_node.h"

struct as_status {
    uint8_t on;                         /* the operator's session: the PTT is AllStar's */
    uint8_t phase, end, talking, talk_why, heard, reg_ok;
    uint8_t block;                      /* allstar.h enum as_block, now */
    uint32_t to, up_s, talk_s, rx_frames, tx_frames, lost;
    char message[64];
};

/* the GUI task (or the console's): the config from the card or the page */
void as_run_cfg(const struct as_cfg *c);
int as_run_have_cfg(void);
void as_run_cfg_get(struct as_cfg *c);
enum { AS_RUN_OK, AS_RUN_GATE, AS_RUN_TERMINAL, AS_RUN_ROOM, AS_RUN_NODE };
/* connect to @node; refused: the gate (as_status.block), Network Terminal
 * has the PTT, no memory, not a node to call */
int as_run_connect(uint32_t node);
void as_run_end(void);                  /* END: the link down, the PTT the radio's again */
int as_run_on(void);                    /* any task */
void as_run_status(struct as_status *s);

void as_mic_sample(int16_t s);          /* the radio task: a sample of the DSP's probe, 48 kHz */
/* the voc task: 20 ms heard, 8 kHz, when it is time for them: 1, else 0 */
int as_voc_pull(int16_t *pcm, int ahead_ms);

int cmd_allstar(int argc, char **argv);

#endif
