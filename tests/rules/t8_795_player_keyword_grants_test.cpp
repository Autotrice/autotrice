// t8-795: `Affected$ You|Player|Player.Opponent | AddKeyword$ <player keyword>` statics. The keyword is shown on the
// card and the players apply it by hand. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *line)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:2\nTypes:Artifact\n") + QString::fromLatin1(line) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *line)
{
    const FaceSupport s = supportOf(line);
    for (const AbilitySupport &ability : s.abilities) {
        if (!ability.supported) {
            return false;
        }
    }
    return !s.vetoed;
}
} // namespace

TEST(PlayerKeywordGrants, ByHandSentencesAreSupported)
{
    EXPECT_TRUE(supported("S:Mode$ Continuous | Affected$ You | AddKeyword$ You may pay 0 rather than pay the echo "
                          "cost for permanents you control. | Description$ x"));
    EXPECT_TRUE(supported("S:Mode$ Continuous | Affected$ You | AddKeyword$ You assign combat damage of each "
                          "creature attacking you. | Description$ x"));
}

TEST(PlayerKeywordGrants, KeywordsTheServerDoesNotEnforceStayManual)
{
    // Library searches, Piracy, Shaman's Trance and PayLifeInsteadOf would run wrongly if accepted.
    EXPECT_FALSE(supported("S:Mode$ Continuous | Affected$ You | AddKeyword$ PayLifeInsteadOf:B | Description$ x"));
    EXPECT_FALSE(supported("S:Mode$ Continuous | Affected$ Player | AddKeyword$ CantSearchLibrary | Description$ x"));
    EXPECT_FALSE(
        supported("S:Mode$ Continuous | Affected$ Player.Opponent | AddKeyword$ LimitSearchLibrary | Description$ x"));
    EXPECT_FALSE(supported("S:Mode$ Continuous | Affected$ You | AddKeyword$ Piracy | Description$ x"));
    EXPECT_FALSE(supported("S:Mode$ Continuous | Affected$ You | AddKeyword$ Shaman's Trance | Description$ x"));
}

TEST(PlayerKeywordGrants, OtherFormsStayManual)
{
    EXPECT_FALSE(supported("S:Mode$ Continuous | Affected$ You | AddKeyword$ Frobnicate | Description$ x"));
    EXPECT_FALSE(supported("S:Mode$ Continuous | Affected$ You | AddKeyword$ You assign combat damage of each "
                           "creature attacking you. | IgnoreEffectCost$ 2 | Description$ x"));
    EXPECT_FALSE(supported("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ CantSearchLibrary | "
                           "Description$ x"));
}

TEST(PlayerKeywordGrants, UnmeasurableGateStaysManual)
{
    EXPECT_FALSE(supported("S:Mode$ Continuous | Affected$ You | AddKeyword$ You assign combat damage of each "
                           "creature attacking you. | CheckSVar$ X | SVarCompare$ GE3 | Description$ x"));
}

TEST(PlayerKeywordGrants, EffectHostedProtectionFromEverythingIsSupported)
{
    EXPECT_TRUE(supported("A:SP$ Effect | StaticAbilities$ ST | SpellDescription$ x\n"
                          "SVar:ST:Mode$ Continuous | Affected$ You | AddKeyword$ Protection from everything | "
                          "Description$ x"));
    EXPECT_FALSE(supported("A:SP$ Effect | StaticAbilities$ ST | SpellDescription$ x\n"
                           "SVar:ST:Mode$ Continuous | Affected$ You | AddKeyword$ Piracy | Description$ x"));
}
