# Outside services, code and names: permissions

Every outside service ShackBox connects to, and every piece of someone
else's code, data or name it uses where a permission or a courtesy note is
wanted. The site page <https://shackbox.app/services/> shows the same list;
`tools/site_test/test_services.mjs` fails if a row here is missing there.

Rules (Bruce, 2026-12-24: "some we needed permissions and also we need to
make sure we mention it in the repo and the web site as well"):

- A feature that connects to a service gets its row here and on the site in
  the same change.
- **Ask first** rows: the feature stays OFF (or does not connect) until the
  answer is here, with the date. A **Courtesy** row needs no answer.
- When a note is sent or answered, change the Status here and on the site,
  with the date. Never write a permission that was not given in writing.
- Nothing personal is ever sent to a service unless the user turns the
  feature on and enters it (their own login, masked, never logged).

Status words: **Not needed** (public data or open terms); **Not asked**;
**Asked** (date); **Granted** (date, how); **Refused** (date).

## Services the radio or the site connects to

| Service | What ShackBox does with it | What it sends | Default | Kind | Status |
|---|---|---|---|---|---|
| National Weather Service (api.weather.gov) | WEATHER page: forecast and alerts | Position (from GPS or grid), User-Agent "ShackBox" | Page open only | Not needed | Public US data; terms ask for an app User-Agent |
| National Weather Service radar (opengeo.ncep.noaa.gov) | WEATHER > RADAR: the radar picture, US only | The middle of the picture to 0.1 degree (from GPS or grid), User-Agent "ShackBox" | RADAR open only | Not needed | Public US data (weather.gov/disclaimer, read 2026-12-30): no endorsement claimed; at most one picture every 5 minutes, or a touch |
| NOAA SWPC (services.swpc.noaa.gov) | Solar flux, K and A index, R/S/G scales | Nothing personal | Page open only | Not needed | Public US data |
| Public name servers 1.1.1.1 (Cloudflare) and 8.8.8.8 (Google) | Online Update: the address of shackbox.app, when the network's own name server has failed | The name shackbox.app, nothing else | Only at CHECK or DOWNLOAD, after that failure | Not needed | Public name servers, open to everyone; their terms not read yet |
| NIST Internet Time Service (time.nist.gov) | SET > Time Set > NTP Function: the time, when the owner chose this server | A time request with random bits in it; nothing about the radio or its owner | OFF, and no server chosen | Not needed | Public service. Its rules (tf.nist.gov, read 2027-01-02): never more than one query in 4 seconds, the name and not a fixed address, and the user can change the server; all kept |
| Cloudflare time (time.cloudflare.com) | SET > Time Set > NTP Function: the time, when the owner chose this server | A time request with random bits in it; nothing about the radio or its owner | OFF, and no server chosen | Not needed | Free public service, for any device (cloudflare.com/time and its documentation, read 2027-01-02); no limit stated |
| Netnod time (ntp.se) | SET > Time Set > NTP Function: the time, when the owner chose this server | A time request with random bits in it; nothing about the radio or its owner | OFF, and no server chosen | Not needed | Free and open to anyone (netnod.se, read 2027-01-02); no limit stated |
| NICT public NTP (ntp.nict.jp) | SET > Time Set > NTP Function: the time, when the owner chose this server | A time request with random bits in it; nothing about the radio or its owner | OFF, and no server chosen | Not needed | Free, no application for ordinary use; 20 queries an hour at most on average, and in a product better as a choice than as the default (NICT's FAQ, read 2027-01-02); both kept |
| Open-Meteo (api.open-meteo.com) | WEATHER page: the forecast outside NWS coverage (current, daily and hour-by-hour) | Position to about 1 km (from GPS or grid), no User-Agent that names the operator | Page open only | Not needed | Public data under CC BY 4.0, credited on the page ("Weather data by Open-Meteo.com"); free API for non-commercial use, no key, no required User-Agent (terms and licence read 2026-12-24) |
| POTA (api.pota.app) | POTA page: logging and the 10-contact count (no network); spot list only from a file on the card | Nothing | Never connects | Ask first | Asked 2026-12-24 by email (support request 67916). Not allowed (POTA, 2026-12-24, by email): its API "is not intended for public use" and third-party use is not supported; a public API is coming "in the short term future". Nothing connects to POTA until it is published. Asked 2026-12-28: to help test the public API, and whether radios may fetch the public park list file weekly; no answer yet |
| SOTA (sota.org.uk) | SOTA spot list and spotting (library) | Own call and summit for a spot | Never connects yet | Ask first | Asked 2026-12-24 by the web form at sota.org.uk/Contact, to the Management Team; no answer yet. Nothing connects until SOTA approves |
| MeshCore board (the operator's own LoRa board on their network) | MESHCORE page: channels, messages and nodes over TCP | The operator's messages, to their own board only | OFF (no address until the user enters one) | Not needed | The user's own equipment; no outside server. Protocol from MeshCore (MIT, Copyright (c) 2025 Scott Powell / rippleradios.com) |
| PSKReporter (pskreporter.info) | Reports what our decoders hear; "who heard me" (MQTT feed planned) | Own call, grid, antenna text, decodes | OFF | Ask first | Asked 2026-12-24 by email. Granted 2026-12-24 by email from Philip Gladstone: reporting welcome, test port 14739 first; SNR in a template without the IMD field; for "who heard me" use mqtt.pskreporter.info (subscribe to our call); a retrieve query every 5 minutes is also fine |
| wspr.live | "Who heard me" WSPR spots | Own call only | OFF | Courtesy | Not sent |
| Winlink (CMS, api.winlink.org) | Mail with each ham's own Winlink account; gateway list | Own call; the password never travels (challenge answer) | OFF | Ask first | Not asked (third-party client rules, application key) |
| BrandMeister and other DMR masters | Hotspot links with each ham's own hotspot password; its TEST key logs in and out once, when pressed | Own DMR ID, call, password | OFF | Ask first | Not asked (non-MMDVM hotspot rules) |
| D-STAR reflectors (XLX, XRF, REF, DCS) | Hotspot links | Own call | OFF | Courtesy | Not sent |
| YSF and FCS reflectors | Hotspot links | Own call | OFF | Courtesy | Not sent |
| M17 reflectors (M17 Project) | Hotspot links | Own call | OFF | Courtesy | Not sent |
| P25 reflectors | Hotspot links (receive: sound, and RF when RF TX is on; nothing but the link is sent) | Own call | OFF | Courtesy | Not sent |
| NXDN reflectors | Hotspot links (monitor only: IDs, no sound, no RF relay) | Own call, talk group | OFF | Courtesy | Not sent |
| DVRef (dvref.com) | Reflector and room lists, cached on the card | Nothing personal | OFF | Not needed | Allowed by its AUP and CC BY 4.0 (Bruce read it 2026-12-23); credited; at most once per list every 6 hours |
| QRZ.com (XML) | Callsign look-ups on the station page, one station at a time when asked | The call looked up, each user's own QRZ login | OFF | Courtesy | Not sent |
| HamQTH | Callsign look-ups on the station page, one station at a time when asked | The call looked up, each user's own HamQTH login | OFF | Courtesy | Not sent |
| LoTW (lotw.arrl.org) | LOG SEND: uploads the log, signed on the radio with the owner's own certificate, at a touch | The signed log file (own call, station place, each contact); no password | OFF | Courtesy | Not sent (docs/cloud/b4-log-upload.md) |
| QRZ Logbook (logbook.qrz.com) | LOG SEND: puts the owner's contacts into their QRZ logbook, one request a contact, at a touch | Own QRZ logbook API key; own call; each contact's call, date, time, band, frequency, mode, reports, grids, park or summit | OFF | Not needed | Published API (read 2026-12-26); QRZ asks for a subscription. Built 2026-12-26, tried at made-up servers only; its root certificate is in the radio since rc.2; not tried at the real service yet |
| eQSL (www.eqsl.cc) | LOG SEND: sends the owner's contacts to eQSL, one request a contact, at a touch | Own eQSL user name and password; own call; each contact as for QRZ without the own grid | OFF | Not needed | Published import page (read 2026-12-26). Built 2026-12-26, tried at made-up servers only; its root certificate is in the radio since rc.2; not tried at the real service yet |
| Club Log (clublog.org) | LOG SEND: real-time upload of single contacts (built; does nothing without a key for ShackBox) | Would send the owner's Club Log e-mail and application password, own call, and each contact | OFF | Ask first | Not asked: Club Log gives each program an API key, by its helpdesk. Nothing connects until ShackBox has one; how to ask: docs/cloud/rc1-15-log-uploads.md |
| HamQTH log (www.hamqth.com) | LOG SEND: puts the owner's new contacts into their HamQTH log, one request a contact, at a touch | Own HamQTH API key; own call; each contact as for QRZ without the own grid | OFF | Not needed | Published API version 2 (read 2026-12-26). Built 2026-12-26, tried at made-up servers only; its root certificate is in the radio since rc.2; not tried at the real service yet |
| Wavelog (the owner's own server) | LOG SEND: puts the owner's contacts into their Wavelog, one request a contact, at a touch | Own Wavelog API key and station number; own call; each contact as for QRZ | OFF | Not needed | Published API (read 2026-12-26); its answers are not described there. Built 2026-12-26, tried at made-up servers only; which root to check a private server by is not decided, so nothing is sent |
| RadioID | DMR ID lists: the user's own file only (user.csv, copied to the card by the user); never shipped, never mirrored | Nothing (no fetch) | n/a | Ask first before any fetch | Not asked. Its API and Data Use Policy of 2026-11-18 was not read at the source (radioid.net shows programs a browser check, 2027-01-01); by others' accounts free community software registers first as a Community integration, and mirrors need written permission |
| AllStarLink | AllStar node (NET VOICE > AllStar) | Own node number and password | Built, not switched on (AS_TERMS_OK 0) | Ask first | Asked 2026-12-24 on community.allstarlink.org (Third-Party Apps, from the W1BAW account). **Answered: allowed as long as ShackBox follows their terms, section 8 (Bruce's report, 2026-12-27; docs/ALLSTAR_TERMS.md)**: names used accurately, no logo, no endorsement implied. Terms read 2026-12-24: no published term forbids a third-party node; users need a current licence and their own portal account. Sign-in by AppAuth (ASL002, released; the old WebTransceiver login is deprecated). AllStarLink's AI-use standard ASL003 applies to code, issues and posts; we disclosed that ShackBox is built with heavy AI help (Claude) and reviewed by Bruce. The connection is not built yet; first use only with Bruce present and his own node |
| EchoLink (Synergenics) | EchoLink page (NET VOICE > EchoLink): sign-in, the station list, one contact at a time with the radio's own microphone and speaker | Own validated call sign, name, place and password to EchoLink's directory (plain text: its protocol has no other way; never logged); own voice to the station called | Only after it is turned ON (OFF as delivered) and a station is searched for or called; signed in again every 5 minutes while in use, signed out after 10 minutes without | Terms read | Built 2026-12-28 for rc.3. Bruce decided the same day to finish it without writing to the operator, and never to link it to another voice network (access policy item 4). Its published policies do not forbid a third-party client: licensed operators, own validated call sign, one login at a time. Where the byte layouts come from: docs/ECHOLINK_RESEARCH.md. Nothing connects in any test; the first contact is Bruce's |
| WIRES-X (Yaesu) | Not built; YSF and FCS rooms instead | n/a | Not built | Ask first | Not asked; no published protocol |
| Formspree (formspree.io) | The site's Contact form | Only what the visitor types | Site only | Not needed | Bruce's own account (2026-12-24) |

Time servers not offered: pool.ntp.org (it asks a maker for a zone of its own),
Google's (it smears leap seconds, so it is not UTC on such a day). The owner can
type another server's name; its rules are then theirs to keep.

Orbit data (CelesTrak, AMSAT) is read only from files on the card today;
nothing connects to them.

## Code, data and names from others

| Who | What ShackBox uses | Kind | Status |
|---|---|---|---|
| VA3BPF (Open705) | The whole base firmware (MIT), credited everywhere | Courtesy | Asked 2026-12-24: thank-you in github.com/va3bpf/Open705/issues/75 (also emailed 2026-12-16). Replied 2026-12-25: welcomed the credit and confirmed our FPGA report, fixing the I/Q opposite-sideband fault upstream (Open705 #77, measured below -30 dB on the radio) |
| VA3BPF (sharc-toolchain) | SHARC runtime start-up files; ShackBox ships its own clean-room MIT runtime (src/dsp/rt), his as an A/B build option | Ask first | Granted 2026-12-25 in github.com/va3bpf/Open705/issues/75: VA3BPF rewrote those files and relicensed them MIT (sharc-toolchain 0ceb97b / va3bpf/sharc-toolchain#1, Open705 #78). ShackBox already ships its own MIT runtime, so this is cleared; rebuild DSPPROG against 0ceb97b to use his. (Was RELEASE_CHECKLIST open item 1) |
| VA3BPF (OpenDMR files) | 21 files in APP.BIN with a non-commercial clause; ShackBox is free and not sold | Ask first | Granted 2026-12-25 in github.com/va3bpf/Open705/issues/75: Junqiang Shi (VA3BPF), the OpenDMR copyright holder, permits ShackBox to distribute the OpenDMR-derived binaries in APP.BIN, provided the release is free (not sold), their notices are kept, and ShackBox's notices state those parts are under the OpenDMR licence (incl. clause 4), not MIT. ShackBox-only, non-transferable; others' commercial use still needs his written permission. (Clears RELEASE_CHECKLIST open item 2) |
| JS8Call team (JS8Core) | JS8 from JS8Core (MIT); its JSC dictionary relicensed MIT | Ask first | Asked 2026-12-24 in github.com/orgs/JS8Call-improved/discussions/408; no answer yet. JS8Core's NOTICE asks for a review of the dictionary's rights before release; included for now as a separate card file, taken out if they object |
| Heil Sound | The "K9EID" microphone EQ preset, in memory of Bob Heil, K9EID | Courtesy | Asked 2026-12-24 by the web form at heilhamradio.com/contact. Answered 2026-12-28: no issue with K9EID as the preset's name. The call sign now belongs to Bob Heil's grandson, and Heil Sound cannot answer for him: a courtesy note to him is Bruce's step. Renamed "Presence" if he objects |
| EA5HVK (VARA) | XARA (VARA-compatible) at the free speeds; ask whether a user who bought VARA may use those paid speeds in ShackBox with their own licence login | Ask first | Asked 2026-12-24 by email; no answer yet. The paid speeds stay OFF and are never claimed until EA5HVK says yes in writing |
| x0rro (XARA, MIT) | The ported XARA code, notice kept | Not needed | MIT; provenance doubt accepted by Bruce (2026-12-18) |
| codec2 (LGPL-2.1) | FreeDV, fetched at build time, linked into the app FREEDV.BIN | Not needed | Licence accepted by Bruce (2026-12-22) |
| nemanjan00 (IC-705 emulator) | Used as a tool only; no licence stated; no code copied | Courtesy | Not asked |

The full list of every outside piece of code and data, with its licence:
[PROVENANCE.md](PROVENANCE.md).
