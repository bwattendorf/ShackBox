/* EchoLink on the radio (el_run.c): the task that runs el_node.h, its
 * sockets (tcp_stream.h for the directory, two of udp_peer.h's for the
 * station), and the operator's microphone, PTT and loudspeaker
 * (net_audio.h, lent to one voice network at a time).
 *
 * EchoLink is alone or it is not on: it does not connect while the hotspot,
 * Network Terminal or AllStar is linked, and none of them links while it is
 * connected (hotspot.c hotspot_link, nt.c nt_set_on, net_audio.h).
 *
 * The PTT is EchoLink's from CONNECT to END, also when the contact is lost
 * in between: it never becomes the transmitter's by itself. Its buffers
 * (about 15 KB, net_audio.h's with them) come from the heap at the first
 * use, and stay. */
#ifndef EL_RUN_H
#define EL_RUN_H

#include <stdint.h>
#include "el_node.h"

struct el_status {
    uint8_t on;                         /* from CONNECT to END: the PTT is EchoLink's */
    uint8_t phase, end, talking, talk_why, hearing, other_codec, signed_in;
    uint8_t block;                      /* echolink.h enum el_block, now */
    uint32_t up_s, talk_s, heard, sent, lost, texts, finds, stations;
    char what[EL_CALL];                 /* looked for, or called */
    char who[16], name[32], text[256];
};

/* the GUI task (or the console's) */
void el_run_cfg(const struct el_cfg *c);
int el_run_have_cfg(void);
void el_run_cfg_get(struct el_cfg *c);
enum { EL_RUN_OK, EL_RUN_GATE, EL_RUN_OTHER, EL_RUN_ROOM, EL_RUN_CALL };
/* look for stations; or call one. Refused: the gate (el_status.block),
 * another voice network is linked, no memory, not a call sign */
int el_run_search(const char *what);
int el_run_connect(const char *call);
void el_run_end(void);                  /* END: the contact over, the PTT the radio's again */
int el_run_on(void);                    /* any task */
void el_run_status(struct el_status *s);
/* the stations found, the best first; the count */
int el_run_found(struct sbx_el_entry *e, int cap);

int cmd_echolink(int argc, char **argv);

#endif
