# cloud/winlink-lib: finishing the Winlink library

Branch `cloud/winlink-lib` (cloud session, 2026-12-21), from master
af431b9a. Library and C interface only: no firmware, site or CLAUDE.md
changes. Not merged. Builds on `crates/winlink` from `cloud/winlink`
(docs/cloud/winlink.md), which already had the B2F session, LZHUF, the
message format, secure login and the CMS telnet login.

## What was built

- **Secrets wiped for real** (`src/zero.rs`): `wipe`/`wipe_u32` use
  volatile writes and a compiler fence (a plain `fill(0)` before a buffer
  dies is a dead store the optimiser may drop). `Secret<N>` holds a lent
  password and clears itself on every way out of a function. The session's
  password copies (client and gateway roles), the `;PR:` answer and the
  MD5 state (now cleared in `Drop`, including the block copies) use them.
- **Message compose/parse** (`src/message.rs`): `crlf()` makes every body
  line ending CRLF; `Date::parse` also reads `YYYY.MM.DD HH:MM`,
  `YYYY-MM-DD HH:MM` and `YYYYMMDDHHMMSS` (forms seen on the air, from
  wl2k-go's tests); `Date::text`; `precedence()` reads the `//WL2K Z/O/P/R`
  marks.
- **Outbox and inbox on the card** (`src/mailbox.rs`, layout in
  docs/WINLINK_CARD.md): `\SHACKBOX\WINLINK\INDEX.A` / `INDEX.B` (two
  copies written in turn, CRC-32, generation) and `MSGnnn.B2` per message
  (B2 compressed, 8.3 names). States draft, outbox, sent, unread, read,
  partial (being received, resumed next session), recovered (found after
  both index copies were lost). The index in RAM is lent by the caller
  (160 bytes a slot). The library decides; the firmware does the file
  I/O through four callbacks (`CardFs`: read, write-at-offset, size,
  remove). The mailbox is the session's `Store`: outbox order by
  precedence, then size, then age; duplicate MIDs rejected; a full inbox
  or a message over the size cap (default 120 000 compressed bytes)
  deferred; a partial message resumed with `FS !offset`. Mount checks
  every file's length, removes stray files of free slots, rewrites a bad
  index copy, and on a lost index lists the files found as recovered
  (`recover` reads one back as a draft) instead of deleting anything. A
  card write error leaves RAM and card agreeing.
- **C interface** (`sbx_wlbox_*` in `include/shackbox_winlink.h`,
  `src/winlink_if.rs`): mount/unmount with caller-lent index RAM, a
  password lender, `sbx_wlbox_use(1)` to run `sbx_wl_*` and `sbx_wlcms_*`
  sessions on the mailbox instead of the store callbacks, add, info, find,
  count, sending order, draft/outbox, read/unread, delete, read back,
  summarize, recover. The 20 KB LZHUF work area is the existing one.

## Tests that ran (all pass, 2026-12-21, this container)

- `cargo test -p winlink --release`: 23 unit, 3 fuzz, 5 links, 8 LZHUF,
  7 mailbox, 7 recorded, 3 secrets, 17 session, 12 telnet (85).
  - **Recorded exchanges** (`tests/recorded.rs`): wl2k-go's CMS transcript
    and scripted CMS sessions (greeting with a line to ignore; the
    recorded proposal and its `F> 3b` checksum, deferred, then `FQ`
    without turnover; CMS v4 `;PM:`/`;WARNING:` lines), the published
    login vector on the wire, the CMS's login-failure line, the recorded
    `FS` answer lines and F6FBB's `FS -+=`, and a timeout in every waiting
    state (handshake, waiting for an answer, waiting for proposals,
    receiving half way: the bytes are kept for a resume, nothing claimed
    received or sent).
  - **Passwords** (`tests/secrets.rs`): with an obviously fake password,
    a good and a refused login, both roles: never on the link, in any
    event, state or error text, or in a stored message; a dropped
    `Secret` reads back as zeros; no password lent is a clean failure.
    `tests/mailbox.rs` and the C test also check the card files.
  - **Fuzz** (`tests/fuzz.rs`): 400 random compose/parse/compress round
    trips with 0..3 attachments and CRLF bodies; every too-small output
    buffer refused; header injection refused; 60 000 random and mutated
    inputs into the message, proposal, answer and date parsers.
  - **Mailbox** (`tests/mailbox.rs`): layout and 8.3 names, every state
    change, sending order, a session both ways through the card (two
    messages up, one down, summarize, read, delete), full inbox deferred,
    a held MID rejected, card write errors, every 7th byte of either index
    copy flipped, both copies bad (recovered, then read back as drafts),
    too little RAM lent, a short message file, 300 junk index files, and a
    **power cut at each of the 395 card writes** of a working day (four
    messages written, a session both ways, read, delete), each followed by
    a remount (nothing acknowledged lost, nothing deleted comes back,
    every listed message decompresses, a second mount finds nothing to
    fix) and a second session that sends every outbox message and gets
    the inbox message whole (resumed or again).
- `make -C crates/shackbox-ffi/c test`: all host C tests, including the
  new `test_wlbox` (RAM card behind the callbacks; add, a session on the
  mailbox against a hand-written gateway, receive, summarize, read,
  remount, capacity refusal; the password never on the card) and the
  existing `test_winlink` (its password changed to the fake word).
- `abi_guard`: passes (no float or double in the new header or Rust).
- `cargo clippy --workspace --all-targets -- -D warnings`: clean.
- Workspace and ARM numbers: see "Checks" below.

## Card layout

docs/WINLINK_CARD.md (folder, file names, index header and record bytes,
the write order and what each power cut leaves).

## Passwords and the telnet / HTTPS question (for Bruce)

- The account password is lent by the caller only when a gateway sends a
  `;PQ:` challenge, used to compute the 8-digit `;PR:` answer
  (MD5 of challenge, password and the protocol salt) and wiped. It never
  crosses the link, is never written to the card, logged or put in an
  error string. Test passwords are fake (`test-not-a-password`; wl2k-go's
  published vector word `FOOBAR` for the known answer).
- CMS telnet (port 8772, in clear) carries no secret: its login is the
  call sign and the public access code `CMSTelnet`; the account password
  is only proved by the challenge answer, which is useless without that
  session's challenge. So it does not conflict with "HTTPS only for
  secrets", and CLAUDE.md already records CMS telnet in clear as OK.
- What *would* conflict: anything that sends the account password itself
  or a Winlink API key (the web API in `crates/wlgw`) over the network.
  This branch adds no such path; those must be HTTPS-only (not built
  here; there is no network code in the library).
- One residual: the 8-digit answer is seen in clear on telnet and on air
  (as on every Winlink client). Recorded with its challenge it could be
  tried against the password offline. That is how the protocol works;
  noted, not something the library can change.

## What the firmware must do

1. A `sd_paths` entry for `\SHACKBOX\WINLINK` (made at start like the
   other folders) and the four `sbx_wlbox_fs_ops` callbacks on its FAT
   code. `write` must leave the file exactly `offset + len` long and be on
   the card when it returns (the big-app-put streamed write is a model).
   `size` must answer -1 for a missing file.
2. Lend the index RAM (64 slots = 10 240 bytes, or fewer) for as long as
   the Winlink page is open (heap while open, like the other pages).
3. `sbx_wlbox_mount` when the page opens; show the report (damaged,
   recovered) to the operator; offer `sbx_wlbox_recover` for recovered
   messages.
4. Compose page: `sbx_wl_msg_*` into a buffer, then `sbx_wlbox_add` as
   draft or outbox. Read page: `sbx_wlbox_read`. After each
   `SBX_WL_EV_RECEIVED`, `sbx_wlbox_summarize` for the list.
5. Before a session: `sbx_wlbox_set_password` (from the password typed on
   the radio, RAM only), `sbx_wlbox_use(1)`, then the existing
   `sbx_wl_*` / `sbx_wlcms_*` calls. The password buffer is the
   firmware's: clear it when the operator leaves the page.
6. Buffers: a compressed buffer and a plain buffer as big as the largest
   message allowed (the cap is `sbx_wlbox_set_max`; 120 000 by default is
   more than the ARM page will want: set it to what the buffers allow).

## Not done

- **Never against a real gateway, Winlink Express or Pat**: the recorded
  examples are wl2k-go's transcript and scripts, not a capture of our own
  session with a real CMS. Nothing was sent anywhere.
- MIME word-encoded subjects and file names (`=?ISO-8859-1?q?...?=`),
  RFC 5322 date forms, `;PM:` pending-message display, gzip (`FD`)
  proposals: not read or written (unchanged from cloud/winlink).
- No folder listing callback: a file left in a slot above the lent slot
  count is not seen; files are only ever named `MSG000..999.B2`.
- The card mailbox has one folder for everything (no per-account boxes,
  no archive folder); sent messages stay until deleted.
- No timing or RAM measured on the radio; no firmware glue, page or
  screen.

## Checks (run 2026-12-21 in this container)

- `cargo test --workspace --release`: 2040 passed, 0 failed, 31 ignored.
- `cargo clippy --workspace --all-targets -- -D warnings`: clean.
- `make -C crates/shackbox-ffi/c test OPEN705=<clone of va3bpf/Open705
  develop>`: every C test passes, `test_wlbox` included (`test_host`
  needs Open705's `modes.h`; a shallow clone was used for the header only).
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  clean. RAM from `llvm-nm` on the ARM library: `winlink_if::G` 3416
  bytes `.bss` (session, message writer, CMS login, mailbox handle) and
  `winlink_if::WORK` 20 572 bytes `.bss` (LZHUF work area, shared); the
  mailbox index is not static: the caller lends 160 bytes a slot. Mailbox
  code about 15.8 KB. Nothing in `.data`. Not measured on the radio.
- After the clean-up commit below, `cargo clippy` and `cargo test
  --release -p shackbox-ffi -p winlink` (247 passed, 0 failed) and the
  three Winlink C tests were run again; the whole workspace was not run
  again (the clean-up only undid formatting).
- Not run: anything on a radio, against a real CMS, RMS, Pat or Winlink
  Express.

## Note for the merge (Bruce)

Commit 77b823f3 on this branch wrongly added a 37 MB host test binary
(`crates/shackbox-ffi/c/test_wlbox`) and rustfmt changes to about 75
unrelated `shackbox-ffi` files; the next commit removes both and ignores
the binary. The blob stays in this branch's history (no force-push
without your OK): **squash-merge this branch** so it never reaches
master, or say so and the branch can be rewritten.
