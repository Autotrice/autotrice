/** @file grant_static_test.cpp
 *  @brief GRANT-STATIC: `AddStaticAbility$` lines that give other permanents a keyword or P/T static run; every other
 *         shape stays manual with its reason.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

rules::CardFace faceOf(const QString &body, const QString &types = QStringLiteral("Enchantment"))
{
    return rules::CardScript::parse(QStringLiteral("Name:Test Grantor\nManaCost:2\nTypes:") + types +
                                    QStringLiteral("\n") + body)
        .faces.value(0);
}

QStringList reasonsOf(const QString &body, const QString &types = QStringLiteral("Enchantment"))
{
    return rules::checkSupport(faceOf(body, types)).vetoReasons;
}

TEST(GrantStaticTest, KeywordAndPtGrantsToOthersRun)
{
    // A keyword granted to Equipment (Rune), a P/T grant to commanders (Inspiring Leader) and one to Slivers (Sedge).
    EXPECT_TRUE(reasonsOf(QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Equipment | "
                                         "AddStaticAbility$ ST\n"
                                         "SVar:ST:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | "
                                         "AddKeyword$ Flying\n"))
                    .isEmpty());
    EXPECT_TRUE(reasonsOf(QStringLiteral("S:Mode$ Continuous | Affected$ Creature.IsCommander+YouOwn | "
                                         "AddStaticAbility$ Buff\n"
                                         "SVar:Buff:Mode$ Continuous | Affected$ Creature.token+YouCtrl | "
                                         "AddPower$ 2 | AddToughness$ 2\n"))
                    .isEmpty());
    EXPECT_TRUE(reasonsOf(QStringLiteral("S:Mode$ Continuous | Affected$ Creature.Sliver | AddStaticAbility$ ST\n"
                                         "SVar:ST:Mode$ Continuous | AffectedDefined$ Self | AddPower$ 1 | "
                                         "AddToughness$ 1 | IsPresent$ Swamp.YouCtrl\n"))
                    .isEmpty());
}

TEST(GrantStaticTest, GrantBesideKeywordAndPtRuns)
{
    // The outer line also gives a keyword (Criminal Past) or P/T (Giant's Amulet): its other halves are read too.
    EXPECT_TRUE(reasonsOf(QStringLiteral("S:Mode$ Continuous | Affected$ Creature.IsCommander+YouOwn | "
                                         "AddKeyword$ Menace | AddStaticAbility$ ST\n"
                                         "SVar:ST:Mode$ Continuous | AffectedDefined$ Self | AddPower$ X\n"
                                         "SVar:X:Count$ValidGraveyard Creature.YouOwn\n"))
                    .isEmpty());
    EXPECT_TRUE(reasonsOf(QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | "
                                         "AddToughness$ 1 | AddStaticAbility$ ST\n"
                                         "SVar:ST:Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.untapped "
                                         "| AddKeyword$ Hexproof\n"),
                          QStringLiteral("Artifact Equipment"))
                    .isEmpty());
    const rules::CardFace face = faceOf(QStringLiteral("S:Mode$ Continuous | Affected$ Creature | "
                                                       "AddStaticAbility$ ST\n"
                                                       "SVar:ST:Mode$ Continuous | AffectedDefined$ Self | "
                                                       "AddKeyword$ Flying\n"));
    const rules::AbilityGrant grant = rules::AbilityGrant::parse(face.statics.value(0), face);
    EXPECT_TRUE(grant.otherStatics);
    EXPECT_FALSE(grant.stationStatics);
}

TEST(GrantStaticTest, NestedGrantStaysManual)
{
    const QStringList reasons =
        reasonsOf(QStringLiteral("S:Mode$ Continuous | Affected$ Creature | AddStaticAbility$ ST\n"
                                 "SVar:ST:Mode$ Continuous | AffectedDefined$ Self | AddStaticAbility$ Inner\n"
                                 "SVar:Inner:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying\n"));
    EXPECT_FALSE(reasons.isEmpty());
}

TEST(GrantStaticTest, OtherModesStayManual)
{
    const QStringList reasons = reasonsOf(QStringLiteral("S:Mode$ Continuous | Affected$ Creature | "
                                                         "AddStaticAbility$ ST\n"
                                                         "SVar:ST:Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | "
                                                         "Amount$ 1\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("static-param:Continuous.AddStaticAbility")))
        << reasons.join(", ").toStdString();
}

TEST(GrantStaticTest, LandPlayGrantToOthersStaysManual)
{
    const QStringList reasons = reasonsOf(QStringLiteral("S:Mode$ Continuous | Affected$ Creature | "
                                                         "AddStaticAbility$ ST\n"
                                                         "SVar:ST:Mode$ Continuous | Affected$ You | "
                                                         "AdjustLandPlays$ 1\n"));
    EXPECT_FALSE(reasons.isEmpty());
    const rules::CardFace face =
        faceOf(QStringLiteral("S:Mode$ Continuous | Affected$ Creature | "
                              "AddStaticAbility$ ST\n"
                              "SVar:ST:Mode$ Continuous | Affected$ You | AdjustLandPlays$ 1\n"));
    EXPECT_FALSE(rules::AbilityGrant::parse(face.statics.value(0), face).otherStatics);
}

TEST(GrantStaticTest, GraveyardGrantorStaysManual)
{
    const QStringList reasons = reasonsOf(QStringLiteral("S:Mode$ Continuous | EffectZone$ Graveyard | "
                                                         "Affected$ Creature | AddStaticAbility$ ST\n"
                                                         "SVar:ST:Mode$ Continuous | AffectedDefined$ Self | "
                                                         "AddKeyword$ Flying\n"));
    EXPECT_FALSE(reasons.isEmpty());
}

TEST(GrantStaticTest, DefiningStaticStillRefusesAGrant)
{
    const QStringList reasons = reasonsOf(QStringLiteral("S:Mode$ Continuous | CharacteristicDefining$ True | "
                                                         "SetPower$ 3 | SetToughness$ 3 | AddStaticAbility$ ST\n"
                                                         "SVar:ST:Mode$ Continuous | AffectedDefined$ Self | "
                                                         "AddKeyword$ Flying\n"));
    EXPECT_FALSE(reasons.isEmpty());
}

} // namespace
