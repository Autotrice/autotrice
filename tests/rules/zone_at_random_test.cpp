// param:ChangeZone.AtRandom: the support check and the spec for `AtRandom$ True` on an untargeted hand or graveyard
// pick. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>

using namespace rules;

namespace
{
bool supported(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(ZoneAtRandom, SpecReadsTheFlag)
{
    const auto s = ZoneMoveSpec::parse(ScriptAbility::parse(QStringLiteral(
        "SP$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | AtRandom$ True")));
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.atRandom);
}

TEST(ZoneAtRandom, HandAndGraveyardPicksAreSupported)
{
    EXPECT_TRUE(supported("Origin$ Hand | Destination$ Exile | ChangeType$ Card | ChangeNum$ 2 | AtRandom$ True"));
    EXPECT_TRUE(supported("Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature | Hidden$ True | AtRandom$ True"));
}

TEST(ZoneAtRandom, CombinationsWithAChoiceStayManual)
{
    EXPECT_FALSE(supported("Origin$ Hand | Destination$ Exile | ChangeType$ Card | AtRandom$ True | Chooser$ Opponent"));
    EXPECT_FALSE(supported("Origin$ Hand | Destination$ Library | ChangeType$ Card | AtRandom$ True | Reorder$ True"));
    EXPECT_FALSE(supported("Origin$ Hand | Destination$ Exile | ChangeType$ Card | AtRandom$ False2"));
    EXPECT_FALSE(supported("Origin$ Exile | Destination$ Hand | ChangeType$ Card | Hidden$ True | AtRandom$ True"));
    EXPECT_FALSE(supported("Origin$ Hand | Destination$ Exile | ChangeType$ Card | AtRandom$ True | ValidTgts$ Player"));
}
