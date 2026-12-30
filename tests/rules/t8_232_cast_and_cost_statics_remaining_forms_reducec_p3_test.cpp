/** @file t8_232_cast_and_cost_statics_remaining_forms_reducec_p3_test.cpp
 *  @brief Cast and cost statics, remaining forms (part 3): ReduceCost amounts. Lines are `S:` values in Forge's
 *         script syntax; the cards themselves are not copied.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/turn_history.h>
#include <memory>

using namespace rules;

namespace
{
QStringList coverageReasons(const char *line, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.svars = svars;
    return checkStaticLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
}
CostModifier mod(const char *line, const QMap<QString, QString> &svars = {})
{
    return CostModifier::parse(ScriptAbility::parse(QString::fromLatin1(line)), svars);
}
const char *kSelf = "Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All";
} // namespace

TEST(CostAmountP3, EnergyRemovedThisTurn)
{
    const char *line = "Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ Count$CountersRemovedThisTurn "
                       "ENERGY You | EffectZone$ All";
    EXPECT_TRUE(coverageReasons(line).isEmpty()) << coverageReasons(line).join(",").toStdString();
    EXPECT_TRUE(mod(line).isSupported());
}

TEST(CostAmountP3, LandsOpponentsControlThatMakeColorless)
{
    const QMap<QString, QString> sv{{"X", "Count$Valid Land.OppCtrl+canProduceManaColor Colorless"}};
    EXPECT_TRUE(coverageReasons(kSelf, sv).isEmpty()) << coverageReasons(kSelf, sv).join(",").toStdString();
    EXPECT_TRUE(mod(kSelf, sv).isSupported());
}

TEST(CostAmountP3, OwnLibraryCount)
{
    const QMap<QString, QString> sv{{"X", "Count$ValidLibrary Dragon.YouOwn"}};
    EXPECT_TRUE(coverageReasons(kSelf, sv).isEmpty()) << coverageReasons(kSelf, sv).join(",").toStdString();
    const CostModifier m = mod(kSelf, sv);
    ASSERT_TRUE(m.isSupported());
    EXPECT_EQ(m.tally, CostModifier::Tally::Zones);
    EXPECT_EQ(m.tallyZones, QStringList{"Library"});
}

// A library nobody may look at (an opponent's) stays refused.
TEST(CostAmountP3, OpponentLibraryStaysManual)
{
    const QMap<QString, QString> sv{{"X", "Count$ValidLibrary Dragon.OppOwn"}};
    EXPECT_FALSE(mod(kSelf, sv).isSupported());
    const QMap<QString, QString> any{{"X", "Count$ValidLibrary Dragon"}};
    EXPECT_FALSE(mod(kSelf, any).isSupported());
}

TEST(CostAmountP3, NonCombatDamageToOpponents)
{
    const QMap<QString, QString> sv{{"X", "PlayerCountRegisteredOpponents$NonCombatDamageDealtThisTurn"}};
    EXPECT_TRUE(coverageReasons(kSelf, sv).isEmpty()) << coverageReasons(kSelf, sv).join(",").toStdString();
    const CostModifier m = mod(kSelf, sv);
    ASSERT_TRUE(m.isSupported());
    ASSERT_TRUE(m.counted);
    auto history = std::make_shared<TurnHistory>();
    history->damageTaken.insert(2, 5);
    history->combatDamageTaken.insert(2, 3); // 2 of it was noncombat
    history->damageTaken.insert(3, 4);       // all noncombat
    history->damageTaken.insert(1, 9);       // your own: not counted
    BoardView board;
    board.turnHistory = history;
    board.viewerId = 1;
    board.opponentIds = {2, 3};
    EXPECT_EQ(m.count.evaluate(board), std::optional<int>(6));

    // An opponent who conceded earlier this turn is no longer in opponentIds, but was still dealt the damage.
    history->damageTaken.insert(4, 7);
    EXPECT_EQ(m.count.evaluate(board), std::optional<int>(13));
}

// Counted from the spell's own chosen targets that match the selector; the server leaves the price to the payer while
// no target is chosen.
TEST(CostAmountP3, FilteredTargetsOfTheSpellAreRead)
{
    const char *line = "Mode$ ReduceCost | ValidCard$ Instant.YouCtrl,Sorcery.YouCtrl | Relative$ True | Type$ Spell | "
                       "Amount$ ReduceCost | EffectZone$ All";
    const QMap<QString, QString> sv{{"ReduceCost", "TargetedObjectsDistinct$Valid Creature.inZoneBattlefield"}};
    EXPECT_TRUE(coverageReasons(line, sv).isEmpty()) << coverageReasons(line, sv).join(",").toStdString();
    const CostModifier m = mod(line, sv);
    ASSERT_TRUE(m.isSupported());
    EXPECT_EQ(m.tally, CostModifier::Tally::TargetedObjectsDistinct);
    EXPECT_TRUE(m.tallyFiltered);
}

TEST(CostAmountP3, SacrificedPermanentTypes)
{
    const char *line = "Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ SacrificedPermanentsTypes | "
                       "EffectZone$ All";
    const QMap<QString, QString> sv{
        {"SacrificedPermanentsTypes", "PlayerCountPropertyYou$SacrificedPermanentTypesThisTurn"}};
    EXPECT_TRUE(coverageReasons(line, sv).isEmpty()) << coverageReasons(line, sv).join(",").toStdString();
    const CostModifier m = mod(line, sv);
    ASSERT_TRUE(m.isSupported());
    ASSERT_TRUE(m.counted);

    auto history = std::make_shared<TurnHistory>();
    BoardView board;
    board.turnHistory = history;
    board.viewerId = 1;
    EXPECT_EQ(m.count.evaluate(board), std::optional<int>(0));

    auto sac = [&](int player, const QStringList &types) {
        TurnSacrifice s;
        s.playerId = player;
        s.ownerId = player;
        s.facts.typesKnown = true;
        s.facts.types = types;
        history->sacrifices.append(s);
    };
    sac(1, {"Artifact", "Creature", "Golem"});
    sac(1, {"Creature", "Elf"}); // creature again: counted once
    sac(2, {"Land"});            // not yours
    EXPECT_EQ(m.count.evaluate(board), std::optional<int>(2));
    sac(1, {"Land"});
    EXPECT_EQ(m.count.evaluate(board), std::optional<int>(3));

    // A sacrifice whose types are hidden can't be tallied: no price rather than a wrong one.
    TurnSacrifice hidden;
    hidden.playerId = 1;
    history->sacrifices.append(hidden);
    EXPECT_FALSE(m.count.evaluate(board).has_value());
}

// Not yours to read: only your own sacrifices have this tally.
TEST(CostAmountP3, OpponentSacrificedTypesStaysManual)
{
    const QMap<QString, QString> sv{{"X", "PlayerCountOpponents$SacrificedPermanentTypesThisTurn"}};
    EXPECT_FALSE(mod(kSelf, sv).isSupported());
}
