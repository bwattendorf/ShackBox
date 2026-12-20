/* The serial ports' bulk IN packets (drivers/usb.c): how long the next one
 * is. A transfer ends with a packet shorter than the pipe's maximum; one
 * whose bytes fill whole packets (64, 128, 192 ...) needs a zero-length
 * packet after them, or the PC waits for more: the console's answer to
 * "netterm" (192 bytes) stayed in the PC's driver until the next line was
 * typed (found on the radio 2026-12-20). Kept apart for its host test
 * (tests/test_usb_pkt.c). */
#ifndef USB_PKT_H
#define USB_PKT_H

/* @queued: bytes waiting; @zlp_due: the last packet sent was a full one;
 * @maxp: the pipe's packet size. Returns the next packet's length (0: a
 * zero-length packet, which ends the transfer), or -1: nothing to send. */
static inline int usb_next_in_len(unsigned queued, int zlp_due, int maxp)
{
    if (queued)
        return queued < (unsigned)maxp ? (int)queued : maxp;
    return zlp_due ? 0 : -1;
}

#endif
