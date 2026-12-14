// W19-1: Mana ability riders and restricted spend riders
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QList<ManaAbility> parseMana(const char *text)
{
    return manaAbilities(CardScript::parse(QString::fromLatin1(text)).faces[0]);
}
} // namespace

TEST(ManaRidersSpecTest, DontUntapEffectRiderIsSupportedAndFlagged)
{
    const char *script =
        "Name:Test Marsh\nTypes:Land\n"
        "A:AB$ Mana | Cost$ T | Produced$ C\n"
        "A:AB$ Mana | Cost$ T | Produced$ Combo B R | SubAbility$ DBStayTapped\n"
        "SVar:DBStayTapped:DB$ Effect | ReplacementEffects$ DontUntap | RememberObjects$ Self | "
        "ExileOnMoved$ Battlefield | Duration$ UntilTheEndOfYourNextUntap\n"
        "SVar:DontUntap:Event$ Untap | ValidCard$ Card.IsRemembered | ValidStepTurnToController$ Player.Activator | "
        "Layer$ CantHappen | Description$ EFFECTSOURCE doesn't untap during your next untap step.\n";

    const QList<ManaAbility> abilities = parseMana(script);
    ASSERT_EQ(abilities.size(), 2);
    EXPECT_TRUE(abilities[0].isSupported());
    EXPECT_FALSE(abilities[0].doesntUntap);
    EXPECT_TRUE(abilities[1].isSupported()) << abilities[1].unsupported.join(",").toStdString();
    EXPECT_TRUE(abilities[1].doesntUntap);
    EXPECT_TRUE(abilities[1].riderSvar.isEmpty());
    EXPECT_TRUE(checkSupport(CardScript::parse(QString::fromLatin1(script)).faces[0]).abilities[1].supported);
}

TEST(ManaRidersSpecTest, DontUntapWrongDurationOrTargetStaysManual)
{
    const char *wrongDuration =
        "Name:Test Bad\nTypes:Land\n"
        "A:AB$ Mana | Cost$ T | Produced$ B | SubAbility$ DBStayTapped\n"
        "SVar:DBStayTapped:DB$ Effect | ReplacementEffects$ DontUntap | RememberObjects$ Self | "
        "Duration$ Permanent\n"
        "SVar:DontUntap:Event$ Untap | ValidCard$ Card.IsRemembered | ValidStepTurnToController$ Player.Activator | "
        "Layer$ CantHappen\n";
    const QList<ManaAbility> abilities = parseMana(wrongDuration);
    ASSERT_EQ(abilities.size(), 1);
    EXPECT_FALSE(abilities[0].isSupported());
    EXPECT_FALSE(abilities[0].doesntUntap);
}

TEST(ManaRidersSpecTest, ManaBatteryWithSubAbilityXIsSupported)
{
    const char *script = "Name:Test Battery\nManaCost:4\nTypes:Artifact\n"
                         "A:AB$ PutCounter | Cost$ 2 T | CounterType$ CHARGE | CounterNum$ 1\n"
                         "A:AB$ Mana | Cost$ T SubCounter<X/CHARGE> | Produced$ B | SubAbility$ DBMana\n"
                         "SVar:DBMana:DB$ Mana | Produced$ B | Amount$ X\n"
                         "SVar:X:Count$xPaid\n";

    const CardFace face = CardScript::parse(QString::fromLatin1(script)).faces[0];
    const QList<ManaAbility> abilities = manaAbilities(face);
    ASSERT_EQ(abilities.size(), 1);
    EXPECT_TRUE(abilities[0].isSupported()) << abilities[0].unsupported.join(",").toStdString();
    EXPECT_EQ(abilities[0].xCounter, QStringLiteral("CHARGE"));
    EXPECT_TRUE(abilities[0].xAddsBase);
    EXPECT_EQ(abilities[0].fixed, QStringLiteral("B"));
    EXPECT_EQ(abilities[0].amount, 1);
    EXPECT_TRUE(manaAbilityReasons(face, 1).isEmpty());
}

TEST(ManaRidersSpecTest, ManaBatteryColorMismatchOrMissingPaidXStaysManual)
{
    const char *mismatch = "Name:Test Bad Battery\nTypes:Artifact\n"
                           "A:AB$ Mana | Cost$ T SubCounter<X/CHARGE> | Produced$ B | SubAbility$ DBMana\n"
                           "SVar:DBMana:DB$ Mana | Produced$ U | Amount$ X\n"
                           "SVar:X:Count$xPaid\n";
    EXPECT_FALSE(parseMana(mismatch)[0].isSupported());

    const char *noX = "Name:Test Bad Battery 2\nTypes:Artifact\n"
                      "A:AB$ Mana | Cost$ T SubCounter<X/CHARGE> | Produced$ B | SubAbility$ DBMana\n"
                      "SVar:DBMana:DB$ Mana | Produced$ B | Amount$ 2\n";
    EXPECT_FALSE(parseMana(noX)[0].isSupported());
}

TEST(ManaRidersSpecTest, RemoveCounterImmediateTriggerAndMillRidersAreSupported)
{
    const char *temple = "Name:Test Temple\nTypes:Land\n"
                         "A:AB$ Mana | Cost$ T | Produced$ U | SubAbility$ DBSub\n"
                         "SVar:DBSub:DB$ RemoveCounter | Defined$ Self | CounterType$ TIME | CounterNum$ 1\n";
    const QList<ManaAbility> templeAbilities = parseMana(temple);
    ASSERT_EQ(templeAbilities.size(), 1);
    EXPECT_TRUE(templeAbilities[0].isSupported()) << templeAbilities[0].unsupported.join(",").toStdString();
    EXPECT_EQ(templeAbilities[0].riderSvar, QStringLiteral("DBSub"));

    const char *agent = "Name:Test Agent\nManaCost:1 G W U\nTypes:Creature\nPT:4/4\n"
                        "A:AB$ Mana | Cost$ T | Produced$ C | SubAbility$ DBImm\n"
                        "SVar:DBImm:DB$ ImmediateTrigger | Execute$ TrigMill\n"
                        "SVar:TrigMill:DB$ Mill | NumCards$ 2\n";
    const QList<ManaAbility> agentAbilities = parseMana(agent);
    ASSERT_EQ(agentAbilities.size(), 1);
    EXPECT_TRUE(agentAbilities[0].isSupported()) << agentAbilities[0].unsupported.join(",").toStdString();
    EXPECT_EQ(agentAbilities[0].riderSvar, QStringLiteral("DBImm"));

    const char *miller = "Name:Test Miller\nTypes:Artifact\n"
                         "A:AB$ Mana | Cost$ T | Produced$ C | SubAbility$ DBMill\n"
                         "SVar:DBMill:DB$ Mill | NumCards$ 2\n";
    EXPECT_TRUE(parseMana(miller)[0].isSupported());

    const char *upToRemove =
        "Name:Test UpTo\nTypes:Land\n"
        "A:AB$ Mana | Cost$ T | Produced$ U | SubAbility$ DBSub\n"
        "SVar:DBSub:DB$ RemoveCounter | Defined$ Self | CounterType$ TIME | CounterNum$ 1 | UpTo$ True\n";
    EXPECT_FALSE(parseMana(upToRemove)[0].isSupported());
}

TEST(ManaRidersSpecTest, ComboAnyDifferentAndDoubleManaInPool)
{
    const char *vessel =
        "Name:Test Vessel\nManaCost:4\nTypes:Artifact\n"
        "A:AB$ Mana | Cost$ T | Amount$ 2 | Produced$ Combo AnyDifferent | RestrictValid$ Spell.Planeswalker\n";
    const QList<ManaAbility> vesselAbilities = parseMana(vessel);
    ASSERT_EQ(vesselAbilities.size(), 1);
    EXPECT_TRUE(vesselAbilities[0].isSupported()) << vesselAbilities[0].unsupported.join(",").toStdString();
    EXPECT_TRUE(vesselAbilities[0].choose);
    EXPECT_TRUE(vesselAbilities[0].anyDifferent);
    EXPECT_EQ(vesselAbilities[0].amount, 2);
    EXPECT_EQ(vesselAbilities[0].options, QStringLiteral("WUBRG"));
    EXPECT_TRUE(vesselAbilities[0].restricted);
    EXPECT_TRUE(vesselAbilities[0].restriction.isReadable());

    const char *badDifferent = "Name:Test Bad Diff\nTypes:Artifact\n"
                               "A:AB$ Mana | Cost$ T | Amount$ 6 | Produced$ Combo AnyDifferent\n";
    EXPECT_FALSE(parseMana(badDifferent)[0].isSupported());

    const char *cube = "Name:Test Cube\nManaCost:2\nTypes:Artifact\n"
                       "A:AB$ Mana | Cost$ 3 T | Produced$ Special DoubleManaInPool\n";
    const QList<ManaAbility> cubeAbilities = parseMana(cube);
    ASSERT_EQ(cubeAbilities.size(), 1);
    EXPECT_TRUE(cubeAbilities[0].isSupported()) << cubeAbilities[0].unsupported.join(",").toStdString();
    EXPECT_TRUE(cubeAbilities[0].doublePool);
    EXPECT_TRUE(cubeAbilities[0].hasManaCost);

    const char *badCube = "Name:Test Bad Cube\nTypes:Artifact\n"
                          "A:AB$ Mana | Cost$ 3 T | Produced$ Special DoubleManaInPool | Amount$ 2\n";
    EXPECT_FALSE(parseMana(badCube)[0].isSupported());
}
