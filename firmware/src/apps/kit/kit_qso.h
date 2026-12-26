/* The shared LOG confirm card for a card app (kit_qso.c): a popup over the
 * app's screen showing the call, mode and frequency, with a SAVE key and a
 * BACK (the popup's return key). Nothing is logged until SAVE; BACK, a touch
 * outside and EXIT close it and keep nothing. SAVE hands the contact to the
 * one whole-radio logbook through kit_out_qso (kit_launch.h) and shows how
 * many are logged this session, or that the log is full. It keys nothing and
 * changes no transmit path, and will not open while the app is transmitting
 * (kit_qso_set_busy). The gui task. */
#ifndef KIT_QSO_H
#define KIT_QSO_H

/* LOG: show the confirm card for @call (ADIF @mode/@submode; @rst_sent and
 * @rst_rcvd may be 0 or ""). When @call is 0 or "", the call entry (an
 * on-screen keyboard) opens first and the card follows a call typed in.
 * Nothing is kept unless the operator presses SAVE. */
void kit_qso_log(const char *call, const char *mode, const char *submode,
                 const char *rst_sent, const char *rst_rcvd);

/* An app that transmits registers a predicate that is 1 while it is sending;
 * the card then refuses to open (a note instead), so the LOG key never
 * covers the moment a stop key is needed. Receive-only apps need not call it. */
void kit_qso_set_busy(int (*sending)(void));

#endif
