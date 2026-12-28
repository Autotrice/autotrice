// ACTOR-PARAMS: parameters that name who performs an action (Placer, Tapper, Flipper, ...) are read when they
// name the link's controller, or one player the chain already names for an action nothing attributes (a tap, a
// coin flip). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const QString &body)
{
    return checkSupport(
        CardScript::parse(QStringLiteral("Name:Test Card\nManaCost:2\nTypes:Sorcery\n") + body).faces[0]);
}

QStringList reasonsOf(const QString &body, int index = 0)
{
    const FaceSupport s = supportOf(body);
    return index < s.abilities.size() ? s.abilities[index].reasons : QStringList{QStringLiteral("missing")};
}

bool isSupported(const QString &body)
{
    const FaceSupport s = supportOf(body);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(ChooserPlayerParamsB, CounterPlacerIsReadOnlyForTheController)
{
    // The server attributes a counter to the player resolving the effect, so the controller words change nothing.
    EXPECT_TRUE(isSupported("A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | Placer$ You\n"));
    EXPECT_TRUE(isSupported("A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | Placer$ Controller\n"));
    EXPECT_TRUE(isSupported("A:SP$ PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | Placer$ You\n"));
    // A targeted player puts them when the target is a player, this link's own or an earlier one's (#3071).
    EXPECT_TRUE(isSupported("A:SP$ PutCounterAll | ValidTgts$ Player | ValidCards$ Creature.TargetedPlayerCtrl | "
                            "CounterType$ P1P1 | Placer$ TargetedPlayer\n"));
    EXPECT_TRUE(isSupported("A:SP$ LoseLife | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ C\n"
                            "SVar:C:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | Placer$ TargetedPlayer\n"));
    // Words that name no player here: no trigger, and a target that is a creature.
    for (const char *who : {"TriggeredPlayer", "TargetedPlayer", "Owner", "Nonsense"}) {
        EXPECT_TRUE(reasonsOf(QStringLiteral("A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | Placer$ "
                                             "%1\n")
                                  .arg(QLatin1String(who)))
                        .contains(QStringLiteral("param:PutCounter.Placer")))
            << who;
    }
}

TEST(ChooserPlayerParamsB, TapTapperIsReadForOneNamedPlayer)
{
    // A tap carries no actor to attribute, so the one player the script names is the same action.
    EXPECT_TRUE(isSupported("A:SP$ Tap | ValidTgts$ Creature | Tapper$ You\n"));
    EXPECT_TRUE(isSupported("A:SP$ TapOrUntap | ValidTgts$ Creature | Tapper$ You\n"));
    // Without a trigger or an earlier target there is nobody to name.
    EXPECT_TRUE(reasonsOf("A:SP$ Tap | ValidTgts$ Creature | Tapper$ TriggeredPlayer\n")
                    .contains(QStringLiteral("param:Tap.Tapper")));
    // Several players tap their own permanents: not the one action the server takes.
    EXPECT_TRUE(
        reasonsOf("A:SP$ Tap | ValidTgts$ Creature | Tapper$ Player\n").contains(QStringLiteral("param:Tap.Tapper")));
}

TEST(ChooserPlayerParamsB, FlipCoinFlipperIsReadForOneNamedPlayer)
{
    const char *win = "SVar:DBWin:DB$ GainLife | LifeAmount$ 1\n";
    EXPECT_TRUE(isSupported(
        QStringLiteral("A:SP$ FlipCoin | Flipper$ You | WinSubAbility$ DBWin\n%1").arg(QLatin1String(win))));
    // "Each player flips" is not one flip.
    EXPECT_TRUE(
        reasonsOf(QStringLiteral("A:SP$ FlipCoin | Flipper$ Player | WinSubAbility$ DBWin\n%1").arg(QLatin1String(win)))
            .contains(QStringLiteral("param:FlipCoin.Flipper")));
}

TEST(ChooserPlayerParamsB, DelayedTriggerDefinedPlayerIsReadForTheController)
{
    EXPECT_TRUE(isSupported("A:SP$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | "
                            "DelayedTriggerDefinedPlayer$ You | Execute$ TrigDraw\n"
                            "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"));
    // The trigger fires on another player's turn, which the server schedules now.
    EXPECT_FALSE(reasonsOf("A:SP$ DelayedTrigger | ValidTgts$ Player | Mode$ Phase | Phase$ Upkeep | "
                           "DelayedTriggerDefinedPlayer$ Targeted | RememberObjects$ Targeted | Execute$ TrigDraw\n"
                           "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n")
                     .join(QLatin1Char(','))
                     .contains(QStringLiteral("DelayedTriggerDefinedPlayer")));
}

TEST(ChooserPlayerParamsB, ChosenPlayerIsReadAfterAChoosePlayerLink)
{
    EXPECT_TRUE(isSupported("A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ DBTap\n"
                            "SVar:DBTap:DB$ Tap | ValidTgts$ Creature | Tapper$ ChosenPlayer\n"));
    EXPECT_TRUE(reasonsOf("A:SP$ Tap | ValidTgts$ Creature | Tapper$ ChosenPlayer\n")
                    .contains(QStringLiteral("param:Tap.Tapper")))
        << "nobody chose a player";
}
