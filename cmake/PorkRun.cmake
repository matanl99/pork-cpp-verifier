# Runs pork for Pork.cmake: -DPORK=<binary> -DOUTPUT=<report> -DARGS=<arguments separated by |>.
# Exit 0 and 1 (a function is not Stone) are results; 2 and above are
# errors (a receipt that does not match its library, a file pork cannot
# read) and stop the build.
string(REPLACE "|" ";" args "${ARGS}")
execute_process(COMMAND "${PORK}" --color=never ${args}
                OUTPUT_FILE "${OUTPUT}" ERROR_VARIABLE err RESULT_VARIABLE rc)
if(NOT rc MATCHES "^[01]$")
  message(FATAL_ERROR "pork failed (${rc}):\n${err}")
endif()
if(err)
  file(APPEND "${OUTPUT}" "${err}")
endif()
