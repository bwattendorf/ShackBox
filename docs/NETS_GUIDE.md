# Net list guide

A net list is your schedule of on-air nets — the RV travelers' net, a
local ARES net, a DMR net — each with its frequency, mode, repeater
offset and tone, and when it meets. ShackBox keeps it as one spreadsheet
file, `NETS.CSV`, on the SD card. The radio works out which net is on now,
which is next, and (for nets you follow) reminds you a few minutes before
one starts, in the net's own time zone with daylight saving handled for
you.

This is the user chapter. The full column list and every accepted spelling
are in [`NETS.md`](NETS.md); you only need this to set up a list.

**What is built today:** the net list and its schedule logic
(`crates/netfinder`), and reading and writing `NETS.CSV`. The on-radio
NETS page, and loading a list over Wi-Fi from a club's published link, are
not built yet, so for now you load `NETS.CSV` from the card or over USB.
Nothing here ever transmits — a net entry only tunes the radio; checking
in is still your own push-to-talk.

## Make a net list

Keep `NETS.CSV` in any spreadsheet (or a plain text editor). One net a
row, with a header row naming the columns. The columns you will use most
are `Name`, `Frequency`, `Days` and `Time`; the rest have sensible
defaults.

```
Name,Frequency,Mode,Offset,Tone,Days,Time,Duration,TimeZone,NetControl,Notes,Follow,Remind
Example RV Travelers Net,14.2665,SSB,,,Daily,18:00,60,UTC,N0CALL,Made-up,Y,10
"Sample County ARES, Weekly",146.94,FM,-0.6,100.0,Mon,20:00,45,America/New_York,,"say ""hi""",N,
Pretend DMR Net,446.075,DMR,,,2nd & 4th Tue,8:00 PM,60,LOCAL,,,Y,15
```

(Every net, call and frequency above is made up.)

The common columns:

- **Name** and **Frequency** (MHz) are required.
- **Mode**: `FM`, `SSB`, `CW`, `DMR`, `DSTAR`, `YSF`, and so on. Leave it
  blank and ShackBox picks FM at 50 MHz and up, USB below.
- **Offset** / **Tone**: a repeater's offset in MHz with a sign (`-0.6`,
  `+5`) and its CTCSS tone in Hz (`100.0`). Leave blank for simplex / no
  tone.
- **Days** and **Time**: when it meets (below).
- **Duration**: minutes (default 60).
- **TimeZone**: the net's time zone (below); blank means UTC.
- **NetControl**, **Notes**: free text.
- **Follow**: `Y` to get the "starts now" pop-up and a reminder for this
  net.
- **Remind**: minutes before the start to remind you (needs Follow `Y`).

Column names are matched loosely — `Net Control`, `netcontrol` and
`NET-CONTROL` all work, and you can add your own extra columns; ShackBox
ignores the ones it does not know. If you keep the list in a Google Sheet,
its **File > Share > Publish to web > CSV** file loads as-is.

## Days: how to write the schedule

Write `Days` the way you would say it. ShackBox counts the days in the
net's own time zone.

- **Every day:** `Daily` (or `Everyday`, `Nightly`).
- **Certain weekdays:** `Mon`, `Mon Wed Fri`, `"Mon,Wed,Fri"` (quote it in
  CSV if it has commas), `Tu Th`, `Monday`, `Mondays`. Ranges work:
  `Mon-Fri`. So do the words `Weekdays` (Mon–Fri) and `Weekends`. Two
  letters are enough.
- **Certain weeks of the month:** an ordinal and one weekday: `2nd Tue`,
  `1st & 3rd Wednesday`, `2nd and 4th Tue`, `Last Sun`. Ordinals are
  `1st`…`5th`, `first`…`fifth`, or `last`. (A fifth weekday only happens
  in some months.)

## Time and time zone

- **Time** is the start: `20:00`, `8:05`, `2000`, `2000Z`, or `8:00 PM` /
  `8pm`.
- **TimeZone** sets what that time means:
  - blank, `UTC`, `Z` or `GMT` — the time is UTC.
  - a fixed offset like `UTC-05:00`, `UTC+5:30`, `GMT-3` — no daylight
    saving.
  - `LOCAL` (or `RADIO`) — the radio's own local time, wherever you are.
    Good for a net you join on local time as you travel.
  - a named zone that keeps its daylight saving: `America/New_York`
    (also `ET`, `Eastern`), `America/Chicago` (`CT`), `America/Denver`
    (`MT`), `America/Los_Angeles` (`PT`), `Europe/London` (`UK`),
    `Australia/Sydney`, `Pacific/Auckland`, `Asia/Tokyo`, and more — the
    full list is in [`NETS.md`](NETS.md).

ShackBox handles the spring-forward and fall-back changes for a named
zone, so a net written `20:00 America/New_York` stays at the right UTC
moment across the year. For a place whose daylight-saving rule is not in
the list, write the time in UTC or as a fixed offset.

## Following nets and reminders

Set **Follow** to `Y` on the nets you care about. ShackBox then:

- pops up "⟨net⟩ is on now" when a followed net starts, with a key to
  tune the radio to it (frequency, mode, offset and tone, like a preset —
  it never keys up), and
- reminds you **Remind** minutes before the start, if you set a reminder.

Nets you do not follow still show in the list and in "on now" / "next"
views; they just do not pop up or remind.

## Loading the list

- **By card:** copy `NETS.CSV` to the SD card (see [`NETS.md`](NETS.md)
  for the exact path once the radio page lands).
- **By USB:** send it with `put`.

Loading a list twice, or two lists that share nets, does not make
duplicates: a net with the same name and frequency replaces the earlier
one. The radio keeps up to 64 nets.

## When a row is skipped

A row ShackBox cannot read is skipped and the rest of the file still
loads. You are told the line number (counting the header as line 1) and
why — a bad frequency, an unknown mode or time-zone spelling, a day it
could not parse. ShackBox never guesses at a typo: it reports it so you
can fix it. A row longer than 512 bytes, or with more than 24 cells, is
refused.

## A note on club lists

The net finder is built so a club can keep its nets in a shared
spreadsheet and publish a CSV link, and ShackBox will (once the Wi-Fi
fetch is built) subscribe to it. For now, download the club's CSV yourself
and load it from the card. ShackBox does not fetch anything on its own,
and no real net directory's data is shipped with it.
