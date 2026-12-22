/* Antenna rotator control for ShackBox (shackbox-modes, crates/rotator and
 * crates/shackbox-ffi/src/rotator_if.rs). Builds the command bytes for a
 * Yaesu GS-232A/B or a SPID ROT2PROG controller, parses a controller's
 * position reply, and runs an az/el tracker that turns a satellite az/el
 * track or a station bearing into the next position to command, applying
 * soft limits, the 360/450 overlap rule, and a deadband so a jittery
 * az/el source does not make the rotator chase noise.
 *
 * All angles are centidegrees (hundredths of a degree): azimuth
 * 0..=45000 (0..450 deg), elevation 0..=18000 (0..180 deg). Nothing here
 * does any I/O; the firmware owns the serial port. PC-tested only: nothing
 * has been tried against a real controller. Integers and pointers only;
 * one task (the tracker keeps a single global state). */
#ifndef SHACKBOX_ROTATOR_H
#define SHACKBOX_ROTATOR_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Yaesu GS-232A / GS-232B ------------------------------------------ */

/* Fixed-command codes for sbx_rot_gs232_cmd. */
#define SBX_ROT_GS232_STOP       0  /* S  - stop all */
#define SBX_ROT_GS232_STOP_AZ    1  /* A  - stop azimuth */
#define SBX_ROT_GS232_STOP_EL    2  /* E  - stop elevation */
#define SBX_ROT_GS232_CW         3  /* R  - azimuth clockwise */
#define SBX_ROT_GS232_CCW        4  /* L  - azimuth counter-clockwise */
#define SBX_ROT_GS232_UP         5  /* U  - elevation up */
#define SBX_ROT_GS232_DOWN       6  /* D  - elevation down */
#define SBX_ROT_GS232_READ_AZ    7  /* C  - ask azimuth */
#define SBX_ROT_GS232_READ_EL    8  /* B  - ask elevation */
#define SBX_ROT_GS232_READ_AZEL  9  /* C2 - ask azimuth and elevation */
#define SBX_ROT_GS232_RANGE_360 10  /* P36 - 360 degree range (GS-232B) */
#define SBX_ROT_GS232_RANGE_450 11  /* P45 - 450 degree range (GS-232B) */

/* Build "Waaa eee" (turn to az and el). Length written, or -1 if out is
 * too small. Azimuth/elevation are rounded to whole degrees and clamped. */
int sbx_rot_gs232_set(int32_t az_cdeg, int32_t el_cdeg, uint8_t *out, int cap);
/* Build "Maaa" (turn to azimuth). Length, or -1. */
int sbx_rot_gs232_set_az(int32_t az_cdeg, uint8_t *out, int cap);
/* Build "Xn" azimuth speed, n 1..=4 (clamped). Length, or -1. */
int sbx_rot_gs232_speed(int n, uint8_t *out, int cap);
/* Build one fixed command (a SBX_ROT_GS232_* code). Length, or -1. */
int sbx_rot_gs232_cmd(int code, uint8_t *out, int cap);
/* Parse a GS-232A ("+0aaa" / "+0aaa+0eee") or GS-232B
 * ("AZ=aaa EL=eee") reply. Bit 0 set and *az_cdeg written when azimuth is
 * present; bit 1 set and *el_cdeg written when elevation is present; 0 if
 * nothing parsed. Either pointer may be NULL. */
int sbx_rot_gs232_parse(const uint8_t *reply, int len, int32_t *az_cdeg, int32_t *el_cdeg);

/* ---- SPID ROT2PROG ----------------------------------------------------- */

/* res: 0 = standard frame (0.1 deg, four digits per axis plus the ph/pv
 * resolution bytes, pulses per degree; 0 takes the usual 10); non-zero =
 * high-resolution frame (0.01 deg, five digits per axis). */
#define SBX_ROT_SPID_STD 0
#define SBX_ROT_SPID_HI  1

/* Build a SET frame. Length (13), or -1 on a small buffer or a target that
 * will not fit the field. */
int sbx_rot_spid_set(int32_t az_cdeg, int32_t el_cdeg, int res, int ph, int pv, uint8_t *out, int cap);
/* Build a STOP frame (same for either resolution). Length (13), or -1. */
int sbx_rot_spid_stop(uint8_t *out, int cap);
/* Build a STATUS frame (0x1F for std, 0x6F for hi). Length (13), or -1. */
int sbx_rot_spid_status(int res, uint8_t *out, int cap);
/* Parse a 12-byte position reply (resolution told from the start byte).
 * Returns 1 and writes az_cdeg and el_cdeg on success, 0 on a bad frame.
 * Either pointer may be NULL. */
int sbx_rot_spid_parse(const uint8_t *frame, int len, int32_t *az_cdeg, int32_t *el_cdeg);

/* ---- Tracker ----------------------------------------------------------- */

/* Set the soft limits (centidegrees) and the deadband, and forget the last
 * command. A limit < 0 takes the default (az 0..45000, el 0..18000);
 * deadband_cdeg < 0 takes 20 (0.2 deg). */
void sbx_rot_track_init(int32_t az_min_cdeg, int32_t az_max_cdeg,
                        int32_t el_min_cdeg, int32_t el_max_cdeg, int32_t deadband_cdeg);
/* Forget the last command (call at the start of a new pass). */
void sbx_rot_track_reset(void);
/* Feed one bearing (compass azimuth, reduced to 0..360) and elevation.
 *   1  a new command is due: az_out and el_out hold the resolved target
 *   0  inside the deadband: send nothing
 *  -1  elevation below the minimum (target has set, or is below the horizon)
 *  -2  elevation above the maximum
 *  -3  no azimuth within the limits reaches the bearing
 * Either output pointer may be NULL. */
int sbx_rot_track_step(int32_t bearing_cdeg, int32_t el_cdeg, int32_t *az_out, int32_t *el_out);
/* The last commanded position: returns 1 and writes az_cdeg and el_cdeg,
 * or 0 if none. */
int sbx_rot_track_last(int32_t *az_cdeg, int32_t *el_cdeg);

#ifdef __cplusplus
}
#endif

#endif
