# Bluetooth multimeter readout (MENU > TOOLS > DMM)

The IC-705's own Bluetooth module cannot read a Bluetooth multimeter: that
needs a BLE central, and the module only works as a headset gateway and a
data-device peripheral. So a small **bridge** does it: an ESP32-C3 connects
to the meter over BLE and serves its readings over Wi-Fi. The radio asks the
bridge twice a second and shows the reading.

The feature only receives. Nothing goes out on the air.

## What you need

1. **Wi-Fi on and joined** (SET > WLAN Set, or `WIFI.TXT`). The radio must
   reach the bridge. In the field, the radio joins the bridge's own access
   point. At home, both can join the house Wi-Fi.
2. **The bridge**, or `tools/dmm_fakebridge.py` on a PC for a try without
   a meter (see below).
3. Optionally **`\SHACKBOX\CONFIG\DMM.TXT`** on the card (an older card's
   `\IC-705\DMM.TXT` is moved there at the first start), if the bridge is not at its
   own access point's default address:

   ```
   # the DMM bridge
   HOST=192.168.4.1
   PORT=7060
   ```

   `HOST` is an IPv4 address or a name (looked up by the Wi-Fi module's DNS).
   `PORT` is 1 to 65535. Upper or lower case, spaces around `=` allowed, `#`
   or `;` lines are notes. A line that is wrong is skipped and the page says
   "DMM.TXT: lines skipped". With no file the defaults are used:
   **192.168.4.1:7060**. The file is read each time the page opens.

## The page

MENU (page 2) > DIGITAL > **DMM**.

```
                              DMM
 VDC   OW18E   AUTO                                [ HOLD  ]
  12.345 V                                         [ RESET ]
                                                   [ LOG   ]
 192.168.4.1:7060: OK                              [ ALARM ]
 MIN 12.01 V   MAX 12.40 V   AVG 12.20 V   n 812   [HI][LO ]
 ALARM ON   HI 13.80 V   LO 11.50 V
 LOG ON  \SHACKBOX\LOGS\DMM\20261216.CSV  120 rows
 +-------------------------------------------+     [return ]
 | trend of the last 2 minutes                |
 +-------------------------------------------+
```

- **The readout**: the value as the meter shows it, its unit, the function
  (VDC, VAC, ADC, AAC, OHM, CAP, HZ, DUTY, TEMPC, TEMPF, DIODE, CONT, NCV,
  OTHER), the meter's name and its flags (AUTO, HOLD, REL, MIN, MAX,
  LOWBAT; the line turns amber on LOWBAT). An overload shows **OL**. If the
  bridge has no meter connected, it shows **NO METER** and why.
- **The connection line**: the bridge's address and **OK**, or what went
  wrong ("connection refused", "timed out", "not a DMM1 line", "Wi-Fi not
  connected"). With no good answer for **3 seconds** the reading is
  **STALE**: it is greyed and the line says for how long.
- **MIN / MAX / AVG** since the page opened or since **RESET**, with the
  count. Overloads are not counted. If the meter is turned to another
  quantity (volts to ohms), the figures and the trend start again.
- **The trend**: one point every half second, the last two minutes, scaled
  to what it holds. Gaps where no answer came.
- **HOLD** freezes what is shown. The poll, the figures, the log and the
  alarm go on underneath. HOLD again shows them live.
- **return** or **EXIT**: back to where it was opened from.

## The log

**LOG** writes a row a second of the latest reading (only fresh meter
readings, not "no meter" or stale ones) to the card:

`\SHACKBOX\LOGS\DMM\yyyymmdd.CSV`, the UTC date from the GPS. The card's file
system takes 8.3 names only, so the file is named by the date alone in the
`DMM` folder (for example `\SHACKBOX\LOGS\DMM\20261216.CSV`). Without GPS time the
rows go to `\SHACKBOX\LOGS\DMM\NOTIME.CSV`, with the `utc` column empty.
An older card's logs stay in `\IC-705\DMM`, where they were; with no
`\SHACKBOX` (it could not be made) the rows go there as before.

```
utc,uptime_s,value,unit,fn,flags,meter
2026-12-16T12:34:56Z,812,12.345,V,VDC,AUTO,OW18E
2026-12-16T12:34:57Z,813,OL,Mohm,OHM,AUTO,OW18E
```

- `value` is as the meter sent it; `flags` are separated by `;`.
- A new file gets the header line. An existing file (the same day) is added
  to.
- Rows are kept in memory and written every 10 seconds (or when the date
  changes, or when LOG is turned off), so a power cut loses at most the last
  10 seconds.
- If the card cannot be written (full, missing), the log stops and the page
  says why.
- LOG goes on with the page closed. It is off after a restart.

## The alarm

A high limit, a low limit, or both, for the quantity being measured. Off by
default.

1. Touch **HI** (or **LO**). If it was not set, it starts at the present
   reading. The key turns amber and the alarm line shows `>HI 13.80 V<`.
2. Turn the **MAIN dial** to move it. A step is about a hundredth of the
   value (0.1 V near 12 V; 1 mV near zero).
3. Touch the key again, or press **EXIT**, to let it go.
4. A **long touch** on HI or LO turns that limit off.
5. **ALARM** turns the alarm on or off.

When a reading goes **over the high limit** (or shows OL) or **under the
low limit**, the alarm rings once: on the page the readout flashes red and
a note says "DMM HIGH: 14.02 V"; with the page closed, a bubble over the
scope says so for 5 seconds. It rings again only after the reading has come
back inside by 0.5 % of the limit. Limits are for one quantity: set in
volts, they are quiet while the meter reads ohms. The radio has no beeper,
so there is no sound.

The alarm, like the log, goes on with the page closed; it is off after a
restart. While transmitting the bubble is left to the radio's own
transmit warnings.

## Trying it without a meter: the fake bridge

`tools/dmm_fakebridge.py` (Python 3, standard library only) serves the
same protocol from a PC with made-up readings:

```
python3 tools/dmm_fakebridge.py                # a 12.6 V battery, slowly wandering
python3 tools/dmm_fakebridge.py --mode ramp    # 10 V to 15 V and back over 2 minutes
python3 tools/dmm_fakebridge.py --mode cycle   # V, mV, kohm, OL, mA, MHz, C, no meter: 15 s each
python3 tools/dmm_fakebridge.py --mode nometer
python3 tools/dmm_fakebridge.py --bad 10 -v    # every 10th answer broken; print each answer
```

1. Run it on a PC on the same Wi-Fi as the radio (allow TCP port 7060 in
   the PC's firewall).
2. Put the PC's address in `\SHACKBOX\CONFIG\DMM.TXT` (`HOST=192.168.1.50`).
3. Join the radio to that Wi-Fi and open MENU > TOOLS > DMM.

`--mode ramp` with HI 14.00 V and LO 11.00 V rings both alarms in turn.
`--bad` shows the refused lines on the connection line.

## The protocol (for bridge builders)

TCP, port 7060 on the bridge. The radio sends `R\n`. The bridge answers
**one line**, ASCII, at most 120 bytes before its `\n`, and keeps the
connection open for the next `R\n`. ShackBox connects anew for each
question; a bridge must handle both.

```
DMM1 seq=<u32> ok=1 meter=<name> fn=<FN> val=<decimal or OL> unit=<UNIT> flags=<list or ->
DMM1 seq=<u32> ok=0 why=<no-meter|stale|error>
```

- `fn`: VDC VAC ADC AAC OHM CAP HZ DUTY TEMPC TEMPF DIODE CONT NCV OTHER
- `unit`: V mV A mA uA ohm kohm Mohm nF uF mF Hz kHz MHz % C F
- `flags`: a comma list of AUTO HOLD REL MIN MAX LOWBAT, or `-`
- `val`: a decimal (`12.345`, `-0.25`, `.5`), or `OL` (`-OL` too)
- `seq` counts the meter's readings: the radio counts a reading once for
  MIN/MAX/AVG and the alarm, however often it asks.

Keys may come in any order. Keys the radio does not know are skipped, and
so are an `fn`, a `why` or a flag it does not know (taken as OTHER, error,
none), so later bridges can add to the line. A line is refused whole if it
does not start with the word `DMM1`, has no `\n`, is over 120 bytes, holds a
byte that is not printable ASCII, lacks `seq` or `ok` (and, with `ok=1`,
`fn`, `val` or `unit`), or has a `unit` not in the list (its value could
not be compared).

## Memory and sharing the network

- The page's state (readings, trend, log buffer, about 3.5 KB) is on the
  heap only while the page is open, LOG is on or the alarm is on. It asks
  `heap_room` first; refused, it says "Not enough memory".
- The TCP client is shared with HOME (MENU > TOOLS > HOME): the two take
  turns. A HOME action that finds the DMM's question under way waits for
  it (up to 3 s) instead of failing.
