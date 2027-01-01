# NOTE: Qt modules for tests are defined centrally in cmake/FindQtRuntime.cmake (the _TEST_NEEDED variable).
# If a new test needs additional Qt modules, add them there — not in individual test CMakeLists.txt files.
enable_testing()

include(GoogleTest)

# Find GTest

find_package(GTest)

if(NOT GTEST_FOUND)
  if(NOT EXISTS "${CMAKE_BINARY_DIR}/gtest-build")
    message(STATUS "Downloading googletest")
    configure_file(
      "${CMAKE_SOURCE_DIR}/cmake/gtest-CMakeLists.txt.in" "${CMAKE_BINARY_DIR}/gtest-download/CMakeLists.txt"
    )
    execute_process(
      COMMAND ${CMAKE_COMMAND} -G "${CMAKE_GENERATOR}" . WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/gtest-download
    )
    execute_process(COMMAND ${CMAKE_COMMAND} --build . WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/gtest-download)
  else()
    message(STATUS "GoogleTest directory exists")
  endif()

  # Add gtest directly to our build
  add_subdirectory(${CMAKE_BINARY_DIR}/gtest-src ${CMAKE_BINARY_DIR}/gtest-build EXCLUDE_FROM_ALL)

  # Add the gtest include directory, since gtest
  # doesn't add that dependency to its gtest target
  target_include_directories(gtest INTERFACE "$<BUILD_INTERFACE:${CMAKE_BINARY_DIR}/gtest-src/include>")

  set(GTEST_INCLUDE_DIRS "${CMAKE_BINARY_DIR}/gtest-src/include")
  # gtest_main is not optional here. FindGTest sets GTEST_BOTH_LIBRARIES to both halves, so this
  # has to match it or the two paths disagree about what provides main(). A test source that
  # defines its own main() gets away with the omission; one that does not fails at link with
  # `undefined reference to main` pointing at crt1.o, which names neither gtest nor this line.
  set(GTEST_BOTH_LIBRARIES gtest gtest_main)
endif()

# Directory-scoped on purpose: the test subdirectories below add targets that include the
# fetched gtest headers and do not repeat this path themselves.
include_directories(${GTEST_INCLUDE_DIRS})

option(
  COCKATRICE_GROUP_TESTS
  "Group single-file tests into multi-test executables (faster full builds/CI; OFF for fast incremental single-test builds)"
  ON
)

# Programs with timing checks (cockatrice_add_test tells them by their file names) ignore this and keep the build
# type's own level, so that a time limit means the same everywhere.
set(COCKATRICE_TEST_OPTIMIZATION
    ""
    CACHE STRING "Optimization flag for the test programs' own sources, such as -O1 (empty keeps the build type's own)"
)

# The Server Tests workflow turns this on. Other builds keep the one small header all tests share.
option(COCKATRICE_TEST_PRECOMPILE_HEADERS
       "Precompile what most rules and server tests include, even if CMAKE_DISABLE_PRECOMPILE_HEADERS is on" OFF
)
if(COCKATRICE_TEST_PRECOMPILE_HEADERS)
  set(CMAKE_DISABLE_PRECOMPILE_HEADERS OFF)
endif()

# Shared PCHs for test executables matching executable flags (-fPIE on GCC/Clang, Debug flags on MSVC). Each links what
# its users link and is declared in their folder, because a PCH only works for sources with the same definitions
# (Qt6::Test defines the build folder). GCC ignores one that doesn't fit, which is slower than having none; with
# COCKATRICE_TEST_PRECOMPILE_HEADERS that is an error.
function(cockatrice_add_test_pch NAME)
  cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "HEADERS;LIBS")
  add_executable(${NAME} EXCLUDE_FROM_ALL "${CMAKE_SOURCE_DIR}/cmake/pch/pch_stub.cpp")
  target_link_libraries(${NAME} PRIVATE ${ARG_LIBS} Threads::Threads ${GTEST_BOTH_LIBRARIES})
  if(NOT GTEST_FOUND)
    add_dependencies(${NAME} gtest gtest_main)
  endif()
  target_precompile_headers(${NAME} PRIVATE ${ARG_HEADERS})
  target_compile_options(${NAME} PRIVATE ${COCKATRICE_TEST_OPTIMIZATION})
endfunction()

cockatrice_add_test_pch(
  cockatrice_pch_tests HEADERS "${CMAKE_SOURCE_DIR}/cmake/pch/qtcore_pch.h" <gtest/gtest.h> LIBS ${QT_CORE_MODULE}
)

# --- Test registration ----------------------------------------------------------
#
# Every test target needs the same four steps: build the executable, depend on gtest when it
# was fetched from source, link the shared test libraries, and hand the cases to CTest. The
# `if(NOT GTEST_FOUND)` branch is the easy one to forget — omit it and the link fails with
# undefined gtest symbols — so it lives here once instead of being repeated per test.
#
# This also replaces `add_test(NAME x COMMAND x)`. Naming the binary as a single CTest entry
# hides which case failed and makes `ctest -R Suite.Case` impossible; discovery exposes each
# TEST() as its own CTest entry instead.
#
# Labels: exactly one per test, because gtest_discover_tests() cannot carry more than one.
# GoogleTestAddTests.cmake accumulates the generated script with `foreach(arg ${ARGN})`, so a
# label list serialises as bare `LABELS ci server` in the CTestTestfile, and CTest reads only
# the first value of a property and silently discards the rest. A label therefore classifies a
# test into exactly one group, and the three groups cover every selection worth making:
#
#   ci      the default hermetic set, so `ctest -LE bench` runs everything but benchmarks
#   server  servatrice-facing tests, so `ctest -L server` works
#   bench   the slow suites, kept out of the default run
#
# A second label is a configure-time FATAL_ERROR rather than a line CTest quietly reads as one.
# Anything orthogonal to a test's kind belongs in a helper flag beside the label, so it
# composes with the group instead of competing for the single slot. NO_SANITIZE is such a flag.
#
# TIMEOUT is bounded per test because CTest's implicit default is 1500s: one hung socket wait
# would otherwise stall CI for 25 minutes.
#
# EXTRA_LIBS is appended after the shared libraries so a caller adding a static archive (zlib,
# lzma) keeps it last, which is where the linker needs it.

# Resolved here, at include time, because CMAKE_CURRENT_SOURCE_DIR inside the function is the caller's.
set(COCKATRICE_TEST_SUPPORT_DIR ${CMAKE_CURRENT_LIST_DIR})

if(WIN32)
  add_library(cockatrice_test_no_crash_dialogs OBJECT ${COCKATRICE_TEST_SUPPORT_DIR}/test_support/no_crash_dialogs.cpp)
  set_target_properties(cockatrice_test_no_crash_dialogs PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
endif()

function(cockatrice_add_test)
  cmake_parse_arguments(
    PARSE_ARGV 0 ARG "MANUAL;NO_SANITIZE" "NAME" "SOURCES;LIBS;LABELS;DEFINITIONS;INCLUDE_DIRS;EXTRA_LIBS"
  )

  if(NOT ARG_NAME OR NOT ARG_SOURCES)
    message(FATAL_ERROR "cockatrice_add_test requires at least NAME and SOURCES")
  endif()

  # Registering a NAME twice is an error. A merge that keeps both versions of a list has to be resolved in the list.
  if(TARGET ${ARG_NAME})
    get_target_property(_first_dir ${ARG_NAME} SOURCE_DIR)
    message(FATAL_ERROR "Test target ${ARG_NAME} is registered twice (first in ${_first_dir}). "
                        "Merge the two registrations into one."
    )
  endif()

  add_executable(${ARG_NAME} ${ARG_SOURCES})

  # Windows: no modal CRT/crash dialogs (abort, assert, qFatal) that hang an unattended run. The object
  # file is compiled once in cockatrice_test_no_crash_dialogs and added to each executable's link line
  # as an object, not through a static library, so the linker keeps the static initializer.
  if(WIN32)
    target_sources(${ARG_NAME} PRIVATE $<TARGET_OBJECTS:cockatrice_test_no_crash_dialogs>)
  endif()

  # Test sources contain no Q_OBJECT, Q_GADGET, Q_NAMESPACE, signals or slots, so the three autogen
  # steps (and their per-target autogen targets) are dead weight. A target that compiles a source
  # from outside tests/ (a production .cpp, whose header may declare Q_OBJECT) keeps AUTOMOC. A
  # generator expression or a relative path with `..` also counts as outside.
  set(_needs_autogen FALSE)
  foreach(_src IN LISTS ARG_SOURCES)
    if(_src MATCHES "^\\$<")
      continue()
    endif()
    if(_src MATCHES "\\.\\./" OR (IS_ABSOLUTE "${_src}" AND NOT _src MATCHES "^${CMAKE_SOURCE_DIR}/tests/"))
      set(_needs_autogen TRUE)
    endif()
  endforeach()
  if(NOT _needs_autogen)
    set_target_properties(${ARG_NAME} PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
  endif()

  if(ARG_INCLUDE_DIRS)
    target_include_directories(${ARG_NAME} PRIVATE ${ARG_INCLUDE_DIRS})
  endif()

  if(ARG_DEFINITIONS)
    target_compile_definitions(${ARG_NAME} PRIVATE ${ARG_DEFINITIONS})
  endif()

  target_link_libraries(
    ${ARG_NAME} ${ARG_LIBS} Threads::Threads ${GTEST_BOTH_LIBRARIES} ${TEST_QT_MODULES} ${ARG_EXTRA_LIBS}
  )

  # Debug builds keep far deeper frames than Release (CostPayer::pay alone asks for more than 1 MB), which the
  # default 1 MB stack cannot hold. Give every test process room for them.
  if(MSVC)
    target_link_options(${ARG_NAME} PRIVATE /STACK:16777216)
  endif()

  # Only needed when gtest was downloaded and add_subdirectory'd above. An imported gtest
  # target already carries its own dependency, so this must stay conditional.
  if(NOT GTEST_FOUND)
    add_dependencies(${ARG_NAME} gtest gtest_main)
  endif()

  # The whole program counts, not only the timed file: the linker keeps one copy of each shared inline function, and
  # that copy may come from any of the program's files.
  set(_optimization "${COCKATRICE_TEST_OPTIMIZATION}")
  set(_run_alone "")
  if(ARG_SOURCES MATCHES "(_perf_test|_performance_test|benchmark[a-z_]*|sim_runner)\\.cpp")
    set(_optimization "")
    # CTest runs these without other tests beside them, so that a time limit measures the server and not the neighbours.
    set(_run_alone RUN_SERIAL TRUE)
  endif()
  target_compile_options(${ARG_NAME} PRIVATE ${_optimization})

  if(NOT ARG_DEFINITIONS AND NOT ARG_NO_SANITIZE AND NOT ARG_NAME STREQUAL "gap_guard_test")
    set(_pch cockatrice_pch_tests)
    if(NOT COCKATRICE_TEST_PRECOMPILE_HEADERS)
      # Keep the shared one.
    elseif(CMAKE_CURRENT_SOURCE_DIR STREQUAL "${CMAKE_SOURCE_DIR}/tests/movecard_tests" AND "libcockatrice_network_server_remote"
                                                                                        IN_LIST ARG_LIBS
    )
      set(_pch cockatrice_pch_movecard_tests)
    elseif(CMAKE_CURRENT_SOURCE_DIR MATCHES "/tests/rules$" AND ARG_LIBS STREQUAL "libcockatrice_rules")
      set(_pch cockatrice_pch_rules_tests)
    elseif(CMAKE_CURRENT_SOURCE_DIR MATCHES "/tests/rules/corpus$" AND ARG_LIBS STREQUAL "libcockatrice_rules")
      set(_pch cockatrice_pch_rules_corpus_tests)
    endif()
    if("${_optimization}" STREQUAL "${COCKATRICE_TEST_OPTIMIZATION}")
      target_precompile_headers(${ARG_NAME} REUSE_FROM ${_pch})
      if(COCKATRICE_TEST_PRECOMPILE_HEADERS)
        target_compile_options(${ARG_NAME} PRIVATE $<$<CXX_COMPILER_ID:GNU>:-Werror=invalid-pch>)
      endif()
    else()
      # A precompiled header only works for sources with the same optimization level.
      get_target_property(_headers ${_pch} PRECOMPILE_HEADERS)
      target_precompile_headers(${ARG_NAME} PRIVATE ${_headers})
    endif()
  endif()

  # MANUAL targets are built but deliberately kept out of ctest: benchmarks that need a card
  # database, hit the network, or measure RAM. Leaving them unregistered keeps CI hermetic
  # and fast. They still link gtest so they can use TEST() without a second code path.
  if(ARG_MANUAL)
    return()
  endif()

  # NO_SANITIZE marks a target the sanitizer leg cannot run. Excluded by not handing its cases
  # to CTest at all, rather than by a label, so the exclusion cannot rot into a line CTest
  # quietly reads as something else. The target still builds, and still runs on the other legs.
  if(ARG_NO_SANITIZE AND COCKATRICE_SANITIZERS)
    return()
  endif()

  # One label only, per the note above. Rejecting a second loudly beats emitting a
  # CTestTestfile line that CTest will quietly read as one label.
  list(LENGTH ARG_LABELS _label_count)
  if(_label_count GREATER 1)
    message(FATAL_ERROR "${ARG_NAME}: pass at most one label, got '${ARG_LABELS}'")
  endif()
  if(NOT ARG_LABELS)
    set(ARG_LABELS ci)
  endif()

  # GoogleTestAddTests defaults DISCOVERY_TIMEOUT to 5s, which is ample for a plain debug
  # binary (--gtest_list_tests costs 0.04s) but not for an instrumented one (~2.8s cold, and
  # discovery runs several binaries concurrently behind a -j build). Left at the default, a
  # sanitizer build fails at the *link* step with a bare "Process terminated due to timeout"
  # and no hint that discovery, not the test, is what is slow.
  if(COCKATRICE_SANITIZERS)
    set(_discovery_timeout 300)
  else()
    set(_discovery_timeout 60)
  endif()

  # A sim game is several times slower when instrumented, and outlasts the usual limit.
  set(_timeout 60)
  if(COCKATRICE_SANITIZERS AND ARG_NAME STREQUAL "sim_runner")
    set(_timeout 900)
  endif()

  gtest_discover_tests(
    ${ARG_NAME} DISCOVERY_MODE POST_BUILD DISCOVERY_TIMEOUT ${_discovery_timeout}
    PROPERTIES LABELS "${ARG_LABELS}"
    TIMEOUT ${_timeout} ${_run_alone}
  )
endfunction()

# Same wiring for targets that are built but deliberately kept out of ctest: benchmarks that
# need a card database, hit the network, or measure RAM. A separate name rather than a MANUAL
# flag spelled out at each call site, so "this is not in the CI suite" is visible in the CMake
# file. Note the unquoted expansions: an unset multi-value keyword expands to zero arguments,
# which is what lets this forward a caller's keywords verbatim without tripping the FATAL_ERROR
# guard above on an empty list.
function(cockatrice_add_manual_test)
  cmake_parse_arguments(PARSE_ARGV 0 ARG "" "NAME" "SOURCES;LIBS;DEFINITIONS;INCLUDE_DIRS;EXTRA_LIBS")

  cockatrice_add_test(
    NAME
    ${ARG_NAME}
    SOURCES
    ${ARG_SOURCES}
    LIBS
    ${ARG_LIBS}
    DEFINITIONS
    ${ARG_DEFINITIONS}
    INCLUDE_DIRS
    ${ARG_INCLUDE_DIRS}
    EXTRA_LIBS
    ${ARG_EXTRA_LIBS}
    MANUAL
  )
endfunction()

file(WRITE "${CMAKE_BINARY_DIR}/test-suite-map.tsv" "")

# How one source file adds tests: a "<macro>=<suite>" item for each test macro in it. _var names the variable that
# holds the file's content. Stops at a way to add tests that it doesn't know: tools/claude/check.sh would pass without
# running them, and the grouped programs couldn't keep files with the same suite apart.
function(cockatrice_test_suites _source _var _out)
  if(${_var} MATCHES "RegisterTest[ \t\r\n]*\\(")
    message(FATAL_ERROR "${_source}: cockatrice_test_suites() doesn't know the tests of RegisterTest()")
  endif()
  set(_macro "\n[ \t]*([A-Z_]*TEST[A-Z_]*)[ \t\r\n]*\\([ \t\r\n]*([A-Za-z0-9_]*)")
  string(REGEX MATCHALL "${_macro}" _uses "\n${${_var}}")
  set(_result "")
  foreach(_use IN LISTS _uses)
    string(REGEX MATCH "${_macro}" _use "${_use}")
    set(_name "${CMAKE_MATCH_1}")
    set(_suite "${CMAKE_MATCH_2}")
    if(_name MATCHES "^(TEST|TEST_F|TEST_P|TYPED_TEST|TYPED_TEST_P)$")
      list(APPEND _result "${_name}=${_suite}")
    elseif(NOT _name MATCHES "TEST_SUITE" AND _use MATCHES "^\n[A-Z]") # indented ones such as GTEST_SKIP add no test
      message(FATAL_ERROR "${_source}: cockatrice_test_suites() doesn't know the macro ${_name}()")
    endif()
  endforeach()
  if(NOT _result)
    message(FATAL_ERROR "${_source}: found no tests in this grouped test")
  endif()
  list(REMOVE_DUPLICATES _result)
  set(${_out} "${_result}" PARENT_SCOPE)
endfunction()

# The GoogleTest filter for all tests in one source file, from cockatrice_test_suites(). GoogleTest names the tests of
# TEST_P "<instance>/<suite>.<test>/<n>" and those of TYPED_TEST "<suite>/<n>.<test>", with "<instance>/" in front for
# TYPED_TEST_P.
function(cockatrice_test_filter _uses _out)
  set(_filter "")
  foreach(_use IN LISTS _uses)
    string(REGEX MATCH "^([A-Z_]+)=(.*)$" _use "${_use}")
    set(_name "${CMAKE_MATCH_1}")
    set(_suite "${CMAKE_MATCH_2}")
    if(_name STREQUAL "TEST_P")
      list(APPEND _filter "${_suite}.*" "*/${_suite}.*")
    elseif(_name STREQUAL "TYPED_TEST")
      list(APPEND _filter "${_suite}/*.*")
    elseif(_name STREQUAL "TYPED_TEST_P")
      list(APPEND _filter "${_suite}/*.*" "*/${_suite}/*.*")
    else()
      list(APPEND _filter "${_suite}.*")
    endif()
  endforeach()
  list(REMOVE_DUPLICATES _filter)
  string(JOIN ":" _filter ${_filter})
  set(${_out} "${_filter}" PARENT_SCOPE)
endfunction()

# A grouped program has one definition of `rng` and one main(). Say which file has its own, rather than leave it to
# the linker.
function(cockatrice_test_guard _source _var)
  if("\n${${_var}}" MATCHES "\nRNG_Abstract[ \t]*\\*[ \t]*rng[ \t]*[;=]")
    message(FATAL_ERROR "${_source}: grouped tests get `rng` from movecard_rng.cpp; delete this definition "
                        "(scripts/movecard_group_codemod.py)"
    )
  endif()
  if("\n${${_var}}" MATCHES "\n[ \t]*int[ \t]+main[ \t]*\\(")
    message(FATAL_ERROR "${_source}: grouped tests use gtest_main; delete main()")
  endif()
endfunction()

# Partition independent single-file tests into BUCKETS grouped executables, keeping each original
# target name as an alias target and recording its GoogleTest suite filter in test-suite-map.tsv.
function(cockatrice_add_grouped_tests)
  cmake_parse_arguments(PARSE_ARGV 0 ARG "" "PREFIX;BUCKETS;LABELS" "TESTS;SHARED_SOURCES;LIBS")

  if(NOT ARG_PREFIX OR NOT ARG_BUCKETS OR NOT ARG_TESTS)
    return()
  endif()

  if(NOT COCKATRICE_GROUP_TESTS)
    set(_label_args)
    if(ARG_LABELS)
      set(_label_args LABELS ${ARG_LABELS})
    endif()
    foreach(_name IN LISTS ARG_TESTS)
      cockatrice_add_test(
        NAME "${_name}"
        SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/${_name}.cpp" ${ARG_SHARED_SOURCES}
        LIBS ${ARG_LIBS}
        ${_label_args}
      )
    endforeach()
    return()
  endif()

  math(EXPR _last_bucket "${ARG_BUCKETS} - 1")
  foreach(_b RANGE 0 ${_last_bucket})
    set(_bucket_srcs_${_b} ${ARG_SHARED_SOURCES})
  endforeach()

  # A file's bucket comes from a hash of its name, so that adding a file moves no other one, unless they share a
  # suite: GoogleTest can't hold one suite name with two fixtures in a program, and a file's filter would also run the
  # other file's tests. Such a file goes to the next bucket without its suites. Sorted, so the result doesn't depend
  # on the order of the list.
  list(SORT ARG_TESTS)
  set(_count 0)
  foreach(_name IN LISTS ARG_TESTS)
    set(_src "${CMAKE_CURRENT_SOURCE_DIR}/${_name}.cpp")
    file(READ "${_src}" _text)
    cockatrice_test_guard("${_src}" _text)
    cockatrice_test_suites("${_src}" _text _uses)
    set(_suites ${_uses})
    list(TRANSFORM _suites REPLACE "^[A-Z_]+=" "")
    list(REMOVE_DUPLICATES _suites)

    string(SHA1 _h "${_name}")
    string(SUBSTRING "${_h}" 0 7 _h)
    math(EXPR _b "0x${_h} % ${ARG_BUCKETS}")
    set(_tries 0)
    while(TRUE)
      set(_clash FALSE)
      foreach(_s IN LISTS _suites)
        if(_s IN_LIST _bucket_suites_${_b})
          set(_clash TRUE)
        endif()
      endforeach()
      if(NOT _clash)
        break()
      endif()
      math(EXPR _tries "${_tries} + 1")
      if(_tries EQUAL ARG_BUCKETS)
        message(FATAL_ERROR "${_name}: every ${ARG_PREFIX} bucket already has one of its suites (${_suites}); "
                            "rename a suite"
        )
      endif()
      math(EXPR _b "(${_b} + 1) % ${ARG_BUCKETS}")
    endwhile()

    list(APPEND _bucket_suites_${_b} ${_suites})
    list(APPEND _bucket_srcs_${_b} "${_src}")
    cockatrice_test_filter("${_uses}" _filter)
    file(APPEND "${CMAKE_BINARY_DIR}/test-suite-map.tsv" "${_name}\t${ARG_PREFIX}_${_b}\t${_filter}\n")

    add_custom_target(${_name} DEPENDS "${ARG_PREFIX}_${_b}")
    math(EXPR _count "${_count} + 1")
  endforeach()

  math(EXPR _most "2 * ((${_count} + ${ARG_BUCKETS} - 1) / ${ARG_BUCKETS})")
  list(LENGTH ARG_SHARED_SOURCES _shared_len)
  foreach(_b RANGE 0 ${_last_bucket})
    list(LENGTH _bucket_srcs_${_b} _len)
    math(EXPR _len "${_len} - ${_shared_len}")
    if(_len GREATER _most)
      message(WARNING "${ARG_PREFIX}_${_b} holds ${_len} of ${_count} test files; raise BUCKETS")
    endif()
  endforeach()

  foreach(_b RANGE 0 ${_last_bucket})
    list(LENGTH _bucket_srcs_${_b} _len)
    list(LENGTH ARG_SHARED_SOURCES _shared_len)
    if(_len GREATER _shared_len)
      set(_label_args)
      if(ARG_LABELS)
        set(_label_args LABELS ${ARG_LABELS})
      endif()
      cockatrice_add_test(
        NAME "${ARG_PREFIX}_${_b}"
        SOURCES ${_bucket_srcs_${_b}}
        LIBS ${ARG_LIBS}
        ${_label_args}
      )
    endif()
  endforeach()
endfunction()

# --- Unit tests ------------------------------------------------------------------

cockatrice_add_test(NAME image_request_queue_test SOURCES image_request_queue_test.cpp)
cockatrice_add_test(NAME image_redirect_chain_test SOURCES image_redirect_chain_test.cpp)
cockatrice_add_test(NAME expression_test SOURCES expression_test.cpp LIBS libcockatrice_utility)
cockatrice_add_test(NAME clamped_arithmetic_test SOURCES clamped_arithmetic_test.cpp LIBS libcockatrice_utility)
cockatrice_add_test(NAME test_age_formatting SOURCES test_age_formatting.cpp LIBS libcockatrice_utility)
cockatrice_add_test(NAME user_data_backup_test SOURCES user_data_backup_test.cpp LIBS libcockatrice_utility)
cockatrice_add_test(NAME password_hash_test SOURCES password_hash_test.cpp LIBS libcockatrice_utility)
cockatrice_add_test(NAME report_categories_test SOURCES report_categories_test.cpp LIBS libcockatrice_utility)
cockatrice_add_test(NAME svg_recolor_test SOURCES svg_recolor_test.cpp LIBS libcockatrice_utility)
cockatrice_add_test(NAME warning_categories_test SOURCES warning_categories_test.cpp LIBS libcockatrice_utility)
cockatrice_add_test(
  NAME
  user_games_model_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/cockatrice/src/interface/widgets/server/user/user_games_model.cpp
  user_games_model_test.cpp
  LIBS
  libcockatrice_network_client_abstract
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/cockatrice/src
  ${CMAKE_SOURCE_DIR}/libcockatrice_network
)
cockatrice_add_test(
  NAME
  update_downloader_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/cockatrice/src/client/network/update/client/update_downloader.cpp
  update_downloader_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/cockatrice/src
  ${CMAKE_SOURCE_DIR}/libcockatrice_network
)
cockatrice_add_test(
  NAME
  spoiler_file_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/cockatrice/src/client/network/update/card_spoiler/spoiler_file.cpp
  spoiler_file_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/cockatrice/src
)
# The installer's holder probe is Windows-only, but the wording it produces and the
# question which programs are the payload's own are plain C++ and are what a stuck user
# has to act on, so they are tested everywhere.
cockatrice_add_test(
  NAME
  holder_line_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/tools/installer-holder-probe/holder_line.cpp
  holder_line_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/tools/installer-holder-probe
)
cockatrice_add_test(
  NAME
  payload_paths_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/tools/installer-holder-probe/payload_paths.cpp
  payload_paths_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/tools/installer-holder-probe
)
cockatrice_add_test(
  NAME
  playmat_resolver_test
  SOURCES
  playmat_resolver_test.cpp
  LIBS
  libcockatrice_deck_list
  libcockatrice_utility
)
cockatrice_add_test(
  NAME
  card_art_crop_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/cockatrice/src/interface/widgets/cards/card_art_utils.cpp
  ${VERSION_STRING_CPP}
  card_art_crop_test.cpp
  LIBS
  libcockatrice_card
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/cockatrice/src
)
cockatrice_add_test(
  NAME
  server_rate_limiter_test
  SOURCES
  server_rate_limiter_test.cpp
  LIBS
  libcockatrice_utility
  LABELS
  server
)
cockatrice_add_test(
  NAME
  rate_limiter_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/servatrice/src/ratelimiter.cpp
  rate_limiter_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  LABELS
  server
)
cockatrice_add_test(
  NAME
  email_parser_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/servatrice/src/email_parser.cpp
  email_parser_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  LABELS
  server
)
cockatrice_add_test(
  NAME
  forgot_password_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/servatrice/src/forgot_password.cpp
  ${CMAKE_SOURCE_DIR}/servatrice/src/email_parser.cpp
  forgot_password_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  LABELS
  server
)
cockatrice_add_test(
  NAME
  resend_activation_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/servatrice/src/resend_activation.cpp
  ${CMAKE_SOURCE_DIR}/servatrice/src/ratelimiter.cpp
  resend_activation_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  LABELS
  server
)
cockatrice_add_test(
  NAME
  proxy_art_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/servatrice/src/proxy_art.cpp
  proxy_art_test.cpp
  LIBS
  ${COCKATRICE_QT_VERSION_NAME}::Gui
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_icon_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/servatrice/src/server_icon.cpp
  server_icon_test.cpp
  LIBS
  ${COCKATRICE_QT_VERSION_NAME}::Gui
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  LABELS
  server
)
cockatrice_add_test(
  NAME
  playmat_art_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/servatrice/src/playmat_art.cpp
  playmat_art_test.cpp
  LIBS
  ${COCKATRICE_QT_VERSION_NAME}::Gui
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  LABELS
  server
)
cockatrice_add_test(
  NAME
  account_listing_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/servatrice/src/account_listing.cpp
  account_listing_test.cpp
  LIBS
  libcockatrice_protocol
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  LABELS
  server
)
cockatrice_add_test(
  NAME
  submission_queue_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/servatrice/src/submission_queue.cpp
  ${CMAKE_SOURCE_DIR}/servatrice/src/submission_store.cpp
  ${CMAKE_SOURCE_DIR}/servatrice/src/submission_store_sql.cpp
  ${CMAKE_SOURCE_DIR}/servatrice/src/ratelimiter.cpp
  submission_queue_test.cpp
  LIBS
  libcockatrice_protocol
  EXTRA_LIBS
  Qt6::Sql
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  LABELS
  server
)
cockatrice_add_test(
  NAME
  issue_reporter_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/servatrice/src/issue_reporter.cpp
  ${CMAKE_SOURCE_DIR}/servatrice/src/ratelimiter.cpp
  issue_reporter_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  LABELS
  server
)
cockatrice_add_test(
  NAME
  forwarded_address_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/servatrice/src/forwarded_address.cpp
  forwarded_address_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  LABELS
  server
)
cockatrice_add_test(
  NAME
  trusted_sources_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/servatrice/src/trusted_sources.cpp
  trusted_sources_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_logger_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/servatrice/src/server_logger.cpp
  server_logger_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_card_counter_test
  SOURCES
  ${VERSION_STRING_CPP}
  server_card_counter_test.cpp
  LIBS
  libcockatrice_network
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_dump_zone_test
  SOURCES
  ${VERSION_STRING_CPP}
  server_dump_zone_test.cpp
  LIBS
  libcockatrice_rng
  libcockatrice_network
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_counter_test
  SOURCES
  ${VERSION_STRING_CPP}
  server_counter_test.cpp
  LIBS
  libcockatrice_network
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_developer_role_test
  NO_SANITIZE
  SOURCES
  ${VERSION_STRING_CPP}
  server_developer_role_test.cpp
  LIBS
  libcockatrice_network
  libcockatrice_rng
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_moderator_role_test
  NO_SANITIZE
  SOURCES
  ${VERSION_STRING_CPP}
  server_moderator_role_test.cpp
  LIBS
  libcockatrice_network
  libcockatrice_rng
  LABELS
  server
)
cockatrice_add_test(
  NAME
  random_reveal_test
  SOURCES
  random_reveal_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_game_join_test
  SOURCES
  server_game_join_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_shared_address_test
  SOURCES
  server_shared_address_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_forced_password_change_test
  SOURCES
  server_forced_password_change_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_liveness_test
  SOURCES
  server_liveness_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  LABELS
  server
)
if(WITH_SERVER)
  # The only test that starts a separately scheduled server process. servatrice-dev is built by the
  # servatrice subdirectory, which exists only when WITH_SERVER is on; the binary path is baked in
  # because CTest runs the test from its own working directory.
  cockatrice_add_test(
    NAME
    server_dev_smoke_test
    SOURCES
    ${VERSION_STRING_CPP}
    server_dev_smoke_test.cpp
    LIBS
    libcockatrice_network_client_remote
    LABELS
    server
    DEFINITIONS
    "SERVATRICE_DEV_BINARY=\"$<TARGET_FILE:servatrice-dev>\""
  )
  add_dependencies(server_dev_smoke_test servatrice-dev)
endif()
cockatrice_add_test(
  NAME
  client_login_status_test
  SOURCES
  ${VERSION_STRING_CPP}
  client_login_status_test.cpp
  LIBS
  libcockatrice_network_client_remote
  LABELS
  ci
)
cockatrice_add_test(
  NAME
  reconnect_policy_test
  SOURCES
  reconnect_policy_test.cpp
  LIBS
  libcockatrice_network_client_abstract
  LABELS
  ci
)
# The local game runs one client and one server in the same process.
# Either of them can be destroyed first; the survivor has to stay usable.
cockatrice_add_test(
  NAME
  local_client_lifetime_test
  SOURCES
  ${VERSION_STRING_CPP}
  local_client_lifetime_test.cpp
  LIBS
  libcockatrice_network
  LABELS
  ci
)
cockatrice_add_test(
  NAME
  server_commander_client_gate_test
  SOURCES
  server_commander_client_gate_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_prerelease_event_test
  SOURCES
  server_prerelease_event_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_prerelease_results_test
  SOURCES
  server_prerelease_results_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_prerelease_deck_test
  SOURCES
  server_prerelease_deck_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_public_submissions_test
  SOURCES
  server_public_submissions_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_room_channels_test
  SOURCES
  server_room_channels_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_swiss_test
  SOURCES
  server_swiss_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_draft_test
  SOURCES
  server_draft_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_swiss_pods_test
  SOURCES
  server_swiss_pods_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_draft_event_test
  SOURCES
  server_draft_event_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_prerelease_pool_test
  SOURCES
  server_prerelease_pool_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_prerelease_store_test
  SOURCES
  server_prerelease_store_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_pack_collation_test
  SOURCES
  server_pack_collation_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  DEFINITIONS
  COCKATRICE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_test_players_test
  SOURCES
  server_test_players_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)
cockatrice_add_test(
  NAME
  keyword_status_test
  SOURCES
  keyword_status_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)
cockatrice_add_test(
  NAME
  server_card_support_batch_test
  SOURCES
  server_card_support_batch_test.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)
cockatrice_add_test(
  NAME
  servatrice_in_memory_database_test
  SOURCES
  servatrice_in_memory_database_test.cpp
  LIBS
  libcockatrice_server_dev
  LABELS
  server
)

cockatrice_add_test(
  NAME
  private_chat_paging_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/servatrice/src/private_chat_paging.cpp
  private_chat_paging_test.cpp
  LIBS
  libcockatrice_protocol
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  LABELS
  server
)
cockatrice_add_test(
  NAME
  latency_tracker_test
  SOURCES
  ${VERSION_STRING_CPP}
  latency_tracker_test.cpp
  LIBS
  libcockatrice_network
  LABELS
  server
)
cockatrice_add_test(
  NAME
  lag_monitor_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/cockatrice/src/client/lag_monitor.cpp
  lag_monitor_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/cockatrice/src
)
cockatrice_add_test(
  NAME
  release_notes_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/cockatrice/src/client/network/update/client/release_notes.cpp
  release_notes_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/cockatrice/src
)
cockatrice_add_test(
  NAME
  metrics_registry_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/servatrice/src/metrics_registry.cpp
  metrics_registry_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  LABELS
  server
)
cockatrice_add_test(
  NAME
  card_update_progress_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/cockatrice/src/interface/card_database_update/card_update_progress.cpp
  card_update_progress_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/cockatrice/src
)
cockatrice_add_test(
  NAME
  font_config_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/cockatrice/src/interface/theme_config.cpp
  font_config_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/cockatrice/src
)
cockatrice_add_test(
  NAME
  game_creation_options_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/cockatrice/src/interface/widgets/game_hosting/game_creation_options.cpp
  game_creation_options_test.cpp
  LIBS
  libcockatrice_interfaces
  libcockatrice_protocol
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/cockatrice/src
)
cockatrice_add_test(
  NAME
  create_game_form_widget_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/cockatrice/src/interface/widgets/game_hosting/create_game_form_widget.cpp
  ${CMAKE_SOURCE_DIR}/cockatrice/src/interface/widgets/game_hosting/game_creation_options.cpp
  create_game_form_widget_test.cpp
  LIBS
  libcockatrice_interfaces
  libcockatrice_protocol
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/cockatrice/src
)
cockatrice_add_test(
  NAME
  deck_hash_performance_test
  SOURCES
  deck_hash_performance_test.cpp
  LIBS
  libcockatrice_deck_list
  libcockatrice_utility
  LABELS
  bench
)

cockatrice_add_test(
  NAME
  deck_diff_test
  SOURCES
  deck_diff_test.cpp
  LIBS
  libcockatrice_deck_list
  libcockatrice_utility
)
cockatrice_add_test(
  NAME
  deck_content_hash_test
  SOURCES
  deck_content_hash_test.cpp
  LIBS
  libcockatrice_deck_list
  libcockatrice_utility
)
cockatrice_add_test(
  NAME
  deck_sync_profile_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/cockatrice/src/interface/deck_sync/deck_sync_profile.cpp
  deck_sync_profile_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/cockatrice/src/interface/deck_sync
)
cockatrice_add_test(
  NAME
  deck_sync_sidecar_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/cockatrice/src/interface/deck_sync/deck_sync_sidecar.cpp
  deck_sync_sidecar_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/cockatrice/src/interface/deck_sync
)

# The translation loader test compiles a .qm fixture, which needs lrelease from Qt Linguist.
if(TARGET Qt6::lrelease)
  set(TRANSLATION_LOADER_TEST_QM "${CMAKE_CURRENT_BINARY_DIR}/translation_loader_test_de.qm")
  add_custom_command(
    OUTPUT "${TRANSLATION_LOADER_TEST_QM}"
    COMMAND Qt6::lrelease "${CMAKE_CURRENT_SOURCE_DIR}/translation_loader_test.ts" -qm "${TRANSLATION_LOADER_TEST_QM}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/translation_loader_test.ts"
    COMMENT "Compiling translation_loader_test.ts"
  )
  add_custom_target(translation_loader_test_qm DEPENDS "${TRANSLATION_LOADER_TEST_QM}")

  cockatrice_add_test(
    NAME
    translation_loader_test
    SOURCES
    translation_loader_test.cpp
    LIBS
    libcockatrice_utility
    DEFINITIONS
    TRANSLATION_LOADER_TEST_DIR="${CMAKE_CURRENT_BINARY_DIR}"
    COCKATRICE_TRANSLATIONS_DIR="${CMAKE_SOURCE_DIR}/cockatrice/translations"
  )
  add_dependencies(translation_loader_test translation_loader_test_qm)

  # A multi-config generator (MSBuild, Xcode) puts the executable in a per-config subdirectory while
  # the .qm stays in the current binary directory, so copy the fixture next to the binary: that is the
  # layout ABuildTreeFindsTheTranslationsNextToTheExecutable is about, and the only one it finds on
  # those generators.
  add_custom_command(
    TARGET translation_loader_test
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${TRANSLATION_LOADER_TEST_QM}"
            "$<TARGET_FILE_DIR:translation_loader_test>/"
    VERBATIM
  )
endif()

# Guard must match the condition for src/single_instance_manager.cpp in cockatrice/CMakeLists.txt.
if(WITH_CLIENT)
  cockatrice_add_test(
    NAME
    moxfield_signature_spells_test
    SOURCES
    ${VERSION_STRING_CPP}
    ${CMAKE_SOURCE_DIR}/cockatrice/src/interface/deck_loader/card_node_function.cpp
    moxfield_signature_spells_test.cpp
    LIBS
    libcockatrice_card
    libcockatrice_deck_list
    INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/cockatrice/src
  )
  cockatrice_add_test(
    NAME
    single_instance_manager_test
    SOURCES
    ${CMAKE_SOURCE_DIR}/cockatrice/src/single_instance_manager.cpp
    single_instance_manager_test.cpp
    INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/cockatrice/src
    ${CMAKE_SOURCE_DIR}/libcockatrice_utility
  )
  # The installer's probe and the client build the socket name independently, and the
  # command they exchange is spelled in both places. Compiling both ends into one test is
  # what keeps them from drifting apart unnoticed: a mismatch would leave the installer
  # unable to close an instance whose window it cannot reach.
  cockatrice_add_test(
    NAME
    installer_close_server_test
    SOURCES
    ${CMAKE_SOURCE_DIR}/cockatrice/src/installer_close_server.cpp
    ${CMAKE_SOURCE_DIR}/tools/installer-holder-probe/installer_close_name.cpp
    installer_close_server_test.cpp
    INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/cockatrice/src
    ${CMAKE_SOURCE_DIR}/libcockatrice_utility
    ${CMAKE_SOURCE_DIR}/tools/installer-holder-probe
  )
  # CrashReporter is client code; DEFINITIONS keeps the test hermetic by compiling the
  # no-op path (no sentry-native headers needed) regardless of WITH_CRASH_REPORTING.
  cockatrice_add_test(
    NAME
    crash_reporter_test
    SOURCES
    ${CMAKE_SOURCE_DIR}/cockatrice/src/client/crash/crash_reporter.cpp
    crash_reporter_test.cpp
    LIBS
    libcockatrice_settings
    INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/cockatrice/src
    DEFINITIONS
    COCKATRICE_WITH_CRASH_REPORTING=0
  )
endif()

add_subdirectory(card_zone_algorithms)
add_subdirectory(carddatabase)
if(WITH_ORACLE OR WITH_CLIENT)
  add_subdirectory(deck_list_model)
  add_subdirectory(model_contract)
  add_subdirectory(settings)
endif()
add_subdirectory(deck_list_zones)
add_subdirectory(icon_assets)
add_subdirectory(loading_from_clipboard)
add_subdirectory(movecard_tests)
add_subdirectory(scenarios)
add_subdirectory(sim)
add_subdirectory(oracle)
add_subdirectory(rules)

# libcockatrice_game only exists when the client is built.
if(WITH_CLIENT)
  add_subdirectory(game)
endif()

# theme_migration_test compiles client sources, whose headers are only reachable from a client build.
if(WITH_CLIENT)
  add_subdirectory(theme_migration)
endif()

# picture_loader_benchmark links libcockatrice_settings, which only exists when
# a client/UI-capable target is being built.
if(WITH_ORACLE OR WITH_CLIENT)
  add_subdirectory(picture_loader_benchmark)
endif()

# loader_local_matching_test and deck_state_manager_test links libcockatrice_settings,
# which only exists when a client/UI-capable target is being built.
if(WITH_ORACLE OR WITH_CLIENT)
  set(SETTINGS_SOURCES
      ${CMAKE_SOURCE_DIR}/cockatrice/src/client/network/update/client/release_channel.cpp
      ${CMAKE_SOURCE_DIR}/cockatrice/src/client/settings/cache_settings.cpp
      ${CMAKE_SOURCE_DIR}/cockatrice/src/client/settings/card_counter_settings.cpp
      ${CMAKE_SOURCE_DIR}/cockatrice/src/client/settings/shortcuts_settings.cpp
      ${VERSION_STRING_CPP}
  )
  set(SETTINGS_LIBS libcockatrice_network libcockatrice_settings)
  set(SETTINGS_INCLUDE_DIRS ${CMAKE_SOURCE_DIR}/cockatrice/src)

  cockatrice_add_test(
    NAME
    loader_local_matching_test
    SOURCES
    ${CMAKE_SOURCE_DIR}/cockatrice/src/interface/card_picture_loader/card_picture_loader_local.cpp
    ${SETTINGS_SOURCES}
    loader_local_matching_test.cpp
    LIBS
    ${SETTINGS_LIBS}
    INCLUDE_DIRS
    ${SETTINGS_INCLUDE_DIRS}
  )
  cockatrice_add_test(
    NAME
    deck_state_manager_test
    SOURCES
    ${CMAKE_SOURCE_DIR}/cockatrice/src/interface/widgets/deck_editor/deck_state_manager.cpp
    ${SETTINGS_SOURCES}
    deck_state_manager_test.cpp
    LIBS
    libcockatrice_card
    libcockatrice_deck_list
    libcockatrice_models
    libcockatrice_utility
    ${SETTINGS_LIBS}
    INCLUDE_DIRS
    ${SETTINGS_INCLUDE_DIRS}
  )
endif()

# --- Protocol number registry guard ----------------------------------------------
# Fails on duplicate extension numbers per extendee and duplicate enum values. Pure CMake, so
# it needs no compiler step. Numbers in use are listed in docs/proto-registry.md, which is generated.
add_test(
  NAME proto_numbers_test
  COMMAND ${CMAKE_COMMAND} -DPROTO_DIR=${PROJECT_SOURCE_DIR}/libcockatrice_protocol -P
          ${CMAKE_CURRENT_SOURCE_DIR}/protocol/check_proto_numbers.cmake
)
set_tests_properties(proto_numbers_test PROPERTIES LABELS ci TIMEOUT 60)

# Fails when docs/proto-registry.md no longer matches the .proto files.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  add_test(NAME proto_registry_test COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/scripts/gen_proto_registry.py
                                            --check
  )
  set_tests_properties(proto_registry_test PROPERTIES LABELS ci TIMEOUT 60)
endif()

cockatrice_add_test(
  NAME
  external_deck_fetcher_test
  SOURCES
  ${CMAKE_SOURCE_DIR}/servatrice/src/external_deck_fetcher.cpp
  ${CMAKE_SOURCE_DIR}/servatrice/src/ratelimiter.cpp
  external_deck_fetcher_test.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  DEFINITIONS
  DECK_SYNC_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/deck-sync"
  LABELS
  server
)
