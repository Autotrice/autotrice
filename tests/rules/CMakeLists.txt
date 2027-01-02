if(COCKATRICE_TEST_PRECOMPILE_HEADERS)
  cockatrice_add_test_pch(
    cockatrice_pch_rules_tests HEADERS "${CMAKE_SOURCE_DIR}/cmake/pch/rules_test_pch.h" LIBS libcockatrice_rules
    ${TEST_QT_MODULES}
  )
endif()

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

# Every other *_test.cpp here is a test named after its file, linked into grouped executables (rules_std_suite_0..7): to
# add one, just add the file. A test with non-standard sources, a different name, libs or properties gets an explicit
# block below. The glob skips every file that a block names (comments do not count) and the grouped suites' files, so
# there is no exclude list to keep up to date.
file(GLOB rules_test_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*_test.cpp)
set(RULES_STANDARD_TESTS)
foreach(rules_test_source IN LISTS rules_test_sources)
  get_filename_component(rules_test ${rules_test_source} NAME_WE)
  list(APPEND RULES_STANDARD_TESTS ${rules_test})
endforeach()

file(READ ${CMAKE_CURRENT_LIST_FILE} rules_explicit_blocks)
string(REGEX REPLACE "#[^\n]*" "" rules_explicit_blocks "${rules_explicit_blocks}")
string(REGEX MATCHALL "[A-Za-z0-9_]+_test\\.cpp" rules_explicit_sources "${rules_explicit_blocks}")
string(REPLACE ".cpp" "" rules_explicit_tests "${rules_explicit_sources}")
list(REMOVE_ITEM RULES_STANDARD_TESTS ${RULES_GROUPED_TESTS} ${rules_explicit_tests})

cockatrice_add_grouped_tests(
  PREFIX
  rules_std_suite
  BUCKETS
  8
  TESTS
  ${RULES_STANDARD_TESTS}
  LIBS
  libcockatrice_rules
)

# Explicit blocks.
# One source per line, in alphabetical order: add a new file on its own line. Registering the name a second time is an error.
cockatrice_add_test(
  NAME card_script_test
  SOURCES
    card_script_test.cpp
    t8_004_amount_and_count_reader_count_forms_part_test.cpp
    t8_006_replacement_bodies_smaller_keys_part_3_of_test.cpp
    t8_007_replacement_bodies_damagedone_part_1_of_2_test.cpp
    t8_011_for_each_loop_bodies_smaller_keys_part_test.cpp
    t8_012_effect_memory_remembered_and_imprinted_produce_test.cpp
    t8_013_replacement_bodies_damagedone_part_2_of_2_test.cpp
    t8_014_zone_move_options_smaller_keys_part_2_test.cpp
    t8_029_player_choices_small_single_effect_pieces_1_test.cpp
    t8_041_replacement_bodies_smaller_keys_part_1_of_test.cpp
    t8_054_granted_abilities_small_single_effect_pieces_1_test.cpp
    t8_057_cast_and_cost_statics_remaining_forms_alternat_test.cpp
    t8_062_player_choices_small_single_effect_pieces_2_test.cpp
    t8_063_step_sequencing_small_single_effect_pieces_del_test.cpp
    t8_064_acting_player_reader_controller_and_owner_word_test.cpp
    t8_065_acting_player_reader_controller_test.cpp
    t8_066_card_and_player_filters_small_single_effect_test.cpp
    t8_070_rest_of_let_targeting_valid_params_and_test.cpp
    t8_077_acting_player_reader_payer_test.cpp
    t8_082_zone_move_options_withcounterstype_test.cpp
    t8_083_durations_small_single_effect_pieces_when_the_test.cpp
    t8_084_acting_player_reader_definedplayer_test.cpp
    t8_085_acting_player_reader_chooser_test.cpp
    t8_089_condition_gates_conditiondefined_test.cpp
    t8_090_shared_target_keys_withtotalcmc_test.cpp
    t8_091_zone_move_options_gaincontrol_test.cpp
    t8_096_amounts_and_counting_small_single_effect_piece_test.cpp
    t8_103_zone_move_options_ateot_test.cpp
    t8_104_card_valued_references_definedcards_test.cpp
    t8_107_card_valued_references_choices_test.cpp
    t8_109_combat_static_whose_gate_or_selector_the_test.cpp
    t8_111_rest_of_triggered_mana_abilities_tapsformana_b_test.cpp
    t8_114_effect_options_small_single_effect_pieces_2_test.cpp
    t8_117_selector_superlatives_greatest_cardtypes_diffe_test.cpp
    t8_119_key_valid_param_across_1_effects_test.cpp
    t8_120_shared_target_keys_targettype_test.cpp
    t8_121_cast_and_cost_statics_remaining_forms_smaller_test.cpp
    t8_123_for_each_loop_bodies_validcards_test.cpp
    t8_124_key_duration_param_across_4_effects_test.cpp
    t8_127_card_valued_references_choicezone_test.cpp
    t8_130_rest_of_zone_moves_5_small_support_test.cpp
    t8_131_key_destaltsvar_param_across_1_effects_test.cpp
    t8_135_rest_of_player_property_filters_controls_an_test.cpp
    t8_136_zone_move_options_attacking_test.cpp
    t8_139_rest_of_mana_ability_predicates_on_a_test.cpp
    t8_141_other_static_modes_3_small_support_check_test.cpp
    t8_142_other_amounts_3_small_support_check_pieces_test.cpp
    t8_144_combined_mode_continuous_cantattack_cantblock_test.cpp
    t8_145_trigger_valid_forms_not_read_test.cpp
    t8_147_key_triggerzones_trigger_zone_across_5_effects_test.cpp
    t8_149_choose_the_copy_source_from_a_pool_test.cpp
    t8_153_cast_and_cost_statics_remaining_forms_cantbeca_test.cpp
    t8_156_history_this_turn_3_small_support_check_test.cpp
    t8_159_key_validafterstack_param_across_3_effects_test.cpp
    t8_160_rest_of_effect_keys_unread_effectowner_unique_test.cpp
    t8_161_key_copyforeachcantarget_param_across_1_effect_test.cpp
    t8_162_zone_move_options_changetype_spec_test.cpp
    t8_163_trigger_event_objects_small_single_effect_piec_test.cpp
    t8_166_zone_move_options_zone_test.cpp
    t8_168_card_valued_references_clonetarget_test.cpp
    t8_169_key_repeattargeted_param_across_1_effects_test.cpp
    t8_171_key_allvalid_param_across_2_effects_test.cpp
    t8_173_key_repeattypesfrom_param_across_1_effects_test.cpp
    t8_177_key_validcards_param_across_2_effects_test.cpp
    t8_179_cost_parts_smaller_keys_test.cpp
    t8_183_copypermanent_subjects_spec_test.cpp
    t8_189_x_binding_in_mana_value_tests_test.cpp
    t8_190_x_binding_in_power_and_toughness_tests_test.cpp
    t8_191_x_binding_in_trigger_filters_test.cpp
    t8_192_attacking_a_named_player_test.cpp
    t8_193_blocking_and_blocked_by_the_source_test.cpp
    t8_197_player_filters_test.cpp
    t8_205_zone_move_and_sacrifice_options_test.cpp
    t8_207_spawner_subjects_test.cpp
    t8_210_triggered_players_in_piles_and_bookkeeping_test.cpp
    t8_211_regeneration_cost_reduction_play_and_copy_choi_test.cpp
    t8_214_remaining_single_options_test.cpp
    t8_215_zone_words_on_statics_and_effects_zone_p1_test.cpp
    t8_216_zone_words_on_statics_and_effects_zone_p2_test.cpp
    t8_217_zone_words_on_statics_and_effects_zone_p3_test.cpp
    t8_218_zone_words_on_statics_and_effects_zone_p4_test.cpp
    t8_228_trigger_parameters_player_filters_and_decider_p3_test.cpp
    t8_230_cast_and_cost_statics_remaining_forms_reducec_p1_test.cpp
    t8_232_cast_and_cost_statics_remaining_forms_reducec_p3_test.cpp
    t8_233_cast_and_cost_statics_remaining_forms_reducec_p4_test.cpp
    t8_234_selector_terms_x_binding_combat_groups_shares_p1_test.cpp
    t8_235_selector_terms_x_binding_combat_groups_shares_p2_test.cpp
    t8_236_selector_terms_x_binding_combat_groups_shares_p3_test.cpp
    t8_237_shares_p4_parse_test.cpp
    t8_238_selector_terms_x_binding_combat_groups_shares_p5_test.cpp
    t8_246_trigger_parameters_smaller_keys_part_1_of_p1_test.cpp
    t8_247_trigger_parameters_smaller_keys_part_1_of_p2_test.cpp
    t8_248_trigger_parameters_smaller_keys_part_1_of_p3_test.cpp
    t8_258_amount_and_count_reader_count_forms_part_p2_test.cpp
    t8_260_amount_and_count_reader_count_forms_part_p4_test.cpp
    t8_261_amount_and_count_reader_count_forms_part_p5_test.cpp
    t8_262_for_each_loop_bodies_amounts_expr_p1_test.cpp
    t8_263_for_each_loop_bodies_amounts_expr_p2_test.cpp
    t8_264_for_each_loop_bodies_amounts_expr_p3_test.cpp
    t8_265_for_each_loop_bodies_amounts_expr_p4_test.cpp
    t8_266_for_each_loop_bodies_amounts_expr_p5_test.cpp
    t8_268_effect_memory_remembered_and_imprinted_produc_p2_test.cpp
    t8_270_effect_memory_remembered_and_imprinted_produc_p4_test.cpp
    t8_271_trigger_parameters_static_p1_test.cpp
    t8_272_trigger_parameters_static_p2_test.cpp
    t8_273_trigger_parameters_static_p3_test.cpp
    t8_274_card_valued_references_smaller_keys_part_1_p1_test.cpp
    t8_275_card_valued_references_smaller_keys_part_1_p2_test.cpp
    t8_276_card_valued_references_smaller_keys_part_1_p3_test.cpp
    t8_278_card_valued_references_smaller_keys_part_1_p5_test.cpp
    t8_280_static_abilities_small_single_effect_pieces_1_p2_test.cpp
    t8_283_card_valued_references_smaller_keys_part_2_p1_test.cpp
    t8_284_card_valued_references_smaller_keys_part_2_p2_test.cpp
    t8_285_card_valued_references_smaller_keys_part_2_p3_test.cpp
    t8_288_shared_target_keys_smaller_keys_part_2_p1_test.cpp
    t8_290_shared_target_keys_smaller_keys_part_2_p3_test.cpp
    t8_291_amount_and_count_reader_smaller_keys_part_p1_test.cpp
    t8_292_amount_and_count_reader_smaller_keys_part_p2_test.cpp
    t8_293_amount_and_count_reader_smaller_keys_part_p3_test.cpp
    t8_296_amount_and_count_reader_smaller_keys_part_p1_v2_test.cpp
    t8_297_amount_and_count_reader_smaller_keys_part_p2_test.cpp
    t8_298_amount_and_count_reader_smaller_keys_part_p3_test.cpp
    t8_302_trigger_parameters_smaller_keys_part_2_of_p3_test.cpp
    t8_303_trigger_parameters_smaller_keys_part_2_of_p4_test.cpp
    t8_304_trigger_parameters_smaller_keys_part_2_of_p5_test.cpp
    t8_305_zone_words_on_statics_and_effects_zone_p1_test.cpp
    t8_306_zone_words_on_statics_and_effects_zone_p2_test.cpp
    t8_307_zone_words_on_statics_and_effects_zone_p3_test.cpp
    t8_309_continuous_static_keys_keys_part_2_of_p1_test.cpp
    t8_310_continuous_static_keys_keys_part_2_of_p2_test.cpp
    t8_311_continuous_static_keys_keys_part_2_of_p3_test.cpp
    t8_312_continuous_static_keys_keys_part_2_of_p4_test.cpp
    t8_313_continuous_static_keys_keys_part_1_of_p1_test.cpp
    t8_315_continuous_static_keys_keys_part_1_of_p3_test.cpp
    t8_326_amount_and_count_reader_count_forms_part_p5_test.cpp
    t8_331_effect_memory_remembered_and_imprinted_rememb_p2_test.cpp
    t8_332_effect_memory_remembered_and_imprinted_rememb_p3_test.cpp
    t8_336_effect_memory_remembered_and_imprinted_produc_p2_test.cpp
    t8_339_replacement_bodies_draw_p1_test.cpp
    t8_341_replacement_bodies_draw_p3_test.cpp
    t8_342_card_valued_references_part3_p1_test.cpp
    t8_343_card_valued_references_part3_p2_test.cpp
    t8_349_condition_gates_smaller_keys_p3_test.cpp
    t8_350_condition_gates_smaller_keys_p4_test.cpp
    t8_351_for_each_loop_bodies_smaller_keys_part_p1_test.cpp
    t8_352_for_each_loop_bodies_smaller_keys_part_p2_test.cpp
    t8_353_for_each_loop_bodies_smaller_keys_part_p3_test.cpp
    t8_354_for_each_loop_bodies_smaller_keys_part_p4_test.cpp
    t8_356_continuous_static_keys_keys_part_3_of_p1_test.cpp
    t8_357_continuous_static_keys_keys_part_3_of_p2_test.cpp
    t8_359_continuous_static_keys_keys_part_3_of_p4_test.cpp
    t8_367_card_valued_references_choosecard_forms_p1_test.cpp
    t8_368_card_valued_references_choosecard_forms_p2_test.cpp
    t8_369_card_valued_references_choosecard_forms_p3_test.cpp
    t8_373_effect_memory_remembered_and_imprinted_rememb_p1_test.cpp
    t8_374_effect_memory_remembered_and_imprinted_rememb_p2_test.cpp
    t8_379_trigger_parameters_game_long_counter_p1_test.cpp
    t8_382_static_abilities_small_single_effect_pieces_3_p1_test.cpp
    t8_384_condition_gates_branches_p1_test.cpp
    t8_385_condition_gates_branches_p2_test.cpp
    t8_387_acting_player_reader_defined_p2_test.cpp
    t8_388_for_each_loop_bodies_defined_p1_test.cpp
    t8_389_for_each_loop_bodies_defined_p2_test.cpp
    t8_392_shared_target_keys_smaller_keys_part_1_p1_test.cpp
    t8_393_shared_target_keys_smaller_keys_part_1_p2_test.cpp
    t8_394_shared_target_keys_smaller_keys_part_1_p3_test.cpp
    t8_395_keyword_forms_protection_p1_test.cpp
    t8_396_keyword_forms_protection_p2_test.cpp
    t8_397_condition_gates_condition_p1_test.cpp
    t8_398_condition_gates_condition_p2_test.cpp
    t8_399_condition_gates_condition_p3_test.cpp
    t8_409_destroy_and_counter_replacements_test.cpp
    t8_423_counts_read_from_the_spell_or_a_test.cpp
    t8_429_one_off_effect_types_and_keywords_test.cpp
    t8_433_triggered_mana_with_side_effects_test.cpp
    t8_435_memory_cleared_numbers_and_reflected_mana_test.cpp
    t8_442_single_effect_options_test.cpp
    t8_448_references_to_sacrificed_returned_or_chosen_ca_test.cpp
    t8_449_durations_and_effect_bookkeeping_test.cpp
    t8_450_cant_statics_and_small_choice_keys_test.cpp
    t8_453_x_binding_in_power_toughness_and_mana_test.cpp
    t8_454_attacker_and_blocker_relation_words_test.cpp
    t8_463_later_steps_that_check_a_remembered_card_test.cpp
    t8_491_combat_words_inside_card_loops_test.cpp
    t8_495_casting_with_blitz_or_surge_from_other_test.cpp
    t8_519_four_one_card_loop_and_choice_pieces_test.cpp
    t8_522_attack_triggers_battle_cry_annihilator_afflict_test.cpp
    t8_523_cast_and_damage_triggers_ingest_extort_increme_test.cpp
    t8_595_selector_words_and_target_shapes_test.cpp
    t8_596_small_triggers_statics_and_costs_test.cpp
    t8_599_loop_amounts_and_remembered_objects_in_loops_test.cpp
    t8_604_who_chooses_controls_or_is_named_on_test.cpp
    t8_605_conditions_and_amounts_read_after_an_earlier_test.cpp
    t8_608_optional_prompts_after_an_earlier_step_test.cpp
    t8_612_zone_change_counter_life_untap_and_phase_test.cpp
    t8_615_cast_restrictions_and_permissions_in_statics_test.cpp
    t8_618_attach_on_creation_and_attach_choices_test.cpp
    t8_624_zone_parameters_on_effects_test.cpp
    t8_632_player_filters_and_player_counts_test.cpp
    t8_633_x_binding_in_value_comparisons_test.cpp
    t8_634_combat_relation_and_history_selectors_test.cpp
    t8_637_prevention_counter_and_destroy_replacements_test.cpp
    t8_639_repeat_loop_bodies_and_previous_pass_reads_test.cpp
    t8_640_loop_memory_and_defined_cards_test.cpp
    t8_642_continuous_statics_and_trigger_doubling_test.cpp
    t8_644_controller_and_payer_readers_test.cpp
    t8_645_triggered_and_chosen_card_references_test.cpp
    t8_647_damage_and_prevention_replacements_extra_bodie_test.cpp
    t8_649_attack_and_block_relation_selectors_test.cpp
    t8_652_extra_costs_test.cpp
    t8_653_control_change_endings_and_new_controllers_test.cpp
    t8_655_static_grants_and_cost_statics_test.cpp
    t8_656_trigger_filters_and_parameters_test.cpp
    t8_657_player_filters_and_player_counts_test.cpp
    t8_658_acting_player_and_payer_parameters_test.cpp
    t8_665_choice_values_read_from_defined_objects_test.cpp
    t8_666_repeat_loop_bodies_and_passes_test.cpp
    t8_667_conditions_read_after_an_earlier_effect_test.cpp
    t8_674_remembering_results_of_effects_test.cpp
    t8_678_prompts_after_an_earlier_effect_test.cpp
    t8_679_conditions_branches_and_amounts_after_an_earli_test.cpp
    t8_693_cast_play_and_cost_statics_test.cpp
    t8_698_loop_replan_spec_test.cpp
    t8_700_sel_history_part_2_test.cpp
    t8_702_set_constraint_part_2_test.cpp
    t8_704_repl_draw_test.cpp
    t8_706_rem_producers_part_1_test.cpp
    t8_708_after_effect_part_1_test.cpp
    t8_710_counter_forms_part_1_test.cpp
    t8_712_cost_evidence_forage_test.cpp
    t8_724b_control_player_defined_test.cpp
    t8_728_sel_player_superlatives_test.cpp
    t8_730_static_spell_ability_property_words_test.cpp
    t8_731_sel_trigger_event_references_test.cpp
    t8_747_trigger_player_filter_values_test.cpp
    t8_749_choosenumber_guess_family_test.cpp
    t8_750_change_text_keys_test.cpp
    t8_754_speed_test.cpp
    t8_769_play_source_any_supported_test.cpp
    t8_775_drainmana_activateability_spec_test.cpp
    t8_794_static_keyword_text_forms_test.cpp
    t8_797_animate_triggered_spell_subject_test.cpp
    t8_802_after_effect_results_prompts_test.cpp
    t8_804_keyword_forms_protection_enchant_readahead_test.cpp
    t8_805_trigger_modes_and_event_params_test.cpp
    t8_806_single_card_and_player_reader_words_test.cpp
    t8_808_draw_ability_mana_restriction_test.cpp
    t8_814_zone_move_enters_attached_attacking_controlled_test.cpp
    t8_819_repeat_each_params_and_remembered_state_test.cpp
    t8_822_choosenumber_keys_test.cpp
    t8_823_choose_card_source_type_keys_test.cpp
    t8_824_chosen_player_readers_test.cpp
    t8_825_putcounter_targets_and_split_keys_test.cpp
    t8_831_damagedone_odd_bodies_test.cpp
    t8_837_mana_production_words_test.cpp
    t8_843_continuous_param_keys_test.cpp
    t8_844_player_and_count_words_test.cpp
    t8_850_sac_x_self_gate_test.cpp
    t8_907_changezone_defined_you_unless_payer_test.cpp
    t8_960_sokrates_granted_damage_replacement_test.cpp
    t8_968_championed_trigger_mode_test.cpp
    t8_carry_phase_static_delayed_trigger_test.cpp
  LIBS libcockatrice_rules
)
# These read docs/ or the source tree; give them the tree root so they find it from any working directory.
set_source_files_properties(
  doc_citations_test.cpp face_cache_contents_test.cpp primitives_guard_test.cpp refusal_guard_test.cpp
  link_param_guard_test.cpp facedown_name_guard_test.cpp
  PROPERTIES COMPILE_DEFINITIONS "COCKATRICE_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\""
)
cockatrice_add_test(NAME face_cache_contents_test SOURCES face_cache_contents_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME primitives_guard_test SOURCES primitives_guard_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME refusal_guard_test SOURCES refusal_guard_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME selector_script_params_test SOURCES selector_script_params_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME keyword_registry_test SOURCES keyword_registry_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME link_builder_test SOURCES link_builder_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME link_spec_test SOURCES link_spec_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME facedown_name_guard_test SOURCES facedown_name_guard_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME link_param_guard_test SOURCES link_param_guard_test.cpp LIBS libcockatrice_rules)
cockatrice_add_test(NAME doc_citations_test SOURCES doc_citations_test.cpp LIBS libcockatrice_rules)
# Tests that read real card scripts from FORGE_CARDSFOLDER.
add_subdirectory(corpus)
