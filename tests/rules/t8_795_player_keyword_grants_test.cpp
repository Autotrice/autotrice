// t8-795: player keyword grants. Only keywords the server runs are accepted. Scripts are made-up cards.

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

// The server automates combat damage division and the echo sacrifice, which these two override, so accepting them
// would run the card wrongly. Piracy and Shaman's Trance likewise. PayLifeInsteadOf only offers a payment that the
// player can make by hand, so it is accepted (t8_844_player_and_count_words_test.cpp).
TEST(PlayerKeywordGrants, KeywordsTheServerDoesNotEnforceStayManual)
{
    EXPECT_FALSE(supported("S:Mode$ Continuous | Affected$ You | AddKeyword$ You may pay 0 rather than pay the echo "
                           "cost for permanents you control. | Description$ x"));
    EXPECT_FALSE(supported("S:Mode$ Continuous | Affected$ You | AddKeyword$ You assign combat damage of each "
                           "creature attacking you. | Description$ x"));
    EXPECT_FALSE(supported("S:Mode$ Continuous | Affected$ You | AddKeyword$ Piracy | Description$ x"));
    EXPECT_FALSE(supported("S:Mode$ Continuous | Affected$ You | AddKeyword$ Shaman's Trance | Description$ x"));
}

// Mindlock Orb and Aven Mindcensor: the server applies both to a library search. Leonin Arbiter's mana payment to
// ignore the effect is supported too; another kind of cost stays refused.
TEST(PlayerKeywordGrants, LibrarySearchLimitsAreSupportedAlsoWithAManaPaymentToIgnoreThem)
{
    EXPECT_TRUE(supported("S:Mode$ Continuous | Affected$ Player | AddKeyword$ CantSearchLibrary | Description$ x"));
    EXPECT_TRUE(
        supported("S:Mode$ Continuous | Affected$ Player.Opponent | AddKeyword$ LimitSearchLibrary | Description$ x"));
    EXPECT_TRUE(supported("S:Mode$ Continuous | Affected$ Player | AddKeyword$ CantSearchLibrary | "
                          "IgnoreEffectCost$ 2 | Description$ x"));
    EXPECT_FALSE(supported("S:Mode$ Continuous | Affected$ Player | AddKeyword$ CantSearchLibrary | "
                           "IgnoreEffectCost$ Sac<1/Permanent> | Description$ x"));
}

TEST(PlayerKeywordGrants, EffectHostedProtectionFromEverythingIsSupported)
{
    EXPECT_TRUE(supported("A:SP$ Effect | StaticAbilities$ ST | SpellDescription$ x\n"
                          "SVar:ST:Mode$ Continuous | Affected$ You | AddKeyword$ Protection from everything | "
                          "Description$ x"));
    EXPECT_FALSE(supported("A:SP$ Effect | StaticAbilities$ ST | SpellDescription$ x\n"
                           "SVar:ST:Mode$ Continuous | Affected$ You | AddKeyword$ Piracy | Description$ x"));
}
