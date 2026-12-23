//! Ed25519 signature checking (RFC 8032, section 5.1), written from the
//! RFC. Field elements mod p = 2^255 - 19 are sixteen 16-bit limbs held in
//! `i64`, so every product fits without overflow; points are in extended
//! coordinates (X, Y, Z, T) with the unified addition of RFC 8032 5.1.4.
//!
//! Only public data is handled when checking, so nothing here tries to be
//! constant time. Signing (feature `sign`) is for tests and an offline
//! release tool on a PC; it is not constant time either and must never be
//! built into the firmware.
//!
//! The check is the "cofactorless" equation [S]B = R + [k]A, which RFC
//! 8032 5.1.7 says is sufficient. S must be below L, and A and R must
//! decode (5.1.3: y below p, a square root exists, no "negative zero").

use crate::sha512::Sha512;

type Fe = [i64; 16];

const ZERO: Fe = [0; 16];
const ONE: Fe = {
    let mut o = [0i64; 16];
    o[0] = 1;
    o
};

/// The group order L = 2^252 + 27742317777372353535851937790883648493,
/// little endian.
pub const L: [u8; 32] = [
    0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10,
];

fn carry(o: &mut Fe) {
    for i in 0..16 {
        o[i] += 1 << 16;
        let c = o[i] >> 16;
        if i < 15 {
            o[i + 1] += c - 1;
        } else {
            o[0] += 38 * (c - 1);
        }
        o[i] -= c << 16;
    }
}

fn add(a: &Fe, b: &Fe) -> Fe {
    let mut o = ZERO;
    for i in 0..16 {
        o[i] = a[i] + b[i];
    }
    o
}

fn sub(a: &Fe, b: &Fe) -> Fe {
    let mut o = ZERO;
    for i in 0..16 {
        o[i] = a[i] - b[i];
    }
    o
}

fn mul(a: &Fe, b: &Fe) -> Fe {
    let mut t = [0i64; 31];
    for i in 0..16 {
        for j in 0..16 {
            t[i + j] += a[i] * b[j];
        }
    }
    // 2^256 = 38 mod p.
    for i in 0..15 {
        t[i] += 38 * t[i + 16];
    }
    let mut o = ZERO;
    o.copy_from_slice(&t[..16]);
    carry(&mut o);
    carry(&mut o);
    o
}

fn sq(a: &Fe) -> Fe {
    mul(a, a)
}

/// Swap `p` and `q` when `b` is 1.
fn cswap(p: &mut Fe, q: &mut Fe, b: i64) {
    let c = !(b - 1);
    for i in 0..16 {
        let t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

/// The canonical 32-byte encoding (value below p).
fn pack(n: &Fe) -> [u8; 32] {
    let mut t = *n;
    carry(&mut t);
    carry(&mut t);
    carry(&mut t);
    for _ in 0..2 {
        let mut m = ZERO;
        m[0] = t[0] - 0xffed;
        for i in 1..15 {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        let b = (m[15] >> 16) & 1;
        m[14] &= 0xffff;
        // No borrow: t was at least p, so take t - p.
        cswap(&mut t, &mut m, 1 - b);
    }
    let mut o = [0u8; 32];
    for i in 0..16 {
        o[2 * i] = (t[i] & 0xff) as u8;
        o[2 * i + 1] = ((t[i] >> 8) & 0xff) as u8;
    }
    o
}

/// The low 255 bits of `s` (the top bit is ignored).
fn unpack(s: &[u8; 32]) -> Fe {
    let mut o = ZERO;
    for i in 0..16 {
        o[i] = i64::from(s[2 * i]) + (i64::from(s[2 * i + 1]) << 8);
    }
    o[15] &= 0x7fff;
    o
}

fn fe_eq(a: &Fe, b: &Fe) -> bool {
    pack(a) == pack(b)
}

fn parity(a: &Fe) -> u8 {
    pack(a)[0] & 1
}

/// `a` to the power `e` (little-endian bytes).
fn pow(a: &Fe, e: &[u8; 32]) -> Fe {
    let mut c = ONE;
    for bit in (0..256).rev() {
        c = sq(&c);
        if (e[bit / 8] >> (bit % 8)) & 1 == 1 {
            c = mul(&c, a);
        }
    }
    c
}

/// 1 / a = a^(p - 2).
fn inv(a: &Fe) -> Fe {
    let mut e = [0xffu8; 32];
    e[0] = 0xeb; // p - 2 = 2^255 - 21
    e[31] = 0x7f;
    pow(a, &e)
}

/// a^((p - 5) / 8) = a^(2^252 - 3).
fn pow2523(a: &Fe) -> Fe {
    let mut e = [0xffu8; 32];
    e[0] = 0xfd;
    e[31] = 0x0f;
    pow(a, &e)
}

fn small(v: i64) -> Fe {
    let mut o = ZERO;
    o[0] = v;
    carry(&mut o);
    o
}

/// The curve's constants, worked out from their definitions.
struct Consts {
    d: Fe,
    d2: Fe,
    sqrtm1: Fe,
}

impl Consts {
    fn new() -> Self {
        // d = -121665 / 121666
        let d = mul(&sub(&ZERO, &small(121_665)), &inv(&small(121_666)));
        let d2 = add(&d, &d);
        // 2 is not a square mod p (p = 5 mod 8), so 2^((p-1)/4) squares to -1.
        let mut e = [0xffu8; 32];
        e[0] = 0xfb; // (p - 1) / 4 = 2^253 - 5
        e[31] = 0x1f;
        let sqrtm1 = pow(&small(2), &e);
        Consts { d, d2, sqrtm1 }
    }
}

/// A point in extended coordinates: x = X/Z, y = Y/Z, x*y = T/Z.
#[derive(Clone, Copy)]
struct Point {
    x: Fe,
    y: Fe,
    z: Fe,
    t: Fe,
}

const IDENTITY: Point = Point {
    x: ZERO,
    y: ONE,
    z: ONE,
    t: ZERO,
};

fn padd(p: &Point, q: &Point, k: &Consts) -> Point {
    let a = mul(&sub(&p.y, &p.x), &sub(&q.y, &q.x));
    let b = mul(&add(&p.y, &p.x), &add(&q.y, &q.x));
    let c = mul(&mul(&p.t, &k.d2), &q.t);
    let zz = mul(&p.z, &q.z);
    let d = add(&zz, &zz);
    let e = sub(&b, &a);
    let f = sub(&d, &c);
    let g = add(&d, &c);
    let h = add(&b, &a);
    Point {
        x: mul(&e, &f),
        y: mul(&g, &h),
        z: mul(&f, &g),
        t: mul(&e, &h),
    }
}

/// [s]P for a little-endian 256-bit scalar.
fn smul(p: &Point, s: &[u8; 32], k: &Consts) -> Point {
    let mut r = IDENTITY;
    for bit in (0..256).rev() {
        r = padd(&r, &r, k);
        if (s[bit / 8] >> (bit % 8)) & 1 == 1 {
            r = padd(&r, p, k);
        }
    }
    r
}

fn same_point(p: &Point, q: &Point) -> bool {
    fe_eq(&mul(&p.x, &q.z), &mul(&q.x, &p.z)) && fe_eq(&mul(&p.y, &q.z), &mul(&q.y, &p.z))
}

#[cfg(feature = "sign")]
fn encode(p: &Point) -> [u8; 32] {
    let zi = inv(&p.z);
    let x = mul(&p.x, &zi);
    let y = mul(&p.y, &zi);
    let mut o = pack(&y);
    o[31] ^= parity(&x) << 7;
    o
}

/// RFC 8032 5.1.3.
fn decode(s: &[u8; 32], k: &Consts) -> Option<Point> {
    let sign = s[31] >> 7;
    let y = unpack(s);
    // y must be below p: the low 255 bits must be the canonical encoding.
    let mut low = *s;
    low[31] &= 0x7f;
    if pack(&y) != low {
        return None;
    }
    let yy = sq(&y);
    let u = sub(&yy, &ONE);
    let v = add(&mul(&k.d, &yy), &ONE);
    let v3 = mul(&sq(&v), &v);
    let v7 = mul(&sq(&v3), &v);
    let mut x = mul(&mul(&u, &v3), &pow2523(&mul(&u, &v7)));
    let vxx = mul(&v, &sq(&x));
    if !fe_eq(&vxx, &u) {
        if fe_eq(&vxx, &sub(&ZERO, &u)) {
            x = mul(&x, &k.sqrtm1);
        } else {
            return None;
        }
    }
    let xb = pack(&x);
    if xb == [0u8; 32] && sign == 1 {
        return None;
    }
    if parity(&x) != sign {
        x = sub(&ZERO, &x);
    }
    let t = mul(&x, &y);
    Some(Point { x, y, z: ONE, t })
}

fn base(k: &Consts) -> Option<Point> {
    let mut b = [0x66u8; 32];
    b[0] = 0x58; // y = 4/5, x even
    decode(&b, k)
}

/// a < b for little-endian numbers.
fn less_le(a: &[u8; 32], b: &[u8; 32]) -> bool {
    for i in (0..32).rev() {
        if a[i] != b[i] {
            return a[i] < b[i];
        }
    }
    false
}

/// A little-endian number of up to 64 bytes, mod L, by shift and subtract.
pub fn reduce(n: &[u8]) -> [u8; 32] {
    let mut lw = [0u32; 9];
    for (i, w) in lw.iter_mut().take(8).enumerate() {
        *w = u32::from_le_bytes([L[4 * i], L[4 * i + 1], L[4 * i + 2], L[4 * i + 3]]);
    }
    let mut r = [0u32; 9];
    for byte in n.iter().rev() {
        for b in (0..8).rev() {
            // r = 2r + bit
            let mut c = u32::from((byte >> b) & 1);
            for w in r.iter_mut() {
                let nc = *w >> 31;
                *w = (*w << 1) | c;
                c = nc;
            }
            // if r >= L: r -= L
            let mut ge = true;
            for i in (0..9).rev() {
                if r[i] != lw[i] {
                    ge = r[i] > lw[i];
                    break;
                }
            }
            if ge {
                let mut borrow = 0u64;
                for i in 0..9 {
                    let d = u64::from(r[i])
                        .wrapping_sub(u64::from(lw[i]))
                        .wrapping_sub(borrow);
                    r[i] = d as u32;
                    borrow = (d >> 63) & 1;
                }
            }
        }
    }
    let mut o = [0u8; 32];
    for (i, w) in r.iter().take(8).enumerate() {
        o[4 * i..4 * i + 4].copy_from_slice(&w.to_le_bytes());
    }
    o
}

/// Check an Ed25519 signature over a message given in parts (the parts
/// are hashed as one message). True only for a valid signature by `pk`.
pub fn verify_parts(pk: &[u8; 32], parts: &[&[u8]], sig: &[u8; 64]) -> bool {
    let mut r = [0u8; 32];
    let mut s = [0u8; 32];
    r.copy_from_slice(&sig[..32]);
    s.copy_from_slice(&sig[32..]);
    if !less_le(&s, &L) {
        return false;
    }
    let k = Consts::new();
    let (Some(a), Some(rp), Some(b)) = (decode(pk, &k), decode(&r, &k), base(&k)) else {
        return false;
    };
    let mut h = Sha512::new();
    h.update(&r);
    h.update(pk);
    for p in parts {
        h.update(p);
    }
    let kk = reduce(&h.finish());
    let lhs = smul(&b, &s, &k);
    let rhs = padd(&rp, &smul(&a, &kk, &k), &k);
    same_point(&lhs, &rhs)
}

/// Check an Ed25519 signature over `msg`.
pub fn verify(pk: &[u8; 32], msg: &[u8], sig: &[u8; 64]) -> bool {
    verify_parts(pk, &[msg], sig)
}

#[cfg(feature = "sign")]
fn expand(secret: &[u8; 32]) -> ([u8; 32], [u8; 32]) {
    let h = crate::sha512::sha512(&[secret]);
    let mut a = [0u8; 32];
    let mut prefix = [0u8; 32];
    a.copy_from_slice(&h[..32]);
    prefix.copy_from_slice(&h[32..]);
    a[0] &= 248;
    a[31] &= 127;
    a[31] |= 64;
    (a, prefix)
}

/// The public key of a 32-byte secret (RFC 8032 5.1.5). Test and tool use
/// only.
#[cfg(feature = "sign")]
pub fn public_key(secret: &[u8; 32]) -> Option<[u8; 32]> {
    let k = Consts::new();
    let (a, _) = expand(secret);
    Some(encode(&smul(&base(&k)?, &a, &k)))
}

/// (a * b + c) mod L for little-endian 32-byte numbers.
#[cfg(feature = "sign")]
fn muladd(a: &[u8; 32], b: &[u8; 32], c: &[u8; 32]) -> [u8; 32] {
    let mut t = [0u64; 65];
    for i in 0..32 {
        for j in 0..32 {
            t[i + j] += u64::from(a[i]) * u64::from(b[j]);
        }
    }
    for i in 0..32 {
        t[i] += u64::from(c[i]);
    }
    let mut o = [0u8; 65];
    let mut carry = 0u64;
    for i in 0..65 {
        let v = t[i] + carry;
        o[i] = (v & 0xff) as u8;
        carry = v >> 8;
    }
    reduce(&o)
}

/// Sign `msg` (RFC 8032 5.1.6). Test and offline tool use only.
#[cfg(feature = "sign")]
pub fn sign(secret: &[u8; 32], msg: &[u8]) -> Option<[u8; 64]> {
    let k = Consts::new();
    let b = base(&k)?;
    let (a, prefix) = expand(secret);
    let pk = encode(&smul(&b, &a, &k));
    let r = reduce(&crate::sha512::sha512(&[&prefix, msg]));
    let rr = encode(&smul(&b, &r, &k));
    let kk = reduce(&crate::sha512::sha512(&[&rr, &pk, msg]));
    let s = muladd(&kk, &a, &r);
    let mut sig = [0u8; 64];
    sig[..32].copy_from_slice(&rr);
    sig[32..].copy_from_slice(&s);
    Some(sig)
}
