/* A USB serial port (CDC-ACM) on the IC-705's USB socket, polled.
 *
 * usb_init() once, then usb_poll() often (every millisecond or so): it
 * follows the cable, answers the host and moves the data. Nothing here
 * uses interrupts or DMA. */
#ifndef USB_H
#define USB_H

#include <stdint.h>

enum usb_state {
    USB_NO_CABLE,       /* P3_9 high: no cable; the hub is off */
    USB_HUB,            /* the hub has power; waiting for it to power USB0 */
    USB_ATTACHED,       /* VBUS0 on, D+ pulled up; the host is setting us up */
    USB_CONFIGURED,     /* configured; no terminal program has the port open */
    USB_OPEN,           /* a terminal program has the port open (DTR) */
};

struct usb_stats {
    uint32_t rx, tx;            /* bytes received, sent */
    uint32_t resets, setups;    /* bus resets, control requests */
    uint8_t address;
    uint16_t timeouts;          /* control data stages the host did not finish */
    uint16_t late;              /* packets from the PC fetched on a later turn: their buffer was not ready in time */
    uint32_t civ_rx, civ_tx;    /* the CI-V port's bytes received, sent */
    uint32_t audio_packets;     /* USB audio: packets with samples given to the PC */
    uint32_t audio_bytes;       /* ... their bytes */
    uint32_t audio_starts;      /* times the PC opened the stream */
    uint8_t kept;               /* 1: usb_init() went on with the last program's connection */
};

void usb_init(void);
void usb_poll(void);
enum usb_state usb_state(void);
const char *usb_state_name(enum usb_state s);
const struct usb_stats *usb_stats(void);

/* Bytes from the host; returns how many were copied (0: none waiting). */
int usb_read(uint8_t *buf, int max);
/* Queue bytes for the host; returns how many fitted. Dropped while the port
 * is not configured. */
int usb_write(const void *buf, int n);
void usb_puts(const char *s);
void usb_flush(uint32_t ms);             /* until the queue has gone, at most @ms */
void usb_stop(void);                    /* detach, hub off, USB0 stopped */

/* The connection from one program to the next (an app started, an app
 * over), so that the PC does not see the cable pulled. usb_pass_on()
 * instead of usb_stop(), last thing: the hub, D+ and the pipes stay on and
 * a note is left in RAM. Nobody serves the port until the next program's
 * usb_init(): USB0 answers the PC "not now" (NAK) by itself. That
 * usb_init() takes the note, once, and goes on if the hardware is just as
 * the note says and the PC sees the ports the program wants; if not, it
 * detaches and starts afresh, as always. Not set up by a PC: usb_stop().
 * 1: passed on. */
int usb_pass_on(void);
/* usb_init() for BOOT.BIN on the way from one program to the next: goes on
 * with whatever ports the PC sees, only to pass them on */
void usb_init_between(void);

/* The CI-V port (docs/CIV.md): a second serial port next to the console,
 * for PC programs that speak Icom's CI-V. Asked for (1) or not (0, the
 * power-on state, and BOOT.BIN's) before usb_init(): the host sees the
 * layout usb_init() starts with, so a change means usb_stop(), this,
 * usb_init(). The console is the same either way. */
void usb_civ_enable(int on);
int usb_civ_on(void);                   /* 1: running with the port */
int usb_civ_ready(void);                /* 1: and the host has set it up */
int usb_civ_dtr(void);                  /* 1: and a program has it open with DTR raised (most do) */
/* its bytes from the PC; 0: none waiting */
int usb_civ_read(uint8_t *buf, int max);
/* @n bytes to the PC, all (n) or none (0): no room, or not set up. DTR and
 * RTS on it are only noted: they key nothing. */
int usb_civ_write(const void *buf, int n);

/* USB audio (docs/USB_AUDIO.md): the receive audio to the PC as a USB
 * sound card's input, next to the console (and the CI-V port). Asked for
 * (1) or not (0, the power-on state, and BOOT.BIN's) before usb_init(),
 * like the CI-V port. While the PC streams, usb_poll() calls @pull each
 * time the isochronous endpoint has room for a packet: it puts at most
 * @max bytes in @pkt (16-bit samples) and returns how many, 0 for none;
 * it must not wait. Only to the PC: nothing is ever taken from it. */
void usb_audio_enable(int on, int (*pull)(uint8_t *pkt, int max));
int usb_audio_on(void);                 /* 1: running with the audio function */
int usb_audio_streaming(void);          /* 1: and the PC has the stream open */

#endif
