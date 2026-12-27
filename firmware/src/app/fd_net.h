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
 * The log lives in memory lent from the heap (page_mem_take,
 * sbx_fdnet_work_size(), about 42 kB) only while the network is on: taken
 * by fd_net_start, given back by fd_net_stop (the page closed). The
 * library's own static log is never used, so it is not linked. Opened
 * again, the log starts empty and the others send it back.
 *
 * Numbering after a restart: this node's highest own entry number
 * (sbx_fdnet_last_own) goes to the card after each contact, strike-out and
 * entry of ours heard back (io->save_last: the settings, written within
 * SETTINGS_SAVE_DELAY_MS), and is given to the library at the start
 * (io->load_last, sbx_fdnet_resume), so a new contact is numbered after
 * the ones the others already hold and is never dropped by them as a
 * repeat. Logging does not wait for the others.
 *
 * Nothing here keys the radio or tunes it: the page reads the radio's
 * frequency and mode to log them. */
#ifndef FD_NET_H
#define FD_NET_H

#include <stdint.h>
#include "shackbox_fdnet.h"

#define FD_NET_PORT       52705         /* UDP, every node the same */
#define FD_NET_STATUS_MS  5000
#define FD_NET_CALL_MAX   12
#define FD_NET_EXCH_MAX   4             /* class, section: characters each */

/* how the bytes go (udp_bcast_send / udp_bcast_recv on the radio), and
 * where this node's last entry number is kept (the settings on the radio) */
struct fd_net_io {
    int (*send)(const void *p, int n);  /* 1 queued, 0 not */
    int (*recv)(void *p, int cap);      /* its length, 0 none */
    void (*save_last)(int node, uint32_t last);
    uint32_t (*load_last)(int node);    /* 0 none kept for @node */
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

/* the network on for node @node: the log's memory taken (if not held), an
 * empty log, numbered on from io->load_last(@node), a STATUS at once (the
 * others send the log back); 0, -2 for a node out of 1..255, -6 no room in
 * the heap (nothing held then) */
int fd_net_start(int node, const struct fd_net_io *io, uint32_t now);
int fd_net_node(void);                  /* 0 never set */
int fd_net_on(void);                    /* 1 while the log's memory is held */
/* the network off (the page closed): nothing more sent, the log's memory
 * given back; the node kept for fd_net_resume */
void fd_net_stop(void);
/* the page open again: fd_net_start for the node set before; the node, 0
 * if none was set, -6 no room */
int fd_net_resume(const struct fd_net_io *io, uint32_t now);

/* heard messages to the library, its answers out, STATUS when due */
void fd_net_poll(uint32_t now);

/* a contact: 0 logged (and broadcast), 1 logged but a dupe, -1 the log
 * full, -2 not valid (call, band, mode), -3 not on */
int fd_net_log(uint32_t utc, uint32_t khz, int mode, const char *call, const char *cls, const char *sec);
/* 1 a dupe, 0 not, -2 not valid, -3 not on */
int fd_net_is_dupe(uint32_t khz, int mode, const char *call);
/* the newest contact this node logged that is not struck out, struck out:
 * 0, -4 none, else as fd_net_log */
int fd_net_strike_last(void);
/* the score so far (all zero while not on) */
struct sbx_fdnet_tally;
void fd_net_tally(struct sbx_fdnet_tally *t);

/* entry @k, the newest first, as a row ("3-12  14.025 CW  N0CALL 2A CT",
 * "DUPE", "VOID"); 1 filled, 0 none. @state: 1 counts, 0 dupe, -1 struck
 * out, 2 a void */
int fd_net_row(int k, char *t, int size, int *state);

/* ---- the Field Day web page's JSON (docs/FIELDDAY_ENDPOINTS.md)
 *
 * The radio's web server (wifi/web.c) answers GET /fieldday/feed.json and
 * /fieldday/log.json from the shared log here, a page at a time (@from,
 * the answer's `next` until it has none). The station's own class, section
 * and power are not in the log, so the web task gives them (from the
 * contest setup the operator keeps); the heard list is when a message from
 * each node last arrived. The library (sbx_fdnet_feed_json / _log_json)
 * writes whole JSON or nothing. Nothing here keys or tunes. */
struct fd_net_station {
    uint32_t utc;                       /* now, seconds since 1970 (the radio clock) */
    const char *call;                   /* this station's call */
    int transmitters;                   /* 1..99 */
    int class_letter;                   /* 'A'..'F' */
    const char *section;                /* ARRL/RAC section or DX */
    uint32_t max_mw;                    /* highest output power used */
    int natural;                        /* 1: neither mains nor a generator */
    const struct sbx_fdnet_bonus *bonus;
    int n_bonus;
    const struct sbx_fdnet_heard *heard;
    int n_heard;
};
/* the board and dupe sheet (feed) or the log, from entry @from, into @out
 * (@cap): the library's length, 0 @cap too small, -2 the setup is not
 * right (transmitters 1..99, class A..F), -3 the network is not on */
int fd_net_feed_json(const struct fd_net_station *s, uint32_t from, uint8_t *out, int cap);
int fd_net_log_json(const struct fd_net_station *s, uint32_t from, uint8_t *out, int cap);

#endif
