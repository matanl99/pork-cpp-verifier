#!/usr/bin/env bash
# The full test round before a release: every ctest test of an ASan build
# except the ESBMC ones, then the ESBMC ones. It is meant to have the
# machine to itself, and runs the Silver corpus cases several at a time.
#
#   tests/full_round.sh [build dir]        (default: build/debug-asan)
#
# PORK_SILVER_CASES sets how many Silver cases run at a time; by default
# one per 8 cores and per 8 GB of free memory beyond 4 GB, at most 3: with
# four, proofs that take 5 s alone took close to 10 s. The script warns when the machine is busy as it starts (load above 2, or
# less than 20 GB free): Silver's proofs have a time limit, and a busy
# machine can turn a proof into "no answer".
set -u
cd "$(dirname "$0")/.." || exit 2
. tests/ctest_output.sh || exit 2
build=${1:-build/debug-asan}
[ -f "$build/CTestTestfile.cmake" ] || { echo "no ctest tests in $build: build it first" >&2; exit 2; }

cores=$(nproc)
free_gb=$(awk '/^MemAvailable:/ { print int($2 / 1048576) }' /proc/meminfo)
load=$(cut -d' ' -f1 /proc/loadavg)
if awk -v l="$load" -v f="$free_gb" 'BEGIN { exit !(l > 2 || f < 20) }'; then
  echo "warning: the machine is busy (load $load, $free_gb GB free): proofs near the limit may fail" >&2
fi
if [ -z "${PORK_SILVER_CASES:-}" ]; then
  by_cores=$((cores / 8))
  by_memory=$(((free_gb - 4) / 8))
  n=$((by_cores < by_memory ? by_cores : by_memory))
  [ "$n" -gt 3 ] && n=3
  [ "$n" -lt 1 ] && n=1
  export PORK_SILVER_CASES=$n
fi
[ "${PORK_BRIEF:-0}" = 1 ] || echo "Silver cases at a time: $PORK_SILVER_CASES ($cores cores, $free_gb GB free, load $load)"
export ASAN_OPTIONS=${ASAN_OPTIONS:-allow_user_poisoning=0}

run_round() {
  local fail=0 t0=$SECONDS t1 t2
  [ "${PORK_BRIEF:-0}" = 1 ] || echo "== ctest without ESBMC"
  ctest --test-dir "$build" -E esbmc -j4 --output-on-failure || fail=1
  t1=$SECONDS
  [ "${PORK_BRIEF:-0}" = 1 ] || echo "== ctest ESBMC"
  ctest --test-dir "$build" -R esbmc --output-on-failure || fail=1
  t2=$SECONDS
  [ "${PORK_BRIEF:-0}" = 1 ] || echo "== done: $((t1 - t0)) s without ESBMC, $((t2 - t1)) s ESBMC, $((t2 - t0)) s in all"
  return "$fail"
}

if [ "${PORK_BRIEF:-0}" = 1 ]; then
  run_round | brief_ctest_output
  exit "${PIPESTATUS[0]}"
fi
run_round
