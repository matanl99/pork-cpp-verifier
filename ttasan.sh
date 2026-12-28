#!/bin/bash

. "$(dirname "$0")/tests/ctest_output.sh" || exit 2
run_ctest --preset debug-asan-tests
