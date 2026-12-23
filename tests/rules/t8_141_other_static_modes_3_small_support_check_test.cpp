// t8-141: Other static modes: 3 small support check pieces. The parser refused shapes the server reads:
// an effect-hosted type grant with a chosen type, IgnoreLandWalk beyond `Landwalk:X` (every landwalk, a
// ValidBlocker), and an IsPresent gate on OptionalAttackCost / UntapOtherPlayer. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/optional_attack_cost.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/untap_other_static.h>

using namespace rules;

namespace
{
/// The reasons checkSupport gives a face carrying exactly one static line.
QStringList staticReasons(const QString &line)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") + line + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}

bool staticSupported(const QString &line)
{
    return staticReasons(line).isEmpty();
}

QStringList effectReasons(const QString &link, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars).reasons;
}
} // namespace

// Staff of the Ages: no ValidKeyword names every landwalk, and `Landwalk` names the whole family.
TEST(T8_141OtherStaticModes, IgnoreLandWalkWithoutASingleKeywordIsSupported)
{
    EXPECT_TRUE(staticSupported(QStringLiteral("Mode$ IgnoreLandWalk | Description$ x")));
    EXPECT_TRUE(staticSupported(QStringLiteral("Mode$ IgnoreLandWalk | ValidKeyword$ Landwalk")));
    EXPECT_TRUE(staticSupported(QStringLiteral("Mode$ IgnoreLandWalk | ValidKeyword$ Landwalk:Mountain")));
}

// Street Savvy: the blocking creature the Aura enchants is the one that ignores landwalk.
TEST(T8_141OtherStaticModes, IgnoreLandWalkBlockerSelectorIsSupported)
{
    EXPECT_TRUE(
        staticSupported(QStringLiteral("Mode$ IgnoreLandWalk | ValidBlocker$ Creature.EnchantedBy | Secondary$ True")));
}

TEST(T8_141OtherStaticModes, IgnoreLandWalkUnreadShapesStayManual)
{
    // A non-landwalk keyword is not what this mode ignores.
    EXPECT_FALSE(staticSupported(QStringLiteral("Mode$ IgnoreLandWalk | ValidKeyword$ Flying")));
    // A selector the server can't judge keeps the reason it had.
    const QStringList reasons =
        staticReasons(QStringLiteral("Mode$ IgnoreLandWalk | ValidBlocker$ Creature.NotAProperty"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("static:IgnoreLandWalk:param:ValidBlocker")))
        << reasons.join(',').toStdString();
}

// Combat Celebrant: the offer appears only while the creature hasn't been exerted this turn.
TEST(T8_141OtherStaticModes, OptionalAttackCostPresenceGateIsSupported)
{
    const QString line = QStringLiteral("Mode$ OptionalAttackCost | ValidCard$ Card.Self | IsPresent$ "
                                        "Creature.Self+notExertedThisTurn | Cost$ Exert<1/CARDNAME>");
    EXPECT_TRUE(staticSupported(line));
    const OptionalAttackCost cost = OptionalAttackCost::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(cost.isSupported());
    EXPECT_TRUE(cost.condition.conditional);
}

TEST(T8_141OtherStaticModes, OptionalAttackCostUnreadGateStaysManual)
{
    const QStringList reasons = staticReasons(
        QStringLiteral("Mode$ OptionalAttackCost | ValidCard$ Card.Self | IsPresent$ Creature.NotAProperty | "
                       "Cost$ Exert<1/CARDNAME>"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("static:OptionalAttackCost:param:OptionalAttackCost.IsPresent")))
        << reasons.join(',').toStdString();
}

// Quest for Renewal: the untap-step static holds only while the permanent has four quest counters.
TEST(T8_141OtherStaticModes, UntapOtherPlayerPresenceGateIsSupported)
{
    const QString line = QStringLiteral(
        "Mode$ UntapOtherPlayer | ValidCard$ Creature.YouCtrl | IsPresent$ Card.Self+counters_GE4_QUEST");
    EXPECT_TRUE(staticSupported(line));
    EXPECT_TRUE(UntapOtherStatic::parse(ScriptAbility::parse(line)).condition.conditional);
}

TEST(T8_141OtherStaticModes, UntapOtherPlayerUnreadGateStaysManual)
{
    const QStringList reasons = staticReasons(
        QStringLiteral("Mode$ UntapOtherPlayer | ValidCard$ Creature.YouCtrl | IsPresent$ Creature.NotAProperty"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("static:UntapOtherPlayer:param:UntapOtherPlayer.IsPresent")))
        << reasons.join(',').toStdString();
}

// Vision Charm's effect grants a type the spell chose; the server reads the source's chosen type.
TEST(T8_141OtherStaticModes, EffectHostedChosenTypeGrantIsSupported)
{
    const QStringList reasons =
        effectReasons(QStringLiteral("DB$ Effect | StaticAbilities$ S"),
                      {{"S", "Mode$ Continuous | Affected$ Creature | AddType$ ChosenType | RemoveLandTypes$ True"}});
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}
