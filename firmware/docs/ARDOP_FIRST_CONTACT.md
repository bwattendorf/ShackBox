# ARDOP: the bench, then the first Winlink gateway

For the owner. Two parts: **A**, two stations on the bench into dummy loads
(about an hour), then **B**, one real gateway on the air. Part B only when
every box of part A is ticked. Nothing here has been done yet: our ARDOP has
talked to itself and to ardopcf's own audio on a PC, never to a station.

Stop at any time with **STOP** on the page. It ends the transmission at once,
without the station ID: say or key your call yourself then.

## Before both parts

- 13.8 V supply, your call set (SET > My Station), Transmit OFF.
- Both card apps on the card: ARDOP.BIN and WINLINK.BIN.
- You are at the radio for every transmission. Transmit OFF when you leave.
- A log running: console `log`, or the log on the card.

## Part A: two stations on the bench

You need a second HF radio with a PC and **ardopcf** on it. (Our ARDOP never
answers a call, so a second IC-705 cannot be the far station.)

1. The IC-705 on its own 50 ohm dummy load, the second radio on its own.
   Never a cable from one antenna socket to the other. A metre apart they
   usually hear each other through the loads; if not, move them closer.
2. Both on the same dial frequency, USB, for example 14.105 MHz. The second
   radio at its lowest power.
3. ardopcf: its own call (not yours), LISTEN on, its receive level set.
4. IC-705: PACKET > ARDOP. The page says "ARDOP: idle, receiving".
   **Key the second radio first** (an ID or a test frame from ardopcf): the
   "Heard" count goes up. If not, fix that before you go on.
5. CALL: the call that you gave ardopcf. Bandwidth key: 500.
6. Transmit ON, then CONNECT.

What the page should show, in this order:

| Page | What happens |
|---|---|
| ARDOP: listening before the call | 3 seconds at most on a clear frequency; none if the page was open a while |
| ARDOP: calling, ON THE AIR | your call in CW, then the call frame. Up to 10 calls, with a pause after each |
| ARDOP: connected | ardopcf answered; "Your session: up to 240 frames an hour" |
| ARDOP: ending | after DISC: one short frame, then your call in CW |
| ARDOP: idle, "Session over" | done |

Measure and tick:

- [ ] **Clean signal.** tinySA through the 50 dB attenuator, whose loss you
      measured first. At BW 500 the signal is about 500 Hz wide, and it is at
      least 40 dB down 500 Hz outside its edges. Send some data from both sides:
      the faster frames (PSK, 16QAM) are the ones that splatter. If they do,
      turn the power down and write down where it became clean.
- [ ] **No long key-down.** Every "TX on ... TX off" in the log is under 9 s.
- [ ] **Turn-around.** ardopcf gets the answer to each frame the first time.
      Repeats at a strong signal mean that one side answers too early or too
      late: send us both logs.
- [ ] **Data both ways**, a few lines each.
- [ ] **Each width**: 200, 500, 1000, 2000. ardopcf set narrower than asked:
      the link uses the narrower one.
- [ ] **The far station ends it** (DISCONNECT at ardopcf): the IC-705 answers,
      sends its CW call and goes to idle with "Session over".
- [ ] **The far station goes away** (ardopcf closed): "Nothing heard for 2
      minutes", transmitter off.
- [ ] **No answer** (a call nobody has): 10 calls, then "No answer to the
      calls".
- [ ] **Somebody there**: the second radio talks or sends a carrier, then
      CONNECT: "frequency in use, waiting", nothing sent, and after 30 seconds
      "Not called: the frequency is in use". He stops: the call about 3 seconds
      later. ANYWAY (the bandwidth key): the call at once.
- [ ] **Nobody there**: it does not say "frequency in use" on noise alone. If it
      does, write down the band, the S-meter and the filter for us.
- [ ] **STOP** while ON THE AIR: off at once.
- [ ] **EXIT** while connected: it ends in order (20 s at most), then
      ShackBox comes back.
- [ ] **Ten minutes connected**: your call in CW again before 10 minutes.

If the PC also has a Winlink program that can answer over ardopcf, do one mail
each way now, as in part B from step 5. This was not tried by us.

Transmit OFF.

## Part B: the first gateway

First get one mail session over **Wi-Fi** to work (WINLINK, ROUTE: CMS over
Wi-Fi, PASS, CONNECT). It uses the same login and password without a
transmission, so a wrong password is found there and not on the air.

1. **Pick the gateway.** PACKET > WL GW, MODE until the key says ARDOP. Take
   one that you can reach at this time of day: 100 to 800 km on 40 m by day
   is a good start. Touch its row: the receiver goes to its dial frequency.
   Write down its call **with** the number after the dash.
2. **Listen for two minutes.** The radio listens for 3 seconds before it calls,
   but it cannot hear everybody: your ears come first. Is the frequency free? ARDOP sounds like short
   bursts. If someone is there, wait or take another. Check that you may send
   digital modes of that width on that frequency.
3. **Antenna and SWR.** Tune on a free frequency, then back to the gateway.
   Full power is fine if part A said so.
4. PACKET > ARDOP: bandwidth **500** to start (EXIT keeps it). Many gateways
   scan several frequencies, so they may need several calls to notice you.
5. PACKET > WINLINK. NEW: a short message to yourself. Then ROUTE until the
   line says "ARDOP 500 Hz to", and type the gateway's call. PASS.
6. Transmit ON, then **CONNECT**, and watch the top line:

| The line | What happens | About (our estimate) |
|---|---|---|
| Connecting: Calling (call) on ARDOP | CW call, then calls with pauses | up to a minute |
| Logging in: Connected: logging in | the gateway passes you to Winlink | 10 to 60 s |
| Mail: Sending, or Receiving, with the bit/s | the mail; the second line counts the bytes | 1 to 5 min |
| Done: 1 sent, 0 received | then the end of the link and your call in CW | 10 s |

7. Transmit OFF. Look for your message by another way (webmail or Wi-Fi).

If it does not work:

| The line | What to do |
|---|---|
| Failed: ARDOP: no answer | not heard, or the gateway was on another frequency of its scan. Try again two or three times, then another gateway |
| ARDOP: frequency in use, waiting | the radio hears somebody, or a noise that looks like it. Wait; ANYWAY calls at once if you are sure |
| Failed: ARDOP: not called, the frequency is in use | 30 seconds of that. Another gateway or a later time |
| Failed: ARDOP: the gateway is busy | it serves someone else. Wait 5 minutes |
| Failed: ARDOP: the gateway refused the bandwidth | set the other width on the ARDOP page |
| Failed: Login refused | the password. Do not try again on the air: fix it over Wi-Fi |
| Failed: Connection lost: nothing heard for 2 minutes | the path faded. Try later. A message that was cut off is sent again whole |

**Keep the first mails small.** The hour's limit of 240 frames lasts for about
11 to 16 minutes of a busy session, which is roughly 4 KB on a poor path and
60 KB on a good one. Near the limit the radio ends the link in order, with
its ID. The mail that was not finished waits.

Send us after the first try, good or bad: the log, the gateway's call, the
time in UTC, the frequency, the S-meter, and what the line said.
