// ChangeZone TargetsForEachPlayer$: one target per player ("for each player, up to one target ...").

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
std::string reasons(const QString &line)
{
    CardFace face;
    face.svars.insert("OneEach", "PlayerCountPlayers$Amount");
    face.abilities.append(ScriptAbility::parse(line));
    return checkSupport(face).abilities[0].reasons.join(',').toStdString();
}
} // namespace

TEST(ZoneEachPlayer, OneTargetPerPlayerIsAccepted)
{
    EXPECT_EQ(reasons("SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Permanent.nonLand | "
                      "TargetMin$ 0 | TargetMax$ OneEach | TargetsForEachPlayer$ True"),
              "");
    EXPECT_EQ(reasons("SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                      "TargetMin$ 0 | TargetMax$ OneEach | TargetsForEachPlayer$ True | GainControl$ True"),
              "");
}

TEST(ZoneEachPlayer, AFalseFlagStaysManual)
{
    EXPECT_NE(reasons("SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Permanent | "
                      "TargetMax$ OneEach | TargetsForEachPlayer$ False"),
              "");
}
