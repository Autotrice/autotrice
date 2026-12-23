// T6 gate SVar compare B: the shared gate reads the board count real spell and activation gates use
// (PlayerCountPropertyYou$HasPropertyBeenAttackedThisCombat) for every API whose CheckSVar$ used to stay manual, and
// the combat count answers exactly only while this is the turn's first combat. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>

using namespace rules;

namespace
{
bool hasReason(const QStringList &reasons, const QString &prefix)
{
    for (const QString &reason : reasons) {
        if (reason == prefix || reason.startsWith(prefix + QLatin1Char(':'))) {
            return true;
        }
    }
    return false;
}

QStringList linkReasons(const QString &text, const QMap<QString, QString> &svars)
{
    return checkAbilityLink(ScriptAbility::parse(text), false, &svars);
}

QStringList faceReasons(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList{} : s.abilities[0].reasons;
}

const char *kAttackedThisCombat = "PlayerCountPropertyYou$HasPropertyBeenAttackedThisCombat";

QMap<QString, QString> gateSvars(const char *value = kAttackedThisCombat)
{
    return {{QStringLiteral("X"), QString::fromLatin1(value)}};
}
} // namespace

TEST(T6GateSvarCompareB, SpellGatesReadBeenAttackedThisCombatForEveryApi)
{
    // Each line is the shape the cards use: a spell that may only be cast in the declare attackers step when you have
    // been attacked. Every one of these APIs raised param:<api>.CheckSVar before the count was readable.
    const char *lines[] = {
        "SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | CheckSVar$ X",
        "SP$ DamageAll | NumDmg$ 1 | ValidCards$ Creature.attacking | CheckSVar$ X",
        "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | CheckSVar$ X",
        "SP$ Destroy | ValidTgts$ Creature.attacking | CheckSVar$ X",
        "SP$ Draw | NumCards$ 1 | CheckSVar$ X",
        "SP$ Effect | CheckSVar$ X",
        "SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | CheckSVar$ X",
        "SP$ PumpAll | ValidCards$ Creature.YouCtrl | CheckSVar$ X",
        "SP$ UntapAll | ValidCards$ Creature.YouCtrl | CheckSVar$ X",
    };
    for (const char *line : lines) {
        const ScriptAbility ability = ScriptAbility::parse(QLatin1String(line));
        const QStringList reasons =
            linkReasons(QLatin1String(line) + QStringLiteral(" | ActivationPhases$ Declare Attackers"), gateSvars());
        EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:%1.CheckSVar").arg(ability.api)))
            << line << ": " << reasons.join(' ').toStdString();
    }
}

TEST(T6GateSvarCompareB, ActivatedGatesReadBeenAttackedThisCombat)
{
    // Proctor of Potential / Kongming's Contraptions shapes: an activated line's gate is measured when it activates.
    for (const char *line : {"AB$ ChangeZone | Cost$ T | Origin$ Graveyard | Destination$ Battlefield | CheckSVar$ X",
                             "AB$ DealDamage | Cost$ T | ValidTgts$ Creature.attacking | NumDmg$ 2 | CheckSVar$ X",
                             "AB$ Draw | Cost$ T | CheckSVar$ X"}) {
        const ScriptAbility ability = ScriptAbility::parse(QLatin1String(line));
        const QStringList reasons =
            linkReasons(QLatin1String(line) + QStringLiteral(" | ActivationPhases$ Declare Attackers"), gateSvars());
        EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:%1.CheckSVar").arg(ability.api)))
            << line << ": " << reasons.join(' ').toStdString();
    }
}

TEST(T6GateSvarCompareB, TheInlineCountIsReadToo)
{
    // CheckSVar$ may name the count itself instead of a face SVar.
    const QString text =
        QStringLiteral("SP$ Destroy | ValidTgts$ Creature | CheckSVar$ ") + QLatin1String(kAttackedThisCombat);
    const QMap<QString, QString> none;
    const QStringList reasons = checkAbilityLink(ScriptAbility::parse(text), false, &none);
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:Destroy.CheckSVar"))) << reasons.join(' ').toStdString();
}

TEST(T6GateSvarCompareB, TheExactCardShapesAreRead)
{
    // Champion's Victory and Assassin's Blade, as printed (made-up face text around the real line).
    EXPECT_FALSE(hasReason(faceReasons(QStringLiteral("Name:Test\nManaCost:no cost\nTypes:Instant\n"
                                                      "A:SP$ ChangeZone | ValidTgts$ Creature.attacking | "
                                                      "Origin$ Battlefield | Destination$ Hand | CheckSVar$ X | "
                                                      "ActivationPhases$ Declare Attackers\n"
                                                      "SVar:X:") +
                                       QLatin1String(kAttackedThisCombat)),
                           QStringLiteral("param:ChangeZone.CheckSVar")));
    EXPECT_FALSE(hasReason(faceReasons(QStringLiteral("Name:Test\nManaCost:no cost\nTypes:Instant\n"
                                                      "A:SP$ Destroy | ValidTgts$ Creature.nonBlack+attacking | "
                                                      "CheckSVar$ X | ActivationPhases$ Declare Attackers\n"
                                                      "SVar:X:") +
                                       QLatin1String(kAttackedThisCombat)),
                           QStringLiteral("param:Destroy.CheckSVar")));
}

TEST(T6GateSvarCompareB, BranchConditionSVarReadsIt)
{
    CardFace face;
    face.svars.insert(QStringLiteral("X"), QLatin1String(kAttackedThisCombat));
    face.svars.insert(QStringLiteral("Side"), QStringLiteral("DB$ Draw | NumCards$ 1"));
    const QStringList reasons = checkAbilityChain(
        face, ScriptAbility::parse(QStringLiteral("DB$ Branch | BranchConditionSVar$ X | TrueSubAbility$ Side")));
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:Branch.BranchConditionSVar")))
        << reasons.join(' ').toStdString();
}

TEST(T6GateSvarCompareB, TheCombatCountIsExactOnlyInTheFirstCombat)
{
    const CountExpr expr = CountExpr::parseAmount(QLatin1String(kAttackedThisCombat), {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    board.viewerId = 1;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no history: stays manual
    auto history = std::make_shared<TurnHistory>();
    board.turnHistory = history;
    history->combatsBegun = 1;
    EXPECT_EQ(expr.evaluate(board), 0);
    history->attackedOpponentsByPlayer[2][1].insert({10, 0});
    history->attackedOpponentsByPlayer[3][1].insert({11, 0});
    EXPECT_EQ(expr.evaluate(board), 1); // attacked once or twice is the same yes
    history->attackedOpponentsByPlayer.clear();
    history->attackedOpponentsByPlayer[2][3].insert({10, 0});
    EXPECT_EQ(expr.evaluate(board), 0); // attacking someone else is not attacking you
    history->attackedOpponentsByPlayer[2][1].insert({10, 0});
    history->attackedOpponentsByPlayer[1][1].insert({12, 0}); // your own attack is not being attacked
    EXPECT_EQ(expr.evaluate(board), 1);
    history->combatsBegun = 2;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // the history cannot tell combat 2 from combat 1
}

TEST(T6GateSvarCompareB, CountsWithNoHistoryStillStayManual)
{
    // Izzet Generatorium: the energy paid or lost this turn is counted since #2814.
    const QMap<QString, QString> energy = {
        {QStringLiteral("X"), QStringLiteral("Count$CountersRemovedThisTurn ENERGY You")}};
    EXPECT_FALSE(hasReason(linkReasons(QStringLiteral("AB$ Draw | Cost$ T | CheckSVar$ X | SVarCompare$ GE4"), energy),
                           QStringLiteral("param:Draw.CheckSVar")));
    // Left manual (the count has no board history to read): counters taken off permanents this turn, and Reset
    // (upkeeps finished this turn).
    const QMap<QString, QString> oil = {
        {QStringLiteral("X"), QStringLiteral("Count$CountersRemovedThisTurn OIL Card.YouCtrl")}};
    EXPECT_TRUE(hasReason(linkReasons(QStringLiteral("AB$ Draw | Cost$ T | CheckSVar$ X | SVarCompare$ GE4"), oil),
                          QStringLiteral("param:Draw.CheckSVar")));
    const QMap<QString, QString> upkeeps = {{QStringLiteral("X"), QStringLiteral("Count$FinishedUpkeepsThisTurn")}};
    EXPECT_TRUE(
        hasReason(linkReasons(QStringLiteral("SP$ UntapAll | ValidCards$ Land.YouCtrl | CheckSVar$ X"), upkeeps),
                  QStringLiteral("param:UntapAll.CheckSVar")));
}

TEST(T6GateSvarCompareB, ScriedOrSurveilledThisTurnIsRead)
{
    // Proctor of Potential: the count now comes from the turn history (see Count$YouScryThisTurn).
    const QMap<QString, QString> scried = {{QStringLiteral("X"), QStringLiteral("Count$YouScryThisTurn/Plus.Y")},
                                           {QStringLiteral("Y"), QStringLiteral("Count$YouSurveilThisTurn")}};
    EXPECT_FALSE(hasReason(linkReasons(QStringLiteral("AB$ ChangeZone | Cost$ W U | Origin$ Graveyard | "
                                                      "Destination$ Battlefield | CheckSVar$ X"),
                                       scried),
                           QStringLiteral("param:ChangeZone.CheckSVar")));
}

TEST(T6GateSvarCompareB, AnUnreadableGateStillRefuses)
{
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$NoSuchThing")}};
    for (const char *line :
         {"SP$ Destroy | ValidTgts$ Creature | CheckSVar$ X",
          "AB$ ChangeZone | Cost$ T | Origin$ Graveyard | Destination$ Battlefield | CheckSVar$ X"}) {
        const ScriptAbility ability = ScriptAbility::parse(QLatin1String(line));
        EXPECT_TRUE(
            hasReason(linkReasons(QLatin1String(line), svars), QStringLiteral("param:%1.CheckSVar").arg(ability.api)))
            << line;
    }
}
