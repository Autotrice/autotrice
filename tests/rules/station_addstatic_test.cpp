/** @file station_addstatic_test.cpp
 *  @brief `Station$ N | AddStaticAbility$` lines run when every granted static is one the server reads.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

QStringList reasonsOf(const QString &statics)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Test Ship\nManaCost:4\nTypes:Artifact Spacecraft\nK:Station\n") + statics);
    return rules::checkSupport(script.faces.value(0)).vetoReasons;
}

TEST(StationAddStaticTest, KeywordPtAndLandPlayGrantsAreSupported)
{
    const QStringList reasons = reasonsOf(QStringLiteral(
        "S:Mode$ Continuous | AffectedDefined$ Self | Station$ 7 | AddType$ Creature | SetPower$ 5 | SetToughness$ 5 | "
        "AddKeyword$ Flying | AddStaticAbility$ Keep\n"
        "SVar:Keep:Mode$ Continuous | Affected$ Creature.Legendary+YouCtrl+Other+tapped | AddKeyword$ Indestructible\n"
        "S:Mode$ Continuous | AffectedDefined$ Self | Station$ 3 | AddStaticAbility$ Lands\n"
        "SVar:Lands:Mode$ Continuous | Affected$ You | AdjustLandPlays$ 1\n"
        "S:Mode$ Continuous | AffectedDefined$ Self | Station$ 2 | AddStaticAbility$ Anthem\n"
        "SVar:Anthem:Mode$ Continuous | Affected$ Creature.YouCtrl+Other | AddPower$ 1 | AddToughness$ 1\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(StationAddStaticTest, PlayPermissionGrantIsSupported)
{
    // automated by #1780: a Station MayPlay grant holds at its charge threshold.
    const QStringList reasons =
        reasonsOf(QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | Station$ 8 | AddStaticAbility$ Cast\n"
                                 "SVar:Cast:Mode$ Continuous | Affected$ Permanent.nonLand+YouOwn | MayPlay$ True | "
                                 "AffectedZone$ Graveyard\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(StationAddStaticTest, UnreadGrantedStaticStaysManual)
{
    // A granted line the server has no reader for (a name change) keeps the Station grant manual.
    EXPECT_FALSE(
        reasonsOf(QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | Station$ 8 | AddStaticAbility$ Rename\n"
                                 "SVar:Rename:Mode$ Continuous | Affected$ Creature.YouCtrl | SetName$ Test Name\n"))
            .isEmpty());
}

TEST(StationAddStaticTest, GrantWithoutStationStaysManual)
{
    EXPECT_FALSE(reasonsOf(QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | AddStaticAbility$ Lands\n"
                                          "SVar:Lands:Mode$ Continuous | Affected$ You | AdjustLandPlays$ 1\n"))
                     .isEmpty());
}

} // namespace
