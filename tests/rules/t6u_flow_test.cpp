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

TEST(T6uFlow, ScopedBattlefieldCountWithThePassesOwnSacrificeIsBaked)
{
    // Zodiark, Umbral God: each player sacrifices half the non-God creatures they control. #2801: a pass changes only
    // its own player's board, so no other pass's count or pick goes stale.
    const QMap<QString, QString> svars{
        {"DBSacrifice", "DB$ Sacrifice | Amount$ Y | SacValid$ Creature.nonGod | Defined$ Remembered"},
        {"Y", "Count$Valid Creature.nonGod+RememberedPlayerCtrl/HalfDown"}};
    const auto plan = planFor("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSacrifice", svars);
    ASSERT_TRUE(plan.isSupported()) << reasonsOf(plan).toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_EQ(plan.amounts.first().stat, QStringLiteral("Count$Valid Creature.nonGod+TargetedPlayerCtrl/HalfDown"));
}

TEST(T6uFlow, PlayerCountRememberedFormWithThePassesOwnSacrificeIsBaked)
{
    // Pox Plague: Defined$ Player.IsRemembered names the pass player; the count is that player's permanents (#2801).
    const QMap<QString, QString> svars{
        {"DBSac", "DB$ Sacrifice | SacValid$ Permanent | Amount$ Z | Defined$ Player.IsRemembered"},
        {"Z", "PlayerCountRemembered$Valid Permanent.RememberedPlayerCtrl/HalfDown"}};
    const auto plan = planFor("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSac", svars);
    ASSERT_TRUE(plan.isSupported()) << reasonsOf(plan).toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_EQ(plan.amounts.first().stat, QStringLiteral("Count$Valid Permanent.TargetedPlayerCtrl/HalfDown"));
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

TEST(T6uFlow, AScopedWriteBeforeTheCountStillRefusesAfterThePass)
{
    // #2249: the pass is counted before any of its links run, so a sacrifice ahead of the count's own link leaves
    // that player's count stale (3 creatures: sacrifice one, then 3 Cats instead of 2).
    const QMap<QString, QString> svars{
        {"DBSac", "DB$ Sacrifice | Defined$ Remembered | SacValid$ Creature | Amount$ 1 | SubAbility$ DBToken"},
        {"DBToken", "DB$ Token | TokenOwner$ Remembered | TokenAmount$ X | TokenScript$ c_1_1_g_cat"},
        {"X", "Count$Valid Creature.RememberedPlayerCtrl"}};
    const auto plan = planFor("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSac", svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(reasonsOf(plan).contains(QLatin1String("repeat:Token.TokenAmount.after-iteration")))
        << reasonsOf(plan).toStdString();
}

TEST(T6uFlow, PoxsCountsBesideASacrificeStayManual)
{
    // Pox's last two links, rounded with HalfUp (the server doesn't do ThirdUp): the creature count is read before
    // its own sacrifice and only the land sacrifice follows it, but the land count is read before the creature
    // sacrifice, which may take a land creature.
    QMap<QString, QString> svars{
        {"DBCreature", "DB$ Sacrifice | SacValid$ Creature | Amount$ E | Defined$ Player.IsRemembered | "
                       "SubAbility$ DBLand"},
        {"DBLand", "DB$ Sacrifice | SacValid$ Land | Amount$ G | Defined$ Player.IsRemembered"},
        {"E", "PlayerCountRemembered$Valid Creature.RememberedPlayerCtrl/HalfUp"},
        {"G", "PlayerCountRemembered$Valid Land.RememberedPlayerCtrl/HalfUp"}};
    const QString repeat = "DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBCreature";
    const auto both = planFor(repeat, svars);
    EXPECT_FALSE(both.isSupported());
    EXPECT_TRUE(reasonsOf(both).contains(QLatin1String("repeat:Sacrifice.Amount.after-iteration")))
        << reasonsOf(both).toStdString();

    // #2801: the land count alone is read, since each pass changes only its own player's board. The creature count
    // followed by a fixed-size land sacrifice stays manual: the server refuses a second sacrifice by the same player
    // (prompt:after-sacrifice, #2451).
    const auto landsAlone = planFor("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBLand", svars);
    EXPECT_TRUE(landsAlone.isSupported()) << reasonsOf(landsAlone).toStdString();
    svars["DBLand"] = "DB$ Sacrifice | SacValid$ Land | Amount$ 1 | Defined$ Player.IsRemembered";
    const auto creatureFirst = planFor(repeat, svars);
    EXPECT_FALSE(creatureFirst.isSupported());
    EXPECT_EQ(reasonsOf(creatureFirst), QStringLiteral("repeat:Sacrifice.Amount.after-iteration"));
}
