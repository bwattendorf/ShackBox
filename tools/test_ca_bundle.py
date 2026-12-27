"""Tests for tools/build_ca_bundle.py: python3 tools/test_ca_bundle.py

Checks the root-CA bundle tool and the roots in tools/ca_roots/ (issue #108):
each shipped root matches its pinned SHA-256, DER size, self-signed shape and
expiry; the parser and the PEM reader reject bad input; the build writes a
bundle whose DER round-trips the pins; and every host maps to known roots.
No network, no radio.
"""

import hashlib
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_ca_bundle as b  # noqa: E402

fails = 0


def check(cond, msg):
    global fails
    if not cond:
        fails += 1
        print("FAIL:", msg)


cfg = b.load_config()

# 1. --check passes on the shipped roots (the real integrity gate).
check(b.cmd_check(cfg, warn_days=0) == 0, "cmd_check should pass on shipped roots")

# 2. Each root: file present, SHA-256 == pin, size == pin, self-signed,
#    notAfter == pin (re-derived from the DER, not trusted from the JSON).
for name, info in cfg["roots"].items():
    der, problems, _ = b.validate_root(name, info, warn_days=0)
    check(not problems, "%s: %s" % (name, "; ".join(problems)))
    check(der is not None, "%s: no DER" % name)
    if der is None:
        continue
    check(hashlib.sha256(der).hexdigest() == info["sha256_der"].lower(),
          "%s: sha256 must equal pin" % name)
    not_after, self_signed = b.parse_cert(der)
    check(self_signed, "%s: must be a self-signed root" % name)
    check(not_after == info["not_after"],
          "%s: parsed notAfter %s != pin %s" % (name, not_after, info["not_after"]))

# 3. pem_to_der rejects junk, empty, and multi-cert files.
one = open(os.path.join(b.HERE, "ca_roots", "pem", "GTS_Root_R4.pem")).read()
try:
    b.pem_to_der("no certificate here")
    check(False, "pem_to_der should reject text with no cert")
except b.CertError:
    pass
try:
    b.pem_to_der(one + "\n" + one)
    check(False, "pem_to_der should reject two certs in one file")
except b.CertError:
    pass
check(len(b.pem_to_der(one)) == cfg["roots"]["GTS_Root_R4"]["der_bytes"],
      "pem_to_der size for GTS_Root_R4")

# 4. A single flipped byte in the DER is caught (SHA-256 is the hard gate).
der4 = b.pem_to_der(one)
bad = bytearray(der4)
bad[40] ^= 0x01
check(hashlib.sha256(bytes(bad)).hexdigest()
      != cfg["roots"]["GTS_Root_R4"]["sha256_der"].lower(),
      "a flipped byte must change the SHA-256")

# 5. parse_cert rejects a truncated certificate rather than crashing.
try:
    b.parse_cert(der4[:20])
    check(False, "parse_cert should raise on a truncated cert")
except b.CertError:
    pass

# 6. Every host maps only to known roots; der_filename is stable/8.3-ish.
for host, h in cfg["hosts"].items():
    for r in h["roots"] + h.get("alt_roots", []):
        check(r in cfg["roots"], "host %s references unknown root %s" % (host, r))
check(b.der_filename("ISRG_Root_X1") == "shackbox_isrg_root_x1.der", "der_filename form")
check(b.der_filename("Starfield_Services_Root_G2")
      == "shackbox_starfield_services_root_g2.der", "der_filename hyphen->underscore")

# 7. The seven task hosts are all present.
for host in ("shackbox.app", "api.weather.gov", "services.swpc.noaa.gov",
             "wspr.live", "api.winlink.org", "report.pskreporter.info",
             "dvref.com"):
    check(host in cfg["hosts"], "host %s must be mapped" % host)

# 7b. The Heard Map asks these two names, not the ones above (the Wi-Fi task
#     looks a root up by the exact host): read from the library itself.
query = open(os.path.join(os.path.dirname(b.HERE), "crates", "heardmap", "src", "query.rs"), encoding="utf-8").read()
import re  # noqa: E402

asked = re.findall(r'pub const \w+_HOST: &str = "([^"]+)";', query)
check(len(asked) == 2, "the Heard Map's two hosts are read from crates/heardmap")
for host in asked:
    check(host in cfg["hosts"], "host %s (the Heard Map's) must be mapped" % host)

# 8. A build writes a PEM bundle and per-root DER files that match the pins.
with tempfile.TemporaryDirectory() as out:
    check(b.cmd_build(cfg, out, warn_days=0) == 0, "cmd_build should succeed")
    bundle = os.path.join(out, "shackbox-roots.pem")
    check(os.path.exists(bundle), "bundle PEM written")
    text = open(bundle).read()
    check(text.count("BEGIN CERTIFICATE") == len(cfg["roots"]),
          "bundle has one cert per root")
    for name, info in cfg["roots"].items():
        p = os.path.join(out, b.der_filename(name))
        check(os.path.exists(p), "%s DER written" % name)
        if os.path.exists(p):
            dsha = hashlib.sha256(open(p, "rb").read()).hexdigest()
            check(dsha == info["sha256_der"].lower(),
                  "%s emitted DER matches pin" % name)
    check(os.path.exists(os.path.join(out, "MANIFEST.txt")), "MANIFEST written")

# 9. A wrong pin must make the build refuse (no bundle written).
import copy  # noqa: E402

badcfg = copy.deepcopy(cfg)
badcfg["roots"]["GTS_Root_R4"]["sha256_der"] = "00" * 32
with tempfile.TemporaryDirectory() as out:
    check(b.cmd_build(badcfg, out, warn_days=0) != 0,
          "cmd_build must refuse a wrong pin")
    check(not os.path.exists(os.path.join(out, "shackbox-roots.pem")),
          "no bundle written when a pin is wrong")

# 10. --c-header generates the firmware embedded-DER header, and the copy
#     committed at firmware/src/wifi/wifi_roots_der.h matches it exactly
#     (so the firmware's shipped roots cannot drift from the pins). The header
#     must name every root's DER array/file and every task host.
with tempfile.TemporaryDirectory() as out:
    hp = os.path.join(out, "wifi_roots_der.h")
    check(b.cmd_c_header(cfg, hp, warn_days=0) == 0, "cmd_c_header should succeed")
    gen = open(hp, "r", encoding="utf-8").read()
check("WIFI_ROOTS_EMBEDDED_N %d" % len(cfg["roots"]) in gen,
      "c-header declares the root count")
check("WIFI_ROOTS_HOSTS_EMBEDDED_N %d" % len(cfg["hosts"]) in gen,
      "c-header declares the host count")
for name in cfg["roots"]:
    check(b.c_ident(name) in gen, "c-header has a DER array for %s" % name)
    check(('"%s"' % b.der_filename(name)) in gen,
          "c-header names %s's DER file" % name)
for host in cfg["hosts"]:
    check(('"%s"' % host) in gen, "c-header maps host %s" % host)
header_path = os.path.join(os.path.dirname(b.HERE), "firmware", "src", "wifi",
                           "wifi_roots_der.h")
if os.path.exists(header_path):
    committed = open(header_path, "r", encoding="utf-8").read()
    check(committed == gen,
          "firmware/src/wifi/wifi_roots_der.h is stale: regenerate with "
          "`python3 tools/build_ca_bundle.py --c-header firmware/src/wifi/wifi_roots_der.h`")
else:
    check(False, "firmware/src/wifi/wifi_roots_der.h is missing")

# 11. The Wi-Fi task follows the SET row and nothing else (what counts as ON:
#     firmware/src/tests/test_wifi_roots.c).
wifi_c = open(os.path.join(os.path.dirname(header_path), "wifi.c"), "r", encoding="utf-8").read()
check(wifi_c.count("wifi_roots_poll(") == 1 and "wifi_roots_poll(wifi_roots_wanted());" in wifi_c,
      "wifi.c asks for the roots by the SET row")
check("if (!wifi_roots_wanted())\n                wifi_roots_set_enabled(0);" in wifi_c,
      "wifi.c sees the row OFF with the Wi-Fi off too")

if fails:
    print("%d test(s) failed." % fails)
    sys.exit(1)
print("all CA-bundle tests passed (%d roots, %d hosts)."
      % (len(cfg["roots"]), len(cfg["hosts"])))
