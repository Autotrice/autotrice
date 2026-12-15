// K:Class level forms: a ClassLevelGained trigger is synthesized as a CounterAdded trigger on the LEVEL counter.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/class_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace face(const char *extra)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment Class\n") + QString::fromLatin1(extra);
    return CardScript::parse(text).faces[0];
}

const char *kLevelTrigger =
    "K:Class:2:1 G:AddTrigger$ Lv\n"
    "SVar:Lv:Mode$ ClassLevelGained | ClassLevel$ 2 | ValidCard$ Card.Self | TriggerZones$ Battlefield | "
    "Execute$ D | TriggerDescription$ When this Class becomes level 2, draw a card.\n"
    "SVar:D:DB$ Draw | NumCards$ 1\n";
} // namespace

TEST(ClassFormsSpecTest, LevelGainedTriggerBecomesCounterAdded)
{
    const CardFace f = face(kLevelTrigger);
    EXPECT_TRUE(ClassSpec::problems(f).isEmpty());
    ASSERT_EQ(f.triggers.size(), 1);
    EXPECT_EQ(f.triggers[0].api, QLatin1String("CounterAdded"));
    EXPECT_EQ(f.triggers[0].param(QStringLiteral("CounterType")), QLatin1String("LEVEL"));
    EXPECT_EQ(f.triggers[0].param(QStringLiteral("CounterAmount")), QLatin1String("EQ1"));
    EXPECT_EQ(f.triggers[0].param(QStringLiteral("ValidCard")), QLatin1String("Card.Self"));
    EXPECT_EQ(f.triggers[0].param(QStringLiteral("Execute")), QLatin1String("D"));
    EXPECT_FALSE(f.triggers[0].has(QStringLiteral("ClassLevel")));
    EXPECT_EQ(f.abilities.size(), 1);
}

TEST(ClassFormsSpecTest, LevelThreeUsesTwoCounters)
{
    const CardFace f = face("K:Class:2:1:AddStaticAbility$ S\n"
                            "K:Class:3:2:AddTrigger$ Lv\n"
                            "SVar:S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1\n"
                            "SVar:Lv:Mode$ ClassLevelGained | ClassLevel$ 3 | ValidCard$ Card.Self | Execute$ D\n"
                            "SVar:D:DB$ Draw | NumCards$ 1\n");
    ASSERT_EQ(f.triggers.size(), 1);
    EXPECT_EQ(f.triggers[0].param(QStringLiteral("CounterAmount")), QLatin1String("EQ2"));
}

TEST(ClassFormsSpecTest, MismatchedLevelOrCardStaysManual)
{
    const CardFace wrongLevel =
        face("K:Class:2:1:AddTrigger$ Lv\n"
             "SVar:Lv:Mode$ ClassLevelGained | ClassLevel$ 3 | ValidCard$ Card.Self | Execute$ D\n"
             "SVar:D:DB$ Draw | NumCards$ 1\n");
    EXPECT_TRUE(ClassSpec::problems(wrongLevel).contains(QStringLiteral("keyword:Class.level-trigger")));
    EXPECT_TRUE(wrongLevel.triggers.isEmpty());
    const CardFace otherCard =
        face("K:Class:2:1:AddTrigger$ Lv\n"
             "SVar:Lv:Mode$ ClassLevelGained | ClassLevel$ 2 | ValidCard$ Creature | Execute$ D\n"
             "SVar:D:DB$ Draw | NumCards$ 1\n");
    EXPECT_TRUE(ClassSpec::problems(otherCard).contains(QStringLiteral("keyword:Class.level-trigger")));
}

TEST(ClassFormsSpecTest, SynthesizedFaceIsSupported)
{
    const FaceSupport s = checkSupport(face(kLevelTrigger));
    EXPECT_FALSE(s.abilitiesVetoed) << s.vetoReasons.join(QStringLiteral(",")).toStdString();
    for (const KeywordSupport &k : s.keywordLines) {
        EXPECT_TRUE(k.parsed) << k.reasons.join(QStringLiteral(",")).toStdString();
    }
}

TEST(ClassFormsSpecTest, EmptyValidCardStaysManual)
{
    const CardFace f = face("K:Class:2:1:AddTrigger$ Lv\n"
                            "SVar:Lv:Mode$ ClassLevelGained | ClassLevel$ 2 | Execute$ D\n"
                            "SVar:D:DB$ Draw | NumCards$ 1\n");
    EXPECT_TRUE(ClassSpec::problems(f).contains(QStringLiteral("keyword:Class.level-trigger")));
    EXPECT_TRUE(f.triggers.isEmpty());
}

TEST(ClassFormsSpecTest, SynthesizedTriggerHasOneModeKey)
{
    const CardFace f = face(kLevelTrigger);
    ASSERT_EQ(f.triggers.size(), 1);
    int modes = 0;
    for (const auto &pair : f.triggers[0].params) {
        modes += pair.first == QLatin1String("Mode") ? 1 : 0;
    }
    EXPECT_EQ(modes, 0) << "Mode is the kind/api pair, never a second param";
    EXPECT_EQ(f.triggers[0].kind, QLatin1String("Mode"));
    EXPECT_EQ(f.triggers[0].api, QLatin1String("CounterAdded"));
}

// Pins the forms that were already handled before ClassLevelGained: plain level lines keep their IsPresent gate, and a
// Continuous Card.Self static (Barbarian-style) next to a trigger line is gated by the level too.
TEST(ClassFormsSpecTest, StaticAndPlainTriggerLevelsAreGated)
{
    const CardFace f = face("K:Class:2:1:AddStaticAbility$ S | AddTrigger$ T\n"
                            "SVar:S:Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Haste\n"
                            "SVar:T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                            "Execute$ D\n"
                            "SVar:D:DB$ Draw | NumCards$ 1\n");
    EXPECT_TRUE(ClassSpec::problems(f).isEmpty());
    ASSERT_EQ(f.statics.size(), 1);
    ASSERT_EQ(f.triggers.size(), 1);
    EXPECT_EQ(f.statics[0].param(QStringLiteral("IsPresent")), QLatin1String("Card.Self+counters_GE1_LEVEL"));
    EXPECT_EQ(f.triggers[0].param(QStringLiteral("IsPresent")), QLatin1String("Card.Self+counters_GE1_LEVEL"));
}

TEST(ClassFormsSpecTest, ReplacementAndAlreadyGatedLinesStayManual)
{
    const CardFace repl = face("K:Class:2:1:AddReplacementEffect$ Re\n"
                               "SVar:Re:Event$ Moved | ValidCard$ Card.Self | ReplaceWith$ X\n");
    EXPECT_TRUE(ClassSpec::problems(repl).contains(QStringLiteral("keyword:Class.replacement")));
    const CardFace gated =
        face("K:Class:2:1:AddStaticAbility$ S\n"
             "SVar:S:Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Haste | IsPresent$ Land\n");
    EXPECT_TRUE(ClassSpec::problems(gated).contains(QStringLiteral("keyword:Class.gated")));
}
