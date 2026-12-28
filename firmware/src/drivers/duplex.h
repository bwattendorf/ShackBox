/* FM and DV repeater duplex (duplex.c): SIMPLEX, DUP- or DUP+, the
 * offset for each band, and the Auto Repeater, as the stock IC-705 has
 * them (its manual's DUP, Offset Freq and Auto Repeater; behaviour only,
 * from public knowledge of the radio). The decisions only, no hardware:
 * radio.c tx_poll asks duplex_plan for the transmit frequency at each
 * key-up, retunes the LO there before anything is keyed, and tunes back
 * to the receive frequency after the transmitter is off. Host tests:
 * tests/test_duplex.c; tools/test_tx_paths.py checks radio.c's use.
 *
 * SAFETY: every check before keying (the band plan of the region,
 * tx_guard_may_key, the transmit path) is made on the TRANSMIT frequency
 * duplex_plan gives, never on the receive frequency, so an output inside
 * the band whose input is outside it (147.990 DUP+ 600 kHz = 148.590) is
 * refused. Transmit OFF, the power cap, the SWR trip, the time-out timer
 * and the watchdog are tx_guard's and unchanged.
 *
 * Who honours it (duplex_src_ok): the operator's voice (the mic and
 * Bluetooth PTT, VOX, the console's "tx on", the web page's PTT, voice memory
 * SEND, DTMF send, a D-STAR DV memory or reply). Data and automatic
 * sources (APRS, packet, BBS, FT8 and the other data modes, ARDOP, XARA,
 * PC TX, the hotspot, the sweep, CW) always transmit simplex, on the
 * frequency shown, whatever DUP says. Modes: FM and the digital voice
 * modes (D-STAR, DMR, YSF, P25, M17, NXDN); never SSB, CW, AM, RTTY,
 * FreeDV, WFM.
 *
 * Any task may set (one word each); radio.c reads at key-up. */
#ifndef DUPLEX_H
#define DUPLEX_H

#include <stdint.h>

struct settings;

/* the direction: the transmit frequency is the receive one, below it by
 * the offset, or above it */
enum { DUP_SIMPLEX, DUP_MINUS, DUP_PLUS, DUP_N };
/* "SIMPLEX", "DUP-", "DUP+"; "?" for anything else */
const char *duplex_name(int dir);
/* the direction named @name ("simplex"/"off"/"simp", "-"/"dup-"/"minus",
 * "+"/"dup+"/"plus", any case); -1 none */
int duplex_of_name(const char *name);

/* the bands with repeaters, each its own offset (stock: one per band) */
enum { DUP_BAND_10M, DUP_BAND_6M, DUP_BAND_2M, DUP_BAND_70CM, DUP_BANDS };
/* the band of @hz: 28.0-29.7, 50-54, 144-148, 420-450 MHz (every region's
 * plan lies inside these; tx_guard holds each to its own); -1 none */
int duplex_band(uint32_t hz);
const char *duplex_band_name(int band);       /* "10 m" ...; "?" */
/* the band's default offset, Hz (the US band plan, ARRL): 10 m 100 kHz,
 * 6 m 1 MHz (500 kHz in some areas: set it), 2 m 600 kHz, 70 cm 5 MHz;
 * 0 for no such band */
uint32_t duplex_offset_default(int band);
/* the most an offset may be on @band, Hz (1 kHz the least): 10 m 1.7 MHz,
 * 6 m 4 MHz, 2 m 4 MHz, 70 cm 10 MHz; 0 for no such band. A larger one is
 * refused when set (never clamped), and read from the card as the default */
uint32_t duplex_offset_max(int band);
#define DUP_OFFSET_STEP 1000u           /* offsets are whole kHz */

/* -- the operator's settings (any task; not saved here: the callers keep
 * them in the settings with duplex_store) */
void duplex_set(int dir);               /* DUP_*; anything else SIMPLEX, by hand: on a code plug channel, talk
                                           around: its own shift off, a key-up on its RX frequency (tx_guard.h
                                           tx_guard_cp_around), until duplex_clear, another direction or the
                                           next pick */
void duplex_clear(void);                /* SIMPLEX, nothing chosen by hand (a code plug pick) */
int duplex_by_hand(void);               /* 1: SIMPLEX by duplex_set */
int duplex_get(void);                   /* the DUP setting (not the Auto Repeater's) */
/* @band's offset, Hz: 0 done, -1 refused (no such band, under 1 kHz,
 * not whole kHz, over duplex_offset_max), nothing changed. 0 Hz: back to
 * the default. */
int duplex_set_offset(int band, uint32_t hz);
/* One frequency's own offset, never saved: @off (as duplex_set_offset's) on
 * the frequency @hz shown and no other, over the band's there, until another
 * one, an offset set for that band, a restart or an app (each starts the
 * radio's program again). REV takes it along to the input and back. 0 Hz:
 * none. 0 done, -1 refused, nothing changed. */
int duplex_once(uint32_t hz, uint32_t off);
uint32_t duplex_offset(int band);       /* the band's, its default unless set; 0 no such band */
/* Auto Repeater: DUP_AUTO_DEFAULT (ON on the US plan, OFF on every
 * other), DUP_AUTO_OFF or DUP_AUTO_ON */
enum { DUP_AUTO_DEFAULT, DUP_AUTO_OFF, DUP_AUTO_ON };
void duplex_set_auto(int how);
int duplex_auto_setting(void);
/* the Auto Repeater on now (the setting, the default by the region) */
int duplex_auto_on(void);

/* -- the Auto Repeater's table (the US band plan, ARRL): an FM frequency
 * inside a repeater output range gets that range's direction, the band's
 * offset. Each range is [lo, hi): its upper edge belongs to the next one,
 * so 147.000 MHz is DUP+, 146.99999 DUP-.
 *   2 m   145.100-145.500 DUP-, 146.000-146.400 DUP+, 146.600-147.000 DUP-,
 *         147.000-147.400 DUP+
 *   70 cm 442.000-445.000 DUP+, 447.000-450.000 DUP-
 * Only on the US plan (tx_guard_region TXG_REGION_US): for every other
 * region it has no ranges yet (DUP_SIMPLEX everywhere). */
struct duplex_range {
    uint32_t lo, hi;                    /* Hz, [lo, hi) */
    int8_t dir;                         /* DUP_MINUS or DUP_PLUS */
};
extern const struct duplex_range duplex_auto_us[];
extern const int duplex_n_auto_us;
/* the table's direction at @hz for @region (tx_guard.h TXG_REGION_*);
 * DUP_SIMPLEX outside its ranges */
int duplex_auto_dir(uint32_t hz, int region);

/* the modes duplex applies to: FM and the digital voice modes (radio.h) */
int duplex_mode_ok(int mode);
/* the sources that honour it (tx_guard.h TXG_SRC_*): the operator's voice
 * and DTMF; every data or automatic source transmits simplex */
int duplex_src_ok(int src);

/* The direction in force for the receiver shown at @hz in @mode: none
 * outside FM/DV or the repeater bands; DUP- or DUP+ if the DUP setting
 * says so; else, with the Auto Repeater on and in FM, the table's; else
 * SIMPLEX. *@from_auto (may be 0): 1 when the table gave it. */
int duplex_dir_at(int mode, uint32_t hz, int *from_auto);

/* A code plug channel's own shift (tx_guard.h tx_guard_cp_at): on a
 * channel, duplex_dir_at and duplex_offset_at give the channel's, in any
 * mode, and never the band's or the Auto Repeater's. The operator's own
 * offsets above never change from a pick. DUP- or DUP+ by hand on a channel
 * with another shift: tx_guard refuses the key-up. */
/* the offset a key-up from @hz uses: the channel's there, else the band's */
uint32_t duplex_offset_at(uint32_t hz);

/* -- a key-up's frequencies (radio.c tx_poll) */
struct duplex_tx {
    uint32_t tx_hz;                     /* where it transmits: checked by tx_guard there */
    uint32_t rx_hz;                     /* where the receiver is, to go back to at unkey */
    uint32_t offset;                    /* Hz, 0 simplex */
    int dir;                            /* DUP_*: DUP_SIMPLEX, nothing retuned */
    int from_auto;                      /* the Auto Repeater's table gave dir */
    int ok;                             /* 0: the offset cannot be applied (no transmit) */
};
/* For a key-up by @src in @mode, the display at @shown, the receiver at
 * @rx_hz (RIT): simplex (tx_hz @shown, dir DUP_SIMPLEX) unless @src and
 * @mode honour duplex and duplex_dir_at says DUP- or DUP+; then tx_hz is
 * @shown -/+ duplex_offset_at(@shown), and ok 0 if that would wrap. Always fills
 * *@t. */
void duplex_plan(int src, int mode, uint32_t shown, uint32_t rx_hz, struct duplex_tx *t);

/* REV, the input checked: where to tune to listen on the repeater's input
 * from its output @hz in @mode, and the direction that then transmits on
 * the output (DUP- at 146.940 -> 146.340 DUP+). 0 and *@to, *@dir set;
 * -1 not in duplex there (nothing to swap), it would leave the band, or on a
 * code plug channel (tuning leaves it: XFC held listens there). */
int duplex_reverse(int mode, uint32_t hz, uint32_t *to, int *dir);
/* REV's direction set with the tuning to @to: SIMPLEX when @dir is what
 * @to has of itself (the Auto Repeater, a code plug channel), so REV twice
 * leaves nothing set. The caller tunes in the same critical section: the
 * two are saved together (app/main.c put_dials, duplex_store_dir), so a
 * restart or an app started on the input shifts the same way */
void duplex_set_reverse(int mode, uint32_t to, int dir);

/* -- the settings (rtos/settings.h bytes 876..885; docs/SETTINGS_MAP.md):
 * a byte that is not exactly one of these reads as SIMPLEX / the Auto
 * Repeater's default, so an older file (0) or another branch's byte
 * there never turns duplex on; an offset outside its band's range (0
 * included) reads as the band's default */
#define DUP_SAVED_MINUS    0xD1
#define DUP_SAVED_PLUS     0xD2
#define DUP_AUTO_SAVED_OFF 0xA0
#define DUP_AUTO_SAVED_ON  0xA1
void duplex_load(const struct settings *s);
void duplex_store(struct settings *s);
/* the direction alone: its byte now, and into @s */
uint8_t duplex_dir_saved(void);
void duplex_load_dir(uint8_t saved);     /* and back: the direction alone */
void duplex_store_dir(struct settings *s);

/* -- the console's "dup" (ui_cmd.c; set from the USB console only, which
 * it checks before calling this): @argc words after "dup":
 *   (none)                      DUP_CMD_SHOW, nothing changed
 *   simplex|off|-|+|minus|plus  the direction (duplex_of_name)
 *   offset 10m|6m|2m|70cm KHZ   that band's offset; 0 the default, else
 *                               1..duplex_offset_max in whole kHz
 *   auto on|off|default         the Auto Repeater
 * DUP_CMD_SET: changed in RAM (the caller saves: duplex_store);
 * DUP_CMD_USAGE: not words it knows; DUP_CMD_REFUSED: a number or band
 * refused. USAGE and REFUSED change nothing. Never keys or touches
 * Transmit; REV (it tunes) is the caller's, through duplex_reverse. */
enum { DUP_CMD_SHOW, DUP_CMD_SET, DUP_CMD_USAGE, DUP_CMD_REFUSED };
int duplex_cmd(int argc, char **argv);

/* the power-on state (SIMPLEX, the defaults); also the tests' fresh start */
void duplex_init(void);

#endif
