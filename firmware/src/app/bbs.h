/* The packet BBS (bbs.c): shackbox-modes' personal mailbox on an AX.25
 * link (include/shackbox_bbs.h), receive side only for now.
 *
 * Nothing runs until the BBS page (bbs_ui.h) is first opened: no memory,
 * no card access, no listener. bbs_start() then takes its memory (once,
 * kept until power-off), asks the task that owns the card to read
 * \IC-705\BBS\ (bbs_msg.h, bbs_card.h) and puts the monitor on the APRS
 * receive path (aprs_rx.h: the same task, modem and audio feed, as a
 * user of its own, APRS_RX_BBS, so neither page stops the other).
 *
 * TRANSMIT (pkt_link.h): the BBS answers by itself only under automatic
 * control (AUTO ON, 6 m and up inside tx_guard's 97.221 segments,
 * pkt_auto.h's limits), and the operator may connect by hand; both on the
 * shared transmit path, locked by GEN_TX_BENCH_BBS (gen_tx.h) until the
 * bench check against a second TNC. The library's own BBS (sbx_bbs_*) is
 * still not linked (it does not fit in RAM: bbs_mon.h); the firmware's
 * commands (bbs_cmd.h) run on the library's link (sbx_ax25_*) with this
 * mailbox (bbs_store()). The monitor shows what was heard and the connect
 * requests to our call as before.
 *
 * Who calls what: the aprs task the listener (frames, the band lock, the
 * library's store); the remote task bbs_card_poll (the card's owner); the
 * GUI and Wi-Fi tasks the rest. One mutex over the state, never held
 * across card or library work. */
#ifndef BBS_H
#define BBS_H

#include <stdint.h>
#include "bbs_mon.h"
#include "settings.h"


void bbs_start(void);                   /* the GUI, the page opened: the first time, all starts */
int bbs_started(void);                  /* any task */
void bbs_listen(int on);                /* the monitor on (as started) or off */
int bbs_listening(void);
uint32_t bbs_seq(void);                 /* changes with what bbs_snap() gives */
void bbs_snap(struct bbs_snap *out);    /* any task; zeros before the start */
/* a message by number: 0, or -1 if there is none */
int bbs_get(uint16_t number, sbx_bbs_msg *out);
/* the GUI: message @number deleted (its file too, in a while) or marked
 * read: 0, or -1 (none, or the card behind: try again) */
int bbs_delete(uint16_t number);
int bbs_mark_read(uint16_t number);

/* the BBS call's SSID (0..15) as kept in the settings (bbs_ssid: 0 the
 * default, BBS_SSID_DEFAULT; n + 1 for n), and the value to keep for @ssid */
int bbs_ssid(const struct settings *s);
uint8_t bbs_ssid_value(int ssid);

void bbs_card_poll(void);               /* the remote task, its turn with the card (main.c) */

/* the mailbox as a store (sbx_bbs_store_ops): the BBS's commands
 * (bbs_cmd.h, pkt_link.c) use it; 0 before the start */
const sbx_bbs_store_ops *bbs_store(void);
/* the aprs task's (pkt_link.c), for struct bbs_io (bbs_game.h): a card job
 * asked, done by bbs_card_poll; its answer. Station @i heard, newest
 * first ("W1AW 12:34"): 0, or -1 no more */
int bbs_job_ask(int op, const char *name, void *buf, uint32_t n);
int bbs_job_done(void);
void *bbs_mem(uint32_t n);              /* from the heap, while it keeps its reserve; 0 */
void bbs_mem_free(void *p);
int bbs_heard_line(int i, char *out, int size);

#endif
