/* The Wi-Fi module kept running and joined from one program to the next:
 * ShackBox to a card app and back (docs/APPS.md), as drivers/usb.c
 * usb_pass_on() does for the PC's port. The module keeps the network by
 * itself (its association, its address, its answers to the access point);
 * what the next program needs is where the host driver's count of messages
 * stands. A program without Wi-Fi touches neither the note nor the pins, so
 * it passes through. */
#ifndef NWP_NOTE_H
#define NWP_NOTE_H

#include <stdint.h>

#define NWP_PWS      (1u << 0)          /* P2: see nwp.c */
#define NWP_NHIB     (1u << 1)
#define NWP_NRESET   (1u << 4)
#define NWP_RUN_PINS (NWP_PWS | NWP_NHIB | NWP_NRESET)

struct nwp_note {
    uint32_t magic;
    uint8_t size, seq;                  /* sizeof; the driver's TxSeqNum */
    uint8_t pool, pad;                  /* the module's free transmit buffers */
    uint16_t min_tx, pad2;              /* ... and how much one holds */
    uint32_t crc;                       /* CRC-32 of everything before it */
};

void nwp_note_put(struct nwp_note *n);  /* magic, size and crc filled in */
/* 1 and @n, if there is a whole note and the module still has its supply
 * and runs; 0 if not. The note is wiped either way. */
int nwp_note_take(struct nwp_note *n);
/* a program that will not use the module (Wi-Fi OFF), or the radio going
 * off: if one was handed on, it is stopped */
void nwp_note_drop(void);

#endif
