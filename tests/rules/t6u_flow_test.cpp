// RepeatEach over players: a count of the iteration player's own board is read when the pass is planned, before it
// runs, so the pass's own links may change that player's cards; a Mill leaves hands and the battlefield alone.
// Scripts are made-up cards, shaped like the ones in the Forge cardsfolder.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>

namespace
{

rules::RepeatEachPlan planFor(const QString &repeat, const QMap<QString, QString> &svars)
{
    return rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(repeat), svars);
}

QString reasonsOf(const rules::RepeatEachPlan &plan)
{
    return plan.reasons.join(QLatin1Char(','));
}

} // namespace

TEST(T6uFlow, ScopedBattlefieldCountSurvivesThePassesOwnSacrifice)
{
    // Zodiark, Umbral God: each player sacrifices half the non-God creatures they control.
    const QMap<QString, QString> svars{
        {"DBSacrifice", "DB$ Sacrifice | Amount$ Y | SacValid$ Creature.nonGod | Defined$ Remembered"},
        {"Y", "Count$Valid Creature.nonGod+RememberedPlayerCtrl/HalfDown"}};
    const auto plan = planFor("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSacrifice", svars);
    EXPECT_TRUE(plan.isSupported()) << reasonsOf(plan).toStdString();
}

TEST(T6uFlow, PlayerCountRememberedFormSurvivesThePassesOwnSacrifice)
{
    // Pox Plague: Defined$ Player.IsRemembered names the pass player; the count is that player's permanents.
    const QMap<QString, QString> svars{
        {"DBSac", "DB$ Sacrifice | SacValid$ Permanent | Amount$ Z | Defined$ Player.IsRemembered"},
        {"Z", "PlayerCountRemembered$Valid Permanent.RememberedPlayerCtrl/HalfDown"}};
    const auto plan = planFor("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSac", svars);
    EXPECT_TRUE(plan.isSupported()) << reasonsOf(plan).toStdString();
}

TEST(T6uFlow, ACountOtherPlayersBoardStillRefusesAfterThePass)
{
    // The count is the pass player's, but the sacrifice takes the caster's cards: another player's board changes.
    const QMap<QString, QString> svars{{"DBSac", "DB$ Sacrifice | Amount$ X | SacValid$ Creature | Defined$ You"},
                                       {"X", "Count$Valid Creature.RememberedPlayerCtrl"}};
    const auto plan = planFor("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSac", svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(reasonsOf(plan).contains(QLatin1String("repeat:Sacrifice.Amount.after-iteration")))
        << reasonsOf(plan).toStdString();
}

TEST(T6uFlow, AnUnscopedLaterLinkStillRefusesAfterThePass)
{
    // The sacrifice is the pass player's, but the SacrificeAll after it takes everyone's creatures: another
    // player's board changes after this pass was counted.
    const QMap<QString, QString> svars{
        {"DBSac", "DB$ Sacrifice | Amount$ X | SacValid$ Creature | Defined$ Remembered | SubAbility$ DBAll"},
        {"DBAll", "DB$ SacrificeAll | ValidCards$ Creature"},
        {"X", "Count$Valid Creature.RememberedPlayerCtrl"}};
    const auto plan = planFor("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSac", svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(reasonsOf(plan).contains(QLatin1String("repeat:Sacrifice.Amount.after-iteration")))
        << reasonsOf(plan).toStdString();
}

TEST(T6uFlow, ATokenForThePassPlayerSurvivesACountOfTheirPermanents)
{
    // Waiting in the Weeds: each player makes a Cat for each untapped Forest they control.
    const QMap<QString, QString> svars{
        {"DBToken", "DB$ Token | TokenOwner$ Remembered | TokenAmount$ X | TokenScript$ c_1_1_g_cat"},
        {"X", "Count$Valid Forest.untapped+RememberedPlayerCtrl"}};
    const auto plan = planFor("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBToken", svars);
    EXPECT_TRUE(plan.isSupported()) << reasonsOf(plan).toStdString();
}

TEST(T6uFlow, AMillDoesNotDisturbACountOfTheHand)
{
    // Folio of Fancies: each opponent mills cards equal to the cards in their hand.
    const QMap<QString, QString> svars{{"DBMill", "DB$ Mill | Defined$ Remembered | NumCards$ Y"},
                                       {"Y", "Count$ValidHand Card.RememberedPlayerCtrl"}};
    const auto plan = planFor("DB$ RepeatEach | RepeatPlayers$ Player.Opponent | RepeatSubAbility$ DBMill", svars);
    EXPECT_TRUE(plan.isSupported()) << reasonsOf(plan).toStdString();
}

TEST(T6uFlow, AMillStillDisturbsACountOfTheGraveyard)
{
    // Riverchurn Monument: the mill fills the very graveyard the count reads.
    const QMap<QString, QString> svars{{"DBMill", "DB$ Mill | Defined$ Remembered | NumCards$ X"},
                                       {"X", "Count$ValidGraveyard Card.RememberedPlayerCtrl"}};
    const auto plan = planFor("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBMill", svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(reasonsOf(plan).contains(QLatin1String("repeat:Mill.NumCards.after-iteration")))
        << reasonsOf(plan).toStdString();
}
