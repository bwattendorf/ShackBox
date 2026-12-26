#!/usr/bin/env python3
"""Put chosen certificates into a made-up .p12, in a chosen order:

    certbags.py in.p12 out.p12 PASSWORD a.crt [b.crt ...]      (DER files)

`openssl pkcs12 -export` always writes the key's own certificate, and first.
The radio must also find it after another one, and refuse a file that has
only others (crates/tq8/tests/p12_vectors.rs). in.p12 is one of OpenSSL's
made with `-certpbe NONE`; its certificate bags are replaced and the MAC
(SHA-256, RFC 7292 appendix B) is made again. For make.sh's data only."""
import hashlib
import hmac
import sys


def tlv(tag, body):
    n = len(body)
    if n < 128:
        return bytes([tag, n]) + body
    size = n.to_bytes((n.bit_length() + 7) // 8, "big")
    return bytes([tag, 0x80 | len(size)]) + size + body


def items(b):
    """the (tag, content, whole) of each value in b"""
    out, i = [], 0
    while i < len(b):
        n, at = b[i + 1], i + 2
        if n & 0x80:
            k = n & 0x7F
            n, at = int.from_bytes(b[at : at + k], "big"), at + k
        out.append((b[i], b[at : at + n], b[i : at + n]))
        i = at + n
    return out


def mac_key(password, salt, rounds):
    def fill(x):
        return (x * (64 // len(x) + 2))[: 64 * ((len(x) + 63) // 64)]

    a = bytes([3]) * 64 + fill(salt) + fill((password + "\0").encode("utf-16-be"))
    for _ in range(rounds):
        a = hashlib.sha256(a).digest()
    return a


DATA = bytes.fromhex("06092a864886f70d010701")
CERT_BAG = bytes.fromhex("060b2a864886f70d010c0a0103")
X509 = bytes.fromhex("060a2a864886f70d01091601")


def main():
    source, target, password, *certs = sys.argv[1:]
    pfx = items(items(open(source, "rb").read())[0][1])
    safe = items(items(items(pfx[1][1])[1][1])[0][1])[0][1]
    parts, put = [], 0
    for _, part, whole in items(safe):
        kind, content = items(part)
        if kind[2] == DATA:
            bags = items(items(items(content[1])[0][1])[0][1])
            if bags and all(items(b[1])[0][2] == CERT_BAG for b in bags):
                new = b"".join(
                    tlv(0x30, CERT_BAG + tlv(0xA0, tlv(0x30, X509 + tlv(0xA0, tlv(4, open(c, "rb").read())))))
                    for c in certs
                )
                whole = tlv(0x30, DATA + tlv(0xA0, tlv(4, tlv(0x30, new))))
                put += 1
        parts.append(whole)
    assert put == 1, "one bag of plain certificates (-certpbe NONE)"
    safe = tlv(0x30, b"".join(parts))
    digest, salt, *rounds = items(pfx[2][1])
    key = mac_key(password, salt[1], int.from_bytes(rounds[0][1], "big") if rounds else 1)
    algorithm = items(digest[1])[0][2]
    mac = tlv(0x30, algorithm + tlv(4, hmac.new(key, safe, hashlib.sha256).digest()))
    body = pfx[0][2] + tlv(0x30, DATA + tlv(0xA0, tlv(4, safe)))
    body += tlv(0x30, mac + salt[2] + b"".join(r[2] for r in rounds))
    open(target, "wb").write(tlv(0x30, body))


main()
