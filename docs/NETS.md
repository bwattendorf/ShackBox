# Net list CSV (NETS.CSV)

The net finder (`crates/netfinder`, C interface `shackbox_netfinder.h`)
reads and writes the net list as CSV. It is meant to be easy to keep in a
spreadsheet: a Google Sheet's **File > Share > Publish to web > CSV** file
reads as it is, and so does a sheet saved as CSV from any spreadsheet
program. A club can keep its nets in a sheet and publish the CSV link;
ShackBox (later, with Wi-Fi) or the operator (by card or USB `put`) can
load it.

Status: library, C interface and the NETS card app (firmware/src/apps/nets,
MENU > DIGITAL > NETS), PC-tested only (the host tests and the simulator).
Not run on a radio yet. Nothing downloads anything (there is no network
code), and no real net directory's data has been used or checked. The app
reads this file from `\SHACKBOX\CONFIG\NETS.CSV` and tunes a net on a
touch; it never transmits.

## The file

- UTF-8 or plain ASCII; a byte-order mark at the start is skipped. Text is
  stored as printable ASCII: each other character becomes `?`, control
  characters and line breaks inside a cell become spaces.
- One net per row. Line ends CRLF or LF.
- Fields separated by commas. A field holding a comma, a double quote or a
  line break is put in double quotes, with each quote inside doubled
  (`"Say ""hi"""`), as RFC 4180 and spreadsheets do.
- The first row is the header: the column names, in any order. Unknown
  columns are ignored (add your own). Case, spaces and punctuation in the
  names do not matter (`Net Control`, `netcontrol`, `NET-CONTROL`). A row
  is taken as the header when at least two of its cells name columns.
- Without a header row the columns are read in the order of the table
  below.
- Rows of empty cells (spreadsheets write them under the data) are skipped
  quietly.
- A row that cannot be read is skipped; the rest of the file still loads.
  The screen is told the row's line number (the line it starts on, counting
  the header as line 1) and why; the first 8 are kept, all are counted.
- A row longer than 512 bytes or with more than 24 cells is refused.
- A row with the same name (ignoring case) and frequency as a net already
  in the list replaces it ("folded"), so loading a list twice, or two lists
  that share nets, does not make duplicates.
- The radio keeps up to 64 nets.

## Columns

| Column | Also read as | Required | Format |
| --- | --- | --- | --- |
| Name | Net, Net Name | yes | up to 32 characters (longer is cut) |
| Frequency | Freq, Frequency (MHz), MHz | yes | MHz, up to 6 decimals: `146.94`, `7.2635` |
| Mode | | no | `LSB USB CW AM FM DSTAR DMR YSF P25 NXDN M17 RTTY PSK FT8 DATA`; also `SSB` (LSB below 10 MHz except 60 m, else USB), `D-STAR`, `DV`, `C4FM`, `Fusion`, `NFM`, `PSK31`, `Digital`. Empty: FM from 50 MHz up, USB below |
| Offset | Offset MHz, Shift | no | repeater offset in MHz with sign: `-0.6`, `+5`. Empty: simplex |
| Tone | CTCSS, Tone Hz, PL | no | CTCSS in Hz, one decimal: `100.0`, `88.5`, 60.0 to 260.0. Empty, `0` or `none`: no tone |
| Days | Day, Schedule, Repeat | yes | see below |
| Time | Start, Start Time | yes | start, 24 hour `20:00` / `8:05` / `2000` / `2000Z`, or `8:00 PM` / `8pm` |
| Duration | Length, Minutes | no | minutes, 1 to 1440. Empty: 60 |
| TimeZone | TZ, Zone | no | see below. Empty: UTC |
| NetControl | NCS, Control | no | call, up to 12 characters |
| Notes | Note, Comment(s) | no | up to 64 characters |
| Follow | Following | no | `Y`/`Yes`/`1`/`True`/`X` or `N`/`No`/`0`/`False`/empty. A followed net gets "starts now" pop-ups and its reminder |
| Remind | Reminder | no | minutes before the start, 0 to 1440. Empty or 0: no reminder |

Unknown values in a known column refuse the row (a typo is reported, never
guessed).

### Days

The days are counted in the net's own time zone.

- `Daily` (also `Everyday`, `Nightly`), or all seven days.
- Weekdays: `Mon Wed Fri`, `Mon,Wed,Fri` (quote it in CSV), `Mon/Wed`,
  `Tu Th`, `Monday`, `Mondays`, ranges `Mon-Fri`, `Fri-Mon`, and the words
  `Weekdays` (Mon to Fri) and `Weekends`. Two letters are enough.
- Weeks of the month: ordinals then ONE weekday: `2nd Tue`,
  `1st & 3rd Wednesday`, `2nd and 4th Tue`, `Last Sun`,
  `Last Sunday of the month`. Ordinals: `1st`..`5th`, `first`..`fifth`,
  `last`. The fifth weekday only happens in some months.
- Weekly days and an ordinal together (`Mon 2nd Tue`) are refused.

### Time zone

- Empty, `UTC`, `Z`, `GMT`: the time is UTC.
- `UTC-05:00`, `UTC+5:30`, `UTC+9`, `GMT-3`: a fixed offset, no
  daylight-saving time (up to 14 hours).
- `LOCAL` (or `RADIO`): the radio's own local time, wherever it is when
  asked (it follows the RV across zones).
- A named zone, which keeps its daylight-saving time:

| Written on export | Also read as | Daylight saving |
| --- | --- | --- |
| America/New_York | ET EST EDT Eastern US/Eastern | US/Canada |
| America/Chicago | CT CST CDT Central US/Central | US/Canada |
| America/Denver | MT MST MDT Mountain US/Mountain | US/Canada |
| America/Phoenix | AZ US/Arizona | none |
| America/Los_Angeles | PT PST PDT Pacific US/Pacific | US/Canada |
| America/Anchorage | AKT AKST AKDT US/Alaska | US/Canada |
| Pacific/Honolulu | HT HST US/Hawaii | none |
| America/Halifax | AT AST ADT Atlantic | US/Canada |
| America/St_Johns | NT NST NDT | US/Canada |
| America/Puerto_Rico | | none |
| Europe/London | UK | EU |
| Europe/Berlin | CET CEST | EU |
| Europe/Athens | EET EEST | EU |
| Australia/Sydney | AEST AEDT | south-east Australia |
| Australia/Melbourne | | south-east Australia |
| Australia/Brisbane | | none |
| Pacific/Auckland | NZST NZDT | New Zealand |
| Asia/Tokyo | JST | none |

Only zones whose daylight-saving rule the `tz` crate has built in are
named. For anywhere else write the time in UTC or as a fixed offset.

A local time that happens twice when the clocks go back (01:30 on the
November change-over in the US) means the first one; a local time that is
skipped when they go forward (02:30 on the March change-over) is read as
standard time, so it starts at 03:30 daylight time.

## Example

Every net, call and frequency below is made up.

```
Name,Frequency,Mode,Offset,Tone,Days,Time,Duration,TimeZone,NetControl,Notes,Follow,Remind
Example RV Travelers Net,14.2665,SSB,,,Daily,18:00,60,UTC,N0CALL,Made-up,Y,10
"Sample County ARES, Weekly",146.94,FM,-0.6,100.0,Mon,20:00,45,America/New_York,,"say ""hi""",N,
Pretend DMR Net,446.075,DMR,,,2nd & 4th Tue,8:00 PM,60,LOCAL,,,Y,15
```

## Export

The radio writes the same columns in the order of the table, with CRLF
line ends: frequency and offset in MHz with at least three decimals
(`146.520`, `-0.600`), the tone with one decimal, days as `Daily`,
`Mon Wed Fri` (Monday first) or `1st 3rd Wed` / `Last Sun`, the time as
`HH:MM`, the zone by the first name in the table above (`UTC`, `LOCAL`,
`UTC-07:00`), Follow as `Y`/`N`. An exported file reads back to the same
list.
