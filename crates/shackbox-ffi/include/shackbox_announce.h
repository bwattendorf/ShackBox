/* Spoken readout for blind ShackBox operators (shackbox-modes,
 * crates/announce and crates/shackbox-ffi/src/announce_if.rs).
 *
 * The firmware turns what the screen shows into a list of WORD INDEXES, then
 * speaks it one of two ways:
 *   - the user's own voice, from a voice pack on the SD card (one recorded
 *     clip per word; sbx_vpk_* say where each clip lies in the file), or
 *   - Morse, with no pack: sbx_announce_morse turns the index list into a
 *     plain ASCII string for the CW keyer's sidetone.
 *
 * Every word has a stable index (0..sbx_announce_word_count()-1) that is also
 * its clip slot in the pack, and an ASCII label (its Morse text and the clip
 * file-name stem). The vocabulary is append-only, so a pack recorded today
 * keeps working as words are added. ShackBox ships NO audio: the operator
 * records the clips with the PC packer tools/vpk/vpk.py.
 *
 * Integers and pointers only (no float across the interface). The builders
 * are called from the task that drives the UI/modes, never an interrupt.
 * PC-tested; not yet run on a radio. */
#ifndef SHACKBOX_ANNOUNCE_H
#define SHACKBOX_ANNOUNCE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Mode codes for sbx_announce_mode (any other value reads "error"). */
#define SBX_MODE_USB    0
#define SBX_MODE_LSB    1
#define SBX_MODE_CW     2
#define SBX_MODE_AM     3
#define SBX_MODE_FM     4
#define SBX_MODE_WFM    5
#define SBX_MODE_RTTY   6
#define SBX_MODE_DATA   7
#define SBX_MODE_FREEDV 8
#define SBX_MODE_DSTAR  9
#define SBX_MODE_DMR    10
#define SBX_MODE_YSF    11
#define SBX_MODE_NXDN   12
#define SBX_MODE_P25    13
#define SBX_MODE_M17    14

/* Voice-pack header errors, returned negated by sbx_vpk_check / sbx_vpk_clip. */
#define SBX_VPK_E_SHORT        1 /* header buffer shorter than the header */
#define SBX_VPK_E_MAGIC        2 /* not a voice pack */
#define SBX_VPK_E_VERSION      3 /* unknown format version */
#define SBX_VPK_E_WORDCOUNT    4 /* clip count zero or too large */
#define SBX_VPK_E_CRC          5 /* header CRC mismatch */
#define SBX_VPK_E_FILELEN      6 /* header does not fit the file length */

/* --- Readout builders: write word indexes (int32) into out[0..cap).
 * Each returns the count written (clipped to cap), or -1 for NULL/negative
 * cap. --- */

/* A frequency in hertz, read digit by digit (e.g. 14074000 -> 1 4 . 0 7 4
 * MHZ). */
int sbx_announce_freq(uint64_t hz, int32_t *out, int cap);

/* A mode (one of SBX_MODE_*). */
int sbx_announce_mode(int code, int32_t *out, int cap);

/* An S-meter reading: s_unit (clamped 0..9); for a reading over S9,
 * over_db decibels over (0 for none). */
int sbx_announce_smeter(int s_unit, int over_db, int32_t *out, int cap);

/* A battery percentage (clamped 0..100): "battery N percent". */
int sbx_announce_battery(int percent, int32_t *out, int cap);

/* Spell a label (text[0..len)): digits, letters, . + - and spaces become
 * words; other bytes are skipped. For a menu name or a call sign. */
int sbx_announce_spell(const uint8_t *text, int len, int32_t *out, int cap);

/* --- Morse fallback and word labels --- */

/* Render a word-index list (words[0..n), as the builders wrote) as a plain
 * ASCII Morse string into out[0..cap); out-of-range indexes are skipped.
 * Returns the byte count (clipped to cap), or -1 for NULL/negative. The
 * string has no leading/trailing or double spaces. */
int sbx_announce_morse(const int32_t *words, int n, uint8_t *out, int cap);

/* Write word `index`'s ASCII label (its Morse text and clip file-name stem,
 * NOT NUL-terminated) into out[0..cap). Returns the byte count, or -1 for a
 * bad index / NULL / negative cap. */
int sbx_announce_word_label(int index, uint8_t *out, int cap);

/* The vocabulary size = the voice pack's clip-slot count. */
int sbx_announce_word_count(void);

/* --- Voice pack reader (the firmware owns the card and the I/O) ---
 *
 * Read the small fixed header (a few KB is plenty) into a buffer, pass it
 * with the file's total length. The pack's layout is documented in
 * docs/cloud/announce.md and crates/announce/src/pack.rs. */

/* Validate the header. On success fills *out_rate (PCM sample rate, Hz) and
 * *out_words (clip-slot count) and returns 0; on a bad header returns a
 * negative SBX_VPK_E_* code. out_rate/out_words may be NULL. The PCM is
 * 16-bit signed mono at out_rate. */
int sbx_vpk_check(const uint8_t *buf, int len, uint64_t file_len,
                  uint32_t *out_rate, uint16_t *out_words);

/* Where word `index`'s clip lies. Returns 1 and fills *out_off (absolute
 * file offset) and *out_len (bytes) if a clip is present; returns 0 if there
 * is none (fall back to Morse for that word); returns a negative SBX_VPK_E_*
 * code if the header itself is bad. out_off/out_len may be NULL. */
int sbx_vpk_clip(const uint8_t *buf, int len, uint64_t file_len, int index,
                 uint64_t *out_off, uint32_t *out_len);

#ifdef __cplusplus
}
#endif

#endif /* SHACKBOX_ANNOUNCE_H */
