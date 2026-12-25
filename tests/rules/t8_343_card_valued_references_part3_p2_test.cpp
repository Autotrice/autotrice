/** @file t8_343_card_valued_references_part3_p2_test.cpp
 *  @brief T8-343 card-valued references, smaller keys (part 3, p2): ChangeCombatants / ChangeTargets over a selector,
 *         Clone of the top library card, CopyPermanent over a targeted player's creatures.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QString cardReasons(const QString &text)
{
    const CardScript script = CardScript::parse(text);
    QStringList all;
    for (const CardFace &face : script.faces) {
        const FaceSupport support = checkSupport(face);
        all += support.vetoReasons;
        for (const AbilitySupport &a : support.abilities) {
            all += a.reasons;
        }
    }
    return all.join(QLatin1Char(','));
}

} // namespace

TEST(T8343P2, WindshaperPlanetar)
{
    EXPECT_EQ(
        cardReasons(QStringLiteral(
            "Name:Windshaper Planetar\nManaCost:4 W W\nTypes:Creature Angel\nPT:5/5\n"
            "T:Mode$ ChangesZone | Phase$ Declare Attackers | Origin$ Any | Destination$ Battlefield | ValidCard$ "
            "Card.Self | Execute$ TrigEachAttacker | TriggerDescription$ x\n"
            "SVar:TrigEachAttacker:DB$ ChangeCombatants | Defined$ Valid Creature.attacking | Optional$ True | "
            "Attacking$ True\n")),
        QString());
}

TEST(T8343P2, Boltbender)
{
    EXPECT_EQ(cardReasons(QStringLiteral(
                  "Name:Boltbender\nManaCost:2 R\nTypes:Creature Goblin\nPT:2/2\n"
                  "T:Mode$ TurnFaceUp | ValidCard$ Card.Self | Execute$ TrigChangeTgts | TriggerZones$ Battlefield | "
                  "OptionalDecider$ You | TriggerDescription$ x\n"
                  "SVar:TrigChangeTgts:DB$ ChangeTargets | Defined$ ValidStack SpellAbility | Optional$ True\n")),
              QString());
}

TEST(T8343P2, CloneOfTheTopLibraryCard)
{
    // Vesuvan Drifter's ConditionDefined$ TopOfLibrary gate is another reader's (defined:TopOfLibrary); the Clone's own
    // Defined$ TopOfLibrary is read now.
    const QString reasons = cardReasons(QStringLiteral(
        "Name:Vesuvan Drifter\nManaCost:3 U U\nTypes:Creature Shapeshifter\nPT:3/3\n"
        "T:Mode$ Phase | Phase$ BeginCombat | TriggerZones$ Battlefield | Execute$ TrigReveal | "
        "OptionalDecider$ You | TriggerDescription$ x\n"
        "SVar:TrigReveal:DB$ PeekAndReveal | NoPeek$ True | SubAbility$ DBClone\n"
        "SVar:DBClone:DB$ Clone | Defined$ TopOfLibrary | CloneTarget$ Self | Duration$ UntilEndOfTurn | "
        "AddKeywords$ Flying\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("Clone.TopOfLibrary"))) << qPrintable(reasons);
}

TEST(T8343P2, TopOfLibraryStaysManualForOtherApis)
{
    const QString reasons = cardReasons(QStringLiteral(
        "Name:X\nManaCost:1\nTypes:Sorcery\nA:SP$ Pump | Defined$ TopOfLibrary | NumAtt$ +1 | SpellDescription$ x\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("TopOfLibrary"))) << qPrintable(reasons);
}

TEST(T8343P2, CloneLegion)
{
    EXPECT_EQ(cardReasons(QStringLiteral("Name:Clone Legion\nManaCost:7 U U\nTypes:Sorcery\n"
                                         "A:SP$ CopyPermanent | ValidTgts$ Player | Defined$ Valid "
                                         "Creature.TargetedPlayerCtrl | SpellDescription$ x\n")),
              QString());
}
