/* Winlink mail on the radio (wl_run.c, docs/WINLINK.md): the mail on the
 * card and the B2F session with shackbox-modes' Winlink (shackbox_winlink.h).
 *
 * The GUI task (wl_ui.c) asks; the remote task, the card's owner, does it
 * at its turns (wl_poll, from main.c's card_poll): the library is used by
 * the remote task alone. Its memory (the list of the messages, about
 * 22 KB, and one job's) comes from the heap while MENU > DIGITAL >
 * WINLINK is open and goes back when it closes.
 *
 * Routes to a gateway, the operator's choice on the page:
 *   TELNET  the CMS over Wi-Fi (tcp_stream.h, cms.winlink.org:8772, plain
 *           TCP as Winlink's own telnet route is): no radio, nothing keyed
 *   ARDOP   an RMS gateway over the air: the ARDOP session's byte stream
 *           (ardop.h ardop_data_*). The session is started only by the
 *           operator's CONNECT on the page (ardop_connect), through
 *           every ARDOP lock (GEN_TX_BENCH_ARDOP is 0: refused today)
 *   PACKET  a packet RMS gateway over the air: the AX.25 connected mode
 *           that the BBS uses (pkt_link.h pkt_link_data_*), 1200-baud
 *           AFSK/FM. The B2F session rides the connected link's byte
 *           stream, started only by the operator's CONNECT on the page
 *           (pkt_link_data_connect), through every BBS transmit lock
 *           (GEN_TX_BENCH_BBS is 0: refused today). The gateway call is
 *           WINLINK.TXT's PACKET_GW (wl_cfg.h), job 18 keeping no settings
 *           byte. The paid VARA speeds are not a packet thing and stay out.
 *
 * The account password: typed on the radio (wl_password_set), kept in RAM
 * only, never on the card and never in the log (log_secret), and given to
 * the library only when the gateway's ;PQ: challenge asks for it (the
 * library sends only the MD5 answer, never the password). Gone at power
 * off or FORGET. */
#ifndef WL_RUN_H
#define WL_RUN_H

#include <stdint.h>
#include "wl_msg.h"

#define WL_INDEX_MAX   160              /* messages listed (all boxes; the newest kept) */
#define WL_IN_SIZE_MAX (64u * 1024u)    /* a bigger message offered is deferred: left at the CMS */
#define WL_TEXT_MAX    (16 * 1024)      /* a message shown, at most (cut after) */
#define WL_PASS_MAX    32
#define WL_GW_MAX      10               /* a gateway's call: CALL or CALL-SSID */
#define WL_TO_IN       200              /* the To line typed, at most */
#define WL_LINK_WAIT_MS 120000          /* ARDOP/PACKET: the session to come up, at most */

enum { WL_ROUTE_TELNET, WL_ROUTE_ARDOP, WL_ROUTE_PACKET, WL_ROUTES };

/* the session, as the page shows it */
enum {
    WLX_IDLE,                           /* none yet */
    WLX_CONNECTING,                     /* the connection (Wi-Fi: the CMS; ARDOP: waiting for CONNECT) */
    WLX_LOGIN,                          /* logging in */
    WLX_MAIL,                           /* mail going and coming */
    WLX_DONE,                           /* ended in order */
    WLX_FAILED,                         /* ended otherwise: line says why */
};

/* a job's answer */
enum {
    WLR_OK,
    WLR_BUSY,                           /* another job or a session under way */
    WLR_NOCARD,
    WLR_CARD,                           /* the card said no */
    WLR_NOMEM,                          /* HEAP_NO_ROOM */
    WLR_BAD_TO,                         /* compose: no or a bad address */
    WLR_BAD_SUBJECT,
    WLR_TOO_LONG,                       /* the body */
    WLR_NO_CLOCK,                       /* compose: no GPS time yet */
    WLR_NO_CALL,                        /* no call of our own (SET: FT8 call) */
    WLR_NO_PASS,                        /* connect: no password typed */
    WLR_FULL,                           /* the list is full (WL_INDEX_MAX) */
    WLR_NOT_FOUND,
    WLR_DAMAGED,                        /* a message that does not unpack */
    WLR_BIG,                            /* too big to show */
};

enum { WLJ_NONE, WLJ_LOAD, WLJ_READ, WLJ_COMPOSE, WLJ_CATALOG, WLJ_DELETE, WLJ_CONNECT };

struct wl_status {
    int open;                           /* the page's memory held */
    int loaded;                         /* the card's messages listed */
    int n[WL_BOXES];                    /* in each box */
    unsigned gen;                       /* moves on with each change of the lists */
    int job;                            /* WLJ_* under way, WLJ_NONE none */
    int last_job, result;               /* the last one finished: WLJ_*, WLR_* */
    int session;                        /* WLX_* */
    int route;
    int want_disc;                      /* ARDOP/PACKET: the mail is over, the page ends the link */
    uint32_t done, total;               /* bytes of the message under way */
    int sent, received;                 /* this session */
    char line[80];                      /* the last status line (no secret in it) */
    char pkt_gw[WL_GW_MAX + 1];         /* WINLINK.TXT's PACKET_GW ("" none): the PACKET gateway */
    int pkt_prefer;                     /* WINLINK.TXT says ROUTE=PACKET */
};

/* ---- the GUI task */
int wl_open(void);                      /* 0, or -1 (no room in the heap, or still closing) */
void wl_close(void);                    /* a session stopped, the memory given back */
void wl_status(struct wl_status *s);
/* message @i (0 the newest) of box @box: 0 and *@h, *@num; -1 none */
int wl_row(int box, int i, struct wl_head *h, uint32_t *num);
/* jobs: 0 asked, -1 busy (the status's job not WLJ_NONE) or not open */
int wl_ask_read(int box, uint32_t num);
int wl_ask_delete(int box, uint32_t num);
/* @utc the GPS's time, 0 none (refused: a message needs its date) */
int wl_ask_compose(const char *to, const char *subject, const char *body, uint32_t utc);
/* the gateway list's request (To INQUIRY, Subject REQUEST) into the outbox */
int wl_ask_catalog(uint32_t utc);
/* a session by @route; @gateway (ARDOP's or PACKET's) the gateway's call.
 * For PACKET the operator's CONNECT must also reach pkt_link_data_connect
 * (the UI does both), as ARDOP's reaches ardop_connect. */
int wl_ask_connect(int route, const char *gateway);
void wl_ask_stop(void);
/* after a READ answered WLR_OK: the text (NUL-ended, heap: vPortFree it),
 * once; 0 if none */
char *wl_take_text(void);

/* the password: in RAM only (log_secret: masked in every log line) */
void wl_password_set(const char *pw);
void wl_password_forget(void);
int wl_password_known(void);

/* ---- the remote task */
void wl_poll(void);
/* the same task (wlgw_run.c): inbox message @num's body, decompressed, to
 * @fn in pieces. 0, or WLR_* */
int wl_body_of(uint32_t num, void (*fn)(const char *text, int n, void *ctx), void *ctx);

#endif
