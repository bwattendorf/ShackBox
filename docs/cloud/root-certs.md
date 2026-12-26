# Root certificates for the Wi-Fi module's TLS (issue #108)

Cloud task 2026-12-24, branch `cloud/root-certs` (off `bench-1223`). Research
and a PC tool only: nothing here keys a radio, writes to the Wi-Fi module, or
sends anything to a server. Supersedes nothing in CLAUDE.md; issue #108 stays
the decision of record (ship the roots in APP.BIN with a `\SHACKBOX\CONFIG`
override, write each to the module once with Bruce's OK, name the root per
connection, and check on the radio that the module takes them).

## Why

The WEATHER page runs over a TLS link the Wi-Fi module made **without checking
the server** (`TCP_STREAM_TLS_UNCHECKED`, shown on the page), because the
module has no root certificate for `api.weather.gov` yet. Issue #108 is to ship
the public roots so the module can verify the server and the unchecked path can
be retired. This doc lists, for every host ShackBox connects to over TLS, which
root CA the server chains to, the root's size / expiry / licence, and a PC tool
that assembles the bundle.

## How the module holds roots

The IC-705's Wi-Fi is a **TI SimpleLink network processor** (NWP; it answers
`sl_*` control traffic — see `firmware/docs/ic705/BOARD.md`). Our firmware
(`firmware/src/wifi/tcp_stream.c`, read only) opens a secure socket with
`SL_SEC_SOCKET`, sets `SL_SO_SEC_METHOD_TLSV1_2`, and asks the module to check
the server name with `SL_SO_SECURE_DOMAIN_NAME_VERIFICATION`. It does **not**
attach a CA file today, so the module falls back to its own trust store; when
the root is unrecognised the connect returns `SL_ERROR_BSD_ESECSNOVERIFY`,
which the firmware treats as "TLS, server NOT checked".

SimpleLink has two trust mechanisms (TI public docs, SWRU455M §7.4–7.5 and
SWRU368C):

1. **A TI-signed "trusted root-certificate catalog"** baked into the service
   pack / image (set with ImageCreator; `certcatalog*.lst.signed_3220/3235.bin`).
   It lists ~150 root CAs by hash. A server whose root is **not** catalogued
   fails verification (`FS_ERR_ROOT_CA_IS_UNKNOWN` / `ESECSNOVERIFY`). The
   catalog can only be replaced by re-imaging with a newer TI-signed catalog;
   we cannot add one root to it. **The IC-705 module's catalog vintage is
   unknown and may predate every modern root below** (a 2018-era catalog, for
   instance, added only Starfield Class 2). So the catalog alone is not a
   reliable path for us.
2. **A user-supplied root CA file on the module's serial-flash file system**,
   attached per socket with
   `sl_SetSockOpt(sd, SL_SOL_SOCKET, SL_SO_SECURE_FILES_CA_FILE_NAME,
   "name.der", strlen("name.der"))`. **Secure files must be DER**, not PEM
   (SWRU368C). This is the path issue #108 describes ("write each to the
   module's own file system … name the root per connection"). TI also
   documents an option to **disable the trusted-catalog check** (SWRU455M
   §7.5.4) so an attached CA file is authoritative.

**Open question for the radio (as #108 already flags):** whether attaching a
user CA DER file is enough on this module, or whether the root must *also* be
in the signed catalog (and so the catalog check must be disabled per §7.5.4).
TI's own forum threads on `FS_ERR_ROOT_CA_IS_UNKNOWN` don't settle it, and the
proxy in this cloud environment re-terminates TLS so we can't exercise the real
module here. This is the one item that must be confirmed on Bruce's radio
before the unchecked WEATHER path is retired.

Implications for us, whichever path the radio confirms:
- The roots must be available as **DER** (the tool emits both DER and a PEM
  bundle).
- Each is small; the whole set is ~5 KB (table below), so shipping all of them
  in APP.BIN and writing the needed ones to the module costs little.
- The module needs its clock set before a TLS connect so the certificate dates
  validate (the firmware already passes `utc` from the GPS — `tcp_stream.c`).
- ECDSA roots (GTS Root R4, P-384) require the module to negotiate an
  ECDHE-ECDSA suite; that must be confirmed on the radio too.

## Hosts → trust anchor

Determined 2026-12-24 from Certificate Transparency and public scans, not from
a live chain in this environment (see Method). Fronting confirmed by the
servers' own response headers.

| Host | Fronted by | Leaf issuer | Trust anchor to ship | Notes |
|---|---|---|---|---|
| `shackbox.app` | GitHub Pages (Fastly edge) | Let's Encrypt (YR2) | **ISRG Root X1** | Site + online-update manifest/files |
| `api.weather.gov` | NWS (`*.weather.gov`) | Let's Encrypt (YR1) | **ISRG Root X1** | WEATHER forecast + alerts (NWS) |
| `services.swpc.noaa.gov` | Amazon CloudFront | Amazon RSA 2048 Mxx | **Amazon Root CA 1** (alt: Starfield Services Root G2) | Space weather (SWPC) |
| `wspr.live` | self-hosted | Let's Encrypt (YR2) | **ISRG Root X1** | WSPR "who heard me" query |
| `api.winlink.org` | AWS (`*.winlink.org`) | Amazon RSA 2048 Mxx | **Amazon Root CA 1** | Winlink gateway list (carries the ham's API key). CMS *mail* login is plain CMS telnet — no TLS, no cert |
| `report.pskreporter.info` | Google Trust Services leaf | GTS WE1 (ECDSA) | **GTS Root R4** (EC P-384) | PSKReporter HTTPS *retrieve* only. The spot **upload** is plain UDP IPFIX — no TLS, no cert |
| `dvref.com` | Cloudflare | Let's Encrypt **or** Google Trust Services (rotates) | **ISRG Root X1 + GTS Root R4 + GTS Root R1** | DVRef DV room/network lists |

| `lotw.arrl.org` (2026-12-26, **not shipped yet**) | not looked at (no connection made) | GoDaddy TLS Intermediate CA EV - R1v1 | **Go Daddy Root CA - G2** or **GoDaddy TLS Root CA - R1**: [below](#lotw-proposed) | LOG SEND's one upload. Neither is among the five |

Notes that matter:
- **Let's Encrypt's current hierarchy**: the leaf chains leaf → an LE
  intermediate (YR1/YR2/YE1/YE2) → LE's "Root YR" → **ISRG Root X1**. The trust
  anchor is still ISRG Root X1; shipping it covers every Let's Encrypt host.
- **Amazon Root CA 1** is itself cross-signed by **Starfield Services Root G2**.
  CloudFront/AWS serve the chain up to Amazon Root CA 1, so shipping Amazon Root
  CA 1 is enough; Starfield Services Root G2 is listed as an alternate anchor
  (and it is the one TI's old catalogs are most likely to already hold).
- **Cloudflare (dvref.com) rotates its issuer**: it serves a Let's Encrypt leaf
  (→ ISRG Root X1) or a Google Trust Services leaf (ECDSA → GTS Root R4, or RSA
  → GTS Root R1) depending on the day and the negotiated key type. To verify
  dvref reliably the module needs all three anchors. DVRef is a convenience
  (the YSF/DV lists), not a release-blocker, so if only two roots are wanted at
  first, ISRG + Amazon cover the essential hosts and dvref can wait.
- **No TLS needed** for: the PSKReporter spot *upload* (UDP IPFIX) and the
  Winlink CMS *mail* login (CMS telnet, the `;PQ` challenge keeps the password
  off the wire — `crates/winlink` `secure.rs`). Those appear here only to say
  they do **not** need a root.

## The roots

All five are self-signed trust anchors, downloaded 2026-12-24 from each CA's own
publication point, and byte-identical (same SHA-256) to the copies in the
system Mozilla store (`/etc/ssl/certs`). Sizes are of the DER form.

| Root | Key | DER bytes | notAfter | SHA-256 (DER) |
|---|---|---|---|---|
| ISRG Root X1 | RSA 4096 | 1391 | 2035-06-04 | `96bcec06…bddf08c6` |
| Amazon Root CA 1 | RSA 2048 | 837 | 2038-01-17 | `8ecde688…ae98196e` |
| Starfield Services Root G2 | RSA 2048 | 1011 | 2037-12-31 | `568d6905…e63edab5` |
| GTS Root R1 | RSA 4096 | 1371 | 2036-06-22 | `d947432a…57a7f4cf` |
| GTS Root R4 | EC P-384 | 525 | 2036-06-22 | `349dfa40…031b3c7d` |

Full SHA-256 values and source URLs are pinned in `tools/ca_roots/roots.json`.

**Minimal set:** the essential hosts (shackbox.app, api.weather.gov, SWPC,
wspr.live, Winlink, PSKReporter retrieve) need only **ISRG Root X1 + Amazon
Root CA 1 + GTS Root R4** = 1391 + 837 + 525 = **2753 B**. Add **GTS Root R1**
(+1371 B) and optionally Starfield Services Root G2 (+1011 B) for dvref's
Cloudflare rotation and an Amazon alternate: **5135 B** for all five.

### LoTW, proposed

Researched 2026-12-26 for LOG SEND from public sources only; no arrl.org host
was contacted. **Nothing was added to the firmware or to `tools/ca_roots`.**

What is shown, each step by key or signature and not only by name:

1. Certificate Transparency (Cert Spotter, issuance 17806380452) has the
   newest certificate for `lotw.arrl.org` and `www.lotw.arrl.org`: from
   2026-10-15 to 2027-04-16, RSA 2048, not revoked, SHA-256 `e0189c8d…92c2aaa1`.
   Its issuer is "GoDaddy TLS Intermediate CA EV - R1v1", and it names
   GoDaddy's own copy of that certificate as where to get it.
2. The issuer's public key in that record (`7d7d55f8…6b5540e2`) is the key of the
   intermediate that GoDaddy publishes (`gd_tls_issuing_ev-r1v1.crt`), and the
   logged certificate's signature verifies with it (`openssl verify`).
3. That intermediate verifies to **GoDaddy TLS Root CA - R1**; and through the
   cross certificate that GoDaddy publishes (R1 signed by G2,
   `gd_tls_root-r1-cross-g2.crt`, to 2037-12-31) also to **Go Daddy Root
   Certificate Authority - G2**.

None of the five embedded roots signs any of it. The two candidates, from
`https://certs.godaddy.com/repository`; the SHA-256 values are those on that
page, and equal to the files' own:

| Root | Key | DER bytes | notAfter | SHA-256 (DER) |
|---|---|---|---|---|
| Go Daddy Root Certificate Authority - G2 | RSA 2048 | 969 | 2037-12-31 | `45140b3247eb9cc8c5b4f0d7b53091f73292089e6e5a63e2749dd3aca9198eda` |
| GoDaddy TLS Root CA - R1 | RSA 4096 | 1373 | 2040-08-24 | `25cf3da8e9b97addbf92543c2b82527c8a4e2cff2062a6483040d4b64ace719f` |

**Proposal: G2 first, R1 as the second.** G2 (2009) is the older and smaller
one, and works if the server sends the cross certificate, as GoDaddy's own
bundle for EV certificates does. R1 (2025) works if it sends the intermediate
alone. Which of the two the server does can only be seen on a connection, so
it is **not** shown here: both together (2342 B) cover both cases. A socket
takes one CA file, so the second would have to be tried when the first does
not verify; and `tcp_stream.c` names no CA file at all yet (issue #108), so
adding a root alone changes nothing on a radio. The certificate is replaced before 2027-04-16; GoDaddy
issued all of LoTW's in the records looked at, but nothing says that it stays.

**The module's own catalog.** Not shown, either way. TI's list of the roots in
it could not be read (TI's server refuses automated reading), and the vintage
of this module's catalog is not known. G2 dates from 2009 and is in the
public stores, so it may be in it; R1 was made in August 2025 and can not be in
one from before that. If G2 is in it and the server sends the cross
certificate, SEND verifies today with nothing added: test 18 of
docs/BETA4_RADIO_TESTS.md section 8 says so without sending a made-up log.

### Expiry

The nearest expiry is **ISRG Root X1, 2035-06-04** — over nine years out. None
of the roots expires within the beta/release horizon. The tool warns if any
root falls inside `--warn-days` (default 365) so a future re-roll is noticed
early. Root rollovers do happen (CAs publish successors years ahead), so
`tools/ca_roots/` should be refreshed when a CA announces a new root; the pins
make a silent swap impossible.

### Licences

Root CA certificates are public trust anchors published by each CA expressly so
that clients and devices can carry them; redistributing them for TLS validation
is their intended use.

- **Via the Mozilla CA store** (the system `ca-certificates` / NSS set these
  were checked against): distributed under the **Mozilla Public License 2.0**
  (MPL-2.0). MPL-2.0 is file-level copyleft and is **not** on this repo's
  GPL/LGPL/AGPL ban list; it is compatible with shipping the certs.
- **Via each CA's own repository** (how the files in `tools/ca_roots/pem/` were
  obtained), each published for redistribution:
  - ISRG Root X1 — ISRG / Let's Encrypt, `https://letsencrypt.org/certs/`
    (Let's Encrypt certificates are provided for public use).
  - Amazon Root CA 1, Starfield Services Root G2 — Amazon Trust Services,
    `https://www.amazontrust.com/repository/`.
  - GTS Root R1, GTS Root R4 — Google Trust Services, `https://pki.goog/repo/`.

Since the files are byte-identical from both the CA's repository and the
Mozilla store, the provenance is unambiguous (recorded in `docs/PROVENANCE.md`).
No certificate carries a per-file copyright restriction that would stop ShackBox
shipping it; the one licence that attaches, if the Mozilla bundle is the source,
is MPL-2.0.

## The tool

`tools/build_ca_bundle.py` (Python standard library only; `openssl` not
required). It reads the pinned roots in `tools/ca_roots/` and produces the
bundle the module needs.

```
python3 tools/build_ca_bundle.py --check
    Validate every root against its pinned SHA-256, DER size, self-signed
    shape and expiry, and that every host maps to known roots. Writes nothing.
    Exits non-zero on any problem (wrong/short expiry warns; mismatch fails).

python3 tools/build_ca_bundle.py --out DIR
    Validate, then write:
      DIR/shackbox-roots.pem   one PEM block per root, with a header line
      DIR/<root>.der           one DER file per root (what the module stores)
      DIR/MANIFEST.txt         roots with sizes/expiry + which .der per host

python3 tools/build_ca_bundle.py --host api.weather.gov
    Print the root(s) and .der file name(s) that one host needs.
```

Integrity is enforced by the **SHA-256 pin** on each root's DER (exact,
`hashlib`); the DER size, the self-signed-root shape (issuer DN == subject DN)
and the expiry date are re-derived from the certificate with a small built-in
DER reader and compared to the pins, so a swapped file, a corrupted file or a
stale expiry all fail the build before anything is written. `tools/ca_roots/`
holds `roots.json` (the pins and the host→root map) and `pem/` (the five root
certificates).

`tools/test_ca_bundle.py` (run `python3 tools/test_ca_bundle.py`) checks all of
this: every shipped root matches its pin/size/shape/expiry, the PEM reader
rejects empty / junk / multi-cert input, a flipped byte changes the SHA-256, a
truncated cert is refused (not a crash), all seven task hosts are mapped to
known roots, a build round-trips the DER pins, and a wrong pin makes the build
refuse. The tool's own `--check` and the DER parser were cross-checked against
`openssl` during development (same notAfter and same DER SHA-256 for all five
roots).

## Method and limits

The proxy in this cloud environment re-terminates TLS, so `openssl s_client`
here returns the proxy's certificate, not the server's real chain. The chains
above were therefore established from sources that report the **real** issuer:
- Certificate Transparency (Cert Spotter `api.certspotter.com`) for the leaf
  issuer of each host;
- Qualys SSL Labs cached assessments for the full chain and trust-store flags
  of several hosts (api.weather.gov, wspr.live, api.winlink.org,
  pskreporter.info);
- each server's own response headers for the fronting (GitHub Pages, Fastly,
  CloudFront, Cloudflare, AWS);
- the five root certificates themselves downloaded from the CAs' publication
  points and confirmed identical (by SHA-256) to the Mozilla store.

TI SimpleLink behaviour is from TI's public documentation (SWRU455M, SWRU368C,
the CC32xx certificate-catalog README) and our own reading of
`firmware/src/wifi/tcp_stream.c`. No GPL/LGPL/AGPL source was read.

What is **not** established here, and needs the radio (issue #108):
- whether a user CA DER file alone verifies on this module, or the catalog
  check must be disabled (SWRU455M §7.5.4);
- whether the module's shipped catalog already lists any of these roots;
- that the module negotiates ECDHE-ECDSA for the P-384 GTS Root R4
  (pskreporter, dvref);
- the actual flash write (needs Bruce's OK, per #108).

## built / tested / not done

**Built**
- `tools/ca_roots/pem/` — the five root certs (ISRG Root X1, Amazon Root CA 1,
  Starfield Services Root G2, GTS Root R1, GTS Root R4), from the CAs'
  publication points.
- `tools/ca_roots/roots.json` — pins (SHA-256, DER size, key, expiry, source)
  and the host→root map for all seven task hosts.
- `tools/build_ca_bundle.py` — validates and builds the PEM bundle, per-root DER
  files and a manifest (stdlib only).
- `tools/test_ca_bundle.py` — tests for the tool and the roots.
- `docs/PROVENANCE.md` — rows for the roots and their sources.

**Tested (PC only)**
- `python3 tools/test_ca_bundle.py` passes (5 roots, 7 hosts).
- `--check`, `--host` and `--out` run; the emitted DER files and PEM bundle
  match the pins and parse under `openssl` (5 certs, right subjects, right
  notAfter dates).
- The pure-Python DER parser's notAfter and self-signed result were
  cross-checked against `openssl x509` for all five roots.

**Not done**
- Nothing written to the Wi-Fi module; no live TLS chain fetched (the proxy
  re-terminates TLS, so CT/SSL-Labs/CA-publication were used instead).
- The firmware side (embed in APP.BIN, `\SHACKBOX\CONFIG` override,
  `SL_SO_SECURE_FILES_CA_FILE_NAME` per connection, the catalog-vs-user-CA
  decision, turning the check back on) is not touched — `firmware/` is off
  limits for this task and this is issue #108's own work, on the radio.
- The catalog/ECDSA questions above must be confirmed on Bruce's radio.
