#!/usr/bin/env python3
"""Exactness test of the NNUE evaluation against the executable reference of the FSF Janggi net.

  tests/nnue_exact.py [--engine src/stockfish] [--net NET] [--games 6] [--plies 120] [--evalfile]

Plays random games with the engine (legal moves from `go perft 1`), and on sampled positions compares
the per-bucket PSQT / positional / total values printed by the engine's `eval` command (all layer
stacks) and the selected stack with fsf_nnue_ref.py. The engine uses the embedded net unless --evalfile is given
(then NET is loaded through the EvalFile option, which also tests the file loader). Exit status 1 on any
mismatch.
"""
import argparse, os, random, re, subprocess, sys

here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, here)
import fsf_nnue_ref as R

START = "rnba1abnr/4k4/1c5c1/p1p1p1p1p/9/9/P1P1P1P1P/1C5C1/4K4/RNBA1ABNR w - - 0 1"


class Engine:
    def __init__(self, exe):
        self.p = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, text=True, bufsize=1)

    def send(self, s):
        self.p.stdin.write(s + '\n'); self.p.stdin.flush()

    def until(self, pred):
        out = []
        while True:
            l = self.p.stdout.readline()
            if not l: raise RuntimeError('engine died')
            out.append(l.rstrip('\n'))
            if pred(l): return out

    def sync(self):
        self.send('isready'); return self.until(lambda l: l.startswith('readyok'))

    def moves(self, fen):
        self.send(f'position fen {fen}'); self.send('go perft 1')
        o = self.until(lambda l: l.startswith('Nodes searched'))
        return [l.split(':')[0] for l in o if re.match(r'^[a-i]\d+[a-i]\d+: ', l)]

    def fen_after(self, fen, mv):
        self.send(f'position fen {fen} moves {mv}'); self.send('d')
        o = self.until(lambda l: l.startswith('Checkers'))
        return next(l[5:].strip() for l in o if l.startswith('Fen:'))

    def eval(self, fen):
        self.send(f'position fen {fen}'); self.send('eval')
        o = self.until(lambda l: l.startswith('Final evaluation'))
        rows = {}
        for l in o:
            m = re.match(r'NNUE bucket (\d+) psqt (-?\d+) positional (-?\d+) total (-?\d+)', l)
            if m:
                rows[int(m.group(1))] = tuple(int(x) for x in m.groups()[1:])
        raw = next(int(l.split()[2]) for l in o if l.startswith('NNUE evaluation')) if rows else None
        return rows, raw


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--engine', default=os.path.join(here, '..', 'src', 'stockfish'))
    ap.add_argument('--net', default=os.path.join(here, '..', 'src', 'janggi-fsfhka9x10-k03a-20261223-ca9e72a9.nnue'))
    ap.add_argument('--games', type=int, default=6)
    ap.add_argument('--plies', type=int, default=120)
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--evalfile', action='store_true', help='load the net through the EvalFile option')
    a = ap.parse_args()
    random.seed(a.seed)
    net = R.load_net(a.net)
    e = Engine(a.engine)
    if a.evalfile:
        e.send(f'setoption name EvalFile value {os.path.abspath(a.net)}')
    e.sync()
    n = bad = 0
    for g in range(a.games):
        fen = START
        for ply in range(a.plies):
            mv = e.moves(fen)
            if not mv: break
            if ply % 3 == 0 or len(mv) < 8:
                rows, raw = e.eval(fen)
                if rows:
                    ref = R.evaluate(net, fen)
                    n += 1
                    ok = True
                    for b in range(R.LAYER_STACKS):
                        r = ref['all'][b]
                        # total = (psqt_raw + positional_raw) / 16 with C division, which is r['value']
                        exp = (r['psqt'], r['positional'], r['value'])
                        if rows.get(b) != exp:
                            ok = False
                            print('MISMATCH', fen, 'bucket', b, 'engine', rows.get(b), 'ref', exp)
                            break
                    if ok and raw != ref['value']:
                        ok = False
                        print('MISMATCH', fen, 'selected stack: engine', raw, 'ref', ref['bucket'], ref['value'])
                    bad += not ok
            fen = e.fen_after(fen, random.choice(mv))
    print(f'checked {n} positions x {R.LAYER_STACKS} buckets, {bad} mismatches')
    sys.exit(1 if bad or not n else 0)


main()
