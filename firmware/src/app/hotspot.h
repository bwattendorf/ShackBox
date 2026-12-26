/* MENU > HOTSPOT: a receive-only D-STAR hotspot (hotspot.c). Linked over
 * Wi-Fi to a DExtra (XRF) reflector's module, the radio plays what the
 * reflector sends through its own D-STAR receive path (the AMBE vocoder,
 * drivers/call_rx.h's frames) and shows each call as an on-air D-STAR
 * call: the call display, RX history.
 *
 * Receive only: nothing is ever sent to the reflector but DExtra's link,
 * unlink and keep-alive packets (dextra.h); no voice, no header, and the
 * transmitter is never keyed.
 *
 * Nothing of it runs until the HOTSPOT page is first opened (hotspot_open):
 * no task, no socket, no network traffic before. It links only when LINK
 * is pressed on the page; the link stays up when the page closes (calls
 * still show on the main screen), and ends with LINK pressed again, or the
 * radio switching off or restarting (hotspot_off_wait).
 *
 * The reflector ("XRF012"), its module and, optionally, the host to reach
 * it at (a name or an IPv4 address; "": the reflector's line in the
 * card's REFLECT.CSV, refl_list.h, else the old "xrf012.xreflector.net",
 * which no longer resolves) are kept in the settings (hs_ref, hs_mod,
 * hs_host). The link request carries
 * our callsign: SET > My Station's (settings ft8_call).
 *
 * One receiver: LINK is refused while Scout runs (MENU > DIGITAL > SCOUT,
 * scout_run.h), and Scout does not start while LINK is on. */
#ifndef HOTSPOT_H
#define HOTSPOT_H

#include <stdint.h>

#define HOTSPOT_RECENT 3

enum hs_link {
    HS_OFF,             /* LINK off */
    HS_NO_CALL,         /* LINK refused: no My Call, or one D-STAR cannot carry */
    HS_NO_REF,          /* no reflector chosen */
    HS_NO_WIFI,         /* Wi-Fi off or not connected */
    HS_RESOLVING,       /* the reflector's address being found */
    HS_NO_ADDRESS,      /* its name not found; again later */
    HS_LINKING,
    HS_LINKED,
    HS_WAITING,         /* failed (why says so); again in retry_s */
};

struct hs_call {
    char my[9], sfx[5], ur[9], rpt1[9], rpt2[9], msg[21];
    char clock[16];                     /* the local time it began ("12:34:56"), "--" unknown */
    char utc[12];                       /* the same in UTC */
    uint32_t start_ms, dur_ms;          /* dur_ms: while it is on, so far */
    int active;
};

struct hs_status {
    int started;                        /* the task runs (the page was opened) */
    int link_on;                        /* LINK pressed */
    enum hs_link link;
    char ref[12], mod;                  /* DExtra: as saved ("XRF012"); YSF: the room's
                                           own name (10, ysfnet.h); M17 "M17 A"; DMR "TS2".
                                           Was 7: a YSF room showed cut ("REFLEC", seen on
                                           the radio 2026-12-23) */
    char host[40];                      /* the host asked for ("" none) */
    uint8_t host_from;                  /* where it came from: refl_list.h enum refl_from */
    uint8_t refl_read;                  /* REFLECT.CSV read: refl_list.h REFL_READ_* */
    uint16_t refl_n, refl_bad;          /* its reflectors, its bad lines skipped */
    uint32_t ip;                        /* its address, host order; 0 not known */
    const char *why;                    /* the last failure; "" none */
    uint32_t retry_s;                   /* HS_WAITING, HS_NO_ADDRESS: seconds to the next try */
    uint32_t linked_s;                  /* HS_LINKED: for how long */
    int wifi_on;                        /* the Wi-Fi switch (the hotspot never turns it on) */
    uint32_t my_ip;                     /* the radio's address while connected, else 0 */
    int web;                            /* the web server is up: http://my_ip/hotspot */
    int have_last;
    struct hs_call last;                /* the last call heard, or the one now */
    int recent_n;
    struct hs_call recent[HOTSPOT_RECENT];      /* newest first, ended calls */
    uint32_t streams, frames, lost, ignored, polls;
    uint32_t stack_free;                /* bytes of the task's stack never used */
    uint32_t changes;                   /* counts each change: the page redraws */
};

void hotspot_open(void);                /* the page opened: the task, the first time */
void hotspot_link(int on);              /* LINK */
void hotspot_status(struct hs_status *s);       /* any task: a copy */
int hotspot_air_busy(void);             /* any task: 1 a network call on the air (asked, on, ending) */
/* any task: 1 while the hotspot joins RF and its network (RELAY on, or its
 * calls sent on the air): a call heard on RF is then a hotspot user's */
int hotspot_takes_rf(void);
/* switching off, restarting: the unlink sent, the socket closed */
void hotspot_off_wait(uint32_t ms);
/* the page's settings (gui task): 0, or a note why not taken */
const char *hotspot_set_ref(const char *ref);
void hotspot_next_module(void);
const char *hotspot_set_host(const char *host);
/* the console's "hotspot" */
int cmd_hotspot(int argc, char **argv);

#endif
