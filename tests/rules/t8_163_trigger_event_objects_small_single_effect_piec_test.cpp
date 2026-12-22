// t8-163: trigger event objects read by the small single-effect readers (TriggeredActivator, TriggeredCard,
// TriggeredAttacker). Scripts are made-up cards that mirror the Forge shapes; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList
linkReasons(const QString &ability, const QMap<QString, QString> &svars = {}, const TriggerScope &scope = {})
{
    const ScriptAbility link = ScriptAbility::parse(ability);
    return checkAbilityLink(link, false, &svars, scope);
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

TriggerScope attackerScope()
{
    TriggerScope scope;
    scope.hasTriggeredAttacker = true;
    return scope;
}

TriggerScope spellCastScope()
{
    TriggerScope scope;
    scope.hasTriggeredActivator = true;
    scope.hasTriggeredSpell = true;
    return scope;
}

} // namespace

// Aetherplasm: the creature card from hand enters the battlefield blocking the attacker that was blocked.
TEST(T8163TriggerEventObjects, ChangeZoneBlockingNamesTheTriggeredAttacker)
{
    const QString ability = QStringLiteral("AB$ ChangeZone | Cost$ Return<1/CARDNAME> | Origin$ Hand | "
                                           "Destination$ Battlefield | ChangeType$ Creature | "
                                           "Blocking$ TriggeredAttacker");
    const QStringList reasons = linkReasons(ability, {}, attackerScope());
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:ChangeZone.Blocking"))) << joined(reasons).toStdString();
}

// The attacker is a trigger event object: outside such a trigger the parser refuses the same line.
TEST(T8163TriggerEventObjects, ChangeZoneBlockingNeedsATriggerThatNamesTheAttacker)
{
    const QString ability = QStringLiteral("AB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | "
                                           "ChangeType$ Creature | Blocking$ TriggeredAttacker");
    const QStringList reasons = linkReasons(ability);
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:ChangeZone.Blocking"))) << joined(reasons).toStdString();
}

// Only the one value the server joins to the combat is read: another object, another destination or a
// multi-card pick stays manual.
TEST(T8163TriggerEventObjects, OtherBlockingShapesStayManual)
{
    const TriggerScope scope = attackerScope();
    for (const char *ability :
         {"AB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | Blocking$ "
          "TriggeredBlocker",
          "AB$ ChangeZone | Origin$ Hand | Destination$ Hand | ChangeType$ Creature | Blocking$ TriggeredAttacker",
          "AB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ 2 | "
          "Blocking$ TriggeredAttacker"}) {
        const QStringList reasons = linkReasons(QString::fromLatin1(ability), {}, scope);
        EXPECT_TRUE(reasons.contains(QStringLiteral("param:ChangeZone.Blocking")))
            << ability << ' ' << joined(reasons).toStdString();
    }
}

// Floating Shield: protection from the colour chosen for the source permanent.
TEST(T8163TriggerEventObjects, ProtectionGainsTheChosenColor)
{
    const QStringList reasons = linkReasons(
        QStringLiteral("AB$ Protection | Cost$ Sac<1/CARDNAME> | ValidTgts$ Creature | Gains$ ChosenColor"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:Protection.Gains"))) << joined(reasons).toStdString();
}

// The supported form did not widen to every gains word.
TEST(T8163TriggerEventObjects, UnknownProtectionGainsStaysManual)
{
    const QStringList reasons =
        linkReasons(QStringLiteral("AB$ Protection | ValidTgts$ Creature | Gains$ NotAQuality"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Protection.Gains"))) << joined(reasons).toStdString();
}

// The Lord of Pain: damage to another target player, not the one who activated the trigger.
TEST(T8163TriggerEventObjects, DealDamageTargetsAPlayerOtherThanTheTriggeredActivator)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("X"), QStringLiteral("TriggeredSpellAbility$CardManaCostLKI")}};
    const QStringList reasons = linkReasons(
        QStringLiteral("DB$ DealDamage | ValidTgts$ Player.!TriggeredActivator | NumDmg$ X"), svars, spellCastScope());
    EXPECT_FALSE(reasons.contains(QStringLiteral("valid:ValidTgts.Player.!TriggeredActivator")))
        << joined(reasons).toStdString();
}

// The activator is a trigger event object: a chain outside such a trigger keeps the line manual.
TEST(T8163TriggerEventObjects, ExcludingTheTriggeredActivatorNeedsATriggerThatNamesIt)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("X"), QStringLiteral("TriggeredSpellAbility$CardManaCostLKI")}};
    const QStringList reasons =
        linkReasons(QStringLiteral("DB$ DealDamage | ValidTgts$ Player.!TriggeredActivator | NumDmg$ X"), svars);
    EXPECT_TRUE(reasons.contains(QStringLiteral("valid:ValidTgts.Player.!TriggeredActivator")))
        << joined(reasons).toStdString();
}

// The two bases the exclusion is written with, and the plain player target they extend.
TEST(T8163TriggerEventObjects, ActivatorExclusionReadsBothBases)
{
    const TriggerScope scope = spellCastScope();
    EXPECT_FALSE(linkReasons(QStringLiteral("DB$ DealDamage | ValidTgts$ Player | NumDmg$ 1"), {}, scope)
                     .contains(QStringLiteral("valid:Player")));
    for (const char *valid : {"Player.!TriggeredActivator", "Opponent.!TriggeredActivator"}) {
        const QStringList reasons = linkReasons(QStringLiteral("DB$ DealDamage | ValidTgts$ ") +
                                                    QString::fromLatin1(valid) + QStringLiteral(" | NumDmg$ 1"),
                                                {}, scope);
        EXPECT_TRUE(reasons.isEmpty()) << valid << ' ' << joined(reasons).toStdString();
    }
}
