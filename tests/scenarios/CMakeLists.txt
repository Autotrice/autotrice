# Data-driven scenarios (tests/scenarios/*.json) played in-process against the real game code and Forge scripts.
# Skips without FORGE_CARDSFOLDER; verify.sh sets VERIFY_STRICT=1 so a skip is a failure there.
file(GLOB_RECURSE scenario_files CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.json)
if(NOT scenario_files)
  message(FATAL_ERROR "No scenario files (*.json) under ${CMAKE_CURRENT_SOURCE_DIR}: no played scenario would be tested")
endif()

# The scenarios are read from the source tree: give the runner the tree root so it finds them from any working directory
# (a relative __FILE__, as with CCACHE_BASEDIR, would resolve against the folder CTest lists the tests from).
set_source_files_properties(
  scenario_runner.cpp PROPERTIES COMPILE_DEFINITIONS "COCKATRICE_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\""
)
cockatrice_add_test(
  NAME
  scenario_runner
  SOURCES
  scenario_runner.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)

# CTest gets its list of scenarios when the runner is linked, so a new or changed file has to link it again.
set_target_properties(scenario_runner PROPERTIES LINK_DEPENDS "${scenario_files}")

# Fails when found/ holds more xfails of a category than xfail_baseline.txt allows. Needs no card scripts.
set_source_files_properties(
  xfail_ratchet_test.cpp PROPERTIES COMPILE_DEFINITIONS "COCKATRICE_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\""
)
cockatrice_add_test(NAME xfail_ratchet_test SOURCES xfail_ratchet_test.cpp)
