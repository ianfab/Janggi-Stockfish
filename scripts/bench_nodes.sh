#!/bin/sh
# Print the node count of bench. Usage: bench_nodes.sh ENGINE [janggi|janggimodern]
printf 'setoption name UCI_Variant value %s\nbench\nquit\n' "${2:-janggi}" | "$1" 2>&1 \
  | tr -d '\r' | awk '/Nodes searched/ { print $NF }'
