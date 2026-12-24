#!/usr/bin/env python3
"""The online update's trusted keys (src/app/update_keys.h): the ShackBox
release key and nothing else.

  - exactly one key, the release key Bruce made on 2026-12-24
    (34cc2203...cf8007, docs/RELEASE_KEY.md);
  - never the host tests' TEST key (tools/upd_testsign.py: its secret is
    the SHA-256 of a public sentence, anybody can sign with it), nor
    tools/upd_testsign.py's other keys;
  - nothing that looks like a secret key (a 64-byte array, the words
    "secret" or "private" in a value).

    python3 tools/test_update_keys.py [update_keys.h]

Prints "test_update_keys: N checks, M failed" (make test adds it up).
"""
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
KEYS_H = HERE.parent / "src" / "app" / "update_keys.h"
RELEASE_KEY = "34cc22031dcb5ffe312c020ee862b494f9db54ce5779c28df42ce51288cf8007"

checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print(f"test_update_keys: FAILED: {what}")


def test_keys():
    import importlib.util
    spec = importlib.util.spec_from_file_location("upd_testsign", HERE / "upd_testsign.py")
    ts = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ts)
    return {name: ts.public(ts.secret_of(name)).hex() for name in ts.KEYS}


def main():
    path = Path(sys.argv[1]) if len(sys.argv) > 1 else KEYS_H
    text = path.read_text()
    code = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    m = re.search(r"#define\s+UPD_NKEYS\s+(\d+)", code)
    check(m is not None and m.group(1) == "1", "UPD_NKEYS is 1 (the release key alone)")
    arr = re.search(r"upd_keys\s*\[[^\]]*\]\s*=\s*\{(.*?)\};", code, re.S)
    check(arr is not None, "the upd_keys table is there")
    data = bytes(int(b, 16) for b in re.findall(r"0x([0-9a-fA-F]{2})", arr.group(1))) if arr else b""
    check(len(data) == 32, f"the table holds one 32-byte key ({len(data)} bytes)")
    check(data.hex() == RELEASE_KEY, f"the key is the ShackBox release key ({data.hex()[:16]}...)")
    for name, pub in test_keys().items():
        check(pub not in data.hex() and pub not in text.lower().replace("0x", "").replace(", ", ""),
              f"upd_testsign.py's {name!r} key is not trusted")
    all_bytes = re.findall(r"\{([^{}]*)\}", code, re.S)
    for blob in all_bytes:
        n = len(re.findall(r"0x[0-9a-fA-F]{2}", blob))
        check(n != 64, "no 64-byte array (the size of an Ed25519 secret key with its public half)")
    check(not re.search(r"secret\s*[=:]|private\s*[=:]|BEGIN .*KEY", code, re.I), "no secret in the code")
    print(f"test_update_keys: {checks} checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
