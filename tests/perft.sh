#!/bin/bash
# Verify perft node counts. The expected numbers were produced with Fairy-Stockfish
# (UCI_Variant janggi); see tests/perft_compare.py for a live comparison.
# Usage (from the repository root or src/):  tests/perft.sh [path/to/engine]

EXE=$1
if [ -z "$EXE" ]; then
  EXE=./stockfish
  [ -x "$EXE" ] || EXE=./src/stockfish
fi
[ -x "$EXE" ] || { echo "no executable: $EXE"; exit 1; }

FAILED=0

run_test() {
  local fen="$1" depth="$2" expected="$3"
  local got
  got=$(printf 'position fen %s\ngo perft %s\nquit\n' "$fen" "$depth" | "$EXE" 2>/dev/null \
        | tr -d '\r' | grep "Nodes searched" | awk '{print $3}')
  if [ "$got" != "$expected" ]; then
    echo "FAIL depth $depth: expected $expected, got $got for '$fen'"
    FAILED=1
  else
    echo "ok   depth $depth: $got"
  fi
}

echo "perft testing started"

run_test "rnba1abnr/4k4/1c5c1/p1p1p1p1p/9/9/P1P1P1P1P/1C5C1/4K4/RNBA1ABNR w - - 0 1" 5 35243995
run_test "4k4/9/9/9/9/9/9/9/9/4K4 w - - 0 1" 5 594
run_test "3k5/9/9/4r4/9/9/4R4/9/9/3K5 w - - 0 1" 5 146877
run_test "4ka3/9/4c4/9/9/9/9/4C4/9/3AK4 w - - 0 1" 5 10453
run_test "3ak4/9/3c1c3/9/9/9/9/3C1C3/9/3AK4 w - - 0 1" 5 4265
run_test "3k1a3/4a4/9/9/2p6/9/9/3p5/4A4/3K1R3 w - - 0 1" 5 1539920
run_test "4k4/4c4/9/9/9/9/9/9/4C4/3K5 w - - 0 1" 5 281
run_test "3k5/9/9/9/9/9/9/9/R8/5K3 w - - 0 1" 5 110098
run_test "1rba1abnr/4k4/2n3c2/p1p1p2pp/9/3N5/P2PPP1c1/RC4NC1/4K4/2B1AAB1R b - - 1 8" 4 2385887
run_test "4ka3/4a4/c4nn2/p3b4/3pp2pp/9/BP1PPP3/3N1CN2/4A4/3KA1B2 b - - 9 29" 4 1240486
run_test "9/3ak4/5c3/p8/7pp/9/1PP1Bn3/3A5/4A4/4K2N1 b - - 13 50" 4 270993
run_test "9/4a4/3ck4/B8/3p5/4pp3/3PP4/4A4/4A4/4K4 b - - 17 71" 4 148184
run_test "4c4/4ak3/9/3P5/9/9/6p2/4p4/3AAB3/3K5 b - - 36 92" 4 54321
run_test "2ba1abnr/9/r1nc1k3/p1pp2pp1/7c1/9/P1P1P1NPP/1CC1K4/9/RNBA1AB1R b - - 15 8" 4 3129306
run_test "3k1a3/n3a4/3rr4/pp2n1pp1/3b1N3/2R4P1/1P1PP4/2R6/9/2BKCAB2 b - - 19 29" 4 3192105
run_test "9/3kab3/2n1a4/6B2/1p1pP4/2P2B1P1/3N5/9/4A4/3K5 b - - 2 50" 4 299689
run_test "3k5/4aa3/9/4P4/3b3B1/1N3B3/4n4/4K4/4A4/9 b - - 19 71" 4 236062
run_test "9/4a1P2/3k5/2B6/9/9/9/3K5/4A4/9 b - - 13 92" 4 2563

if [ $FAILED -ne 0 ]; then
  echo "perft testing FAILED"
  exit 1
fi
echo "perft testing OK"
