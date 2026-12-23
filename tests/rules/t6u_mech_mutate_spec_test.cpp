// U-MECH-MUTATE: the Mutates trigger (Mode$ Mutates) parses as a supported event trigger.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
TriggerSpec triggerOf(const char *line)
{
    return TriggerSpec::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

FaceSupport supportOf(const QString &scriptText)
{
    return checkSupport(CardScript::parse(scriptText).faces[0]);
}
} // namespace

TEST(T6uMechMutateSpecTest, SelfMutatesTriggerIsSupported)
{
    const TriggerSpec mutates = triggerOf("Mode$ Mutates | ValidCard$ Card.Self | Execute$ TrigGain");
    EXPECT_TRUE(mutates.supported()) << mutates.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_EQ(mutates.event, TriggerSpec::Event::Mutates);
    EXPECT_TRUE(mutates.selfOnly);
    EXPECT_EQ(mutates.execute, QStringLiteral("TrigGain"));
}

TEST(T6uMechMutateSpecTest, WatchedCreatureAndZonesAreRead)
{
    const TriggerSpec mutates =
        triggerOf("Mode$ Mutates | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | OptionalDecider$ You | "
                  "Execute$ TrigGain");
    EXPECT_TRUE(mutates.supported()) << mutates.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_EQ(mutates.event, TriggerSpec::Event::Mutates);
    EXPECT_FALSE(mutates.selfOnly);
    EXPECT_TRUE(mutates.optional);
    EXPECT_EQ(mutates.watchZones, QStringList{QStringLiteral("table")});

    // A graveyard watcher (a card that reads a mutate from the grave) is a zone the server can watch too.
    const TriggerSpec fromGrave =
        triggerOf("Mode$ Mutates | ValidCard$ Creature | TriggerZones$ Graveyard | Execute$ TrigGain");
    EXPECT_TRUE(fromGrave.supported()) << fromGrave.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_EQ(fromGrave.watchZones, QStringList{QStringLiteral("grave")});
}

TEST(T6uMechMutateSpecTest, AnUnreadableZoneKeepsItsReason)
{
    // #2721 watches the library; the ante zone has no watcher.
    const TriggerSpec library =
        triggerOf("Mode$ Mutates | ValidCard$ Card.Self | TriggerZones$ Library | Execute$ TrigGain");
    EXPECT_TRUE(library.supported()) << library.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_EQ(library.watchZones, QStringList{QStringLiteral("deck")});

    const TriggerSpec badZone =
        triggerOf("Mode$ Mutates | ValidCard$ Card.Self | TriggerZones$ Ante | Execute$ TrigGain");
    EXPECT_FALSE(badZone.supported());
    EXPECT_EQ(badZone.event, TriggerSpec::Event::Mutates);
    EXPECT_TRUE(badZone.unsupported.contains(QStringLiteral("trigger-param:Mutates.TriggerZones")));

    const TriggerSpec badDecider =
        triggerOf("Mode$ Mutates | ValidCard$ Card.Self | OptionalDecider$ Opponent | Execute$ TrigGain");
    EXPECT_FALSE(badDecider.supported());
    EXPECT_TRUE(badDecider.unsupported.contains(QStringLiteral("trigger-param:Mutates.OptionalDecider")));
}

TEST(T6uMechMutateSpecTest, TheExecuteChainIsChecked)
{
    const FaceSupport face = supportOf(QStringLiteral("Name:Test Mutater\nManaCost:2 G\nTypes:Creature Beast\nPT:3/3\n"
                                                      "K:Mutate:1 G\n"
                                                      "T:Mode$ Mutates | ValidCard$ Card.Self | Execute$ TrigGain\n"
                                                      "SVar:TrigGain:DB$ GainLife | LifeAmount$ 2\n"));
    EXPECT_FALSE(face.vetoed);
    ASSERT_FALSE(face.abilities.isEmpty());
    EXPECT_TRUE(face.abilities[0].supported) << face.abilities[0].reasons.join(QLatin1Char(',')).toStdString();
    EXPECT_TRUE(face.abilities[0].reasons.filter(QStringLiteral("trigger:Mutates")).isEmpty());
}
