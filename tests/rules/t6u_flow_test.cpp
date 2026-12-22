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

TEST(T6uFlow, ScopedBattlefieldCountWithThePassesOwnSacrificeStaysManual)
{
    // Zodiark, Umbral God: each player sacrifices half the non-God creatures they control. #2451: the next pass's
    // Sacrifice comes after this pass's, which the resolver can't plan (prompt:after-sacrifice), so it stays manual.
    const QMap<QString, QString> svars{
        {"DBSacrifice", "DB$ Sacrifice | Amount$ Y | SacValid$ Creature.nonGod | Defined$ Remembered"},
        {"Y", "Count$Valid Creature.nonGod+RememberedPlayerCtrl/HalfDown"}};
    const auto plan = planFor("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSacrifice", svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(reasonsOf(plan).contains(QLatin1String("repeat:Sacrifice.Amount.after-iteration")))
        << reasonsOf(plan).toStdString();
}

TEST(T6uFlow, PlayerCountRememberedFormWithThePassesOwnSacrificeStaysManual)
{
    // Pox Plague: Defined$ Player.IsRemembered names the pass player; the count is that player's permanents (#2451).
    const QMap<QString, QString> svars{
        {"DBSac", "DB$ Sacrifice | SacValid$ Permanent | Amount$ Z | Defined$ Player.IsRemembered"},
        {"Z", "PlayerCountRemembered$Valid Permanent.RememberedPlayerCtrl/HalfDown"}};
    const auto plan = planFor("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSac", svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(reasonsOf(plan).contains(QLatin1String("repeat:Sacrifice.Amount.after-iteration")))
        << reasonsOf(plan).toStdString();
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

    // #2451: the passes resolve as one chain, so a later pass's counted Sacrifice comes after an earlier pass's
    // sacrifice and the server refuses it (prompt:after-sacrifice). The land count alone, and the creature count
    // followed by a fixed-size land sacrifice, stay manual for that reason too.
    const auto landsAlone = planFor("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBLand", svars);
    EXPECT_FALSE(landsAlone.isSupported());
    EXPECT_EQ(reasonsOf(landsAlone), QStringLiteral("repeat:Sacrifice.Amount.after-iteration"));
    svars["DBLand"] = "DB$ Sacrifice | SacValid$ Land | Amount$ 1 | Defined$ Player.IsRemembered";
    const auto creatureFirst = planFor(repeat, svars);
    EXPECT_FALSE(creatureFirst.isSupported());
    EXPECT_EQ(reasonsOf(creatureFirst), QStringLiteral("repeat:Sacrifice.Amount.after-iteration"));
}
