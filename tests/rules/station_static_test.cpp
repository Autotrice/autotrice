/** @file station_static_test.cpp
 *  @brief `Station$ N` threshold statics are judged by the readers of what they grant.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

QStringList reasonsOf(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(text));
    const rules::FaceSupport support = rules::checkSupport(script.faces.value(0));
    QStringList reasons = support.vetoReasons;
    for (const auto &keyword : support.keywordLines) {
        reasons.append(keyword.reasons);
    }
    return reasons;
}

TEST(StationStaticTest, ThresholdGrantsOfAbilityTriggerTypeAndPtAreSupported)
{
    const QStringList reasons = reasonsOf(R"(Name:Test Seedship
ManaCost:4
Types:Artifact Spacecraft
K:Station
S:Mode$ Continuous | AffectedDefined$ Self | Station$ 2 | AddAbility$ Draw
SVar:Draw:AB$ Draw | Cost$ 1 T Sac<1/Land> | NumCards$ 2 | SubAbility$ DBEffect
SVar:DBEffect:DB$ Effect | StaticAbilities$ Exploration
SVar:Exploration:Mode$ Continuous | Affected$ You | AdjustLandPlays$ 1
S:Mode$ Continuous | AffectedDefined$ Self | Station$ 8 | AddType$ Creature | SetPower$ 6 | SetToughness$ 7 | AddKeyword$ Flying & Haste | AddTrigger$ SacTrig
SVar:SacTrig:Mode$ Sacrificed | ValidCard$ Land | ValidPlayer$ You | Execute$ Lose | TriggerZones$ Battlefield
SVar:Lose:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2
)");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(StationStaticTest, ThresholdStaticGrantingAGraveyardPlayPermissionIsRead)
{
    // MayPlay$ from the graveyard is a live whole-zone permission the server runs (play_permission_static), so the
    // hosted static is readable and the station threshold is supported.
    const QStringList reasons = reasonsOf(R"(Name:Test Hulk
ManaCost:4
Types:Artifact Spacecraft
K:Station
S:Mode$ Continuous | AffectedDefined$ Self | Station$ 3 | AddStaticAbility$ Fly
SVar:Fly:Mode$ Continuous | Affected$ Card.YouOwn | MayPlay$ True | AffectedZone$ Graveyard
)");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

} // namespace
