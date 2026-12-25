# cloud/b4-site-apps: a site page that lists every app

Branch `cloud/b4-site-apps`, from `origin/beta4`. One job: a web page under
`site/` that lists every ShackBox card app, with its icon, what it does, and
whether it is **receive only** or has a **transmit side**. Built in the branch
only; **not published** (Pages is not enabled and nothing here turns it on).

## What it is

`site/apps/index.html`: a standalone page in the same shape as
`site/services/index.html` (same header, hero, footer, the strict page CSP,
and `assets/home.css`). No new scripts; it reuses `assets/theme.js` and
`assets/home.js` like every other page.

The 24 card apps, grouped by the menu section they sit in, each as a card with:

- an **icon** (original line art drawn for this page as inline SVG `<symbol>`s,
  `currentColor`; no third-party art, no Icom art);
- the app's name and a one-line description, taken from the radio's own
  English menu strings (`firmware/src/ui/lang/en.txt`), so the page and the
  radio say the same thing;
- a chip: `RX only` (never transmits) or `TX locked` (has a transmit side,
  locked until a bench check); and the card file name, e.g. `NAVTEX.BIN`.

The intro explains that `TX locked` means the transmit side is built but
cannot put a signal on the air until Bruce's bench check, because every
transmit side still goes through the one guarded path (Transmit OFF at
power-on, the Max TX Power cap, the SWR trip, the PA protection, the
watchdog). It states plainly that nothing here was tried on a radio.

## How RX / TX was decided

The list of card apps is `firmware/src/app/app_tiles.c`. An app is marked
`TX locked` when its own code has a guarded transmit path (it calls
`kit_tx_start`, `gen_tx`/`radio_tx_ask`, or `app/<mode>_tx.c`); otherwise
`RX only`. Checked by reading each app's `*_app.c` header and `*_tx.c`:

- **TX locked (10):** RTTY, PSK, OLIVIA, HELL, SSTV, JS8, ARDOP, XARA,
  WINLINK, FREEDV. (PSK's transmit line is compiled off until its bench
  check; the page says so on its card.)
- **RX only (14):** NAVTEX, ACARS, JT9, CWSKIM, WEFAX, AIS, POCSAG, WLGW,
  SAT, FOX, HAMCLOCK, WEATHER, DPMR, MORSE. (DPMR uses the AMBE+2 decoder to
  *receive* digital voice; its page refuses every keying. WLGW, HAMCLOCK and
  WEATHER touch RF only to tune the receiver, or not at all — Wi-Fi/screen.)

The page does not claim any of these can transmit today; `TX locked` is the
site's existing word for "the transmit side is locked until bench-checked".

## Files

- `site/apps/index.html` — new.
- `site/assets/home.css` — appended a small block at the end for the app
  cards' icon (`.sprite`, `.app-head`, `.app-ico`, `.app-card code`). Reuses
  the existing `.cards`, `.card`, `.chip rx`, `.chip tx`, `.sec`, `.wrap`,
  `.hero-small`, `.legend` classes and colour tokens.
- `site/index.html` — one added footer link, `Apps` → `apps/`, so the page is
  reachable (it is still not on the live site until Pages is enabled by hand).

No firmware, no settings bytes, no shared firmware lists touched. No new
outside service, no network call, nothing personal, no real call or email.

## Tested

- `node tools/site_test/test_site.mjs` → **203 checks, 0 failed** (unchanged;
  it does not crawl the new page, but the new page does not break it).
- **Headless-Chromium smoke test** (`google-chrome --headless`, served over a
  local `http.server`): the page returns **HTTP 200**; rendered and read the
  screenshots at 1280 px wide, light theme. All six sections, all 24 cards,
  every icon, every description and every `RX only` / `TX locked` chip and
  `.BIN` name show correctly; header, hero and footer are intact. (The
  `.reveal` cards are hidden until scrolled into view, by design, as on the
  home page; captured with reduced motion so all show.)

## NOT tested / not done

- Not viewed on a real radio (it is a web page; nothing to test on the radio).
- Not rendered in every browser; only headless Chromium here. Not checked at a
  phone width with a browser (the page uses the same `.cards` grid the rest of
  the site uses, which already stacks at narrow widths in `home.css`).
- `test_site_real.mjs` not run (it needs a real Icom `705E140.dat`, which is
  not in this session and is never committed).
- **Not published.** Pages is not enabled and this branch does not enable it.
  Leaving it for the laptop, as the task asked.
- No link to this page was added anywhere but the home-page footer; the other
  pages' footers were left alone to keep the diff small.

## To finish on the laptop

1. Look at `site/apps/` at a phone width in a real browser, and in dark theme.
2. If wanted, add the same footer link to the other subpages
   (`services/`, `manual/`, `make-an-app/`, `contact/`) for consistency.
3. Merge by hand; the only shared-file change is one footer line in
   `site/index.html` and an appended block in `site/assets/home.css`.
