# Two receivers in the app kit: proposal

For the laptop session that builds the kit (batch 0 of
`docs/APP_PLATFORM_PLAN.md`). Written 2026-12-25 on `port-ic7110`. Nothing under
`firmware/src/apps/kit` was changed. The rules below exist as a tested model in
`crates/receivers`; where this page and the model differ, the model is right.

On `beta4` (bfc66a7c) the kit has no tune, S-meter or audio call yet, so naming
the receiver now costs nothing. Adding it later means changing every app.

## The calls

```c
#define APP_RX_MAIN 0
#define APP_RX_SUB  1

int app_rx_count(void);                       /* 1 on the IC-705, 2 on the IC-7110 */
int app_rx_tune(int rx, uint32_t hz, uint8_t mode, uint8_t filter, uint8_t data);
int app_rx_get(int rx, struct app_tuning *out);
int app_rx_s_meter(int rx);                   /* a level, or negative: no reading now */
int app_rx_silent(int rx);                    /* 0 heard; else why it is silent */
int app_audio_listen(int rx, app_audio_fn fn, void *arg);
void app_audio_stop(app_audio_fn fn, void *arg);
```

They return 0 or a refusal. Transmit stays `gen_tx`, with one argument more:
the receiver the app works on.

## The rules

1. **A receiver that is not there is refused.** Never use Main instead: an app
   that meant Sub would move the operator's own frequency.
2. **Tuning one leaves the other.** The tuned one's S-meter reading is dropped
   until a new one comes.
3. **A silent receiver gives nothing**: no reading, no samples. Not zeros, and
   not the other receiver's. The app shows a dash.
4. **Same side of the radio: Sub is silent, and that is not an error.** It keeps
   its place and comes back when Main moves. On the IC-7110 the sides are
   HF/50/70 MHz and 144/430 MHz.
5. **One digital-voice decoder: Main has it.**
6. **While transmitting, treat every receiver as silent** unless the radio is
   known to do better. Icom does not say whether the IC-7110's Sub band keeps
   hearing.
7. **One transmit path.** The app names its receiver; if that is not the one
   that transmits, the answer is no and tx_guard is not even asked. Without this
   rule an APRS app on Sub (144.390) would key the radio on Main (14.074).
8. **tx_guard is always asked, about the transmit frequency**, split included.
9. **The kit has no call to choose which receiver transmits.** That is the base
   radio's. On the IC-7110 it is always Main.
10. **While transmitting**, tuning the transmitting receiver, swapping Main and
    Sub, and changing split are refused. Ending a transmission always works.

## The launch block

TUNE is planned as `u32 hz, u8 mode, u8 filter, u8 data-mode` (7 bytes). Add
`u8 receiver` **at the end**, as byte 8:

- an old app reads its 7 bytes and works as before;
- a 7-byte record from an old APP.BIN means receiver 0;
- a record for a receiver this radio lacks is ignored whole.

The OUT tag TUNED should carry the same 8 bytes.

## `struct app_def`

`void (*audio_sample)(int16_t s)` has no receiver in it. Keep it for the three
apps that use it, meaning Main, and give new apps `app_audio_listen`.

## For the laptop session

Keep this as a table test in C too: the same cases as
`crates/receivers/tests/rules.rs`, run on the kit with `app_rx_count()` faked as
1 and as 2. On the IC-705 every rule for Sub must be a refusal.
