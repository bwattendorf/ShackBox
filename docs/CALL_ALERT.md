# Call alert: somebody is calling you

When a digital voice call comes in that is addressed to **your** call sign or
**your** ID, ShackBox tells you: a note on whatever page is open, a beep, a
mark on the status bar until you have looked, and a list of who called. Off
the air and over the hotspot's network alike.

**It never transmits.** It does not key, does not answer, and does not send
an acknowledgement, also where a mode's standard has the radio answer by
itself. Calling back is yours: the station page tells you who it was, and
the PTT is in your hand.

Status: tested on a computer (host tests and the simulator). Not yet seen on
a radio.

## What each mode can tell

"To you" is only what the mode's own signal says. Where it does not say, there
is no alert, and none is guessed.

| Mode | Alert when | What it cannot know |
|---|---|---|
| D-STAR | UR is your call sign, with or without a module letter, `/P` or a country prefix | A call to CQCQCQ, to a repeater, or by voice only |
| DMR | a **private call** to your DMR ID, on either time slot, also one your talk group filter keeps silent; and the standard's "are you there?" request a radio may send before a private call | The **"Call Alert" button** of many handhelds: the published standard (ETSI TS 102 361-2) has no such message; makers send their own, with their own code, and it is not published there. Not decoded, so not shown |
| P25 | a **unit-to-unit call** to your P25 ID | P25's own call alert is a control message without voice; the conventional receiver does not decode those. Not shown |
| NXDN | an **individual call** to your NXDN ID | Telephone, speed dial and "unspecified" call types: their destination is not known to be a radio's ID |
| YSF (Fusion) | the destination call sign is yours | Most Fusion radios send ALL, or a radio number, and that is not your call sign. Seldom useful. Over a network the destination is the room |
| M17 | the destination is your call sign | Over a reflector the destination is the reflector |
| dPMR | never | dPMR is a card app with the called number on its page; ShackBox has no dPMR ID of yours to compare with |
| FreeDV | never | Its text is free text, with no address |

Never an alert: a talk group call, an all call or broadcast, your own
transmissions, a mode for which your call sign or ID is not set (SET > My
Station, SET > DV My Station), and while a card app runs (the app replaces
the program that listens).

An **encrypted** call shows that it came and from whom, marked ENC. Nothing
of its content is decoded or shown.

## On the screen

- **The note**, 15 seconds at the top of any page (a page opened meanwhile too): "Q0ABC is calling you",
  the mode, the time, and the caller's name if the card's ID file or the code
  plug knows it. Touch it for the caller's station page.
- **The beep**: two notes, twice, under half a second, at the AF volume. In a
  digital voice mode it is laid over the voice. ShackBox has no beep level
  setting yet (SET > Function > Beep Level is still greyed), so NO BEEP below
  is how to have it quiet.
- **CALL** on the status bar until you have looked. Touch it for the list.
- **CALLS TO YOU**: the last 6 callers, newest first, how often each called;
  the ones not looked at in amber. Touch one for the station page. CLEAR
  (twice) empties it. Also under QUICK in the digital voice modes. The list
  is in memory only and is gone at power off; RX HISTORY keeps every call.

While the radio sends, the note and the beep wait until it receives again, and
the list closes, so the way to stop sending stays in sight.

## One call, one alert

A long call, or a header that repeats, alerts once. The same caller alerts
again only 3 minutes after his last alert; meanwhile the list counts him.
Beeps are at least 10 seconds apart and at most 5 in 10 minutes, whoever
calls. So nobody can make your radio beep without end by keying again and
again or by changing his call sign.

## The setting

SET > Function > **Call Alert**: ON (as it comes), NO BEEP (shown and listed,
silent), OFF (nothing at all). Also a key on the list.

## For developers

`firmware/src/app/call_alert.c` is the one rule for every mode and the list
(pure C, `tests/test_call_alert.c`); `alert_tone.c` the beep's sound;
`call_alert_ui.c` the screen. The calls come from the call display
(`drivers/call_rx.h`); what that is not told of (DMR's presence request, a
private call on the other slot) from `dv_call_paged()` in `modes/dv_call.h`.
The setting is byte 932 (`firmware/docs/SETTINGS_MAP.md`). In the simulator:
`callme dmr 1234567` (`firmware/docs/SIMULATOR.md`).
