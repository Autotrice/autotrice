# Rules tests that read real card scripts: their real-card cases skip unless FORGE_CARDSFOLDER is set.
# Build all of them with the rules_corpus target. A new *_test.cpp here is a test named after its file.

# Its own PCH: QT_TESTCASE_BUILDDIR names the folder, so GCC rejects the one built in tests/rules.
if(COCKATRICE_TEST_PRECOMPILE_HEADERS)
  cockatrice_add_test_pch(
    cockatrice_pch_rules_corpus_tests HEADERS "${CMAKE_SOURCE_DIR}/cmake/pch/rules_test_pch.h" LIBS libcockatrice_rules
    ${TEST_QT_MODULES}
  )
endif()

# For test_helpers.h.
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/..)

# Single-file tests linked into grouped executables (rules_corpus_suite_0..1).
set(RULES_CORPUS_GROUPED_TESTS
    remove_types_static_test
    protection_choices_list_test
    static_condition_test
    commander_pairing_test
    cost_modifier_test
    keyword_grant_test
    zone_forget_targets_test
    remove_counter_up_to_support_test
    cant_prevent_static_test
    opponent_tapland_corpus_test
    control_spec_test
    copy_spec_test
    set_state_spec_test
    turn_face_down_spec_test
    flow_spec_test
    alt_cast_spec_test
    alt_cost_discard_tap_spec_test
    saga_spec_test
    changezone_num_test
    dig_until_gain_control_rules_test
    repeat_each_player_counts_parse_test
    repeat_each_pass_remembers_players_test
    triggered_player_defined_test
    reducecost_forms_spec_test
)
cockatrice_add_grouped_tests(
  PREFIX
  rules_corpus_suite
  BUCKETS
  2
  TESTS
  ${RULES_CORPUS_GROUPED_TESTS}
  LIBS
  libcockatrice_rules
)

file(GLOB rules_corpus_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*_test.cpp)
set(RULES_CORPUS_STANDARD_TESTS)
foreach(rules_test_source IN LISTS rules_corpus_sources)
  get_filename_component(rules_test ${rules_test_source} NAME_WE)
  list(APPEND RULES_CORPUS_STANDARD_TESTS ${rules_test})
endforeach()
# The grouped files, and those registered below under another target name.
list(REMOVE_ITEM RULES_CORPUS_STANDARD_TESTS ${RULES_CORPUS_GROUPED_TESTS}
     card_shape_driver
     deck_audit_driver
     registered_condition_svar_test
     t5_dig_destinations_test
     t6_static_altcost_test
)
foreach(rules_test IN LISTS RULES_CORPUS_STANDARD_TESTS)
  cockatrice_add_test(NAME ${rules_test} SOURCES ${rules_test}.cpp LIBS libcockatrice_rules)
endforeach()

# These read the source tree; give them the tree root so they find it from any working directory.
set_source_files_properties(
  card_shape_driver.cpp deck_audit_driver.cpp PROPERTIES COMPILE_DEFINITIONS
  "COCKATRICE_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\""
)
cockatrice_add_test(NAME train_t5b_dig_destinations_test SOURCES t5_dig_destinations_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME train_t6_static_altcost_test SOURCES t6_static_altcost_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME registered_condition_svar_rules_test SOURCES registered_condition_svar_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME deck_audit_driver SOURCES deck_audit_driver.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME card_shape_driver SOURCES card_shape_driver.cpp LIBS libcockatrice_rules)

add_custom_target(rules_corpus)
add_dependencies(
  rules_corpus
  alt_cast_spec_test
  alt_cost_discard_tap_spec_test
  braids_arisen_nightmare_test
  cant_prevent_static_test
  card_shape_driver
  changezone_num_test
  commander_pairing_test
  control_spec_test
  copy_spec_test
  cost_modifier_test
  deck_audit_driver
  dig_until_gain_control_rules_test
  expr_eval_test
  flow_spec_test
  forge_coverage_test
  forge_guard_test
  keyword_grant_test
  known_problems_test
  opponent_tapland_corpus_test
  protection_choices_list_test
  reducecost_forms_spec_test
  registered_condition_svar_rules_test
  remove_counter_up_to_support_test
  remove_types_static_test
  repeat_each_pass_remembers_players_test
  repeat_each_player_counts_parse_test
  saga_spec_test
  set_state_spec_test
  static_condition_test
  sylvan_library_test
  t5_static_altcost_test
  t6u_board_actions_test
  t8_016_static_abilities_small_single_effect_pieces_2_spec_test
  t8_224_condition_gates_after_api_links_p6_test
  train_t5b_dig_destinations_test
  train_t6_static_altcost_test
  triggered_player_defined_test
  turn_face_down_spec_test
  zone_forget_targets_test
)
