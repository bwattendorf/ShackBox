/* IL2P for ShackBox (shackbox-modes, crates/il2p and
 * crates/shackbox-ffi/src/il2p_if.rs).
 *
 * IL2P (Improved Layer 2 Protocol, KK4HEJ) sends an AX.25 frame as a sync
 * word, a compact 13-byte header with 2 Reed-Solomon parity bytes, the
 * payload in blocks of up to 239 bytes with 16 parity bytes each (8 bad
 * bytes repaired per block), and optionally a Hamming-coded CRC. No flags,
 * no bit stuffing, no NRZI: a plain AX.25 receiver cannot read it (use
 * FX.25 for that). Written from the IL2P specification draft v0.6 (2024)
 * and checked byte for byte against its three example packets.
 *
 * On air: a preamble of alternating bits (e.g. 0x55 bytes), then the bytes
 * from sbx_il2p_encode, MSB first, 1 = mark (1200 Hz) on AFSK, with NO
 * NRZI and NO bit stuffing: the APRS modulator's send() cannot send this;
 * sbx_il2p_tx_* below (2026-12-21) can: aprs::afsk_line's modulator,
 * library only.
 *
 * Receive: feed line bits (1 = mark / positive) to sbx_il2p_rx_bit, or the
 * NRZI-decoded bits the AX.25 AFSK demodulator gives to
 * sbx_il2p_rx_nrzi_bit (the same bits can go to the AX.25 or FX.25
 * receiver as well). Packets upside down are found too.
 *
 * The trailing CRC must be on at both ends or off at both. Without it a
 * wrong frame is possible but rare (a false sync in noise whose header
 * passes its 2-byte check and says "no payload"); with it, every frame
 * given has a matching CRC.
 *
 * Tested on a PC only (the specification's examples, own encoder,
 * synthetic AFSK; the transmit calls read back by this receiver through
 * the APRS demodulator); never against another IL2P station or TNC.
 * Nothing here keys a transmitter: a firmware hook must ask through
 * tx_guard and stays locked until the bench check (a second IL2P TNC). Integers and pointers only; one task. */
#ifndef SHACKBOX_IL2P_H
#define SHACKBOX_IL2P_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Largest sbx_il2p_encode output: sync, header, 1023 payload bytes in 5
 * blocks, CRC. */
#define SBX_IL2P_OUT_MAX 1125
/* Longest frame (no FCS) the receiver gives. */
#define SBX_IL2P_FRAME_MAX 1039

struct sbx_il2p_event {
    uint8_t kind;       /* 1 frame, 2 packet with a good header failed */
    uint8_t type1;      /* 1 translated header, 0 frame carried whole */
    uint8_t inverted;   /* 1 the packet came upside down */
    uint8_t reserved;
    uint16_t corrected; /* bytes repaired */
    uint16_t len;       /* frame bytes without FCS (kind 1) */
};

struct sbx_il2p_counts {
    uint32_t syncs;           /* sync words found (some false, in noise) */
    uint32_t bad_headers;     /* syncs whose header failed */
    uint32_t frames;
    uint32_t corrected_bytes;
    uint32_t bad_payloads;    /* a payload block beyond repair */
    uint32_t bad_crcs;        /* trailing CRC did not match */
};

/* Encode frame (len bytes: addresses, control, PID, info; no FCS) into
 * out; crc non-zero adds the trailing CRC. Returns the bytes written, or
 * -1 bad arguments, -2 too long (over 1023 payload bytes), -3 too short
 * (< 15 bytes), -4 out_size too small. */
int sbx_il2p_encode(const uint8_t *frame, int len, int crc,
                    uint8_t *out, int out_size);

/* Start (or restart) the receiver. trailing_crc: non-zero to expect the
 * CRC. sync_errors: sync bits allowed wrong, 0..3; below 0 for the
 * default (1, the specification's recommendation). */
void sbx_il2p_rx_init(int trailing_crc, int sync_errors);

/* One line bit (0 or 1). Returns 0, or the event's kind with the details
 * in *ev (ev may be NULL). */
int sbx_il2p_rx_bit(int bit, struct sbx_il2p_event *ev);

/* One NRZI-decoded bit (1 = no tone change), as the AFSK demodulator
 * gives. Same return as sbx_il2p_rx_bit. */
int sbx_il2p_rx_nrzi_bit(int bit, struct sbx_il2p_event *ev);

/* Copy the last frame (kind 1; len from the event) into buf. Returns the
 * bytes copied. Read it before feeding more bits. */
int sbx_il2p_rx_frame(uint8_t *buf, int len, int size);

/* Receive counts since sbx_il2p_rx_init. */
void sbx_il2p_counts(struct sbx_il2p_counts *c);

/* -- transmit, library only: Bell 202 AFSK (MSB first, 1 = mark, no
 * NRZI, 0x55 bytes around) as frequency samples at 24 kHz, Q15 of 4000
 * Hz. Memory is the caller's (sbx_il2p_tx_bytes(), 8-byte aligned, ~1.4
 * KB; the init passes that much through the caller's stack once). */
uint32_t sbx_il2p_tx_bytes(void);
/* dev_hz 500..3500, pre/post 0x55 bytes 1..240. 1 built, 0 refused. */
int  sbx_il2p_tx_init(void *mem, uint32_t bytes, int dev_hz, int pre, int post);
/* encode and queue: the packet's bytes, or -1..-4 as sbx_il2p_encode,
 * -5 busy or bad handle */
int  sbx_il2p_tx_send(void *h, const uint8_t *frame, int len, int crc);
int  sbx_il2p_tx_read(void *h, int16_t *out, int n);
int  sbx_il2p_tx_busy(void *h);
void sbx_il2p_tx_abort(void *h);

#ifdef __cplusplus
}
#endif

#endif
