# cloud/weather-metno: MET Norway as a second global weather source

Branch `cloud/weather-metno`, from `bench-1223`. A reader for MET Norway's
Locationforecast 2.0 `compact` answer, a second global source for the
WEATHER page outside the US (the NWS reader answers nothing abroad;
Open-Meteo is the first global source, on branch `cloud/weather-world`).
Library only; no firmware, no site, no network code (the parser runs on a
hand-made sample answer).

Having two global sources lets the page fall back if one is down or rate-
limits, and lets the operator pick.

## Terms (checked 2026-12-24)

MET Norway (api.met.no), Locationforecast 2.0. Global, free, no API key.
Data under **CC BY 4.0** ("give appropriate credit, provide a link to the
license, and indicate if changes were made"). Its Terms **require** an
identifying `User-Agent` ("All requests must (if possible) include an
identifying User Agent-string" with an application/domain name; a contact is
invited, not required) — ShackBox's is `"ShackBox"`, which names the
application. Keep traffic under 20 requests/second (per application). The
Terms also require honouring the `Expires` response header ("Never repeat
requests until the time indicated in the `Expires` response header") and
using `If-Modified-Since`; that caching is the firmware's job, not this
reader's. Terms: https://docs.api.met.no/doc/TermsOfService ; format:
https://api.met.no/doc/ForecastJSON (both read 2026-12-24). Cited in
docs/PROVENANCE.md.

## Built (this branch)

- `crates/weather/src/metno.rs` — a reader for a Locationforecast `compact`
  answer, in the same crate (extends `crates/weather`), `no_std`,
  allocation-free, in the crate's fixed units (tenths of °C / km/h / hPa /
  mm), so the same `units` conversions and one WEATHER page serve NWS,
  Open-Meteo and MET Norway. MET Norway gives an **hourly** timeseries, so
  the reader, in one pass:
  - takes the first entry as `Current` (time, temperature, humidity, wind
    speed in km/h from m/s, direction, sea-level pressure, the next-hour
    weather `symbol_code` and next-hour precipitation);
  - builds a per-UTC-day `Day` summary (high, low, precipitation total over
    the day's hourly entries, and a representative `symbol_code` taken from
    the entry nearest 12:00 UTC), capped at the first `N` days.
  - `Forecast<N>::parse_into(&mut self, body)` leaves the last good forecast
    in place on any error; `Error::Missing` if there is no usable entry,
    `Error::NotJson` for a broken document.
  - `symbol_text(code)` maps a symbol code (its `_day`/`_night`/
    `_polartwilight` variant stripped) to a short plain-English name, our
    own wording; `None` for an unknown code so the caller can show the raw
    symbol. Every value is range-checked; bad values are dropped, not
    guessed. Wind m/s → km/h with the crate's rounded integer arithmetic.
- `crates/weather/src/lib.rs` — `pub mod metno;` and the doc comment.
- `crates/weather/tests/data/metno_compact.json` (hand-written, nothing
  fetched) and `crates/weather/tests/metno.rs`, plus unit tests in the
  module.
- `docs/PROVENANCE.md` — rows for the MET Norway source and the sample file.

## Tested (this branch, PC only)

- `cargo test -p weather --release`: 91 pass, 0 fail (new: 6 MET Norway
  integration tests + 3 module unit tests; the rest unchanged).
- `cargo clippy -p weather --release --all-targets -- -D warnings`: clean.
- `cargo build -p weather --release --target armv7a-none-eabihf`: builds
  `no_std` for the radio's target.
- Robustness (`tests/metno.rs`): every truncation of the sample, 6000
  pseudo-random byte flips, a 5000-entry timeseries (one pass, days capped
  at `N`), and walls of junk — an error or a sound result, never a panic;
  a day's low is never above its high, `N` is never overrun.

## Not done (needs the radio / the laptop)

- No answer was fetched and nothing ran on a radio. The daily summary is
  derived from the hourly timeseries (MET Norway publishes no daily block),
  so the first live answer must be checked (field names, the symbol-code
  vocabulary, how many hourly steps come back, the `Expires` value).
- No firmware: the HTTPS fetch (with `User-Agent: ShackBox`, obeying
  `Expires`/`If-Modified-Since`), the source choice (US → NWS, elsewhere →
  Open-Meteo or MET Norway, operator's pick), the WEATHER page showing the
  data and the "Data from MET Norway" credit, and a SET switch are all for
  the laptop (firmware is off-limits to a cloud session).
- `docs/SERVICES.md` / `site/services/` row for MET Norway: not added here,
  because `site/` is off-limits and `tools/site_test/test_services.mjs`
  fails if the two differ. The laptop adds both rows (service MET Norway,
  CC BY 4.0, User-Agent + caching-header terms, credit on the page).
- `crates/fuzzkit` has a fixed weather-file list and was left unchanged; the
  reader could be added to its sweep later (its own tests already fuzz every
  cut and byte flip).
- The symbol-code table covers the common bases; rarer `_andthunder`
  combinations fall through to the raw symbol (the caller shows it as-is).
