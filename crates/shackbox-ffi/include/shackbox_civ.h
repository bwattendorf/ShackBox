/* Icom CI-V for ShackBox (shackbox-modes, crates/civ and
 * crates/shackbox-ffi/src/civ_if.rs): answers a PC program (CHIRP-style
 * memory programming, wfview-style and WSJT-X-style rig control) on a
 * CI-V port, from callbacks into the radio.
 *
 * Frames: FE FE <to> <from> <cmd> [sub] [data] FD; OK FB, NG FA; FC is
 * the collision (jammer) code. Answered: 03/04 read frequency/mode,
 * 05/06 set them, 07 VFO A/B/A=B/exchange, 0F split read/set, 19 00 ID, 1C 00 TX/RX status (READ ONLY), 25/26
 * selected/unselected VFO frequency and mode, 1A 06 data mode, 14 0A RF
 * POWER (writes go to set_rf_power, which MUST clamp to Max transmit
 * power like the knob), 15 02 S-meter, 1A 00 memory read/write/clear.
 * Everything else is NG. Always refused (NG, no callback called): PTT
 * (1C 00 xx), tuner (1C 01 xx), CW send (17), voice send (28), VOX
 * (16 46 xx), TX power setting (24 00 xx), user TX band edges (1E 03),
 * every setting write (1A 05 ...), DV data send (22 00), the undocumented
 * 24 xx, and stock's whole undocumented service block 1A D0..EF (factory
 * reset with no password, service mode, calibration writes) whatever data
 * follows. Nothing here can
 * key the radio or change the transmit switch, power cap or band limits.
 * PC-tested only; never tried with a real program or radio.
 * Integers and pointers only; one task. */
#ifndef SHACKBOX_CIV_H
#define SHACKBOX_CIV_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_CIV_IC705_ADDR 0xA4

/* Mode codes. */
#define SBX_CIV_LSB   0x00
#define SBX_CIV_USB   0x01
#define SBX_CIV_AM    0x02
#define SBX_CIV_CW    0x03
#define SBX_CIV_RTTY  0x04
#define SBX_CIV_FM    0x05
#define SBX_CIV_WFM   0x06
#define SBX_CIV_CWR   0x07
#define SBX_CIV_RTTYR 0x08
#define SBX_CIV_DV    0x17

struct sbx_civ_mem {
    uint16_t group;        /* 0..99 (100: call channels) */
    uint16_t channel;
    uint32_t freq_hz;
    uint8_t  mode;         /* SBX_CIV_* */
    uint8_t  filter;       /* 1..3 */
    uint8_t  data;         /* 0/1 */
    uint8_t  select;       /* split/select byte as received (never 0xFF) */
    uint8_t  tones[15];    /* record bytes 14-28 as received: duplex/tone,
                              DSQL, rtone[3], tsql[3], dtcs[3], DV CSQL,
                              offset[3]; keep to write back unchanged */
    uint8_t  ur[8], r1[8], r2[8];  /* ASCII, space padded */
    uint8_t  name[16];     /* printable ASCII, space padded */
};

/* Any callback may be NULL (its commands are then answered NG). */
struct sbx_civ_ops {
    void *ctx;
    uint32_t (*get_freq)(void *ctx, int vfo);              /* vfo 0 selected, 1 unselected; 0 = unknown */
    int (*set_freq)(void *ctx, int vfo, uint32_t hz);       /* 1 done, 0 refused */
    int (*get_mode)(void *ctx, int vfo, int *mode, int *data, int *filter); /* 1 done */
    int (*set_mode)(void *ctx, int vfo, int mode, int data /* -1 keep */, int filter /* 0 default */);
    int (*transmitting)(void *ctx);                         /* 1 TX, 0 RX */
    int (*get_rf_power)(void *ctx);                         /* 0..255 */
    int (*set_rf_power)(void *ctx, int level);              /* clamp to the cap! 1 done */
    int (*get_smeter)(void *ctx);                           /* 0..255 */
    int (*mem_read)(void *ctx, int group, int ch, struct sbx_civ_mem *out); /* 1 found, 0 blank, -1 none */
    int (*mem_write)(void *ctx, const struct sbx_civ_mem *m);               /* 1 done */
    int (*mem_clear)(void *ctx, int group, int ch);                         /* 1 done */
    int (*vfo_op)(void *ctx, int op);       /* 0 VFO A, 1 VFO B, 2 A=B, 3 exchange; 1 done */
    int (*get_split)(void *ctx);            /* 1 on, 0 off, -1 unknown */
    int (*set_split)(void *ctx, int on);    /* 1 done */
};

struct sbx_civ_counts {
    uint32_t frames;       /* frames addressed to us */
    uint32_t ok;           /* answered with data or OK */
    uint32_t unsupported;  /* NG: not handled or malformed */
    uint32_t refused;      /* NG: on the refused list */
    uint32_t failed;       /* NG: a callback said no */
    uint32_t ignored;      /* not for us, broadcast, or our own echo */
    uint32_t collisions;   /* jammer codes seen */
    uint32_t junk;         /* malformed frames dropped */
    uint32_t dropped;      /* replies lost: output queue (512 B) full */
};

int  sbx_civ_init(int addr);                      /* 0x01..0xDF; 0, or -1 */
void sbx_civ_set_ops(const struct sbx_civ_ops *ops); /* copied; NULL removes */
void sbx_civ_push(const uint8_t *x, int n);       /* bytes received */
int  sbx_civ_read(uint8_t *out, int cap);         /* bytes to send */
int  sbx_civ_transceive_freq(uint32_t hz);        /* queue a 00 frame; 0, or -1 */
int  sbx_civ_transceive_mode(int mode, int filter); /* queue a 01 frame; 0, or -1 */
void sbx_civ_counts(struct sbx_civ_counts *out);
/* 0 if command @cmd with payload @p (sub command and data, @n bytes) may
 * be carried out or sent; else the refused-list rule's number from 1
 * (crates/civ/src/guard.rs RULES). For tools and other CI-V code. */
int  sbx_civ_forbidden(int cmd, const uint8_t *p, int n);

#ifdef __cplusplus
}
#endif

#endif
