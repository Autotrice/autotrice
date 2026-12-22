/** @file train_t8_031_effect_memory_small_single_effect_pieces_2_test.cpp
 *  @brief T8-031 (part 2): the small single-effect memory pieces the support check reads. Scripts are made-up
 *         cards in Forge syntax.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// The server test support refers to the shared RNG; this test runs no game, so it is null.
RNG_Abstract *rng = nullptr;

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

// Effect memory / Write: record for later. `SetChosenNumber$ X` is read by a cost static whose amount is a helper
// SVar (`Amount$ Num`, `Num:Count$ChosenNumber`): the support check follows the SVar and sees the reader.
TEST(T8_031MemorySupport, ChosenNumberReadByACostStaticThroughAnSVar)
{
    EXPECT_EQ(faceReasons(QStringLiteral(
                  "Name:Test Chosen Reducer\nManaCost:1 B R\nTypes:Legendary Creature Human Wizard\nPT:4/2\n"
                  "A:AB$ Effect | Cost$ T | StaticAbilities$ StaticReduce | SetChosenNumber$ X | SorcerySpeed$ True\n"
                  "SVar:StaticReduce:Mode$ ReduceCost | ValidCard$ Card.Black,Card.Red | Type$ Spell "
                  "| Activator$ You | Amount$ Num\n"
                  "SVar:X:Count$LifeYouLostThisTurn\n"
                  "SVar:Num:Count$ChosenNumber\n")),
              QStringList{});
    // A trigger reading the number stays manual: an offered trigger carries no chosen number.
    EXPECT_TRUE(faceReasons(QStringLiteral(
                                "Name:Test Chosen Trigger\nManaCost:1 R\nTypes:Sorcery\n"
                                "A:SP$ Effect | Duration$ Permanent | Triggers$ NextSpell | SetChosenNumber$ X\n"
                                "SVar:NextSpell:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You "
                                "| Execute$ TrigDamage | OneOff$ True\n"
                                "SVar:TrigDamage:DB$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ Y\n"
                                "SVar:X:Count$Valid Creature.YouCtrl$CardCounters.P1P1\n"
                                "SVar:Y:Count$ChosenNumber\n"))
                    .contains(QStringLiteral("param:Effect.SetChosenNumber.reader")));
    // A description that only mentions the number is not a reader.
    EXPECT_TRUE(faceReasons(QStringLiteral(
                                "Name:Test Chosen Talk\nManaCost:1 R\nTypes:Sorcery\n"
                                "A:SP$ Effect | Duration$ EndOfTurn | StaticAbilities$ Talk | SetChosenNumber$ 3\n"
                                "SVar:Talk:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Haste "
                                "| Description$ Chosen creatures get haste.\n"))
                    .contains(QStringLiteral("param:Effect.SetChosenNumber.reader")));
}

// Effect memory / Read: Remembered. A Play pool over the source's exiled-with cards, filtered with IsRemembered,
// casts what the source remembers in exile (Elite Arcanist). The source's stored memory answers IsRemembered.
TEST(T8_031MemorySupport, PlayExiledWithPoolFilteredByIsRemembered)
{
    EXPECT_EQ(faceReasons(QStringLiteral(
                  "Name:Test Exiled Caster\nManaCost:3 U\nTypes:Creature Human Wizard\nPT:1/1\n"
                  "A:AB$ Play | Cost$ X T | Valid$ Card.IsRemembered+ExiledWithSource | ValidSA$ Spell "
                  "| ValidZone$ Exile | Amount$ All | WithoutManaCost$ True | Optional$ True | CopyCard$ True\n"
                  "SVar:X:Remembered$CardManaCost\n")),
              QStringList{});
    // A pool naming a zone the handler does not cast from stays manual.
    EXPECT_TRUE(faceReasons(QStringLiteral(
                                "Name:Test Exiled Caster No\nManaCost:3 U\nTypes:Creature Human Wizard\nPT:1/1\n"
                                "A:AB$ Play | Cost$ X T | Valid$ Card.IsRemembered+ExiledWithSource | ValidSA$ Spell "
                                "| ValidZone$ Hand | Amount$ All | WithoutManaCost$ True\n"
                                "SVar:X:Remembered$CardManaCost\n"))
                    .contains(QStringLiteral("param:Play.nothing-remembered")));
}
