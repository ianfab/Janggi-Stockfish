#!/bin/bash
# Build and run the consistency tests in tests/unit_test.cpp against a FEN list.
# Usage: tests/unit_test.sh fens.txt   (run from the repository root; needs src/*.o built)
set -e
cd "$(dirname "$0")/.."
OBJS=$(ls src/*.o | grep -v main.o)
g++ -std=c++20 -O1 -g -DIS_64BIT -DUSE_POPCNT -msse4.2 -o /tmp/janggi_unit_test tests/unit_test.cpp $OBJS -pthread
/tmp/janggi_unit_test < "${1:-/dev/stdin}"
