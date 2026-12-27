# v1.0.0-rc.1 "First Contact": announcement drafts

**DRAFT. Post only after the release is out and its links open.** Bruce posts
these himself. Every claim is from
[the release notes](../release/v1.0.0-rc.1.md), "How this release was tested".

**Rule (Bruce, 2026-12-27):** every post says in its first lines that this is
not an Icom update, then the install risk. The first Facebook post had it only
near the end, and the group's moderator had to edit it.

## Short: X, Mastodon, Bluesky (fits 280 characters, a link counted as 23)

```
ShackBox v1.0.0-rc.1 is out: free, open firmware for the IC-705. Not an Icom update; made by a radio amateur. FT8, over 40 apps and a hotspot on the radio itself. Test release: back up first. Built on VA3BPF's Open705. 73, Bruce W1BAW

https://shackbox.app
```

## Long: Facebook, groups.io, QRZ and eHam forums

Subject, where there is one: `ShackBox v1.0.0-rc.1 "First Contact": free, open firmware for the IC-705`

```
This is NOT an Icom update. ShackBox is free firmware made by a radio amateur. Icom does not make or support it.

The first install adds a small start-up hook to the radio. If power fails during that step, the radio may not start again without repair. A first install of this release has not been tested yet on a radio that never had ShackBox. Please read the guide, make the backup, and use a full battery or steady supply.

ShackBox v1.0.0-rc.1 "First Contact" is ready for testers. It is free, open firmware for the Icom IC-705 that puts digital modes, decoders and tools on the radio itself, so you need no laptop in the field.

New since the last beta:
- Over 40 apps on the SD card, each started with a touch: RTTY, PSK, SSTV, NAVTEX, WEFAX, JS8, AIS, satellites, propagation, nets and more
- Transmit: starts OFF, and you turn it on yourself. On the bench, FT8 called CQ for 12 minutes with every call on time
- Protections for heat, supply voltage and a stuck PTT, tested on the bench (the dangerous readings were simulated)
- Better screen layouts. An automatic test on a real radio, on a build from the day before: 4,710 checks passed, 2 failed

Please know before you try it:
- This is a test release. Things may not work. Make your backup first.
- Transmit was tested on the bench only, never on the air, and only FM and FT8. Use a dummy load first.
- Do not connect an amplifier with this release.
- The app decoders are tested on a computer, but not yet with real signals. Your reports would help a lot.
- To go back to Icom's own firmware, hold POWER at switch-on.

ShackBox is built on Open705 by VA3BPF. Thank you! It is not made or supported by Icom, and it is free: it may not be sold.

Site and install: https://shackbox.app
Report a bug: https://shackbox.app/contact/

73, Bruce W1BAW
```

On Facebook, put the two links in the first comment instead of the post.

## Reddit (r/amateurradio, r/HamRadio)

Title: `I made free, open firmware for the Icom IC-705: first release candidate, testers wanted`

```
This is NOT an Icom update. ShackBox is free firmware made by a radio amateur. Icom does not make or support it.

ShackBox runs an open program on the IC-705, started from the SD card: FT8, over 40 small apps (RTTY, PSK, SSTV, NAVTEX, WEFAX, satellites...), digital voice and a hotspot, all on the radio's own screen. Hold POWER at switch-on and you are back on Icom's firmware.

It is a release candidate, so here is what is NOT proven: transmit was tested on the bench only (FM and FT8), the app decoders have not been tested with real signals yet, and you should not connect an amplifier.

The first install adds a small start-up hook to the radio. If power fails during that step, the radio may not start again without repair. A first install of this release has not been tested yet on a radio that never had ShackBox. Please read the guide, make the backup, and use a full battery or steady supply.

It is built on VA3BPF's Open705, and I built it with a lot of help from Claude (AI). Source, release notes and the list of known issues are on GitHub: https://github.com/bwattendorf/ShackBox

Happy to answer questions. 73, Bruce W1BAW
```

## LinkedIn

```
My ham radio project reached its first release candidate today.

ShackBox is free, open firmware for the Icom IC-705, a portable radio. It is not an Icom product, and Icom does not make or support it. It puts digital modes, decoders and more than 40 small apps on the radio itself, so you can leave the laptop at home.

I am a radio amateur who built this together with Claude, on top of the excellent Open705 project by VA3BPF. The part I am most proud of is not a feature. It is the testing: 4,712 automatic checks on a real radio (2 failed, and we say so), and a day at the bench checking that the transmitter stops when a button is stuck, or when it is told that it is too hot or the supply is too high.

It is a test release, and I am looking for IC-705 owners who like to try new things and tell me what breaks.

https://shackbox.app
```

## GitHub

The release's own page has the notes. No other post is needed.

## Before posting

1. The release page and shackbox.app show 1.0.0-rc.1, and the zip downloads.
2. Read each group's rules: some allow no links or no self-promotion.
3. Do not post everywhere in one hour: start with groups.io and Facebook,
   see that a stranger can install it, then the rest a day later.
