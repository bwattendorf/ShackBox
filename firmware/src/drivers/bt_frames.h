/* The Bluetooth module's frames without the hardware (bt_frames.c): the
 * receive side's unescaping, the frame log's text with the addresses
 * masked, and what a search and a pairing bring (bt.c drives them).
 *
 * The module (Hosiden HRM1016, its own firmware) talks in frames
 * FE F1 cmd data.. FD, data bytes FA..FF sent as FF, byte & 0x0F. What
 * the search and pairing frames hold was read from how stock firmware
 * builds and takes them (docs/ic705/BT_FRAMES.md); not yet seen on the
 * radio:
 *
 *   to it   02 m              search, m 0 (stock: headsets) or 1 (stock:
 *                             data devices); stock waits 20 s
 *           04                stop the search
 *           05 addr(6) cls(3) pair with a device found
 *           06 r [pin..]      the answer to its 06: r 0 yes, 1 no; the
 *                             PIN's digits only when its 06's type was 0
 *   from it 02 addr(6) cls(3) name(<=16)   a device found
 *           03 s              the search ended
 *           05 s x addr(6) cls(3) ..       a pairing's end
 *           06 addr(6) t [up to 6]         asks: t 0 a PIN, else a
 *                                          passkey / yes-no (its digits)
 *
 * A device's address is private: it is shown on the screen, but never
 * written to the log or a file whole: bt_addr_text(.., 1) and
 * bt_frame_text() leave only its last 2 bytes. */
#ifndef BT_FRAMES_H
#define BT_FRAMES_H

#include <stdint.h>

/* ---- the receive side: bytes into frames */
#define BT_FRAME_MAX 80
struct bt_rx {
    int n;                      /* bytes in f; -1 outside a frame */
    int escaped;                /* the last byte was FF */
    int stray;                  /* bytes outside a frame */
    uint8_t f[BT_FRAME_MAX];    /* address (F1: the module), command, data */
};
void bt_rx_init(struct bt_rx *r);
/* @c taken: a whole frame's length in r->f (2 or more), else 0 */
int bt_rx_byte(struct bt_rx *r, uint8_t c);

/* ---- addresses and the log */
/* "00:11:22:33:44:55", or with @masked "xx:xx:xx:xx:44:55"; 17 bytes and
 * its 0 (@size at least 18) */
void bt_addr_text(char *out, int size, const uint8_t addr[6], int masked);
/* The frame's data in hex (" 01 02 .."), each address in it masked to its
 * last 2 bytes (" xx xx xx xx 44 55"): where the command has one (@in:
 * from the module, else to it), and anywhere one of @known (@nknown
 * addresses) is. Cut at @size, always ended. */
void bt_frame_text(char *out, int size, int in, uint8_t cmd, const uint8_t *data, int n,
                   const uint8_t *const *known, int nknown);

/* A command from the module that ShackBox takes or has seen from it on
 * the radio (00 01 02 03 05 06 07 08 0C 0E 0F 12 15 16 17 18 1A 1B 1E 1F
 * 20 21): 1. 0 for the rest, 82 (a data device's data) among them: those
 * are logged in full whether "bt log" is on or not. */
int bt_cmd_known(uint8_t cmd);

/* A "16" or "17" (a link made, a link lost), its data @data (the address
 * first): 1 if it is the headset's, 0 if another paired device's: a phone
 * or computer that comes or goes says nothing of the headset. @other:
 * the paired devices that are no headset, @nother addresses. Too short for
 * an address, or an address not among them: the headset's, as before. */
int bt_link_headset(const uint8_t *data, int n, const uint8_t *const *other, int nother);

/* ---- a search */
#define BT_FOUND_MAX 10         /* stock keeps 10 too */
#define BT_NAME_MAX 16          /* the module sends 16 at most */
struct bt_found {
    uint8_t addr[6];
    uint8_t cls[3];             /* class of device, as it came (24 04 04: a headset) */
    uint8_t modes;              /* the searches that found it: bit m for "02 m" */
    char name[BT_NAME_MAX + 1]; /* printable only, '?' for any other byte */
};
struct bt_found_list {
    uint8_t n;                  /* devices in dev */
    uint8_t dropped;            /* found when it was full */
    uint16_t frames;            /* 02 frames taken, repeats too */
    struct bt_found dev[BT_FOUND_MAX];
};
/* A "02" frame's data: 1 and *@f, or 0 if it is too short for one */
int bt_found_parse(const uint8_t *data, int n, int mode, struct bt_found *f);
/* @f into @l: a device already there (its address) updated (its name if
 * this one has one, the search's bit); else added at the end. Its index,
 * or -1 when full (dropped counted). */
int bt_found_add(struct bt_found_list *l, const struct bt_found *f);

/* the kind of device, from its class (the Bluetooth SIG's major and minor
 * device classes) */
enum bt_kind {
    BT_KIND_OTHER, BT_KIND_KEYBOARD, BT_KIND_MOUSE, BT_KIND_HID, BT_KIND_HEADSET,
    BT_KIND_AUDIO, BT_KIND_PHONE, BT_KIND_COMPUTER, BT_KINDS
};
enum bt_kind bt_kind_of(const uint8_t cls[3]);
const char *bt_kind_name(enum bt_kind k);      /* English, for the console and the log */
/* "bt found"'s line for @f, entry @num (from 1): number, address masked,
 * class, kind, the searches that found it, name */
void bt_found_text(char *out, int size, int num, const struct bt_found *f);

/* ---- a pairing */
/* What its "06" asks: a PIN (type 0) or to confirm a passkey */
struct bt_ask {
    uint8_t addr[6];
    uint8_t type;
    uint8_t n;                  /* bytes in raw */
    uint8_t raw[6];
    char digits[13];            /* raw as digits if they are ASCII digits, else hex */
};
int bt_ask_parse(const uint8_t *data, int n, struct bt_ask *a);
/* the answer's data for "06" into @out (17 bytes at most): yes with
 * @pin's digits when the question was a PIN, or no. Its length. */
int bt_answer(uint8_t *out, int yes, const struct bt_ask *a, const char *pin);

/* ---- a connect, as stock 1.41 builds it (0x20016b90, its request
 * 0x20015c40(p, auto, addr)) */
/* "07 p addr auto" into @out: 8 bytes. Stock's p: 4 for a paired entry of
 * kind 4, 2 for kind 2, else 0, 1 or 2 from two more bytes of the entry
 * (which, unknown); its auto: 1 from its start-up's connects (ours to the
 * headset: 07 00 addr 01 [HW]), 3 from the other caller (its menu's
 * connect [inferred]). The meaning of either: a guess. */
int bt_connect_data(uint8_t *out, int p, const uint8_t addr[6], int autob);
/* "08 00 pp addr" into @out: 8 bytes; pp from the entry's kind as stock
 * (0x2000f9a0): 3 for kind 4, 1 for kind 2, else 0 */
int bt_disconnect_data(uint8_t *out, int kind, const uint8_t addr[6]);
/* How long to wait, ms, after a connect's answer before the next connect
 * to the headset, @tries connects sent since start-up or the last link
 * (0: none yet, at once). A connect to an absent headset is answered
 * 07 01 20 after ~5.1 s; the waits make that one about every 6, 12, 30,
 * 60, 120 s, then every 5 min (it was every 6 s for ever). A link (07 00,
 * 16, 17, the headset's PTT) starts again from 0. */
int bt_connect_gap_ms(int tries);
/* Connects to the headset after the module's start, and again after a
 * link was lost: this many, then none (VA3BPF, Open705 #68: paging an
 * absent headset fills the 2.4 GHz band beside the Wi-Fi antenna; stock
 * tries 3). The first connect after a lost link waits BT_LOST_WAIT_MS. */
#define BT_CONNECT_TRIES 1
#define BT_LOST_WAIT_MS  2000
/* 1 if a connect to the paired headset, not connected, is due now: @tries
 * connects sent since start-up or the last link, @lost the link was lost
 * (not a start-up), @since_ms since the last connect's answer or the loss.
 * Never once BT_CONNECT_TRIES were sent, however long since. */
int bt_connect_due(int tries, int lost, uint32_t since_ms);

#endif
