/* The vocoders' task and the console's "voc" command (voc_cmd.c). */
#ifndef VOC_CMD_H
#define VOC_CMD_H

void voc_start(void);                   /* before the scheduler */
int cmd_voc(int argc, char **argv);

/* A receive-only page's listener (modes.h struct dv_listen), or 0: while
 * one is set this task gives it the discriminator the SHARC sends (in a
 * digital voice mode, which the page tunes) in place of the radio mode's
 * receiver, and transmits nothing: the transmit audio is dropped, no
 * mode's transmitter runs. Setting one also refuses every keying
 * (tx_guard_set_rx_page) until it is set back to 0. Its rx_start() first, in this task. Any task;
 * after 0, the listener may still be inside rx_samples() for this task's
 * pass (a few milliseconds). */
struct dv_listen;
void voc_link_listen(const struct dv_listen *l);
const struct dv_listen *voc_link_listener(void);    /* the one set, 0 none (any task) */

/* A scan, come to @hz in the digital mode it was in before: the mode's
 * receiver from the start (voc_anew.h), a call left behind ended. Dropped
 * while anything transmits or is asked to, and while the hotspot, the
 * terminal mode, a repeater's answer or a receive-only page has the
 * decoder. Only while the scan is looking: with @hz 0 when it receives.
 * The gui task. */
void voc_rx_anew(uint32_t hz);

/* Called by this task every pass (at most 5 ms apart), with its VFP: the
 * hotspot's transcoders give back their memory there (app/hs_xcode.h).
 * Set once by the hotspot task; 0 none. */
extern void (*volatile voc_tick_hook)(void);

/* the call alert's beep (alert_tone.h) in the speaker, in a digital voice
 * mode: over the voice while one plays, else alone. Never while the radio
 * sends (dropped, not put off). Any task. */
void voc_alert_beep(void);
/* one of beep.h's (ALERT_TONE_KEY, _OVER) at @level 1..5; left out while
 * another beep is on */
void voc_beep(int kind, int level);

/* 1 while this task runs a console bench ("voc bench", "voc xbench"): it
 * feeds no transmitter then, so the hotspot asks for none (hotspot.c
 * radio_now: other_tx). The benches are refused while anything transmits. */
extern volatile int voc_bench_on;

#endif
