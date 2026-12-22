# ShackBox open beta: launch post drafts

**Status: DRAFT — not ready.** Not every link could be checked (below).
Bruce posts these himself; no agent posts anything.

## Files

| File | What |
|---|---|
| [x.md](x.md) | X/Twitter main post (248 of 280 characters, links counted as 23) and a 4-reply thread |
| [facebook.md](facebook.md) | Facebook post (no links in the post) and a separate first comment with the links |
| [linkedin.md](linkedin.md) | LinkedIn post, story-led, about 1,200 characters |

## Pictures

Each post uses two pictures. Made from the 480 x 272 originals
(`docs/images/main-screen-3d-scope.png` and
`site/card/extras/SPLASH_CHRISTMAS.png`, left unchanged): scaled up by a
whole number with nearest-neighbour (keeps the screen pixels sharp), then
centred on the colour of the picture's own edge (no stretching).

| File | Size | Scale |
|---|---|---|
| images/x-scope.png | 1600 x 900 | 3x |
| images/x-christmas.png | 1600 x 900 | 3x |
| images/facebook-scope.png | 1200 x 630 | 2x |
| images/facebook-christmas.png | 1200 x 630 | 2x |
| images/linkedin-scope.png | 1200 x 627 | 2x |
| images/linkedin-christmas.png | 1200 x 627 | 2x |

A fresh photo or screenshot from the radio would be better than the 3D
scope picture if one is taken.

## Checks

Links, re-checked 2026-12-22 with `curl -L` from the drafting session
(through its proxy):

| Link | Result |
|---|---|
| https://shackbox.app | 200 |
| https://github.com/bwattendorf/ShackBox | 200 |
| https://github.com/bwattendorf/ShackBox/blob/master/docs/BACKUP.md | 200 |
| https://github.com/bwattendorf/ShackBox/blob/master/docs/INSTALL.md | 200 (not in the posts; the site links it) |
| https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml | **UNCHECKED**: 403 from the session's proxy when not signed in (an issue form needs a GitHub sign-in; the redirect to the sign-in page is normal). The form file `.github/ISSUE_TEMPLATE/beta-bug.yml` is confirmed present on master (2026-12-22). |
| https://github.com/va3bpf/Open705 | **UNCHECKED**: 403 from the session's proxy (this session has no access to that repository), not from GitHub. It is VA3BPF's well-known public upstream project. |

**Bruce must open the two UNCHECKED links in a browser (signed in to
GitHub for the bug form) before posting.** Also look at shackbox.app: it
should say free open beta and match the posts.

Content checks done by reading CLAUDE.md and the README:

- Working on a radio, as named in the posts: 3D band scope and FT8 receive
  (README: ON RADIO), SCOUT (7 FT8 stations on 80 m in 6 min, int13 radio
  results 2026-12-17), CLOCK world map and SAT pass list with Doppler
  (same results). POTA, FOX and ACARS only "open with live data, early
  days", because the radio results say they "open with sensible data",
  not more.
- Transmit: still called "coming". Updated 2026-12-22: CLAUDE.md now
  records passed dummy-load checks at 1 % (refused while OFF, cut when
  turned OFF, the 1 % cap held against RF POWER 50 %, time-outs on time,
  KEYER SEND keyed CW), but the signal (spectrum, deviation, spurs) is not
  measured and Bruce has not said transmit is in the release, so the
  posts say only that the first checks passed.
- Release notes draft for the planned v0.6.0-beta.0:
  [../release/v0.6.0-beta.0.md](../release/v0.6.0-beta.0.md).
- Transmit OFF by default and the 1 % cap: named with the menu items as the
  README spells them (SET > Function > Transmit, Max TX Power).
- VA3BPF credited by name in every post. No competitor names, no "clone".
- Personal details: only Bruce's name and W1BAW; place only "a back road in
  Rhode Island".
- X lengths counted with a script (links as 23 characters).
