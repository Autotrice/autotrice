// t8-649: attack and block relation selectors. An ExchangePower target `Creature.blockedBySource`. Scripts are made-up
// copies of the Forge shapes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const QString &script)
{
    const FaceSupport support = checkSupport(CardScript::parse(script).faces[0]);
    QStringList out = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        out.append(ability.reasons);
    }
    out.removeDuplicates();
    return out;
}
} // namespace

TEST(T8649AttackBlockRelations, BlockedBySourceTargetOfExchangePowerIsRead)
{
    const QString script = QStringLiteral("Name:Test Blocker\nManaCost:2 W\nTypes:Creature Human\nPT:2/2\n"
                                          "T:Mode$ Blocks | ValidCard$ Card.Self | Execute$ TrigExchange\n"
                                          "SVar:TrigExchange:DB$ ExchangePower | ValidTgts$ Creature.blockedBySource | "
                                          "Defined$ Self | Duration$ UntilEndOfCombat\n");
    const QStringList reasons = reasonsFor(script);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8649AttackBlockRelations, ExchangePowerStillRefusesUnreadSelector)
{
    const QString script =
        QStringLiteral("Name:Test Blocker\nManaCost:2 W\nTypes:Creature Human\nPT:2/2\n"
                       "T:Mode$ Blocks | ValidCard$ Card.Self | Execute$ TrigExchange\n"
                       "SVar:TrigExchange:DB$ ExchangePower | ValidTgts$ Creature.blockedByNothingKnown | "
                       "Defined$ Self | Duration$ UntilEndOfCombat\n");
    EXPECT_FALSE(reasonsFor(script).isEmpty());
}
