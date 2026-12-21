// Panharmonicon statics: the extra trigger modes (damage, BecomesTarget, SpellCopy), their event filters
// (ValidSource$, ValidTarget$, CombatDamage$, ValidTurned$), ValidZone$, the Ward ValidTrigger$ disabler and the
// EnduringStory condition. The lines are the real ones Forge writes on the cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/panharmonicon_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
PanharmoniconStatic parse(const char *line)
{
    return PanharmoniconStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

bool faceVetoed(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:4\nTypes:Artifact\nS:") + QString::fromLatin1(staticLine) +
                         QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoed;
}

QStringList reasonStrings(const PanharmoniconStatic &st)
{
    return st.reasons;
}
} // namespace

// Felix Five-Boots: "If a creature you control dealing combat damage to a player causes a triggered ability of a
// permanent you control to trigger, that ability triggers an additional time."
TEST(PanharmoniconExtraModesSpecTest, DamageModesReadSourceTargetAndCombatDamage)
{
    const char *line =
        "Mode$ Panharmonicon | ValidMode$ DamageDone,DamageDoneOnce,DamageDealtOnce,DamageAll | "
        "ValidSource$ Creature.YouCtrl | CombatDamage$ True | ValidTarget$ Player | ValidCard$ Permanent.YouCtrl | "
        "Description$ x";
    const PanharmoniconStatic st = parse(line);
    EXPECT_TRUE(st.isSupported()) << reasonStrings(st).join(',').toStdString();
    EXPECT_EQ(st.cause, PanharmoniconStatic::Cause::Damage);
    EXPECT_EQ(st.validSource.source, QStringLiteral("Creature.YouCtrl"));
    EXPECT_EQ(st.validTarget.source, QStringLiteral("Player"));
    EXPECT_TRUE(st.combatDamageOnly);
    EXPECT_FALSE(faceVetoed(line));
}

// Wayta, Trainer Prodigy: the damaged creature is the ValidTarget$, not the watcher.
TEST(PanharmoniconExtraModesSpecTest, DamageTargetIsJudgedOnTheDamagedThing)
{
    const PanharmoniconStatic st = parse(
        "Mode$ Panharmonicon | ValidMode$ DamageDoneOnce,DamageDone | ValidTarget$ Creature.YouCtrl | "
        "ValidCard$ Permanent.YouCtrl | Description$ x");
    EXPECT_TRUE(st.isSupported()) << reasonStrings(st).join(',').toStdString();
    EXPECT_EQ(st.cause, PanharmoniconStatic::Cause::Damage);
    EXPECT_EQ(st.validTarget.source, QStringLiteral("Creature.YouCtrl"));
    EXPECT_FALSE(st.combatDamageOnly);
}

// Valiant Emberkin: the target that became targeted is the ValidTarget$.
TEST(PanharmoniconExtraModesSpecTest, BecomesTargetReadsTheTarget)
{
    const char *line = "Mode$ Panharmonicon | ValidMode$ BecomesTarget,BecomesTargetOnce | "
                       "ValidCard$ Permanent.YouCtrl | ValidTarget$ Creature.YouCtrl | Description$ x";
    const PanharmoniconStatic st = parse(line);
    EXPECT_TRUE(st.isSupported()) << reasonStrings(st).join(',').toStdString();
    EXPECT_EQ(st.cause, PanharmoniconStatic::Cause::Target);
    EXPECT_EQ(st.validTarget.source, QStringLiteral("Creature.YouCtrl"));
    EXPECT_FALSE(faceVetoed(line));
}

// Veyran, Voice of Duality: copying a spell counts like casting one.
TEST(PanharmoniconExtraModesSpecTest, SpellCopyIsASpellCause)
{
    const char *line = "Mode$ Panharmonicon | ValidMode$ SpellCast,SpellCopy,SpellCastOrCopy | "
                       "ValidCard$ Permanent.YouCtrl | ValidCause$ Instant,Sorcery | ValidActivator$ You | "
                       "Description$ x";
    const PanharmoniconStatic st = parse(line);
    EXPECT_TRUE(st.isSupported()) << reasonStrings(st).join(',').toStdString();
    EXPECT_EQ(st.cause, PanharmoniconStatic::Cause::Spell);
    EXPECT_FALSE(faceVetoed(line));
}

// Panoptic Projektor: ValidTurned$ names the card the TurnFaceUp event turned.
TEST(PanharmoniconExtraModesSpecTest, TurnFaceUpReadsValidTurned)
{
    const char *line = "Mode$ Panharmonicon | ValidMode$ TurnFaceUp | ValidCard$ Permanent.YouCtrl | "
                       "ValidTurned$ Permanent | Description$ x";
    const PanharmoniconStatic st = parse(line);
    EXPECT_TRUE(st.isSupported()) << reasonStrings(st).join(',').toStdString();
    EXPECT_EQ(st.validTurned.source, QStringLiteral("Permanent"));
    EXPECT_FALSE(faceVetoed(line));
}

// Each filter belongs to the modes that carry its event part.
TEST(PanharmoniconExtraModesSpecTest, FiltersOutsideTheirModeStayManual)
{
    for (const char *line :
         {"Mode$ Panharmonicon | ValidMode$ LifeGained | ValidPlayer$ You | ValidSource$ Creature.YouCtrl | "
          "ValidCard$ Permanent.YouCtrl",
          "Mode$ Panharmonicon | ValidMode$ ChangesZone | ValidCard$ Permanent.YouCtrl | ValidTarget$ Creature",
          "Mode$ Panharmonicon | ValidMode$ ChangesZone | ValidCard$ Permanent.YouCtrl | CombatDamage$ True",
          "Mode$ Panharmonicon | ValidMode$ ChangesZone | ValidCard$ Permanent.YouCtrl | ValidTurned$ Permanent",
          "Mode$ Panharmonicon | ValidMode$ DamageDone | ValidCard$ Permanent.YouCtrl | CombatDamage$ False"}) {
        EXPECT_FALSE(parse(line).isSupported()) << line;
    }
}

// ValidZone$ is where the watcher sits: Echoes of Eternity covers a colorless spell on the stack too.
TEST(PanharmoniconExtraModesSpecTest, ValidZoneNamesWatcherZones)
{
    const char *echoes = "Mode$ Panharmonicon | ValidCard$ Card.YouCtrl+Colorless+Other | "
                         "ValidZone$ Battlefield,Stack | Description$ x";
    const PanharmoniconStatic st = parse(echoes);
    EXPECT_TRUE(st.isSupported()) << reasonStrings(st).join(',').toStdString();
    EXPECT_EQ(st.validZones, (QStringList{"table", "stack"}));
    EXPECT_FALSE(faceVetoed(echoes));

    const PanharmoniconStatic command =
        parse("Mode$ Panharmonicon | ValidMode$ ChangesZone | ValidCard$ Permanent.YouCtrl | ValidZone$ Command");
    EXPECT_TRUE(command.isSupported());
    EXPECT_EQ(command.validZones, QStringList{"command"});
    // A zone the offer path never watches stays manual.
    EXPECT_FALSE(parse("Mode$ Panharmonicon | ValidCard$ Permanent.YouCtrl | ValidZone$ Hand").isSupported());
}

// Nowhere to Run: DisableTriggers | ValidTrigger$ Triggered.Ward has no ValidMode$.
TEST(PanharmoniconExtraModesSpecTest, WardDisablerIsReadWithoutAMode)
{
    const PanharmoniconStatic st = parse(
        "Mode$ DisableTriggers | Secondary$ True | ValidTrigger$ Triggered.Ward | "
        "ValidCard$ Creature.OppCtrl+inZoneBattlefield | Description$ x");
    EXPECT_TRUE(st.isSupported()) << reasonStrings(st).join(',').toStdString();
    EXPECT_TRUE(st.disable);
    EXPECT_TRUE(st.watcherOnBattlefield);
    EXPECT_EQ(st.validTrigger, QStringList{"Triggered.Ward"});
    // A ValidTrigger$ on a doubler, or a trigger kind the server cannot name, stays manual.
    EXPECT_FALSE(parse("Mode$ Panharmonicon | ValidTrigger$ Triggered.Ward | ValidCard$ Permanent.YouCtrl")
                     .isSupported());
    EXPECT_FALSE(parse("Mode$ DisableTriggers | ValidTrigger$ Triggered.Landfall | ValidCard$ Permanent.YouCtrl")
                     .isSupported());
}

// Bifur, Melodic Rider: Condition$ EnduringStory is a gate the server accepts (it stays Unknown, so it applies).
TEST(PanharmoniconExtraModesSpecTest, EnduringStoryConditionIsRead)
{
    const char *line = "Mode$ Panharmonicon | ValidCard$ Dwarf.YouCtrl | Condition$ EnduringStory | Description$ x";
    const PanharmoniconStatic st = parse(line);
    EXPECT_TRUE(st.isSupported()) << reasonStrings(st).join(',').toStdString();
    EXPECT_TRUE(st.condition.conditional);
    EXPECT_EQ(st.condition.named, QStringLiteral("EnduringStory"));
    EXPECT_FALSE(faceVetoed(line));
    // An unknown named condition is still a reason.
    EXPECT_FALSE(parse("Mode$ Panharmonicon | ValidCard$ Dwarf.YouCtrl | Condition$ NotARealCondition")
                     .isSupported());
}
