#!/usr/bin/env python3
"""Standalone reference evaluator for the Janggi NNUE nets (HalfKAv2 'Friend' variant,
512x2 -> 16 -> 32 -> 1) with 8 (Fairy-Stockfish) or 16 layer stacks and PSQT buckets.

Usage:
  fsf_nnue_ref.py NET [FEN ...]       # prints raw (internal-unit) eval per bucket
Library:
  net = load_net(path); evaluate(net, fen, adjusted=False) -> dict
Written to mirror src/nnue/*.cpp of Fairy-Stockfish exactly (integer arithmetic).
"""
import os, struct, sys
import numpy as np

VERSION = 0x7AF32F20
NFILES, NRANKS, NSQ = 9, 10, 90
HALF = int(os.environ.get('NNUE_L1', 512))   # TransformedFeatureDimensions (512 default; NNUE_L1=1024 for the wide net)
# load_net sets 8 or 16 from the hash of the file
PSQT_BUCKETS = LAYER_STACKS = int(os.environ.get('NNUE_NB', 8))
KING_SQUARES = 9           # palace squares
PIECE_IDX = 13 * NSQ       # 2*6 non-king piece kinds + 1 king kind, times 90 squares
DIMS = KING_SQUARES * PIECE_IDX   # 10530
OUTPUT_SCALE = 16
WEIGHT_SCALE_BITS = 6
MAX_PIECES = 32            # nnueMaxPieces (pieces in janggi start FEN)
COUNT_VALUE = {'r': 13, 'c': 7, 'p': 2, 'n': 5, 'b': 3, 'a': 3, 'k': 0}   # material counting

# order of piece types in the feature layout (== ascending FSF PieceType enum, king last)
PIECE_ORDER = {'r': 0, 'c': 1, 'p': 2, 'n': 3, 'b': 4, 'a': 5, 'k': 6}
# (FSF: ROOK, JANGGI_CANNON, SOLDIER, HORSE, JANGGI_ELEPHANT, WAZIR, KING)

# palace squares in white-oriented 0..89 numbering (rank*9+file), ascending -> king bucket 0..8
PALACE = [r * 9 + f for r in range(3) for f in range(3, 6)]
KING_BUCKET = {s: i * PIECE_IDX for i, s in enumerate(PALACE)}


def _hash_layers():
    # replicate get_hash_value() chain to check the global header hash
    M = 0xFFFFFFFF
    h = 0xEC42E90D ^ (HALF * 2)            # InputSlice<1024>: 0xEC42E90D ^ OutputDimensions
    def aff(prev, out):
        x = (0xCC03DAE4 + out) & M
        x ^= prev >> 1
        x ^= (prev << 31) & M
        return x
    def crelu(prev):
        return (0x538D24C7 + prev) & M
    h = crelu(aff(h, 16)); h = crelu(aff(h, 32)); h = aff(h, 1)
    ft = 0x5f234cb8 ^ (HALF * 2)
    return ft, h, (ft ^ h) & M


def load_net(path):
    b = open(path, 'rb').read()
    p = 0
    ver, hsh, dlen = struct.unpack_from('<III', b, p); p += 12
    assert ver == VERSION, hex(ver)
    desc = b[p:p + dlen].decode(); p += dlen
    ft_hash, net_hash, total = _hash_layers()
    global PSQT_BUCKETS, LAYER_STACKS
    assert hsh in (total, total ^ 0x4B303316), (hex(hsh), hex(total))
    PSQT_BUCKETS = LAYER_STACKS = 16 if hsh != total else 8
    # feature transformer
    (h,) = struct.unpack_from('<I', b, p); p += 4
    assert h == ft_hash, hex(h)
    def rd(dt, n):
        nonlocal p
        a = np.frombuffer(b, dtype=dt, count=n, offset=p); p += a.nbytes
        return a
    net = {'desc': desc}
    net['ft_b'] = rd('<i2', HALF).copy()
    net['ft_w'] = rd('<i2', HALF * DIMS).reshape(DIMS, HALF).copy()          # feature-major
    net['psqt_w'] = rd('<i4', PSQT_BUCKETS * DIMS).reshape(DIMS, PSQT_BUCKETS).copy()
    net['stacks'] = []
    for _ in range(LAYER_STACKS):
        (h,) = struct.unpack_from('<I', b, p); p += 4
        assert h == net_hash, hex(h)
        L = []
        for out, inn in ((16, 2 * HALF), (32, 16), (1, 32)):
            pad = (inn + 31) // 32 * 32
            bias = rd('<i4', out).copy()
            w = rd('i1', out * pad).reshape(out, pad)[:, :inn].astype(np.int32).copy()
            L.append((bias.astype(np.int64), w.astype(np.int64)))
        net['stacks'].append(L)
    assert p == len(b), (p, len(b))
    return net


def parse_fen(fen):
    parts = fen.split()
    rows = parts[0].split('/')
    assert len(rows) == NRANKS
    pcs = []  # (square(rank*9+file, rank0 = white's back rank), color 0/1, type char)
    for i, row in enumerate(rows):
        rank = NRANKS - 1 - i
        f = 0
        for ch in row:
            if ch.isdigit():
                f += int(ch)
            else:
                pcs.append((rank * NFILES + f, 0 if ch.isupper() else 1, ch.lower()))
                f += 1
    stm = 0 if parts[1] == 'w' else 1
    return pcs, stm


def orient(persp, s):
    # white: identity; black: flip rank only (files are NOT mirrored)
    if persp == 0:
        return s
    r, f = divmod(s, NFILES)
    return (NRANKS - 1 - r) * NFILES + f


def feature_indices(pcs, persp):
    ksq = next(s for s, c, t in pcs if c == persp and t == 'k')
    kb = KING_BUCKET[orient(persp, ksq)]
    out = []
    for s, c, t in pcs:
        i = PIECE_ORDER[t]
        if t == 'k':
            off = 2 * i * NSQ                       # own and opponent king share a plane
        else:
            off = (2 * i + (0 if c == persp else 1)) * NSQ
        out.append(orient(persp, s) + off + kb)
    return out


def tdiv(a, b):  # C-style truncating division
    return int(a / b) if abs(a) < 2**52 else -((-a) // b if a < 0 else -(a // b))


def bucket_of(pcs, stm):
    if LAYER_STACKS == 8:
        return min((len(pcs) - 1) * 8 // MAX_PIECES, 7)
    diff = sum(COUNT_VALUE[t] * (1 - 2 * c) for _, c, t in pcs)
    wins = (diff > 1.5) == (stm == 0)          # komi 1.5 for Black, no draws
    return min((len(pcs) - 1) * 4 // MAX_PIECES, 3) + 4 * wins + 8 * stm


def evaluate(net, fen, adjusted=False, npm_diff=0, all_buckets=False):
    pcs, stm = parse_fen(fen)
    acc, psq = {}, {}
    for persp in (0, 1):
        idx = feature_indices(pcs, persp)
        a = net['ft_b'].astype(np.int32) + net['ft_w'][idx].astype(np.int32).sum(0)
        acc[persp] = a.astype(np.int16)                          # int16 wraparound like SIMD
        psq[persp] = net['psqt_w'][idx].astype(np.int64).sum(0)  # int32 accumulate
    order = (stm, 1 - stm)
    x0 = np.concatenate([np.clip(acc[order[0]], 0, 127), np.clip(acc[order[1]], 0, 127)]).astype(np.int64)
    bucket = bucket_of(pcs, stm)
    res = []
    for b in range(LAYER_STACKS):
        (b0, w0), (b1, w1), (b2, w2) = net['stacks'][b]
        h1 = np.clip((b0 + w0 @ x0) >> WEIGHT_SCALE_BITS, 0, 127)
        h2 = np.clip((b1 + w1 @ h1) >> WEIGHT_SCALE_BITS, 0, 127)
        positional = int((b2 + w2 @ h2)[0])
        psqt = tdiv(int(psq[order[0]][b] - psq[order[1]][b]), 2)
        ent = 7 if (adjusted and npm_diff <= 0) else 0   # npm_diff: pass 0/1 flag semantic, see doc
        A, B = 128 - ent, 128 + ent
        tot = tdiv(A * psqt + B * positional, 128)
        res.append(dict(psqt=tdiv(psqt, OUTPUT_SCALE), positional=tdiv(positional, OUTPUT_SCALE),
                        value=tdiv(tot, OUTPUT_SCALE)))
    return res if all_buckets else dict(bucket=bucket, **res[bucket], all=res)


if __name__ == '__main__':
    net = load_net(sys.argv[1])
    print(net['desc'])
    fens = sys.argv[2:] or ["rnba1abnr/4k4/1c5c1/p1p1p1p1p/9/9/P1P1P1P1P/1C5C1/4K4/RNBA1ABNR w - - 0 1"]
    for f in fens:
        r = evaluate(net, f)
        print(f, '\n  bucket', r['bucket'], 'value(internal units, stm POV)', r['value'])
