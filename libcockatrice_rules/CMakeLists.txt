set(HEADERS libcockatrice/rules/ability_change.h libcockatrice/rules/ability_facts.h libcockatrice/rules/class_spec.h libcockatrice/rules/alt_cast_spec.h libcockatrice/rules/animate_spec.h libcockatrice/rules/attach_spec.h libcockatrice/rules/cast_number.h libcockatrice/rules/choose_spec.h
            libcockatrice/rules/card_script.h
            libcockatrice/rules/card_script_library.h libcockatrice/rules/combat_restriction.h libcockatrice/rules/attack_restrict.h libcockatrice/rules/static_condition.h
            libcockatrice/rules/commander_pairing.h libcockatrice/rules/commander_party.h libcockatrice/rules/cost.h libcockatrice/rules/cost_modifier.h
            libcockatrice/rules/control_spec.h libcockatrice/rules/copy_spec.h libcockatrice/rules/cost_payment.h libcockatrice/rules/craft_spec.h
            libcockatrice/rules/count_expr.h libcockatrice/rules/defined_spec.h libcockatrice/rules/player_spec.h libcockatrice/rules/effect_registry.h libcockatrice/rules/effects/effect_static.h libcockatrice/rules/effects/add_phase.h
            libcockatrice/rules/etb_counter.h
            libcockatrice/rules/flow_spec.h libcockatrice/rules/hand_size_static.h libcockatrice/rules/land_play_static.h libcockatrice/rules/play_permission_static.h libcockatrice/rules/untap_other_static.h libcockatrice/rules/panharmonicon_static.h libcockatrice/rules/keyword_grant.h libcockatrice/rules/block_count_grant.h libcockatrice/rules/protection_spec.h libcockatrice/rules/protection_choices.h libcockatrice/rules/ability_grant.h
            libcockatrice/rules/mana_ability.h libcockatrice/rules/memory_spec.h libcockatrice/rules/pt_static.h libcockatrice/rules/parsed_specs.h libcockatrice/rules/branch_spec.h libcockatrice/rules/planned_set_zones.h libcockatrice/rules/repeat_each.h libcockatrice/rules/replacement_spec.h libcockatrice/rules/saga_spec.h
            libcockatrice/rules/cast_restriction.h libcockatrice/rules/cant_action_static.h libcockatrice/rules/cant_attach.h libcockatrice/rules/cant_prevent_static.h libcockatrice/rules/cant_regenerate.h libcockatrice/rules/cant_target.h libcockatrice/rules/life_static.h libcockatrice/rules/lose_abilities.h libcockatrice/rules/script_support.h libcockatrice/rules/set_constraint.h libcockatrice/rules/statics/static_checks.h libcockatrice/rules/set_state_spec.h libcockatrice/rules/target_spec.h libcockatrice/rules/token_effect.h
            libcockatrice/rules/trigger_attacks.h libcockatrice/rules/trigger_mode.h libcockatrice/rules/trigger_spec.h libcockatrice/rules/trigger_spellcast.h
            libcockatrice/rules/triggers/chapter.h libcockatrice/rules/triggers/damage_done.h
            libcockatrice/rules/triggers/event_params.h libcockatrice/rules/triggers/blocks.h
            libcockatrice/rules/mana_provenance.h libcockatrice/rules/restricted_mana.h libcockatrice/rules/spell_ability_selector.h libcockatrice/rules/turn_history.h libcockatrice/rules/unless_spec.h libcockatrice/rules/gap_report.h libcockatrice/rules/valid_selector.h libcockatrice/rules/zone_move_spec.h
)

add_library(
  libcockatrice_rules STATIC ${HEADERS} libcockatrice/rules/ability_change.cpp libcockatrice/rules/ability_facts.cpp libcockatrice/rules/alt_cast_spec.cpp libcockatrice/rules/animate_spec.cpp
                             libcockatrice/rules/attach_spec.cpp libcockatrice/rules/card_script.cpp
                             libcockatrice/rules/effects/explore.cpp
                             libcockatrice/rules/card_script_library.cpp libcockatrice/rules/combat_restriction.cpp libcockatrice/rules/static_condition.cpp
                             libcockatrice/rules/commander_pairing.cpp libcockatrice/rules/commander_party.cpp libcockatrice/rules/commander_party_data.cpp libcockatrice/rules/cost.cpp libcockatrice/rules/craft_spec.cpp
                             libcockatrice/rules/effects/multiply_counter.cpp
                             libcockatrice/rules/optional_attack_cost.cpp libcockatrice/rules/effects/attack_enlist.cpp libcockatrice/rules/effects/attack_exert.cpp
                             libcockatrice/rules/cost_modifier.cpp libcockatrice/rules/count_expr.cpp libcockatrice/rules/defined_spec.cpp libcockatrice/rules/player_spec.cpp
                             libcockatrice/rules/control_spec.cpp libcockatrice/rules/copy_spec.cpp
                             libcockatrice/rules/effects/amass.cpp libcockatrice/rules/effects/assimilate.cpp libcockatrice/rules/effects/protection.cpp
                             libcockatrice/rules/effects/manifest.cpp
                             libcockatrice/rules/cost_payment.cpp
                             libcockatrice/rules/effect_registry.cpp libcockatrice/rules/effects/animate.cpp libcockatrice/rules/effects/attach.cpp libcockatrice/rules/effects/counter_pick.cpp libcockatrice/rules/effects/counter_defined.cpp libcockatrice/rules/effects/choose.cpp libcockatrice/rules/effects/copy_permanent.cpp libcockatrice/rules/effects/copy_spell.cpp libcockatrice/rules/effects/effect_static.cpp libcockatrice/rules/effects/flashback_grant.cpp libcockatrice/rules/effects/fight.cpp libcockatrice/rules/effects/fixed_tokens.cpp libcockatrice/rules/effects/seek.cpp libcockatrice/rules/effects/make_card.cpp libcockatrice/rules/effects/gain_control.cpp
                             libcockatrice/rules/effects/cascade.cpp libcockatrice/rules/effects/dig_until.cpp libcockatrice/rules/effects/discard_unless.cpp libcockatrice/rules/effects/discover.cpp libcockatrice/rules/effects/immediate_trigger.cpp libcockatrice/rules/effects/library_look.cpp libcockatrice/rules/effects/library_search.cpp libcockatrice/rules/effects/play.cpp libcockatrice/rules/effects/prevent_damage.cpp libcockatrice/rules/effects/regenerate.cpp libcockatrice/rules/effects/set_state.cpp
                             libcockatrice/rules/effects/target_only.cpp libcockatrice/rules/effects/tap_untap.cpp libcockatrice/rules/effects/tap_untap_all.cpp libcockatrice/rules/effects/time_travel.cpp libcockatrice/rules/effects/phases.cpp libcockatrice/rules/effects/extra_turn.cpp libcockatrice/rules/effects/proliferate.cpp libcockatrice/rules/effects/dice.cpp
                             libcockatrice/rules/effects/mana.cpp libcockatrice/rules/effects/zone.cpp libcockatrice/rules/effects/balance.cpp libcockatrice/rules/effects/zone_all.cpp
                             libcockatrice/rules/effects/change_targets.cpp libcockatrice/rules/effects/change_text.cpp
                             libcockatrice/rules/effects/alter_attribute.cpp
                             libcockatrice/rules/effects/day_time.cpp libcockatrice/rules/effects/vote_done.cpp libcockatrice/rules/effects/debuff.cpp libcockatrice/rules/effects/fog.cpp libcockatrice/rules/effects/goad.cpp libcockatrice/rules/effects/soulbond.cpp libcockatrice/rules/effects/charm_memory.cpp
                             libcockatrice/rules/effects/must_block.cpp
                             libcockatrice/rules/effects/combat_block.cpp
                             libcockatrice/rules/effects/learn.cpp
                             libcockatrice/rules/effects/airbend.cpp libcockatrice/rules/effects/connive.cpp libcockatrice/rules/effects/detain.cpp libcockatrice/rules/effects/endure.cpp libcockatrice/rules/effects/protection_all.cpp
                             libcockatrice/rules/effects/each_damage.cpp
                             libcockatrice/rules/effects/remove_from_combat.cpp
                             libcockatrice/rules/effects/add_phase.cpp
                             libcockatrice/rules/etb_counter.cpp libcockatrice/rules/flow_spec.cpp libcockatrice/rules/hand_size_static.cpp libcockatrice/rules/land_play_static.cpp libcockatrice/rules/play_permission_static.cpp libcockatrice/rules/untap_other_static.cpp libcockatrice/rules/panharmonicon_static.cpp libcockatrice/rules/keyword_grant.cpp libcockatrice/rules/block_count_grant.cpp libcockatrice/rules/protection_spec.cpp libcockatrice/rules/ability_grant.cpp
                             libcockatrice/rules/mana_ability.cpp libcockatrice/rules/mana_convert_spec.cpp libcockatrice/rules/memory_spec.cpp libcockatrice/rules/pt_static.cpp
                             libcockatrice/rules/effects/peek_reveal.cpp
                             libcockatrice/rules/effects/rearrange_top.cpp
                             libcockatrice/rules/effects/life_end.cpp libcockatrice/rules/effects/venture.cpp
                             libcockatrice/rules/parsed_specs.cpp libcockatrice/rules/branch_spec.cpp libcockatrice/rules/repeat_each.cpp libcockatrice/rules/effects/repeat.cpp libcockatrice/rules/replacement_spec.cpp libcockatrice/rules/saga_spec.cpp
                             libcockatrice/rules/script_support.cpp libcockatrice/rules/set_constraint.cpp
                             libcockatrice/rules/cast_number.cpp libcockatrice/rules/cast_restriction.cpp libcockatrice/rules/cant_action_static.cpp libcockatrice/rules/cant_attach.cpp libcockatrice/rules/cant_prevent_static.cpp libcockatrice/rules/cant_regenerate.cpp libcockatrice/rules/cant_target.cpp libcockatrice/rules/life_static.cpp libcockatrice/rules/lose_abilities.cpp libcockatrice/rules/statics/cant_attach.cpp libcockatrice/rules/statics/cant_target.cpp libcockatrice/rules/statics/cast_restrict.cpp libcockatrice/rules/statics/alt_cost.cpp libcockatrice/rules/statics/combat.cpp libcockatrice/rules/statics/continuous.cpp libcockatrice/rules/statics/cost_mod.cpp libcockatrice/rules/statics/hand_size.cpp libcockatrice/rules/statics/land_play.cpp libcockatrice/rules/statics/mana_convert.cpp libcockatrice/rules/statics/may_play.cpp libcockatrice/rules/statics/panharmonicon.cpp libcockatrice/rules/statics/spend_rules.cpp libcockatrice/rules/statics/untap_other.cpp
                             libcockatrice/rules/set_state_spec.cpp libcockatrice/rules/target_spec.cpp
                             libcockatrice/rules/token_effect.cpp libcockatrice/rules/trigger_attacks.cpp
                             libcockatrice/rules/trigger_mode.cpp libcockatrice/rules/trigger_spec.cpp libcockatrice/rules/trigger_spellcast.cpp
                             libcockatrice/rules/triggers/attacks.cpp libcockatrice/rules/triggers/attackers_declared.cpp libcockatrice/rules/triggers/attacker_blocked.cpp
                             libcockatrice/rules/triggers/attacker_blocked_by_creature.cpp libcockatrice/rules/triggers/attacker_unblocked.cpp libcockatrice/rules/triggers/changes_zone.cpp libcockatrice/rules/triggers/chapter.cpp libcockatrice/rules/triggers/damage_done.cpp
                             libcockatrice/rules/triggers/phase.cpp libcockatrice/rules/triggers/spell_cast.cpp
                             libcockatrice/rules/triggers/drawn.cpp libcockatrice/rules/triggers/taps.cpp libcockatrice/rules/triggers/untaps.cpp
                             libcockatrice/rules/triggers/blocks.cpp libcockatrice/rules/triggers/sacrificed.cpp libcockatrice/rules/triggers/exploited.cpp libcockatrice/rules/triggers/taps_for_mana.cpp libcockatrice/rules/triggers/turn_face_up.cpp libcockatrice/rules/triggers/unlock_door.cpp libcockatrice/rules/triggers/commit_crime.cpp libcockatrice/rules/triggers/fully_unlock.cpp libcockatrice/rules/triggers/become_monstrous.cpp libcockatrice/rules/triggers/always.cpp libcockatrice/rules/triggers/ring_tempts.cpp libcockatrice/rules/triggers/life_gained.cpp libcockatrice/rules/triggers/life_lost.cpp libcockatrice/rules/triggers/final_chapter.cpp libcockatrice/rules/triggers/becomes_target.cpp libcockatrice/rules/triggers/changes_zone_all.cpp libcockatrice/rules/triggers/discarded.cpp libcockatrice/rules/triggers/cycled.cpp libcockatrice/rules/triggers/ability_cast.cpp libcockatrice/rules/triggers/library_look.cpp libcockatrice/rules/triggers/land_played.cpp libcockatrice/rules/triggers/mana_expend.cpp libcockatrice/rules/triggers/counter_added_once.cpp libcockatrice/rules/triggers/counter_added.cpp libcockatrice/rules/triggers/transformed.cpp libcockatrice/rules/triggers/clashed.cpp libcockatrice/rules/triggers/flipped_coin.cpp libcockatrice/rules/triggers/rolled_die.cpp libcockatrice/rules/triggers/token_created.cpp
                             libcockatrice/rules/class_spec.cpp
                             libcockatrice/rules/restricted_mana.cpp libcockatrice/rules/spell_ability_selector.cpp libcockatrice/rules/turn_history.cpp libcockatrice/rules/unless_spec.cpp libcockatrice/rules/gap_report.cpp libcockatrice/rules/valid_selector.cpp libcockatrice/rules/zone_move_spec.cpp
)

# The Commander Party catalog is data: one JSON file, embedded as a raw string at configure time so the
# server needs no data path of its own. Editing the JSON re-runs CMake and rebuilds the library.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/libcockatrice/rules/commander_party.json" COMMANDER_PARTY_JSON)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/libcockatrice/rules/commander_party_json.h.in"
               "${CMAKE_CURRENT_BINARY_DIR}/libcockatrice/rules/commander_party_json.h" @ONLY)

target_include_directories(libcockatrice_rules PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR})

target_link_libraries(libcockatrice_rules PUBLIC ${QT_CORE_MODULE})
