/* MENU > DIGITAL > FIELD DAY's shared log, without the screen (fd_net.c):
 * shackbox-modes' fdnet (shackbox_fdnet.h) between this station and the
 * others in the tent, over UDP broadcasts (wifi/udp_bcast.h).
 *
 * Every station is a node (1..255, set on the page, each different). A
 * contact logged here, or struck out, is broadcast at once; every
 * FD_NET_STATUS_MS a STATUS says what this node holds, so the others ask
 * again for what they missed; everything heard goes to the library, whose
 * answers are broadcast. All of it runs in the gui task while the page is
 * open (fd_net_poll); the Wi-Fi task only moves the bytes.
 *
 * After it starts, and after an entry of this node's own comes back from
 * the others (the radio restarted: the others hold what it logged before),
 * logging waits FD_NET_SETTLE_MS, so that this node does not number a new
 * contact as one the others already hold.
 *
 * Nothing here keys the radio or tunes it: the page reads the radio's
 * frequency and mode to log them. */
#ifndef FD_NET_H
#define FD_NET_H

#include <stdint.h>

#define FD_NET_PORT       52705         /* UDP, every node the same */
#define FD_NET_STATUS_MS  5000
#define FD_NET_SETTLE_MS  12000
#define FD_NET_CALL_MAX   12
#define FD_NET_EXCH_MAX   4             /* class, section: characters each */

/* how the bytes go: udp_bcast_send / udp_bcast_recv on the radio */
struct fd_net_io {
    int (*send)(const void *p, int n);  /* 1 queued, 0 not */
    int (*recv)(void *p, int cap);      /* its length, 0 none */
};

/* the radio's mode (RADIO_*) as the log's (SBX_FDNET_*): CW, phone (voice,
 * digital voice too, as ARRL Field Day counts it), digital (RTTY); -1 for
 * one not logged (WFM, and anything else) */
int fd_net_mode(int radio_mode);
const char *fd_net_mode_name(int mode);         /* "CW", "PH", "DG" */

/* "2A CT", "2a ct", "12F  ENY": the class (a number 1..99 and a letter
 * A..F) into @cls, the section (2..4 letters, or "DX") into @sec, upper
 * case; 1, or 0 if it is not one */
int fd_net_exch(const char *text, char cls[FD_NET_EXCH_MAX + 1], char sec[FD_NET_EXCH_MAX + 1]);

/* UTC as seconds since 1970 (the log's time), from the GPS's date and
 * time; 0 for a date before 2000 */
uint32_t fd_net_unix(int y, int mo, int d, int hh, int mm, int ss);

/* the library started for node @node (it forgets the log: the others send
 * it again); 0, or -2 for a node out of 1..255 */
int fd_net_start(int node, const struct fd_net_io *io, uint32_t now);
int fd_net_node(void);                  /* 0 not started */
void fd_net_stop(void);                 /* the page closed: nothing more sent */
/* the page open again, the log kept: @io again, a STATUS at once (the
 * others send what was missed); the node, or 0 if never started */
int fd_net_resume(const struct fd_net_io *io, uint32_t now);

/* heard messages to the library, its answers out, STATUS when due */
void fd_net_poll(uint32_t now);

/* 1 while logging waits for the others (see above) */
int fd_net_settling(uint32_t now);

/* a contact: 0 logged (and broadcast), 1 logged but a dupe, -1 the log
 * full, -2 not valid (call, band, mode), -3 not started, -5 settling */
int fd_net_log(uint32_t now, uint32_t utc, uint32_t khz, int mode, const char *call, const char *cls,
               const char *sec);
/* the newest contact this node logged that is not struck out, struck out:
 * 0, -4 none, else as fd_net_log */
int fd_net_strike_last(uint32_t now);

/* entry @k, the newest first, as a row ("3-12  14.025 CW  N0CALL 2A CT",
 * "DUPE", "VOID"); 1 filled, 0 none. @state: 1 counts, 0 dupe, -1 struck
 * out, 2 a void */
int fd_net_row(int k, char *t, int size, int *state);

#endif
