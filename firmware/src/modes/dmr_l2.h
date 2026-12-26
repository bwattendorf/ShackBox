/*
 * Copyright (C) 2026 Junqiang Shi, VA3BPF / BG8AM
 *
 * Redistribution and use in source and binary forms, with or without modification, are permitted provided that the
 * following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following
 *    disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the
 *    following disclaimer in the documentation and/or other materials provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote
 *    products derived from this software without specific prior written permission.
 *
 * 4. Use of this source code or binary releases for commercial purposes is strictly forbidden without the written
 *    permission of the copyright holder. This includes, without limitation, incorporation in a commercial product or
 *    incorporation into a product or project which allows commercial use.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDER AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
 * INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

// DMR layer 2 receive (ETSI TS 102 361-1): a burst's fields and their FEC, our own implementation from the standard.
// No OS, no hardware; also built on the PC (dmr_soft/c). A burst is its 264 bits, 33 bytes, the first on the air the
// MSB of the first byte (as MMDVM and the hotspot test files keep them).
#ifndef DMR_L2_H
#define DMR_L2_H

#include <stdbool.h>
#include <stdint.h>

#define DMR_BURST_BYTES 33
#define DMR_AMBE_BYTES  9

// The SYNC patterns (Table 9.2); voice and data are each other's symbol-wise complement
enum {
    DMR_SYNC_NONE = 0,
    DMR_SYNC_BS_VOICE, DMR_SYNC_BS_DATA,
    DMR_SYNC_MS_VOICE, DMR_SYNC_MS_DATA,
    DMR_SYNC_TS1_VOICE, DMR_SYNC_TS1_DATA, // TDMA direct mode
    DMR_SYNC_TS2_VOICE, DMR_SYNC_TS2_DATA,
    DMR_SYNC_KINDS
};
extern const uint64_t dmr_sync_word[DMR_SYNC_KINDS]; // 48 bits ([0] unused)
#define DMR_SYNC_IS_VOICE(k) (((k) != DMR_SYNC_NONE) && ((k) & 1))
#define DMR_SYNC_IS_DATA(k)  (((k) != DMR_SYNC_NONE) && !((k) & 1))
#define DMR_SYNC_IS_BS(k)    (((k) == DMR_SYNC_BS_VOICE) || ((k) == DMR_SYNC_BS_DATA))

// Data Type (Table 9.22)
enum {
    DMR_DT_PI_HEADER = 0, DMR_DT_VOICE_LC_HEADER = 1, DMR_DT_TERMINATOR_LC = 2, DMR_DT_CSBK = 3,
    DMR_DT_MBC_HEADER = 4, DMR_DT_MBC_CONT = 5, DMR_DT_DATA_HEADER = 6, DMR_DT_RATE_12 = 7, DMR_DT_RATE_34 = 8,
    DMR_DT_IDLE = 9, DMR_DT_RATE_1 = 10, DMR_DT_USBD = 11
};

// LCSS (9.3.3)
enum { DMR_LCSS_SINGLE = 0, DMR_LCSS_FIRST = 1, DMR_LCSS_LAST = 2, DMR_LCSS_CONT = 3 };

// the burst's middle 48 bits (bits 108 - 155)
uint64_t dmr_burst_middle(const uint8_t b[DMR_BURST_BYTES]);
// the nearest SYNC pattern within max_errors bits of w (DMR_SYNC_NONE: none)
int dmr_sync_kind(uint64_t w, int max_errors);

// Slot Type (9.1.3, Golay (20,8)): colour code and data type; false: more errors than it corrects (3)
bool dmr_slot_type(const uint8_t b[DMR_BURST_BYTES], uint8_t *cc, uint8_t *data_type);
// EMB (9.1.2, QR (16,7,6)): colour code, PI, LCSS; false: more errors than it corrects (2)
bool dmr_emb(const uint8_t b[DMR_BURST_BYTES], uint8_t *cc, uint8_t *pi, uint8_t *lcss);
// the 32 embedded signalling bits of a voice burst B - F, 4 bytes
void dmr_embedded(const uint8_t b[DMR_BURST_BYTES], uint8_t out[4]);
// a voice burst's 3 AMBE+2 frames (72 bits each, as on the air: what our vocoder decodes)
void dmr_voice_frames(const uint8_t b[DMR_BURST_BYTES], uint8_t out[3][DMR_AMBE_BYTES]);

// BPTC (196,96) (B.1.1) of a data burst: the 96 information bits, 12 bytes; false: not corrected (a row or column with
// more errors than its Hamming code corrects, after a few rounds)
bool dmr_bptc196(const uint8_t b[DMR_BURST_BYTES], uint8_t out[12]);
// Full LC of a voice LC header or a terminator (12 bytes after the BPTC): its RS (12,9) parity with the data type's
// CRC mask (B.3.12) checked (one wrong byte corrected); false: not a valid LC
#define DMR_MASK_VOICE_LC_HEADER 0x969696
#define DMR_MASK_TERMINATOR_LC   0x999999
bool dmr_full_lc_check(uint8_t lc[12], uint32_t mask);

// TACT (9.1.4, Hamming (7,4)) of a CACH (its 24 bits as sent): AT, TC (the TDMA channel of the burst that follows: 0
// timeslot 1), LCSS; false: two or more errors seen
bool dmr_tact(uint32_t cach, uint8_t *at, uint8_t *tc, uint8_t *lcss);

// The embedded LC (7.1.3, B.2.1): the fragments of bursts B - E (LCSS first, continuation, continuation, last) gathered;
// dmr_emb_lc_add() true once the 4th is in and the LC (9 bytes) decodes with its checksum
typedef struct {
    uint8_t bits[16]; // the transmit matrix, 128 bits as received
    int n;            // fragments in so far (-1: waiting for a first)
} dmr_emb_lc;
void dmr_emb_lc_reset(dmr_emb_lc *e);
bool dmr_emb_lc_add(dmr_emb_lc *e, uint8_t lcss, const uint8_t frag[4], uint8_t lc[9]);

// A Full LC's fields (ETSI TS 102 361-2 7.1.1: group voice FLCO 0, unit to unit 3)
#define DMR_FLCO_GROUP 0
#define DMR_FLCO_UNIT  3
typedef struct {
    uint8_t flco, fid, options;
    uint32_t dst, src;
} dmr_lc_t;
void dmr_lc_parse(const uint8_t lc[9], dmr_lc_t *out);
// [IC-705] What a Full LC says of its call's voice: 1 encrypted (the privacy bit of the service options, TS 102 361-2 7.2.1), 0 clear,
// -1 nothing: not a voice call's LC (a talker alias, a position), or one with the Protect Flag (9.3.10), not to be trusted
#define DMR_OPT_PRIVACY 0x40
#define DMR_LC_PROTECT  0x80 // its first byte
int dmr_lc_privacy(const uint8_t lc[9]);
// [IC-705] The 128 bits last gathered in e (its 4th fragment just in, dmr_emb_lc_add() false: too many errors) are
// those of lc all the same: 20 of them wrong at most, and at most 1 of the 16 that hold the service options' upper bits
// (the privacy bit would change 4 or more of those)
bool dmr_emb_lc_like(const dmr_emb_lc *e, const uint8_t lc[9]);

// [IC-705] A superframe's fragments (bursts B - E: k 0 - 3) compared with those of a known LC as they come, before the
// LC is whole. One bit says encrypted, and it changes others with it (Hamming, column parity, checksum); in row 1, whose
// other bits are the feature set's and the options', always the same 4, whoever talks to whom
typedef struct {
    int8_t last;  // the fragment added last; -1 none of this superframe
    uint8_t n;    // fragments of this superframe
    uint8_t all;  // bits that differ from the LC's
    uint8_t s, sn; // of the sn bits the privacy bit would change: those that differ
    uint8_t row1; // of its 4 in row 1
} dmr_emb_cmp;
void dmr_emb_cmp_reset(dmr_emb_cmp *c);
void dmr_emb_cmp_add(dmr_emb_cmp *c, const uint8_t lc[9], int k, const uint8_t frag[4]);
// so far they are those of the same LC (IDs and all) with the other privacy bit
bool dmr_emb_cmp_priv(const dmr_emb_cmp *c);
// all four are in, and they are the LC's, more errors than its code corrects or not: 20 of the 128 bits at most and 1
// of the 4, or 8 and 2 of the 4 (the same talker's with the other bit: 12, all 4 of them)
bool dmr_emb_cmp_same(const dmr_emb_cmp *c);
// they clearly are not the LC's: 8 bits after one fragment, 10 after two, 12 after three, 14 after four
bool dmr_emb_cmp_other(const dmr_emb_cmp *c);


/* ---- transmit: a burst's fields encoded (the same layout) ---- */

// a Full LC's 9 bytes: FLCO (group voice 0, unit to unit 3), FID 0, service options, destination, source
void dmr_lc_make(uint8_t lc[9], uint8_t flco, uint8_t options, uint32_t dst, uint32_t src);
// the Full LC of a voice LC header or a terminator: its RS (12,9) parity, the data type's CRC mask applied
void dmr_full_lc_make(const uint8_t lc[9], uint32_t mask, uint8_t out[12]);
// A CSBK's or a data header's 10 bytes with their CRC-CCITT (B.3.8, crc.h CRC16_DMR; big endian, the data type's
// mask applied: B.3.12), checked
#define DMR_MASK_CSBK        0xA5A5
#define DMR_MASK_DATA_HEADER 0xCCCC
// The Unit to Unit Voice Service Request, a CSBK (ETSI TS 102 361-2 7.1.2.2, table 7.5b): a station asks whether the
// one it wants is there before it calls it (the standard's "presence check"). LB 1, PF 0, CSBKO 000100, FID 0, service
// options, 8 bits 0, target 24, source 24. d: the 12 information bytes of a CSBK burst, their CRC checked here.
bool dmr_csbk_uu_v_req(const uint8_t d[12], uint32_t *dst, uint32_t *src);
void dmr_crc_ccitt_make(const uint8_t d[10], uint16_t mask, uint8_t out[12]);
bool dmr_crc_ccitt_check(const uint8_t d[12], uint16_t mask);
// The message CRC-32 (B.3.9) of a packet's user data and pad octets; sent after them least significant octet first
uint32_t dmr_crc32(const uint8_t *d, int n);
// a data burst: the 12 information bytes through the BPTC (196,96), the Slot Type, the middle the SYNC of kind
void dmr_burst_data(uint8_t b[DMR_BURST_BYTES], const uint8_t info[12], uint8_t cc, uint8_t data_type, int sync);
// a voice burst: its 3 AMBE+2 frames, the middle the voice SYNC of kind (A) ...
void dmr_burst_voice_sync(uint8_t b[DMR_BURST_BYTES], const uint8_t ambe[3][DMR_AMBE_BYTES], int sync);
// ... or the EMB and 32 embedded signalling bits (B - F)
void dmr_burst_voice_emb(uint8_t b[DMR_BURST_BYTES], const uint8_t ambe[3][DMR_AMBE_BYTES], uint8_t cc, uint8_t pi,
                         uint8_t lcss, const uint8_t frag[4]);
// an LC for the embedded signalling: the 4 fragments of bursts B - E (B.2.1, with its 5-bit checksum)
void dmr_emb_lc_make(const uint8_t lc[9], uint8_t frags[4][4]);

#endif
