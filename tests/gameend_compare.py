#!/usr/bin/env python3
"""Compare the game-end adjudication (repetition, perpetual check, bikjang, double pass,
50-move rule, material counting) of our engine with pyffish (Fairy-Stockfish).

Random games are played with a bias towards repetitions, passes and king moves. After every
move both implementations are asked whether (and with which value) the game is over.

Usage: gameend_compare.py [--games N] [--seed S] [--ours ./src/stockfish]
"""
import argparse
import random
import subprocess
import sys

import pyffish as pf

import os
V = os.environ.get("JVARIANT", "janggi")
STANDARD = pf.start_fen(V)

# Endgame-like positions: many checks, repetitions and bikjang situations
STARTS = [
    STANDARD,
    "4k4/9/9/9/9/9/9/9/9/4K4 w - - 0 1",
    "3k5/9/9/4r4/9/9/4R4/9/9/3K5 w - - 0 1",
    "4ka3/9/4c4/9/9/9/9/4C4/9/3AK4 w - - 0 1",
    "3k5/4a4/9/9/2r6/9/9/9/4A4/R3K4 b - - 0 1",
    "4k4/4a4/9/9/9/9/4p4/9/4A4/3RK4 w - - 0 1",
    "3a1k3/9/9/9/9/9/9/9/4R4/4K4 b - - 0 1",
    "5k3/9/3r5/9/9/9/9/3R5/9/4K4 w - - 0 1",
]
START = STANDARD


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--games", type=int, default=30)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--plies", type=int, default=260)
    ap.add_argument("--ours", default="./src/stockfish")
    a = ap.parse_args()
    rng = random.Random(a.seed)
    p = subprocess.Popen([a.ours], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                         stderr=subprocess.DEVNULL, text=True, bufsize=1)

    def ours_end(moves):
        p.stdin.write(f"setoption name UCI_Variant value {V}\nposition fen {START} moves {' '.join(moves)}\ngameend\n")
        p.stdin.flush()
        while True:
            l = p.stdout.readline()
            if not l:
                sys.exit(f"ERROR: the engine exited after {' '.join(moves)}")
            if l.startswith("gameend"):
                _, over, v = l.split()
                return over == "1", int(v)

    bad = checked = ends = 0
    kinds = {}
    for g in range(a.games):
        global START
        START = STARTS[g % len(STARTS)] if g % 3 else STANDARD
        moves = []
        mode = rng.choice(["shuffle", "shuffle", "random", "kings"])
        for ply in range(a.plies):
            legal = pf.legal_moves(V, START, moves)
            if not legal:
                break
            imm, iv = pf.is_immediate_game_end(V, START, moves)
            opt, ov = pf.is_optional_game_end(V, START, moves)
            fsf = (True, iv if imm else ov) if (imm or opt) else (False, 0)
            mine = ours_end(moves)
            checked += 1
            if fsf != mine:
                bad += 1
                print(f"MISMATCH fsf={fsf} ours={mine} after {' '.join(moves)}")
                break
            if fsf[0]:
                ends += 1
                kinds["imm" if imm else "opt"] = kinds.get("imm" if imm else "opt", 0) + 1
                break
            # choose next move
            m = None
            r = rng.random()
            if mode == "shuffle" and len(moves) >= 2 and r < 0.6:
                back = moves[-2][2:4] + moves[-2][0:2]  # undo own previous move
                if back in legal:
                    m = back
            if m is None and r < 0.2:
                passes = [x for x in legal if x[:2] == x[2:4]]
                if passes:
                    m = passes[0]
            if m is None and mode == "kings" and r < 0.5:
                ks = [x for x in legal if x[:2] != x[2:4] and pf.gives_check(V, START, moves + [x])]
                if ks:
                    m = rng.choice(ks)
            if m is None:
                # prefer non-captures in shuffle mode to keep material for long games
                cand = [x for x in legal if not pf.is_capture(V, pf.get_fen(V, START, moves), [], x)] \
                    if mode != "random" else legal
                m = rng.choice(cand or legal)
            moves.append(m)
    p.stdin.write("quit\n")
    p.stdin.flush()
    print(f"checked {checked} positions, {ends} game ends {kinds}, mismatches {bad}")
    sys.exit(1 if bad or not checked else 0)


if __name__ == "__main__":
    main()
