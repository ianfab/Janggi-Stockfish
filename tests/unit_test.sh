#!/bin/bash
# Build and run the consistency tests in tests/unit_test.cpp against a FEN list.
# Usage: tests/unit_test.sh fens.txt   (run from the repository root; needs src/*.o built)
# Other builds: SRC_DIR=<dir with the .o files> UT_FLAGS=-DNNUE_L1=1024 NNUE_TEST_NET=<net> tests/unit_test.sh fens.txt
set -e
cd "$(dirname "$0")/.."
SRC=${SRC_DIR:-src}
OBJS=$(ls $SRC/*.o | grep -v main.o)
g++ -std=c++20 -O1 -g -DIS_64BIT -DUSE_POPCNT -msse4.2 $UT_FLAGS -I$SRC -o ${UT_BIN:-/tmp/janggi_unit_test} tests/unit_test.cpp $OBJS -pthread
${UT_BIN:-/tmp/janggi_unit_test} < "${1:-/dev/stdin}"
