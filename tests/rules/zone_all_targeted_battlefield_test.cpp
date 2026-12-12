// ChangeZoneAll ValidTgts$ Player with Origin$ Battlefield: the support check. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *text)
{
    return checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
}
} // namespace

TEST(ZoneAllTargetedBattlefield, TargetedPlayerBounceIsSupported)
{
    const FaceSupport s = supportOf("Name:Test Rebuke\nManaCost:4 U\nTypes:Sorcery\n"
                                    "A:SP$ ChangeZoneAll | ValidTgts$ Player | ChangeType$ Permanent.nonLand | "
                                    "Origin$ Battlefield | Destination$ Hand\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}

TEST(ZoneAllTargetedBattlefield, ExileOriginAndCardTargetsStayManual)
{
    const FaceSupport exile = supportOf("Name:Test Exile Pull\nManaCost:2 U\nTypes:Sorcery\n"
                                        "A:SP$ ChangeZoneAll | ValidTgts$ Player | ChangeType$ Card | "
                                        "Origin$ Exile | Destination$ Hand\n");
    ASSERT_EQ(exile.abilities.size(), 1);
    EXPECT_FALSE(exile.abilities[0].supported);
    const FaceSupport card = supportOf("Name:Test Card Target\nManaCost:2 U\nTypes:Sorcery\n"
                                       "A:SP$ ChangeZoneAll | ValidTgts$ Creature | ChangeType$ Card | "
                                       "Origin$ Battlefield | Destination$ Hand\n");
    ASSERT_EQ(card.abilities.size(), 1);
    EXPECT_FALSE(card.abilities[0].supported);
}
