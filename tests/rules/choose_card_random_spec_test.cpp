// M3-1: ChooseCard AtRandom and TgtZone (40 cards): M3-1: ChooseCard AtRandom and TgtZone (40 cards)
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(ChooseCardRandomSpecTest, RandomPickFromEachReadableZoneIsSupported)
{
    EXPECT_TRUE(supported("ChooseCard | Choices$ Creature.OppCtrl | AtRandom$ True"));
    EXPECT_TRUE(supported("ChooseCard | Choices$ Card.YouOwn | ChoiceZone$ Graveyard | AtRandom$ True | Amount$ 1"));
    EXPECT_TRUE(supported("ChooseCard | Choices$ Creature.YouOwn | ChoiceZone$ Hand | AtRandom$ True"));
    EXPECT_TRUE(supported("ChooseCard | Choices$ Card | ChoiceZone$ Exile | AtRandom$ True | Amount$ 2"));
}

TEST(ChooseCardRandomSpecTest, RandomSpecFlagIsSet)
{
    const ChooseCardSpec on =
        ChooseCardSpec::parse(ScriptAbility::parse("DB$ ChooseCard | Choices$ Creature | AtRandom$ True"));
    EXPECT_TRUE(on.random);
    EXPECT_TRUE(on.reasons.isEmpty());
    EXPECT_FALSE(ChooseCardSpec::parse(ScriptAbility::parse("DB$ ChooseCard | Choices$ Creature")).random);
}

TEST(ChooseCardRandomSpecTest, OtherRandomFormsStayManual)
{
    EXPECT_FALSE(supported("ChooseCard | Choices$ Creature | AtRandom$ False"));
    EXPECT_FALSE(supported("ChooseCard | Choices$ Creature | AtRandom$ True | ChoiceZone$ Library"));
    EXPECT_FALSE(supported("ChooseCard | Choices$ Creature | AtRandom$ True | Amount$ Random"));
    EXPECT_FALSE(supported("ChooseCard | Choices$ Permanent | AtRandom$ True | IncludeSpellsOnStack$ True"));
    EXPECT_FALSE(supported("ChooseCard | ChooseEach$ Creature & Land | Choices$ Permanent | AtRandom$ True"));
}

TEST(ChooseCardRandomSpecTest, TgtZoneStaysManual)
{
    EXPECT_FALSE(supported("ChooseCard | ValidTgts$ Permanent.YouOwn | TgtZone$ Graveyard | DefinedCards$ Targeted"));
}
