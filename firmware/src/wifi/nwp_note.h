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

/* The radio going off (app_switch_off, ShackBox's and every card app's,
 * once nothing else runs): the module off for sure, whatever came of the
 * Wi-Fi task's own stop, and no note left. As nwp.c's nwp_power(0), stock's
 * [0x2024EEC8], without the driver: NHIB and NRESET low, the SPI pins let
 * go, NWP_OFF_WAIT_MS (busy: no scheduler by then), the supply off. The task gets 3 s to stop
 * it and can be held up longer (a connection being made), and the pins
 * keep their levels in deep standby: a module left running there stays on
 * the network, from the battery, for as long as the radio is off (#243).
 * 1: it was still powered. */
#define NWP_OFF_WAIT_MS 200
#define NWP_SPI_PINS    (0xFu << 4)     /* P4_4..7: WI_SCK, WI_SS, WI_MOSI, WI_MISO (nwp.c) */
int nwp_off_now(void);

#endif
