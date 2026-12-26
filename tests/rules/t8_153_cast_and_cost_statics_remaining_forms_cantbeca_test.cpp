// t8-153: CantBeCast `Card.Self` with an off-battlefield EffectZone list (Haakon, Stromgald Scourge).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CastRestrictionStatic parse(const char *line)
{
    return CastRestrictionStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
QStringList coverageReasons(const char *line)
{
    CardFace face;
    return checkStaticLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(T8153CantBeCastTest, SelfStaticOnOffBattlefieldZonesReadsAsEveryZone)
{
    const char *line = "Mode$ CantBeCast | ValidCard$ Card.Self | Origin$ Exile,Hand,Library,Command | "
                       "EffectZone$ Graveyard,Hand,Library,Command,Stack";
    const CastRestrictionStatic s = parse(line);
    EXPECT_TRUE(s.isSupported());
    EXPECT_TRUE(s.everyZone);
    EXPECT_FALSE(s.commandZone);
    EXPECT_EQ(s.origins.size(), 4);
    EXPECT_TRUE(coverageReasons(line).isEmpty());
}

TEST(T8153CantBeCastTest, OtherCardsOnOffBattlefieldZonesStayManual)
{
    EXPECT_FALSE(parse("Mode$ CantBeCast | ValidCard$ Instant | EffectZone$ Graveyard").isSupported());
    EXPECT_FALSE(
        parse("Mode$ CantBeCast | ValidCard$ Card.Self | EffectZone$ Graveyard,Battlefield,Foo").isSupported());
}
