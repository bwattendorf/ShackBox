/* The FT8 page (ft8_ui.c), MENU > FT8 (the PRESET tile's place: the stock
 * radio's presets are where its FT8 settings live). While it is open the
 * radio decodes FT8 (ft8_rx.h) and the page lists what it hears, the
 * newest first: the slot (UTC mm:ss), the SNR, the message, a CQ in green.
 * Over the list, the frequency (small) and a waterfall of the receive
 * audio, 0 to 3 kHz, where FT8's signals are short bars of tones.
 * The frequency rides on the title's line. Each decode: the time, SNR,
 * who sent it (left, green for a CQ) and the message (right). MULTI turned
 * (or a touch) picks a decode, highlighted; MULTI pushed (or REPLY, or a
 * second touch) answers it. A row held opens the LOOKUP popup for who
 * sent it (the card's cached lookups only, lookup_ui.h); that touch's
 * release picks and answers nothing. CQ calls, STOP ends a contact. A tap on the
 * waterfall picks the decode at that audio frequency; held, it hides the
 * waterfall (a row more; a tap on the bar left shows it); a tap on its
 * kHz scale sets the TX offset (the red bracket on the waterfall; the
 * green one is the decode picked). Over the waterfall, at their signals,
 * the calls of the last slot's decodes (two rows of them; where they would
 * overlap the weaker left out; gone 45 s on). Transmit is ft8_tx.h's:
 * locked until the bench check. TUNE goes to the band's FT8 frequency.
 * The rows: a red background for a message with our call in it (SET > My
 * Station's), green for a CQ; the slot's time once, on its newest row, and
 * a lighter line under its last; at the end the km to the locator in the
 * message, from ours (the GPS's with a fix, else My Station's). Worked
 * before is not shown: no logbook yet (worked_before() is the hook).
 * Under the rows the slot bar: E or O (the slot now even or odd), its 15 s
 * filling (green listening, grey decoding the last, red transmitting),
 * the seconds left, the last slot's decodes and "GPS" (the slots timed by
 * the GPS); in its place, amber, why nothing can be decoded (not USB, the
 * squelch closed, no UTC time).
 * The key under RETURN switches between FT8 and FT4 (7.5 s cycles,
 * CQ and REPLY as in FT8, in 7.5 s turns (ft8_tx.h; a switch stops the
 * contact, a line of the other mode is not answered); TUNE goes to the band's FT4
 * frequency); the title line shows FT4 while it is on. */
#ifndef FT8_UI_H
#define FT8_UI_H

#include "lvgl.h"

void ft8_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void ft8_ui_update(void);               /* often, while the page is open */
/* the page's @root deleted: its decoding (and TX) stops; FT8 in background
 * (SET > Function, ft8_bg.h) may go on decoding, receive only */
void ft8_ui_closed(void);
void ft8_ui_dial(int steps);            /* MULTI turned: the decode picked */
void ft8_ui_push(void);                 /* MULTI pushed: answer it */

#endif
