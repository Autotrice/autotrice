// Manifest with several targets: Manifest with several targets
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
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

TEST(TargetsManyManifestSpecTest, SeveralTargetPlayersSupported)
{
    EXPECT_TRUE(supported("Manifest | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 2"));
    EXPECT_TRUE(supported("Manifest | ValidTgts$ Opponent | TargetMax$ 3"));
    EXPECT_TRUE(supported("Manifest | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2 | Amount$ 2"));
}

TEST(TargetsManyManifestSpecTest, SingleTargetPlayerSupported)
{
    EXPECT_TRUE(supported("Manifest | ValidTgts$ Player"));
    EXPECT_TRUE(supported("Manifest | ValidTgts$ Opponent | TargetMax$ 1"));
}

TEST(TargetsManyManifestSpecTest, OutOfScopeFormsStayManual)
{
    EXPECT_FALSE(supported("ManifestDread | ValidTgts$ Player | TargetMax$ 2"));
    EXPECT_FALSE(supported("Manifest | ValidTgts$ Player | TargetMax$ X", "SVar:X:Count$Valid Creature"));
    EXPECT_FALSE(supported("Manifest | ValidTgts$ Creature | TargetMax$ 2"));
    EXPECT_FALSE(supported("Manifest | ValidTgts$ Player | TargetMin$ 3 | TargetMax$ 2"));
    EXPECT_FALSE(supported("Manifest | TargetMax$ 2"));
    EXPECT_FALSE(supported("Manifest | ValidTgts$ Player | TargetMax$ 2 | DefinedPlayer$ You"));
    EXPECT_FALSE(supported("Incubate | ValidTgts$ Player | TargetMax$ 2"));
}
