/** @file train_t8_267_effect_memory_remembered_and_imprinted_produc_p1_test.cpp
 *  @brief T8-267 (part 1): the Remembered value forms the support check reads. Scripts are made-up cards in Forge
 *         syntax.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

/// Every blocking reason of the first face of @p text, the way the coverage dump collects them.
QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

// ChangeZone ForgetChanged on a Defined$ pick: the move names its cards (ValidHand ...) and the cards it moved leave
// the remembered set afterwards.
TEST(T8_267MemorySupport, ChangeZoneForgetChangedOnADefinedPickIsRead)
{
    EXPECT_EQ(faceReasons(QStringLiteral(
                  "Name:Test Forget Pick\nManaCost:1\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Defined$ ValidHand Land.IsRemembered | Origin$ Hand | Destination$ Battlefield "
                  "| ForgetChanged$ True | SubAbility$ DBClean\n"
                  "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n")),
              QStringList{});
    // A value the server does not read changes nothing: the card stays manual.
    EXPECT_TRUE(faceReasons(QStringLiteral("Name:Test Forget Pick No\nManaCost:1\nTypes:Sorcery\n"
                                           "A:SP$ ChangeZone | Defined$ ValidHand Land.IsRemembered | Origin$ Hand "
                                           "| Destination$ Battlefield | ForgetChanged$ False | SubAbility$ DBClean\n"
                                           "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"))
                    .contains(QStringLiteral("param:ChangeZone.ForgetChanged")));
}

// Draw RememberDrawn then discard exactly the drawn cards (Mode$ Defined, DefinedCards$ Remembered) and check one of
// them with a condition: the drawn cards are known while the chain is planned, so the discard needs no new reader.
TEST(T8_267MemorySupport, DrawRememberedThenDiscardTheDrawnCards)
{
    EXPECT_EQ(faceReasons(QStringLiteral(
                  "Name:Test Drawn Seer\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
                  "A:AB$ Draw | Cost$ T | NumCards$ 1 | Reveal$ All | RememberDrawn$ True | SubAbility$ DBDiscard\n"
                  "SVar:DBDiscard:DB$ Discard | Mode$ Defined | Defined$ You | DefinedCards$ Remembered "
                  "| ConditionDefined$ Remembered | ConditionPresent$ Card.nonLand | ConditionCompare$ EQ1 "
                  "| SubAbility$ DBCleanup\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")),
              QStringList{});
    // A discard that names a number of cards on top of the set is not the plain "discard them" shape.
    EXPECT_TRUE(faceReasons(QStringLiteral(
                                "Name:Test Drawn Seer No\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
                                "A:AB$ Draw | Cost$ T | NumCards$ 1 | Reveal$ All | RememberDrawn$ True "
                                "| SubAbility$ DBDiscard\n"
                                "SVar:DBDiscard:DB$ Discard | Mode$ Defined | Defined$ You | DefinedCards$ Remembered "
                                "| NumCards$ 1 | SubAbility$ DBCleanup\n"
                                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"))
                    .contains(QStringLiteral("param:Draw.RememberDrawn")));
}
