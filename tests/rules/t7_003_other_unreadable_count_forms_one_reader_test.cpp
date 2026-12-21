// t7-003: count forms whose effect handler already takes a computed number, now read from the data the
// trigger or board carries: TriggerObjectsAttackers$GreatestCardPower (Aloy, Savior of Meridian),
// TriggeredPlayersAttackedTarget$Amount (Commander Liara Portyr) and PlayerCountPlayers$HighestValid
// <selector> (Scholarship Sponsor).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

/// The support entry of the T: line of a made-up permanent.
AbilitySupport triggerSupport(const char *lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\n") + QString::fromLatin1(lines);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    for (const AbilitySupport &entry : s.abilities) {
        if (entry.source == QLatin1String("T:0")) {
            return entry;
        }
    }
    return {};
}

CountExpr parse(const char *text)
{
    return CountExpr::parseAmount(QString::fromLatin1(text), {});
}

CardFacts creature(int power)
{
    CardFacts card;
    card.typesKnown = true;
    card.types = {QStringLiteral("Creature")};
    card.powerKnown = true;
    card.power = power;
    card.toughness = power;
    return card;
}

CardFacts land()
{
    CardFacts card;
    card.typesKnown = true;
    card.types = {QStringLiteral("Land")};
    return card;
}

PlayerStats player(int id, bool you)
{
    PlayerStats stats;
    stats.id = id;
    stats.you = you;
    return stats;
}
} // namespace

// The declaration's attackers are a card list, so a property of them reads like the other trigger objects:
// the greatest power among the attackers.
TEST(T7_003OtherUnreadableCountForms, AttackersGreatestCardPower)
{
    const CountExpr expr = parse("TriggerObjectsAttackers$GreatestCardPower");
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(", ").toStdString();
    EXPECT_TRUE(expr.usesTriggerAttackerCount());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no attack event in scope: manual
    board.triggeredAttackers = QList<CardFacts>{};
    EXPECT_EQ(expr.evaluate(board), 0); // a known empty declaration is a real zero
    board.triggeredAttackers = QList<CardFacts>{creature(2), creature(5), creature(1)};
    EXPECT_EQ(expr.evaluate(board), 5);
    board.triggeredAttackers = QList<CardFacts>{creature(2), CardFacts()};
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // one attacker's power is unknown

    const AbilitySupport trig =
        triggerSupport("T:Mode$ AttackersDeclared | AttackingPlayer$ You | Execute$ TrigDiscover\n"
                       "SVar:TrigDiscover:DB$ Discover | Num$ X\n"
                       "SVar:X:TriggerObjectsAttackers$GreatestCardPower\n");
    EXPECT_TRUE(trig.supported) << trig.reasons.join(", ").toStdString();
}

// The number of players being attacked is the players-attacked count the AttackersDeclared event already
// records; it reads as a Dig size.
TEST(T7_003OtherUnreadableCountForms, PlayersAttackedTargetAmount)
{
    const CountExpr expr = parse("TriggeredPlayersAttackedTarget$Amount");
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(", ").toStdString();
    EXPECT_TRUE(expr.usesTriggerOpponentsAttackedCount());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no attack event in scope: manual
    board.triggerOpponentsAttackedCount = 3;
    EXPECT_EQ(expr.evaluate(board), 3);

    const AbilitySupport trig =
        triggerSupport("T:Mode$ AttackersDeclared | AttackingPlayer$ You | Execute$ TrigDig\n"
                       "SVar:TrigDig:DB$ Dig | DigNum$ X | ChangeNum$ All | DestinationZone$ Exile\n"
                       "SVar:X:TriggeredPlayersAttackedTarget$Amount\n");
    EXPECT_TRUE(trig.supported) << trig.reasons.join(", ").toStdString();
}

// The most matching permanents any one player controls, you included, from the per-player battlefield
// the server fills.
TEST(T7_003OtherUnreadableCountForms, HighestValidCountsEveryPlayer)
{
    const CountExpr expr = parse("PlayerCountPlayers$HighestValid Land.YouCtrl");
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(", ").toStdString();
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no player numbers filled: manual
    board.playerStats = {player(1, true), player(2, false), player(3, false)};
    board.battlefield = {land(), land(), land(), land(), land(), land()};
    board.battlefieldControllers = {1, 1, 2, 2, 2, 3};
    EXPECT_EQ(expr.evaluate(board), 3); // player 2 controls the most lands
    board.battlefieldControllers = {1, 1, 1, 1, 2, 3};
    EXPECT_EQ(expr.evaluate(board), 4);

    EXPECT_TRUE(supported("Dig | DigNum$ X | ChangeNum$ All | DestinationZone$ Exile",
                          "SVar:X:PlayerCountPlayers$HighestValid Land.YouCtrl\n"));
}
