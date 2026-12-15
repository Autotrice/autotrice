// Combat statics: CantAttack, CantBlock, CantBlockBy, MustAttack, AttackRestrict forms the parser reads.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CombatRestriction parse(const char *line)
{
    return CombatRestriction::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}

/// The static line as a face's S: line, run through the real support check.
bool faceSupported(const char *line)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nS:") + QString::fromUtf8(line) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return !s.vetoedByStatic;
}
} // namespace

TEST(CombatStaticFormsSpecTest, PowerAndKeywordSelectorsAreRead)
{
    for (const char *line :
         {"Mode$ CantAttack | ValidCard$ Creature.powerGE4", "Mode$ CantAttack | ValidCard$ Creature.withFlying",
          "Mode$ CantAttack | ValidCard$ Creature.YouCtrl+withoutFlying | Target$ You",
          "Mode$ CantBlock | ValidCard$ Creature.powerLE2",
          "Mode$ CantBlock | ValidCard$ Creature.withoutFlying+OppCtrl",
          "Mode$ CantBlock | ValidCard$ Creature.hasKeywordReach",
          "Mode$ CantBlockBy | ValidAttacker$ Creature.powerGE3 | ValidBlocker$ Creature.Self",
          "Mode$ CantBlockBy | ValidAttacker$ Creature.Self | ValidBlocker$ Creature.withFlying",
          "Mode$ MustAttack | ValidCreature$ Creature.powerGE3"}) {
        const CombatRestriction r = parse(line);
        EXPECT_TRUE(r.isSupported()) << line << ": " << r.reasons.join(';').toStdString();
    }
}

TEST(CombatStaticFormsSpecTest, ConditionFormsAreRead)
{
    for (const char *line : {"Mode$ CantBlock | ValidCard$ Card.Self | Condition$ Threshold",
                             "Mode$ CantAttack | ValidCard$ Card.Self | Condition$ Delirium",
                             "Mode$ CantAttack | ValidCard$ Card.Self | Condition$ Hellbent",
                             "Mode$ CantAttack | ValidCard$ Card.Self | Condition$ NotPlayerTurn",
                             "Mode$ MustAttack | ValidCreature$ Creature.Self | Condition$ Threshold",
                             "Mode$ MustAttack | ValidCreature$ Creature.Self | IsPresent$ Creature.OppCtrl",
                             "Mode$ CantAttack,CantBlock | ValidCard$ Card.Self | IsPresent$ Card.YouOwn | "
                             "PresentZone$ Hand | PresentCompare$ LE6"}) {
        const CombatRestriction r = parse(line);
        EXPECT_TRUE(r.isSupported()) << line << ": " << r.reasons.join(';').toStdString();
    }
}

TEST(CombatStaticFormsSpecTest, UnlessDefenderFormsAreRead)
{
    for (const char *line : {"Mode$ CantAttack | ValidCard$ Card.Self | UnlessDefender$ controlsForest",
                             "Mode$ CantAttack | ValidCard$ Card.Self | UnlessDefender$ controlsCreature.withFlying",
                             "Mode$ CantAttack | ValidCard$ Card.Self | UnlessDefender$ "
                             "!controlsCreature.untapped+powerGE3",
                             "Mode$ CantAttack | ValidCard$ Card.Self | UnlessDefender$ isMonarch"}) {
        const CombatRestriction r = parse(line);
        EXPECT_TRUE(r.isSupported()) << line << ": " << r.reasons.join(';').toStdString();
    }
}

TEST(CombatStaticFormsSpecTest, AttackOnlyAloneAndLimitFormsAreSupportedFaces)
{
    // "No more than N creatures can attack [you]" is the attack-restriction form; Forge has no per-creature
    // attack-alone mode.
    EXPECT_TRUE(faceSupported("Mode$ AttackRestrict | MaxAttackers$ 1"));
    EXPECT_TRUE(faceSupported("Mode$ AttackRestrict | MaxAttackers$ 2 | ValidDefender$ You"));
    EXPECT_TRUE(faceSupported("Mode$ CantAttack | ValidCard$ Creature.powerGE4"));
}

TEST(CombatStaticFormsSpecTest, UntrackedFormsStayManual)
{
    for (const char *line : {"Mode$ CantAttack | ValidCard$ Creature.attackedLastTurn",
                             "Mode$ CantAttack | ValidCard$ Card.Self | Condition$ ExtraTurn",
                             "Mode$ CantAttack | ValidCard$ Creature.ControlledBy You.castSpellThisTurn",
                             "Mode$ CantAttack | ValidCard$ Card.Self | Target$ Player.CardOwner",
                             "Mode$ CantAttack | ValidCard$ Card.Self | MinAttackers$ 2",
                             "Mode$ CantAttack | ValidCard$ Card.Self | UnlessAnother$ True",
                             "Mode$ MustAttack | ValidCreature$ Creature.Self | MustAttack$ Defined",
                             "Mode$ PlayerMustAttack | ValidPlayer$ Opponent"}) {
        EXPECT_FALSE(parse(line).isSupported()) << line;
        EXPECT_FALSE(faceSupported(line)) << line;
    }
}
