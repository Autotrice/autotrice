// W21-13: Doubled triggers and mutate trigger conditions.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/panharmonicon_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
TriggerSpec triggerOf(const char *line)
{
    return TriggerSpec::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

PanharmoniconStatic panhaOf(const char *line)
{
    return PanharmoniconStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

FaceSupport supportOf(const QString &scriptText)
{
    return checkSupport(CardScript::parse(scriptText).faces[0]);
}
} // namespace

TEST(DoubledTriggersMutateSpecTest, SupportedPanharmoniconModesCoverExpectedTriggers)
{
    const PanharmoniconStatic entered =
        panhaOf("Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
                "ValidCause$ Artifact,Creature | Destination$ Battlefield");
    EXPECT_TRUE(entered.isSupported());
    EXPECT_EQ(entered.mode, PanharmoniconStatic::Mode::Entered);

    const PanharmoniconStatic dying =
        panhaOf("Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
                "ValidCause$ Creature | Origin$ Battlefield | Destination$ Graveyard");
    EXPECT_TRUE(dying.isSupported());
    EXPECT_EQ(dying.mode, PanharmoniconStatic::Mode::Dying);

    const PanharmoniconStatic attacks =
        panhaOf("Mode$ Panharmonicon | ValidMode$ Attacks,AttackersDeclared,AttackersDeclaredOneTarget | "
                "ValidCard$ Permanent.YouCtrl | ValidCause$ Creature");
    EXPECT_TRUE(attacks.isSupported());
    EXPECT_EQ(attacks.mode, PanharmoniconStatic::Mode::Attacks);

    const PanharmoniconStatic drawn = panhaOf("Mode$ Panharmonicon | ValidMode$ Drawn | ValidCard$ Permanent.YouCtrl");
    EXPECT_TRUE(drawn.isSupported());
    EXPECT_EQ(drawn.mode, PanharmoniconStatic::Mode::Drawn);

    const PanharmoniconStatic any = panhaOf("Mode$ Panharmonicon | ValidCard$ Creature.YouCtrl+Legendary");
    EXPECT_TRUE(any.isSupported());
    EXPECT_EQ(any.mode, PanharmoniconStatic::Mode::Any);
}

TEST(DoubledTriggersMutateSpecTest, ZoneChangeAndBatchTriggerShapesParseForDoubling)
{
    const TriggerSpec handToBf =
        triggerOf("Mode$ ChangesZone | Origin$ Hand | Destination$ Battlefield | ValidCard$ Creature | Execute$ X");
    EXPECT_TRUE(handToBf.supported());
    EXPECT_EQ(handToBf.event, TriggerSpec::Event::ZoneChanged);
    EXPECT_EQ(handToBf.originZones, QStringList{QStringLiteral("hand")});
    EXPECT_EQ(handToBf.destinationZones, QStringList{QStringLiteral("table")});

    const TriggerSpec exile =
        triggerOf("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Exile | ValidCard$ Creature | Execute$ X");
    EXPECT_TRUE(exile.supported());
    EXPECT_EQ(exile.event, TriggerSpec::Event::Dies);
    EXPECT_EQ(exile.destinationZones, QStringList{QStringLiteral("rfg")});

    const TriggerSpec zallEnter =
        triggerOf("Mode$ ChangesZoneAll | ValidCards$ Permanent | Destination$ Battlefield | Execute$ X");
    EXPECT_TRUE(zallEnter.supported());
    EXPECT_EQ(zallEnter.event, TriggerSpec::Event::ChangesZoneAll);
    EXPECT_EQ(zallEnter.destinationZones, QStringList{QStringLiteral("table")});

    const TriggerSpec zallDie = triggerOf(
        "Mode$ ChangesZoneAll | ValidCards$ Creature | Origin$ Battlefield | Destination$ Graveyard | Execute$ X");
    EXPECT_TRUE(zallDie.supported());
    EXPECT_EQ(zallDie.event, TriggerSpec::Event::ChangesZoneAll);
    EXPECT_EQ(zallDie.originZones, QStringList{QStringLiteral("table")});
    EXPECT_EQ(zallDie.destinationZones, QStringList{QStringLiteral("grave")});

    const TriggerSpec declared = triggerOf(
        "Mode$ AttackersDeclared | ValidAttackers$ Creature.YouCtrl | ValidAttackersAmount$ EQ1 | Execute$ X");
    EXPECT_TRUE(declared.supported());
    EXPECT_EQ(declared.event, TriggerSpec::Event::AttackersDeclared);

    const TriggerSpec oneTarget =
        triggerOf("Mode$ AttackersDeclaredOneTarget | ValidAttackers$ Creature.YouCtrl | Execute$ X");
    EXPECT_TRUE(oneTarget.supported());
    EXPECT_EQ(oneTarget.event, TriggerSpec::Event::AttackersDeclaredOneTarget);
}

TEST(DoubledTriggersMutateSpecTest, MutatesTriggerRemainsExplicitlyUnsupported)
{
    const TriggerSpec mutates = triggerOf("Mode$ Mutates | ValidCard$ Card.Self | Execute$ TrigGain");
    EXPECT_FALSE(mutates.supported());
    EXPECT_EQ(mutates.event, TriggerSpec::Event::None);
    EXPECT_TRUE(mutates.unsupported.contains(QStringLiteral("trigger:Mutates")));

    const FaceSupport face = supportOf(QStringLiteral("Name:Test Mutater\nManaCost:2 G\nTypes:Creature Beast\nPT:3/3\n"
                                                      "K:Mutate:1 G\n"
                                                      "T:Mode$ Mutates | ValidCard$ Card.Self | Execute$ TrigGain\n"
                                                      "SVar:TrigGain:DB$ GainLife | LifeAmount$ 2\n"));
    EXPECT_FALSE(face.vetoed);
    ASSERT_FALSE(face.abilities.isEmpty());
    EXPECT_FALSE(face.abilities[0].supported);
    EXPECT_TRUE(face.abilities[0].reasons.contains(QStringLiteral("trigger:Mutates")));
}
