// The typed read side of a link: each accessor reads its own key, and an absent key reads as its default.
// Also covers the parsed, typed, cached per-API `*Spec` structs replacing pass-through `link_specs/*` views.
#include <QByteArray>
#include <array>
#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/abilities_spec.h>
#include <libcockatrice/rules/effects/add_phase_spec.h>
#include <libcockatrice/rules/effects/airbend_spec.h>
#include <libcockatrice/rules/effects/alter_attribute_spec.h>
#include <libcockatrice/rules/effects/amass_spec.h>
#include <libcockatrice/rules/effects/animate_effect_spec.h>
#include <libcockatrice/rules/effects/attach_effect_spec.h>
#include <libcockatrice/rules/effects/balance_spec.h>
#include <libcockatrice/rules/effects/bid_life_spec.h>
#include <libcockatrice/rules/effects/cant_actions_spec.h>
#include <libcockatrice/rules/effects/cant_target_line_spec.h>
#include <libcockatrice/rules/effects/card_effects_spec.h>
#include <libcockatrice/rules/effects/cast_restrictions_spec.h>
#include <libcockatrice/rules/effects/change_speed_spec.h>
#include <libcockatrice/rules/effects/change_text_spec.h>
#include <libcockatrice/rules/effects/change_x_spec.h>
#include <libcockatrice/rules/effects/charm_memory_spec.h>
#include <libcockatrice/rules/effects/choose_line_spec.h>
#include <libcockatrice/rules/effects/combat_block_spec.h>
#include <libcockatrice/rules/effects/combat_line_spec.h>
#include <libcockatrice/rules/effects/combat_restrictions_spec.h>
#include <libcockatrice/rules/effects/connive_spec.h>
#include <libcockatrice/rules/effects/control_player_spec.h>
#include <libcockatrice/rules/effects/control_statics_spec.h>
#include <libcockatrice/rules/effects/copy_permanent_spec.h>
#include <libcockatrice/rules/effects/copy_spell_spec.h>
#include <libcockatrice/rules/effects/counter_defined_spec.h>
#include <libcockatrice/rules/effects/counter_pick_spec.h>
#include <libcockatrice/rules/effects/counter_spell_spec.h>
#include <libcockatrice/rules/effects/creature_damage_spec.h>
#include <libcockatrice/rules/effects/day_time_spec.h>
#include <libcockatrice/rules/effects/deal_damage_spec.h>
#include <libcockatrice/rules/effects/debuff_spec.h>
#include <libcockatrice/rules/effects/defined_choosers_spec.h>
#include <libcockatrice/rules/effects/defined_resolver_spec.h>
#include <libcockatrice/rules/effects/delayed_trigger_line_spec.h>
#include <libcockatrice/rules/effects/designation_spec.h>
#include <libcockatrice/rules/effects/destroy_spec.h>
#include <libcockatrice/rules/effects/detain_spec.h>
#include <libcockatrice/rules/effects/dice_params_spec.h>
#include <libcockatrice/rules/effects/dig_until_spec.h>
#include <libcockatrice/rules/effects/discard_sacrifice_spec.h>
#include <libcockatrice/rules/effects/discover_spec.h>
#include <libcockatrice/rules/effects/draw_spec.h>
#include <libcockatrice/rules/effects/each_damage_spec.h>
#include <libcockatrice/rules/effects/effect_static_line_spec.h>
#include <libcockatrice/rules/effects/effect_statics_spec.h>
#include <libcockatrice/rules/effects/effect_support_board_eval_spec.h>
#include <libcockatrice/rules/effects/effect_support_counter_mill_spec.h>
#include <libcockatrice/rules/effects/effect_support_damage_spec.h>
#include <libcockatrice/rules/effects/effect_support_draw_spec.h>
#include <libcockatrice/rules/effects/effect_support_move_verdict_spec.h>
#include <libcockatrice/rules/effects/effect_support_replacement_gates_spec.h>
#include <libcockatrice/rules/effects/empower_spec.h>
#include <libcockatrice/rules/effects/endure_spec.h>
#include <libcockatrice/rules/effects/enter_copy_spec.h>
#include <libcockatrice/rules/effects/enter_event_spec.h>
#include <libcockatrice/rules/effects/entering_amount_spec.h>
#include <libcockatrice/rules/effects/etb_counters_spec.h>
#include <libcockatrice/rules/effects/eval_cache_spec.h>
#include <libcockatrice/rules/effects/exchange_text_box_spec.h>
#include <libcockatrice/rules/effects/explore_spec.h>
#include <libcockatrice/rules/effects/extra_turn_spec.h>
#include <libcockatrice/rules/effects/fight_spec.h>
#include <libcockatrice/rules/effects/fixed_tokens_spec.h>
#include <libcockatrice/rules/effects/game_line_spec.h>
#include <libcockatrice/rules/effects/goad_spec.h>
#include <libcockatrice/rules/effects/granted_abilities_spec.h>
#include <libcockatrice/rules/effects/guarded_effect_spec.h>
#include <libcockatrice/rules/effects/immediate_trigger_spec.h>
#include <libcockatrice/rules/effects/keyword_statics_spec.h>
#include <libcockatrice/rules/effects/late_repeat_spec.h>
#include <libcockatrice/rules/effects/library_look_spec.h>
#include <libcockatrice/rules/effects/library_search_spec.h>
#include <libcockatrice/rules/effects/life_replace_spec.h>
#include <libcockatrice/rules/effects/life_spec.h>
#include <libcockatrice/rules/effects/link_condition_gate_spec.h>
#include <libcockatrice/rules/effects/link_expand_spec.h>
#include <libcockatrice/rules/effects/lost_abilities_spec.h>
#include <libcockatrice/rules/effects/make_card_spec.h>
#include <libcockatrice/rules/effects/mana_spec.h>
#include <libcockatrice/rules/effects/manifest_spec.h>
#include <libcockatrice/rules/effects/mill_spec.h>
#include <libcockatrice/rules/effects/minigame_spec.h>
#include <libcockatrice/rules/effects/multiply_counter_spec.h>
#include <libcockatrice/rules/effects/must_block_spec.h>
#include <libcockatrice/rules/effects/offer_lifecycle_spec.h>
#include <libcockatrice/rules/effects/peek_reveal_spec.h>
#include <libcockatrice/rules/effects/phases_spec.h>
#include <libcockatrice/rules/effects/play_permissions_spec.h>
#include <libcockatrice/rules/effects/play_spec.h>
#include <libcockatrice/rules/effects/player_line_spec.h>
#include <libcockatrice/rules/effects/prevent_damage_spec.h>
#include <libcockatrice/rules/effects/proliferate_spec.h>
#include <libcockatrice/rules/effects/protection_all_spec.h>
#include <libcockatrice/rules/effects/protection_effect_spec.h>
#include <libcockatrice/rules/effects/pt_statics_spec.h>
#include <libcockatrice/rules/effects/pump_spec.h>
#include <libcockatrice/rules/effects/put_sticker_spec.h>
#include <libcockatrice/rules/effects/regenerate_spec.h>
#include <libcockatrice/rules/effects/remove_from_combat_spec.h>
#include <libcockatrice/rules/effects/repeat_line_spec.h>
#include <libcockatrice/rules/effects/replacement_body_spec.h>
#include <libcockatrice/rules/effects/resolve_segment_spec.h>
#include <libcockatrice/rules/effects/resolve_segment_support_spec.h>
#include <libcockatrice/rules/effects/resolve_targets_spec.h>
#include <libcockatrice/rules/effects/restart_game_spec.h>
#include <libcockatrice/rules/effects/reveal_look_spec.h>
#include <libcockatrice/rules/effects/ring_tempts_spec.h>
#include <libcockatrice/rules/effects/ripple_spec.h>
#include <libcockatrice/rules/effects/rules_capabilities_spec.h>
#include <libcockatrice/rules/effects/rules_support_spec.h>
#include <libcockatrice/rules/effects/secret_number_spec.h>
#include <libcockatrice/rules/effects/seek_spec.h>
#include <libcockatrice/rules/effects/set_state_handler_spec.h>
#include <libcockatrice/rules/effects/soulbond_spec.h>
#include <libcockatrice/rules/effects/tap_untap_all_spec.h>
#include <libcockatrice/rules/effects/tap_untap_spec.h>
#include <libcockatrice/rules/effects/target_only_spec.h>
#include <libcockatrice/rules/effects/time_travel_spec.h>
#include <libcockatrice/rules/effects/token_arm_spec.h>
#include <libcockatrice/rules/effects/token_replace_spec.h>
#include <libcockatrice/rules/effects/transform_lines_spec.h>
#include <libcockatrice/rules/effects/trigger_offers_spec.h>
#include <libcockatrice/rules/effects/vote_done_spec.h>
#include <libcockatrice/rules/effects/vote_spec.h>
#include <libcockatrice/rules/effects/zone_all_spec.h>
#include <libcockatrice/rules/effects/zone_line_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool isSupportedSpell(const QString &abilityLine, const QString &extra = {})
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:U\nTypes:Instant\nA:SP$ ") + abilityLine + QLatin1Char('\n') + extra;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces.first());
    return support.abilities.size() == 1 && support.abilities.first().supported;
}
} // namespace

TEST(LinkSpec, AbsentKeysReadAsDefaults)
{
    const ScriptAbility link = ScriptAbility::parse(QStringLiteral("DB$ ChangeZone"));
    const auto spec = ZoneLineSpec::cached(link);
    EXPECT_FALSE(spec->hasDefined);
    EXPECT_EQ(spec->defined, QString());
    EXPECT_EQ(spec->origin, QString());
    EXPECT_FALSE(ZoneLineSpec::hasNamed(link, QStringLiteral("NoSuchKey")));
}

TEST(LinkSpec, PresentKeysReadTheirOwnValue)
{
    const ScriptAbility link = ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | Defined$ Self | Origin$ Hand"));
    const auto spec = ZoneLineSpec::cached(link);
    EXPECT_TRUE(spec->hasDefined);
    EXPECT_EQ(spec->defined, "Self");
    EXPECT_EQ(spec->origin, "Hand");
}

TEST(LinkSpec, ReParsesAfterLinkChanges)
{
    ScriptAbility link = ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | Origin$ Hand"));
    const auto first = ZoneLineSpec::cached(link);
    EXPECT_EQ(first->origin, "Hand");
    link = ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | Origin$ Library"));
    const auto second = ZoneLineSpec::cached(link);
    EXPECT_NE(first.get(), second.get());
    EXPECT_EQ(second->origin, "Library");
}

TEST(TypedLinkSpecs, RippleSpecParsesCachesAndMatchesSupport)
{
    const ScriptAbility valid = ScriptAbility::parse(QStringLiteral("DB$ Ripple | Amount$  4 "));
    const auto spec = RippleSpec::cached(valid);
    EXPECT_TRUE(spec->validAmount);
    EXPECT_EQ(spec->amount, 4);
    EXPECT_EQ(spec.get(), RippleSpec::cached(valid).get());
    EXPECT_TRUE(isSupportedSpell(QStringLiteral("Ripple | Amount$ 4")));

    ScriptAbility mutableLink = ScriptAbility::parse(QStringLiteral("DB$ Ripple | Amount$ 0"));
    const auto zero = RippleSpec::cached(mutableLink);
    EXPECT_FALSE(zero->validAmount);
    EXPECT_FALSE(isSupportedSpell(QStringLiteral("Ripple | Amount$ 0")));

    // In-place edit invalidates cache lookup instead of returning the old parse.
    mutableLink.params[0].second = QStringLiteral("2");
    const auto updated = RippleSpec::cached(mutableLink);
    EXPECT_NE(zero.get(), updated.get());
    EXPECT_TRUE(updated->validAmount);
    EXPECT_EQ(updated->amount, 2);

    // Evicting more than kSlots entries keeps earlier shared_ptr specs valid.
    for (int i = 1; i <= 12; ++i) {
        const auto other =
            RippleSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Ripple | Amount$ %1").arg(i + 10)));
        EXPECT_TRUE(other->validAmount);
    }
    EXPECT_EQ(spec->amount, 4);
    EXPECT_TRUE(spec->validAmount);
}

TEST(TypedLinkSpecs, SoulbondAndDayTimeSpecs)
{
    EXPECT_EQ(SoulbondSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Soulbond | Pair$ Pick")))->pair,
              SoulbondSpec::Pair::Pick);
    EXPECT_EQ(SoulbondSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Soulbond | Pair$ Entering")))->pair,
              SoulbondSpec::Pair::Entering);
    EXPECT_FALSE(
        SoulbondSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Soulbond | Pair$ Other")))->isValidPair());
    EXPECT_TRUE(isSupportedSpell(QStringLiteral("Soulbond | Pair$ Pick")));
    EXPECT_FALSE(isSupportedSpell(QStringLiteral("Soulbond | Pair$ Other")));

    EXPECT_EQ(DayTimeSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ DayTime | Value$ Day")))->value,
              DayTimeSpec::Value::Day);
    EXPECT_EQ(DayTimeSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ DayTime | Value$ Night")))->value,
              DayTimeSpec::Value::Night);
    EXPECT_EQ(DayTimeSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ DayTime | Value$ Switch")))->value,
              DayTimeSpec::Value::Switch);
    const auto badDay = DayTimeSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ DayTime | Value$ Dusk")));
    EXPECT_FALSE(badDay->isValidValue());
    EXPECT_EQ(badDay->rawValue, "Dusk");
    EXPECT_TRUE(isSupportedSpell(QStringLiteral("DayTime | Value$ Switch")));
    EXPECT_FALSE(isSupportedSpell(QStringLiteral("DayTime | Value$ Dusk")));
}

TEST(TypedLinkSpecs, ExchangeTextBoxAndTimeTravelAndDetainSpecs)
{
    const auto exchange = ExchangeTextBoxSpec::cached(ScriptAbility::parse(QStringLiteral(
        "DB$ ExchangeTextBox | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | Duration$ AsLongAsInPlay")));
    EXPECT_FALSE(exchange->hasDefined);
    EXPECT_TRUE(exchange->targetsTwoCreatures);
    EXPECT_TRUE(exchange->validCount);
    EXPECT_EQ(exchange->duration, ExchangeTextBoxSpec::Duration::AsLongAsInPlay);
    EXPECT_TRUE(isSupportedSpell(QStringLiteral(
        "ExchangeTextBox | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | Duration$ AsLongAsInPlay")));

    const auto badExchange = ExchangeTextBoxSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ ExchangeTextBox | Defined$ Self | ValidTgts$ Creature | Duration$ Permanent")));
    EXPECT_TRUE(badExchange->hasDefined);
    EXPECT_FALSE(badExchange->validCount);
    EXPECT_EQ(badExchange->duration, ExchangeTextBoxSpec::Duration::Invalid);
    EXPECT_FALSE(isSupportedSpell(
        QStringLiteral("ExchangeTextBox | Defined$ Self | ValidTgts$ Creature | Duration$ Permanent")));

    EXPECT_EQ(TimeTravelSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ TimeTravel")))->passes, 1);
    EXPECT_EQ(TimeTravelSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ TimeTravel | Amount$ 10")))->passes,
              TimeTravelSpec::kMaxPasses);
    const auto badTimeTravel =
        TimeTravelSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ TimeTravel | Amount$ 11")));
    EXPECT_FALSE(badTimeTravel->validAmount);
    EXPECT_EQ(badTimeTravel->amountRaw, "11");
    EXPECT_TRUE(isSupportedSpell(QStringLiteral("TimeTravel | Amount$ 3")));
    EXPECT_FALSE(isSupportedSpell(QStringLiteral("TimeTravel | Amount$ 11")));

    const auto detainSelf = DetainSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Detain")));
    EXPECT_FALSE(detainSelf->hasValidTgts);
    EXPECT_EQ(detainSelf->defined.kind, DefinedSpec::Self);
    const auto detainPlayer =
        DetainSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Detain | ValidTgts$ Player")));
    EXPECT_TRUE(detainPlayer->hasValidTgts);
    EXPECT_NE(detainPlayer->validTgts.players, TargetSpec::None);
    EXPECT_FALSE(isSupportedSpell(QStringLiteral("Detain | ValidTgts$ Player")));
}

TEST(TypedLinkSpecs, ProliferateBalanceDiscoverExploreWithSVarCaching)
{
    const ScriptAbility proliferateLink = ScriptAbility::parse(QStringLiteral("DB$ Proliferate | Amount$ X"));
    QMap<QString, QString> svars;
    const auto missing = ProliferateSpec::cached(proliferateLink, &svars);
    EXPECT_FALSE(missing->amountKnown);
    svars.insert(QStringLiteral("X"), QStringLiteral("Count$Valid Creature.YouCtrl"));
    const auto resolved = ProliferateSpec::cached(proliferateLink, &svars);
    EXPECT_NE(missing.get(), resolved.get());
    EXPECT_TRUE(resolved->amountKnown);
    EXPECT_TRUE(isSupportedSpell(QStringLiteral("Proliferate | Amount$ X"),
                                 QStringLiteral("SVar:X:Count$Valid Creature.YouCtrl\n")));

    const auto balanceHand = BalanceSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Balance | Zone$ Hand")));
    EXPECT_TRUE(balanceHand->hasZone);
    EXPECT_EQ(balanceHand->zone, BalanceSpec::Zone::Hand);
    EXPECT_TRUE(isSupportedSpell(QStringLiteral("Balance | Zone$ Hand")));
    EXPECT_FALSE(isSupportedSpell(QStringLiteral("Balance | Zone$ Hand | Valid$ Creature")));
    const auto balanceBadZone =
        BalanceSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Balance | Zone$ Graveyard")));
    EXPECT_EQ(balanceBadZone->zone, BalanceSpec::Zone::Invalid);
    EXPECT_FALSE(isSupportedSpell(QStringLiteral("Balance | Zone$ Graveyard")));

    const auto discoverDefault = DiscoverSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Discover | Num$ 4")));
    EXPECT_TRUE(discoverDefault->definedIsYou);
    EXPECT_TRUE(discoverDefault->definedIsSinglePlayer);
    EXPECT_TRUE(discoverDefault->hasNum);
    EXPECT_EQ(discoverDefault->fixedNum, 4);
    EXPECT_TRUE(discoverDefault->numKnown);
    EXPECT_TRUE(isSupportedSpell(QStringLiteral("Discover | Num$ 4 | RememberDiscovered$ True")));
    const auto discoverBad = DiscoverSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ Discover | Num$ -1 | Defined$ Opponent | RememberDiscovered$ False")));
    EXPECT_FALSE(discoverBad->numKnown);
    EXPECT_FALSE(discoverBad->definedIsSinglePlayer);
    EXPECT_EQ(discoverBad->rememberDiscovered, ScriptAbility::FlagState::Other);
    EXPECT_FALSE(
        isSupportedSpell(QStringLiteral("Discover | Num$ -1 | Defined$ Opponent | RememberDiscovered$ False")));

    const auto exploreDefault = ExploreSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Explore | Num$ 2")));
    EXPECT_EQ(exploreDefault->defined.kind, DefinedSpec::Self);
    EXPECT_EQ(exploreDefault->fixedNum, 2);
    EXPECT_TRUE(exploreDefault->numKnown);
    EXPECT_TRUE(isSupportedSpell(QStringLiteral("Explore | Num$ 2")));
    EXPECT_FALSE(isSupportedSpell(QStringLiteral("Explore | Num$ 0")));
}

TEST(TypedLinkSpecs, PutStickerVoteDoneTapUntapAllAirbendMultiplyCounterSpecs)
{
    const auto sticker = PutStickerSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ PutSticker | Defined$ Self | Kind$ Ability | Optional$ True")));
    EXPECT_TRUE(sticker->definedIsSelf);
    EXPECT_EQ(sticker->kind, PutStickerSpec::Kind::Ability);
    EXPECT_EQ(PutStickerSpec::kindName(sticker->kind), QLatin1String("Ability"));
    EXPECT_TRUE(sticker->isOptional());
    EXPECT_TRUE(isSupportedSpell(QStringLiteral("PutSticker | Defined$ Self | Kind$ Ability | Optional$ True")));
    EXPECT_FALSE(isSupportedSpell(QStringLiteral("PutSticker | Defined$ Self | Kind$ Bogus")));

    const QString encoded = QString::fromLatin1(QByteArray("Alice: Time").toBase64());
    const auto vote = VoteDoneSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ VoteDone | VoteReveal$ %1 | VoteResults$ 1=time,2=money").arg(encoded)));
    EXPECT_EQ(vote->revealEntries, QStringList{QStringLiteral("Alice: Time")});
    EXPECT_TRUE(vote->resultsValid);
    ASSERT_EQ(vote->results.size(), 2);
    EXPECT_EQ(vote->results[0].voterId, 1);
    EXPECT_EQ(vote->results[0].key, "time");
    EXPECT_EQ(vote->results[1].voterId, 2);
    EXPECT_EQ(vote->results[1].key, "money");
    const auto badVote =
        VoteDoneSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ VoteDone | VoteResults$ notanumber=time")));
    EXPECT_FALSE(badVote->resultsValid);
    EXPECT_TRUE(badVote->results.isEmpty());

    const ScriptAbility tapLink =
        ScriptAbility::parse(QStringLiteral("DB$ TaporUntapAll | ValidCards$ Creature | Defined$ You"));
    const auto tapCheck = TapUntapAllSpec::cached(tapLink, nullptr, false);
    const auto tapServer = TapUntapAllSpec::cached(tapLink, nullptr, true);
    EXPECT_NE(tapCheck.get(), tapServer.get());
    EXPECT_EQ(tapCheck->kind, TapUntapAllSpec::Kind::TapOrUntapAll);
    EXPECT_TRUE(tapCheck->isTapOrUntapAll());
    EXPECT_TRUE(tapCheck->hasDefined);
    EXPECT_EQ(tapCheck->defined, "You");
    EXPECT_TRUE(isSupportedSpell(QStringLiteral("TapAll | ValidCards$ Creature | RememberTapped$ True")));
    EXPECT_FALSE(isSupportedSpell(QStringLiteral("UntapAll | ValidCards$ Creature | RememberTapped$ True")));

    const auto airbend = AirbendSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ Airbend | ValidTgts$ Creature | TgtZone$ Battlefield,Stack,")));
    EXPECT_EQ(airbend->exileOrigin(), "Battlefield,Stack");
    ASSERT_EQ(airbend->invalidTgtZones.size(), 1);
    EXPECT_EQ(airbend->invalidTgtZones.first(), "");
    EXPECT_EQ(airbend->defined.kind, DefinedSpec::Self);
    EXPECT_EQ(
        AirbendSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Airbend | ValidTgts$ Creature")))->exileOrigin(),
        "Battlefield");

    const auto multDefault = MultiplyCounterSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ MultiplyCounter")));
    EXPECT_EQ(multDefault->multiplier, 2);
    EXPECT_TRUE(multDefault->validMultiplier);
    EXPECT_EQ(multDefault->defined.kind, DefinedSpec::Self);
    const auto multBad = MultiplyCounterSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ MultiplyCounter | Multiplier$ 0 | CounterType$ Any")));
    EXPECT_FALSE(multBad->validMultiplier);
    EXPECT_FALSE(multBad->validCounterType);
    EXPECT_FALSE(isSupportedSpell(QStringLiteral("MultiplyCounter | Multiplier$ 0 | CounterType$ Any")));
}

TEST(TypedLinkSpecs, RestartGameRegenerateChangeTextMustBlockAndProtectionSpecs)
{
    QMap<QString, QString> restartSvars;
    restartSvars.insert(QStringLiteral("DBReturn"),
                        QStringLiteral("DB$ ChangeZoneAll | ChangeType$ Permanent.nonAura+ExiledWithSource | "
                                       "Origin$ Exile | Destination$ Battlefield | GainControl$ True"));
    const ScriptAbility restartLink = ScriptAbility::parse(
        QStringLiteral("DB$ RestartGame | RestrictFromZone$ Exile | "
                       "RestrictFromValid$ Card.!ExiledWithSource,Spell,Card.Aura | SubAbility$ DBReturn"));
    const auto restart = RestartGameSpec::cached(restartLink, &restartSvars);
    EXPECT_TRUE(restart->subAbilityIsKeptReturn);
    EXPECT_EQ(restart.get(), RestartGameSpec::cached(restartLink, &restartSvars).get());
    EXPECT_TRUE(isSupportedSpell(
        QStringLiteral("RestartGame | RestrictFromZone$ Exile | "
                       "RestrictFromValid$ Card.!ExiledWithSource,Spell,Card.Aura | SubAbility$ DBReturn"),
        QStringLiteral("SVar:DBReturn:DB$ ChangeZoneAll | ChangeType$ Permanent.nonAura+ExiledWithSource | "
                       "Origin$ Exile | Destination$ Battlefield | GainControl$ True\n")));
    QMap<QString, QString> emptySvars;
    EXPECT_NE(restart.get(), RestartGameSpec::cached(restartLink, &emptySvars).get());
    EXPECT_FALSE(RestartGameSpec::cached(restartLink, &emptySvars)->subAbilityIsKeptReturn);

    const auto regen = RegenerateSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ Regenerate | Defined$ Self | RegenerationAbility$ DBRegen")));
    EXPECT_TRUE(regen->definedIsSelf());
    EXPECT_TRUE(regen->hasRegenerationAbility);
    EXPECT_EQ(regen->regenerationAbility, "DBRegen");
    EXPECT_FALSE(regen->hasRememberObjects);

    const auto textColor = ChangeTextSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ ChangeText | ValidTgts$ Permanent | ChangeColorWord$ Choose Choose")));
    EXPECT_TRUE(textColor->colorWordOk);
    EXPECT_TRUE(textColor->validDuration);
    EXPECT_TRUE(isSupportedSpell(QStringLiteral("ChangeText | ValidTgts$ Permanent | ChangeColorWord$ Choose Choose")));
    const auto textFixed = ChangeTextSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ ChangeText | ValidTgts$ Permanent | ChangeTypeWord$ Zombie Vampire")));
    // Drift preserved: support requires Choose* words while handler accepts fixed words.
    EXPECT_FALSE(textFixed->typeWordOk);
    EXPECT_EQ(textFixed->scriptWords(), (QStringList{QStringLiteral("Zombie"), QStringLiteral("Vampire")}));
    EXPECT_FALSE(
        isSupportedSpell(QStringLiteral("ChangeText | ValidTgts$ Permanent | ChangeTypeWord$ Zombie Vampire")));

    const auto mustBlock = MustBlockSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ MustBlock | Choices$ Creature.DefenderCtrl | "
                                            "Chooser$ TriggeredDefendingPlayer | BlockAllDefined$ true | "
                                            "Duration$ UntilEndOfCombat")));
    EXPECT_TRUE(mustBlock->hasChoices);
    EXPECT_TRUE(mustBlock->chooserIsDefending);
    EXPECT_TRUE(mustBlock->blockAllDefined);
    EXPECT_TRUE(mustBlock->untilEndOfCombat);

    ScriptAbility protAllLink =
        ScriptAbility::parse(QStringLiteral("DB$ ProtectionAll | ValidCards$ Creature.YouCtrl | Gains$ blue, green"));
    protAllLink.params[0].second = QStringLiteral(" Creature.YouCtrl ");
    const auto protAll = ProtectionAllSpec::cached(protAllLink);
    EXPECT_EQ(protAll->validCards, " Creature.YouCtrl ");
    EXPECT_EQ(protAll->gainsKind, ProtectionAllSpec::GainsKind::Fixed);
    EXPECT_EQ(protAll->fixedColors, (QStringList{QStringLiteral("blue"), QStringLiteral("green")}));
    EXPECT_TRUE(isSupportedSpell(QStringLiteral("ProtectionAll | ValidCards$ Creature.YouCtrl | Gains$ blue,green")));

    const auto prot = ProtectionEffectSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ Protection | ValidTgts$ Creature | Gains$ Choice | Choices$ AnyColor | "
                       "Choser$ Controller | Duration$ Permanent")));
    EXPECT_EQ(prot->gainsKind, ProtectionEffectSpec::GainsKind::Choice);
    EXPECT_TRUE(prot->choicesValid);
    EXPECT_TRUE(prot->choserIsController);
    EXPECT_TRUE(prot->isPermanent);
    EXPECT_TRUE(isSupportedSpell(
        QStringLiteral("Protection | ValidTgts$ Creature | Gains$ Choice | Choices$ AnyColor | Duration$ Permanent")));
}

TEST(TypedLinkSpecs, TargetOnlyEachDamagePeekRevealSeekAndDebuffSpecs)
{
    const auto targetOnly = TargetOnlySpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ TargetOnly | ValidTgts$ Creature | ImprintCards$ TargetedSource | "
                                            "RememberTargets$ True | staticAbilities$ S1, S2")));
    EXPECT_TRUE(targetOnly->hasValidTgts);
    EXPECT_FALSE(targetOnly->targetsAnyPlayer);
    EXPECT_EQ(targetOnly->imprintCards, "TargetedSource");
    EXPECT_EQ(targetOnly->staticAbilityNames, (QStringList{QStringLiteral("S1"), QStringLiteral("S2")}));
    EXPECT_EQ(targetOnly->staticAbilityRawCount, 2);

    const auto eachDmg = EachDamageSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ EachDamage | ValidCards$ Creature.YouCtrl | EachToItself$ False | "
                                            "NumDmg$ Count$CardPower")));
    // Drift preserved: handler checks key presence while checkEachDamage enforces exact "True".
    EXPECT_TRUE(eachDmg->hasEachToItself);
    EXPECT_EQ(eachDmg->eachToItselfRaw, "False");
    EXPECT_TRUE(eachDmg->numDmgSupported);
    EXPECT_FALSE(isSupportedSpell(
        QStringLiteral("EachDamage | ValidCards$ Creature.YouCtrl | EachToItself$ False | NumDmg$ Count$CardPower")));

    QMap<QString, QString> peekSvars;
    peekSvars.insert(QStringLiteral("X"), QStringLiteral("Count$Valid Creature.YouCtrl"));
    const auto peek = PeekRevealSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ PeekAndReveal | PeekAmount$ X | NoPeek$ True | RevealOptional$ True")),
        &peekSvars);
    EXPECT_TRUE(peek->peekAmountComputedOk);
    EXPECT_TRUE(peek->noPeekFlag);
    EXPECT_TRUE(peek->revealOptionalFlag);
    EXPECT_TRUE(isSupportedSpell(QStringLiteral("PeekAndReveal | PeekAmount$ X | NoPeek$ True | RevealOptional$ True"),
                                 QStringLiteral("SVar:X:Count$Valid Creature.YouCtrl\n")));

    QMap<QString, QString> seekSvars;
    seekSvars.insert(QStringLiteral("X"), QStringLiteral("Count$Valid Land.YouCtrl"));
    const auto seek = SeekSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ Seek | Num$ X | Types$ Land, Creature | RememberFound$ True")),
        &seekSvars);
    EXPECT_TRUE(seek->numSupported);
    EXPECT_EQ(seek->typesList, (QStringList{QStringLiteral("Land"), QStringLiteral("Creature")}));
    EXPECT_TRUE(seek->rememberFound);
    EXPECT_TRUE(isSupportedSpell(QStringLiteral("Seek | Num$ X | Types$ Land,Creature | RememberFound$ True"),
                                 QStringLiteral("SVar:X:Count$Valid Land.YouCtrl\n")));

    const auto debuff = DebuffSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ Debuff | ValidTgts$ Creature | Keywords$ Flying & Trample | "
                                            "AllSuffixKeywords$ walk | Duration$ UntilYourNextTurn")));
    EXPECT_EQ(debuff->keywords, (QStringList{QStringLiteral("Flying"), QStringLiteral("Trample"),
                                             QStringLiteral("AllSuffixKeywords:walk")}));
    EXPECT_TRUE(debuff->hasAnySuffixKeyword);
    EXPECT_TRUE(debuff->untilYourNextTurn);
    EXPECT_TRUE(debuff->validDuration);
    EXPECT_TRUE(isSupportedSpell(
        QStringLiteral("Debuff | ValidTgts$ Creature | Keywords$ Flying & Trample | AllSuffixKeywords$ walk | "
                       "Duration$ UntilYourNextTurn")));
}

TEST(TypedLinkSpecs, AddPhaseExtraTurnPreventDamageCombatAndAlterAttributeSpecs)
{
    const auto phase = AddPhaseSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ AddPhase | ExtraPhase$ Combat | AfterPhase$ Main1 | ConditionPhases$ Main,Combat | "
                       "ConditionPlayerTurn$ True")));
    EXPECT_EQ(phase->extraPhase, 4);
    EXPECT_EQ(phase->extraPhaseExit, 8);
    EXPECT_EQ(phase->afterPhase, 3);
    EXPECT_TRUE(phase->conditionPhasesValid);
    EXPECT_EQ(phase->conditionPhases, (QList<int>{3, 9, 4}));
    EXPECT_TRUE(isSupportedSpell(
        QStringLiteral("AddPhase | ExtraPhase$ Combat | AfterPhase$ Main1 | ConditionPhases$ Main,Combat | "
                       "ConditionPlayerTurn$ True")));

    const auto skip = ExtraTurnSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ SkipPhase | ValidTgts$ Player | Phase$ BeginCombat | Start$ FromNext | "
                       "Duration$ UntilTheEndOfTargetedNextTurn")));
    EXPECT_TRUE(skip->phaseSkipValid);
    EXPECT_EQ(skip->phaseSkipSpan, ExtraTurnSpec::SkipSpan::WholeNextTurn);
    EXPECT_TRUE(
        isSupportedSpell(QStringLiteral("SkipPhase | ValidTgts$ Player | Phase$ BeginCombat | Start$ FromNext | "
                                        "Duration$ UntilTheEndOfTargetedNextTurn")));

    const auto prevent = PreventDamageSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ PreventDamage | Random$ True | CardChoices$ Creature | PlayerChoices$ Opponent | "
                       "Amount$ All")));
    // Drift preserved: handler checks key presence of CardChoices$/PlayerChoices$ while support requires Player.
    EXPECT_TRUE(prevent->amountIsAll);
    EXPECT_TRUE(prevent->hasCardChoices);
    EXPECT_TRUE(prevent->hasPlayerChoices);
    EXPECT_EQ(prevent->playerChoices, "Opponent");
    EXPECT_FALSE(isSupportedSpell(QStringLiteral(
        "PreventDamage | Random$ True | CardChoices$ Creature | PlayerChoices$ Opponent | Amount$ All")));

    const auto remove = RemoveFromCombatSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ RemoveFromCombat | ValidTgts$ Creature.attacking | "
                       "UnblockCreaturesBlockedOnlyBy$ Targeted | RememberRemovedFromCombat$ True")));
    EXPECT_EQ(remove->unblockCreaturesBlockedOnlyBy, "Targeted");
    EXPECT_EQ(remove->rememberRemovedFromCombat, "True");
    EXPECT_TRUE(isSupportedSpell(
        QStringLiteral("RemoveFromCombat | ValidTgts$ Creature.attacking | UnblockCreaturesBlockedOnlyBy$ Targeted | "
                       "RememberRemovedFromCombat$ True")));

    const auto alter = AlterAttributeSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ AlterAttribute | ValidTgts$ Creature | Attributes$ Suspected | Activate$ false | "
                       "RememberAltered$ True")));
    EXPECT_EQ(alter->attributes, "Suspected");
    EXPECT_TRUE(alter->activateFalse);
    EXPECT_EQ(alter->rememberAltered, "True");
    EXPECT_TRUE(isSupportedSpell(
        QStringLiteral("AlterAttribute | ValidTgts$ Creature | Attributes$ Suspected | Activate$ false | "
                       "RememberAltered$ True")));
}

TEST(TypedLinkSpecs, MakeCardChangeSpeedRingTemptsControlPlayerAndDigUntilSpecs)
{
    const auto make = MakeCardSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ MakeCard | Name$ Lightning Bolt | Zone$ Hand | Conjure$ True | Amount$ 2")));
    EXPECT_EQ(make->name, "Lightning Bolt");
    EXPECT_EQ(make->zone, "hand");
    EXPECT_EQ(make->fixedAmount, 2);
    EXPECT_TRUE(
        isSupportedSpell(QStringLiteral("MakeCard | Name$ Lightning Bolt | Zone$ Hand | Conjure$ True | Amount$ 2")));
    EXPECT_FALSE(
        isSupportedSpell(QStringLiteral("MakeCard | Name$ Lightning Bolt | Zone$ Hand | Conjure$ True | Amount$ 21")));

    const auto speed = ChangeSpeedSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ ChangeSpeed | Mode$ Increase | Defined$ You")));
    EXPECT_EQ(speed->mode, ChangeSpeedSpec::Mode::Increase);
    EXPECT_TRUE(speed->isValidMode());
    EXPECT_TRUE(isSupportedSpell(QStringLiteral("ChangeSpeed | Mode$ Increase | Defined$ You")));
    EXPECT_FALSE(isSupportedSpell(QStringLiteral("ChangeSpeed | Mode$ Double | Defined$ You")));

    const auto ring = RingTemptsSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ RingTemptsYou | Defined$ You")));
    EXPECT_EQ(ring->defined, "You");
    EXPECT_TRUE(isSupportedSpell(QStringLiteral("RingTemptsYou | Defined$ You")));

    const auto cp = ControlPlayerSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ ControlPlayer | ValidTgts$ Opponent | Combat$ True")));
    EXPECT_EQ(cp->control.api, ControlSpec::Api::ControlPlayer);
    EXPECT_TRUE(cp->combatOnly);
    EXPECT_FALSE(cp->hasDefined);
    EXPECT_FALSE(cp->hasController);

    QMap<QString, QString> digSvars;
    digSvars.insert(QStringLiteral("X"), QStringLiteral("Count$Valid Creature.YouCtrl"));
    ScriptAbility digLink = ScriptAbility::parse(
        QStringLiteral("DB$ DigUntil | Valid$ Land | Amount$ X | FoundDestination$ Battlefield | Tapped$ True | "
                       "RememberFound$ true | Defined$ You"));
    digLink.params.last().second = QStringLiteral(" You ");
    const auto dig = DigUntilSpec::cached(digLink, &digSvars);
    EXPECT_EQ(dig->definedRaw, " You ");
    EXPECT_EQ(dig->defined, "You");
    EXPECT_TRUE(dig->amountSupported);
    EXPECT_TRUE(dig->hasRememberFound);
    EXPECT_FALSE(dig->rememberFoundFlag);
    EXPECT_EQ(dig->rememberFound, "true");
    // Drift preserved: checkDigUntil enforces exact "True", while handler checks key presence for
    // ctx.remembered->produced and reads flag() (exact "True" by default).
    EXPECT_FALSE(isSupportedSpell(
        QStringLiteral("DigUntil | Valid$ Land | Amount$ X | FoundDestination$ Battlefield | Tapped$ True | "
                       "RememberFound$ true | Defined$ You"),
        QStringLiteral("SVar:X:Count$Valid Creature.YouCtrl\n")));
    EXPECT_TRUE(isSupportedSpell(
        QStringLiteral("DigUntil | Valid$ Land | Amount$ X | FoundDestination$ Battlefield | Tapped$ True | "
                       "RememberFound$ True | Defined$ You"),
        QStringLiteral("SVar:X:Count$Valid Creature.YouCtrl\n")));
}

TEST(TypedLinkSpecs, Batch3AnimateAttachBidLifeCounterDealDamageAndSecretNumberSpecs)
{
    const auto animate =
        AnimateEffectSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Animate | Power$ 4 | Toughness$ X")));
    EXPECT_EQ(animate->fixedPower, 4);
    EXPECT_FALSE(animate->fixedToughness.has_value());
    EXPECT_EQ(animate->toughnessRaw, "X");
    EXPECT_EQ(
        animate.get(),
        AnimateEffectSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Animate | Power$ 4 | Toughness$ X"))).get());

    const auto attach = AttachEffectSpec::cached(ScriptAbility::parse(QStringLiteral(
        "DB$ Attach | Defined$ Targeted | Choices$ Creature.YouCtrl | Move$ true | RememberAttached$ True | "
        "TgtZone$ Graveyard")));
    EXPECT_TRUE(attach->hasDefined);
    EXPECT_TRUE(attach->hasChoices);
    EXPECT_TRUE(attach->move);
    EXPECT_TRUE(attach->rememberAttached);
    EXPECT_EQ(attach->tgtZone, "Graveyard");

    const auto bidAny = BidLifeSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ BidLife | BidSubAbility$ DBPay | StartBidding$ any")));
    EXPECT_EQ(bidAny->bidSubAbility, "DBPay");
    EXPECT_TRUE(bidAny->startIsAny);
    EXPECT_FALSE(bidAny->fixedStartBid.has_value());
    const auto bidBad =
        BidLifeSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ BidLife | StartBidding$ -3 | OtherBidder$ Opp")));
    EXPECT_TRUE(bidBad->hasOtherBidder);
    EXPECT_FALSE(bidBad->fixedStartBid.has_value());
    EXPECT_EQ(BidLifeSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ BidLife | StartBidding$ 5")))->fixedStartBid,
              5);

    const auto counter = CounterSpellSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ Counter | LibraryPosition$ -1 | RememberCountered$ True | RememberCounteredCMC$ True | "
                       "RememberSplicedOntoCounteredSpell$ True")));
    EXPECT_EQ(counter->destination, "Graveyard");
    EXPECT_EQ(counter->libraryPosition, -1);
    EXPECT_TRUE(counter->remembersCountered());
    EXPECT_TRUE(counter->rememberCounteredCMC);
    EXPECT_TRUE(counter->rememberSplicedOntoCounteredSpell);

    const auto dmg = DealDamageSpec::cached(ScriptAbility::parse(QStringLiteral(
        "DB$ DealDamage | NumDmg$ 3 | NoPrevention$ True | RememberAmount$ True | RememberDamaged$ True | "
        "ValidCards$ Creature.YouCtrl | ValidPlayers$ Opponent")));
    EXPECT_EQ(dmg->fixedNumDmg, 3);
    EXPECT_TRUE(dmg->noPrevention);
    EXPECT_TRUE(dmg->rememberAmount);
    EXPECT_TRUE(dmg->rememberDamaged);
    EXPECT_TRUE(dmg->hasValidCards);
    EXPECT_EQ(dmg->validPlayers, "Opponent");

    const auto secret = SecretNumberSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ ChooseNumber | ListTitle$ Pick | RememberHighest$ True | MatchedAbility$ DBMatch | "
                       "UnmatchedAbility$ DBUnmatch | Highest$ DBHigh | Lowest$ DBLow | NotLowest$ DBNotLow")));
    EXPECT_EQ(secret->listTitle, "Pick");
    EXPECT_TRUE(secret->rememberHighest);
    EXPECT_EQ(secret->matchedAbility, "DBMatch");
    EXPECT_EQ(secret->unmatchedAbility, "DBUnmatch");
    EXPECT_EQ(secret->highest, "DBHigh");
    EXPECT_EQ(secret->lowest, "DBLow");
    EXPECT_EQ(secret->notLowest, "DBNotLow");
}

TEST(TypedLinkSpecs, Batch3DefinedDiceDiscardDrawMillPumpRevealTokenAndZoneAllSpecs)
{
    const auto chooser = DefinedChoosersSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | DefinedPlayer$ Opponent | Chooser$ DefendingPlayer")));
    EXPECT_EQ(chooser->definedPlayer, "Opponent");
    EXPECT_EQ(chooser->chooserPlayer.kind, PlayerSpec::Kind::TriggeredDefendingPlayer);

    const auto resolver =
        DefinedResolverSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ PutCounter | Placer$ TargetedPlayer")));
    EXPECT_EQ(resolver->definedOrYou, "You");
    EXPECT_EQ(resolver->placerPlayer.kind, PlayerSpec::Kind::TargetedPlayer);

    const auto desig = DesignationSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ Venture | Undercity$ True | NextRoom$ R2, R3 | RoomName$ Entry")));
    EXPECT_TRUE(desig->undercity);
    EXPECT_EQ(desig->roomName, "Entry");
    EXPECT_EQ(desig->nextRooms, (QStringList{QStringLiteral("R2"), QStringLiteral("R3")}));

    const auto dice = DiceParamsSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ RollDice | ResultSVar$ R | EvenOddResults$ True | NoCall$ True")));
    EXPECT_EQ(dice->resultSVar, "R");
    EXPECT_TRUE(dice->evenOddResults);
    EXPECT_TRUE(dice->noCall);

    const auto disc = DiscardSacrificeSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ Sacrifice | SacValid$ Creature | StrictAmount$ True | RememberSacrificed$ True")));
    EXPECT_TRUE(disc->hasSacValid);
    EXPECT_EQ(disc->sacValid, "Creature");
    EXPECT_TRUE(disc->strictAmount);
    EXPECT_TRUE(disc->rememberSacrificed);

    const auto draw = DrawSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ Draw | Defined$ OppNonRememberedOwner | Upto$ True | RememberDrawn$ True | Reveal$ True")));
    EXPECT_TRUE(draw->drawsAbstainers);
    EXPECT_TRUE(draw->upto);
    EXPECT_TRUE(draw->hasRememberDrawn);
    EXPECT_TRUE(draw->hasReveal);

    const auto mill = MillSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | RememberMilled$ True")));
    EXPECT_TRUE(mill->rememberMilled);
    EXPECT_TRUE(mill->fetchesFromGraveyard());

    const auto pump = PumpSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ Pump | NumAtt$ Double | NumDef$ Triple | CanBlockAmount$ 2 | CanBlockAny$ True | "
                       "Duration$ Perpetual | RememberPumped$ True | KW$ Flying & Haste")));
    EXPECT_EQ(pump->attMultiple, 1);
    EXPECT_EQ(pump->defMultiple, 2);
    EXPECT_EQ(pump->canBlockExtra, 2);
    EXPECT_TRUE(pump->canBlockAny);
    EXPECT_TRUE(pump->perpetual);
    EXPECT_TRUE(pump->rememberPumped);
    EXPECT_EQ(pump->kwParts, (QStringList{QStringLiteral("Flying"), QStringLiteral("Haste")}));

    const auto reveal = RevealLookSpec::cached(ScriptAbility::parse(QStringLiteral(
        "DB$ RearrangeTopOfLibrary | RearrangePlayer$ TargetedPlayer | PayerIsYou$ True | Zone$ Graveyard")));
    EXPECT_EQ(reveal->rearrangePlayer.kind, PlayerSpec::Kind::TargetedPlayer);
    EXPECT_TRUE(reveal->payerIsYou);
    EXPECT_EQ(reveal->zone, "Graveyard");

    EXPECT_TRUE(
        TokenArmSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Token | ImprintTokens$ True")))->imprintTokens);
    EXPECT_FALSE(
        TokenArmSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Token | ImprintTokens$ true")))->imprintTokens);

    const auto zoneAll = ZoneAllSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ ChangeZoneAll | Origin$ Hand, Graveyard | Destination$ Library | Shuffle$ True | "
                       "RememberChanged$ Card.!token")));
    EXPECT_TRUE(zoneAll->originHasComma);
    EXPECT_EQ(zoneAll->originParts, (QStringList{QStringLiteral("Hand"), QStringLiteral("Graveyard")}));
    EXPECT_TRUE(zoneAll->shuffleTrue);
    EXPECT_TRUE(zoneAll->hasRememberChanged);
    EXPECT_FALSE(zoneAll->rememberChangedTrue);
    EXPECT_EQ(zoneAll->rememberChanged, "Card.!token");
}

TEST(TypedLinkSpecs, Batch3StaticAndCapabilitySpecs)
{
    const auto cantTarget =
        CantTargetLineSpec::cached(ScriptAbility::parse(QStringLiteral("AB$ Pump | ValidTgts$ Creature")));
    EXPECT_TRUE(cantTarget->hasValidTgts);
    EXPECT_EQ(cantTarget->validTgtsRaw, "Creature");

    EXPECT_TRUE(ControlStaticsSpec::cached(ScriptAbility::parse(QStringLiteral("Mode$ Continuous | GainControl$ You")))
                    ->hasGainControl);
    EXPECT_EQ(CreatureDamageSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ GainLife | SubAbility$ DBNext")))
                  ->subAbility,
              "DBNext");

    const auto effStat = EffectStaticsSpec::cached(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | AddReplacementEffects$ R1 | Description$ Shield")));
    EXPECT_TRUE(effStat->grantsReplacement());
    EXPECT_EQ(effStat->description, "Shield");

    const auto offer = OfferLifecycleSpec::cached(
        ScriptAbility::parse(QStringLiteral("Mode$ ChangesZone | Destination$ Battlefield | OptionalDecider$ You | "
                                            "ActivationLimit$ 1 | Execute$ Trig")));
    EXPECT_TRUE(offer->hasAnyLimit());
    EXPECT_TRUE(offer->hasOptionalDecider);
    EXPECT_EQ(offer->destination, "Battlefield");
    EXPECT_EQ(offer->execute, "Trig");

    const auto lost = LostAbilitiesSpec::cached(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | RemoveAllAbilities$ True | AddKeyword$ Flying | AffectedDefined$ Self")));
    EXPECT_TRUE(lost->hasRemoveAllAbilities);
    EXPECT_TRUE(lost->grantsKeywordOrStatic());
    EXPECT_EQ(lost->affectedDefined, "Self");

    const auto caps = RulesCapabilitiesSpec::cached(
        ScriptAbility::parse(QStringLiteral("AB$ Token | Cost$ T | TokenScript$ w_1_1_soldier, g_2_2_bear")));
    EXPECT_EQ(caps->cost, "T");
    EXPECT_TRUE(caps->hasTokenScript);
    EXPECT_EQ(caps->tokenScripts, (QStringList{QStringLiteral("w_1_1_soldier"), QStringLiteral("g_2_2_bear")}));

    ScriptAbility searchLink = ScriptAbility::parse(
        QStringLiteral("DB$ ChangeZone | Origin$ Library | Destination$ Hand | Reveal$ False | Shuffle$ False | "
                       "NoLooking$ True | ForgetChanged$ True | Optional$ True"));
    const auto search = LibrarySearchSpec::cached(searchLink);
    EXPECT_TRUE(search->revealFalse);
    EXPECT_TRUE(search->shuffleFalse);
    EXPECT_TRUE(search->noLooking);
    EXPECT_TRUE(search->forgetChanged);
    EXPECT_TRUE(search->optional);
    EXPECT_EQ(search.get(), LibrarySearchSpec::cached(searchLink).get());
    searchLink.params.last().second = QStringLiteral("False");
    const auto updatedSearch = LibrarySearchSpec::cached(searchLink);
    EXPECT_NE(search.get(), updatedSearch.get());
    EXPECT_FALSE(updatedSearch->optional);
}

TEST(TypedLinkSpecs, Batch4CounterPickEnteringAmountFixedTokensManifestAndPlaySpecs)
{
    ScriptAbility cpLink = ScriptAbility::parse(QStringLiteral(
        "DB$ RemoveCounter | ChoiceZone$ Exile | Choices$ Card.YouOwn | CounterType$ P1P1 | CounterNum$ Any | "
        "ChoiceOptional$ True | RememberRemoved$ True | TargetMax$ 2"));
    cpLink.params[2].second = QStringLiteral(" P1P1 ");
    const auto cp = CounterPickSpec::cached(cpLink);
    EXPECT_TRUE(cp->hasChoices);
    EXPECT_EQ(cp->choicesRaw, "Card.YouOwn");
    EXPECT_EQ(cp->choiceZone, "Exile");
    EXPECT_EQ(cp->counterTypeRaw, " P1P1 ");
    EXPECT_EQ(cp->counterType, "P1P1");
    EXPECT_EQ(cp->counterNum, "Any");
    EXPECT_TRUE(cp->choiceOptional);
    EXPECT_TRUE(cp->rememberRemoved);
    EXPECT_EQ(cp->targetMax, "2");
    EXPECT_EQ(cp->targetMin, "1");
    EXPECT_EQ(cp.get(), CounterPickSpec::cached(cpLink).get());
    EXPECT_EQ(CounterPickSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ RemoveCounter")))->choiceZone,
              "Battlefield");

    ScriptAbility enterLink = ScriptAbility::parse(QStringLiteral("DB$ DealDamage | NumDmg$ X"));
    enterLink.params.append({QStringLiteral("NumDmg"), QStringLiteral("Y")});
    const auto enter = EnteringAmountSpec::cached(enterLink);
    // Preserves ScriptAbility::param first-match semantics.
    EXPECT_EQ(enter->value(QStringLiteral("NumDmg")), "X");
    EXPECT_EQ(enter->value(QStringLiteral("Missing")), "");

    const auto fixed = FixedTokensSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ Investigate | Defined$ Targeted | RememberInvestigatingPlayers$ True")));
    EXPECT_EQ(fixed->defined, "Targeted");
    EXPECT_TRUE(fixed->rememberInvestigatingPlayers);
    EXPECT_FALSE(FixedTokensSpec::cached(
                     ScriptAbility::parse(QStringLiteral("DB$ Investigate | RememberInvestigatingPlayers$ true")))
                     ->rememberInvestigatingPlayers);

    const auto manifest = ManifestSpec::cached(ScriptAbility::parse(QStringLiteral(
        "DB$ Cloak | Tapped$ True | RememberCloaked$ True | Shuffle$ True | Choices$ Card.YouOwn | ChoiceZone$ Hand")));
    EXPECT_TRUE(manifest->tapped);
    EXPECT_TRUE(manifest->rememberCloaked);
    EXPECT_TRUE(manifest->shuffle);
    EXPECT_EQ(manifest->amount, "1");
    EXPECT_EQ(manifest->choiceZone, "Hand");
    EXPECT_EQ(manifest->choices, "Card.YouOwn");

    const ScriptAbility playLink = ScriptAbility::parse(QStringLiteral(
        "DB$ Play | Valid$ Instant.YouCtrl | ValidSA$ Spell, Instant | ValidZone$ Exile | WithoutManaCost$ True | "
        "CopyCard$ True | ReplaceGraveyard$ Exile | AllowRepeats$ True | RememberPlayed$ True"));
    const auto play = PlaySpec::cached(playLink);
    EXPECT_TRUE(play->hasValid);
    EXPECT_EQ(play->validRaw, "Instant.YouCtrl");
    EXPECT_EQ(play->validSAs, (QStringList{QStringLiteral("Spell"), QStringLiteral("Instant")}));
    EXPECT_EQ(play->validSAOrSpell, "Spell, Instant");
    EXPECT_EQ(play->validZone, "Exile");
    EXPECT_TRUE(play->withoutManaCost);
    EXPECT_TRUE(play->copyCard);
    EXPECT_TRUE(play->replaceGraveyardIsExile);
    EXPECT_TRUE(play->allowRepeats);
    EXPECT_TRUE(play->rememberPlayed);
    EXPECT_EQ(PlaySpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Play")))->validSAOrSpell, "Spell");
    EXPECT_EQ(PlaySpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Play")))->amount, "1");
}

TEST(TypedLinkSpecs, Batch4CachePermissionPlayerTriggerRepeatGateSetStateAndVoteSpecs)
{
    const auto eval = EvalCacheSpec::cached(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | AddReplacementEffects$ R1 | GainsAbilitiesOf$ Card | SetColor$ Blue | "
                       "EffectZone$ Graveyard")));
    EXPECT_TRUE(eval->grantsReplacement());
    EXPECT_TRUE(eval->grantsGainedAbilities());
    EXPECT_TRUE(eval->changesColor());
    EXPECT_TRUE(eval->hasEffectZone);
    EXPECT_FALSE(eval->hasStation);

    const auto granted = GrantedAbilitiesSpec::cached(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | AddStaticAbility$ S1 | Station$ 5 | "
                                            "GainsTriggerAbsOf$ Card | TopCardOfLibraryIs$ Creature")));
    EXPECT_TRUE(granted->grantsStaticOrReplacement());
    EXPECT_TRUE(granted->grantsGainedAbilities());
    EXPECT_TRUE(granted->hasStation);
    EXPECT_EQ(granted->stationThreshold, 5);
    EXPECT_TRUE(granted->hasTopCardOfLibraryIs);

    const auto perm = PlayPermissionsSpec::cached(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | MayPlay$ True | MayPlayWithFlash$ True | "
                                            "Affected$ Card | Description$ Desc")));
    EXPECT_TRUE(perm->hasMayPlay);
    EXPECT_TRUE(perm->hasMayPlayWithFlash);
    EXPECT_FALSE(perm->hasEffectZone);
    EXPECT_EQ(perm->affectedRaw, "Card");
    EXPECT_EQ(perm->descriptionRaw, "Desc");

    const auto playerLine = PlayerLineSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ Mana | PersistentMana$ True | Choices$ A, B | SubAbility$ S1 | TrueSubAbility$ S2 | "
                       "FalseSubAbility$ S3 | Execute$ S4 | FirstForetell$ True | Type$ Foretell | ValidPlayer$ You | "
                       "ValidSpell$ Static.Foretelling")));
    EXPECT_TRUE(playerLine->persistentMana);
    EXPECT_FALSE(playerLine->combatMana);
    EXPECT_EQ(playerLine->choices, (QStringList{QStringLiteral("A"), QStringLiteral("B")}));
    EXPECT_EQ(playerLine->followUpSVars(), (std::array<QString, 4>{QStringLiteral("S1"), QStringLiteral("S2"),
                                                                   QStringLiteral("S3"), QStringLiteral("S4")}));
    EXPECT_TRUE(playerLine->firstForetell);
    EXPECT_EQ(playerLine->type, "Foretell");
    EXPECT_EQ(playerLine->validPlayer, "You");
    EXPECT_EQ(playerLine->validSpellRaw, "Static.Foretelling");

    const auto trig = ImmediateTriggerSpec::cached(ScriptAbility::parse(QStringLiteral(
        "DB$ ImmediateTrigger | Execute$ Trig | ConditionDefined$ Self | "
        "ConditionPresent$ Card.ControlledBy ParentTarget | PresentZone$ Battlefield, , Exile, Battlefield | "
        "RememberDiscarded$ True | RememberEach$ True | SpellDescription$ Do it")));
    EXPECT_EQ(trig->execute, "Trig");
    EXPECT_TRUE(trig->defersController());
    EXPECT_TRUE(trig->hasAnyCondition());
    EXPECT_EQ(trig->presentZones, (QStringList{QStringLiteral("Battlefield"), QStringLiteral("Exile")}));
    EXPECT_TRUE(trig->rememberDiscarded);
    EXPECT_TRUE(trig->rememberEach);
    EXPECT_EQ(trig->spellDescription, "Do it");

    const auto repeat = LateRepeatSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ Repeat | Choices$ A | Optional$ True | RepeatSubAbility$ R | SubAbility$ S | "
                       "__RepeatAsk$ 1 | __RepeatPass$ 3 | __RepeatLinks$ 7")));
    EXPECT_TRUE(repeat->hasChoices);
    EXPECT_TRUE(repeat->optional);
    EXPECT_EQ(repeat->repeatSubAbility, "R");
    EXPECT_EQ(repeat->subAbility, "S");
    EXPECT_TRUE(repeat->hasRepeatAsk);
    EXPECT_EQ(repeat->repeatPass, 3);
    EXPECT_EQ(repeat->repeatLinks, 7);
    EXPECT_EQ(repeat->choiceTitleOr(QStringLiteral("Choose a player")), "Choose a player");
    EXPECT_EQ(LateRepeatSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Repeat | ChoiceTitle$ ")))
                  ->choiceTitleOr(QStringLiteral("Choose a player")),
              "");

    const auto gate = LinkConditionGateSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ Draw | ConditionDefined$ Remembered | ConditionPresent$ Creature.YouCtrl | "
                       "ConditionPresent2$ Land.YouCtrl | ImprintRevealed$ True | TargetMin$ 0 | ValidTgts$ Player")));
    EXPECT_EQ(gate->conditionDefined, "Remembered");
    EXPECT_EQ(gate->presenceRaw(), "Creature.YouCtrl");
    EXPECT_EQ(gate->conditionPresent2Raw, "Land.YouCtrl");
    EXPECT_TRUE(gate->imprintRevealed);
    EXPECT_TRUE(gate->targetMinIsZero);
    EXPECT_TRUE(gate->hasValidTgts);

    const auto state = SetStateHandlerSpec::cached(ScriptAbility::parse(QStringLiteral(
        "DB$ UnlockDoor | Choices$ Room.YouCtrl | ChoiceTitle$ Pick | Mode$ LockOrUnlock | Optional$ True | "
        "SecondaryType$ Creature | TargetMin$ 2 | TurnUpStage$ 42 | TurnUpCtrl$ 1")));
    EXPECT_EQ(state->choices, "Room.YouCtrl");
    EXPECT_EQ(state->choiceTitle, "Pick");
    EXPECT_EQ(state->mode, "LockOrUnlock");
    EXPECT_TRUE(state->optional);
    EXPECT_EQ(state->secondaryType, "Creature");
    // Drift preserved: checks whether TargetMin$ parses as an integer, not == 0.
    EXPECT_TRUE(state->targetMinIsInt);
    EXPECT_TRUE(state->hasTurnUpStage);
    EXPECT_EQ(state->turnUpStage, 42);
    EXPECT_EQ(state->turnUpCtrl, 1);
    EXPECT_FALSE(SetStateHandlerSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ UnlockDoor | TargetMin$ abc")))
                     ->targetMinIsInt);

    const auto vote = VoteSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ Vote | Choices$ Time, Money | Defined$ Opponent | EachVote$ True | Secretly$ True | "
                       "StoreVoteNum$ True | RememberVotedObjects$ True | VoteMessage$ Pick | VoteSubAbility$ Sub | "
                       "VoteTiedAbility$ Tie | ControlVote$ True | Affected$ You")));
    EXPECT_EQ(vote->choices, (QStringList{QStringLiteral("Time"), QStringLiteral("Money")}));
    EXPECT_EQ(vote->defined, "Opponent");
    EXPECT_TRUE(vote->eachVote);
    EXPECT_TRUE(vote->secretly);
    EXPECT_TRUE(vote->storeVoteNum);
    EXPECT_TRUE(vote->rememberVotedObjects);
    EXPECT_EQ(vote->voteMessage, "Pick");
    EXPECT_EQ(vote->voteSubAbility, "Sub");
    EXPECT_EQ(vote->voteTiedAbility, "Tie");
    EXPECT_EQ(vote->controlVote, "True");
    EXPECT_EQ(vote->affected, "You");
    EXPECT_EQ(vote->spellDescriptionOr(QStringLiteral("Time")), "Time");
}

TEST(TypedLinkSpecsBatch5a1, ParsesAndCachesConvertedSpecs)
{
    const auto amass = AmassSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ Amass | Defined$ You | RememberAmass$ True | Type$ Zombie ")));
    EXPECT_EQ(amass->defined, "You");
    EXPECT_TRUE(amass->rememberAmass);
    EXPECT_EQ(amass->type, "Zombie");
    EXPECT_EQ(AmassSpec::cached(ScriptAbility::parse(
                                    QStringLiteral("DB$ Amass | Defined$ You | RememberAmass$ True | Type$ Zombie ")))
                  .get(),
              amass.get());

    const auto cantAct =
        CantActionsSpec::cached(ScriptAbility::parse(QStringLiteral("Mode$ CantCopy | CantCopy$ True | ValidCard$ A")));
    EXPECT_TRUE(cantAct->cantCopy);
    EXPECT_EQ(cantAct->validCard, "A");

    const auto castRest = CastRestrictionsSpec::cached(ScriptAbility::parse(
        QStringLiteral("AB$ Mana | Cost$ T | PlayerTurn$ true | OpponentTurn$ FALSE | PowerUp$ True")));
    EXPECT_EQ(castRest->costRaw, "T");
    EXPECT_TRUE(castRest->playerTurn);
    EXPECT_FALSE(castRest->opponentTurn);
    EXPECT_TRUE(castRest->powerUp);

    EXPECT_EQ(ChangeXSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ ChangeX | Value$ 4 ")))->value, "4");

    const auto charm = CharmMemorySpec::cached(ScriptAbility::parse(QStringLiteral(
        "DB$ Charm | Ability$ Src | Mode$ M1 | Modes$ M1,M2 | Restriction$ ThisTurn | ChoiceRestriction$ ThisGame | "
        "Choices$ Pick")));
    EXPECT_EQ(charm->ability, "Src");
    EXPECT_EQ(charm->mode, "M1");
    EXPECT_EQ(charm->modes, (QStringList{QStringLiteral("M1"), QStringLiteral("M2")}));
    EXPECT_EQ(charm->restriction, "ThisTurn");
    EXPECT_EQ(charm->choiceRestriction, "ThisGame");
    EXPECT_EQ(charm->choices, "Pick");

    const auto combatBlock = CombatBlockSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ Block | Defined$ Self | DefinedAttacker$ A | DefinedBlocker$ B | "
                                            "RememberTargets$ True | TargetMin$ 0 | ValidTgts$ Creature")));
    EXPECT_TRUE(combatBlock->hasDefined);
    EXPECT_EQ(combatBlock->defined, "Self");
    EXPECT_TRUE(combatBlock->hasDefinedAttacker);
    EXPECT_EQ(combatBlock->definedAttacker, "A");
    EXPECT_TRUE(combatBlock->hasDefinedBlocker);
    EXPECT_EQ(combatBlock->definedBlocker, "B");
    EXPECT_TRUE(combatBlock->rememberTargets);
    EXPECT_EQ(combatBlock->targetMin, "0");
    EXPECT_TRUE(combatBlock->hasValidTgts);

    const auto combatLine = CombatLineSpec::cached(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | RemoveKeyword$ Flying | ValidCard$ Creature ")));
    EXPECT_TRUE(combatLine->hasRemoveKeyword);
    EXPECT_EQ(combatLine->validCardRaw, "Creature");

    const auto combatRest = CombatRestrictionsSpec::cached(
        ScriptAbility::parse(QStringLiteral("Mode$ CantBlockBy | AddStaticAbility$ S | Goad$ True | MustAttack$ True | "
                                            "Secondary$ True | ValidBlocker$ Creature | ValidKeyword$ Landwalk")));
    EXPECT_TRUE(combatRest->hasAddStaticAbility);
    EXPECT_TRUE(combatRest->hasGoad);
    EXPECT_TRUE(combatRest->hasMustAttack);
    EXPECT_TRUE(combatRest->hasSecondary);
    EXPECT_EQ(combatRest->validBlocker, "Creature");
    EXPECT_EQ(combatRest->validKeyword, "Landwalk");

    const auto connive = ConniveSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ Connive | ConniveStage$ Draw | ConniveCtrl$ 2 | ConniveSubject$ 9 | "
                       "ConniveRest$ 3,4 | ConniveNum$ 0 | ConniveLeft$ 5 | Defined$  | ValidTgts$ Creature")));
    EXPECT_TRUE(connive->hasStage);
    EXPECT_EQ(connive->stage, "Draw");
    EXPECT_EQ(connive->stageCtrl, 2);
    EXPECT_EQ(connive->stageSubject, 9);
    EXPECT_TRUE(connive->hasStageRest);
    EXPECT_EQ(connive->stageRest, (QList<int>{3, 4}));
    EXPECT_TRUE(connive->hasConniveNum);
    EXPECT_EQ(connive->conniveNum, 1);
    EXPECT_EQ(connive->conniveLeft, 5);
    EXPECT_TRUE(connive->hasDefined);
    EXPECT_EQ(connive->definedOr(QStringLiteral("Self")), "");
    EXPECT_TRUE(connive->hasValidTgts);
    EXPECT_EQ(
        ConniveSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Connive")))->definedOr(QStringLiteral("Self")),
        "Self");

    const auto copyPerm = CopyPermanentSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ CopyPermanent | ImprintTokens$ True | RememberTokens$ True | Execute$ E | SubAbility$ S")));
    EXPECT_TRUE(copyPerm->imprintTokens);
    EXPECT_TRUE(copyPerm->rememberTokens);
    EXPECT_EQ(copyPerm->execute, "E");
    EXPECT_EQ(copyPerm->subAbility, "S");

    const auto copySpell = CopySpellSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ CopySpellAbility | SubAbility$ S | ValidTgts$ Instant")));
    EXPECT_EQ(copySpell->subAbility, "S");
    EXPECT_TRUE(copySpell->hasValidTgts);
    EXPECT_EQ(copySpell->validTgts, "Instant");

    EXPECT_EQ(DelayedTriggerLineSpec::cached(
                  ScriptAbility::parse(QStringLiteral("DB$ DelayedTrigger | ValidPlayer$ Player.IsRemembered ")))
                  ->validPlayer,
              "Player.IsRemembered");

    const auto destroy = DestroySpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ Destroy | ForgetOtherTargets$ True | MaxTotalTargetCMC$ 3 | NoRegenValid$ Land | "
                       "RememberAllObjects$ True | RememberDestroyed$ True | RememberLKI$ True | "
                       "RememberTargets$ True | ValidCards$ Artifact")));
    EXPECT_TRUE(destroy->forgetOtherTargets);
    EXPECT_TRUE(destroy->hasMaxTotalTargetCMC);
    EXPECT_EQ(destroy->maxTotalTargetCMCRaw, "3");
    EXPECT_EQ(destroy->noRegenValid, "Land");
    EXPECT_TRUE(destroy->rememberAllObjects);
    EXPECT_TRUE(destroy->rememberDestroyed);
    EXPECT_TRUE(destroy->rememberLKI);
    EXPECT_TRUE(destroy->rememberTargets);
    EXPECT_EQ(destroy->validCardsRaw, "Artifact");

    EXPECT_EQ(EmpowerSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Empower | Type$ Angel ")))->type, "Angel");

    EXPECT_EQ(EndureSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Endure")))->definedOr(QStringLiteral("Self")),
              "Self");
    EXPECT_EQ(EndureSpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Endure | Defined$ ")))
                  ->definedOr(QStringLiteral("Self")),
              "");

    const auto enterCopy = EnterCopySpec::cached(ScriptAbility::parse(
        QStringLiteral("Event$ Moved | ChangeType$ Creature | CounterNum$ 2 | CounterType$ P1P1")));
    EXPECT_EQ(enterCopy->changeType, "Creature");
    EXPECT_EQ(enterCopy->counterNum, 2);
    EXPECT_EQ(enterCopy->counterType, "P1P1");
    EXPECT_EQ(enterCopy->choiceTitleOr(QStringLiteral("Pick")), "Pick");
    EXPECT_EQ(enterCopy->spellDescriptionOr(QStringLiteral("Branch")), "Branch");
    EXPECT_EQ(EnterCopySpec::cached(ScriptAbility::parse(QStringLiteral("DB$ Copy | ChoiceTitle$ ")))
                  ->choiceTitleOr(QStringLiteral("Pick")),
              "");

    const auto enterEvent = EnterEventSpec::cached(ScriptAbility::parse(QStringLiteral(
        "Mode$ Continuous | AddColor$ Red | AddKeyword$ Flying | AddReplacementEffect$ R | "
        "AddReplacementEffects$ Rs | AddStaticAbility$ S | Affected$ Card.Self | AffectedDefined$ Self | "
        "CounterNum$ 3 | CounterType$ P1P1 | RemoveAllAbilities$ True | RemoveLandTypes$ True | "
        "SetColor$ Blue")));
    EXPECT_TRUE(enterEvent->hasAddColor);
    EXPECT_EQ(enterEvent->addColor, "Red");
    EXPECT_TRUE(enterEvent->hasAddKeyword);
    EXPECT_TRUE(enterEvent->hasAddReplacementEffect);
    EXPECT_TRUE(enterEvent->hasAddReplacementEffects);
    EXPECT_TRUE(enterEvent->hasAddStaticAbility);
    EXPECT_EQ(enterEvent->affected, "Card.Self");
    EXPECT_EQ(enterEvent->affectedDefined, "Self");
    EXPECT_EQ(enterEvent->counterNum, 3);
    EXPECT_EQ(enterEvent->counterType, "P1P1");
    EXPECT_TRUE(enterEvent->hasRemoveAllAbilities);
    EXPECT_EQ(enterEvent->removeAllAbilitiesRaw, "True");
    EXPECT_TRUE(enterEvent->hasRemoveLandTypes);
    EXPECT_TRUE(enterEvent->hasSetColor);
    EXPECT_EQ(enterEvent->spellDescriptionOr(QStringLiteral("Fallback")), "Fallback");

    EXPECT_EQ(
        EtbCountersSpec::cached(ScriptAbility::parse(QStringLiteral("Event$ Moved | ValidPlayer$ You ")))->validPlayer,
        "You");
}

TEST(TypedLinkSpecsBatch5a2, ParsesAndCachesConvertedSpecs)
{
    const ScriptAbility boardLink = ScriptAbility::parse(
        QStringLiteral("DB$ Destroy | ForgetOtherTargets$ True | RememberTargets$ True | WithTotalCMC$ 4 | "
                       "ValidCard$ Creature "));
    const auto board = EffectSupportBoardEvalSpec::cached(boardLink);
    EXPECT_TRUE(board->forgetOtherTargets);
    EXPECT_TRUE(board->rememberTargets);
    EXPECT_TRUE(board->hasWithTotalCMC);
    EXPECT_EQ(board->withTotalCMCRaw, "4");
    EXPECT_EQ(board->validCard, "Creature");
    EXPECT_EQ(EffectSupportBoardEvalSpec::named(boardLink, QStringLiteral("WithTotalCMC")), "4");
    EXPECT_EQ(EffectSupportBoardEvalSpec::cached(boardLink).get(), board.get());

    EXPECT_EQ(
        EffectSupportCounterMillSpec::cached(ScriptAbility::parse(QStringLiteral("Event$ Moved | ValidPlayer$ You")))
            ->validPlayer,
        "You");

    const auto dmg = EffectSupportDamageSpec::cached(ScriptAbility::parse(
        QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield, Command | PreventionEffect$ True")));
    EXPECT_EQ(dmg->activeZones, (QStringList{QStringLiteral("Battlefield"), QStringLiteral("Command")}));
    EXPECT_TRUE(dmg->preventionEffect);

    const auto draw = EffectSupportDrawSpec::cached(ScriptAbility::parse(QStringLiteral(
        "Event$ Draw | ActivePhases$ Draw | ActiveZones$ Battlefield | Hellbent$ True | IsPresent$ Card.YouOwn | "
        "Number$ GE2 | PlayerTurn$ True | PresentCompare$ EQ0 | PresentZone$ Library | ValidCause$ Cycling | "
        "ValidPlayer$ You")));
    EXPECT_TRUE(draw->hasActivePhases);
    EXPECT_EQ(draw->activePhasesRaw, "Draw");
    EXPECT_TRUE(draw->hasActiveZones);
    EXPECT_EQ(draw->activeZones, "Battlefield");
    EXPECT_TRUE(draw->hellbent);
    EXPECT_EQ(draw->isPresent, "Card.YouOwn");
    EXPECT_EQ(draw->number, "GE2");
    EXPECT_TRUE(draw->playerTurn);
    EXPECT_EQ(draw->presentCompare, "EQ0");
    EXPECT_EQ(draw->presentZone, "Library");
    EXPECT_TRUE(draw->hasValidCause);
    EXPECT_EQ(draw->validCause, "Cycling");
    EXPECT_EQ(draw->validPlayer, "You");

    EXPECT_TRUE(
        EffectSupportMoveVerdictSpec::cached(ScriptAbility::parse(QStringLiteral("Event$ Moved | RetiresEffect$ True")))
            ->hasRetiresEffect);

    const auto gates = EffectSupportReplacementGatesSpec::cached(ScriptAbility::parse(
        QStringLiteral("Event$ AddCounter | AllCounterTypes$ True | Choices$ A | CounterType$ P1P1 | "
                       "AlwaysReplace$ True | Prevent$ True | PreventionEffect$ True")));
    EXPECT_TRUE(gates->allCounterTypes);
    EXPECT_TRUE(gates->hasChoices);
    EXPECT_EQ(gates->counterType, "P1P1");
    EXPECT_TRUE(gates->alwaysReplace);
    EXPECT_TRUE(gates->prevent);
    EXPECT_TRUE(gates->preventionEffect);

    const auto kw = KeywordStaticsSpec::cached(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | AddKeyword$ Flying | AddStaticAbility$ S | AffectedDefined$ Self | "
                       "CantHaveKeyword$ Trample | EffectZone$ Battlefield | KeywordDefined$ Card.Self | "
                       "RemoveAllAbilities$ True")));
    EXPECT_TRUE(kw->hasAddKeyword);
    EXPECT_TRUE(kw->hasAddStaticAbility);
    EXPECT_EQ(kw->affectedDefined, "Self");
    EXPECT_TRUE(kw->hasCantHaveKeyword);
    EXPECT_TRUE(kw->hasEffectZone);
    EXPECT_EQ(kw->keywordDefined, "Card.Self");
    EXPECT_TRUE(kw->hasRemoveAllAbilities);

    const auto life = LifeSpec::cached(ScriptAbility::parse(QStringLiteral(
        "DB$ SetLife | ChoicePrompt$ Pick | ForgetOtherTargets$ True | LifeAmount$ X | Mode$ Power | "
        "Redistribute$ True | RememberDifference$ True | RememberOwnLoss$ True | RememberTargets$ True | "
        "TargetMax$ 2")));
    EXPECT_EQ(life->choicePrompt, "Pick");
    EXPECT_EQ(life->definedOr(QStringLiteral("You")), "You");
    EXPECT_TRUE(life->forgetOtherTargets);
    EXPECT_EQ(life->lifeAmount, "X");
    EXPECT_EQ(life->mode, "Power");
    EXPECT_TRUE(life->hasRedistribute);
    EXPECT_TRUE(life->rememberDifference);
    EXPECT_TRUE(life->rememberOwnLoss);
    EXPECT_TRUE(life->rememberTargets);
    EXPECT_EQ(life->targetMax, "2");

    EXPECT_EQ(LifeReplaceSpec::cached(ScriptAbility::parse(QStringLiteral("Event$ GainLife | ValidPlayer$ You")))
                  ->validPlayer,
              "You");

    const auto phases = PhasesSpec::cached(ScriptAbility::parse(QStringLiteral(
        "DB$ Phases | AllValid$ Creature | AnyNumber$ True | AtEOT$ PhaseIn | ConditionActivationLimit$ EQ1 | "
        "ConditionPhases$ Combat | Defined$ Self | PhaseInOrOut$ True | ValidTgts$ Creature")));
    EXPECT_TRUE(phases->hasAllValid);
    EXPECT_EQ(phases->allValid, "Creature");
    EXPECT_TRUE(phases->hasAnyNumber);
    EXPECT_EQ(phases->atEOTRaw, "PhaseIn");
    EXPECT_TRUE(phases->hasConditionActivationLimit);
    EXPECT_EQ(phases->conditionActivationLimit, "EQ1");
    EXPECT_TRUE(phases->hasConditionPhases);
    EXPECT_EQ(phases->conditionPhasesRaw, "Combat");
    EXPECT_TRUE(phases->hasDefined);
    EXPECT_EQ(phases->defined, "Self");
    EXPECT_TRUE(phases->hasPhaseInOrOut);
    EXPECT_TRUE(phases->hasValidTgts);

    const auto pt = PtStaticsSpec::cached(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | AddStaticAbility$ S | EffectZone$ Command | Station$ 4")));
    EXPECT_TRUE(pt->hasAddStaticAbility);
    EXPECT_TRUE(pt->hasEffectZone);
    EXPECT_TRUE(pt->hasStation);

    const auto body = ReplacementBodySpec::cached(ScriptAbility::parse(QStringLiteral(
        "DB$ Draw | Choices$ A, B | ClearRemembered$ True | ConditionCheckSVar$ X | ConditionPresent$ Creature | "
        "CounterType$ P1P1 | DamageSource$ EffectSource | Destination$ Exile | Origin$ Command | "
        "RememberChosen$ True | RememberDrawn$ True | RememberRemoved$ True | SacValid$ Self | SubAbility$ S | "
        "ValidTgts$ Player | Upto$ True | ChooseSubAbility$ C")));
    EXPECT_EQ(body->choicePromptOr(QStringLiteral("Pick")), "Pick");
    EXPECT_EQ(body->choiceTitleOr(QStringLiteral("Title")), "Title");
    EXPECT_EQ(body->choices, "A, B");
    EXPECT_TRUE(body->clearRemembered);
    EXPECT_TRUE(body->hasConditionCheckSVar);
    EXPECT_EQ(body->conditionPresent, "Creature");
    EXPECT_EQ(body->counterType, "P1P1");
    EXPECT_EQ(body->damageSource, "EffectSource");
    EXPECT_EQ(body->definedOr(QStringLiteral("You")), "You");
    EXPECT_EQ(body->destination, "Exile");
    EXPECT_EQ(body->origin, "Command");
    EXPECT_TRUE(body->rememberChosen);
    EXPECT_TRUE(body->hasRememberDrawn);
    EXPECT_TRUE(body->rememberRemoved);
    EXPECT_EQ(body->sacValid, "Self");
    EXPECT_EQ(body->subAbility, "S");
    EXPECT_TRUE(body->hasValidTgts);
    EXPECT_EQ(body->firstUnsupportedDrawKey, "Upto");
    EXPECT_EQ(body->firstUnsupportedChoiceKey, "ChooseSubAbility");

    const auto rs = RulesSupportSpec::cached(ScriptAbility::parse(QStringLiteral(
        "Mode$ Continuous | NoRegen$ True | AddColor$ Red | AddHiddenKeyword$ H | AddKeyword$ Flying | "
        "AddStaticAbility$ S | AddReplacementEffect$ R1 | AddReplacementEffects$ R2 | Affected$ Card.Self | "
        "AffectedDefined$ Self | CharacteristicDefining$ True | EffectZone$ Command | ExcludeZone$ Hand | "
        "Execute$ E | Goad$ True | RemoveAllAbilities$ True | SetColor$ Blue | SetPower$ 3 | SetToughness$ abc | "
        "SubAbility$ S")));
    EXPECT_TRUE(rs->noRegen);
    EXPECT_TRUE(rs->hasAddColor);
    EXPECT_TRUE(rs->hasAddHiddenKeyword);
    EXPECT_TRUE(rs->hasAddKeyword);
    EXPECT_TRUE(rs->hasAddStaticAbility);
    EXPECT_EQ(rs->addReplacementEffectRaw, "R1");
    EXPECT_EQ(rs->addReplacementEffectsRaw, "R2");
    EXPECT_EQ(rs->affected, "Card.Self");
    EXPECT_EQ(rs->affectedDefined, "Self");
    EXPECT_TRUE(rs->characteristicDefining);
    EXPECT_TRUE(rs->hasEffectZone);
    EXPECT_TRUE(rs->hasExcludeZone);
    EXPECT_EQ(rs->execute, "E");
    EXPECT_TRUE(rs->hasGoad);
    EXPECT_TRUE(rs->hasRemoveAllAbilities);
    EXPECT_TRUE(rs->hasSetColor);
    EXPECT_TRUE(rs->setPowerOk);
    EXPECT_EQ(rs->setPower, 3);
    EXPECT_FALSE(rs->setToughnessOk);
    EXPECT_EQ(rs->subAbility, "S");

    const auto tap = TapUntapSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ Tap | CardChoices$ Creature | ChoiceAmount$ 2 | ChoiceExactly$ True | CrewPower$ 3 | "
                       "Defined$ Self | RememberTapped$ True | Tapper$ You | UntapExactly$ True | UntapType$ Land | "
                       "ValidTgts$ Permanent")));
    EXPECT_TRUE(tap->hasCardChoices);
    EXPECT_EQ(tap->cardChoicesRaw, "Creature");
    EXPECT_TRUE(tap->hasChoiceAmount);
    EXPECT_TRUE(tap->choiceAmountOk);
    EXPECT_EQ(tap->choiceAmount, 2);
    EXPECT_TRUE(tap->choiceExactly);
    EXPECT_EQ(tap->choicePromptOr(QStringLiteral("Tap")), "Tap");
    EXPECT_TRUE(tap->crewPowerOk);
    EXPECT_EQ(tap->crewPower, 3);
    EXPECT_TRUE(tap->hasDefined);
    EXPECT_EQ(tap->defined, "Self");
    EXPECT_TRUE(tap->hasRememberTapped);
    EXPECT_TRUE(tap->rememberTapped);
    EXPECT_EQ(tap->tapper, "You");
    EXPECT_TRUE(tap->untapExactly);
    EXPECT_TRUE(tap->hasUntapType);
    EXPECT_EQ(tap->untapType, "Land");
    EXPECT_TRUE(tap->hasValidTgts);

    const auto tokRep =
        TokenReplaceSpec::cached(ScriptAbility::parse(QStringLiteral("Event$ Token | ValidPlayer$ You")));
    EXPECT_TRUE(tokRep->hasValidPlayer);
    EXPECT_EQ(tokRep->validPlayer, "You");
    EXPECT_FALSE(tokRep->hasValidToken);
    EXPECT_EQ(tokRep->validTokenOr(QStringLiteral("Card")), "Card");

    EXPECT_EQ(TransformLinesSpec::cached(ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Description$ Flip ")))
                  ->description,
              "Flip");

    const auto trigOffer = TriggerOffersSpec::cached(
        ScriptAbility::parse(QStringLiteral("Mode$ Always | Description$ D | Execute$  E  | TriggerDescription$ TD")));
    EXPECT_EQ(trigOffer->description, "D");
    EXPECT_EQ(trigOffer->execute, "E");
    EXPECT_EQ(trigOffer->triggerDescription, "TD");

    const auto goad = GoadSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ Goad | Defined$ Targeted | Duration$ Permanent | NoLonger$ True | RememberGoaded$ True | "
                       "ValidTgts$ Creature")));
    EXPECT_TRUE(goad->hasDefined);
    EXPECT_EQ(goad->defined, "Targeted");
    EXPECT_EQ(goad->duration, "Permanent");
    EXPECT_TRUE(goad->noLonger);
    EXPECT_TRUE(goad->rememberGoaded);
    EXPECT_TRUE(goad->hasValidTgts);
    EXPECT_EQ(goad->validTgtsRaw, "Creature");
}

TEST(TypedLinkSpecsBatch5a3, ParsesAndCachesConvertedSpecs)
{
    const ScriptAbility abLink = ScriptAbility::parse(QStringLiteral(
        "AB$ Pump | ActivationZone$ Hand | AdditionalActivationZone$ Graveyard | CrewPower$ 3 | SpellDescription$ Go"));
    const auto ab = AbilitiesSpec::cached(abLink);
    EXPECT_EQ(ab.get(), AbilitiesSpec::cached(abLink).get());
    EXPECT_EQ(ab->activationZone, "Hand");
    EXPECT_EQ(ab->additionalActivationZone, "Graveyard");
    EXPECT_TRUE(ab->crewPowerOk);
    EXPECT_EQ(ab->crewPower, 3);
    EXPECT_EQ(ab->spellDescription, "Go");

    const auto ce = CardEffectsSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ DealDamage | CanRepeatModes$ true | Choices$ A,B | RememberTargets$ "
                                            "True | __RepeatLinks$ 2 | Radiance$ True")));
    EXPECT_TRUE(ce->canRepeatModes);
    EXPECT_EQ(ce->choices, (QStringList{QStringLiteral("A"), QStringLiteral("B")}));
    EXPECT_TRUE(ce->rememberTargets);
    EXPECT_EQ(ce->repeatLinks, 2);
    EXPECT_TRUE(ce->radiance);

    const auto ch = ChooseLineSpec::cached(ScriptAbility::parse(QStringLiteral(
        "DB$ ChooseCard | ChoiceTitle$ Pick | ChoiceZone$ Hand | Mandatory$ True | RememberChosen$ True")));
    EXPECT_EQ(ch->choiceTitle, "Pick");
    EXPECT_EQ(ch->choiceZoneOr(QStringLiteral("Library")), "Hand");
    EXPECT_TRUE(ch->mandatory);
    EXPECT_TRUE(ch->rememberChosen);
    EXPECT_EQ(ch->definedOr(QStringLiteral("You")), "You");

    const auto cd = CounterDefinedSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ PutCounter | CounterNum$ 3 | CounterType$ P1P1 | RememberPut$ True | Subtract$ True")));
    EXPECT_TRUE(cd->hasCounterNum);
    EXPECT_TRUE(cd->counterNumOk);
    EXPECT_EQ(cd->counterNum, 3);
    EXPECT_EQ(cd->counterType, "P1P1");
    EXPECT_TRUE(cd->rememberPut);
    EXPECT_TRUE(cd->subtract);

    const auto es = EffectStaticLineSpec::cached(ScriptAbility::parse(QStringLiteral(
        "DB$ Effect | Duration$ Permanent | ImprintOnHost$ True | __StartsOnTurnOf$ 1 | Name$ EffectTest")));
    EXPECT_EQ(es->duration, "Permanent");
    EXPECT_TRUE(es->imprintOnHost);
    EXPECT_TRUE(es->hasStartsOnTurnOf);
    EXPECT_EQ(es->startsOnTurnOfRaw, "1");
    EXPECT_EQ(es->name, "EffectTest");

    const auto fight = FightSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ Fight | Defined$ Self | ExcessSVar$ X | TargetMin$ 0")));
    EXPECT_TRUE(fight->hasDefined);
    EXPECT_EQ(fight->defined, "Self");
    EXPECT_EQ(fight->excessSVar, "X");
    EXPECT_EQ(fight->targetMin, "0");

    const auto gl = GameLineSpec::cached(ScriptAbility::parse(QStringLiteral(
        "Mode$ Continuous | ActiveZones$ Battlefield | CounterNum$ 2 | Mandatory$ True | ValidPlayer$ You")));
    EXPECT_EQ(gl->activeZones, "Battlefield");
    EXPECT_TRUE(gl->counterNumOk);
    EXPECT_EQ(gl->counterNum, 2);
    EXPECT_TRUE(gl->mandatory);
    EXPECT_EQ(gl->validPlayer, "You");

    const auto ge = GuardedEffectSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ DealDamage | NumDmg$ 4 | ClearRemembered$ True | Shuffle$ True")));
    EXPECT_TRUE(ge->numDmgIsInt);
    EXPECT_TRUE(ge->clearRemembered);
    EXPECT_TRUE(ge->shuffle);

    const auto ll = LibraryLookSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ Dig | FaceDown$ True | FaceDownPower$ 2 | FaceDownToughness$ 3 | "
                                            "WithCountersAmount$ 2 | FromBottom$ True")));
    EXPECT_TRUE(ll->faceDown);
    EXPECT_TRUE(ll->faceDownPowerOk);
    EXPECT_EQ(ll->faceDownPower, 2);
    EXPECT_TRUE(ll->faceDownToughnessOk);
    EXPECT_EQ(ll->faceDownToughness, 3);
    EXPECT_TRUE(ll->withCountersAmountOk);
    EXPECT_EQ(ll->withCountersAmount, 2);
    EXPECT_TRUE(ll->fromBottom);

    const auto le = LinkExpandSpec::cached(ScriptAbility::parse(QStringLiteral(
        "DB$ Charm | Pawprint$ 5 | ConditionPresent$ Card | Subtract$ True | CanRepeatModes$ TRUE | Choices$ M1,M2")));
    EXPECT_EQ(le->pawprint, 5);
    EXPECT_EQ(le->conditionPresent, "Card");
    EXPECT_TRUE(le->subtract);
    EXPECT_TRUE(le->canRepeatModes);
    EXPECT_EQ(le->choicesComma, (QStringList{QStringLiteral("M1"), QStringLiteral("M2")}));
    EXPECT_EQ(le->branchConditionSVarCompareOr(QStringLiteral("GE1")), "GE1");

    const auto mana = ManaSpec::cached(
        ScriptAbility::parse(QStringLiteral("AB$ Mana | ManaAbility$ True | NumDmg$ 2 | PowerUp$ true | Produced$ G")));
    EXPECT_TRUE(mana->manaAbility);
    EXPECT_TRUE(mana->numDmgOk);
    EXPECT_EQ(mana->numDmg, 2);
    EXPECT_TRUE(mana->powerUp);
    EXPECT_EQ(mana->produced, "G");

    const auto mg = MinigameSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ Clash | NumCards$ 3 | RememberClasher$ True | Zone$ Library")));
    EXPECT_TRUE(mg->numCardsOk);
    EXPECT_EQ(mg->numCards, 3);
    EXPECT_TRUE(mg->rememberClasher);
    EXPECT_EQ(mg->zone, "Library");

    const auto rep = RepeatLineSpec::cached(
        ScriptAbility::parse(QStringLiteral("DB$ Repeat | MaxRepeat$ 4 | RepeatCheckSVar$ X | SubAbility$ Next")));
    EXPECT_EQ(rep->maxRepeat, "4");
    EXPECT_EQ(rep->repeatCheckSVar, "X");
    EXPECT_EQ(rep->subAbility, "Next");

    const auto rs = ResolveSegmentSpec::cached(ScriptAbility::parse(QStringLiteral(
        "DB$ ChooseCard | ChoiceZone$ Graveyard | NumCards$ 3 | EmptyRemembered$ True | ClearRemembered$ True")));
    EXPECT_TRUE(rs->choosesFromGraveyard);
    EXPECT_EQ(rs->numCards, 3);
    EXPECT_TRUE(rs->emptyRememberedRaw);
    EXPECT_TRUE(rs->clearRemembered);

    const auto rss = ResolveSegmentSupportSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ ChangeZone | Destination$ Hand | NoShuffle$ True | CharacteristicDefining$ True")));
    EXPECT_EQ(rss->destination, "Hand");
    EXPECT_TRUE(rss->noShuffle);
    EXPECT_TRUE(rss->characteristicDefining);

    const auto rt = ResolveTargetsSpec::cached(ScriptAbility::parse(
        QStringLiteral("DB$ Pump | TargetMin$ 0 | TargetMax$ 3 | TargetUnique$ True | CanRepeatModes$ true")));
    EXPECT_TRUE(rt->targetMinOk);
    EXPECT_EQ(rt->targetMin, 0);
    EXPECT_EQ(rt->targetMinRaw, "0");
    EXPECT_TRUE(rt->targetMaxOk);
    EXPECT_EQ(rt->targetMax, 3);
    EXPECT_TRUE(rt->targetUnique);
    EXPECT_TRUE(rt->canRepeatModes);

    const auto zl = ZoneLineSpec::cached(ScriptAbility::parse(QStringLiteral(
        "DB$ ChangeZone | AnyNumber$ True | WithTotalCardTypes$ 4 | Origin$ Hand | Destination$ Battlefield")));
    EXPECT_TRUE(zl->anyNumber);
    EXPECT_EQ(zl->withTotalCardTypes, 4);
    EXPECT_EQ(zl->origin, "Hand");
    EXPECT_EQ(zl->destination, "Battlefield");
}
