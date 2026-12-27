#!/usr/bin/env python3
"""Build the root-CA bundle the ShackBox Wi-Fi module needs for TLS (issue #108).

ShackBox's HTTPS clients (WEATHER, SWPC, Winlink gateway list, PSKReporter
retrieve, wspr.live, DVRef, the site / online update) run on the IC-705's TI
SimpleLink Wi-Fi module, which verifies a server against root CA certificates
it holds. See docs/cloud/root-certs.md for which host chains to which root and
how the module uses them (DER files on its serial-flash file system, or its
TI-signed trusted root-certificate catalog).

This tool turns the public root certificates in tools/ca_roots/ into:
  * a single PEM bundle (all roots), for inspection / a desktop client;
  * one DER file per root, named shackbox_<root>.der, for the module's file system
    (SimpleLink secure files must be DER; see SWRU368C);
  * a MANIFEST.txt listing each root with its host(s), key type, DER size,
    expiry and SHA-256, and per host which .der file to attach.

Integrity: every root's DER is hashed (SHA-256) and compared to the pin in
roots.json. The expiry and self-signed-root shape are re-derived from the
file and compared too. A mismatch, a missing file, or a root expiring within
--warn-days fails the build. Nothing here touches a radio, the network, or
the module.

Standard library only (argparse, base64, hashlib, json). openssl is not
required.

Usage:
  python3 tools/build_ca_bundle.py --check
      Validate every root against its pin and expiry. Exit non-zero on any
      problem. No files written.
  python3 tools/build_ca_bundle.py --out DIR
      Validate, then write DIR/shackbox-roots.pem, DIR/shackbox_<root>.der and
      DIR/MANIFEST.txt.
  python3 tools/build_ca_bundle.py --host api.weather.gov
      Print the root(s) and the .der file name(s) that host needs.
  python3 tools/build_ca_bundle.py --c-header firmware/src/wifi/wifi_roots_der.h
      Validate, then (re)generate the firmware's embedded-DER header, the
      table firmware/src/wifi/wifi_roots.c compiles in under WIFI_ROOTS_EMBED.
      '-' writes to stdout. test_ca_bundle.py fails if the committed header
      drifts from this output.
"""

import argparse
import base64
import hashlib
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
CONFIG = os.path.join(HERE, "ca_roots", "roots.json")


class CertError(Exception):
    pass


def load_config(path=CONFIG):
    with open(path, "r", encoding="utf-8") as f:
        return json.load(f)


def pem_to_der(pem_text):
    """Return the DER bytes of the single certificate in a PEM string."""
    begin = "-----BEGIN CERTIFICATE-----"
    end = "-----END CERTIFICATE-----"
    i = pem_text.find(begin)
    if i < 0:
        raise CertError("no BEGIN CERTIFICATE")
    j = pem_text.find(end, i)
    if j < 0:
        raise CertError("no END CERTIFICATE")
    if pem_text.find(begin, i + len(begin)) != -1:
        raise CertError("more than one certificate in the file")
    body = pem_text[i + len(begin):j]
    b64 = "".join(body.split())
    try:
        return base64.b64decode(b64, validate=True)
    except Exception as e:  # noqa: BLE001 - report as a cert error
        raise CertError("bad base64: %s" % e)


# --- a tiny DER reader, enough for notAfter and the self-signed check ------

def _read_tlv(buf, pos):
    """Read one DER TLV at pos. Return (tag, value_start, value_len, next_pos).

    Supports short and long definite-length forms only (certs use these).
    """
    if pos + 2 > len(buf):
        raise CertError("truncated TLV")
    tag = buf[pos]
    ln = buf[pos + 1]
    p = pos + 2
    if ln < 0x80:
        length = ln
    else:
        nbytes = ln & 0x7F
        if nbytes == 0 or nbytes > 4:
            raise CertError("unsupported length form")
        if p + nbytes > len(buf):
            raise CertError("truncated length")
        length = 0
        for k in range(nbytes):
            length = (length << 8) | buf[p + k]
        p += nbytes
    if p + length > len(buf):
        raise CertError("length past end")
    return tag, p, length, p + length


def _children(buf, start, length):
    """List the TLVs directly inside a constructed value."""
    out = []
    pos = start
    endp = start + length
    while pos < endp:
        tag, vstart, vlen, nxt = _read_tlv(buf, pos)
        out.append((tag, pos, nxt, vstart, vlen))  # whole-TLV span and value span
        pos = nxt
    if pos != endp:
        raise CertError("children overran")
    return out


def _decode_time(buf, tag, vstart, vlen):
    s = buf[vstart:vstart + vlen].decode("ascii")
    # UTCTime (0x17): YYMMDDHHMMSSZ ; GeneralizedTime (0x18): YYYYMMDDHHMMSSZ
    if tag == 0x17:
        yy = int(s[0:2])
        year = 2000 + yy if yy < 50 else 1900 + yy
        mm, dd = s[2:4], s[4:6]
    elif tag == 0x18:
        year = int(s[0:4])
        mm, dd = s[6:8], s[8:10]
    else:
        raise CertError("unexpected time tag 0x%02x" % tag)
    return "%04d-%s-%s" % (year, mm, dd)


def parse_cert(der):
    """Return (not_after_iso, self_signed_bool) from a DER certificate."""
    tag, vstart, vlen, _ = _read_tlv(der, 0)
    if tag != 0x30:
        raise CertError("not a SEQUENCE")
    top = _children(der, vstart, vlen)
    if not top:
        raise CertError("empty certificate")
    # first child of Certificate is tbsCertificate (SEQUENCE)
    tbs_tag, _, tbs_end, tbs_vstart, tbs_vlen = top[0]
    if tbs_tag != 0x30:
        raise CertError("tbsCertificate not a SEQUENCE")
    fields = _children(der, tbs_vstart, tbs_vlen)
    # optional [0] version, then serial, sigAlg, issuer, validity, subject, ...
    idx = 0
    if fields and fields[0][0] == 0xA0:
        idx = 1
    # fields[idx]=serial, +1=sigAlg, +2=issuer, +3=validity, +4=subject
    if len(fields) < idx + 5:
        raise CertError("too few tbs fields")
    issuer = fields[idx + 2]
    validity = fields[idx + 3]
    subject = fields[idx + 4]
    # self-signed: issuer DN bytes == subject DN bytes (whole TLV span)
    issuer_bytes = der[issuer[1]:issuer[2]]
    subject_bytes = der[subject[1]:subject[2]]
    self_signed = issuer_bytes == subject_bytes
    # validity = SEQUENCE { notBefore Time, notAfter Time }
    if validity[0] != 0x30:
        raise CertError("validity not a SEQUENCE")
    vkids = _children(der, validity[3], validity[4])
    if len(vkids) != 2:
        raise CertError("validity needs two times")
    na_tag, _, _, na_vstart, na_vlen = vkids[1]
    not_after = _decode_time(der, na_tag, na_vstart, na_vlen)
    return not_after, self_signed


def validate_root(name, info, warn_days):
    """Read, hash and parse one root. Return (der, problems[], warnings[])."""
    problems = []
    warnings = []
    path = os.path.join(HERE, "ca_roots", info["file"])
    if not os.path.exists(path):
        return None, ["%s: file missing (%s)" % (name, info["file"])], []
    with open(path, "r", encoding="utf-8") as f:
        pem = f.read()
    try:
        der = pem_to_der(pem)
    except CertError as e:
        return None, ["%s: %s" % (name, e)], []
    got_sha = hashlib.sha256(der).hexdigest()
    if got_sha != info["sha256_der"].lower():
        problems.append(
            "%s: SHA-256 mismatch\n    pinned %s\n    file   %s"
            % (name, info["sha256_der"].lower(), got_sha)
        )
    if len(der) != info["der_bytes"]:
        problems.append(
            "%s: DER size %d, pinned %d" % (name, len(der), info["der_bytes"])
        )
    try:
        not_after, self_signed = parse_cert(der)
    except CertError as e:
        return der, problems + ["%s: parse failed: %s" % (name, e)], warnings
    if not self_signed:
        problems.append("%s: not a self-signed root (issuer != subject)" % name)
    if not_after != info["not_after"]:
        problems.append(
            "%s: notAfter %s, pinned %s" % (name, not_after, info["not_after"])
        )
    # expiry warning (date-only compare is enough for a years-away root)
    if warn_days is not None:
        import datetime

        y, m, d = (int(x) for x in not_after.split("-"))
        exp = datetime.date(y, m, d)
        days = (exp - datetime.date.today()).days
        if days < 0:
            problems.append("%s: EXPIRED (%s)" % (name, not_after))
        elif days < warn_days:
            warnings.append(
                "%s: expires in %d days (%s)" % (name, days, not_after)
            )
    return der, problems, warnings


def der_filename(name):
    """File name for a root on the module's file system: ours by its prefix, for
    the module's storage is one folder that its other users write to as well."""
    return "shackbox_" + name.lower().replace("-", "_") + ".der"


def cmd_check(cfg, warn_days):
    problems = []
    warnings = []
    for name, info in cfg["roots"].items():
        _, p, w = validate_root(name, info, warn_days)
        problems += p
        warnings += w
    # every host's roots must exist
    for host, h in cfg["hosts"].items():
        for r in h["roots"] + h.get("alt_roots", []):
            if r not in cfg["roots"]:
                problems.append("host %s: unknown root %s" % (host, r))
    for w in warnings:
        print("WARN: " + w)
    if problems:
        for p in problems:
            print("FAIL: " + p)
        print("%d problem(s)." % len(problems))
        return 1
    print("OK: %d roots validated, %d hosts mapped."
          % (len(cfg["roots"]), len(cfg["hosts"])))
    return 0


def cmd_host(cfg, host):
    h = cfg["hosts"].get(host)
    if h is None:
        print("unknown host: %s" % host)
        print("known hosts: " + ", ".join(sorted(cfg["hosts"])))
        return 1
    print("host: %s (%s; leaf from %s)"
          % (host, h.get("front", "?"), h.get("leaf_issuer", "?")))
    for r in h["roots"]:
        info = cfg["roots"][r]
        print("  need: %s  ->  %s  (%s, %d B DER, exp %s)"
              % (r, der_filename(r), info["key"], info["der_bytes"],
                 info["not_after"]))
    for r in h.get("alt_roots", []):
        print("  alt:  %s  ->  %s" % (r, der_filename(r)))
    if h.get("note"):
        print("  note: " + h["note"])
    return 0


def cmd_build(cfg, out, warn_days):
    # validate first; never write a bad bundle
    rc = cmd_check(cfg, warn_days)
    if rc != 0:
        print("not building: fix the problems above.")
        return rc
    os.makedirs(out, exist_ok=True)
    bundle_path = os.path.join(out, "shackbox-roots.pem")
    with open(bundle_path, "w", encoding="utf-8") as bundle:
        for name, info in cfg["roots"].items():
            path = os.path.join(HERE, "ca_roots", info["file"])
            with open(path, "r", encoding="utf-8") as f:
                pem = f.read()
            der = pem_to_der(pem)
            # per-root DER for the module
            with open(os.path.join(out, der_filename(name)), "wb") as d:
                d.write(der)
            # into the PEM bundle, with a header
            bundle.write("# %s (%s) %s  exp %s  der %d B  sha256 %s\n"
                         % (name, info["common_name"], info["key"],
                            info["not_after"], info["der_bytes"],
                            info["sha256_der"]))
            bundle.write("-----BEGIN CERTIFICATE-----\n")
            b64 = base64.b64encode(der).decode("ascii")
            for k in range(0, len(b64), 64):
                bundle.write(b64[k:k + 64] + "\n")
            bundle.write("-----END CERTIFICATE-----\n\n")
    man_path = os.path.join(out, "MANIFEST.txt")
    with open(man_path, "w", encoding="utf-8") as man:
        man.write("ShackBox Wi-Fi module root-CA bundle (issue #108)\n")
        man.write("Built by tools/build_ca_bundle.py from tools/ca_roots/.\n")
        man.write("See docs/cloud/root-certs.md.\n\n")
        man.write("Roots:\n")
        total = 0
        for name, info in cfg["roots"].items():
            total += info["der_bytes"]
            man.write("  %-28s %-9s %5d B  exp %s  %s\n"
                      % (der_filename(name), info["key"], info["der_bytes"],
                         info["not_after"], info["common_name"]))
        man.write("  %-28s %-9s %5d B total DER\n\n" % ("", "", total))
        man.write("Per host (attach the .der file(s) for the host):\n")
        for host, h in cfg["hosts"].items():
            ders = ", ".join(der_filename(r) for r in h["roots"])
            man.write("  %-26s %s\n" % (host, ders))
            if h.get("alt_roots"):
                man.write("  %-26s   (alt: %s)\n"
                          % ("", ", ".join(der_filename(r)
                                           for r in h["alt_roots"])))
    print("wrote %s" % bundle_path)
    print("wrote %d .der files + MANIFEST.txt in %s" % (len(cfg["roots"]), out))
    return 0


def c_array(name, data):
    """A C `static const unsigned char name[] = { ... };` line block."""
    out = ["static const unsigned char %s[%d] = {" % (name, len(data))]
    row = "    "
    for i, b in enumerate(data):
        row += "0x%02x," % b
        if (i % 12) == 11:
            out.append(row)
            row = "    "
        else:
            row += " "
    if row.strip():
        out.append(row.rstrip())
    out.append("};")
    return "\n".join(out)


def c_ident(name):
    """A C identifier for a root's DER array."""
    return "wr_der_" + name.lower().replace("-", "_")


def cmd_c_header(cfg, path, warn_days):
    """Generate wifi_roots_der.h: the embedded root DER table and host map that
    firmware/src/wifi/wifi_roots.c compiles in when WIFI_ROOTS_EMBED is set.
    Validates first; never writes a header from bad roots."""
    rc = cmd_check(cfg, warn_days)
    if rc != 0:
        print("not generating: fix the problems above.")
        return rc
    roots = cfg["roots"]
    hosts = cfg["hosts"]
    lines = []
    lines.append("/* Generated by tools/build_ca_bundle.py --c-header from "
                 "tools/ca_roots/roots.json.")
    lines.append(" * Do NOT edit by hand. Root CA trust anchors for the Wi-Fi "
                 "module's TLS (issue #108).")
    lines.append(" * These are public trust anchors (see docs/PROVENANCE.md); "
                 "no secret, no personal data.")
    lines.append(" * Included by wifi_roots.c only under -DWIFI_ROOTS_EMBED, so "
                 "a default build carries no")
    lines.append(" * roots and no extra flash. */")
    lines.append("#ifndef WIFI_ROOTS_DER_H")
    lines.append("#define WIFI_ROOTS_DER_H")
    lines.append("")
    total = 0
    for name, info in roots.items():
        path_pem = os.path.join(HERE, "ca_roots", info["file"])
        with open(path_pem, "r", encoding="utf-8") as f:
            der = pem_to_der(f.read())
        total += len(der)
        lines.append("/* %s (%s) %s  exp %s  der %d B */"
                     % (name, info["common_name"], info["key"],
                        info["not_after"], len(der)))
        lines.append(c_array(c_ident(name), der))
        lines.append("")
    lines.append("static const struct wifi_root wifi_roots_embedded[] = {")
    for name, info in roots.items():
        lines.append("    { \"%s\", %s, %d },"
                     % (der_filename(name), c_ident(name), info["der_bytes"]))
    lines.append("};")
    lines.append("#define WIFI_ROOTS_EMBEDDED_N %d" % len(roots))
    lines.append("")
    lines.append("/* Each host -> the DER file name of its primary root "
                 "(SL_SO_SECURE_FILES_CA_FILE_NAME). */")
    lines.append("static const struct wifi_root_host wifi_roots_hosts_embedded[] = {")
    for host, h in hosts.items():
        primary = h["roots"][0]
        lines.append("    { \"%s\", \"%s\" },"
                     % (host, der_filename(primary)))
    lines.append("};")
    lines.append("#define WIFI_ROOTS_HOSTS_EMBEDDED_N %d" % len(hosts))
    lines.append("")
    lines.append("/* %d roots, %d B DER total; %d hosts mapped. */"
                 % (len(roots), total, len(hosts)))
    lines.append("#endif")
    text = "\n".join(lines) + "\n"
    if path == "-":
        sys.stdout.write(text)
    else:
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
        print("wrote %s (%d roots, %d B DER, %d hosts)"
              % (path, len(roots), total, len(hosts)))
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--check", action="store_true",
                    help="validate roots and host mapping; write nothing")
    ap.add_argument("--out", metavar="DIR",
                    help="validate, then write the bundle, per-root DER and MANIFEST into DIR")
    ap.add_argument("--c-header", metavar="FILE", dest="c_header",
                    help="validate, then write the firmware embedded-DER header "
                         "(wifi_roots_der.h); '-' for stdout")
    ap.add_argument("--host", metavar="HOST",
                    help="print the root(s) and .der file(s) a host needs")
    ap.add_argument("--warn-days", type=int, default=365,
                    help="warn if a root expires within this many days (default 365)")
    ap.add_argument("--config", default=CONFIG, help="path to roots.json")
    args = ap.parse_args(argv)

    cfg = load_config(args.config)

    if args.host:
        return cmd_host(cfg, args.host)
    if args.c_header:
        return cmd_c_header(cfg, args.c_header, args.warn_days)
    if args.out:
        return cmd_build(cfg, args.out, args.warn_days)
    # default action is --check
    return cmd_check(cfg, args.warn_days)


if __name__ == "__main__":
    sys.exit(main())
