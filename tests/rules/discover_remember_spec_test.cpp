// Discover RememberDiscovered$: the discovered card is remembered for the follow-up links of the same resolve.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + body;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const auto &a : s.abilities) {
        all += a.reasons;
    }
    return all;
}

const QString kLode = QStringLiteral(
    "A:SP$ Discover | Num$ 10 | RememberDiscovered$ True | SubAbility$ DBToken\n"
    "SVar:DBToken:DB$ Token | ConditionDefined$ Remembered | ConditionPresent$ Card.cmcLT10 | ConditionCompare$ GE1 | "
    "TokenAmount$ X | TokenScript$ c_a_treasure_sac | TokenTapped$ True | SubAbility$ DBCleanup\n"
    "SVar:X:Remembered$CardManaCost/NMinus.10\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
} // namespace

TEST(DiscoverRememberSpecTest, RememberedFollowUpSupported)
{
    EXPECT_EQ(reasonsOf(kLode), QStringList{});
}

TEST(DiscoverRememberSpecTest, BareRememberSupported)
{
    EXPECT_EQ(reasonsOf(QStringLiteral("A:SP$ Discover | Num$ 3 | RememberDiscovered$ True | SubAbility$ DBCleanup\n"
                                       "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")),
              QStringList{});
}

TEST(DiscoverRememberSpecTest, OnlyTrueIsSupported)
{
    EXPECT_TRUE(reasonsOf(QString(kLode).replace("RememberDiscovered$ True", "RememberDiscovered$ Maybe"))
                    .contains(QStringLiteral("param:Discover.RememberDiscovered")));
}

TEST(DiscoverRememberSpecTest, OtherPlayerStaysManual)
{
    EXPECT_TRUE(reasonsOf(QString(kLode).replace("Num$ 10", "Num$ 10 | Defined$ Opponent"))
                    .contains(QStringLiteral("discover:player")));
}

TEST(DiscoverRememberSpecTest, WithoutRememberTheFollowUpHasNoProducer)
{
    EXPECT_FALSE(reasonsOf(QString(kLode).replace("RememberDiscovered$ True | ", "")).isEmpty());
}
