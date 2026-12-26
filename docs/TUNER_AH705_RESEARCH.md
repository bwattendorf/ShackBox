# The AH-705 tuner's link, from published facts

RC1 job 20 research (branch `cloud/rc1-20-research`, 2026-12-26). No code.
Facts from ShackBox's own firmware docs and from Icom's published IC-705
and AH-705 instruction manuals; no Icom firmware, schematic or decoded
file was read. Nothing here keys a radio; building a tuner start is a new
transmit path for the laptop + Bruce.

## The short answer

- **How you start it (published).** On a stock IC-705 the AH-705 is a
  **manual** tuner, started two ways: holding **[TUNER]** on the FUNCTION
  screen for ~1 s (a one-off tune), or **PTT Start** (SET > Function >
  Tuner > PTT Start = ON) which tunes automatically the first time you key
  on a new frequency. While it tunes the radio **transmits a carrier** for
  2–3 s (up to ~15 s if it has to search). The IC-705's **AUTO TUNE** key is
  **not** the antenna tuner — it is CW's zero-beat (auto-tune the receiver
  to a CW signal). These are from Icom's manuals.
- **The link is a data link, not plain key lines (published behaviour).**
  The AH-705 is powered and controlled over the **same [TUNER] control cable**
  that carries the tune request; its firmware is updated over that cable
  too. So it is not a bare "START/KEY" pair; there is a serial handshake
  between radio and tuner (start, tuning, "tuned/failed", recall a stored
  setting). The IC-705 also stores per-band/per-frequency tuner settings
  ("Tune Memory"), which only a data link can carry back and forth.
- **The link's wires and bytes on the IC-705 are NOT traced** (ShackBox's
  `docs/TX_SAFETY.md` 1.10: "How stock drives the AH-705 control lines was
  **not traced** [OPEN]"; VA3BPF's IO_MAP/BOARD do not name a [TUNER] jack
  line). So ShackBox cannot start the AH-705 yet, and must not pretend to.
- **The power problem.** The AH-705 needs **5 or 10 W** to tune (10 W is its
  maximum). ShackBox's beta shipped a 1 % cap; even at the release's default
  100 % (≈10 W) a tune carrier at 5–10 W into an antenna is a real
  transmission that `tx_guard`'s rules must bless — and it is a **carrier
  into an antenna**, not a dummy load, so it is a safety decision Bruce makes,
  not a cloud default.

So: **AH-705 start stays research-only for rc.1.** The published facts are
enough to design it; the one missing fact is electrical (which [TUNER] jack
pins carry what, and the byte sequence), and that can only be traced on the
bench. #124.

## What stock does (from Icom's published manuals)

- **Tuner Select / Tuner:** SET > Function > Tuner. With an AH-705 attached
  the radio drives its relays; PTT Start ON tunes on the first key-up on a
  new frequency, OFF means you start it by hand.
- **[TUNER] (FUNCTION screen):** a short tap toggles the tuner **through/in
  line** (latches the last tuned setting); **hold ~1 s** to tune now.
- **Tune power.** The radio drops to a tuning power (the AH-705 tunes at
  5–10 W; Icom's AH-705 manual states a 10 W maximum and the ~2–3 s typical,
  ~15 s maximum tune time). A good match latches; a failure shows on screen
  and the tuner is bypassed.
- **Tune Memory / Antenna Memory:** the radio keeps the tuner's settings per
  frequency segment so re-tuning on a known frequency is near-instant — this
  is recalled over the control link, further evidence the link is data, not
  two logic levels.
- **AUTO TUNE is a different thing.** The front-panel AUTO TUNE key is CW
  receiver zero-beat (VA3BPF's `DSP.md`, the type-7 word), not the antenna
  tuner. Do not wire a tuner start to it.

## What ShackBox knows and does today

- `docs/TX_SAFETY.md` **1.10 Tuner (AH-705)**: stock has Tuner Select, AUTO
  TUNE/PTT Start, Tune Memory and Antenna Memory; the drive routine has a
  TUNE-point path and a low-power cap; **"How stock drives the AH-705
  control lines was not traced [OPEN]."**
- `docs/TX_SAFETY.md` risk table: "AH-705 tuner — Not driven. AUTO TUNE
  gated. Behaviour with an AH-705 attached under Open705 is unknown. Keep it
  disconnected." And the release gate: "The AH-705 stays disconnected until
  a tuner handshake exists."
- `docs/IDEAS.md` #124 already carries the 2026-12-23 research note (AUTO
  TUNE is zero-beat; [TUNER] held 1 s or PTT Start; 5–10 W; a data link, not
  traced). This document is the fuller write-up that note points to.
- VA3BPF's `firmware/docs/ic705/IO_MAP.md` and `BOARD.md` list the front-unit
  serial bus, the sub-CPU lines and the ACC/key lines they have traced, but
  **no [TUNER] jack line is identified**. The [TUNER] connector is a separate
  3-conductor jack on the IC-705; which RZ/A1H or sub-CPU pins reach it, and
  the byte framing on it, are unknown to this project.

## What is missing, and how to get it (bench, Bruce)

One electrical trace, receive-safe where possible:

1. **Identify the [TUNER] jack's wires.** With a stock radio and an AH-705
   (or a scope on the jack), capture the lines during a hold-[TUNER] tune:
   which conductor is the start request, which is the data (clock/data or a
   single async line), the idle levels, the voltage. This is the one fact
   `TX_SAFETY.md` 1.10 marks OPEN.
2. **Capture the byte sequence** of a full tune and of a Tune-Memory recall:
   start, "tuning", "tuned"/"failed", and the stored-setting bytes. Written
   up in our own words in a new `docs/ic705/TUNER.md`, cited here; **no Icom
   firmware or decoded data quoted.**
3. **Only then** design the start in ShackBox: a [TUNER] key that, with
   Transmit ON and the operator's own touch, asks `tx_guard` for a short
   FM/CW carrier at the tune power, drives the traced start line, reads the
   tuned/failed reply, and bypasses on failure or timeout. It is a **new
   transmit source** (its own `TXG_SRC_…`), bench-locked, and reviewed on
   the laptop + Bruce — never from a cloud session.

## Safety notes for whoever builds it

- A tuner start **transmits a carrier into an antenna** (not a dummy load)
  at 5–10 W. That is the point of it, but it means `tx_guard`'s band plan,
  SWR trip, PA protection, time-out and the Transmit switch all apply, and
  the 5–10 W tune power is **above** any reduced cap the operator may have
  set — so the tune power must be its own clamp, bounded and tested, not a
  bypass of Max TX Power. Bruce decides whether a tune carrier may exceed a
  lowered Max TX Power at all.
- The AH-705's 10 W maximum must be enforced in software before the carrier:
  never tune at more than 10 W, whatever RF POWER says.
- A tune that never gets a "tuned" reply must time out and unkey (the
  ~15 s maximum), like every other keyed action under the watchdog.
- Keep the AH-705 **disconnected** on a ShackBox radio until this exists, as
  `TX_SAFETY.md` already says.

## Sources

- Icom **IC-705** instruction / advanced manuals: Tuner (SET > Function),
  [TUNER] FUNCTION-screen key (tap = in/out, hold ~1 s = tune), PTT Start,
  Tune Memory / Antenna Memory; AUTO TUNE = CW zero-beat. Published Icom
  documentation; no firmware or schematic read.
- Icom **AH-705** instruction manual: control over the [TUNER] cable, 5–10 W
  tune power (10 W maximum), ~2–3 s typical / ~15 s maximum tune time,
  firmware updated over the same cable.
- ShackBox: `docs/TX_SAFETY.md` 1.10 and the risk/gate tables,
  `docs/IDEAS.md` #124, `firmware/docs/ic705/IO_MAP.md`,
  `firmware/docs/ic705/BOARD.md` (no [TUNER] line traced).
