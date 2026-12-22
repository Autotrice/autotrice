// S1a1: TargetOnly with TgtZone$ Stack / Exile is read by the shared TargetZones reader.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Instant\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList reasonsOf(const char *link)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(link)));
}
} // namespace

TEST(TgtzoneCrossApiSpecTest, TargetOnlyStackAndExileAreSupported)
{
    EXPECT_EQ(reasonsOf("DB$ TargetOnly | ValidTgts$ Card | TgtZone$ Stack"), QStringList{});
    EXPECT_EQ(reasonsOf("DB$ TargetOnly | ValidTgts$ Card | TgtZone$ Exile"), QStringList{});
    EXPECT_EQ(reasonsOf("DB$ TargetOnly | ValidTgts$ Card | TgtZone$ Stack,Exile"), QStringList{});
    EXPECT_EQ(reasonsOf("DB$ TargetOnly | ValidTgts$ Creature | TgtZone$ Graveyard"), QStringList{});
    EXPECT_EQ(reasonsOf("DB$ TargetOnly | ValidTgts$ Creature | TgtZone$ Battlefield"), QStringList{});
}

TEST(TgtzoneCrossApiSpecTest, OtherZonesAndFormsStayManual)
{
    EXPECT_TRUE(reasonsOf("DB$ TargetOnly | ValidTgts$ Card | TgtZone$ Hand").contains("targets:TargetOnly.TgtZone"));
    EXPECT_TRUE(
        reasonsOf("DB$ TargetOnly | ValidTgts$ Card | TgtZone$ Stack,Library").contains("targets:TargetOnly.TgtZone"));
    // #2236 reads an Origin$ that agrees with TgtZone$; one naming another zone stays manual.
    EXPECT_EQ(reasonsOf("DB$ TargetOnly | ValidTgts$ Card | TgtZone$ Stack | Origin$ Stack"), QStringList{});
    EXPECT_FALSE(reasonsOf("DB$ TargetOnly | ValidTgts$ Card | TgtZone$ Stack | Origin$ Graveyard").isEmpty());
    // No ValidTgts$: the zone names no target, so there is nothing to read it for.
    EXPECT_FALSE(reasonsOf("DB$ TargetOnly | Defined$ Self | TgtZone$ Stack").isEmpty());
}

TEST(TgtzoneCrossApiSpecTest, SharedReaderSaysYesOnlyForTheApisItServes)
{
    EXPECT_TRUE(targetZonesSupported(ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ Card | TgtZone$ Stack")));
    EXPECT_FALSE(targetZonesSupported(ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ Card | TgtZone$ Hand")));
    EXPECT_FALSE(targetZonesSupported(ScriptAbility::parse("DB$ Draw | ValidTgts$ Card | TgtZone$ Stack")));
}

TEST(TgtzoneCrossApiSpecTest, WholeCardWithStackTargetChainIsSupported)
{
    EXPECT_TRUE(supported("TargetOnly | ValidTgts$ Card | TgtZone$ Stack | SubAbility$ DBDraw",
                          "SVar:DBDraw:DB$ Draw | NumCards$ 1"));
}
