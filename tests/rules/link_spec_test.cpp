// The typed read side of a link: each accessor reads its own key, and an absent key reads as its default.
// Also covers the parsed, typed, cached per-API `*Spec` structs replacing pass-through `link_specs/*` views.
#include <QByteArray>
#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/add_phase_spec.h>
#include <libcockatrice/rules/effects/airbend_spec.h>
#include <libcockatrice/rules/effects/alter_attribute_spec.h>
#include <libcockatrice/rules/effects/balance_spec.h>
#include <libcockatrice/rules/effects/change_speed_spec.h>
#include <libcockatrice/rules/effects/change_text_spec.h>
#include <libcockatrice/rules/effects/control_player_spec.h>
#include <libcockatrice/rules/effects/day_time_spec.h>
#include <libcockatrice/rules/effects/debuff_spec.h>
#include <libcockatrice/rules/effects/detain_spec.h>
#include <libcockatrice/rules/effects/dig_until_spec.h>
#include <libcockatrice/rules/effects/discover_spec.h>
#include <libcockatrice/rules/effects/each_damage_spec.h>
#include <libcockatrice/rules/effects/exchange_text_box_spec.h>
#include <libcockatrice/rules/effects/explore_spec.h>
#include <libcockatrice/rules/effects/extra_turn_spec.h>
#include <libcockatrice/rules/effects/make_card_spec.h>
#include <libcockatrice/rules/effects/multiply_counter_spec.h>
#include <libcockatrice/rules/effects/must_block_spec.h>
#include <libcockatrice/rules/effects/peek_reveal_spec.h>
#include <libcockatrice/rules/effects/prevent_damage_spec.h>
#include <libcockatrice/rules/effects/proliferate_spec.h>
#include <libcockatrice/rules/effects/protection_all_spec.h>
#include <libcockatrice/rules/effects/protection_effect_spec.h>
#include <libcockatrice/rules/effects/put_sticker_spec.h>
#include <libcockatrice/rules/effects/regenerate_spec.h>
#include <libcockatrice/rules/effects/remove_from_combat_spec.h>
#include <libcockatrice/rules/effects/restart_game_spec.h>
#include <libcockatrice/rules/effects/ring_tempts_spec.h>
#include <libcockatrice/rules/effects/ripple_spec.h>
#include <libcockatrice/rules/effects/seek_spec.h>
#include <libcockatrice/rules/effects/soulbond_spec.h>
#include <libcockatrice/rules/effects/tap_untap_all_spec.h>
#include <libcockatrice/rules/effects/target_only_spec.h>
#include <libcockatrice/rules/effects/time_travel_spec.h>
#include <libcockatrice/rules/effects/vote_done_spec.h>
#include <libcockatrice/rules/link_specs/goad_link_spec.h>
#include <libcockatrice/rules/link_specs/zone_link_spec.h>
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
    const ScriptAbility link = ScriptAbility::parse(QStringLiteral("DB$ Goad"));
    const GoadLinkSpec spec(link);
    EXPECT_FALSE(spec.hasDefined());
    EXPECT_EQ(spec.defined(), QString());
    EXPECT_EQ(spec.duration(QStringLiteral("UntilYourNextTurn")), "UntilYourNextTurn");
    EXPECT_EQ(spec.named(QStringLiteral("NoSuchKey")), QString());
    EXPECT_FALSE(spec.hasNamed(QStringLiteral("NoSuchKey")));
}

TEST(LinkSpec, PresentKeysReadTheirOwnValue)
{
    const ScriptAbility link =
        ScriptAbility::parse(QStringLiteral("DB$ Goad | Defined$ Targeted | Duration$ Permanent"));
    const GoadLinkSpec spec(link);
    EXPECT_TRUE(spec.hasDefined());
    EXPECT_EQ(spec.defined(), "Targeted");
    EXPECT_EQ(spec.duration(), "Permanent");
}

TEST(LinkSpec, IsAViewOfTheLink)
{
    ScriptAbility link = ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | Origin$ Hand"));
    const ZoneLinkSpec spec(link);
    EXPECT_EQ(spec.origin(), "Hand");
    link = ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | Origin$ Library"));
    EXPECT_EQ(spec.origin(), "Library");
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
