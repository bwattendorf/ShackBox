# LinkedIn: open beta post

**DRAFT — not ready.** Two links could not be checked from the drafting
session (see [README.md](README.md#checks)). Bruce posts; nothing here is
posted by an agent.

Pictures: `images/linkedin-scope.png` and `images/linkedin-christmas.png`
(1200 x 627). About 1,200 characters.

## Post

```
Built for the end of the world, tested on a back road in Rhode Island.

I have been building ShackBox, free and open firmware for the Icom IC-705 portable radio, with Claude as my coding partner. Today it goes into open beta.

ShackBox stands on VA3BPF's Open705, an open firmware project that did the hardest work: starting from the SD card, its own DSP program, the drivers and the digital voice modes. I am grateful to him.

What it adds is digital modes and pages on the radio itself, no laptop. Running on a real radio now: a 3D band scope, FT8 receive, a receive-only band watch that heard 7 FT8 stations on 80 m in six minutes, a world clock map and a satellite pass list with Doppler. Other pages are early, and the project site says plainly what has and has not run on a radio.

As a QA lead, I set the safety rules first: transmit starts OFF, with a 1% power cap, and every new transmit path is checked on the bench into a dummy load before anyone keys up. The first of that bench work has passed: into a dummy load, the switch and the cap hold. Measuring the signal itself comes next.

The goal: transmit working and in a release by Christmas, as a present to fellow 705 owners.

Back up first, and hold POWER at switch-on for the stock firmware any time.

https://shackbox.app

73, Bruce W1BAW
```

## Before posting

- Bug report link, if wanted in a comment:
  https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml
- Backup guide: https://github.com/bwattendorf/ShackBox/blob/master/docs/BACKUP.md
- Change the transmit lines only if the bench tests passed and Bruce says
  transmit is in the release.
