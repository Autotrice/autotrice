/** @file t8_937_choose_direction_stored_on_source_test.cpp
 *  @brief A lone ChooseDirection kept on the source (Mystic Barrier) is accepted only for the face's own trigger: a
 *         granted `AddTrigger$` line runs on the recipient, whose face need not carry the static, so it stays refused.
 *  @ingroup Tests
 */

#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
QStringList reasonsOf(const QString &text)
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

TEST(T8937ChooseDirectionStoredOnSource, AGrantedLoneChoiceTriggerIsNotKeptForTheGrantorsStatic)
{
    const QString own = "Name:Test Own\nTypes:Enchantment\n"
                        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ T1\n"
                        "SVar:T1:DB$ ChooseDirection\n"
                        "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True\n";
    EXPECT_EQ(reasonsOf(own), QStringList{});
    const QString granted = "Name:Test Grantor\nTypes:Enchantment\n"
                            "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ TrigDir\n"
                            "SVar:TrigDir:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ T1\n"
                            "SVar:T1:DB$ ChooseDirection\n"
                            "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True\n";
    EXPECT_TRUE(reasonsOf(granted).contains("granted:choosedirection:unused"));
}

TEST(T8937ChooseDirectionStoredOnSource, TheRuntimeAndTheSupportCheckDecidePerTrigger)
{
    const QString text = "Name:Test Two Triggers\nTypes:Enchantment\n"
                         "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ T1\n"
                         "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                         "Execute$ T1\n"
                         "SVar:T1:DB$ ChooseDirection\n"
                         "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True\n";
    const rules::CardScript script = rules::CardScript::parse(text);
    ASSERT_FALSE(script.faces.isEmpty());
    const rules::CardFace &face = script.faces.first();
    EXPECT_TRUE(rules::offeredTriggerKeepsDirection(face, 0));
    EXPECT_FALSE(rules::offeredTriggerKeepsDirection(face, 1)); // the face has the static, this trigger cannot keep it
    EXPECT_FALSE(rules::offeredTriggerKeepsDirection(face, 2));
    EXPECT_FALSE(rules::offeredTriggerKeepsDirection(face, -1));
    // The support check agrees: only the dies trigger is refused.
    const rules::FaceSupport support = rules::checkSupport(face);
    ASSERT_EQ(support.abilities.size(), 2);
    EXPECT_FALSE(support.abilities[0].reasons.contains("choosedirection:unused"));
    EXPECT_TRUE(support.abilities[1].reasons.contains("choosedirection:unused"));
}
