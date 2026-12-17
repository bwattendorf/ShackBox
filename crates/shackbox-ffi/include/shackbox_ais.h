/* AIS (ITU-R M.1371) receive for ShackBox (shackbox-modes, crates/ais
 * and crates/shackbox-ffi/src/ais_if.rs).
 *
 * Push FM discriminator samples (signed 16-bit, any scale, either
 * polarity, 24000 to 192000 Hz) from 161.975 MHz (channel A) or
 * 162.025 MHz (B). GMSK 9600 bit/s bursts are decoded at four fixed bit
 * timings side by side (NRZI, HDLC, CRC-16); message types 1, 2, 3, 5,
 * 18 and 24 are decoded into fields, others give their type and MMSI.
 * Positions are in 1/10000 of a minute (divide by 600000 for degrees);
 * no floats. NMEA !AIVDM sentences can be had for a chart program.
 *
 * NEEDS A WIDE DISCRIMINATOR (a 25 kHz channel): Open705's narrow FM path
 * does not give that yet; DSP work first. One receiver hears one channel.
 * Tested on synthetic samples and published NMEA sentences only; never on
 * a radio or real air signals. RECEIVE ONLY (ships' channels; amateurs
 * never transmit here). Listening rules differ by country.
 * Integers and pointers only; one task. */
#ifndef SHACKBOX_AIS_H
#define SHACKBOX_AIS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sbx_ais_msg {
    int32_t type, repeat;
    uint32_t mmsi;
    int32_t status;         /* types 1-3: navigational status, 15 = none */
    int32_t rot;            /* raw rate of turn, -128 = not available */
    int32_t has_pos;        /* lon/lat valid */
    int32_t lon, lat;       /* 1/10000 minute, east and north positive */
    int32_t sog;            /* 1/10 knot, 1023 = not available */
    int32_t cog;            /* 1/10 degree, 3600 = not available */
    int32_t heading;        /* degrees, 511 = not available */
    int32_t second;         /* UTC second, 60 = not available */
    int32_t accuracy;
    int32_t part;           /* type 24: 0 = A (name), 1 = B */
    uint32_t imo;
    int32_t ship_type;
    int32_t to_bow, to_stern, to_port, to_starboard;   /* metres */
    int32_t draught;        /* 1/10 m */
    int32_t eta_month, eta_day, eta_hour, eta_minute;
    char callsign[8];
    char name[21];
    char destination[21];
};

struct sbx_ais_counts {
    uint32_t frames;        /* bursts with a good CRC */
    uint32_t short_frames;  /* good bursts too short for their type */
    uint32_t dropped;       /* messages lost to a full queue (8) */
};

int  sbx_ais_init(int rate_hz);   /* 0, or -1 if refused */
void sbx_ais_reset(void);
void sbx_ais_push(const int16_t *x, int n);
int  sbx_ais_waiting(void);
/* 1 if a message was read; nmea (may be NULL) gets its !AIVDM line(s). */
int  sbx_ais_read(struct sbx_ais_msg *out, char *nmea, int nmea_cap, int channel, int seq);
void sbx_ais_counts(struct sbx_ais_counts *out);

#ifdef __cplusplus
}
#endif

#endif
