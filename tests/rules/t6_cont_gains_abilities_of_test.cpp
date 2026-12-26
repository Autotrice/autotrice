// t6-cont-gains-abilities-of: a Continuous `GainsAbilitiesOf$` line names only the keys it cannot read. The first
// pass read `GainsAbilitiesOfDefined$ Self|ChosenCard`, the `GainsValidAbilities$ Activated...` filters and the
// Battlefield / Graveyard / Exile zones; this pass attributes each refusal to its own key instead of reporting every
// Gains* key on the line. Scripts are made-up cards.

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

bool hasGainsKeyReason(const QStringList &reasons)
{
    return std::any_of(reasons.cbegin(), reasons.cend(), [](const QString &reason) {
        return reason.startsWith(QLatin1String("static-param:Continuous.Gain"));
    });
}
} // namespace

TEST(T6ContGainsAbilitiesOfTest, EveryKeyTheGainReadsIsQuiet)
{
    for (const char *rest : {"GainsAbilitiesOf$ Creature | GainsValidAbilities$ Activated",
                             "GainsAbilitiesOf$ Creature | GainsAbilitiesOfZones$ Exile",
                             "GainsAbilitiesOfDefined$ Self | GainsValidAbilities$ Activated.Loyalty",
                             "GainsAbilitiesOfDefined$ ChosenCard | GainsValidAbilities$ Activated.!Loyalty",
                             "GainsAbilitiesOf$ Creature | IsPresent$ Swamp.YouCtrl"}) {
        const QStringList reasons = reasonsOf(kGains + QLatin1String(rest));
        EXPECT_FALSE(hasGainsKeyReason(reasons)) << rest << " -> " << reasons.join(',').toStdString();
    }
}

TEST(T6ContGainsAbilitiesOfTest, AnUnreadSiblingKeyNamesOnlyItself)
{
    // The gain reads ManaConversion$ (#3750), but not this value: the keys it did read stay quiet.
    const QStringList reasons =
        reasonsOf(kGains + QStringLiteral("GainsAbilitiesOf$ Creature | GainsValidAbilities$ Activated | "
                                          "ManaConversion$ Nonsense"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Continuous.ManaConversion"))) << reasons.join(',').toStdString();
    EXPECT_FALSE(hasGainsKeyReason(reasons)) << reasons.join(',').toStdString();
}

TEST(T6ContGainsAbilitiesOfTest, ALinkSelectorNamesTheLink)
{
    // Since #2904 the cards exiled with the source are read in exile (Dark Impostor), and only there.
    const QStringList exiled = reasonsOf(kGains + QStringLiteral("GainsAbilitiesOf$ Creature.ExiledWithSource | "
                                                                 "GainsAbilitiesOfZones$ Exile"));
    EXPECT_TRUE(exiled.isEmpty()) << exiled.join(',').toStdString();
    const QStringList reasons = reasonsOf(kGains + QStringLiteral("GainsAbilitiesOf$ Creature.ExiledWithSource"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("valid:Creature.ExiledWithSource"))) << reasons.join(',').toStdString();
    EXPECT_FALSE(hasGainsKeyReason(reasons)) << reasons.join(',').toStdString();
}

TEST(T6ContGainsAbilitiesOfTest, AZoneOutsideTheWalkNamesTheZone)
{
    const QStringList reasons =
        reasonsOf(kGains + QStringLiteral("GainsAbilitiesOf$ Creature | GainsAbilitiesOfZones$ Library"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("zone:Library"))) << reasons.join(',').toStdString();
    EXPECT_FALSE(hasGainsKeyReason(reasons)) << reasons.join(',').toStdString();
}

TEST(T6ContGainsAbilitiesOfTest, GainsFormsTheServerDoesNotRunStillNameTheirKey)
{
    // #2494 reads GainsTriggerAbsOf$, so it is no longer one of these.
    EXPECT_TRUE(
        reasonsOf(kGains + QStringLiteral("GainsAbilitiesOf$ Creature | GainsTriggerAbsOf$ Creature")).isEmpty());
    // GainsAbilitiesLimitPerTurn$ N is read (the activate path counts it), so it is no longer one of these.
    EXPECT_TRUE(
        reasonsOf(kGains + QStringLiteral("GainsAbilitiesOf$ Creature | GainsAbilitiesLimitPerTurn$ 1")).isEmpty());
    for (const char *rest : {"GainsAbilitiesOf$ Creature | GainTextOf$ TopOfGraveyard.Creature"}) {
        const QStringList reasons = reasonsOf(kGains + QLatin1String(rest));
        EXPECT_TRUE(hasGainsKeyReason(reasons)) << rest << " -> " << reasons.join(',').toStdString();
        EXPECT_FALSE(reasons.contains(QStringLiteral("static-param:Continuous.GainsAbilitiesOf")))
            << rest << " -> " << reasons.join(',').toStdString();
    }
}

TEST(T6ContGainsAbilitiesOfTest, AnUnreadDefinedFormNamesItsParam)
{
    const QStringList reasons = reasonsOf(kGains + QStringLiteral("GainsAbilitiesOfDefined$ ExiledWith"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Continuous.GainsAbilitiesOfDefined")))
        << reasons.join(',').toStdString();
    EXPECT_FALSE(hasGainsKeyReason(reasons)) << reasons.join(',').toStdString();
}

TEST(T6ContGainsAbilitiesOfTest, AChosenCardSelectorIsRead)
{
    // factsOf reads the source's chosen cards, so the selector form runs like GainsAbilitiesOfDefined$ ChosenCard.
    const QStringList reasons =
        reasonsOf(kGains + QStringLiteral("GainsAbilitiesOf$ Card.ChosenCard | GainsAbilitiesOfZones$ Exile"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(T6ContGainsAbilitiesOfTest, ParseTracksEachKey)
{
    const CardFace face =
        faceOf(kGains + QStringLiteral("GainsAbilitiesOf$ Creature | GainsAbilitiesOfZones$ Library"));
    const GainedAbilities gains = GainedAbilities::parse(face.statics.value(0), face);
    EXPECT_FALSE(gains.supported());
    EXPECT_TRUE(gains.unreadKeys.contains(QStringLiteral("GainsAbilitiesOfZones")));
    EXPECT_FALSE(gains.unreadKeys.contains(QStringLiteral("GainsAbilitiesOf")));
}
