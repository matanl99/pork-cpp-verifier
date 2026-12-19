# Runs pork for Pork.cmake: -DPORK=<binary> -DOUTPUT=<report> -DARGS=<arguments separated by |>.
# Exit 0 and 1 (a function is not Stone) are results; 2 and above are
# errors (a receipt that does not match its library, a file pork cannot
# read) and stop the build.
#
# With several configurations in one build directory, also
# -DDATABASE=<compile_commands.json> -DDATABASE_OUT=<dir> -DCONFIG=<config>:
# the database holds every configuration's commands, and pork would analyse
# a file once per configuration. The commands of CONFIG (those whose object
# file is in a <target>.dir/<CONFIG>/ directory) are written to
# DATABASE_OUT/compile_commands.json, which pork reads.
if(DEFINED DATABASE_OUT)
  file(READ "${DATABASE}" db)
  string(JSON n LENGTH "${db}")
  set(kept "")
  if(n GREATER 0)
    math(EXPR last "${n} - 1")
    foreach(i RANGE ${last})
      string(JSON output ERROR_VARIABLE none GET "${db}" ${i} output)
      if(none OR NOT output MATCHES "\\.dir/${CONFIG}/")
        continue()
      endif()
      string(JSON entry GET "${db}" ${i})
      list(APPEND kept "${entry}")
    endforeach()
  endif()
  if(NOT kept)
    message(FATAL_ERROR "pork: no compile command for the configuration ${CONFIG} in ${DATABASE}")
  endif()
  list(JOIN kept ",\n" body)
  # Written whole and then renamed: a receipt and an analysis of the same
  # configuration may run at the same time.
  file(MAKE_DIRECTORY "${DATABASE_OUT}")
  string(RANDOM LENGTH 12 tag)
  file(WRITE "${DATABASE_OUT}/compile_commands.json.${tag}" "[\n${body}\n]\n")
  file(RENAME "${DATABASE_OUT}/compile_commands.json.${tag}" "${DATABASE_OUT}/compile_commands.json")
endif()
get_filename_component(dir "${OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${dir}")
string(REPLACE "|" ";" args "${ARGS}")
execute_process(COMMAND "${PORK}" --color=never ${args}
                OUTPUT_FILE "${OUTPUT}" ERROR_VARIABLE err RESULT_VARIABLE rc)
if(NOT rc MATCHES "^[01]$")
  message(FATAL_ERROR "pork failed (${rc}):\n${err}")
endif()
if(err)
  file(APPEND "${OUTPUT}" "${err}")
endif()
