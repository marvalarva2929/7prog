#!/usr/bin/env bash
# my_tests.sh  –  Build and run all TDMM tests
# Usage: bash my_tests.sh [--no-report]

set -e

CC="${CC:-gcc}"
CFLAGS="-O2 -Wall -Wextra -g"

echo "  TDMM Test Runner"

# ── Build ────────────────────────────────────────────────────────────────────
echo ""
echo "[1/3] Compiling"

$CC $CFLAGS -o run_tests test.c libtdmm/tdmm.c 
echo "  Built: run_tests"

# ── Unit + performance tests ─────────────────────────────────────────────────
echo ""
echo "[2/3] Running unit & performance tests"
echo ""
./run_tests
TEST_EXIT=$?
