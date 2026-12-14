include(${CMAKE_CURRENT_LIST_DIR}/grouped-tests.cmake)

cockatrice_add_grouped_tests(
  PREFIX
  rules_suite
  BUCKETS
  4
  TESTS
  ${RULES_GROUPED_TESTS}
  LIBS
  libcockatrice_rules
)

# Standalone rules tests (custom main, heavy/sweep targets, mismatched filenames, or shared suite names).
# New tests appended below continue to work standalone with zero merge conflicts.
cockatrice_add_test(NAME card_script_test SOURCES card_script_test.cpp LIBS libcockatrice_rules)
# Skips itself unless FORGE_CARDSFOLDER is set; see docs/forge-rules.md.
cockatrice_add_test(NAME forge_coverage_test SOURCES forge_coverage_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME valid_selector_test SOURCES valid_selector_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME play_permission_static_test SOURCES play_permission_static_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME copy_spell_controller_rules_test SOURCES copy_spell_controller_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME copy_spec_triggeredcards_test SOURCES copy_triggeredcards_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME copy_setcolor_rules_test SOURCES copy_setcolor_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME copy_types_rules_test SOURCES copy_types_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME etb_other_counter_rules_test SOURCES etb_other_counter_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME expr_eval_test SOURCES expr_eval_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME registered_condition_svar_rules_test SOURCES registered_condition_svar_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME copy_exceptions_rules_test SOURCES copy_exceptions_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME keyword_grant_param_test SOURCES keyword_grant_param_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME grant_rest_test SOURCES grant_rest_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME valid_selector_wascast_test SOURCES valid_selector_wascast_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME life_gain_replace_spec_test SOURCES life_gain_replace_spec_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME guarded_branch_spec_test SOURCES guarded_branch_spec_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME token_timed_duty_spec_test SOURCES token_timed_duty_spec_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME changezone_computed_test SOURCES changezone_computed_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME trigger_event_phase_test SOURCES trigger_event_phase_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME deck_audit_driver SOURCES deck_audit_driver.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME trigger_conditions_2_spec_test SOURCES trigger_conditions_2_spec_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME mana_convert_spec_test SOURCES mana_convert_spec_test.cpp LIBS libcockatrice_rules)
