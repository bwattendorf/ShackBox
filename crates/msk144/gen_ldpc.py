#!/usr/bin/env python3
"""Generate an own (128,80) regular LDPC code for the MSK144 crate.

The MSK144 paper (Franke & Taylor, QEX Sep/Oct 2017) describes WSJT-X's code
as a binary (128,80) LDPC with a 48x128 parity-check matrix, three 1s per
column and eight per row. The paper does NOT publish the matrix (it points to
WSJT-X, which is GPL and must not be read). So this script builds OUR OWN
(3,8)-regular (128,80) matrix with a fixed seed, with the message bits as the
first 80 code positions and the parity bits as the last 48, arranged so the
trailing 48x48 block is invertible over GF(2) for a simple systematic encoder.

It emits crates/msk144/src/tables.rs. The crate's tests re-check every
property (column weight 3, row weight 8, generator consistent with H).

This file is our own; no WSJT-X code was read. Run with CPython 3, no deps.
"""
import random

ROWS = 48
COLS = 128
K = 80          # message bits (code positions 0..79)
M = ROWS        # parity bits (code positions 80..127)
COL_W = 3
ROW_W = 8


def gf2_invertible(rows):
    """rows: list of ints (bitmasks, M bits). Return True if MxM is invertible."""
    a = list(rows)
    n = len(a)
    for col in range(n):
        piv = None
        for r in range(col, n):
            if (a[r] >> col) & 1:
                piv = r
                break
        if piv is None:
            return False
        a[col], a[piv] = a[piv], a[col]
        for r in range(n):
            if r != col and ((a[r] >> col) & 1):
                a[r] ^= a[col]
    return True


def gf2_inverse(rows):
    """Invert an MxM GF(2) matrix given as list of int bitmasks; return list."""
    n = len(rows)
    a = list(rows)
    inv = [1 << i for i in range(n)]
    for col in range(n):
        piv = None
        for r in range(col, n):
            if (a[r] >> col) & 1:
                piv = r
                break
        assert piv is not None
        a[col], a[piv] = a[piv], a[col]
        inv[col], inv[piv] = inv[piv], inv[col]
        for r in range(n):
            if r != col and ((a[r] >> col) & 1):
                a[r] ^= a[col]
                inv[r] ^= inv[col]
    return inv


def count_4cycles(chk_vars):
    """Number of length-4 cycles: pairs of checks sharing >=2 variables."""
    n = 0
    sets = [set(v) for v in chk_vars]
    for i in range(len(sets)):
        for j in range(i + 1, len(sets)):
            common = len(sets[i] & sets[j])
            if common >= 2:
                n += common * (common - 1) // 2
    return n


def build(seed):
    """Build a simple (3,8)-regular bipartite graph by the configuration model
    with rejection of duplicate edges. Return (chk_vars) or None on failure."""
    rng = random.Random(seed)
    for _attempt in range(200):
        var_stubs = []
        for v in range(COLS):
            var_stubs += [v] * COL_W
        rng.shuffle(var_stubs)
        chk_vars = [[] for _ in range(ROWS)]
        ok = True
        # Assign var stubs to checks so each check gets exactly ROW_W, no dup.
        order = []
        for c in range(ROWS):
            order += [c] * ROW_W
        # try to place each var stub into a check slot without creating a dup
        rng.shuffle(order)
        slot = 0
        used = [set() for _ in range(ROWS)]
        # greedy with limited swaps
        stubs = list(var_stubs)
        chk_slots = list(order)
        placed = []
        fail = False
        for i in range(len(stubs)):
            v = stubs[i]
            c = chk_slots[i]
            if v in used[c]:
                # find a later stub to swap with
                swapped = False
                for j in range(i + 1, len(stubs)):
                    if stubs[j] not in used[c] and v not in used[chk_slots[j]]:
                        stubs[i], stubs[j] = stubs[j], stubs[i]
                        v = stubs[i]
                        swapped = True
                        break
                if not swapped:
                    fail = True
                    break
            used[c].add(v)
            chk_vars[c].append(v)
        if fail:
            continue
        # verify weights
        if any(len(cv) != ROW_W for cv in chk_vars):
            continue
        colw = [0] * COLS
        for cv in chk_vars:
            for v in cv:
                colw[v] += 1
        if any(w != COL_W for w in colw):
            continue
        return chk_vars
    return None


def best_matrix():
    best = None
    best_cycles = None
    for seed in range(1, 400):
        chk_vars = build(seed)
        if chk_vars is None:
            continue
        # H rows as bitmasks over 128 cols
        rows = []
        for cv in chk_vars:
            r = 0
            for v in cv:
                r |= 1 << v
            rows.append(r)
        # trailing 48x48 block B = columns 80..127
        B = [(r >> K) & ((1 << M) - 1) for r in rows]
        if not gf2_invertible(B):
            continue
        cyc = count_4cycles(chk_vars)
        if best_cycles is None or cyc < best_cycles:
            best = (seed, chk_vars, rows)
            best_cycles = cyc
        if cyc == 0:
            break
    return best, best_cycles


def main():
    (seed, chk_vars, rows), cyc = best_matrix()
    # A = cols 0..79, B = cols 80..127
    A = [r & ((1 << K) - 1) for r in rows]
    B = [(r >> K) & ((1 << M) - 1) for r in rows]
    Binv = gf2_inverse(B)

    # G_parity (48x80): p = Binv * A * m  (A maps m-> M-vector, then Binv)
    # column j of A is bit j; (A*m)_i = parity over j in A[i]. Represent A as
    # M rows of K-bit masks. S = A*m is M-bit. p = Binv * S.
    # Precompute generator rows: parity bit i depends on message bits j where
    # (Binv * A)[i][j] == 1.
    # Compute BA = Binv @ A over GF(2): BA[i] (K-bit mask) = XOR of A[t] for t
    # where Binv[i] has bit t set.
    BA = []
    for i in range(M):
        acc = 0
        bi = Binv[i]
        for t in range(M):
            if (bi >> t) & 1:
                acc ^= A[t]
        BA.append(acc)

    # self-check: H * [m | p] == 0 for random m
    rng = random.Random(12345)
    for _ in range(2000):
        m = rng.getrandbits(K)
        p = 0
        for i in range(M):
            bit = bin(BA[i] & m).count("1") & 1
            p |= bit << i
        code = m | (p << K)
        for r in rows:
            assert bin(r & code).count("1") & 1 == 0, "parity fail"

    # var->check adjacency (128 x 3)
    var_chks = [[] for _ in range(COLS)]
    for c, cv in enumerate(chk_vars):
        for v in cv:
            var_chks[v].append(c)
    assert all(len(x) == COL_W for x in var_chks)

    # Emit Rust
    out = []
    out.append("// Generated by crates/msk144/gen_ldpc.py (our own). DO NOT EDIT BY HAND.")
    out.append("// Own (128,80) regular LDPC for MSK144: 48x128 parity-check,")
    out.append("// column weight 3, row weight 8, trailing 48x48 block invertible.")
    out.append(f"// Fixed construction seed {seed}; {cyc} length-4 cycles.")
    out.append("// The MSK144 paper describes WSJT-X's matrix but does not publish")
    out.append("// it; this is our own matrix (see docs/PROVENANCE.md).")
    out.append("")
    out.append(f"pub const N: usize = {COLS};")
    out.append(f"pub const K: usize = {K};")
    out.append(f"pub const M: usize = {M};")
    out.append(f"pub const ROW_W: usize = {ROW_W};")
    out.append(f"pub const COL_W: usize = {COL_W};")
    out.append("")
    out.append("/// For each of the M checks, the ROW_W variable indices in it.")
    out.append("pub const CHK: [[u8; ROW_W]; M] = [")
    for cv in chk_vars:
        s = ", ".join(str(v) for v in sorted(cv))
        out.append(f"    [{s}],")
    out.append("];")
    out.append("")
    out.append("/// For each of the N variables, the COL_W check indices it is in.")
    out.append("pub const VAR: [[u8; COL_W]; N] = [")
    for vc in var_chks:
        s = ", ".join(str(c) for c in sorted(vc))
        out.append(f"    [{s}],")
    out.append("];")
    out.append("")
    out.append("/// Generator: parity bit i is the XOR of the message bits listed.")
    out.append("/// Each entry is a list of message-bit indices (0..K).")
    out.append("pub const GEN: [&[u8]; M] = [")
    for i in range(M):
        idx = [j for j in range(K) if (BA[i] >> j) & 1]
        s = ", ".join(str(j) for j in idx)
        out.append(f"    &[{s}],")
    out.append("];")
    out.append("")
    with open("crates/msk144/src/tables.rs", "w") as f:
        f.write("\n".join(out) + "\n")
    print(f"seed={seed} 4-cycles={cyc} wrote crates/msk144/src/tables.rs")


if __name__ == "__main__":
    main()
