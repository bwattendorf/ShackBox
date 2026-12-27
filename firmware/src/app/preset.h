/* One-tap presets (preset.c): what MENU > DIGITAL > PRESETS does with a
 * preset of shackbox-modes' list (shackbox_presets.h, the card's
 * \SHACKBOX\CONFIG\PRESETS.TXT or the shipped defaults). No LVGL here, so
 * the host test (tests/test_preset.c) runs it.
 *
 * A preset only tunes: frequency, mode and filter, through struct
 * preset_radio (radio_request and the FILTER's radio_want_filter on the
 * radio), then names the page to open. There is no way here to reach the
 * transmit switch, the power cap, the PTT or RF POWER: struct sbx_preset
 * has no field for them and struct preset_radio no call
 * (tools/test_tx_paths.py checks these files name nothing that
 * transmits). The mode settings a preset may carry (FT8 offset, keyer
 * speed and pitch, APRS path, duplex, tone, DCS) are shown, not set. */
#ifndef PRESET_H
#define PRESET_H

#include <stdint.h>
#include "menu_nav.h"
#include "shackbox_presets.h"

/* the radio as a preset may use it: tuning only */
struct preset_radio {
    int (*can_tune)(uint32_t hz);       /* radio_can_tune */
    int (*mode_ok)(int mode, uint32_t hz);      /* radio_mode_ok */
    void (*request)(uint32_t hz, int mode);     /* radio_request */
    int (*filter_count)(int mode);      /* radio_filter_count */
    void (*filter)(int f);              /* 0 the widest: radio_want_filter, after the mode */
};

enum {
    PRESET_TUNED,
    PRESET_OUT_OF_RANGE,                /* outside what the receiver covers (sbx_preset_check) */
    PRESET_CANNOT_TUNE,                 /* the radio cannot take it in that mode */
    PRESET_NO_SUCH,                     /* no preset there */
};

/* the receiver's range, for sbx_preset_check: pairs {lo, hi} in Hz */
#define PRESET_RX_LIMITS 2
extern const uint32_t preset_rx_limits[PRESET_RX_LIMITS * 2];

/* The library's list lives in memory lent from the heap (page_mem, about
 * 3 KB: sbx_preset_work_size()) while MENU > DIGITAL > PRESETS is open, not
 * in a static. preset_open takes it and makes the list empty: the work
 * given to the calls below and to sbx_preset_*_in, or 0 if the heap has
 * not the room (the page says HEAP_NO_ROOM; every call with 0 is refused);
 * preset_close gives it back (0: nothing), the list gone with it. */
void *preset_open(void);
void preset_close(void *work);

/* preset @i of the list in @work tuned: PRESET_*. Checked first against
 * the receiver's range and the radio's own tuning rule; refused, nothing
 * is asked of the radio. The filter (FIL1..3: the widest first) is set
 * only if the mode has it. */
int preset_tune(void *work, int i, const struct preset_radio *r);
/* PRESETS.TXT's @n bytes at @s as the list in @work, a line at a time
 * (its length, the CR of a CR LF left on it; the library numbers the
 * lines from 1 for those it refuses); the list as it was before is gone */
void preset_load(void *work, const char *s, int n);
/* the page preset @p opens (P_NONE: the radio's screen), and the DIGITAL
 * tile page it is on (0 if none) into *@digi */
enum page preset_page(const struct sbx_preset *p, int *digi);
/* the row after the name: "14.062.00  CW  FIL2  > POTA" */
void preset_row(const struct sbx_preset *p, char *out, int size);
/* what the preset carries that is shown and not set ("20 WPM, pitch 600
 * Hz"), "" if nothing */
void preset_extras(const struct sbx_preset *p, char *out, int size);
/* a refused line's reason (SBX_PRESET_E_*), short */
const char *preset_error_text(int code);
/* the mode's name ("USB", "FM") */
const char *preset_mode_name(int mode);
/* the page's name on a row ("FT8", "POTA"); "?" for an unknown code */
const char *preset_page_name(int page);

/* ---- the editor (preset.c): pure helpers; MENU > DIGITAL > PRESETS'
 * page (preset_ui.c) does the screen. A preset is edited as a struct
 * sbx_preset, committed with the library's sbx_preset_set_in (its own
 * rules), and the whole list written to the card as one file. None of
 * this reaches the radio, a setting, the transmit switch, the power cap,
 * the PTT or RF POWER: struct sbx_preset has no such field and nothing
 * here drives the radio (tools/test_tx_paths.py). */

/* The whole \SHACKBOX\CONFIG\PRESETS.TXT: the header line, then one line
 * per preset, each ended by a newline. @out gets at most @cap bytes and a
 * final NUL; the length without the NUL, or -1 (a preset will not write,
 * or it would not fit @cap). */
int preset_file_text(void *work, char *out, int cap);

/* Step a field to the next (@dir >= 0) or the previous (@dir < 0) value,
 * wrapping; a value out of range comes back the first. */
int preset_mode_step(int mode, int dir);        /* 0 .. 14 */
int preset_page_step(int page, int dir);         /* 0 .. 15 */
int preset_filter_step(int filter, int dir);     /* 1 .. 3 */

/* The repeater shift list (duplex_hz): how many, the @i-th value (index 0
 * is none, 0 Hz), its text ("none", "-600 kHz", "+5.000 MHz") and the
 * index @hz is at (0 when it is none or not in the list). */
int     preset_shift_count(void);
int32_t preset_shift_hz(int i);
void    preset_shift_text(int32_t hz, char *out, int size);
int     preset_shift_index(int32_t hz);

/* The CTCSS tone list (tone_dhz, 0.1 Hz): how many, the @i-th (index 0 is
 * none, 0), its text ("none", "100.0 Hz") and the index @dhz is at. */
int     preset_tone_count(void);
int32_t preset_tone_dhz(int i);
void    preset_tone_text(int32_t dhz, char *out, int size);
int     preset_tone_index(int32_t dhz);

/* The APRS digipeat path list: how many, the @i-th ("" is none) and the
 * index @path is at (0 none or not in the list). */
int         preset_path_count(void);
const char *preset_path_at(int i);
int         preset_path_index(const char *path);

#endif
