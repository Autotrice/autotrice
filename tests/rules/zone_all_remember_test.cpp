// ChangeZoneAll RememberChanged$: the support check. Scripts are made-up cards.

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

TEST(ZoneAllRemember, RememberedMoveFeedsLaterLink)
{
    const FaceSupport s = supportOf(
        "Name:Test Sweep\nManaCost:2 W\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ "
        "Battlefield | Destination$ Exile | RememberChanged$ True | SubAbility$ DBGain\n"
        "SVar:DBGain:DB$ GainLife | LifeAmount$ 2 | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}

TEST(ZoneAllRemember, ACardFilterIsRead)
{
    // Collision of Realms (#2803): only the moved cards that match stay remembered.
    const FaceSupport s =
        supportOf("Name:Test Sweep\nManaCost:2 W\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ "
                  "Battlefield | Destination$ Exile | RememberChanged$ Card.!token\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}

TEST(ZoneAllRemember, AnUnreadableFilterStaysManual)
{
    const FaceSupport s =
        supportOf("Name:Test Sweep\nManaCost:2 W\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ "
                  "Battlefield | Destination$ Exile | RememberChanged$ Card.noSuchFilter\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[0].reasons.contains(QStringLiteral("param:ChangeZoneAll.RememberChanged")));
}
