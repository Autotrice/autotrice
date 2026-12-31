/** @file t8_231_cast_and_cost_statics_remaining_forms_reducec_p2_test.cpp
 *  @brief `Activator$ Player.IsRemembered` on a Reduce/RaiseCost: read as the players the hosting effect remembers.
 *  @ingroup Tests
 */

#include <QDebug>
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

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
        mod("Mode$ RaiseCost | ValidCard$ Card | Activator$ Player.Chosen | Type$ Spell | Amount$ 1");
    EXPECT_EQ(m.activator, CostModifier::Activator::Other);
    // The player the Aura enchants is read since #3454.
    EXPECT_EQ(
        mod("Mode$ RaiseCost | ValidCard$ Card | Activator$ Player.EnchantedBy | Type$ Spell | Amount$ 1").activator,
        CostModifier::Activator::EnchantedBy);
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

namespace
{
QStringList reasonsOf(const char *line, const QMap<QString, QString> &svars = {})
{
    return CostModifier::staticReasons(ScriptAbility::parse(QString::fromLatin1(line)), svars);
}
} // namespace

TEST(T8_231MayPlaySource, RememberedCardCastThroughItsPermissionIsRead)
{
    // Zero, Incorporeal Sensate / Soul Partition / Lightstall Inquisitor.
    const char *line = "Mode$ RaiseCost | ValidCard$ Card.IsRemembered+CastSa Spell.MayPlaySource | "
                       "AffectedZone$ Exile | Type$ Spell | Amount$ 2";
    EXPECT_TRUE(reasonsOf(line).isEmpty());
    const CostModifier m = mod(line);
    EXPECT_TRUE(m.isSupported());
    EXPECT_EQ(m.kind, CostModifier::Kind::Raise);
    EXPECT_EQ(m.validSpell, QStringLiteral("Spell.MayPlaySource"));
    EXPECT_EQ(m.validCardText, QStringLiteral("Card.IsRemembered"));
    EXPECT_EQ(m.amount, 2);
}

TEST(T8_231MayPlaySource, OpponentOnlyFormKeepsItsActivator)
{
    const CostModifier m = mod("Mode$ RaiseCost | ValidCard$ Card.IsRemembered+CastSa Spell.MayPlaySource | "
                               "AffectedZone$ Exile | Type$ Spell | Amount$ 2 | Activator$ Opponent");
    EXPECT_TRUE(m.isSupported());
    EXPECT_EQ(m.activator, CostModifier::Activator::Opponent);
}

TEST(T8_231MayPlaySource, AMixedListStaysManual)
{
    EXPECT_FALSE(reasonsOf("Mode$ RaiseCost | ValidCard$ Card.IsRemembered+CastSa Spell.MayPlaySource,Land | "
                           "Type$ Spell | Amount$ 2")
                     .isEmpty());
}

TEST(T8_231SharedTypes, CemeteryProwlerAmountIsATallyTheServerTakes)
{
    const QMap<QString, QString> svars{{"AffectedX", "Count$TypesSharedWith ValidExile Card.ExiledWithSource"}};
    const char *line = "Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Amount$ AffectedX | Activator$ You";
    EXPECT_TRUE(reasonsOf(line, svars).isEmpty());
    const CostModifier m = CostModifier::parse(ScriptAbility::parse(QString::fromLatin1(line)), svars);
    EXPECT_TRUE(m.isSupported());
    EXPECT_EQ(m.kind, CostModifier::Kind::Reduce);
    EXPECT_EQ(m.tally, CostModifier::Tally::SharedTypesExiled);
    EXPECT_EQ(m.activator, CostModifier::Activator::You);
}

TEST(T8_231SharedTypes, OtherTypesSharedFormsStayManual)
{
    const QMap<QString, QString> svars{{"AffectedX", "Count$TypesSharedWith ValidExile Card.YouOwn"}};
    EXPECT_FALSE(
        reasonsOf("Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Amount$ AffectedX | Activator$ You", svars)
            .isEmpty());
}

TEST(T8_231StillManual, ChosenColoursAndTargetCompareAreRefused)
{
    const QMap<QString, QString> col{{"Col", "Count$HasNumChosenColors.OriginalHost"}};
    EXPECT_FALSE(reasonsOf("Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ Col | "
                           "Relative$ True",
                           col)
                     .isEmpty());
    const QMap<QString, QString> tgt{{"CostReduction", "Count$Compare CheckTgt GE1.7.0"}};
    EXPECT_FALSE(reasonsOf("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ CostReduction | "
                           "Relative$ True | EffectZone$ All",
                           tgt)
                     .isEmpty());
}
