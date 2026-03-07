#!/usr/bin/env bash

set -e

CC="${CC:-gcc}"
CFLAGS="-O2 -Wall -Wextra -g"

echo "  TDMM Test Runner"


$CC $CFLAGS -o run_tests test.c libtdmm/tdmm.c 
echo "  Built: run_tests"

echo ""
echo "Running unit & performance tests"
echo ""
./run_tests
TEST_EXIT=$?
