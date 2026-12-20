/* The Bluetooth module's frames without the hardware (bt_frames.c): the
 * receive side's unescaping and the frame log's text with the
 * addresses masked.
 *
 * The module (Hosiden HRM1016, its own firmware) talks in frames
 * FE F1 cmd data.. FD, data bytes FA..FF sent as FF, byte & 0x0F.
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

#endif
