// t8-096: amounts and counting, small single-effect pieces: a count expression where a number was
// expected (ActivationLimit$, PutCounter Support$) and PreventDamage's InstantSpeed$ timing hint.
// Scripts are made-up cards in Forge's syntax; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QString reasonsOf(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + lines;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.append(support.vetoReasons);
    reasons.removeDuplicates();
    return reasons.join(QStringLiteral(","));
}

bool supported(const QString &lines)
{
    return reasonsOf(lines).isEmpty();
}

} // namespace

// ---------------------------------------------------------------------------------------------------
// PreventDamage: InstantSpeed$ is a timing hint (the ability may be activated any time). Only True is
// read; the activation gate already lets an activated ability be used at instant speed.
// ---------------------------------------------------------------------------------------------------
TEST(T8096AmountsAndCounting, PreventDamageInstantSpeedIsATimingHint)
{
    EXPECT_TRUE(supported(QStringLiteral("A:SP$ PreventDamage | Amount$ 2 | ValidTgts$ Any | InstantSpeed$ True")));
    // Still a shield without the hint.
    EXPECT_TRUE(supported(QStringLiteral("A:SP$ PreventDamage | Amount$ 2 | ValidTgts$ Any")));
}

TEST(T8096AmountsAndCounting, PreventDamageUnreadInstantSpeedStaysManual)
{
    EXPECT_FALSE(supported(QStringLiteral("A:SP$ PreventDamage | Amount$ 2 | ValidTgts$ Any | InstantSpeed$ Maybe")));
    EXPECT_FALSE(supported(QStringLiteral("A:SP$ PreventDamage | Amount$ 2 | ValidTgts$ Any | InstantSpeed$ False")));
}

// ---------------------------------------------------------------------------------------------------
// PutCounter Support$: a count the server can work out is written out as the targeted form (Support is
// "put a +1/+1 counter on each of up to N other target creatures"), so the ordinary PutCounter targets
// and places the counters.
// ---------------------------------------------------------------------------------------------------
TEST(T8096AmountsAndCounting, PutCounterSupportCountIsWrittenAsTargets)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n"
                                        "A:SP$ PutCounter | Support$ X\n"
                                        "SVar:X:Count$Valid Creature.YouCtrl");
    const CardFace face = CardScript::parse(text).faces[0];
    const FaceSupport support = checkSupport(face);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(",").toStdString();
    ASSERT_FALSE(face.abilities.isEmpty());
    EXPECT_FALSE(face.abilities[0].has(QStringLiteral("Support")));
    EXPECT_EQ(face.abilities[0].param(QStringLiteral("TargetMax")), QStringLiteral("X"));
    EXPECT_EQ(face.abilities[0].param(QStringLiteral("CounterType")), QStringLiteral("P1P1"));
    EXPECT_EQ(face.abilities[0].param(QStringLiteral("CounterNum")), QStringLiteral("1"));
}

TEST(T8096AmountsAndCounting, PutCounterSupportInASubAbilityIsWrittenAsTargets)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n"
                                        "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBPut\n"
                                        "SVar:DBPut:DB$ PutCounter | Support$ X\n"
                                        "SVar:X:Count$Valid Creature.YouCtrl");
    const CardFace face = CardScript::parse(text).faces[0];
    const FaceSupport support = checkSupport(face);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(",").toStdString();
    EXPECT_FALSE(face.svars.value(QStringLiteral("DBPut")).contains(QStringLiteral("Support$")));
}

TEST(T8096AmountsAndCounting, PutCounterSupportUnknownCountStaysManual)
{
    EXPECT_FALSE(supported(QStringLiteral("A:SP$ PutCounter | Support$ X")));
    EXPECT_FALSE(supported(QStringLiteral("A:SP$ PutCounter | Support$ Y\nSVar:Y:Count$BadHead")));
    // A count of the target isn't known before the targets are chosen.
    EXPECT_FALSE(supported(QStringLiteral("A:SP$ PutCounter | Support$ X\nSVar:X:Count$TargetPower")));
}

// ---------------------------------------------------------------------------------------------------
// ActivationLimit$: a count the activation gate can work out is enforced per turn like a number.
// ---------------------------------------------------------------------------------------------------
TEST(T8096AmountsAndCounting, ActivationLimitCountIsSupported)
{
    EXPECT_TRUE(supported(QStringLiteral("A:AB$ DamageAll | Cost$ B | NumDmg$ 1 | ValidCards$ Creature | "
                                         "ActivationLimit$ X\nSVar:X:Count$Valid Creature.YouCtrl")));
    // A plain number is unchanged.
    EXPECT_TRUE(supported(QStringLiteral("A:AB$ DamageAll | Cost$ B | NumDmg$ 1 | ValidCards$ Creature | "
                                         "ActivationLimit$ 1")));
}

TEST(T8096AmountsAndCounting, ActivationLimitUnreadableCountStaysManual)
{
    EXPECT_FALSE(supported(QStringLiteral("A:AB$ DamageAll | Cost$ B | NumDmg$ 1 | ValidCards$ Creature | "
                                          "ActivationLimit$ X")));
    EXPECT_FALSE(supported(QStringLiteral("A:AB$ DamageAll | Cost$ B | NumDmg$ 1 | ValidCards$ Creature | "
                                          "ActivationLimit$ Y\nSVar:Y:Count$BadHead")));
    // A target's count isn't known when the ability is activated.
    EXPECT_FALSE(supported(QStringLiteral("A:AB$ DamageAll | Cost$ B | NumDmg$ 1 | ValidCards$ Creature | "
                                          "ActivationLimit$ X\nSVar:X:Count$TargetPower")));
}
