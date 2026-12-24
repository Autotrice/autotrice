/** @file t8_231_cast_and_cost_statics_remaining_forms_reducec_p2_test.cpp
 *  @brief `Activator$ Player.IsRemembered` on a Reduce/RaiseCost: read as the players the hosting effect remembers.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
CostModifier mod(const char *line)
{
    return CostModifier::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(T8_231CostActivator, ReduceCostForARememberedPlayerIsSupported)
{
    // Will Kenrith's effect static.
    const CostModifier m = mod("Mode$ ReduceCost | ValidCard$ Instant,Sorcery,Planeswalker | Type$ Spell | "
                               "Activator$ Player.IsRemembered | Amount$ 2");
    EXPECT_TRUE(m.isSupported());
    EXPECT_EQ(m.kind, CostModifier::Kind::Reduce);
    EXPECT_EQ(m.activator, CostModifier::Activator::Remembered);
    EXPECT_EQ(m.amount, 2);
}

TEST(T8_231CostActivator, RaiseCostForARememberedPlayerIsSupported)
{
    // Academy Loremaster's effect static.
    const CostModifier m =
        mod("Mode$ RaiseCost | ValidCard$ Card | Activator$ Player.IsRemembered | Type$ Spell | Amount$ 2");
    EXPECT_TRUE(m.isSupported());
    EXPECT_EQ(m.kind, CostModifier::Kind::Raise);
    EXPECT_EQ(m.activator, CostModifier::Activator::Remembered);
}

TEST(T8_231CostActivator, StaticReasonsNoLongerNameTheActivator)
{
    const ScriptAbility line = ScriptAbility::parse(QStringLiteral(
        "Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ Player.IsRemembered | Amount$ 2"));
    EXPECT_TRUE(CostModifier::staticReasons(line, {}).isEmpty());
}

TEST(T8_231CostActivator, OtherPlayerWordsStayManual)
{
    const CostModifier m =
        mod("Mode$ RaiseCost | ValidCard$ Card | Activator$ Player.EnchantedBy | Type$ Spell | Amount$ 1");
    EXPECT_EQ(m.activator, CostModifier::Activator::Other);
}

namespace
{
bool cardSupported(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    for (const auto &a : s.abilities) {
        if (!a.supported) {
            return false;
        }
    }
    return !s.abilities.isEmpty();
}
} // namespace

TEST(T8_231CostActivator, WillKenrithStyleTargetedDrawThenEffectIsSupported)
{
    // The Effect inherits its player target from the Draw: it has no ValidTgts of its own.
    EXPECT_TRUE(
        cardSupported("Name:Test Kenrith\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:1/3\n"
                      "A:AB$ Draw | Cost$ 1 U T | ValidTgts$ Player | NumCards$ 1 | SubAbility$ DBEffect | "
                      "SpellDescription$ Test.\n"
                      "SVar:DBEffect:DB$ Effect | StaticAbilities$ ReduceCost | RememberObjects$ Targeted | "
                      "Duration$ UntilEndOfTurn\n"
                      "SVar:ReduceCost:Mode$ ReduceCost | ValidCard$ Instant,Sorcery,Planeswalker | Type$ Spell | "
                      "Activator$ Player.IsRemembered | Amount$ 2\n"));
}

TEST(T8_231CostActivator, AcademyLoremasterStyleRaiseCostIsSupported)
{
    EXPECT_TRUE(cardSupported(
        "Name:Test Loremaster\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:1/3\n"
        "A:AB$ Draw | Cost$ 1 U T | ValidTgts$ Player | NumCards$ 1 | SubAbility$ DBEffect | "
        "SpellDescription$ Test.\n"
        "SVar:DBEffect:DB$ Effect | StaticAbilities$ RaiseCost | RememberObjects$ Targeted | "
        "Duration$ UntilEndOfTurn\n"
        "SVar:RaiseCost:Mode$ RaiseCost | ValidCard$ Card | Activator$ Player.IsRemembered | Type$ Spell | "
        "Amount$ 2\n"));
}

TEST(T8_231CostActivator, RememberedActivatorWithNothingRememberedStaysManual)
{
    EXPECT_FALSE(cardSupported(
        "Name:Test Nothing\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:1/3\n"
        "A:AB$ Draw | Cost$ 1 U T | ValidTgts$ Player | NumCards$ 1 | SubAbility$ DBEffect | "
        "SpellDescription$ Test.\n"
        "SVar:DBEffect:DB$ Effect | StaticAbilities$ ReduceCost | Duration$ UntilEndOfTurn\n"
        "SVar:ReduceCost:Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ Player.IsRemembered | "
        "Amount$ 2\n"));
}
