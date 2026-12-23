// T8-262 (part 1): the amount planner behind the `repeat:<api>.<key>.expr` tags. A per-iteration amount may name
// the iteration player and a library, may round a third, and its math may name another per-iteration count. Scripts
// are made-up card shapes, not card names.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>

using namespace rules;

namespace
{

RepeatEachPlan planFor(const QString &sub,
                       const QString &x,
                       QMap<QString, QString> more = {},
                       const QString &repeat = QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | "
                                                              "RepeatSubAbility$ DBA"))
{
    more.insert("DBA", sub);
    more.insert("X", x);
    return RepeatEachPlan::parse(ScriptAbility::parse(repeat), more);
}

/// The rewritten stat of the one planned amount, or the reasons of a refused plan.
QString statOf(const RepeatEachPlan &plan)
{
    return plan.isSupported() && plan.amounts.size() == 1 ? plan.amounts.first().stat : plan.reasons.join(",");
}

} // namespace

TEST(T8_262ForEachAmounts, ALibraryCountOfTheIterationPlayerIsItsSize)
{
    // Doomsday Excruciator: each player exiles all but six cards of their library.
    const RepeatEachPlan plan = planFor("DB$ Dig | DigNum$ X | Defined$ Player.IsRemembered | DestinationZone$ Exile",
                                        "Count$ValidLibrary Card.RememberedPlayerCtrl/Minus.6");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_EQ(statOf(plan), "Count$ValidLibrary Card.TargetedPlayerOwn/Minus.6");
}

TEST(T8_262ForEachAmounts, TheSpellsChosenColorIsLeftToTheResolver)
{
    // Searing Rays: the colour is chosen by an earlier ChooseColor link while the chain runs, so the per-pass count
    // is not baked; the resolver reads it when the pass is planned, after the choice.
    const RepeatEachPlan plan = planFor("DB$ DealDamage | Defined$ Player.IsRemembered | NumDmg$ X",
                                        "Count$Valid Creature.RememberedPlayerCtrl+ChosenColor");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.amounts.isEmpty());
}

TEST(T8_262ForEachAmounts, AThirdRoundedUpIsReadAndRounded)
{
    // Pox: discard a third of the cards in hand, rounded up.
    const RepeatEachPlan plan = planFor("DB$ Discard | NumCards$ X | Defined$ Player.IsRemembered",
                                        "PlayerCountRemembered$CardsInHand/ThirdUp");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_EQ(plan.amounts.first().stat, "CardsInHand");
    EXPECT_EQ(plan.amounts.first().round, "ThirdUp");
    const QList<ScriptAbility> chain =
        plan.instantiate(2, [](const QString &name) { return name == QLatin1String("CardsInHand") ? 7 : -1; });
    EXPECT_EQ(chain.first().param("NumCards"), "3") << "a third of 7, rounded up";
}

TEST(T8_262ForEachAmounts, ACountRoundedAThirdIsKept)
{
    // The shape of Pox's creature count on a damage link: a third of the creatures that player controls, rounded up.
    const RepeatEachPlan plan = planFor("DB$ DealDamage | Defined$ Player.IsRemembered | NumDmg$ X",
                                        "PlayerCountRemembered$Valid Creature.RememberedPlayerCtrl/ThirdUp");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_EQ(statOf(plan), "Count$Valid Creature.TargetedPlayerCtrl/ThirdUp");
}

TEST(T8_262ForEachAmounts, AMathOperandThatIsItselfAPerIterationCountIsKept)
{
    // Blim: permanents they control but don't own = controlled - (controlled and owned).
    const QMap<QString, QString> svars{
        {"Y", "Count$Valid Permanent.RememberedPlayerCtrl+RememberedPlayerOwn"},
    };
    const RepeatEachPlan plan = planFor("DB$ Discard | NumCards$ X | Defined$ Player.IsRemembered",
                                        "Count$Valid Permanent.RememberedPlayerCtrl/Minus.Y", svars);
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_EQ(statOf(plan), "Count$Valid Permanent.TargetedPlayerCtrl/Minus.Y");
}

TEST(T8_262ForEachAmounts, AChainStateOperandIsLeftToTheResolver)
{
    // The operand reads the chain's remembered set, not the iteration player: it is not rewritten, so X is not baked;
    // the resolver reads it with the pass's real memory when it plans the pass.
    const QMap<QString, QString> svars{
        {"Y", "Count$Valid Permanent.IsRemembered"},
    };
    const RepeatEachPlan plan = planFor("DB$ Discard | NumCards$ X | Defined$ Player.IsRemembered",
                                        "Count$Valid Permanent.RememberedPlayerCtrl/Minus.Y", svars);
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.amounts.isEmpty());
}

TEST(T8_262ForEachAmounts, ASelfReferentialOperandTerminates)
{
    // Y names itself: the rewrite stops at its depth limit and the count stays refused instead of recursing.
    const QMap<QString, QString> svars{
        {"Y", "Count$Valid Permanent.RememberedPlayerCtrl/Minus.Y"},
    };
    EXPECT_EQ(statOf(planFor("DB$ Discard | NumCards$ X | Defined$ Player.IsRemembered",
                             "Count$Valid Permanent.RememberedPlayerCtrl/Minus.Y", svars)),
              "repeat:Discard.NumCards.expr");
}
