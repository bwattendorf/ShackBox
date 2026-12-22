/* Cross-mode reframing for the ShackBox built-in hotspot (shackbox-modes,
 * crates/crossmode and crates/shackbox-ffi/src/crossmode_if.rs).
 *
 * The hotspot bridges the radio on one digital-voice mode to a network on
 * another. When both modes use the SAME vocoder, the voice frames are the
 * same bits, so a bridge only moves each voice frame out of one mode's
 * frame structure and into the other's and carries the call / talkgroup /
 * room across: "reframing". A pair whose vocoders differ would need
 * transcoding (decode to audio, re-encode), which this does NOT do; open
 * refuses those pairs.
 *
 * It works on CANONICAL vocoder frames: the de-interleaved channel bits a
 * mode's own receiver/encoder gives (AMBE+2 half-rate 9 bytes, IMBE and
 * full-rate AMBE 18 bytes, Codec 2 3200 8 bytes). Undoing each mode's
 * on-air interleave, FEC and scrambling is that mode's job; reframing
 * never touches the vocoder bits, so a frame comes out byte-identical.
 *
 * Which pairs reframe and which need transcoding, with the reasons:
 * docs/cloud/hotspot-xmode.md. NOTHING transmits. Integers and pointers
 * only; one task (a single reframer). */
#ifndef SHACKBOX_CROSSMODE_H
#define SHACKBOX_CROSSMODE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* modes (sbx_xmode_* mode arguments) */
enum sbx_xmode_mode {
    SBX_XMODE_DMR    = 0,
    SBX_XMODE_YSF_DN = 1,
    SBX_XMODE_YSF_VW = 2,
    SBX_XMODE_NXDN   = 3,
    SBX_XMODE_DPMR   = 4,
    SBX_XMODE_P25P1  = 5,
    SBX_XMODE_DSTAR  = 6,
    SBX_XMODE_M17    = 7
};

/* vocoders (sbx_xmode_codec result) */
enum sbx_xmode_codec {
    SBX_XCODEC_AMBE2PLUS_HALF = 0, /* DMR, YSF DN, NXDN, dPMR (9 bytes) */
    SBX_XCODEC_AMBE_FULL      = 1, /* YSF VW (18 bytes); NOT IMBE */
    SBX_XCODEC_IMBE           = 2, /* P25 Phase 1 (18 bytes) */
    SBX_XCODEC_DSTAR_AMBE     = 3, /* D-STAR (9 bytes); not AMBE+2 */
    SBX_XCODEC_CODEC2_3200    = 4  /* M17 (8 bytes) */
};

/* sbx_xmode_relationship result */
#define SBX_XMODE_REFRAME   0  /* same vocoder: reframe only */
#define SBX_XMODE_TRANSCODE 1  /* different vocoders: needs transcoding */

/* Call / talkgroup / room for one voice stream. A call is present when its
 * *_call_len is > 0; an ID when its has_*_id is non-zero. Layout matches
 * crossmode_if.rs's #[repr(C)] struct exactly. */
struct sbx_xmode_meta {
    uint32_t src_id;        /* source radio / unit ID */
    uint32_t dst_id;        /* destination talkgroup / group ID */
    int32_t  has_src_id;
    int32_t  has_dst_id;
    int32_t  group;         /* a group (talkgroup / room) call */
    uint8_t  src_call[10];  /* source callsign (ASCII, space padded) */
    int32_t  src_call_len;
    uint8_t  dst_call[10];  /* destination callsign / room */
    int32_t  dst_call_len;
};

/* What a mapping could not carry across: each non-zero flag is a field the
 * caller must fill from a callsign<->ID lookup (IDS.BIN / RadioID). */
struct sbx_xmode_loss {
    int32_t need_src_call;
    int32_t need_dst_call;
    int32_t need_src_id;
    int32_t need_dst_id;
    int32_t src_id_truncated;
    int32_t dst_id_truncated;
};

/* Reframe-only (0) or needs-transcode (1); -1 for an unknown mode. */
int sbx_xmode_relationship(int src, int dst);
/* A mode's vocoder (enum sbx_xmode_codec), or -1. */
int sbx_xmode_codec(int mode);
/* Bytes in one channel frame of a vocoder, or -1. */
int sbx_xmode_frame_len(int codec);
/* Voice frames to group into one on-air frame of a mode, or -1. */
int sbx_xmode_frames_per_group(int mode);

/* Open (or re-open) the reframer: 0 ok, -1 unknown mode, -2 the pair needs
 * transcoding (not opened). */
int sbx_xmode_open(int src, int dst);
/* Close it. */
void sbx_xmode_close(void);

/* Push one source voice frame of n channel bytes: 0 ok, -1 no reframer,
 * -2 wrong byte count for the source vocoder. */
int sbx_xmode_push(const uint8_t *bytes, int n);
/* If a whole destination group is ready, write its frames' channel bytes
 * (concatenated) into out (cap bytes) and return the frame count; 0 if not
 * enough waiting; -1 no reframer or out too small. */
int sbx_xmode_take_group(uint8_t *out, int cap);
/* Write every waiting frame (a short final group) into out; returns the
 * frame count; -1 no reframer or out too small. */
int sbx_xmode_flush(uint8_t *out, int cap);
/* Frames waiting, or -1 if no reframer. */
int sbx_xmode_pending(void);
/* Frames dropped because the FIFO filled, or -1. */
int sbx_xmode_dropped(void);

/* Map a source stream's metadata to the open reframer's destination mode
 * and keep it: 0 ok, -1 no reframer. */
int sbx_xmode_push_meta(const struct sbx_xmode_meta *m);
/* Read back the mapped destination metadata: 0 ok, -1 no reframer. */
int sbx_xmode_meta(struct sbx_xmode_meta *out);
/* Read back what the mapping could not carry across: 0 ok, -1 no reframer. */
int sbx_xmode_loss(struct sbx_xmode_loss *out);

#ifdef __cplusplus
}
#endif

#endif
