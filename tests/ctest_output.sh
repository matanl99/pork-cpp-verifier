# Filter one or more CTest runs. Keep failure output and combine phase totals.
brief_ctest_output() {
  awk '
    /^Test project / || /^Internal ctest changing into directory/ || /^ *Start +[0-9]+:/ {next}
    /^ *[0-9]+\/[0-9]+ Test +#[0-9]+:/ && / Passed +[0-9.]+ sec/ {next}
    /^[0-9]+% tests passed.*out of [0-9]+/ {
      total += $NF
      for (i=3; i<=NF; i++) if ($i == "failed") failed += $(i-2)
      next
    }
    /^Label Time Summary:/ {labels=1; next}
    /^Total Test time / {labels=0; seconds += $(NF-1); next}
    !labels && NF {print}
    END {printf "CTest: %d passed, %d failed out of %d in %.2fs\n", total-failed, failed, total, seconds}
  '
}

run_ctest() {
  if [ "${PORK_BRIEF:-0}" != 1 ]; then
    ctest "$@"
    return $?
  fi
  ctest --output-on-failure "$@" | brief_ctest_output
  return "${PIPESTATUS[0]}"
}
