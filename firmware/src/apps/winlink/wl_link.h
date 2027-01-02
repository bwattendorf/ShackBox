/* A modem under the WINLINK page (wl_ui.c, wl_run.c): the one small set
 * of calls through which Winlink's session reaches a gateway over the air.
 * ARDOP is the first (wl_link_ardop.c); another modem offers the same.
 * Wi-Fi to the CMS is not one of these: it stays beside them, in wl_run.c
 * (tcp_stream.h), with its own login (sbx_wlcms_*).
 *
 * How the session and a modem live together: IN ONE APP. A card app has
 * all the RAM it gets for itself and nothing of another app's runs beside
 * it, so the mail session (wl_run.c and the page) is linked into the
 * modem's app, as WINLINK.BIN links ARDOP's files: pages.mk names the
 * page's files, the modem's files and the one wl_link_*.c that gives
 * wl_modem. Bytes pass in that app's RAM, in the modem's own rings; there
 * is no hand-over from app to app and nothing is kept on the card for it.
 * A modem too big to share an app with the session cannot carry mail.
 *
 * Who calls what: the GUI task (wl_ui.c) opens, closes, connects and
 * disconnects; the remote task (wl_run.c) does the rest. connect() is
 * called from the operator's CONNECT alone (tools/test_tx_paths.py), and
 * the modem's own locks and limits hold behind it. Nothing in this file
 * or in wl_run.c transmits. */
#ifndef WL_LINK_H
#define WL_LINK_H

#include <stdint.h>

enum {
    WL_LINK_WAIT,                       /* connecting, or not asked yet */
    WL_LINK_UP,                         /* connected: bytes both ways */
    WL_LINK_ENDED,                      /* over for good: why() says why */
};

struct wl_link {
    const char *name;                   /* "ARDOP": on the page and in its lines */

    /* ---- the GUI task */
    int (*open)(void);                  /* this way chosen: the modem made, receiving. Keys nothing. 0, -1 no room */
    void (*close)(void);                /* a session ended in order, then the modem gone */
    int (*connect)(const char *gw);     /* CONNECT, the operator's touch: 0 calling @gw, else a refusal, nothing asked */
    const char *(*refused)(int why);    /* connect()'s refusal, in the page's language */
    void (*disconnect)(void);           /* ended in order: the far station told, the ID sent */
    void (*setup)(char *out, int size); /* what it is set to, short ("500 Hz") */

    /* ---- the GUI task, a modem that listens before it calls (else 0) */
    const char *(*waiting)(void);       /* it holds its call, listening: what to show, in the page's language; 0 it does not */
    int (*may_anyway)(void);            /* 1: CALL ANYWAY may be offered: held, and it was not pressed yet */
    int (*anyway)(void);                /* CALL ANYWAY, the operator's touch: this call goes, clear or not. 0, else as connect() */

    /* ---- the remote task */
    int (*attach)(void);                /* the byte stream taken: 0, -1 no room */
    void (*detach)(void);               /* and given back (what is unsent goes with it) */
    int (*read)(uint8_t *out, int cap); /* received bytes, in order, none lost */
    int (*write)(const uint8_t *d, int n);      /* how many it took: 0 unless WL_LINK_UP */
    int (*state)(int *idle);            /* WL_LINK_*; *@idle 1: nothing written waits or is unacknowledged.
                                           What was received before the end can still be read after WL_LINK_ENDED */
    int (*speed)(void);                 /* bits a second on the air now, 0 not known */
    void (*why)(char *out, int size);   /* ended, or never came up: why, in plain words (English, as the lines) */
};

extern const struct wl_link wl_modem;   /* this app's one modem */

#endif
