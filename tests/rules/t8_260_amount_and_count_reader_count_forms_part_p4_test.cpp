// Count forms (part 4): the targeted spell's mana value, the target's targets, remembered players' controllers.
// Scripts are trimmed copies of the cards this slice measures.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *script)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(script)).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out << a.reasons;
    }
    return out;
}

const char *kBane = "Name:Bane\nManaCost:1 U U\nTypes:Instant\n"
                    "A:SP$ Counter | TargetType$ Spell | TgtPrompt$ Select target spell | ValidTgts$ Card | "
                    "SubAbility$ DBScry\n"
                    "SVar:DBScry:DB$ Scry | ScryNum$ 2 | ConditionCheckSVar$ X | SubAbility$ DBDraw\n"
                    "SVar:DBDraw:DB$ Draw | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1\n"
                    "SVar:X:Count$Compare CheckTgt GE1.1.0\n"
                    "SVar:CheckTgt:TargetedByTarget$Valid Card.IsCommander+YouCtrl+inZoneBattlefield\n";
const char *kFaerie = "Name:Faerie\nManaCost:2 U U\nTypes:Sorcery\n"
                      "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Hand | "
                      "RememberLKI$ True | SubAbility$ DBToken\n"
                      "SVar:DBToken:DB$ Token | TokenAmount$ Y | TokenScript$ u_1_1_faerie_flying_blockflying | "
                      "TokenOwner$ You | SubAbility$ DBCleanup\n"
                      "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                      "SVar:Y:SVar$X/Times.2\n"
                      "SVar:X:PlayerCountRememberedController$HasPropertyOpponent\n";
const char *kReject = "Name:Reject\nManaCost:1 U\nTypes:Instant\n"
                      "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | SubAbility$ DBProliferate\n"
                      "SVar:DBProliferate:DB$ Proliferate | ConditionCheckSVar$ X | ConditionSVarCompare$ LE3\n"
                      "SVar:X:SpellTargeted$CardManaCostLKI\n";
const char *kTrumpets = "Name:Trumpets\nManaCost:1 U\nTypes:Instant\n"
                        "A:SP$ Counter | TargetType$ Spell | TgtPrompt$ Select target spell | ValidTgts$ Card | "
                        "SubAbility$ DBRecruit\n"
                        "SVar:DBRecruit:DB$ Recruit | ConditionCheckSVar$ X | ConditionSVarCompare$ LE2\n"
                        "SVar:X:SpellTargeted$CardManaCostLKI\n";
} // namespace

TEST(T8260CountFormsP4, BanesContingencyHasNoCountReason)
{
    const QStringList r = reasonsOf(kBane);
    EXPECT_TRUE(r.isEmpty()) << "error: REASONS " << r.join(",").toStdString();
}

TEST(T8260CountFormsP4, FaerieSlumberPartyHasNoCountReason)
{
    const QStringList r = reasonsOf(kFaerie);
    EXPECT_TRUE(r.isEmpty()) << "error: REASONS " << r.join(",").toStdString();
}

TEST(T8260CountFormsP4, RejectImperfectionHasNoCountReason)
{
    const QStringList r = reasonsOf(kReject);
    EXPECT_TRUE(r.isEmpty()) << "error: REASONS " << r.join(",").toStdString();
}

TEST(T8260CountFormsP4, SoundTheTrumpetsHasNoCountReason)
{
    const QStringList r = reasonsOf(kTrumpets);
    EXPECT_TRUE(r.isEmpty()) << "error: REASONS " << r.join(",").toStdString();
}

TEST(T8260CountFormsP4, TargetedByTargetCountsTheSpellsOwnTargets)
{
    const CountExpr expr = CountExpr::parseAmount("X", {{"X", "TargetedByTarget$Valid Card.YouCtrl"}});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // targets not read: manual
    CardFacts mine;
    mine.youControl = true;
    CardFacts theirs;
    theirs.youControl = false;
    board.targetedByTargetCards = QList<CardFacts>{mine, theirs};
    EXPECT_EQ(expr.evaluate(board), 1);
    board.targetedByTargetCards = QList<CardFacts>{};
    EXPECT_EQ(expr.evaluate(board), 0);
}

TEST(T8260CountFormsP4, RememberedControllerOpponentsCountOnlyOpponents)
{
    const CountExpr expr = CountExpr::parseAmount("X", {{"X", "PlayerCountRememberedController$HasPropertyOpponent"}});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    board.viewerId = 1;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.rememberedControllerIds = QList<int>{1, 2, 3};
    EXPECT_EQ(expr.evaluate(board), 2);
    board.rememberedControllerIds = QList<int>{1};
    EXPECT_EQ(expr.evaluate(board), 0);
}

TEST(T8260CountFormsP4, TargetedByTargetSkipsTargetsOffTheBattlefield)
{
    const CountExpr expr =
        CountExpr::parseAmount("X", {{"X", "TargetedByTarget$Valid Card.IsCommander+YouCtrl+inZoneBattlefield"}});
    ASSERT_TRUE(expr.isSupported());
    CardFacts commander;
    commander.youControl = true;
    commander.commanderKnown = true;
    commander.isCommander = true;
    BoardView board;
    board.targetedByTargetCards = QList<CardFacts>{commander};
    EXPECT_EQ(expr.evaluate(board), 1);
    // A commander in a graveyard, exile or hand (Reanimate's target) is not on the battlefield.
    commander.offBattlefield = true;
    board.targetedByTargetCards = QList<CardFacts>{commander};
    EXPECT_EQ(expr.evaluate(board), 0);
}
