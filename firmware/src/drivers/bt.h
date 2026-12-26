/* The Bluetooth module (bt.c). */
#ifndef BT_H
#define BT_H

#include <stdint.h>
#include "bt_frames.h"

/* a device paired with the module (its 0C answers) */
#define BT_DEVS 8
struct bt_dev {
    uint8_t addr[6];
    uint8_t cls[3];             /* its class: 24 04 04 a headset (audio, major class 4) */
    uint8_t kind;               /* its 0C's third byte (stock: 2, 4 have meanings; a keyboard 1 [HW]) */
    char name[24];
};
#define BT_IS_HEADSET(d) (((d)->cls[1] & 0x1F) == 0x04)

struct bt_state {
    int on;                     /* powered, its UART on */
    int booted;                 /* it sent its start message (15) */
    int paired;                 /* entries in its paired list (0C answers) */
    uint8_t addr[6];            /* the one it connects: bt_prefer's if paired, else the first headset */
    struct bt_dev dev[BT_DEVS]; /* the paired list, as it came */
    int link_events;            /* 16 / 17 frames: connections it made or lost */
    uint8_t link[16];           /* the last of them, its data */
    int link_n;
    int other;                  /* frames not for us (a data device's CI-V) */
    int unknown;                /* frames new to us (bt_cmd_known), logged in full */
    int data_frames;            /* 82 frames: a data device's data */
    int stray;                  /* bytes outside a frame */
    int overruns;
    volatile unsigned rx_irqs, rx_bytes;    /* the receive interrupt's runs, bytes it took */
    int restarts;               /* times it switched itself off and was started again */
    int connected;              /* the headset is connected (as far as its frames tell) */
    int audio;                  /* the audio link (SCO) is up */
    int link_auto;              /* open the audio link when audio is wanted (console "bt link") */
    volatile int ptt;           /* the headset's PTT button held (1E frames) */
    volatile uint32_t links;    /* counts each connect (its 07 or 16, or a first 1E): bt_ptt */
    int volume;                 /* the headset's volume level (21 frames), not used yet */
    int log_frames;             /* log every frame in and out ("BT >", "BT <"): console "bt log" */
    int scanning;               /* a search runs: its "02 m" byte m, + 1 */
    int scans;                  /* searches ended (a page sees a new list) */
    int scan_end;               /* how the last ended: its 03's byte, BT_SCAN_* below */
    int pairing;                /* a pairing runs (bt_pair) */
    int pairs;                  /* pairings ended */
    int pair_end;               /* how the last ended: its 05's first byte (0: paired
                                 * [inferred]), or BT_PAIR_* below */
    int pair_b1;                /* its 05's second byte */
    int asking;                 /* its 06 came: an answer wanted (bt_pair_answer) */
    struct bt_ask ask;          /* what it asks: a PIN (type 0) or a passkey's yes */
    int held;                   /* a console connect: the headset's connects wait (bt_connect_to) */
    int conns;                  /* console connects and disconnects sent */
    int conn_answer;            /* the last one's answer, its first byte; -1 none */
};
#define BT_PAIR_NO_ANSWER (-1)  /* no 05 in time */
#define BT_PAIR_STOPPED (-2)    /* stopped (bt_pair_stop) */
#define BT_SCAN_TIMED_OUT (-1)  /* our time ran out: we sent 04 */
#define BT_SCAN_STOPPED (-2)    /* stopped (bt_scan_stop) */
#define BT_SCAN_NO_ROOM (-3)    /* no room in the heap for the list */

extern struct bt_state bt;
/* the headset to connect (SET > Bluetooth Set; settings bt_addr), all 0:
 * the first headset paired. Read at each start; a change takes effect at
 * the next bt_start(). */
extern uint8_t bt_prefer[6];
extern volatile uint8_t radio_sub2_bt;      /* sub-CPU register 2's BT bits */
extern volatile uint8_t radio_sub2_sent;    /* what radio.c last wrote there */

void bt_init(void);             /* the BT task (once, from APP.BIN) */
void bt_start(void);            /* power it (again) and start it: it reconnects */
void bt_stop(void);             /* tell it, then power it off */
void bt_off_wait(uint32_t ms);   /* for the radio's power-off: the module told and off, @ms at most */
void bt_send(uint8_t cmd, const uint8_t *data, int n);     /* a frame FE F1 cmd data FD */
int bt_request(const uint8_t *cmd_data, int n);     /* the same from another task */
int bt_ptt(void);               /* a headset's PTT is pressed */

/* A search: the module told to search (02 m) for @secs (5..60) each, for
 * each m in @modes' bits (bit 0: "02 00", stock's headset search; bit 1:
 * "02 01", its data device search), what it finds (02 frames) kept in a
 * list from the heap, every device: no class left out. 0 asked; -1 off,
 * not started, or a search already asked. */
#define BT_SCAN_SECS 20         /* stock's */
#define BT_SCAN_MODES 3         /* both */
int bt_scan(int secs, int modes);
void bt_scan_stop(void);
/* The list: entry @i copied to *@f, 1; 0 if there is none */
int bt_found_get(int i, struct bt_found *f);
int bt_found_count(int *dropped);       /* devices in it; *@dropped not kept (full) */
void bt_found_forget(void);             /* its memory back (the page closed) */

/* Pairing with the list's entry @i: "05 addr class" as stock sends it;
 * the module may ask (06) for a PIN or to confirm a passkey (bt.asking,
 * bt.ask), answered with bt_pair_answer (yes with the PIN's digits if a
 * PIN was asked, or no); it ends with its 05. Then the paired list is
 * read again. 0 asked; -1 off, or a search or pairing already runs. */
int bt_pair(int i);
void bt_pair_answer(int yes, const char *pin);
void bt_pair_stop(void);

/* A connect asked from the console, for research: "07 p addr auto" (see
 * bt_connect_data) to any address, the answer logged; meanwhile, and
 * until bt_disconnect_from or the next start, the headset is not
 * connected and every frame from the module is logged (masked).
 * bt_disconnect_from: "08 00 pp addr", pp from the paired entry's @kind.
 * 0 asked; -1 off, or a search, pairing or connect runs. */
int bt_connect_to(const uint8_t addr[6], int p, int autob);
int bt_disconnect_from(const uint8_t addr[6], int kind);

#endif
