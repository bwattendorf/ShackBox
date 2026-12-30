# MENU > DIGITAL > SAT: satellite passes

Since beta.4 the page is a card app, `\IC-705\APPS\SAT.BIN` (`src/apps/sat`,
docs/APP_PLATFORM.md), started by its tile.

The page lists the next passes of the satellites you follow, draws the
chosen one's pass on a sky plot, shows where it is now and the frequency its
downlink is heard on here (Doppler), and with TRACK keeps the receiver on
that frequency during the pass. UPLINK, for a satellite with one in
SATS.TXT, says where your PTT sends: built, and **locked until its bench
check** (docs/SAT_UPLINK.md). While the page is open without it, the PTT is
refused, so that nobody transmits on a downlink by mistake.

## On the card

`\IC-705\SAT\` (a private folder: release and setup tools never write it;
you fill it by card reader or with `ic705_update.py`, below):

- `TLE.TXT` (needed, up to 48 kB): element sets in the usual three-line
  (name, line 1, line 2) or two-line form, e.g. CelesTrak's
  "Amateur Radio" group saved as TLE text. Each line's checksum is checked;
  a pair that fails is left out and counted. Refresh it weekly: the page
  warns when the chosen satellite's elements are over 7 days old, and says
  they are unreliable past 30.
- `SATS.TXT` (optional, up to 8 kB): which satellites to list, in order,
  and their downlinks, one a line: `NORAD  MHz  MODE  name`, `#` comments.
  MODE is FM, USB, LSB, CW or AM. A satellite may be listed twice (two
  downlinks). Without SATS.TXT the first 24 element sets are listed with no
  downlink (no TRACK). An example with frequencies from AMSAT's pages is
  `docs/sat/SATS.TXT`: check each satellite's status before relying on it.

### SATS.TXT line by line

    # comment                       (a line starting with #, after any spaces)
    NORAD  MHz  MODE  [name]  [up=MHz [tone=Hz] [arm=Hz] [inv] [pass=kHz]]

- the fields are separated by spaces or tabs; CR LF or LF line ends;
- NORAD: the catalogue number, digits only, up to 6 (an Alpha-5 number
  such as `A0001` as its decoded number, `100001`); it must match an
  element set in TLE.TXT, else the line is left out and counted;
- MHz: the downlink, a decimal number with up to 6 decimals (`145.8`,
  `436.795`, `145.9505`); 0 or over 4000 MHz is refused;
- MODE: FM, USB, LSB, CW or AM, in any case; DV, packet modes and the
  like are refused (the page does not decode them);
- name: the rest of the line (up to `up=`), the first 15 characters shown; without
  one, TLE.TXT's name line (else the catalogue number).

The uplink, last on the line, its words in any order:

- `up=`: the uplink, MHz. For a transponder the middle of its passband, as
  the downlink given must be the middle of its own;
- FM: `tone=` the CTCSS tone in Hz (`tone=67.0`), `arm=` the tone that
  switches the satellite on first (`arm=74.4`);
- USB, LSB, CW: `inv` if the transponder inverts, `pass=` its width in kHz
  (20 if not said).

An uplink with a word that is not understood is left out whole, never
guessed at; the satellite is still listed for listening.

### The weekly refresh, without a card reader

Download AMSAT's daily file (95 satellites, 14 kB on 2026-12-29):

    https://www.amsat.org/tle/dailytle.txt

or CelesTrak's Amateur Radio group as TLE text:

    https://celestrak.org/NORAD/elements/gp.php?GROUP=amateur&FORMAT=tle

save it (say as `amateur.txt`; about 20 kB, under the 48 kB limit), and
send it over the USB cable or Wi-Fi with the console's `put`:

    python3 tools/ic705_update.py amateur.txt=SAT/TLE.TXT
    python3 tools/ic705_update.py --host 192.168.1.50 amateur.txt=SAT/TLE.TXT
    python3 tools/ic705_update.py amateur.txt=SAT/TLE.TXT my-sats.txt=SAT/SATS.TXT

(`SAT\TLE.TXT` works too where the shell leaves a backslash alone, as on
Windows.) The tool checks each file's size before sending any; the radio
checks the CRC and only then writes the file, so a cut transfer leaves the
old one; `\IC-705\SAT` is made if missing. Only these two names may go in
a folder: any other folder or name is refused as before. The page reads
the files each time it opens: if it is open, leave it and open it again.
This needs a BOOT.BIN or APP.BIN (whichever is running) whose `info`
lists `put: SAT\TLE.TXT and SAT\SATS.TXT`; with an older one the tool
says so and sends nothing.

A line that is not
understood is skipped and counted; past 24 entries the rest are left
out. Neither file can stop the page: any bytes at all within the size
limits (a binary file, a cut-off copy, one very long line) give at worst
an empty list and a note (`src/tests/test_sat_list.c` feeds it such
files).

## The page

- **Passes** (right): up to 8, soonest first; UP for a pass on now, then
  AOS (UTC), the highest elevation, and the time to AOS (or what is left
  of the pass). Grey names: elements over 30 days old. Touch a row to
  choose it.
- **Sky plot** (left): north up, east right; the outer ring the horizon,
  then 30 and 60 degrees, the zenith in the middle. The chosen pass in cyan from AOS (green) to LOS
  (red); the satellite now in amber when it is up.
- **Now**: azimuth, elevation, range and range rate; `RX` the downlink as
  heard here; the nominal downlink and the Doppler shift.
- **TRACK**: on (cyan), the receive frequency is set to the chosen
  satellite's downlink plus Doppler four times a second while it is up,
  from 10 minutes before AOS holding the AOS frequency (amber while it is
  setting it). The mode is set once, when tracking starts. Turn the main
  dial during the pass to fine-tune: the offset is kept and the Doppler
  correction goes on from there. A change only goes to the radio when it is
  10 Hz off (SSB, CW) or 100 Hz (FM). Choosing another satellite, or
  leaving the page, turns TRACK off.

Our place is the GPS's fix; without one, SET > My Station's grid (the
square's centre: times then a little off). The time is the GPS's UTC:
without it there are no passes. The position is used for the computation
only, never logged or stored.

## How it is computed

SGP4/SDP4 (`src/apps/sat/sat_sgp4.c`, a C port of ShackBox's `crates/sat`),
in double precision on the VFP in a task of its own while the page is open
(`sat_trk.c`). Checked on the PC against all 666 states of Vallado et al.
2006's verification cases (`src/tests/test_sat_sgp4.c`; worst 0.1 mm) and
against 21 ISS passes computed independently (AOS/LOS within 0.16 s). The
look angles are geometric (no refraction), the Doppler first order:
f (1 - range rate / c). SETTINGS.BIN is not used.
