// t5b-cont-gains-abilities-of: the Continuous `GainsAbilitiesOf$` family. The offer path reads
// `GainsAbilitiesOfDefined$ Self|ChosenCard` and the `GainsValidAbilities$ Activated...` filter; the forms it cannot
// run (per-turn limits, triggered abilities, full-text copies, remembered/exiled links) keep a reason.
// Scripts are made-up cards; the shapes are the ones Forge cards use.

#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace faceOf(const QString &body)
{
    return CardScript::parse(QStringLiteral("Name:Test Grantor\nManaCost:2\nTypes:Creature Ooze\nPT:1/1\n") + body)
        .faces.value(0);
}

QStringList reasonsOf(const QString &body)
{
    return checkSupport(faceOf(body)).vetoReasons;
}

const QString kGains = QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | EffectZone$ Battlefield | ");

GainedAbilities gainsOf(const QString &rest)
{
    const CardFace face = faceOf(kGains + rest);
    return GainedAbilities::parse(face.statics.value(0), face);
}
} // namespace

TEST(T5ContGainsAbilitiesOfTest, FilterFormsTheOfferPathApplies)
{
    for (const char *filter : {"Activated", "Activated.Loyalty", "Activated.!Loyalty", "Activated.!ManaAbility",
                               "Activated.!Loyalty.!ManaAbility"}) {
        const QString rest =
            QStringLiteral("GainsAbilitiesOf$ Creature | GainsValidAbilities$ %1").arg(QLatin1String(filter));
        EXPECT_EQ(reasonsOf(kGains + rest), QStringList()) << filter;
    }
}

TEST(T5ContGainsAbilitiesOfTest, DefinedSelfAndChosenCardRun)
{
    EXPECT_EQ(reasonsOf(kGains + QStringLiteral("GainsAbilitiesOfDefined$ Self")), QStringList());
    EXPECT_EQ(reasonsOf(kGains + QStringLiteral("GainsAbilitiesOfDefined$ ChosenCard")), QStringList());
}

TEST(T5ContGainsAbilitiesOfTest, TheFilterKeepsOnlyTheNamedAbilities)
{
    const ScriptAbility mana = ScriptAbility::parse(QStringLiteral("AB$ Mana | Cost$ T | Produced$ G"));
    const ScriptAbility loyalty =
        ScriptAbility::parse(QStringLiteral("AB$ Proliferate | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True"));
    const ScriptAbility plain = ScriptAbility::parse(QStringLiteral("AB$ GainLife | Cost$ 1 | LifeAmount$ 1"));

    const GainedAbilities all = gainsOf(QStringLiteral("GainsAbilitiesOf$ Creature | GainsValidAbilities$ Activated"));
    for (const ScriptAbility &line : {mana, loyalty, plain}) {
        EXPECT_TRUE(all.filter.accepts(line)) << line.api.toStdString();
    }

    const GainedAbilities loyaltyOnly =
        gainsOf(QStringLiteral("GainsAbilitiesOf$ Creature | GainsValidAbilities$ Activated.Loyalty"));
    EXPECT_TRUE(loyaltyOnly.filter.accepts(loyalty));
    EXPECT_FALSE(loyaltyOnly.filter.accepts(plain));
    EXPECT_FALSE(loyaltyOnly.filter.accepts(mana));

    const GainedAbilities nonLoyalty =
        gainsOf(QStringLiteral("GainsAbilitiesOf$ Creature | GainsValidAbilities$ Activated.!Loyalty"));
    EXPECT_FALSE(nonLoyalty.filter.accepts(loyalty));
    EXPECT_TRUE(nonLoyalty.filter.accepts(plain));

    const GainedAbilities nonMana =
        gainsOf(QStringLiteral("GainsAbilitiesOf$ Creature | GainsValidAbilities$ Activated.!ManaAbility"));
    EXPECT_FALSE(nonMana.filter.accepts(mana));
    EXPECT_TRUE(nonMana.filter.accepts(plain));
    EXPECT_TRUE(nonMana.filter.accepts(loyalty));
}

TEST(T5ContGainsAbilitiesOfTest, EveryOtherFormStaysManual)
{
    for (const char *rest :
         {"GainsAbilitiesOf$ Creature | GainsValidAbilities$ Triggered",
          "GainsAbilitiesOf$ Creature | GainsValidAbilities$ Activated.Something",
          "GainsAbilitiesOf$ Creature | GainsValidAbilities$ Activated.",
          "GainsAbilitiesOf$ Creature | GainTextOf$ TopOfGraveyard.Creature",
          "GainsAbilitiesOf$ Creature | GainTextOf$ TopOfGraveyard.Creature | GainTextAbilities$ X",
          "GainsAbilitiesOfDefined$ RememberedLKI", "GainsAbilitiesOfDefined$ ExiledWith",
          "GainsAbilitiesOf$ Creature | GainsAbilitiesOfZones$ Library", "GainsAbilitiesOf$ Creature.ExiledWithSource",
          "GainsAbilitiesOf$ Creature | GainsAbilitiesOfDefined$ Self"}) {
        const QStringList reasons = reasonsOf(kGains + QLatin1String(rest));
        EXPECT_TRUE(std::any_of(reasons.cbegin(), reasons.cend(),
                                [](const QString &reason) {
                                    return reason.startsWith(QLatin1String("static-param:Continuous.Gain")) ||
                                           reason.startsWith(QLatin1String("param:Continuous.Gain")) ||
                                           reason.startsWith(QLatin1String("zone:")) ||
                                           reason.startsWith(QLatin1String("valid:"));
                                }))
            << rest << " -> " << reasons.join(',').toStdString();
    }
}

TEST(T5ContGainsAbilitiesOfTest, GainsTriggerAbsOfIsRead)
{
    // #2494 reads the trigger half of the gain; its selector is judged like GainsAbilitiesOf$.
    const QStringList reasons =
        reasonsOf(kGains + QStringLiteral("GainsAbilitiesOf$ Creature | GainsTriggerAbsOf$ Creature"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(T5ContGainsAbilitiesOfTest, ALimitIsReadBesideTheFilter)
{
    // GainsAbilitiesLimitPerTurn$ N is the gain's own key: the activate path counts N uses per turn.
    const GainedAbilities gains = gainsOf(
        QStringLiteral("GainsAbilitiesOf$ Creature | GainsValidAbilities$ Activated | GainsAbilitiesLimitPerTurn$ 1"));
    EXPECT_EQ(gains.limitPerTurn, 1);
    EXPECT_TRUE(gains.unsupported.isEmpty()) << gains.unsupported.join(',').toStdString();
    // A limit the server can't count keeps the key named.
    const QStringList reasons =
        reasonsOf(kGains + QStringLiteral("GainsAbilitiesOf$ Creature | GainsAbilitiesLimitPerTurn$ X"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Continuous.GainsAbilitiesLimitPerTurn")))
        << reasons.join(',').toStdString();
}
