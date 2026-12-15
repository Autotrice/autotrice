// Protection granted to players: ValidPlayers You/Player/Opponent and Gains$ Everything.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <string>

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

TEST(PlayerProtectionSpecTest, ColourForEachPlayerSet)
{
    for (const char *who : {"You", "Player", "Opponent"}) {
        const std::string a = std::string("ProtectionAll | ValidPlayers$ ") + who + " | Gains$ red";
        EXPECT_TRUE(supported(a.c_str())) << who;
    }
    EXPECT_TRUE(supported("ProtectionAll | ValidPlayers$ Opponent | Gains$ ChosenColor"));
    EXPECT_FALSE(supported("ProtectionAll | ValidPlayers$ Enchanted | Gains$ red"));
}

TEST(PlayerProtectionSpecTest, ProtectionFromEverythingIsPlayersOnly)
{
    EXPECT_TRUE(supported("ProtectionAll | ValidPlayers$ You | Gains$ Everything"));
    EXPECT_TRUE(supported("ProtectionAll | ValidPlayers$ Player | Gains$ Everything"));
    EXPECT_FALSE(supported("ProtectionAll | ValidCards$ Creature | Gains$ Everything"));
    EXPECT_FALSE(supported("ProtectionAll | ValidCards$ Creature | ValidPlayers$ You | Gains$ Everything"));
}

TEST(PlayerProtectionSpecTest, RefusalReasonsNameTheParameter)
{
    const auto reasons = [](const char *ability) {
        const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") +
                             QString::fromLatin1(ability) + QLatin1Char('\n');
        return checkSupport(CardScript::parse(text).faces[0]).abilities[0].reasons;
    };
    EXPECT_TRUE(reasons("ProtectionAll | ValidPlayers$ Opponent | Gains$ Everything").isEmpty());
    EXPECT_TRUE(reasons("ProtectionAll | ValidPlayers$ You | Gains$ red").isEmpty());
    EXPECT_TRUE(reasons("ProtectionAll | ValidPlayers$ Enchanted | Gains$ red")
                    .contains(QStringLiteral("param:ProtectionAll.ValidPlayers")));
    EXPECT_TRUE(reasons("ProtectionAll | ValidCards$ Creature | Gains$ Everything")
                    .contains(QStringLiteral("param:ProtectionAll.Gains")));
}
