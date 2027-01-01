# Part 97 read-through (US amateur rules) for the digital modes here

Read 2026-12-15 from the text of 47 CFR Part 97 as published on eCFR (the
version dated 2026-12-01, fetched from ecfr.gov; US Government work, no
licence issue). This is **a programmer's reading of the rule text, not legal
advice and not a check by anyone licensed to give one.** Bruce (W1BAW) still
has to confirm anything he relies on, against his own licence class, and
other countries differ. Section numbers are given so each point can be found.

## What changed in the code because of this

* The BBS and digipeater default band list (`bbs::policy::DEFAULT_ALLOWED`)
  was 50-54, 144-148, 222-225, 420-450 and 902-928 MHz. It allowed data where
  the rules do not:
  * 6 m below 50.1 MHz and 2 m below 144.1 MHz are CW only (97.305(c)(4)).
  * 420-430 MHz may not be used north of Line A (97.303(m)(1), and 97.313(f)
    has a 50 W limit near some military areas). The default now starts at
    430 MHz; an operator south of Line A can add 420-430.
  Now: 50.1-54, 144.1-148, 222-225, 430-450, 902-928 MHz. Tests were added.
* `HF_AUTOMATIC` lists the nine HF segments 97.221(b) names. It is off by
  default; the operator loads it on purpose with `sbx_bbs_allow_hf_automatic()`
  or `sbx_digi_allow_hf_automatic()` (call `..._allow_clear()` first for HF
  only; a second call is refused because the list would overflow). Tested: the
  segment ends, the 14.0995-14.1005 gap and the neighbouring data and phone
  parts of the same bands.

## Automatic control (97.221, 97.109(d))

* 97.221(b): a station may be automatically controlled while sending RTTY or
  data on the **6 m and shorter bands** and on these HF segments only:
  28.120-28.189, 24.925-24.930, 21.090-21.100, 18.105-18.110,
  14.0950-14.0995, 14.1005-14.112, 10.140-10.150, 7.100-7.105 and
  3.585-3.600 MHz. (14.0995-14.1005 is left out.)
* 97.221(c): anywhere else, only while answering interrogation by a station
  under local or remote control, with no transmission over 500 Hz wide. A
  1200 baud AFSK packet is far wider than that, so **the BBS must not answer
  callers on other HF frequencies**; the 500 Hz case would suit a narrow
  mode only, and is not built.
* 97.221(a): the rule does not apply to beacon, repeater, auxiliary, space
  and earth stations. 97.109(d): automatic control must stop when a Regional
  Director says so.
* 60 m is excluded from 97.221(c) (97.303(h)).
* Licence class still decides which of those segments the control operator
  may use (97.301) and with what emissions (97.305(f)(9), (10) limit
  Technician and Novice on several HF segments to CW, plus 200 W PEP in
  97.313(c)(2)). The BBS's code does not know the class; the transmit
  guard does when SET > Function > US License Class is set.

## Emission types and size (97.305, 97.307(f), 97.309)

* On 6 m and 2 m: data allowed from 50.1 and 144.1 MHz, symbol rate under
  19.6 kBd, bandwidth 20 kHz (97.307(f)(5)). 1200 baud AFSK is fine. On
  1.25 m (222-225) and 70 cm: 56 kBd and 100 kHz (f)(6). 219-220 MHz is only
  for point to point forwarding (97.303(l)), so it is not in any list.
* HF data (RTTY and data): 2.8 kHz bandwidth under (f)(3), using a code in
  97.309(a). **The 300 baud HF limit I had in mind is gone** from the
  current text (amended 2026, 91 FR 1431): the bandwidth limit is what
  remains. The 2200 m and 630 m bands keep a 300 baud limit.
* 97.309(a)(4): any technique whose technical characteristics are publicly
  documented may be used on RTTY and data. AX.25, FT8, WSPR, PSK31 and RTTY
  all have public specifications. A mode with no public specification would
  be an unspecified code (97.309(b), only where (f) allows it, and never to
  obscure meaning).
* **Image modes (SSTV, and probably Hell) are image emissions, not data.**
  They belong in the phone and image parts of the HF bands (e.g. 14.15-14.35,
  21.2-21.45 MHz, and 28.3 MHz up), not in the RTTY/data segments; on 6 m and
  up, image is allowed (97.305(c)(4)). Hell is often classed as facsimile; I
  did not find it named, so treat that as unresolved and check before
  transmitting it in a data-only segment. 97.305(f)(11) limits phone and image
  on 40 m 7.075-7.100 MHz to some regions.
* **Since 2027-01-01 the transmit guard holds the US plan to these
  segments** (`tx_guard_seg_why` in `firmware/src/drivers/tx_guard.c`,
  issue #266): voice and pictures only in the phone and image rows of
  97.305(c), RTTY and data only in its RTTY and data rows, CW anywhere, and
  only CW on 50.0-50.1 and 144.0-144.1 MHz. Read again for that on
  2027-01-01 from ecfr.gov (text up to date as of 2026-12-30; 97.305 last
  amended 2026-01-14, 91 FR 1431). What is sent is told by what keys the
  transmitter, not by the sideband. Hell is let into both kinds of segment:
  97.3(c) counts facsimile of 500 Hz or less below 30 MHz as data (c)(2) and
  all facsimile as image (c)(3). Phone on 7.075-7.100 MHz is refused (the
  radio cannot know it is west of 130 degrees W or south of 20 degrees N).
  Sound from a PC (MOD Input at USB, PC TX) is not judged: the radio cannot
  tell speech from data there. The USB console's `tx on` (the bench's
  command; it sends the microphone) is not judged either. The table and what
  each source counts as: docs/MANUAL.md, "Band and legal notes".
* 60 m (97.305(c)(3)(iii), (f)(14), 97.313(i)): five channels only, 2.8 kHz,
  data transmissions kept short, and 9.15 W ERP in the 5.3515-5.3665 MHz
  segment. Nothing here transmits on 60 m.

## Identification (97.119)

* Call sign at the end of each communication and **at least every 10
  minutes** during one. The BBS/IdTimer sends at 9 minutes, which keeps
  inside it.
* The ID may be sent as RTTY/data using a specified code when the
  communication is data (97.119(b)(3)), so text ASCII in the packet is fine;
  an SSTV picture would be identified in the image or by phone or CW
  (97.119(b)(1), (2), (4)). Not yet handled for SSTV.
* A control operator holding a higher class than the licensee must add their
  call as an indicator (97.119(e)); not handled.

## Content (97.113, 97.115, 97.207 not read)

* No encoded messages that obscure meaning (97.113(a)(4)). The BBS sends
  plain text; do not add encryption to anything transmitted.
* No communications in which the operator has a pecuniary interest, or
  that could regularly be sent by other radio services (97.113(a)(3), (5)).
* One-way transmissions and broadcasting are limited (97.113(b)); a BBS
  bulletin is not a problem as such but beacons are covered by their own
  rules.
* Third party messages (97.115): an unattended station may carry them only
  if the emission is RTTY or data (97.115(c)), and only to US stations or
  countries with a third-party agreement (97.115(a)(2)). **A BBS that
  forwards mail for other people, with foreign forwarding partners, needs
  that checked.** The code does not.

## Power and sharing (97.303, 97.313)

* Minimum power necessary (97.313(a)); 1.5 kW PEP ceiling is no issue at 5 W.
* 30 m (10.10-10.15 MHz): 200 W PEP and secondary (97.313(c)(1), 97.303(j)).
* 70 cm, 33 cm, 23 cm: secondary to US Government radiolocation, must accept
  interference (97.303(b)). 50 W near some military areas (97.313(f)).
* Antenna analyzer sweeps (the SWR page) transmit; the sweep ranges the
  operator adds must also be inside privileges and use minimum power. The
  default is that nothing is allowed.

## Not read

97.203 (beacons), 97.205 (repeaters), 97.207 (space), 97.215 (telecommand),
97.111 and 97.117 (international), 97.101-97.107, the Part 97 operator
class privileges for 97.301(e)-(g), and anything outside Part 97 (FCC Part 15
and RF exposure in Part 1 for the Wi-Fi side). These do not change the
conclusions above, but they were not checked.
