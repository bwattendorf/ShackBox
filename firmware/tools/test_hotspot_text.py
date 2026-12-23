#!/usr/bin/env python3
"""The hotspot's words when a reflector's host name is not found point to
the key that fixes it. Found 2026-12-23 on the radio (beta.1): XRF757 with
an empty HOST tried xrf757.xreflector.net, which no longer resolves (nor
does any XRFnnn there), and the page said only "reflector name not found";
the HOST prompt still offered "empty: XRFnnn.xreflector.net". Now the
not-found text names the HOST key's own label (screen, web dashboard and
console), and the prompt does not promise that an empty host works."""
import pathlib
import re
import sys

FW = pathlib.Path(__file__).resolve().parent.parent
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("FAIL", what)


en = dict(l.split("=", 1) for l in (FW / "src/ui/lang/en.txt").read_text(encoding="utf-8").splitlines()
          if "=" in l and not l.startswith("#"))
host_key = en.get("HOTSPOT_HOST", "")
check(host_key != "", "the HOST key's label")
nf = en.get("HOTSPOT_REFLECTOR_NAME_NOT_FOUND", "")
check(host_key and host_key in nf, f"the screen's not-found text names the {host_key!r} key: {nf!r}")
prompt = en.get("HOTSPOT_HOST_A_NAME_OR", "")
check("empty:" not in prompt.lower(), f"the HOST prompt does not offer an empty host: {prompt!r}")
js = (FW / "src/app/hotspot_json.c").read_text(encoding="utf-8")
names = re.search(r"hs_link_name.*?names\[\] = \{(.*?)\};", js, re.S)
check(bool(names), "hs_link_name's table")
if names:
    nf_js = [n for n in re.findall(r'"([^"]*)"', names.group(1)) if "not found" in n]
    check(len(nf_js) == 1 and host_key in nf_js[0], f"the console/web not-found name names {host_key!r}: {nf_js}")
print(f"test_hotspot_text: {checks} checks, {failed} failed")
sys.exit(1 if failed else 0)
