// ChangeZoneAll `UseAllOriginZones$ True` with a single origin zone is the plain move. Made-up Forge-syntax cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(ZoneAllSingleOriginTest, TargetedPlayerBattlefieldWithUseAllOriginZonesIsSupported)
{
    const QString text = QStringLiteral(
        "Name:Test Recall\nManaCost:1 U\nTypes:Instant\n"
        "A:SP$ ChangeZoneAll | ValidTgts$ Player | ChangeType$ Artifact.YouCtrl | UseAllOriginZones$ True | "
        "Origin$ Battlefield | Destination$ Hand\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces.value(0));
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].reasons.isEmpty()) << s.abilities[0].reasons.join(",").toStdString();
    EXPECT_TRUE(s.abilities[0].supported);
}
