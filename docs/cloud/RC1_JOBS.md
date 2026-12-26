# Cloud jobs for v1.0.0-rc.1 (2026-12-26): 01 to 22

Bruce wants everything on the list in the release candidate. Each job below
is one cloud chat. Start it with:

> Read docs/cloud/RC1_JOBS.md on branch cloud/b4-rc-next of
> bwattendorf/ShackBox and do job NN.

## Rules for every job

- Branch from `cloud/b4-rc-next`, name `cloud/rc1-NN-<short name>`. Push
  only your own branch. Never push to `cloud/b4-rc-next` or `main`.
- First look whether the item is already (partly) built: read CLAUDE.md,
  `docs/IDEAS.md`, `docs/MANUAL.md`, `git log`. The lists are older than
  the code. Build only what is missing.
- The cloud cannot do the ARM build. Host tests, the simulator and
  `cargo test` are what you have. The laptop does the ARM build at the merge;
  keep stacks and RAM small, no large buffers on a stack.
- **Transmit is not yours.** Do not change `drivers/tx_guard.*`,
  `drivers/radio.c`'s keying, the watchdog, the time-out, the SWR, heat,
  battery or voltage protections, the band plans or any lock.
  `tools/test_tx_paths.py` passes with its meaning unchanged. A feature that
  transmits goes through the transmit paths that exist, starts by the
  operator's own act, and is said so in the branch's document, because it
  gets a separate safety review.
- Settings: use ONLY your job's four bytes, `pad_jNN` in
  `firmware/src/rtos/settings.h` (972 + 4 x (NN - 1)). 0 is the safe
  default; a damaged value is harmless. Update
  `firmware/docs/SETTINGS_MAP.md`. More than four bytes: a file on the card.
- Words on the screen: `firmware/tools/lang.py`, English and Japanese. The
  generated files (`str_en.c`, `str_id.h`, `lang/str_en_base.c`) are
  generated, never edited by hand.
- Tests that fail before the change. Never delete, weaken or skip a test.
- No GPL, LGPL or AGPL source is read or copied. No Icom package, manual
  text, schematic or decoded picture is quoted, committed or shared. Facts
  come from published documents, listed in `docs/PROVENANCE.md`.
- No service on the internet is contacted by a test. A new service ships OFF.
  A password or key goes only over a link whose server is checked
  (`tcp_stream_checked()`), never into a log, a screenshot or a bug report.
- No real person's call sign, radio ID, name or e-mail address in code,
  tests or documents: made-up Q-prefix calls and small numbers.
- Commits as `local <local@localhost>`.
- Finish with `docs/cloud/rc1-NN-<name>.md`: what is built, test results with
  counts, what is not done, what must be seen on the radio, and what the
  merge needs. Update the manual and `docs/IDEAS.md`'s status for your item.

## The jobs

**01 Memory channels.** Repeater shift, tone and squelch codes used when a
normal memory channel is recalled (`app/memory.h`; the CHIRP import already
saves them in MEMEXT.CSV, code plug channels already set them), saved when a
channel is stored, shown in the list, exported again.

**02 Missing mode settings.** Go through `firmware/docs/SETTINGS_DIGITAL.md`
line by line against the code, correct what is stale, and build what is
really missing: FT8 even/odd and retries, WSPR offset, D-STAR code squelch,
the P25 talk group filter, PSK125, and the others found.

**03 Greyed keys and stale words.** CALL, V/M, screen capture, beep level,
Clone and Reset (Reset asks twice and says what it erases; it never turns
Transmit on). And the stale lines: `docs/MANUAL.md` on MONITOR and TPF,
`docs/RELEASE_CHECKLIST.md` (the FPGA's hash, Max TX Power), WINLINK.md,
PRESETS.md, TX_READINESS.md, IDEAS.md's status lines.

**04 Call lookup and Heard Map.** The fetch behind QRZ and HamQTH lookup
(operator's own account, checked link only) with the card cache in front, and
the Heard Map's fetch (`app/heard_run.c`). Both OFF by default.

**05 PSKReporter for the other modes, and lists on the radio.** Reports from
PSK, RTTY, JT9 and the other decoders that give a call with certainty; and
refreshing the DV network lists on the radio (DVRef, CC BY 4.0, credited, at
most once per list in 6 hours, call sign and contact only as the operator
typed them).

**06 Weather.** A source outside the US, hourly forecast, a FUNCTION key, a
radar picture if a free source allows it (read its terms and say so).

**07 Contest and Field Day.** CW and voice keyer messages from the contest
page through the keyer that exists, bonus points, Field Day on the web page.

**08 Emergency.** Forms over packet and the APRS beacon on the EMERGENCY
page. The page's own moves wait for Bruce's yes: build them closed and say
what is asked.

**09 Presets.** Mode settings in a preset (offset, tone, keyer), an editor on
the radio, "nearest repeaters".

**10 Code plug and tools on the site.** Yaesu ADMS and Icom memory CSV export
as far as published formats allow, and the browser tools in `web/` (code
plug, map maker, presets, themes) as pages of the site, all in the browser,
nothing uploaded. Nothing is published: the site changes at release only.

**11 Street map behind the APRS radar.** The MAP app's reader behind the APRS
page, without slowing it, within the RAM that is free.

**12 Themes and packs.** The theme editor and loading fonts and icons from a
card pack, a damaged pack never stopping the start.

**13 Microphone equalizer.** `sbx_eq` in the transmit audio path's settings
page with neutral names (no product names: that permission is still asked).
Flat by default, level never above what goes in, CPU time measured.

**14 Hotspot networks.** DCS, XLX and FCS from published descriptions, and
REF as far as it can be done without a closed registration. Say what is not
possible. Encrypted calls stay blocked as in the other networks.

**15 Direct log uploads.** QRZ, eQSL, Club Log, HamQTH and Wavelog on LOG
SEND's queue and its "never twice" journal, checked links only, each OFF by
default, passwords kept as LOG SEND keeps its secrets. No real service is
contacted. A key a service must give us first: say which and how to ask.

**16 is taken (TX Delay, on the laptop).**

**17 JS8 inbox and relay.** No settings bytes: a file on the card. Relaying
is off by default and never keys by itself without the operator's switch.

**18 Winlink over packet.** Over the AX.25 connected mode that exists. The
paid VARA speeds stay out. No settings bytes: Winlink's own file.

**19 Trunking and P25 Phase 2 voice.** DMR and NXDN trunking to listen, and
Phase 2 voice as far as published documents allow. Receive only, clear calls
only. No settings bytes: the scanner's own file.

**20 Research with an answer.** One document each, no code: 9600 baud packet
(does the radio's receive path pass it?), talking from the web page (what an
https page on the radio needs), the AH-705 tuner's link from published facts,
ISB transmit, receiver power save.

**21 AllStar node.** The radio's side of `crates/iax2` (docs/ALLSTAR.md "What
the radio side needs", docs/ALLSTAR_TERMS.md): registration with the owner's
own node number and password (masked, never logged), connect and disconnect,
the radio's own microphone and speaker as in Network Terminal, nothing on
the air. The link node for an FM handheld and cross-mode as designs only.
Tested against a made-up server on the PC, never AllStarLink's. OFF by
default and refusing to connect until the owner turns it on: the question to
AllStarLink is not answered yet. Settings: a file on the card.

**22 EchoLink client.** docs/ECHOLINK_RESEARCH.md first. Library: GSM 06.10
exists (`crates/gsm610`); directory, session and audio only from facts
published outside GPL programs. Where a fact is missing, leave the piece
out, write what is missing and how the owner can record it from their own
use of the official program. Microphone and speaker only. **No link to any
other voice network, no cross-mode**: EchoLink's access policy forbids it.
OFF by default, no connection to EchoLink's servers in any test. Settings: a
file on the card.

## On the laptop, not in the cloud

Everything that keys the radio or needs it: TX Delay, the over-voltage cut,
transmit for the fox beacon, satellite uplink, dPMR and DV voice memories, NXDN
in Network Terminal, the REFL key, call alert, NXDN sound, P25 sending, 12 m
power, the S-meter step, the D-STAR key-up, the clock chip.
