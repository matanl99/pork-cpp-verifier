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
# A library that links others with a receipt is analysed with theirs too.
#
# pork_analyse: a target <target>_pork that analyses the target's sources
# with the receipts of the libraries it links (directly or through other
# targets, also by a generator expression in the configurations where it
# holds), after they are written, and writes the report to OUTPUT (default
# <target>.pork.txt in the current binary directory). Pork itself checks
# that each receipt belongs to the library file next to it.
#
# PORK_EXECUTABLE: the pork binary (found on PATH if not set).
#
# With a generator with several configurations in one build directory
# (Ninja Multi-Config), each configuration has its receipts next to its own
# library files, its own report (default <target>.pork.txt in
# <binary dir>/<config>/) and its own compile commands: compile_commands.json
# holds every configuration's, and Pork is given only those of the
# configuration built (a database in <build dir>/pork/<config>/), so that
# code under #ifdef NDEBUG is judged as that configuration compiles it.
# Visual Studio and Xcode write no compile_commands.json: Pork cannot be
# run there.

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

# The compile database pork reads (-p), and the arguments of PorkRun.cmake
# that write it: with several configurations, those of the configuration
# built only.
function(_pork_database dir_out defines_out)
  get_property(multi GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
  if(multi)
    set(dir "${CMAKE_BINARY_DIR}/pork/$<CONFIG>")
    set(${defines_out} "-DDATABASE=${CMAKE_BINARY_DIR}/compile_commands.json" "-DDATABASE_OUT=${dir}"
                       "-DCONFIG=$<CONFIG>" PARENT_SCOPE)
  else()
    set(dir "${CMAKE_BINARY_DIR}")
    set(${defines_out} "" PARENT_SCOPE)
  endif()
  set(${dir_out} "${dir}" PARENT_SCOPE)
endfunction()

# The sources in the target's property prop (SOURCES, INTERFACE_SOURCES)
# that are C or C++ translation units, as absolute paths: by the source's
# LANGUAGE property if it has one, otherwise by the extensions CMake itself
# compiles as C or C++ (CMAKE_<LANG>_SOURCE_FILE_EXTENSIONS, `.C` among
# them). A source given by a generator expression other than
# $<BUILD_INTERFACE:...> cannot be judged when the project is configured: a
# warning names it.
function(_pork_sources target prop out)
  get_target_property(sources ${target} ${prop})
  get_target_property(dir ${target} SOURCE_DIR)
  set(result "")
  if(NOT sources)
    set(sources "")
  endif()
  foreach(s IN LISTS sources)
    # a source for the build tree only, as INTERFACE_SOURCES often give it
    if(s MATCHES "^\\$<BUILD_INTERFACE:([^$>]*)>$")
      set(s "${CMAKE_MATCH_1}")
    endif()
    if(s MATCHES "\\$<")
      message(WARNING "pork: ${target}: the source '${s}' is a generator expression; Pork does not analyse it")
      continue()
    endif()
    # by its absolute path: a relative one would be read from the directory
    # that asks, not the target's
    cmake_path(ABSOLUTE_PATH s BASE_DIRECTORY "${dir}" NORMALIZE OUTPUT_VARIABLE abs)
    get_source_file_property(only "${abs}" TARGET_DIRECTORY ${target} HEADER_FILE_ONLY)
    if(only)
      continue()
    endif()
    get_source_file_property(lang "${abs}" TARGET_DIRECTORY ${target} LANGUAGE)
    if(NOT lang)
      # a file without an extension (LICENSE) is not compiled
      get_filename_component(ext "${abs}" LAST_EXT)
      if(ext STREQUAL "")
        continue()
      endif()
      string(SUBSTRING "${ext}" 1 -1 ext)
      if(ext IN_LIST CMAKE_CXX_SOURCE_FILE_EXTENSIONS)
        set(lang CXX)
      elseif(ext IN_LIST CMAKE_C_SOURCE_FILE_EXTENSIONS)
        set(lang C)
      endif()
    endif()
    if(lang STREQUAL "CXX" OR lang STREQUAL "C")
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
  # the receipts of what the library links, found at the end of the
  # configuration (_pork_finish)
  list(APPEND args "$<TARGET_GENEX_EVAL:${library},$<TARGET_PROPERTY:${library},PORK_LINKED_RECEIPTS>>")
  _pork_database(database database_defines)
  list(APPEND args ${PR_ARGS} -p "${database}"
              "$<TARGET_GENEX_EVAL:${library},$<TARGET_PROPERTY:${library},PORK_SOURCES>>")
  list(JOIN args "|" joined)  # one argument; PorkRun.cmake splits it
  # The receipt is written again after each link of the library, after a
  # change of a header it is tied to and after a new receipt of a library it
  # links (a stamp: an OUTPUT cannot name the library file). The target
  # <library>_receipt writes it, also with ALL.
  set(stamp "${CMAKE_CURRENT_BINARY_DIR}/pork/${library}-$<CONFIG>.receipt.stamp")
  # Ninja makes the directory of an OUTPUT, Make does not.
  file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/pork")
  add_custom_command(OUTPUT "${stamp}"
    COMMAND "${CMAKE_COMMAND}" "-DPORK=${PORK_EXECUTABLE}" "-DOUTPUT=${receipt}.txt" "-DARGS=${joined}"
            ${database_defines} -P "${run}"
    COMMAND "${CMAKE_COMMAND}" -E touch "${stamp}"
    DEPENDS ${library} ${headers} "${run}" "$<TARGET_GENEX_EVAL:${library},$<TARGET_PROPERTY:${library},PORK_LINKED_STAMPS>>"
    COMMENT "pork: receipt of ${library}"
    VERBATIM)
  add_custom_target(${library}_receipt ALL DEPENDS "${stamp}")
  set_target_properties(${library} PROPERTIES PORK_RECEIPT "${receipt}" PORK_RECEIPT_TARGET ${library}_receipt
                                              PORK_RECEIPT_STAMP "${stamp}")
  _pork_later(${library})
endfunction()

function(pork_analyse target)
  cmake_parse_arguments(PARSE_ARGV 1 PA "SILVER" "OUTPUT" "ARGS")
  if(NOT PORK_EXECUTABLE)
    message(WARNING "pork_analyse(${target}): no pork (set PORK_EXECUTABLE)")
    return()
  endif()
  get_property(multi GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
  if(NOT PA_OUTPUT)
    if(multi)
      set(PA_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/${target}.pork.txt")
    else()
      set(PA_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${target}.pork.txt")
    endif()
  elseif(multi AND NOT PA_OUTPUT MATCHES "\\$<CONFIG>")
    message(WARNING "pork_analyse(${target}): OUTPUT '${PA_OUTPUT}' does not name $<CONFIG>: "
                    "each configuration writes the same report")
  endif()
  _pork_run(run)
  set_target_properties(${target} PROPERTIES EXPORT_COMPILE_COMMANDS ON)
  set(args "$<TARGET_GENEX_EVAL:${target},$<TARGET_PROPERTY:${target},PORK_LINKED_RECEIPTS>>")
  if(PA_SILVER)
    list(APPEND args --silver)
  endif()
  _pork_database(database database_defines)
  list(APPEND args ${PA_ARGS} -p "${database}"
              "$<TARGET_GENEX_EVAL:${target},$<TARGET_PROPERTY:${target},PORK_SOURCES>>")
  list(JOIN args "|" joined)
  add_custom_target(${target}_pork
    COMMAND "${CMAKE_COMMAND}" "-DPORK=${PORK_EXECUTABLE}" "-DOUTPUT=${PA_OUTPUT}" "-DARGS=${joined}"
            ${database_defines} -P "${run}"
    DEPENDS "$<TARGET_GENEX_EVAL:${target},$<TARGET_PROPERTY:${target},PORK_LINKED_STAMPS>>"
    COMMENT "pork: ${target} -> ${PA_OUTPUT}"
    VERBATIM)
  set_target_properties(${target} PROPERTIES PORK_RUN_TARGET ${target}_pork)
  _pork_later(${target})
endfunction()

# The libraries with a receipt that target links, directly or through other
# targets, as entries <library>|<condition>: the condition is a generator
# expression that is true in the configurations where the link holds. A link
# given by a generator expression ($<$<CONFIG:Debug>:leaf>) holds where the
# evaluated link list names the target; each target it can name is followed.
function(_pork_linked target cond ancestors out)
  set(result "")
  foreach(prop IN ITEMS LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
    _pork_link_items(${target} ${prop} "${cond}" items)
    foreach(entry IN LISTS items)
      string(REPLACE "|" ";" parts "${entry}")
      list(GET parts 0 l)
      list(GET parts 1 c)
      if(l IN_LIST ancestors)
        continue()
      endif()
      get_target_property(r ${l} PORK_RECEIPT)
      if(r)
        list(APPEND result "${l}|${c}")
      endif()
      _pork_linked(${l} "${c}" "${ancestors};${l}" more)
      list(APPEND result ${more})
    endforeach()
  endforeach()
  list(REMOVE_DUPLICATES result)
  set(${out} "${result}" PARENT_SCOPE)
endfunction()

# The targets the link property prop of target names, as entries
# <target>|<condition> (an alias as the target it names). A link given by a
# generator expression holds where the evaluated link list names the target.
function(_pork_link_items target prop cond out)
  set(result "")
  get_target_property(links ${target} ${prop})
  if(NOT links)
    set(links "")
  endif()
  foreach(item IN LISTS links)
    if(item MATCHES "\\$<")
      # the targets it names, and every target that has a receipt or links
      # one (it may name them through a property, $<TARGET_PROPERTY:...>)
      string(REGEX MATCHALL "[A-Za-z0-9_.+-]+(::[A-Za-z0-9_.+-]+)*" names "${item}")
      get_property(candidates GLOBAL PROPERTY _PORK_CANDIDATES)
      list(APPEND names ${candidates})
      list(REMOVE_DUPLICATES names)
      set(guarded TRUE)
    else()
      set(names "${item}")
      set(guarded FALSE)
    endif()
    foreach(name IN LISTS names)
      if(NOT TARGET "${name}")
        continue()
      endif()
      set(l "${name}")
      get_target_property(aliased ${l} ALIASED_TARGET)
      if(aliased)
        set(l ${aliased})
      endif()
      set(c "${cond}")
      if(guarded)
        set(c "$<AND:${cond},$<IN_LIST:${name},$<TARGET_GENEX_EVAL:${target},$<TARGET_PROPERTY:${target},${prop}>>>>")
      endif()
      list(APPEND result "${l}|${c}")
    endforeach()
  endforeach()
  set(${out} "${result}" PARENT_SCOPE)
endfunction()

# The C and C++ sources target is compiled from: its own, and those the
# targets it links give through INTERFACE_SOURCES (directly, or through
# their INTERFACE_LINK_LIBRARIES), in the configurations where the link
# holds. Read at the end of the configuration, so a source added after the
# call of pork_receipt or pork_analyse is there too.
function(_pork_compiled target out)
  _pork_sources(${target} SOURCES result)
  _pork_usage(${target} LINK_LIBRARIES 1 "${target}" used)
  foreach(entry IN LISTS used)
    string(REPLACE "|" ";" parts "${entry}")
    list(GET parts 0 l)
    list(GET parts 1 c)
    _pork_sources(${l} INTERFACE_SOURCES more)
    foreach(m IN LISTS more)
      if(c STREQUAL "1")
        list(APPEND result "${m}")
      else()
        list(APPEND result "$<${c}:${m}>")
      endif()
    endforeach()
  endforeach()
  list(REMOVE_DUPLICATES result)
  set(${out} "${result}" PARENT_SCOPE)
endfunction()

# The targets whose usage requirements reach target through prop, and then
# through their INTERFACE_LINK_LIBRARIES; $<LINK_ONLY:...> carries none.
function(_pork_usage target prop cond ancestors out)
  set(result "")
  get_target_property(links ${target} ${prop})
  set(kept "")
  foreach(item IN LISTS links)
    if(NOT item MATCHES "^\\$<LINK_ONLY:")
      list(APPEND kept "${item}")
    endif()
  endforeach()
  _pork_link_items(${target} ${prop} "${cond}" items)
  foreach(entry IN LISTS items)
    string(REPLACE "|" ";" parts "${entry}")
    list(GET parts 0 l)
    list(GET parts 1 c)
    if(l IN_LIST ancestors)
      continue()
    endif()
    # a target named only inside $<LINK_ONLY:...>
    set(named FALSE)
    foreach(k IN LISTS kept)
      if(k MATCHES "(^|[^A-Za-z0-9_.+:-])${l}([^A-Za-z0-9_.+:-]|$)")
        set(named TRUE)
      endif()
    endforeach()
    if(NOT named)
      continue()
    endif()
    list(APPEND result "${l}|${c}")
    _pork_usage(${l} INTERFACE_LINK_LIBRARIES "${c}" "${ancestors};${l}" more)
    list(APPEND result ${more})
  endforeach()
  list(REMOVE_DUPLICATES result)
  set(${out} "${result}" PARENT_SCOPE)
endfunction()

# Once, at the end of the top-level directory, when every target and link
# is known, whatever the order of the calls: the receipts each receipt and
# each analysis gets, and the order of the targets.
function(_pork_later target)
  set_property(GLOBAL APPEND PROPERTY PORK_TARGETS ${target})
  get_property(deferred GLOBAL PROPERTY PORK_DEFERRED)
  if(NOT deferred)
    set_property(GLOBAL PROPERTY PORK_DEFERRED TRUE)
    cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _pork_finish)
  endif()
endfunction()

# The targets of the build, in dir and the directories below it.
function(_pork_all_targets dir out)
  get_property(result DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
  get_property(subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
  foreach(sub IN LISTS subdirs)
    _pork_all_targets("${sub}" more)
    list(APPEND result ${more})
  endforeach()
  set(${out} "${result}" PARENT_SCOPE)
endfunction()

# The targets a link in a generator expression may lead to a receipt
# through: those with a receipt, and those that link one of them (by its
# name, or by a generator expression), to a fixed point.
function(_pork_candidates)
  _pork_all_targets("${CMAKE_SOURCE_DIR}" all)
  set(reach "")
  foreach(t IN LISTS all)
    get_target_property(r ${t} PORK_RECEIPT)
    if(r)
      list(APPEND reach ${t})
    endif()
  endforeach()
  set(changed TRUE)
  while(changed AND reach)
    set(changed FALSE)
    foreach(t IN LISTS all)
      if(t IN_LIST reach)
        continue()
      endif()
      get_target_property(type ${t} TYPE)
      if(type STREQUAL "UTILITY")
        continue()
      endif()
      foreach(prop IN ITEMS LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
        get_target_property(links ${t} ${prop})
        foreach(item IN LISTS links)
          set(hit FALSE)
          if(item MATCHES "\\$<")
            set(hit TRUE)
          elseif(TARGET "${item}")
            get_target_property(aliased ${item} ALIASED_TARGET)
            if(aliased)
              set(item ${aliased})
            endif()
            if(item IN_LIST reach)
              set(hit TRUE)
            endif()
          endif()
          if(hit AND NOT t IN_LIST reach)
            list(APPEND reach ${t})
            set(changed TRUE)
          endif()
        endforeach()
      endforeach()
    endforeach()
  endwhile()
  set_property(GLOBAL PROPERTY _PORK_CANDIDATES "${reach}")
endfunction()

function(_pork_finish)
  _pork_candidates()
  get_property(targets GLOBAL PROPERTY PORK_TARGETS)
  list(REMOVE_DUPLICATES targets)
  foreach(t IN LISTS targets)
    _pork_linked(${t} 1 "${t}" linked)
    set_property(TARGET ${t} PROPERTY _PORK_LINKED "${linked}")
    set(libraries "")
    foreach(entry IN LISTS linked)
      string(REPLACE "|" ";" parts "${entry}")
      list(GET parts 0 l)
      list(APPEND libraries ${l})
    endforeach()
    list(REMOVE_DUPLICATES libraries)
    set_property(TARGET ${t} PROPERTY _PORK_LIBRARIES "${libraries}")
  endforeach()
  foreach(t IN LISTS targets)
    get_target_property(linked ${t} _PORK_LINKED)
    get_target_property(libraries ${t} _PORK_LIBRARIES)
    get_target_property(own ${t} PORK_RECEIPT_TARGET)
    # Two libraries that link each other (static libraries may): the receipt
    # of each would wait for the other's. Each is written without the
    # other's, and the calls between them are judged as calls without one.
    if(own)
      set(kept "")
      foreach(l IN LISTS libraries)
        get_target_property(back ${l} _PORK_LIBRARIES)
        if(t IN_LIST back)
          if(NOT "${l}" STRLESS "${t}")
            message(WARNING "pork: '${t}' and '${l}' link each other: the receipt of each is written "
                            "without the other's, so a call from one to the other is a call with no "
                            "definition (make them one library to have those calls judged)")
          endif()
        else()
          list(APPEND kept ${l})
        endif()
      endforeach()
      set(libraries "${kept}")
    endif()
    set(receipts "")
    set(stamps "")
    set(writers "")
    foreach(l IN LISTS libraries)
      # one argument per library, in the configurations where any path holds
      set(conds "")
      foreach(entry IN LISTS linked)
        string(REPLACE "|" ";" parts "${entry}")
        list(GET parts 0 e)
        list(GET parts 1 c)
        if(e STREQUAL l)
          list(APPEND conds "${c}")
        endif()
      endforeach()
      list(JOIN conds "," any)
      get_target_property(r ${l} PORK_RECEIPT)
      list(APPEND receipts "$<$<OR:${any}>:--receipt=${r}>")
      get_target_property(s ${l} PORK_RECEIPT_STAMP)
      get_target_property(w ${l} PORK_RECEIPT_TARGET)
      # Waits for the receipt (and so builds the library) only in the
      # configurations where the link holds: with Ninja by the stamp file,
      # which builds what it needs; another generator needs the target
      # dependency, which holds in every configuration.
      if("1" IN_LIST conds)
        list(APPEND stamps "${s}")
        list(APPEND writers ${w})
      else()
        list(APPEND stamps "$<$<OR:${any}>:${s}>")
        if(NOT CMAKE_GENERATOR MATCHES "Ninja")
          list(APPEND writers ${w})
        endif()
      endif()
    endforeach()
    list(JOIN receipts "|" joined)
    set_target_properties(${t} PROPERTIES PORK_LINKED_RECEIPTS "${joined}" PORK_LINKED_STAMPS "${stamps}")
    _pork_compiled(${t} sources)
    list(JOIN sources "|" joined)
    set_target_properties(${t} PROPERTIES PORK_SOURCES "${joined}")
    # after the receipts it reads are written (and so the libraries built)
    get_target_property(own ${t} PORK_RECEIPT_TARGET)
    # a library left out of ALL leaves its receipt out too
    get_target_property(excluded ${t} EXCLUDE_FROM_ALL)
    if(own AND excluded)
      set_target_properties(${own} PROPERTIES EXCLUDE_FROM_ALL TRUE)
    endif()
    get_target_property(run ${t} PORK_RUN_TARGET)
    foreach(w IN ITEMS ${own} ${run})
      if(w AND writers)
        add_dependencies(${w} ${writers})
      endif()
    endforeach()
  endforeach()
endfunction()
