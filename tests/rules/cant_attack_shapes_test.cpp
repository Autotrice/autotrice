/** @file cant_attack_shapes_test.cpp
 *  @brief Parsing of the CantAttack / CantBlock shapes CombatRestriction reads beside ValidSelector (W12-CANTATTACK).
 *  @ingroup Tests
 */
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>

using namespace rules;

namespace
{
CombatRestriction parse(const char *line)
{
    return CombatRestriction::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}
} // namespace

TEST(CantAttackShapes, SupportedShapes)
{
    for (const char *line :
         {"Mode$ CantAttack | ValidCard$ Creature.YouCtrl+nonArtifact+!namedAkron Legionnaire",
          "Mode$ CantAttack,CantBlock | ValidCard$ Creature.namedRock Lobster",
          "Mode$ CantAttack | ValidCard$ Creature.Inkling | Target$ You,Planeswalker.YouCtrl",
          "Mode$ CantAttack | ValidCard$ Creature.nonEye+YouCtrl",
          "Mode$ CantAttack | ValidCard$ Creature.withoutFlying+!hasKeywordLandwalk:Island",
          "Mode$ CantAttack | ValidCard$ Creature.EnchantedBy Aura.YouCtrl | Target$ You",
          "Mode$ CantAttack | ValidCard$ Creature.powerGTX",
          "Mode$ CantAttack | ValidCard$ Creature.powerLE2 | Condition$ Monarch | Target$ You",
          "Mode$ CantAttack | ValidCard$ Card.Self | Target$ Player.attackedBySourceThisTurn",
          "Mode$ CantAttack,CantBlock | ValidCard$ Card.Self | IsPresent$ Card.YouOwn | PresentZone$ Hand | "
          "PresentCompare$ LE6",
          "Mode$ CantAttack,CantBlock | ValidCard$ Card.Self | IsPresent$ Card | PresentZone$ Exile | "
          "PresentCompare$ LT7",
          "Mode$ CantAttack | ValidCard$ Card.Self | UnlessDefender$ controlsEnchantment,Permanent.enchanted",
          "Mode$ CantAttack | ValidCard$ Card.Self | UnlessDefender$ HasCardsInGraveyard_Card_GE7",
          "Mode$ CantAttack | ValidCard$ Creature.namedA,Creature.Self"}) { // named is read (SELECTOR-COMPARE)
        const CombatRestriction restriction = parse(line);
        EXPECT_TRUE(restriction.isSupported()) << line << ": " << restriction.reasons.join(';').toStdString();
    }
}

TEST(CantAttackShapes, UntrackedShapesStayManual)
{
    // Creature.attackedLastTurn is read now (the combat record); the ExtraTurn condition is not.
    EXPECT_TRUE(parse("Mode$ CantAttack | ValidCard$ Creature.attackedLastTurn").isSupported());
    for (const char *line : {"Mode$ CantAttack | ValidCard$ Card.Self | Condition$ SolidTurn"}) {
        EXPECT_FALSE(parse(line).isSupported()) << line;
    }
}

TEST(CantAttackShapes, HandSizeXOnlyForAttackAndBlockRestrictions)
{
    const QMap<QString, QString> svars = {{"X", "Count$ValidHand Card.YouOwn"}};
    EXPECT_TRUE(parse("Mode$ CantAttack | ValidCard$ Creature.powerGTX").unreadableX(svars).isEmpty());
    EXPECT_FALSE(parse("Mode$ CantBlockBy | ValidAttacker$ Creature | ValidBlocker$ Creature.powerGTX")
                     .unreadableX(svars)
                     .isEmpty());
}
