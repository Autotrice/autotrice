// T8-203: RepeatEach's optional per-player pass and ChooseOrder on the deferred loops. The targeted and
// direct-remembered splices can order once the cards are read; the remembered / chosen-card loops are expanded in
// the planning loop and stay manual with ChooseOrder. RepeatOptionalForEachPlayer asks each player of a player loop.
// Scripts are made-up cards unless they are the real shapes quoted from Forge.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

RepeatEachPlan planFor(const QString &header, const QMap<QString, QString> &svars = {})
{
    QMap<QString, QString> all{{"DBA", "DB$ Draw | Defined$ You | NumCards$ 1"}};
    for (auto it = svars.cbegin(); it != svars.cend(); ++it) {
        all.insert(it.key(), it.value());
    }
    return RepeatEachPlan::parse(
        ScriptAbility::parse(QStringLiteral("DB$ RepeatEach | %1 | RepeatSubAbility$ DBA").arg(header)), all);
}

bool reasonContains(const QStringList &reasons, const QString &part)
{
    for (const QString &reason : reasons) {
        if (reason.contains(part)) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST(RepeatLoopsOptionalPlayerForms, ChooseOrderOnTargetedLoopIsOrdered)
{
    // Divergent Transformations: the targets are read by the resolver, which asks the order then.
    const RepeatEachPlan plan = planFor(QStringLiteral("DefinedCards$ Targeted | ChooseOrder$ True | Zone$ Exile"));
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.chooseOrder);
    EXPECT_TRUE(plan.deferred);
}

TEST(RepeatLoopsOptionalPlayerForms, ChooseOrderOnDirectRememberedLoopIsOrdered)
{
    // Indomitable Creativity: the remembered cards are known in the planning loop, which asks the order there.
    const RepeatEachPlan plan =
        planFor(QStringLiteral("DefinedCards$ DirectRemembered | ChooseOrder$ True | UseImprinted$ True"));
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.chooseOrder);
    EXPECT_TRUE(plan.directRemembered);
}

TEST(RepeatLoopsOptionalPlayerForms, ChooseOrderOnTheRememberedLoopStaysManual)
{
    // The plain remembered set is spliced later without an order prompt.
    const RepeatEachPlan plan = planFor(QStringLiteral("DefinedCards$ Remembered | ChooseOrder$ True"));
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(reasonContains(plan.reasons, QStringLiteral("param:RepeatEach.ChooseOrder:targeted")))
        << plan.reasons.join(",").toStdString();
}

TEST(RepeatLoopsOptionalPlayerForms, ChooseOrderOnTheChosenCardsIsAccepted)
{
    // Sylvan Library: the resolver orders the chosen cards when it expands the marker.
    for (const char *header : {"DefinedCards$ ChosenCard | ChooseOrder$ True",
                               "RepeatCards$ Card.ChosenCard | Zone$ Hand | ChooseOrder$ True"}) {
        const RepeatEachPlan plan = planFor(QString::fromLatin1(header));
        EXPECT_TRUE(plan.isSupported()) << header << ": " << plan.reasons.join(",").toStdString();
        EXPECT_TRUE(plan.chooseOrder) << header;
        EXPECT_TRUE(plan.fromChosen) << header;
    }
}

TEST(RepeatLoopsOptionalPlayerForms, OptionalPassOverPlayersIsAccepted)
{
    // Tempt with Glory: each opponent is asked the RepeatOptionalMessage before their pass.
    const RepeatEachPlan plan = planFor(QStringLiteral("RepeatPlayers$ Player.Opponent | "
                                                       "RepeatOptionalForEachPlayer$ True | "
                                                       "RepeatOptionalMessage$ Put a counter?"));
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.optionalForEachPlayer);
    EXPECT_EQ(plan.over, RepeatEachPlan::Over::Players);
}

TEST(RepeatLoopsOptionalPlayerForms, OptionalPassOnlyOverPlayersAndOnlyForTrue)
{
    // A card loop has no per-player pass, and only the literal True turns the question on.
    for (const char *header : {"RepeatCards$ Creature | RepeatOptionalForEachPlayer$ True",
                               "RepeatPlayers$ Player | RepeatOptionalForEachPlayer$ Bogus"}) {
        const RepeatEachPlan plan = planFor(QString::fromLatin1(header));
        EXPECT_FALSE(plan.isSupported()) << header;
        EXPECT_TRUE(reasonContains(plan.reasons, QStringLiteral("param:RepeatEach.RepeatOptionalForEachPlayer")))
            << header << ": " << plan.reasons.join(",").toStdString();
    }
}

TEST(RepeatLoopsOptionalPlayerForms, NextTurnForEachPlayerStaysManual)
{
    // Azor, the Lawbringer / Sphinx's Decree: each pass starts on its player's own next turn.
    const RepeatEachPlan plan = planFor(QStringLiteral("RepeatPlayers$ Player | NextTurnForEachPlayer$ True"));
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(reasonContains(plan.reasons, QStringLiteral("param:RepeatEach.NextTurnForEachPlayer")))
        << plan.reasons.join(",").toStdString();
}
