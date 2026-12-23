// t8-423: counts that read the attacked players plus you, and the initiative designation.
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
// A made-up AttackersDeclared watcher shaped like Undercellar Sweep's intervening-if gate:
// "Whenever you attack, if you have the initiative, draw a card."
const char *kSweep =
    "Name:Test Sweep\nManaCost:3 W\nTypes:Enchantment\n"
    "T:Mode$ AttackersDeclared | AttackingPlayer$ You | CheckSVar$ X | Execute$ TrigDraw | TriggerZones$ Battlefield | "
    "TriggerDescription$ Whenever you attack, if you have the initiative, draw a card.\n"
    "SVar:X:PlayerCountDefinedTriggeredAttackedTargetAndYou$HasPropertyhasInitiative\n"
    "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n";
} // namespace

TEST(T8423CountsFromSpellOrRemembered, AttackedTargetAndYouWithInitiativeIsSupported)
{
    const CardScript script = CardScript::parse(QString::fromLatin1(kSweep));
    ASSERT_FALSE(script.faces.isEmpty());
    const FaceSupport support = checkSupport(script.faces.first());
    bool checked = false;
    for (const AbilitySupport &a : support.abilities) {
        if (a.source.startsWith(QLatin1String("T:"))) {
            checked = true;
            EXPECT_TRUE(a.supported) << a.reasons.join(',').toStdString();
        }
    }
    EXPECT_TRUE(checked);
}

TEST(T8423CountsFromSpellOrRemembered, AttackedTargetAndYouCountsPlayersWithInitiative)
{
    BoardView view;
    view.viewerId = 0;
    PlayerStats you;
    you.you = true;
    you.id = 0;
    you.initiative = true;
    PlayerStats attacked;
    attacked.id = 1;
    PlayerStats bystander;
    bystander.id = 2;
    bystander.initiative = true;
    view.playerStats = {you, attacked, bystander};

    const CountExpr expr =
        CountExpr::parseAmount(QStringLiteral("PlayerCountDefinedTriggeredAttackedTargetAndYou$HasPropertyhasInitiative"),
                               {});
    ASSERT_TRUE(expr.isSupported());
    // The attacked players are unknown until the declaration supplies them.
    EXPECT_EQ(expr.evaluate(view), std::nullopt);
    view.attackedPlayerIds = QList<int>{1};
    EXPECT_EQ(expr.evaluate(view), 1) << "you hold the initiative";
    attacked.initiative = true;
    you.initiative = false;
    view.playerStats = {you, attacked, bystander};
    EXPECT_EQ(expr.evaluate(view), 1) << "the attacked player holds it";
    you.initiative = true;
    view.playerStats = {you, attacked, bystander};
    EXPECT_EQ(expr.evaluate(view), 2) << "both hold it";
    // You are one player even when the attacked list names you too.
    view.attackedPlayerIds = QList<int>{0, 1};
    EXPECT_EQ(expr.evaluate(view), 2);
    // A player the board knows nothing about keeps the count unknown, never a wrong zero.
    view.attackedPlayerIds = QList<int>{99};
    EXPECT_EQ(expr.evaluate(view), std::nullopt);
}

TEST(T8423CountsFromSpellOrRemembered, InitiativeIsAPlainPlayerProperty)
{
    BoardView view;
    PlayerStats a;
    a.id = 0;
    a.initiative = true;
    PlayerStats b;
    b.id = 1;
    PlayerStats c;
    c.id = 2;
    c.initiative = true;
    view.playerStats = {a, b, c};
    EXPECT_EQ(CountExpr::parseAmount(QStringLiteral("PlayerCountPlayers$HasPropertyhasInitiative"), {}).evaluate(view),
              2);
    view.playerStats = {b};
    EXPECT_EQ(CountExpr::parseAmount(QStringLiteral("PlayerCountPlayers$HasPropertyhasInitiative"), {}).evaluate(view),
              0);
}
