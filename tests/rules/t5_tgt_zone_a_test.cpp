// t5a-tgt-zone-a: reasons that embed a comma list of zone words (`Origin$ Hand,Graveyard`) keep one tag per zone.
// The coverage dump joins reasons with commas, so a list hidden inside one reason used to read as a bare reason
// (`Graveyard`) of its own. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n');
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? QStringList() : support.abilities.first().reasons;
}

QStringList vetoReasonsFor(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\nPT:1/1\nS:Mode$ ") +
                         QString::fromLatin1(staticLine) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}
} // namespace

TEST(TgtZoneAttributionTest, EveryZoneInAListKeepsItsTag)
{
    EXPECT_EQ(attributedZoneReasons({QStringLiteral("zone:ChangeZone.Origin.Hand,Graveyard")}),
              (QStringList{QStringLiteral("zone:ChangeZone.Origin.Hand"),
                           QStringLiteral("zone:ChangeZone.Origin.Graveyard")}));
    EXPECT_EQ(attributedZoneReasons({QStringLiteral("trigger-zone:TriggerZones.Hand,Library,Graveyard,Exile,Stack")}),
              (QStringList{QStringLiteral("trigger-zone:TriggerZones.Hand"),
                           QStringLiteral("trigger-zone:TriggerZones.Library"),
                           QStringLiteral("trigger-zone:TriggerZones.Graveyard"),
                           QStringLiteral("trigger-zone:TriggerZones.Exile"),
                           QStringLiteral("trigger-zone:TriggerZones.Stack")}));
    EXPECT_EQ(attributedZoneReasons({QStringLiteral("zone:Continuous.AffectedZone.Hand,Library,Command")}),
              (QStringList{QStringLiteral("zone:Continuous.AffectedZone.Hand"),
                           QStringLiteral("zone:Continuous.AffectedZone.Library"),
                           QStringLiteral("zone:Continuous.AffectedZone.Command")}));
    EXPECT_EQ(attributedZoneReasons({QStringLiteral("static:MayPlay:mayplay:zone.Graveyard,Exile")}),
              (QStringList{QStringLiteral("static:MayPlay:mayplay:zone.Graveyard"),
                           QStringLiteral("static:MayPlay:mayplay:zone.Exile")}));
}

TEST(TgtZoneAttributionTest, CountReasonsKeepTheirCountPrefix)
{
    EXPECT_EQ(attributedZoneReasons({QStringLiteral("count:ValidGraveyard,Exile")}),
              (QStringList{QStringLiteral("count:ValidGraveyard"), QStringLiteral("count:ValidExile")}));
}

TEST(TgtZoneAttributionTest, ReasonsWithoutAZoneListAreUnchanged)
{
    EXPECT_EQ(attributedZoneReasons({QStringLiteral("api:Tap")}), QStringList{QStringLiteral("api:Tap")});
    EXPECT_EQ(attributedZoneReasons({QStringLiteral("zone:ChangeZone.Origin.Exile")}),
              QStringList{QStringLiteral("zone:ChangeZone.Origin.Exile")});
    // A selector list is not a zone list: its first word carries no zone tag.
    EXPECT_EQ(attributedZoneReasons({QStringLiteral("valid:Creature,Player")}),
              QStringList{QStringLiteral("valid:Creature,Player")});
}

TEST(TgtZoneAttributionTest, ChangeZoneReportsEachOriginZone)
{
    const QStringList reasons =
        reasonsFor("ChangeZone | Origin$ Hand,Graveyard | Destination$ Battlefield | ValidTgts$ Creature");
    EXPECT_TRUE(reasons.contains(QStringLiteral("zone:ChangeZone.Origin.Hand"))) << reasons.join(", ").toStdString();
    EXPECT_TRUE(reasons.contains(QStringLiteral("zone:ChangeZone.Origin.Graveyard")))
        << reasons.join(", ").toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("Graveyard")));
}

TEST(TgtZoneAttributionTest, ChangeZoneAllReportsEachOriginZone)
{
    const QStringList reasons =
        reasonsFor("ChangeZoneAll | Origin$ Graveyard,Hand | Destination$ Exile | ValidTgts$ Creature");
    EXPECT_TRUE(reasons.contains(QStringLiteral("zone:ChangeZoneAll.Origin.Graveyard")))
        << reasons.join(", ").toStdString();
    EXPECT_TRUE(reasons.contains(QStringLiteral("zone:ChangeZoneAll.Origin.Hand"))) << reasons.join(", ").toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("Hand")));
}

TEST(TgtZoneAttributionTest, ContinuousStaticReportsEachAffectedZone)
{
    const QStringList reasons =
        vetoReasonsFor("Continuous | Affected$ Creature.YouCtrl | AffectedZone$ Hand,Graveyard | SetColor$ Red");
    EXPECT_TRUE(reasons.contains(QStringLiteral("zone:Continuous.AffectedZone.Hand")))
        << reasons.join(", ").toStdString();
    EXPECT_TRUE(reasons.contains(QStringLiteral("zone:Continuous.AffectedZone.Graveyard")))
        << reasons.join(", ").toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("Graveyard")));
}

TEST(TgtZoneAttributionTest, TriggerZonesKeepTheirTagPerZone)
{
    // Exile and Hand are watched now; Ante is not, so the list is refused. The zones the reader knows keep their tag.
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\nPT:1/1\n"
                       "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self "
                       "| TriggerZones$ Exile,Hand,Ante | Execute$ TrigDraw\n"
                       "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n");
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_FALSE(support.abilities.isEmpty());
    const QStringList reasons = support.abilities.first().reasons;
    EXPECT_TRUE(reasons.contains(QStringLiteral("trigger-zone:TriggerZones.Hand"))) << reasons.join(", ").toStdString();
    EXPECT_TRUE(reasons.contains(QStringLiteral("trigger-zone:TriggerZones.Exile")))
        << reasons.join(", ").toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("Exile")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("Hand")));
}

TEST(TgtZoneAttributionTest, AbilityChainReasonsAreAttributedToo)
{
    const CardFace face = CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n"
                                                           "A:SP$ ChangeZone | Origin$ Hand,Graveyard | "
                                                           "Destination$ Battlefield | ValidTgts$ Creature\n"))
                              .faces[0];
    const QStringList reasons = checkAbilityChain(face, face.abilities.first());
    EXPECT_TRUE(reasons.contains(QStringLiteral("zone:ChangeZone.Origin.Hand"))) << reasons.join(", ").toStdString();
    EXPECT_TRUE(reasons.contains(QStringLiteral("zone:ChangeZone.Origin.Graveyard")))
        << reasons.join(", ").toStdString();
}
