#!/bin/sh
# Micro-benchmark for the SDK-independent prediction path; no Geode SDK or game
# installation required. Timings vary per machine, so this is a tool rather than
# a pass/fail check.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
binary=$(mktemp "${TMPDIR:-/tmp}/cbf-prediction-bench.XXXXXX")
trap 'rm -f "$binary"' EXIT HUP INT TERM
"${CXX:-c++}" -std=c++23 -O2 -Wall -Wextra -Werror -I"$root/src" \
  "$root/tests/benchmark.cpp" -o "$binary"
"$binary"
