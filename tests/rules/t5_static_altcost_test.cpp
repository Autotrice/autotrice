/** @file t5_static_altcost_test.cpp
 *  @brief T5b: the AlternativeCost shapes the server reads: per-player history counts (the Trap cycle), tapXType
 *         picks and casts from a graveyard. Shapes that need another subsystem stay manual with their reason.
 *  @ingroup Tests
 */

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>
#include <memory>

using namespace rules;

namespace
{

AlternativeCostStatic alt(const QString &line, const QMap<QString, QString> &svars = {})
{
    return AlternativeCostStatic::parse(ScriptAbility::parse(line), svars);
}

/// An AlternativeCost line whose only gate is `CheckSVar$ <check>`, with the card's SVar under it.
AlternativeCostStatic trapAlt(const QString &check, const QString &svar)
{
    return alt(QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ 0 | CheckSVar$ ") +
                   check,
               {{check, svar}});
}

BoardView boardWithHistory(const std::shared_ptr<TurnHistory> &history)
{
    BoardView view;
    view.viewerId = 0;
    view.playerCount = 3;
    view.opponentCount = 2;
    view.opponentIds = {1, 2};
    view.registeredPlayerIds = {0, 1, 2};
    for (int id = 0; id < 3; ++id) {
        PlayerStats stats;
        stats.id = id;
        stats.you = id == 0;
        view.playerStats.append(stats);
    }
    view.turnHistory = history;
    return view;
}

std::optional<int> eval(const QString &text, const BoardView &view, const QMap<QString, QString> &svars = {})
{
    const CountExpr expr = CountExpr::parseAmount(text, svars);
    EXPECT_TRUE(expr.isSupported()) << text.toStdString() << ' ' << expr.unsupported.join(',').toStdString();
    return expr.evaluate(view);
}

TurnMove moveTo(const QString &zone, int controller, int owner, const QString &type)
{
    TurnMove move;
    move.to = zone;
    move.controllerId = controller;
    move.ownerId = owner;
    move.facts.typesKnown = true;
    move.facts.types = {type};
    move.facts.tokenKnown = true;
    return move;
}

} // namespace

TEST(T5StaticAltCost, TrapCycleConditionsReadOpponentHistory)
{
    // The six Trap alternative costs: each gate is a card SVar over one opponent's turn history.
    const QMap<QString, QString> traps = {
        {"OppCastThisTurn", "PlayerCountOpponents$ConditionGE3 SpellsCastThisTurn"},
        {"LandsEntered", "PlayerCountOpponents$ConditionGE2 ThisTurnEntered_Battlefield_Land.YouCtrl"},
        {"OppLifeGained", "PlayerCountOpponents$LifeGainedThisTurn"},
        {"CardsToGraveyard", "PlayerCountOpponents$ConditionGE3 ThisTurnEntered_Graveyard_Card.YouOwn+!token"},
        {"Y", "PlayerCountOpponents$HighestCardsDrawn"},
        {"CreaturesEntered", "PlayerCountOpponents$ConditionGE2 ThisTurnEntered_Battlefield_Creature.YouCtrl"},
    };
    for (auto it = traps.cbegin(); it != traps.cend(); ++it) {
        const AlternativeCostStatic parsed = trapAlt(it.key(), it.value());
        EXPECT_TRUE(parsed.isSupported())
            << it.value().toStdString() << ": " << parsed.reasons.join(", ").toStdString();
    }
}

TEST(T5StaticAltCost, TrapCountsReadTurnHistory)
{
    auto history = std::make_shared<TurnHistory>();
    history->lifeGained = {{1, 3}, {2, 0}};
    history->drawn = {{1, 2}, {2, 5}};
    for (int i = 0; i < 3; ++i) {
        TurnCast cast;
        cast.casterId = 1;
        history->casts.append(cast);
    }
    TurnCast mine;
    mine.casterId = 0;
    history->casts.append(mine);
    history->moves.append(moveTo(QStringLiteral("table"), 1, 1, QStringLiteral("Land")));
    history->moves.append(moveTo(QStringLiteral("table"), 1, 1, QStringLiteral("Land")));
    history->moves.append(moveTo(QStringLiteral("table"), 2, 2, QStringLiteral("Creature")));
    history->moves.append(moveTo(QStringLiteral("table"), 2, 2, QStringLiteral("Creature")));
    history->moves.append(moveTo(QStringLiteral("grave"), 1, 1, QStringLiteral("Instant")));
    history->moves.append(moveTo(QStringLiteral("grave"), 1, 1, QStringLiteral("Instant")));
    history->moves.append(moveTo(QStringLiteral("grave"), 1, 1, QStringLiteral("Instant")));
    history->moves.append(moveTo(QStringLiteral("grave"), 1, 2, QStringLiteral("Instant"))); // not opponent 1's
    const BoardView view = boardWithHistory(history);

    EXPECT_EQ(eval(QStringLiteral("PlayerCountOpponents$LifeGainedThisTurn"), view), 3);
    EXPECT_EQ(eval(QStringLiteral("PlayerCountOpponents$HighestCardsDrawn"), view), 5);
    EXPECT_EQ(eval(QStringLiteral("PlayerCountOpponents$ConditionGE3 SpellsCastThisTurn"), view), 1);
    EXPECT_EQ(eval(QStringLiteral("PlayerCountOpponents$ConditionGE2 ThisTurnEntered_Battlefield_Land.YouCtrl"), view),
              1);
    EXPECT_EQ(
        eval(QStringLiteral("PlayerCountOpponents$ConditionGE2 ThisTurnEntered_Battlefield_Creature.YouCtrl"), view),
        1);
    EXPECT_EQ(
        eval(QStringLiteral("PlayerCountOpponents$ConditionGE3 ThisTurnEntered_Graveyard_Card.YouOwn+!token"), view),
        1);
    // Without the history the counts stay unknown rather than answering zero.
    const BoardView bare = boardWithHistory(nullptr);
    EXPECT_FALSE(eval(QStringLiteral("PlayerCountOpponents$LifeGainedThisTurn"), bare).has_value());
    EXPECT_FALSE(eval(QStringLiteral("PlayerCountOpponents$HighestCardsDrawn"), bare).has_value());
}

TEST(T5StaticAltCost, TapXTypePicksStaySupported)
{
    const AlternativeCostStatic parsed = alt(
        QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ tapXType<3/Creature>"));
    ASSERT_TRUE(parsed.isSupported()) << parsed.reasons.join(", ").toStdString();
    ASSERT_EQ(parsed.picks.size(), 1);
    EXPECT_EQ(parsed.picks[0].kind, AltCostPick::Tap);
    EXPECT_EQ(parsed.picks[0].count, 3);
}

TEST(T5StaticAltCost, GraveyardCastShapeIsRead)
{
    const AlternativeCostStatic parsed =
        alt(QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ Graveyard | Cost$ 3 R "
                           "ExileFromGrave<4/Card.Other/other cards>"));
    ASSERT_TRUE(parsed.isSupported()) << parsed.reasons.join(", ").toStdString();
    EXPECT_EQ(parsed.effectZone, QStringLiteral("Graveyard"));
    ASSERT_EQ(parsed.picks.size(), 1);
    EXPECT_EQ(parsed.picks[0].kind, AltCostPick::ExileFromGrave);
    EXPECT_EQ(parsed.picks[0].count, 4);
}

TEST(T5StaticAltCost, ShapesNeedingAnotherSeamStayManual)
{
    // Security Rhox: "spend only mana produced by Treasures" is a mana-source restriction, not a cost shape.
    const AlternativeCostStatic rhox = alt(
        QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ R G | ManaRestriction$ "
                       "Treasure"));
    EXPECT_FALSE(rhox.isSupported());
    EXPECT_TRUE(rhox.reasons.contains(QStringLiteral("param:ManaRestriction")))
        << rhox.reasons.join(", ").toStdString();
}

TEST(T5StaticAltCost, RealTrapScriptsReadTheirAltCost)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *file : {"l/lavaball_trap.txt", "m/mindbreak_trap.txt", "n/needlebite_trap.txt",
                             "r/ravenous_trap.txt", "r/runeflare_trap.txt", "w/whiplash_trap.txt"}) {
        QFile f(folder + QLatin1Char('/') + QLatin1String(file));
        ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << file;
        const CardScript script = CardScript::parse(QString::fromUtf8(f.readAll()));
        const QList<AlternativeCostStatic> alts = AlternativeCostStatic::forSpell(script.faces.value(0));
        ASSERT_EQ(alts.size(), 1) << file;
        EXPECT_TRUE(alts[0].isSupported()) << file << ": " << alts[0].reasons.join(", ").toStdString();
    }
}

// #2718 / T8-641: forSpell is the card's own costs; a battlefield permanent's cost for other spells is read at payment
// (server_mana grantedAltCostsFor), so it is supported, and one from another source zone stays manual.
TEST(T5StaticAltCost, CostsGrantedToOtherSpellsAreReadAtPaymentFromTheBattlefieldOnly)
{
    const auto faceWith = [](const QString &line) {
        return CardScript::parse(QStringLiteral("Name:Test\nManaCost:5 U\nTypes:Enchantment\nS:") + line).faces.first();
    };
    for (const char *line : {
             "Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Creature.Zombie | ValidPlayer$ You | Cost$ 0",
             "Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Rune | ValidPlayer$ You | Cost$ 1",
             "Mode$ AlternativeCost | ValidSA$ Spell | ValidPlayer$ You | Cost$ W U B R G",
             "Mode$ AlternativeCost | ValidSA$ Spell.Samurai | ValidPlayer$ You | Cost$ 2",
         }) {
        const CardFace face = faceWith(QString::fromLatin1(line));
        EXPECT_FALSE(checkSupport(face).vetoReasons.contains(QStringLiteral("static:AlternativeCost:other-spells")))
            << line << ": " << checkSupport(face).vetoReasons.join(',').toStdString();
        EXPECT_TRUE(AlternativeCostStatic::forSpell(face).isEmpty()) << line;
    }
    const CardFace commandFace = faceWith(QStringLiteral(
        "Mode$ AlternativeCost | ValidSA$ Spell | ValidPlayer$ You | Cost$ W U B R G | EffectZone$ Command"));
    EXPECT_TRUE(checkSupport(commandFace).vetoReasons.contains(QStringLiteral("static:AlternativeCost:other-spells")));
    for (const char *line : {
             "Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Self | ValidPlayer$ You | EffectZone$ All | "
             "Cost$ 0",
             "Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ 0",
         }) {
        const CardFace face = faceWith(QString::fromLatin1(line));
        EXPECT_TRUE(checkSupport(face).vetoReasons.isEmpty())
            << line << ": " << checkSupport(face).vetoReasons.join(',').toStdString();
        EXPECT_EQ(AlternativeCostStatic::forSpell(face).size(), 1) << line;
    }
}
