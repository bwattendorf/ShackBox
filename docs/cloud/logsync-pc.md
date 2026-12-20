# cloud/logsync-pc: the PC companion for log sync

Cloud session, 2026-12-20. No radio; everything below ran on a Windows 11
PC against a simulated radio. Not merged: Bruce's local session reviews
and merges. Nothing here touches firmware/, and nothing was sent to any
service: every upload test used a fake sender, and the one real-curl test
only talks to a closed port on the same machine.

## What was built

`tools/shackbox-sync` (a std workspace member; library + the
`shackbox-sync` program; the `no_std` crates are untouched and the ARM
build does not include it). On top of `crates/awards` (sync frames,
pairing keys, export, LoTW report, upload bodies).

- **Pairing** (`shackbox-sync pair --code NNNNNN`): waits for the radio,
  proves the one-time code (PAIR), checks the radio's PAIRED proof, and
  only then keeps the pairing key in `pairing.txt`; prints the key's
  fingerprint for the operator to compare with the radio's screen. A
  wrong code, a radio not pairing, or a PAIRED proof under another key
  pairs nothing.
- **Pull** (`shackbox-sync listen [--once]`): HELLO from the paired radio
  only (radio id checked), AUTH, then REQUEST / RECORDS / ACK in pieces
  (setting `chunk`). Each RECORDS frame is checked whole before anything
  is kept (tag and replay by the awards `Receiver`; ADIF and numbers by
  `session::check_records`), appended to `log.adi` and flushed to the
  disk, and only then acknowledged. Contacts the PC already has are
  skipped, never stored twice; a radio that keeps resending is dropped
  after three stale frames. If a link dropped after the PC stored a frame
  but before the ACK arrived, the next session sends the radio one ACK
  with the PC's marker. A stop between writing the log and the state file
  is recovered at start (marker from the log itself; a record cut short at
  the end is dropped). The PC-side choices are in `docs/LOGSYNC.md` 5.1.
- **Confirmations back**: a LoTW QSL report (`shackbox-sync lotw-report
  --file F`, or fetched with `--send`) is applied to the pulled log with
  `awards::sync::lotw`; each contact it newly confirms is queued and sent
  to the radio as CONFIRM at the end of the next session (255 a frame),
  counted delivered only when the radio answers DONE; the report's
  `APP_LoTW_LASTQSL` is kept to ask from next time.
- **LoTW through TQSL** (`shackbox-sync upload lotw`): the contacts above
  the LoTW marker go to `lotw/shackbox-<first>-<last>.adi` (records as the
  radio sent them, under an ADIF header) and the operator's own TQSL runs
  `-x -d -a compliant -l <tqsl_location> -u <file>` (paths in
  `config.txt`). No password is passed. Status 0, 8 and 9 move the marker;
  3 and 11 are "try later"; the rest stop with TQSL's "Final Status" line.
- **Club Log, QRZ Logbook, eQSL** (`shackbox-sync upload clublog qrz
  eqsl`): request bodies from the awards crate for Club Log (real-time,
  one contact a request) and QRZ (INSERT, never REPLACE, User-Agent
  `ShackBox/<version>`); eQSL as one `multipart/form-data` file upload
  (field `Filename`, `shackbox.adi`, login in the ADIF header) as eQSL's
  ImportADIF.txt describes, so its password is in the body, not the
  address. Each service has its own marker, moves only on an answer that
  takes (or refuses for content) its contacts, and stops at the first
  "not now" (Club Log 403/500, QRZ FAIL other than a duplicate, eQSL
  Error lines or a page without eQSL's reply marker, any send failure).
  A pause between requests (setting `pace_ms`, default 1000 ms).
- **Dry run by default**: without `--send`, `upload` prints each request
  (and the TQSL command line) with every secret masked (as written and
  URL-encoded; the eQSL password's ADIF length too) and changes nothing.
  `--send` sends through the system's `curl`, which gets the address,
  headers and body on its standard input (`curl --config -`), never on
  its command line, and is limited to HTTPS (`proto = "=https"`).
- **Secrets**: `secrets.txt` in the companion's own folder
  (`%APPDATA%\ShackBox\sync`, `~/.config/shackbox-sync`, `--home`, or
  `--secrets FILE`), never in the repo. Held in `Secret` (Debug prints
  `***`, no Display); errors name the line, never the value; the pairing
  key's Debug is masked; files are written whole (temporary file, flush,
  rename) and owner-only on Unix.
- **Simulated radio** (`shackbox_sync::sim::SimRadio`): the radio's side
  built from the same awards functions the firmware will use, with
  faults: drop after frame n, frame n cut in half, frame n replayed, the
  n-th answer (or every answer) from contact 1 again, malformed ADIF in
  frame n, no DONE answer, a PAIRED proof under the wrong key.
- `fake-tqsl`: a test stand-in for TQSL (copies the documented outside
  behaviour; signs nothing).

## Tests that ran (all pass)

`cargo test -p shackbox-sync`: 32 tests, 0 failed (run three times for
the TCP tests: same). `cargo clippy -p shackbox-sync --all-targets`: no
warnings; `cargo fmt` clean. Workspace checks: see the end of this
section.

- `tests/sync.rs` (17), simulated radio over real TCP on 127.0.0.1:
  - pairing: same key both sides, code used once (a second PAIR refused),
    pairing Debug never shows the key; a wrong code pairs nothing; a
    PAIRED proof under another key is refused.
  - a pull of 40 contacts in 512-byte pieces (more than 3 frames): each
    stored once, in order, radio marker 40; a second session asks for
    nothing; 5 more logged on the radio: only those come; the records are
    kept as the radio wrote them; a reopened store keeps its marker.
  - dropped link after every frame of a 30-contact pull (each case
    resumed to the end): no gap, no repeat, the radio's marker never above
    the PC's, and after resuming both at 30.
  - a frame cut in half at every frame: nothing of it kept; resume.
  - a replayed frame (frames 1-3): refused as a replay; nothing stored
    twice; resume.
  - contacts resent in a new frame: skipped (counted), all 30 once; a
    radio that only resends: dropped after three stale frames.
  - malformed ADIF, 11 kinds (not ADIF, empty, no `<EOR>`, cut
    mid-record, a length past the end, no number, no call, a number
    outside the frame, out of order, a repeated number, last number not
    the frame's): the whole frame refused, the radio gets ERROR 1, nothing
    stored, then the pull resumes and completes.
  - `check_records` on 20000 randomly corrupted and cut frames: no panic.
  - a stop between log and state file (state rewound, half a record at
    the end of the log): marker recovered, the half record dropped, the
    pull carries on without doubles. A log out of order is reported.
  - confirmations: the radio closes without answering DONE, so they stay
    queued; the next session delivers them (bits on the radio's
    contacts); delivered ones are not queued again; 400 at once (two
    CONFIRM frames).
  - another radio id, a radio paired with another PC since (closes at
    AUTH), a radio that says it is not paired: all refused, nothing stored.
  - the program itself: `pair --code` then `listen --once` against the
    simulated radio (fingerprint printed matches the radio's key; 25
    contacts stored).
- `tests/upload.rs` (15):
  - Club Log: one contact a request, every form field right, the ADIF one
    record; answers OK/Duplicate/Modified/400/403: marker at 4 (the 403
    contact not counted), nothing sent after the 403, kept on disk; a 500
    and a failed send move nothing; missing secret named.
  - QRZ: INSERT, the key, no OPTION=REPLACE, the User-Agent; OK,
    duplicate FAIL (taken), "invalid api key" FAIL (stop); non-200 and an
    answer without RESULT stop.
  - eQSL: one multipart request, boundary and file field, the login in
    the ADIF header, five records; reply pages: "Result: 2 out of 4",
    duplicate warnings accepted, a Bad Mode warning listed, Error lines,
    "down", HTTP 503 and a page without eQSL's marker stop; through
    `execute` the marker moves only on a good reply.
  - masking: no secret (as written or URL-encoded) in any printed request,
    including the LoTW report address; Debug of the secrets masked.
  - curl: the config carries the address, User-Agent, `data-raw` and
    `proto "=https"`; quotes, backslashes and line breaks escaped (a body
    cannot add an option); bytes curl's config cannot carry are refused;
    curl's output split into body and status. With the system's real
    curl (8.x on this PC): our config is read (a connection error to a
    closed local port, not a config error) and plain http is refused; no
    secret in its errors.
  - TQSL through `fake-tqsl`: exactly the documented options, `-u` only
    for an upload, never `-p`; the file holds contacts 4-7 above a marker
    of 3; nothing new, no file; no location or no TQSL: refused before
    running; status codes 0-4, 8, 9, 11 and 42 mapped to "handed over"
    and "try later".
  - LoTW report: 3 confirmations, 2 matched and queued, 1 unmatched, the
    last-QSL date kept; applied again or after delivery queues nothing; a
    login page is refused.
  - settings and secrets files: values checked, unknown names refused,
    errors never echo a value.
  - the program: `upload lotw clublog qrz eqsl` without `--send` prints
    masked requests and the TQSL line, runs nothing, changes no file;
    `lotw-report` without `--send` prints the masked request; `upload
    clublog --send` with curl missing stops with "not sent" and moves
    nothing; `upload lotw --send` through `fake-tqsl` moves the LoTW
    marker; `lotw-report --file` queues 2 for the radio.
- Workspace: a `cargo test --workspace --release` run was cut off when
  the laptop's session restarted (in the sstv tests). The 151 test
  binaries that had finished gave 1201 passed, 0 failed, 26 ignored (the
  real-audio surveys). The crates it had not reached (sstv, tz, track,
  voicemem, vara, webptt, wefax, winlink, wlgw, wspr, xara-*) and the
  ARM build of `shackbox-ffi` and workspace clippy were then stopped
  because the laptop ran out of memory (rules since: build `-j1`, this
  crate only). None of those crates changed on this branch; the merge
  step runs the full suite.
- `cargo test -p shackbox-sync --release -j1`: 32 passed, 0 failed;
  `cargo clippy -p shackbox-sync --all-targets -j1`: no warnings.

## Each service's terms that matter

- **LoTW / TQSL** (ARRL): LoTW takes only logs signed with the operator's
  own Callsign Certificate, which stays in TQSL; the companion only runs
  TQSL's documented command line (lotw.arrl.org/lotw-help/cmdline/, read
  2026-12-20). The LoTW report interface takes the login and password in
  the address (that is LoTW's design); the companion never prints it
  unmasked. Re-read ARRL's LoTW terms before the first real use.
- **Club Log**: `realtime.php` is for contacts as they are made, one
  record a request; `putlogs.php` is for batches, and help-desk search
  snippets say sending small files to it repeatedly can get the address
  blocked. A program needs its own API key, issued by Club Log on request
  to the developer and not to be published: ShackBox has none yet, so
  today the operator would have to supply one in `secrets.txt`. A 403
  means stop and fix the login (repeated failures can get the address
  blocked): the companion stops at once. A backlog after a trip is a
  batch, so the companion's real-time loop is the wrong interface for a
  big backlog (see Not done). Club Log's articles answered 404 to this
  session's fetch; facts are from the awards session's reading
  (2026-12-18) and search snippets.
- **QRZ Logbook**: the API key is per logbook (the operator's); inserting
  needs a QRZ subscription; requests need an identifying User-Agent
  (`ShackBox/<version>`). REPLACE can overwrite a confirmed record, so it
  is never used. QRZ's page answered 403 to this session's fetch: not
  re-read since 2026-12-18.
- **eQSL** (ImportADIF.txt, read 2026-12-20): HTTPS (the password is
  otherwise in clear); a multipart upload in field `Filename` with a file
  extension; a reply marker and Result/Warning/Error lines to read; test
  with your own test account, never the shared TEST-SWL account, and
  delete test entries afterwards. The document states no terms on
  automated use beyond describing logging programs uploading.
- **HRDLog, HamQTH, POTA, SOTA**: nothing built (POTA has no published API
  terms; SOTA needs prior approval for AI-written software).

## What the laptop (Bruce's local session) must do

- Review and merge `cloud/logsync-pc` (one new workspace member, four
  small crates from crates.io in `Cargo.lock`, only for this tool).
- The radio side, in the firmware: sync on/off (OFF by default), pairing
  page showing the code and the fingerprint, storing the pairing key
  masked like the Wi-Fi password, the PC's address (no discovery yet),
  and the protocol as in `docs/LOGSYNC.md` 5.1 (answer DONE when nothing
  is above the number asked; take an ACK of any number up to the last
  contact; answer the PC's DONE). Then a test against this program on the
  home network.
- Before any real upload: Bruce requests a Club Log API key for ShackBox
  (kept out of the repo) or decides operators bring their own; re-read
  each service's terms; a first `--send` to each service with Bruce
  watching, using a test account where one exists (eQSL asks for one).
- Check the libc/wasi licences with `cargo metadata` on Linux
  (docs/PROVENANCE.md).

## Not done

- Discovery of the PC by the radio; encryption of the frames; the
  password-authenticated pairing (the 6-digit code can still be found
  offline from a recorded pairing, as `docs/LOGSYNC.md` says).
- Club Log batch upload (`putlogs.php`): its article could not be read
  in this session. Until then a big backlog goes one request a contact,
  paced, which Club Log describes as meant for live logging.
- Confirmations from Club Log, QRZ or eQSL (only LoTW reports are read);
  award counts back to the radio (CONFIRM carries QSL bits only).
- HRDLog, HamQTH, POTA, SOTA uploads.
- A radio whose log numbering restarted (its last number below the PC's
  marker): the PC pulls nothing and says nothing about it.
- Running as a background service or tray program; Mac and Linux were
  not tried (the code has no Windows-only parts but owner-only file
  permissions are Unix-only, so on Windows the folder's own permissions
  apply).
- Nothing was sent to LoTW, Club Log, QRZ or eQSL, and nothing ran
  against a real radio or a real TQSL.
