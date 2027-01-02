// The typed read side of a link: each accessor reads its own key, and an absent key reads as its default.
// Also covers the parsed, typed, cached per-API `*Spec` structs replacing pass-through `link_specs/*` views.
#include <QByteArray>
#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/airbend_spec.h>
#include <libcockatrice/rules/effects/balance_spec.h>
#include <libcockatrice/rules/effects/day_time_spec.h>
#include <libcockatrice/rules/effects/detain_spec.h>
#include <libcockatrice/rules/effects/discover_spec.h>
#include <libcockatrice/rules/effects/exchange_text_box_spec.h>
#include <libcockatrice/rules/effects/explore_spec.h>
#include <libcockatrice/rules/effects/multiply_counter_spec.h>
#include <libcockatrice/rules/effects/proliferate_spec.h>
#include <libcockatrice/rules/effects/put_sticker_spec.h>
#include <libcockatrice/rules/effects/ripple_spec.h>
#include <libcockatrice/rules/effects/soulbond_spec.h>
#include <libcockatrice/rules/effects/tap_untap_all_spec.h>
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
