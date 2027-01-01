#!/usr/bin/env python3
"""Compare our perft with Fairy-Stockfish ("UCI_Variant janggi") perft.

Usage:
  perft_compare.py --ours ./src/stockfish --fsf fairy-stockfish \
                   --depth 4 [--fen "<fen>"] [--moves "e2e3 ..."] [--random N --seed S]

Without --fen the start position is used. On a mismatch the script descends into the
first move whose subtree count differs and prints the smallest differing position.
"""
import argparse
import random
import subprocess
import sys

START = "rnba1abnr/4k4/1c5c1/p1p1p1p1p/9/9/P1P1P1P1P/1C5C1/4K4/RNBA1ABNR w - - 0 1"


VARIANT = "janggi"


def divide(engine, fen, depth, fsf):
    cmds = []
    cmds.append(f"setoption name UCI_Variant value {VARIANT}")
    cmds.append(f"position fen {fen}")
    cmds.append(f"go perft {depth}")
    cmds.append("quit")
    out = subprocess.run([engine], input="\n".join(cmds) + "\n", capture_output=True,
                         text=True, timeout=600).stdout
    res = {}
    total = None
    for line in out.splitlines():
        line = line.strip()
        if line.startswith("Nodes searched"):
            total = int(line.split(":")[1])
        elif ": " in line and not line.startswith("info") and " " not in line.split(":")[0]:
            m, c = line.split(": ")
            res[m] = int(c)
    return res, total


def apply_moves_fen(fsf, fen, moves):
    """Use pyffish to get the fen after moves."""
    import pyffish
    return pyffish.get_fen(VARIANT, fen, moves)


def compare(ours, fsf, fen, depth, path=(), verbose=True, log=print):
    a, ta = divide(ours, fen, depth, False)
    b, tb = divide(fsf, fen, depth, True)
    if ta is None or tb is None:
        sys.exit(f"ERROR: no perft output of {'the engine' if ta is None else 'Fairy-Stockfish'} for {fen}")
    if a == b and ta == tb:
        return True
    log(f"MISMATCH at depth {depth} after {' '.join(path) or '(root)'}: fen {fen}")
    log(f"  totals ours={ta} fsf={tb}")
    for m in sorted(set(a) | set(b)):
        if a.get(m) != b.get(m):
            log(f"  {m}: ours={a.get(m)} fsf={b.get(m)}")
    if depth > 1:
        for m in sorted(set(a) & set(b)):
            if a[m] != b[m]:
                import pyffish
                try:
                    nfen = pyffish.get_fen(VARIANT, fen, [m])
                except Exception as e:  # e.g. FSF considers the move illegal
                    log(f"  (cannot descend into {m}: {e})")
                    continue
                compare(ours, fsf, nfen, depth - 1, path + (m,), verbose, log)
                break
    return False


def random_position(rng, plies):
    import pyffish
    fen = START
    moves = []
    for _ in range(plies):
        legal = pyffish.legal_moves(VARIANT, START, moves)
        if not legal:
            break
        moves.append(rng.choice(legal))
    return pyffish.get_fen(VARIANT, START, moves), moves


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ours", default="./src/stockfish")
    ap.add_argument("--fsf", default="fairy-stockfish")
    ap.add_argument("--depth", type=int, default=3)
    ap.add_argument("--fen", default=None)
    ap.add_argument("--random", type=int, default=0, help="number of random positions")
    ap.add_argument("--plies", type=int, default=60, help="max random plies")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--variant", default="janggi")
    a = ap.parse_args()
    global VARIANT
    VARIANT = a.variant

    ok = True
    if a.random:
        rng = random.Random(a.seed)
        for i in range(a.random):
            fen, _ = random_position(rng, rng.randint(2, a.plies))
            good = compare(a.ours, a.fsf, fen, a.depth)
            print(("OK   " if good else "FAIL ") + fen, flush=True)
            ok &= good
    else:
        ok = compare(a.ours, a.fsf, a.fen or START, a.depth)
        print("OK" if ok else "FAIL")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
