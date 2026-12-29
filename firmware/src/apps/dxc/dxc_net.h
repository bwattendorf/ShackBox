/* The DX CLUSTER app's connection (dxc_net.c): the telnet link to the
 * cluster the operator typed, over the kit's Wi-Fi (apps/kit/kit_wifi.h,
 * one long TCP stream from wifi/tcp_stream.h), the operator's call sent
 * once as the login, and the bytes read fed to the DX cluster library
 * (shackbox_dxc.h, sbx_dxc_*), which keeps the recent spots and the solar
 * indices. Two things are ever written to the socket: the login line (the
 * call, which the page tells the operator is sent), and SPOT ME's one line
 * (dxc_act.h), OFF by default, shown and confirmed each time. Nothing on
 * the air.
 *
 * Every cluster byte is data, never a command here: it only goes to the
 * library's parser, which ignores anything it does not understand and
 * never crashes on junk. Telnet IAC negotiation bytes are stripped before
 * the parser sees them; they are not answered (a read-only session needs
 * no options).
 *
 * The library's work is a static buffer owned by this file; the gui task
 * alone drives the state machine (dxc_net_step from the page's update) and
 * reads the store, so there is no cross-task sharing. */
#ifndef DXC_NET_H
#define DXC_NET_H

#include <stdint.h>
#include "shackbox_dxc.h"

enum dxc_state {
    DXC_OFF,        /* idle: no server, or disconnected */
    DXC_OPENING,    /* the name and the connection */
    DXC_UP,         /* connected, the login sent, spots streaming */
    DXC_CLOSED,     /* the server closed the link */
    DXC_ERR,        /* could not connect, or the link broke */
    DXC_NOWORK,     /* the library's work could not be made (no room) */
};

struct dxc_status {
    int state;                  /* enum dxc_state */
    int joined;                 /* Wi-Fi joined (has an address) */
    uint32_t rx_bytes;          /* bytes read this connection */
    int spots;                  /* spots held (before the filter) */
    int shown;                  /* spots that pass the filter */
    int solar_valid;            /* a WWV/WCY line has been seen */
    struct sbx_dxc_solar solar; /* the last solar indices */
    int worked_loaded;          /* a worked list has entries (needed marks mean something) */
    char err[48];               /* a short reason when state is DXC_ERR */
};

/* make the library's work; 0 ok, -1 no room (state becomes DXC_NOWORK) */
int dxc_net_build(void);
/* close the link and forget the work */
void dxc_net_free(void);

/* the server to use (copied); an empty or bad host clears it */
void dxc_net_set_server(const char *host, int port);
/* the call sent as the login (copied; empty: none, and connect is refused) */
void dxc_net_set_login(const char *call);
int dxc_net_has_server(void);
int dxc_net_has_login(void);

/* begin connecting (needs a server, a login and Wi-Fi joined); close it */
void dxc_net_connect(void);
void dxc_net_disconnect(void);
/* one line of the operator's own to the cluster (SPOT ME, dxc_act_line's;
 * only after SEND was touched): 0, or -1 not connected, a character that
 * is not plain text in it, or the socket would not take it */
int dxc_net_send_line(const char *line);

/* the state machine: @ms the task's milliseconds (a monotonic clock: the
 * store's dedup and age-out count in it), @joined Wi-Fi has an address.
 * Call it often (the page's update). Returns 1 if anything changed that
 * the page should redraw. */
int dxc_net_step(uint32_t ms, int joined);

/* the filter (bitmasks, 0 = any); pass-through to the library */
void dxc_net_set_filter(uint32_t bands, uint32_t modes, uint32_t continents);
/* the store, newest first, after the filter */
int dxc_net_count(void);
int dxc_net_get(int i, struct sbx_dxc_spot *out);

/* the worked list for the needed marks (band 0xFF any, mode 0 any) */
void dxc_net_worked_clear(void);
int dxc_net_worked_add(uint16_t dxcc, uint8_t band, int mode);

void dxc_net_status(struct dxc_status *out);
/* feed literal text straight to the parser (the console's "dxc feed", and
 * the first way to try the app with no server): receive only, the text is
 * data. @ms the clock to store it at. Returns spots added. */
int dxc_net_feed_text(const char *s, int len, uint32_t ms);
/* drop spots older than the age-out (the page calls it now and then) */
void dxc_net_prune(uint32_t ms);

#endif
