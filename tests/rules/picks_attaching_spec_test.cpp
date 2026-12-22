// B5: Hand and library picks, and attaching: B5: Hand and library picks, and attaching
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
bool witch(const char *tail, const char *changeNum = "1")
{
    const QByteArray ability = QByteArray("TargetOnly | ValidTgts$ Player | SubAbility$ DBChange\n"
                                          "SVar:DBChange:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | "
                                          "ChangeType$ Card.Aura | ChangeNum$ ") +
                               changeNum + " | " + tail;
    return supported(ability.constData());
}
} // namespace

TEST(PicksAttachingSpecTest, CurseSearchAttachedToTheTargetedPlayerIsSupported)
{
    EXPECT_TRUE(witch("AttachedToPlayer$ Targeted"));
}

TEST(PicksAttachingSpecTest, OtherPlayerHostsAndShapesStayManual)
{
    EXPECT_TRUE(witch("ShuffleNonMandatory$ True")); // positive control: only AttachedToPlayer can refuse below
    EXPECT_FALSE(witch("AttachedToPlayer$ You"));
    // #2387 reads EnchantedPlayer: the player the source Aura enchants (Curse of Misfortunes).
    EXPECT_TRUE(witch("AttachedToPlayer$ EnchantedPlayer"));
    EXPECT_FALSE(witch("AttachedToPlayer$ Targeted | AttachedTo$ Self"));
    EXPECT_FALSE(witch("AttachedToPlayer$ Targeted | Tapped$ True"));
    EXPECT_FALSE(witch("AttachedToPlayer$ Targeted", "2"));
}
