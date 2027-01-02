if(COCKATRICE_TEST_PRECOMPILE_HEADERS)
  cockatrice_add_test_pch(
    cockatrice_pch_movecard_tests
    HEADERS
    "${CMAKE_SOURCE_DIR}/cmake/pch/movecard_test_pch.h"
    LIBS
    libcockatrice_network_server_remote
    libcockatrice_rng
    libcockatrice_server_dev
    ${TEST_QT_MODULES}
  )
endif()

# Every *_test.cpp here is a test named after its file, with the standard server libs, built into a grouped program
# movecard_suite_N: to add one, just add the file. No list needs an edit. Name its suite after the file's subject if
# you can: two files may share a suite name, but it costs a bucket slot (see cockatrice_add_grouped_tests). To build
# one file as a program of its own, configure with -DCOCKATRICE_GROUP_TESTS=OFF.
# A test with non-standard sources/libs/properties gets an explicit cockatrice_add_test block below, and its name
# goes in the REMOVE_ITEM line. A timed test (*_perf_test and the like) also needs such a block: it is compiled and run
# on its own.
file(GLOB movecard_test_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*_test.cpp)
set(MOVECARD_STANDARD_TESTS)
foreach(movecard_test_source IN LISTS movecard_test_sources)
  get_filename_component(movecard_test ${movecard_test_source} NAME_WE)
  list(APPEND MOVECARD_STANDARD_TESTS ${movecard_test})
endforeach()
list(REMOVE_ITEM MOVECARD_STANDARD_TESTS gap_queue_test rules_recompute_perf_test t8_832_gainlife_cause_test
     t8_850_connive_multi_subject_test
)
list(FILTER MOVECARD_STANDARD_TESTS EXCLUDE REGEX "(_perf_test|_performance_test|benchmark)")
list(SORT MOVECARD_STANDARD_TESTS)

# The test doubles most tests share (movecard_test_fixture.h), compiled once. Tests that don't use them pull nothing.
add_library(movecard_test_fixture STATIC ${CMAKE_CURRENT_SOURCE_DIR}/movecard_test_fixture.cpp)
target_link_libraries(
  movecard_test_fixture PUBLIC libcockatrice_network_server_remote libcockatrice_rng libcockatrice_server_dev
                               ${TEST_QT_MODULES} ${GTEST_BOTH_LIBRARIES}
)
target_compile_options(movecard_test_fixture PRIVATE ${COCKATRICE_TEST_OPTIMIZATION})
set_target_properties(movecard_test_fixture PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
if(NOT GTEST_FOUND)
  add_dependencies(movecard_test_fixture gtest)
endif()

# These tests read the sources; give them the tree root so they work from any working directory (a relative __FILE__
# would resolve against ctest's cwd, build/tests/movecard_tests).
set_source_files_properties(
  automated_move_guard_test.cpp block_guard_test.cpp direction_seat_order_test.cpp facedown_identity_test.cpp
  gap_guard_test.cpp
  keyword_damage_guard_test.cpp loss_point_test.cpp object_gone_resolution_test.cpp one_draw_path_test.cpp
  phasing_gate_test.cpp board_shared_guard_test.cpp eval_cache_key_guard_test.cpp
  serial_identity_guard_test.cpp
  server_game_fanout_test.cpp
  replacement_gate_retire_test.cpp sba_lethal_damage_test.cpp
  t8_951_manifest_targeted_players_choose_from_hand_test.cpp
  fix_4374_move_intent_test.cpp
  fix_4646_planning_guard_test.cpp
  zero_amount_guard_test.cpp
  undo_authority_guard_test.cpp
  PROPERTIES COMPILE_DEFINITIONS "COCKATRICE_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\""
)

# Compiled once and added to each test executable as an object (one definition of `rng`).
add_library(movecard_rng_obj OBJECT ${CMAKE_CURRENT_SOURCE_DIR}/movecard_rng.cpp)
target_link_libraries(movecard_rng_obj PRIVATE libcockatrice_rng)
set_target_properties(movecard_rng_obj PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)

# Its own program: it checks time limits, so it is compiled and run on its own (see cockatrice_add_test).
cockatrice_add_test(
  NAME
  rules_recompute_perf_test
  SOURCES
  rules_recompute_perf_test.cpp
  $<TARGET_OBJECTS:movecard_rng_obj>
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)

# A program of its own, with the shared `rng` object.
cockatrice_add_test(
  NAME
  t8_832_gainlife_cause_test
  SOURCES
  t8_832_gainlife_cause_test.cpp
  $<TARGET_OBJECTS:movecard_rng_obj>
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)

cockatrice_add_test(
  NAME
  t8_850_connive_multi_subject_test
  SOURCES
  t8_850_connive_multi_subject_test.cpp
  $<TARGET_OBJECTS:movecard_rng_obj>
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)

cockatrice_add_grouped_tests(
  PREFIX
  movecard_suite
  BUCKETS
  24
  LABELS
  server
  TESTS
  ${MOVECARD_STANDARD_TESTS}
  SHARED_SOURCES
  $<TARGET_OBJECTS:movecard_rng_obj>
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  movecard_test_fixture
)

cockatrice_add_test(
  NAME
  gap_queue_test
  SOURCES
  gap_queue_test.cpp
  ${CMAKE_SOURCE_DIR}/servatrice/src/submission_queue.cpp
  ${CMAKE_SOURCE_DIR}/servatrice/src/submission_store.cpp
  ${CMAKE_SOURCE_DIR}/servatrice/src/ratelimiter.cpp
  INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/servatrice/src
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)



# A file that the filters above leave out and that has no block of its own would never be built or run.
foreach(movecard_test_source IN LISTS movecard_test_sources)
  get_filename_component(movecard_test ${movecard_test_source} NAME_WE)
  if(NOT TARGET ${movecard_test})
    message(FATAL_ERROR "${movecard_test_source} is in no test program. A timed test (*_perf_test, "
                        "*_performance_test, *benchmark*) needs its own cockatrice_add_test block in "
                        "tests/movecard_tests/CMakeLists.txt, or a name that doesn't match."
    )
  endif()
endforeach()
