#!/usr/bin/env python3
"""Signed update manifests for the firmware's host test (src/tests/test_update.c)
with a TEST ONLY key: its secret is the SHA-256 of a public sentence, so
anybody can sign with it. It must never be built into a release (the
firmware's keys are in src/app/update_keys.h, none yet).

    python3 tools/upd_testsign.py pub KEY
    python3 tools/upd_testsign.py sign KEY OUT SEQ VERSION CHANNEL MIN_SEQ CARDPATH=FILE ...

KEY: "test" (the key the test trusts) or "other" (one it does not). The
format is docs/UPDATE_MANIFEST.md's. Ed25519 (RFC 8032 section 5.1) in
plain Python, written from the RFC, so the test needs nothing installed;
slow and not constant time: for tests only.
"""
import hashlib
import os
import sys

KEYS = {
    "test": b"ShackBox radio update host test: TEST ONLY key, never for releases",
    "other": b"ShackBox radio update host test: another TEST ONLY key, never trusted",
}

p = 2**255 - 19
L = 2**252 + 27742317777372353535851937790883648493
d = -121665 * pow(121666, p - 2, p) % p
SQRT_M1 = pow(2, (p - 1) // 4, p)


def recover_x(y, sign):
    x2 = (y * y - 1) * pow(d * y * y + 1, p - 2, p) % p
    if x2 == 0:
        return 0
    x = pow(x2, (p + 3) // 8, p)
    if (x * x - x2) % p:
        x = x * SQRT_M1 % p
    if x & 1 != sign:
        x = p - x
    return x


G_Y = 4 * pow(5, p - 2, p) % p
G = (recover_x(G_Y, 0), G_Y, 1, recover_x(G_Y, 0) * G_Y % p)


def add(P, Q):
    A = (P[1] - P[0]) * (Q[1] - Q[0]) % p
    B = (P[1] + P[0]) * (Q[1] + Q[0]) % p
    C = 2 * P[3] * Q[3] * d % p
    D = 2 * P[2] * Q[2] % p
    E, F, Gg, H = B - A, D - C, D + C, B + A
    return (E * F % p, Gg * H % p, F * Gg % p, E * H % p)


def mul(s, P):
    Q = (0, 1, 1, 0)
    while s:
        if s & 1:
            Q = add(Q, P)
        P = add(P, P)
        s >>= 1
    return Q


def encode(P):
    zi = pow(P[2], p - 2, p)
    x, y = P[0] * zi % p, P[1] * zi % p
    return int.to_bytes(y | (x & 1) << 255, 32, "little")


def h512(b):
    return int.from_bytes(hashlib.sha512(b).digest(), "little")


def expand(secret):
    h = hashlib.sha512(secret).digest()
    a = int.from_bytes(h[:32], "little")
    a &= (1 << 254) - 8
    a |= 1 << 254
    return a, h[32:]


def public(secret):
    a, _ = expand(secret)
    return encode(mul(a, G))


def sign(secret, msg):
    a, prefix = expand(secret)
    A = encode(mul(a, G))
    r = h512(prefix + msg) % L
    R = encode(mul(r, G))
    k = h512(R + A + msg) % L
    return R + int.to_bytes((r + k * a) % L, 32, "little")


def secret_of(name):
    return hashlib.sha256(KEYS[name]).digest()


def main(argv):
    if len(argv) == 3 and argv[1] == "pub":
        print(public(secret_of(argv[2])).hex())
        return 0
    if len(argv) >= 8 and argv[1] == "sign":
        key, out, seq, version, channel, min_seq = argv[2:8]
        model = os.environ.get("UPD_MODEL", "IC-705")  # the radio model (M1)
        text = "SBXUPD 1\nseq %s\nversion %s\nchannel %s\nmodel %s\nmin-seq %s\n" % (
            seq, version, channel, model, min_seq)
        if os.environ.get("UPD_NOTES"):  # the optional notes line (docs/UPDATE_MANIFEST.md)
            text += "notes %s\n" % os.environ["UPD_NOTES"]
        for spec in argv[8:]:
            path, _, local = spec.partition("=")
            data = open(local, "rb").read()
            text += "file %s %d %s\n" % (path, len(data), hashlib.sha256(data).hexdigest())
        text += "end\n"
        body = text.encode("ascii")
        sig = sign(secret_of(key), body)
        with open(out, "wb") as f:
            f.write(body + b"sig " + sig.hex().encode() + b"\n")
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
