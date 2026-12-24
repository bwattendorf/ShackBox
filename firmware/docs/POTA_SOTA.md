# POTA / SOTA (MENU > DIGITAL > POTA)

Parks on the Air and Summits on the Air, both sides of the contact, on one
page. **Phase 1: receive and logging only.** Nothing on the page transmits,
and nothing goes on the network. Status: built and tested on the host and
in the simulator (`sim/scripts/pota.txt`); **not yet run on a radio**.

## What works (phase 1)

- **POTA / SOTA** key: which program. **ACTIVATE / HUNTER** key: which side.
- **Activator.** Touch MY PARK (MY SUMMIT) and type the reference. Only its
  form is checked; there is no list of parks or summits on the radio:
  - POTA `PREFIX-NNNN`: 1 to 4 letters and digits (a letter among them), a
    dash, 4 or 5 digits: `US-1234`, `K-1234` (the US prefix before
    2024-03-20), `VE-0001`, `US-10012`.
  - SOTA `ASSOC/RR-NNN`: `W1/AM-001`, `G/LD-001`, `VK3/VC-012`, `W7W/KG-001`.
  - **Two-fer** (POTA): two parks joined by `/` on the keyboard
    (`US-1234/US-1235`; stored as `US-1234,US-1235`; 16 characters at
    most, so two parks of 4-digit numbers). Each contact counts for both
    parks and is written to both parks' files; the big count is the park
    with fewer, the line under the contacts shows each park's.
  - **Park names**: if the POTA folder has a `PARKS.CSV` (your own list,
    sorted, format in docs/cloud/pota-activator.md, "Park file"), the
    line under the contacts shows each park's name and location, "(not in
    PARKS.CSV)", or why it could not be read. It is looked up a few sectors
    at a time by the card's task (shackbox-modes' `sbx_pota_park_find`),
    never loaded whole. No park list ships with ShackBox: POTA's own list's
    terms were not found (docs/cloud/pota-activator.md).
  - **P2P** (POTA, the activator's fifth key): their park, or two joined
    by `/`, for the next contact only: it is logged park to park
    (`SIG=POTA`, `SIG_INFO`, `POTA_REF`), one row per park of theirs, and
    the recent line shows `P2P US-0005`. An empty entry clears it.
  - Their call the same station as `STATION_CALLSIGN` (portable suffixes
    ignored): not logged ("That is your own call").

  **LOG** asks for their call and logs the contact with the frequency and
  mode the radio is on and the UTC time from the GPS (no GPS time: not
  logged, the page says so). The count is the contacts of **today, UTC**,
  that count, out of **10** (POTA, a valid activation) or **4** (SOTA, the
  summit's points). A dupe is logged (it happened) and the page says it does
  not count. At 00:00 UTC the count starts again.
  **SPOT** writes a self-spot line to the queue file; nothing sends it yet.
- **Hunter.** The spot list read from the card (below): call, reference,
  frequency, mode, age, newest first (24 kept; MORE pages, READ reads the
  file again). **A touch on a spot tunes the receiver** to its frequency and
  mode (`pota_tune_to`: `radio_request()` only, the same as a band key) and
  picks it; **LOG** logs their call with their reference. SSB spots tune LSB
  below 10 MHz and USB above; FT8, FT4 and other data spots tune USB; RTTY
  tunes RTTY; a mode it does not know keeps the radio's.
- The program, side and references stay in RAM while the radio is on (not
  in SETTINGS.BIN); the day's contacts are read back from the card when the
  page opens or the UTC day changes.
- RAM: the day's contacts (128 kept), the spot list and the POTA
  library's work, about 48 KB,
  are taken from the heap when the page opens (`pota_card_open`,
  `page_mem_take`) and given back when it closes. With no room the page
  says "Not enough memory: close the page, try again" and does nothing
  else. With the page closed only the contacts still to be written (8 at
  most) and the self-spots to queue stay, so they still reach the card.

## The count and the dupe rule

| | A contact counts once per | Needed | Source |
|---|---|---|---|
| POTA | call, band, mode (as logged), UTC day, park | 10 in one UTC day | POTA rules, docs.pota.app/docs/rules.html: 10 QSOs from one park in one UTC day; the upload tool rejects dupes on CALL, MODE (SUBMODE if given), QSO_DATE, BAND, MY_SIG_INFO, SIG_INFO |
| SOTA | call, UTC day, summit (any band or mode) | 4 different stations | SOTA General Rules (4 QSOs with different stations for the points; read through secondary summaries, the official rules page could not be fetched: to check) |

POTA's count and dupe check come from shackbox-modes' activator
(`crates/pota`, `include/shackbox_pota.h`, docs/cloud/pota-activator.md):
POTA's key above with SUBMODE and their park (park to park) in it, two-fers
and park-to-park n-fers counted once per park. Its log is made again from
the contacts kept (`pota_card.c lib_sync`) whenever they change, so the
card's files stay the one record. Its work area (about 36 KB on the
radio) is lent from the heap with the page's lists while the page is open
and given back when it closes (`sbx_pota_work_done`). SOTA keeps the C
rule (`src/app/pota.c`): the library has no SOTA.

## The card

All in one folder, its name and its files' names in one place with the
card's other names (`SDP_POTA` and the rest in `src/fs/sd_paths.h`,
`docs/SD_LAYOUT.md`): **`\SHACKBOX\LOGS\POTA`**, beside the other logs.
An older card's `\IC-705\POTA` is still read (the day's logs, the spot
lists), and a file already there (today's log, `SPOTQ.TXT`) is added to
where it is, so a day is never split; with no `\SHACKBOX` (it could not be
made) the folder is `\IC-705\POTA` as before. Both are private: the
release never packs them and `shackbox-setup` never touches them.

| File | What |
|---|---|
| `A<yymmdd><k>.ADI` | an activation: the contacts made from one reference on one UTC day (`k` = A for the day's first reference, B the second ...), ready to upload |
| `H<yymmdd>.ADI` | the day's hunted contacts |
| `SPOTQ.TXT` | the self-spot queue: `POTA US-1234 14062.5 CW 20261217 141500 COMMENT` a line |
| `POTASPOT.JSN`, `SOTASPOT.JSN` | spot lists, as the sites serve them (copied by hand in phase 1) |

Each contact is appended to its file as it is logged, so a power cut loses
at most the one being written. A card that fails keeps the contacts in RAM
(8 at most waiting) and tries again every 10 s.

ADIF 3.1.4 records (adif.org): `CALL QSO_DATE TIME_ON BAND FREQ MODE
[SUBMODE] RST_SENT RST_RCVD STATION_CALLSIGN` and
- activating a park: `MY_SIG=POTA MY_SIG_INFO=<park> MY_POTA_REF=<park>`
  (POTA's own ADIF guide uses MY_SIG / MY_SIG_INFO);
- activating a summit: `MY_SOTA_REF=<summit>`;
- hunting a park: `SIG=POTA SIG_INFO=<park> POTA_REF=<park>`;
- hunting a summit: `SOTA_REF=<summit>`.
FT4 is `MFSK`/`FT4`; D-STAR, DMR, C4FM and M17 are `DIGITALVOICE` with
the submode. STATION_CALLSIGN is SET > My Station's call (empty: left out).

## Phase 2 (not built)

**POTA said no to its current API (2026-12-24).** Asked by email, POTA
answered that its API "is not intended for public use" and that it does
"not support the use of our API by 3rd parties", and that a public API is
coming "in the short term future" (announcements:
parksontheair.substack.com). So nothing in ShackBox fetches from or posts
to api.pota.app: no POTA spot list over Wi-Fi and no POTA self-spot until
POTA publishes its public API and its terms allow it. Logging, the
10-contact count and ADIF (from POTA's published rules) are not affected.
The research below is kept only as history. See docs/SERVICES.md.

- **Spot lists over Wi-Fi** instead of copied files.
- **Self-spot** from the queue when Wi-Fi comes back.
- **Park-to-park** (both references in one contact), a park/summit database,
  multi-park (`US-1234,US-5678`) activations, the reference kept over a
  restart.

### The self-spot queue (design; only the storage is built)

The SPOT key appends a line to `SPOTQ.TXT` (format above; `pota_queue_line`
/ `pota_queue_parse`, host-tested). Phase 2: when Wi-Fi is up (most users
will have it through a phone hotspot), the remote task reads the file,
sends the lines oldest first, and rewrites the file without the ones the
site accepted (a send that fails leaves the line; a line older than 60 min
is dropped as stale, the site's spots expiring after about 30). One send
at a time, at most one a minute. POTA first; SOTA only after the SOTA
team's approval (below).

## Research for phase 2 (read 2026-12-17; nothing fetched by the radio)

- **POTA spots:** `GET https://api.pota.app/spot/activator` gives a JSON
  array; each spot has `spotId`, `activator`, `frequency` (a string, kHz),
  `mode`, `reference`, `spotTime` (`YYYY-MM-DDTHH:MM:SS`, no zone: taken
  as UTC), `spotter`, `comments`, `source`, `name`, `locationDesc`,
  `grid4`, `grid6`, `latitude`, `longitude`, `count`, `expire` (seconds)
  and more. **No published API documentation, terms of use or rate limit
  was found** (docs.pota.app documents the rules, not the API). Self-spots
  are allowed by POTA's rules (docs.pota.app/docs/rules.html); the
  third-party clients' self-spot is a `POST https://api.pota.app/spot/`
  with activator, spotter, frequency, reference, mode, source, comments,
  whose authentication could not be confirmed. **Before phase 2: ask POTA
  for permission and the polling interval;** until then, at most one read
  a minute and back off on errors.
- **SOTA spots:** SOTAwatch's API is documented at
  `https://api2.sota.org.uk/docs/`. The old `api2.sota.org.uk/api/spots/...`
  now returns a deprecation notice; spots are at
  `https://api-db2.sota.org.uk/api/spots/{n}/{bands}/{modes}` (e.g.
  `/api/spots/5/all`): `id`, `userID`, `timeStamp`, `comments`,
  `callsign`, `associationCode`, `summitCode`, `activatorCallsign`,
  `activatorName`, `frequency` (a string, MHz), `mode`, `summitDetails`,
  `highlightColor`. Posting needs a SOTA SSO (OpenID) token. **The API's
  terms say: developers join the Reflector's "API-consumers" group; new
  apps get read-only access (spot posting denied); no commercial use
  without a licence; software generated by AI may not connect without the
  SOTA team's prior approval; excessive load or deprecated endpoints get a
  client blocked.** ShackBox is written with AI help, so **no SOTA network
  code until the SOTA team approves**; phase 1 only parses a copied file.
- **APRS spotting gateways:** APRS2SOTA forwards an APRS message to
  SOTAwatch for pre-registered users; APSPOT (apspot.radio) is an APRS and
  SMS self-spotting gateway for POTA, SOTA, WWFF and SIOTA (message the
  APRS address "APSPOT"). Both mean transmitting, so they would go through
  the transmit switch, the power cap and the watchdog; not in phase 1.
- **Reference formats:** US parks moved from `K-xxxx` to `US-xxxx` on
  2024-03-20 (docs.pota.app/docs/changes.html); ADIF's POTARef is
  `xxxx-nnnnn` with an optional `@region`, and POTA_REF/MY_POTA_REF came
  in ADIF 3.1.4 (adif.org/316/ADIF_316.htm). The page takes one reference
  without `@region`.
- **Log upload:** stays a manual ADIF upload (pota.app's log upload, SOTA's
  database); no open upload API was found.

## Tests

- `src/tests/test_pota.c`: references (good and bad), the POTA and SOTA
  counts and dupes across 00:00 UTC, bad records, a full log, bands, ADIF
  out and read back (every field above), broken and fuzzed ADIF (40 000
  inputs), file names, queue lines.
- `src/tests/test_pota_spot.c`: both fixture lists, empty, bad and deeply
  nested JSON, 50 000 fuzzed inputs, the newest-kept order, times,
  frequencies, ages; every spot touched gives one receive request and no
  transmit entry point is called.
- `src/tests/test_pota_card.c`: the page's memory (lists and library
  work) taken and given back, two-fers (both counts, both files, each its
  MY_SIG_INFO), park to park with their two-fer (one count, a row each),
  dupes by band, mode (FT4 as MFSK/FT4) and park, our own call (also
  `/P`), the queue full, the same counts and dupes after reading the files
  back; PARKS.CSV: found, not listed, no file, a bad line, no card, asked
  then closed. With the library's PC build when there, else
  `sim/fake_pota.c`.
- `tools/test_tx_paths.py`: no `app/pota*.c` names a transmit path;
  `pota_tune_to` tunes by `radio_request()`; the library is called from
  `pota_card.c` alone, which names no transmit, tuning, setting or network
  call.
- `src/tests/test_menu_nav.c`: the DIGITAL row, the way back, the name.
- `tools/test_release.py`, `tools/test_shackbox_setup.py`: the folder is
  private.
- Simulator: `sim/scripts/pota.txt`, with a made-up `PARKS.CSV` (park to
  park, a two-fer, the names; the card is an image in memory made
  from `sim/card` at each start, so the logging there writes nothing to disk).

**Not tested:** anything on a real radio (the card writes, the tuning, the
touch areas on the real panel, the GPS's time), and anything on a network.
