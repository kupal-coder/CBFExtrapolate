#!/bin/sh
# Standalone timing tests; no Geode SDK or game installation required.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
binary=$(mktemp "${TMPDIR:-/tmp}/cbf-timeline-test.XXXXXX")
trap 'rm -f "$binary"' EXIT HUP INT TERM
"${CXX:-c++}" -std=c++23 -O2 -Wall -Wextra -Werror -I"$root/src" \
  "$root/tests/timeline_test.cpp" -o "$binary"
"$binary"
