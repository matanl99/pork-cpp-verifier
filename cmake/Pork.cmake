# Pork in a CMake build: receipts of library targets (STN-228).
#
#   include(Pork)                      # before the targets, so that
#                                      # compile_commands.json is written
#   pork_receipt(<library> [SILVER] [HEADERS <file>...] [ARGS <arg>...])
#   pork_analyse(<target> [SILVER] [OUTPUT <file>] [ARGS <arg>...])
#
# pork_receipt: after each link of the library and after a change of one of
# its HEADERS, Pork analyses its sources (target <library>_receipt, part of
# ALL) and writes the receipt next to the library file, named after the whole
# file (`libclear.a` -> `libclear.a.receipt`), so that a static and a
# shared library of the same name have a receipt each. The target property
# PORK_RECEIPT holds its path (a generator expression). HEADERS are the
# public headers the receipt is tied to (--receipt-header). A library can
# call it only when the consumer has included this module:
#
#   if(COMMAND pork_receipt)
#     pork_receipt(clear HEADERS include/clear.hpp)
#   endif()
#
# pork_analyse: a target <target>_pork that analyses the target's sources
# with the receipts of the libraries it links (directly or through other
# targets), after they are built, and writes the report to OUTPUT (default
# <target>.pork.txt in the current binary directory). Pork itself checks
# that each receipt belongs to the library file next to it.
#
# PORK_EXECUTABLE: the pork binary (found on PATH if not set).

# Once per directory: the variable CMAKE_EXPORT_COMPILE_COMMANDS belongs to
# the directory that includes the module (and those below it), so a sibling
# directory that includes it too gets it as well.
include_guard(DIRECTORY)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
find_program(PORK_EXECUTABLE pork)

# The script that runs pork, found from the functions themselves: a variable
# set here would exist only in the first directory that includes the module.
function(_pork_run out)
  set(${out} "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/PorkRun.cmake" PARENT_SCOPE)
endfunction()

# The target's sources that are C or C++ translation units, as absolute
# paths: by the source's LANGUAGE property if it has one, otherwise by the
# extensions CMake itself compiles as C or C++ (CMAKE_<LANG>_SOURCE_FILE_
# EXTENSIONS, `.C` among them). A source given by a generator expression
# cannot be judged when the project is configured: a warning names it.
function(_pork_sources target out)
  get_target_property(sources ${target} SOURCES)
  get_target_property(dir ${target} SOURCE_DIR)
  set(result "")
  foreach(s IN LISTS sources)
    if(s MATCHES "\\$<")
      message(WARNING "pork: ${target}: the source '${s}' is a generator expression; Pork does not analyse it")
      continue()
    endif()
    get_source_file_property(only "${s}" TARGET_DIRECTORY ${target} HEADER_FILE_ONLY)
    if(only)
      continue()
    endif()
    get_source_file_property(lang "${s}" TARGET_DIRECTORY ${target} LANGUAGE)
    if(NOT lang)
      get_filename_component(ext "${s}" LAST_EXT)
      string(SUBSTRING "${ext}" 1 -1 ext)
      if(ext IN_LIST CMAKE_CXX_SOURCE_FILE_EXTENSIONS)
        set(lang CXX)
      elseif(ext IN_LIST CMAKE_C_SOURCE_FILE_EXTENSIONS)
        set(lang C)
      endif()
    endif()
    if(lang STREQUAL "CXX" OR lang STREQUAL "C")
      cmake_path(ABSOLUTE_PATH s BASE_DIRECTORY "${dir}" NORMALIZE OUTPUT_VARIABLE abs)
      list(APPEND result "${abs}")
    endif()
  endforeach()
  set(${out} "${result}" PARENT_SCOPE)
endfunction()

function(pork_receipt library)
  cmake_parse_arguments(PARSE_ARGV 1 PR "SILVER" "" "HEADERS;ARGS")
  if(NOT PORK_EXECUTABLE)
    message(WARNING "pork_receipt(${library}): no pork (set PORK_EXECUTABLE)")
    return()
  endif()
  _pork_sources(${library} sources)
  _pork_run(run)
  # its compile commands, wherever the module was included
  set_target_properties(${library} PROPERTIES EXPORT_COMPILE_COMMANDS ON)
  get_target_property(dir ${library} SOURCE_DIR)
  set(receipt "$<TARGET_FILE:${library}>.receipt")
  set(args "--receipt-out=${receipt}" "--receipt-library=$<TARGET_FILE:${library}>")
  set(headers "")
  foreach(h IN LISTS PR_HEADERS)
    cmake_path(ABSOLUTE_PATH h BASE_DIRECTORY "${dir}" NORMALIZE OUTPUT_VARIABLE abs)
    list(APPEND args "--receipt-header=${abs}")
    list(APPEND headers "${abs}")
  endforeach()
  if(PR_SILVER)
    list(APPEND args --silver)
  endif()
  list(APPEND args ${PR_ARGS} -p "${CMAKE_BINARY_DIR}" ${sources})
  list(JOIN args "|" joined)  # one argument; PorkRun.cmake splits it
  # The receipt is written again after each link of the library and after a
  # change of a header it is tied to (a stamp: an OUTPUT cannot name the
  # library file). The target <library>_receipt writes it, also with ALL.
  set(stamp "${CMAKE_CURRENT_BINARY_DIR}/pork/${library}-$<CONFIG>.receipt.stamp")
  add_custom_command(OUTPUT "${stamp}"
    COMMAND "${CMAKE_COMMAND}" "-DPORK=${PORK_EXECUTABLE}" "-DOUTPUT=${receipt}.txt" "-DARGS=${joined}"
            -P "${run}"
    COMMAND "${CMAKE_COMMAND}" -E touch "${stamp}"
    DEPENDS ${library} ${headers} "${run}"
    COMMENT "pork: receipt of ${library}"
    VERBATIM)
  add_custom_target(${library}_receipt ALL DEPENDS "${stamp}")
  set_target_properties(${library} PROPERTIES PORK_RECEIPT "${receipt}" PORK_RECEIPT_TARGET ${library}_receipt)
endfunction()

# The receipts of what target links, through other targets too.
function(_pork_receipts target out seen)
  set(result "")
  get_target_property(links ${target} LINK_LIBRARIES)
  get_target_property(iface ${target} INTERFACE_LINK_LIBRARIES)
  foreach(l IN LISTS links iface)
    if(NOT TARGET ${l} OR l IN_LIST seen)
      continue()
    endif()
    get_target_property(aliased ${l} ALIASED_TARGET)
    if(aliased)
      set(l ${aliased})
    endif()
    list(APPEND seen ${l})
    get_target_property(r ${l} PORK_RECEIPT)
    if(r)
      list(APPEND result "${l}|${r}")
    endif()
    _pork_receipts(${l} more "${seen}")
    list(APPEND result ${more})
  endforeach()
  list(REMOVE_DUPLICATES result)
  set(${out} "${result}" PARENT_SCOPE)
endfunction()

function(pork_analyse target)
  cmake_parse_arguments(PARSE_ARGV 1 PA "SILVER" "OUTPUT" "ARGS")
  if(NOT PORK_EXECUTABLE)
    message(WARNING "pork_analyse(${target}): no pork (set PORK_EXECUTABLE)")
    return()
  endif()
  if(NOT PA_OUTPUT)
    set(PA_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${target}.pork.txt")
  endif()
  _pork_sources(${target} sources)
  _pork_run(run)
  set_target_properties(${target} PROPERTIES EXPORT_COMPILE_COMMANDS ON)
  _pork_receipts(${target} receipts "")
  set(args "")
  set(libraries "")
  foreach(entry IN LISTS receipts)
    string(REPLACE "|" ";" parts "${entry}")
    list(GET parts 0 lib)
    list(GET parts 1 receipt)
    list(APPEND args "--receipt=${receipt}")
    get_target_property(writer ${lib} PORK_RECEIPT_TARGET)
    list(APPEND libraries ${writer})
  endforeach()
  if(PA_SILVER)
    list(APPEND args --silver)
  endif()
  list(APPEND args ${PA_ARGS} -p "${CMAKE_BINARY_DIR}" ${sources})
  list(JOIN args "|" joined)
  add_custom_target(${target}_pork
    COMMAND "${CMAKE_COMMAND}" "-DPORK=${PORK_EXECUTABLE}" "-DOUTPUT=${PA_OUTPUT}" "-DARGS=${joined}"
            -P "${run}"
    COMMENT "pork: ${target} -> ${PA_OUTPUT}"
    VERBATIM)
  # after the receipts are written (and so the libraries built)
  if(libraries)
    add_dependencies(${target}_pork ${libraries})
  endif()
endfunction()
