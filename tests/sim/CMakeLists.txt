# Suite 2: hands-off 4-player simulation (see sim_runner.cpp). Tier A (synthetic pod, clean-room scripts in
# fixtures/cardsfolder) always runs: 8 turns x 3 fixed seeds. Tier B (tests/sim/decks, real Forge scripts) runs only
# when FORGE_CARDSFOLDER is set and skips otherwise (VERIFY_STRICT=1 turns the skip into a failure).
# The decks and fixture scripts are read from the source tree: give the runner the tree root so it works from any
# working directory (a relative __FILE__ would resolve against ctest's cwd, build/tests/sim).
set_source_files_properties(
  sim_env.cpp sim_runner.cpp PROPERTIES COMPILE_DEFINITIONS "COCKATRICE_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\""
)
cockatrice_add_test(
  NAME
  sim_runner
  SOURCES
  sim_runner.cpp
  sim_driver.cpp
  sim_env.cpp
  sim_probes.cpp
  sim_scenario_emit.cpp
  LIBS
  libcockatrice_network_server_remote
  libcockatrice_rng
  libcockatrice_server_dev
  LABELS
  server
)
