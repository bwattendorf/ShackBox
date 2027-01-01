# Repeater list file (repeater directory by GPS)

ShackBox can show the repeaters nearest to you (from the GPS) out of a
list **you** put on the SD card. No list ships with ShackBox: published
directories have their own terms (RepeaterBook's data, for example, may
not be redistributed), so use a list you made or are allowed to use. The
card location is chosen by the firmware (see `docs/SD_LAYOUT.md` there).

The file is plain text, comma separated (CSV), one repeater a line.

- The first line that is not blank and not a `#` comment is the header:
  column names, in any order, upper or lower case. Unknown columns are
  ignored, so a spreadsheet's extra columns can stay.
- Lines starting with `#` and blank lines are skipped.
- A field may be in double quotes (then it may contain commas).
- Lines that cannot be read are skipped and counted; the rest still work.

| Column (any of these names) | Needed | Meaning |
|---|---|---|
| `Frequency`, `Output`, `Freq` | yes | What the radio listens to, MHz (`146.940`) |
| `Offset` | no | Input minus output, MHz, signed (`-0.600`, `+5.000`; empty or 0 simplex) |
| `Input` | no | Input frequency, MHz (used when there is no `Offset`) |
| `Tone`, `CTCSS`, `PL` | no | CTCSS tone, Hz (`100.0`; empty or `none` for none) |
| `DCS` | no | DCS code (`023`) |
| `Mode` | no | `FM` (default), `NFM`, `DSTAR`/`DV`, `DMR`, `YSF`/`C4FM`, `P25`, `NXDN`, `M17`; anything else is "other" |
| `Call`, `Callsign` | no | Repeater call (first 10 characters shown) |
| `Name`, `Location` | no | Name or place (first 24 characters shown) |
| `Lat`, `Latitude` | the column | Decimal degrees, north positive (`42.3601`); empty with `Lon` empty: no position |
| `Lon`, `Long`, `Longitude` | the column | Decimal degrees, east positive (`-71.0589`) |

Example:

```
# my repeaters
Frequency,Offset,Tone,Mode,Call,Name,Lat,Lon
146.940,-0.600,100.0,FM,N0CALL,Hilltop,42.3601,-71.0589
442.500,+5.000,88.5,FM,N0CALL,"Ridge, north side",42.30,-71.10
145.670,-0.600,,DSTAR,N0CALL B,Town,42.35,-71.05
```

The search keeps the 16 nearest that pass the filter: a largest
distance, the bands (10 m, 6 m, 2 m, 1.25 m, 70 cm), the modes, and,
while driving, only those ahead (within a cone around the course;
repeaters within 5 km are always kept). A repeater without a position
comes after all the others, whatever the distance asked, and is left out
of "ahead" and of the route planner. The radio adds lines too: MEMORY's
SAVE TO REPEATERS (firmware `docs/RPTDIR.md`). Choosing one from the list is for
the screen to offer; nothing tunes or transmits by itself.
