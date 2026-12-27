# RC1 job 20 — Research with an answer

Branch `cloud/rc1-20-research`, from `cloud/b4-rc-next`, 2026-12-26.
A cloud session with no radio. **Job 20 is research only: no code.** Five
questions, one document each, each with an answer up front. Nothing here
keys a radio, changes a setting, adds a settings byte, or touches
`tx_guard`, `drivers/radio.c`'s keying, the watchdog, the band plans or any
lock.

## What is built

Five research documents under `docs/`, each grounded in ShackBox's own
firmware docs and in published standards (no GPL source read, no Icom
package/manual text quoted):

1. **`docs/PACKET_9600_RESEARCH.md`** — 9600-baud packet: does the receive
   path pass it? **Answer: yes at the symbol rate** — the flat 24 kHz
   digital discriminator feed is the right feed for direct-FSK
   (G3RUH/K9NG) 9600 — **but the 12.5 kHz channel is marginal** (energy to
   ±7 kHz, the same limit AIS already hits). Robust copy needs a wider
   channel (widen `armlink.c`'s low-pass for a packet page, or the main
   receiver's 48 kHz I/Q, or the FPGA wide stream). A receive decoder is
   SHARC/ARM only, **no FPGA work**. Transmit is a new TX path for the
   laptop + Bruce; not built.
2. **`docs/WEB_HTTPS_RESEARCH.md`** — talking from the web page: what an
   HTTPS page on the radio needs. **Answer:** a browser gives the mic only
   in a secure context, so the radio must serve its page over HTTPS — a
   server-side TLS socket on the CC3120-class Wi-Fi module (`SL_SEC_SOCKET`,
   `SL_SO_SECMETHOD`, a per-radio key/cert in the module's flash), plus the
   per-OS browser-trust steps. **First step: prove the NWP's TLS server
   socket on the radio.** Same server also encrypts Web PTT and the login.
   Kept apart from `WEB_MIC_DV.md` (the full feature); this doc is the HTTPS
   piece.
3. **`docs/TUNER_AH705_RESEARCH.md`** — the AH-705 tuner's link from
   published facts. **Answer:** stock starts it by holding [TUNER] (~1 s) or
   PTT Start (AUTO TUNE is CW zero-beat, not the tuner); the link is a
   **serial data link** over the [TUNER] cable (Tune Memory recall proves
   it), 5–10 W tune power. **The one missing fact is electrical — the jack's
   wires and byte sequence are untraced** (`TX_SAFETY.md` 1.10 OPEN); tracing
   is a bench step. Start stays research-only; building it is a laptop +
   Bruce TX path with its own power clamp (AH-705's 10 W max).
4. **`docs/ISB_TX_RESEARCH.md`** — ISB transmit, what it would take.
   **Answer: feasible but not small.** The modulator exists
   (`crates/sideband` ISB `Tx`), and the `tx_guard` pattern exists (DSB-SC
   transmit already counts the emission both sides). The real new work is
   **two independent transmit audio sources** (the firmware's transmit audio
   is single-source today). ISB receive ships; ISB transmit stays refused
   (`TXG_RX_ONLY`) for rc.1. A laptop + Bruce TX path, a good beta.4 item.
5. **`docs/RX_POWER_SAVE_RESEARCH.md`** — receiver power save, what it would
   take. **Answer:** sleep (backlight, peripherals, ARM idle) ships;
   **duty-cycling the receiver (stock's Power Saver) is not built because
   stock's words are only partly known** — the cadence and the `00`/`01`
   status bits are traced in `DSP.md`, but not what the asleep phase gates
   or how much current it saves. **The blocker is a bench current
   measurement.** Keep out of rc.1; beta.4. (Note the WFI-vs-`ticks()`
   lesson for whoever builds it.)

`docs/IDEAS.md` status lines for the five items (9600 packet, web mic,
AH-705 tuner #124, DSB/ISB #115, sleep/receiver power save #127) now point
at these docs.

## Test results, with counts

- No code changed, so no new tests and no build. (The cloud cannot do the
  ARM build anyway; this job adds no C or Rust.)
- `node tools/site_test/test_ideas.mjs`: **1258 checks, 2 failed** — both
  failures are **pre-existing on `cloud/b4-rc-next`** (two IDEAS headings
  whose lines are expected in CLAUDE.md:
  `#stocks-transmit-protections-all-of-them-release-blocker` and
  `#call-alert-somebody-is-calling-you-in-every-digital-voice-mode`). Ran
  the same test on the base (git stash) before my edits: identical 1258/2.
  My IDEAS.md edits add pointer text inside existing items only (no new
  headings, no site index change), so the count is unchanged. Not fixed here
  (out of job 20's scope; fixing them would mean a CLAUDE.md edit, which the
  rules and job scope forbid).

## What is not done (on purpose)

- No code: no decoder, no HTTPS server, no tuner driver, no ISB transmit, no
  receiver duty-cycle. Job 20 is research; each of those is a separate build
  job, and the ones that key the radio (9600 transmit, AH-705 start, ISB
  transmit) are laptop + Bruce work for the safety review.
- The manual (`docs/MANUAL.md`) is **not changed**: job 20 builds no
  user-facing feature, so there is nothing new for a user to do. (The job's
  "update the manual" rule has no target here; noted so the merge knows it
  was considered, not forgotten.)
- No settings bytes used (`pad_j20` in `firmware/src/rtos/settings.h` is
  untouched); research needs none.

## What must be checked on the radio

Nothing in this job runs on a radio (it is research). Each research doc ends
with the radio/bench checks the *future build* of that item would need; the
two that gate a whole feature are:

- **AH-705:** trace the [TUNER] jack's wires and byte sequence on the bench
  (the one OPEN fact in `TX_SAFETY.md` 1.10) before any tuner-start code.
- **Receiver power save:** measure the receive current, battery, with
  stock's Power Saver OFF vs Auto short/medium/long, before copying it.

And, for the web-mic path: **prove the Wi-Fi module's TLS server socket on
the radio** (one port-443 socket, a test key, one page, measure RAM and the
NWP's connection limit) before any HTTPS work.

## What the merge needs

- Just the five `docs/*_RESEARCH.md` and the `docs/IDEAS.md` pointer edits.
  No build, no card, no test harness beyond the (pre-existing) doc checks.
- Branch pushed: `cloud/rc1-20-research`. Commits authored `local
  <local@localhost>`. No push to `cloud/b4-rc-next`/`main`, no PR.
