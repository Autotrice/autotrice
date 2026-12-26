// t8-445: mana ability triggers and mana options. A `T:Mode$ TapsForMana` trigger whose effect is a mana link with a
// `SubAbility$` rider (Barbflare Gremlin's damage, the `DB$ Mana | SubAbility$` shape) is now read: the rider runs with
// the mana, judged by the same rider checks as an activated mana ability (riderRunnable). A rider the server cannot run
// (a Pump, a conditional Mana chain, a RepeatEach loop, an OptionalDecider$, or a RestrictValid$ on the bonus) stays
// manual with its reason. Scripts are made-up cards.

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

TEST(T8_445_ManaTriggers, ReflectedBonusWithADamageRiderIsRead)
{
    // Barbflare Gremlin: add one mana of a type the land produced, then the land deals 1 damage to that player.
    const CardFace face = faceWith(
        QStringLiteral(" | PresentDefined$ Self | IsPresent$ Card.tapped | TriggerZones$ Battlefield"),
        QStringLiteral(
            "DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | Defined$ TriggeredActivator | "
            "SubAbility$ DBDealDamage\nSVar:DBDealDamage:DB$ DealDamage | Defined$ TriggeredActivator | "
            "DamageSource$ TriggeredCard | NumDmg$ 1"));
    const ManaBonus bonus = bonusOf(face);
    EXPECT_TRUE(bonus.reflectProduced);
    EXPECT_TRUE(bonus.reflectType);
    EXPECT_EQ(bonus.riderSvar, QStringLiteral("DBDealDamage"));
    EXPECT_TRUE(bonus.unsupported.isEmpty()) << bonus.unsupported.join(',').toStdString();
    EXPECT_TRUE(supportReasons(face).isEmpty()) << supportReasons(face).join(',').toStdString();
}

TEST(T8_445_ManaTriggers, PlainManaBonusWithADrawRiderIsRead)
{
    // The `DB$ Mana | SubAbility$` shape: add G, then draw a card.
    const QString effect = QStringLiteral("DB$ Mana | Produced$ G | SubAbility$ DBDraw\n"
                                          "SVar:DBDraw:DB$ Draw | NumCards$ 1");
    // Any player's tap can fire the bonus, and a `Draw` with no `Defined$` is the holder's: refused, not run for the
    // holder. Limited to the holder's own taps (`Activator$ You`) it is the tapper too, so it is read.
    EXPECT_EQ(bonusOf(faceWith(QString(), effect)).riderSvar, QString());
    EXPECT_FALSE(bonusOf(faceWith(QString(), effect)).unsupported.isEmpty());
    const CardFace face = faceWith(QStringLiteral(" | Activator$ You"), effect);
    const ManaBonus bonus = bonusOf(face);
    EXPECT_EQ(bonus.fixed, QStringLiteral("G"));
    EXPECT_EQ(bonus.riderSvar, QStringLiteral("DBDraw"));
    EXPECT_TRUE(bonus.unsupported.isEmpty()) << bonus.unsupported.join(',').toStdString();
    EXPECT_TRUE(supportReasons(face).isEmpty()) << supportReasons(face).join(',').toStdString();
}

TEST(T8_445_ManaTriggers, ReflectedBonusWithAPumpRiderStaysManual)
{
    // Winter's Night: the reflected mana carries a Pump that keeps the land tapped; a Pump is not a runnable rider.
    const CardFace face = faceWith(
        QString(),
        QStringLiteral(
            "DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | Defined$ TriggeredActivator | "
            "SubAbility$ DBPump\nSVar:DBPump:DB$ Pump | Defined$ TriggeredCard | Duration$ Permanent | "
            "KW$ HIDDEN This card doesn't untap."));
    EXPECT_TRUE(bonusOf(face).unsupported.contains(QStringLiteral("param:ManaReflected.SubAbility")));
    EXPECT_TRUE(supportReasons(face).contains(QStringLiteral("trigger-mana:param:ManaReflected.SubAbility")));
}

TEST(T8_445_ManaTriggers, RestrictedOrChainedOrOptionalBonusesStayManual)
{
    // Snowfall: an optional bonus whose two halves are gated on the land being snow, spending only on cumulative
    // upkeep.
    const CardFace snowfall = faceWith(
        QStringLiteral(" | TriggerZones$ Battlefield | OptionalDecider$ TriggeredCardController"),
        QStringLiteral(
            "DB$ Mana | Produced$ U | Amount$ 1 | Defined$ TriggeredCardController | "
            "RestrictValid$ CumulativeUpkeep | ConditionDefined$ TriggeredCard | ConditionPresent$ Land.Snow | "
            "ConditionCompare$ EQ0 | SubAbility$ DBMana\nSVar:DBMana:DB$ Mana | Produced$ U | Amount$ 2 | "
            "RestrictValid$ CumulativeUpkeep | ConditionDefined$ TriggeredCard | ConditionPresent$ Land.Snow | "
            "ConditionCompare$ GE1"));
    const ManaBonus bonus = bonusOf(snowfall);
    EXPECT_TRUE(bonus.unsupported.contains(QStringLiteral("param:TapsForMana.OptionalDecider")))
        << bonus.unsupported.join(',').toStdString();
    EXPECT_TRUE(bonus.unsupported.contains(QStringLiteral("param:Mana.RestrictValid")))
        << bonus.unsupported.join(',').toStdString();
    EXPECT_TRUE(bonus.unsupported.contains(QStringLiteral("param:Mana.SubAbility")))
        << bonus.unsupported.join(',').toStdString();

    // A restricted plain mana bonus on its own.
    const CardFace restricted =
        faceWith(QString(), QStringLiteral("DB$ Mana | Produced$ G | RestrictValid$ Spell.Creature"));
    EXPECT_TRUE(bonusOf(restricted).unsupported.contains(QStringLiteral("param:Mana.RestrictValid")));
}

TEST(T8_445_ManaTriggers, RootNonManaLinkStaysManual)
{
    // Overabundance: the Execute$ link deals damage and chains into the mana. The root is not a mana link, so it stays
    // manual for now (the reflected mana is reached through a SubAbility$, not read as the bonus).
    const CardFace overabundance =
        faceWith(QStringLiteral(" | TriggerZones$ Battlefield"),
                 QStringLiteral("DB$ DealDamage | Defined$ TriggeredActivator | NumDmg$ 1 | SubAbility$ DBMana\n"
                                "SVar:DBMana:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | "
                                "Defined$ TriggeredActivator"));
    EXPECT_TRUE(supportReasons(overabundance).contains(QStringLiteral("trigger-mana:effect")))
        << supportReasons(overabundance).join(',').toStdString();

    // Sasaya's Essence: a RepeatEach loop over same-name lands, whose body adds the mana.
    const CardFace sasaya = faceWith(
        QStringLiteral(" | ValidCard$ Land.YouCtrl | TriggerZones$ Battlefield"),
        QStringLiteral("DB$ RepeatEach | RepeatCards$ Land.YouCtrl+!TriggeredCard+sharesNameWith TriggeredCard | "
                       "RepeatSubAbility$ DBManaReflect\nSVar:DBManaReflect:DB$ ManaReflected | ColorOrType$ Type | "
                       "ReflectProperty$ Produced | Defined$ You"));
    EXPECT_FALSE(supportReasons(sasaya).isEmpty());
}
