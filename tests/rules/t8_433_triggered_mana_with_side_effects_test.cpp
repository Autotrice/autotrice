// t8-433: triggered mana abilities with side effects. The mana path reads only the shapes it can add: a
// `TriggerZones$ Command` bonus (Sisay, a plane) is applied from the command zone, while a non-mana link, a chained
// link, restricted mana and an optional bonus stay manual. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace faceWith(const QString &triggerExtra, const QString &effect)
{
    return CardScript::parse(
               QStringLiteral("Name:Test\nTypes:Artifact\n"
                              "T:Mode$ TapsForMana | ValidCard$ Land | Execute$ TrigMana | Static$ True") +
               triggerExtra + QStringLiteral("\nSVar:TrigMana:") + effect + QLatin1Char('\n'))
        .faces[0];
}

ManaBonus bonusOf(const CardFace &face)
{
    const QList<ManaBonus> bonuses = manaBonuses(face);
    EXPECT_EQ(bonuses.size(), 1);
    return bonuses.value(0);
}

QStringList supportReasons(const CardFace &face)
{
    const FaceSupport support = checkSupport(face);
    return support.abilities.isEmpty() ? QStringList{QStringLiteral("no ability")} : support.abilities[0].reasons;
}
} // namespace

TEST(T8_433_TriggeredMana, CommandZoneBonusIsRead)
{
    // Sisay (vanguard): the static trigger sits in the command zone and adds a reflected mana.
    const CardFace face =
        faceWith(QStringLiteral(" | TriggerZones$ Command | Activator$ You"),
                 QStringLiteral("DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | Defined$ You"));
    const ManaBonus bonus = bonusOf(face);
    EXPECT_TRUE(bonus.commandZone);
    EXPECT_TRUE(bonus.reflectProduced);
    EXPECT_TRUE(bonus.activatorYou);
    EXPECT_TRUE(bonus.unsupported.isEmpty()) << bonus.unsupported.join(',').toStdString();
    EXPECT_TRUE(supportReasons(face).isEmpty()) << supportReasons(face).join(',').toStdString();
}

TEST(T8_433_TriggeredMana, BattlefieldBonusIsNotACommandZoneOne)
{
    // A commander's battlefield trigger must not be applied from the command zone, so the flag stays off.
    const CardFace face =
        faceWith(QStringLiteral(" | TriggerZones$ Battlefield"), QStringLiteral("DB$ Mana | Produced$ G"));
    const ManaBonus bonus = bonusOf(face);
    EXPECT_FALSE(bonus.commandZone);
    EXPECT_TRUE(bonus.unsupported.isEmpty()) << bonus.unsupported.join(',').toStdString();
}

TEST(T8_433_TriggeredMana, OtherZonesStayManual)
{
    for (const char *zone : {"Graveyard", "Exile", "Hand"}) {
        const CardFace face = faceWith(QStringLiteral(" | TriggerZones$ ") + QString::fromLatin1(zone),
                                       QStringLiteral("DB$ Mana | Produced$ G"));
        EXPECT_TRUE(bonusOf(face).unsupported.contains(QStringLiteral("param:TapsForMana.TriggerZones"))) << zone;
    }
}

TEST(T8_433_TriggeredMana, CommandZoneBonusCarriesItsGate)
{
    // Barbflare Gremlin's gate on a command-zone source: the zone and the gate are read together.
    const CardFace face = faceWith(QStringLiteral(" | TriggerZones$ Command | IsPresent$ Card.tapped"),
                                   QStringLiteral("DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced"));
    const ManaBonus bonus = bonusOf(face);
    EXPECT_TRUE(bonus.commandZone);
    EXPECT_TRUE(bonus.gate.conditional);
    EXPECT_TRUE(bonus.unsupported.isEmpty()) << bonus.unsupported.join(',').toStdString();
}

TEST(T8_433_TriggeredMana, NonManaAndChainedLinksStayManual)
{
    // Overabundance: the first link deals damage and the mana comes after it.
    const CardFace overabundance = faceWith(
        QString(), QStringLiteral("DB$ DealDamage | Defined$ TriggeredActivator | NumDmg$ 1 | SubAbility$ DBMana"));
    EXPECT_TRUE(supportReasons(overabundance).contains(QStringLiteral("trigger-mana:effect")));

    // Winter's Night: the reflected mana carries a SubAbility (a Pump keeping the land tapped).
    const CardFace reflected = faceWith(
        QString(),
        QStringLiteral("DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | SubAbility$ DBPump"));
    EXPECT_TRUE(bonusOf(reflected).unsupported.contains(QStringLiteral("param:ManaReflected.SubAbility")));

    // Restricted or chained plain mana, and an optional bonus.
    const CardFace restricted =
        faceWith(QString(), QStringLiteral("DB$ Mana | Produced$ G | RestrictValid$ Spell.Creature"));
    EXPECT_TRUE(bonusOf(restricted).unsupported.contains(QStringLiteral("param:Mana.RestrictValid")));

    const CardFace chained = faceWith(QString(), QStringLiteral("DB$ Mana | Produced$ G | SubAbility$ Other"));
    EXPECT_TRUE(bonusOf(chained).unsupported.contains(QStringLiteral("param:Mana.SubAbility")));

    const CardFace optional = faceWith(QStringLiteral(" | OptionalDecider$ TriggeredCardController"),
                                       QStringLiteral("DB$ Mana | Produced$ G"));
    EXPECT_TRUE(bonusOf(optional).unsupported.contains(QStringLiteral("param:TapsForMana.OptionalDecider")));
}
