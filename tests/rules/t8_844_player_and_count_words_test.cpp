/** @file t8_844_player_and_count_words_test.cpp
 *  @brief Player and count words (slice t8-844): `TriggeredActivator$SpellsCastThisTurn` (Rug of Smothering).
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>
#include <memory>

namespace
{

std::string reasonsOf(const QString &body)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Test Rug\nManaCost:3 B\nTypes:Creature Test\nPT:1/3\n") + body);
    std::string out;
    for (const auto &face : script.faces) {
        const auto support = rules::checkSupport(face);
        out += support.vetoReasons.join(QLatin1Char(';')).toStdString();
        for (const auto &a : support.abilities) {
            out += a.reasons.join(QLatin1Char(';')).toStdString();
        }
    }
    return out;
}

const QString kRug = QStringLiteral(
    "T:Mode$ SpellCast | ValidActivatingPlayer$ Player | TriggerZones$ Battlefield | Execute$ TrigLoseLife | "
    "TriggerDescription$ x\n"
    "SVar:TrigLoseLife:DB$ LoseLife | Defined$ TriggeredActivator | LifeAmount$ X\n"
    "SVar:X:TriggeredActivator$SpellsCastThisTurn\n");

rules::BoardView boardWithCasts(int activator, const QList<int> &casters)
{
    rules::BoardView board;
    board.viewerId = 0;
    auto history = std::make_shared<rules::TurnHistory>();
    for (int caster : casters) {
        rules::TurnCast entry;
        entry.casterId = caster;
        history->casts.append(entry);
    }
    board.turnHistory = history;
    rules::BoardView::TriggeredPlayerView view;
    view.id = activator;
    board.triggeredActivator = view;
    return board;
}

TEST(PlayerAndCountWords844, TriggeredActivatorSpellsCastParses)
{
    EXPECT_EQ(reasonsOf(kRug), "");
}

TEST(PlayerAndCountWords844, TriggeredActivatorSpellsCastReadsTheActivatorsCasts)
{
    const rules::CountExpr expr = rules::CountExpr::parse(QStringLiteral("TriggeredActivator$SpellsCastThisTurn"), {});
    ASSERT_TRUE(expr.isSupported());
    EXPECT_EQ(expr.evaluate(boardWithCasts(1, {1, 0, 1, 1})), 3);
    EXPECT_EQ(expr.evaluate(boardWithCasts(0, {1, 0, 1, 1})), 1);
}

TEST(PlayerAndCountWords844, TriggeredPlayerStillRefusesTheCastCount)
{
    const rules::CountExpr expr = rules::CountExpr::parse(QStringLiteral("TriggeredPlayer$SpellsCastThisTurn"), {});
    EXPECT_FALSE(expr.isSupported());
}

TEST(PlayerAndCountWords844, YouPayLifeInsteadKeywordIsAcceptedByHand)
{
    EXPECT_EQ(reasonsOf("S:Mode$ Continuous | Affected$ You | AddKeyword$ PayLifeInsteadOf:B | Description$ x\n"), "");
}

TEST(PlayerAndCountWords844, PayLifeInsteadOnOtherSubjectsStaysRefused)
{
    EXPECT_NE(reasonsOf("S:Mode$ Continuous | Affected$ Player | AddKeyword$ PayLifeInsteadOf:B | Description$ x\n"),
              "");
    EXPECT_NE(reasonsOf("S:Mode$ Continuous | Affected$ You | AddKeyword$ PayLifeInsteadOf: | Description$ x\n"), "");
    EXPECT_NE(
        reasonsOf("S:Mode$ Continuous | Affected$ You | AddKeyword$ PayLifeInsteadOf:B & Banding | Description$ x\n"),
        "");
    EXPECT_NE(
        reasonsOf("S:Mode$ Continuous | Affected$ You | AddKeyword$ PayLifeInsteadOf:B & Bogus | Description$ x\n"),
        "");
}

TEST(PlayerAndCountWords844, PayLifeInsteadKeepsItsHostZoneAndGateChecks)
{
    EXPECT_NE(reasonsOf("S:Mode$ Continuous | Affected$ You | EffectZone$ Graveyard | AddKeyword$ PayLifeInsteadOf:B | "
                        "Description$ x\n"),
              "");
    EXPECT_NE(reasonsOf("S:Mode$ Continuous | Affected$ You | CheckSVar$ Missing | SVarCompare$ EQ0 | "
                        "AddKeyword$ PayLifeInsteadOf:B | Description$ x\n"),
              "");
}

TEST(PlayerAndCountWords844, MindlockOrbPlayersCantSearchLibrariesIsAutomated)
{
    EXPECT_EQ(reasonsOf("S:Mode$ Continuous | Affected$ Player | AddKeyword$ CantSearchLibrary | Description$ x\n"),
              "");
}

TEST(PlayerAndCountWords844, TargetPlayerLosesAllRadCountersIsAutomated)
{
    EXPECT_EQ(reasonsOf("A:AB$ Charm | Cost$ 1 T | Choices$ DBDraw,DBRad\n"
                        "SVar:DBDraw:DB$ Draw | SpellDescription$ x\n"
                        "SVar:DBRad:DB$ RemoveCounter | ValidTgts$ Player | CounterType$ RAD | CounterNum$ All | "
                        "SpellDescription$ x\n"),
              "");
}

TEST(PlayerAndCountWords844, EachDamageToAPlayerOrPlaneswalkerIsAutomated)
{
    EXPECT_EQ(reasonsOf("A:AB$ EachDamage | Cost$ SubCounter<4/LOYALTY> | Planeswalker$ True | ValidCards$ "
                        "Dragon.Creature+YouCtrl | NumDmg$ Count$CardPower | ValidTgts$ Player,Planeswalker | "
                        "SpellDescription$ x\n"),
              "");
}

} // namespace
