# cloud/weather-world: weather outside the US

Branch `cloud/weather-world`, from `bench-1223`. A reader for a global
weather source, so the WEATHER page works outside the United States (the
existing `crates/weather` reads only the US National Weather Service, which
answers nothing abroad). Library only; no firmware, no site, no network
code (parsers run on hand-made sample answers).

## Research: which source, and its terms

Checked 2026-12-24 for a source whose published terms let a radio fetch a
forecast, is global, and does not force an identifying header (ShackBox
sends nothing that names the operator). Three were compared:

- **Open-Meteo** (open-meteo.com). **Chosen.** Global. No API key ("No API
  key required"). No required User-Agent. Free API is for **non-commercial
  use** (a free beta radio firmware qualifies). Rate limit: "Less than
  10'000 API calls per day, 5'000 per hour and 600 per minute", per IP and
  per application — far more than a radio fetching once an hour needs. Data
  under **CC BY 4.0**: credit "Weather data by Open-Meteo.com", link the
  licence, note changes. Simple JSON. Terms: https://open-meteo.com/en/terms ;
  licence/sources: https://open-meteo.com/en/license ; docs:
  https://open-meteo.com/en/docs (all read 2026-12-24). This is the clearest
  of the three and the best fit for ShackBox's "nothing about the operator"
  rule, because it needs no identifying header at all.

- **MET Norway** (api.met.no, Locationforecast). Global, free, CC BY 4.0.
  But its Terms **require** an identifying User-Agent — "All requests must
  (if possible) include an identifying User Agent-string" with an
  application/domain name and a contact email or website — and require
  honouring the `Expires` header and `If-Modified-Since` (keep traffic under
  20 req/s). The contact requirement sits awkwardly with ShackBox sending
  no operator detail, so it was not chosen first. Terms:
  https://docs.api.met.no/doc/TermsOfService (read 2026-12-24). A good
  second source later (its User-Agent could be just "ShackBox", which its
  terms allow as best-effort), with the caching headers obeyed.

- **ECCC / MSC GeoMet** (Environment and Climate Change Canada). Open
  Government Licence – Canada, but **Canada only**, so it does not solve the
  "outside the US" problem for a traveller. Not chosen.

## Built (this branch)

- `crates/weather/src/openmeteo.rs` — a reader for an Open-Meteo forecast
  answer, in the same crate (extends `crates/weather`, does not duplicate
  it), `no_std`, allocation-free, and in the crate's existing fixed units
  (tenths of °C / km/h / hPa), so `crates/weather`'s `units` conversions and
  one WEATHER page serve both NWS and Open-Meteo:
  - `Forecast<N>::parse_into(&mut self, body)` — reads the top-level
    position and elevation, a `current` block and a `daily` block (the first
    `N` days). On any error the last good forecast is left in place (like the
    NWS reader). `Error::Api` for Open-Meteo's own `{"error":true,...}`
    answer, `Error::Missing` if neither block is present, `Error::NotJson`
    for a broken document.
  - `Current` (time, WMO code, temp, apparent temp, humidity, wind, gust,
    direction, pressure) and `Day` (date, code, high/low, max precipitation
    chance, max wind, dominant direction); every value range-checked, bad
    values dropped to `None`, never guessed.
  - `wmo_text(code)` — a short plain-English name for each WMO weather code,
    our own wording (nothing copied), em dash for an unknown code.
  - `url(lat_e6, lon_e6, forecast_days, buf)` — the request URL (no API key,
    nothing about the operator; position rounded to 4 decimals, ~11 m),
    asking for `current`, `daily`, `timeformat=unixtime`, `timezone=GMT`.
  - Both time formats are read: unix seconds (`timeformat=unixtime`, what
    the URL asks for) and the default ISO form (hourly/current
    `2026-12-24T12:00`, daily bare dates `2026-12-24` at midnight UTC).
- `crates/weather/src/lib.rs` — `pub mod openmeteo;` and the doc comment.
- Sample answers (hand-written from the documented layout, nothing fetched):
  `crates/weather/tests/data/openmeteo_forecast.json` (unix times),
  `openmeteo_iso.json` (ISO times, daily arrays of unequal length),
  `openmeteo_current_only.json`, `openmeteo_error.json`.
- `crates/weather/tests/openmeteo.rs` and unit tests in the module.
- `docs/PROVENANCE.md` — rows for the Open-Meteo source (terms, licence,
  rate limit, docs) and the sample files.

## Tested (this branch, PC only)

- `cargo test -p weather --release`: 94 pass, 0 fail (12 new Open-Meteo
  tests, the rest unchanged).
- `cargo clippy -p weather --release --all-targets -- -D warnings`: clean.
- `cargo build -p weather --release --target armv7a-none-eabihf`: builds
  `no_std` for the radio's target.
- Robustness (in `tests/openmeteo.rs`): every truncation of every sample,
  3000 pseudo-random byte flips per sample, a 5000-day block (first `N`
  kept), and deeply nested / wall-of-braces junk — an error or a sound
  result, never a panic; kept percentages ≤ 100 and directions ≤ 360.
- Unit length: `N` caps the days kept; `Daily::days()` never overruns.

## Not done (needs the radio / the laptop)

- No answer was fetched and nothing ran on a radio. The values are invented
  and the layout is from the docs, so the first live Open-Meteo answer must
  be checked (field names, the daily date-only format, the error form).
- No firmware: the HTTPS fetch (shared with NWS/SWPC/Winlink), the "US →
  NWS, elsewhere → Open-Meteo" source choice, the WEATHER page showing
  Open-Meteo data and the "Weather data by Open-Meteo.com" credit, and a
  SET switch for the source are all for the laptop (firmware is off-limits
  to a cloud session).
- `docs/SERVICES.md` / `site/services/` row for Open-Meteo: not added here,
  because `site/` is off-limits to a cloud session and `tools/site_test/
  test_services.mjs` fails if the two differ. The laptop adds both rows in
  one change (service Open-Meteo, CC BY 4.0, non-commercial, credit
  required; status "OK to use, credit on the page").
- `crates/fuzzkit` has a fixed weather-file list and was left unchanged; the
  Open-Meteo reader could be added to its sweep later (its own tests already
  fuzz every cut and byte flip).
- MET Norway as a second source (obeying its User-Agent and caching-header
  terms) is left for later.
