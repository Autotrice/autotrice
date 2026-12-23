// T8-265 (part 4): sub-ability keys of a loop body, and remembered card stats as amounts. A RepeatEach body
// that branches (FlipCoin heads/win, ImmediateTrigger execute) or reads a static named by an Effect must be judged
// by what the branch or static reads, not as an amount of the link that names it. Scripts are card shapes, not
// card names.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/repeat_each.h>

using namespace rules;

namespace
{

RepeatEachPlan planOf(const QString &repeat, const QMap<QString, QString> &svars)
{
    return RepeatEachPlan::parse(ScriptAbility::parse(repeat), svars);
}

const QString kPlayers = QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA");

} // namespace

TEST(T8_265ForEachBranches, AFlipCoinsWinBranchIsWalked)
{
    // Fighting Chance: for each blocking creature, flip a coin; on a win the creature's damage is prevented.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ FlipCoin | WinSubAbility$ DBB"},
        {"DBB", "DB$ Effect | ReplacementEffects$ RPrevent | RememberObjects$ Remembered | ExileOnMoved$ Battlefield"},
        {"RPrevent", "Event$ DamageDone | Prevent$ True | IsCombat$ True | ValidSource$ Card.IsRemembered"},
    };
    const RepeatEachPlan plan =
        planOf("SP$ RepeatEach | RepeatCards$ Creature.blocking | Zone$ Battlefield | RepeatSubAbility$ DBA", svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(T8_265ForEachBranches, AFlipCoinsHeadsBranchIsWalked)
{
    // Pandora's Box: each player flips; on heads they copy the chosen card, controlled by the pass player.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ FlipCoin | NoCall$ True | HeadsSubAbility$ DBB"},
        {"DBB", "DB$ CopyPermanent | Defined$ ChosenCard | Controller$ Remembered"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(T8_265ForEachBranches, AnImmediateTriggersExecuteChainIsWalked)
{
    // Nihiloor: tap a creature, then the reflexive trigger gains control of a creature of the pass player.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ Tap | Defined$ ChosenCard | SubAbility$ DBB"},
        {"DBB", "DB$ ImmediateTrigger | RememberObjects$ ChosenCard & Player.IsRemembered | "
                "ConditionDefined$ ChosenCard | ConditionPresent$ Card | ConditionCompare$ GE1 | "
                "Execute$ TrigGainControl"},
        {"TrigGainControl", "DB$ GainControl | ValidTgts$ Creature.powerLEX+ControlledBy DelayTriggerRemembered"},
    };
    const RepeatEachPlan plan =
        planOf("DB$ RepeatEach | RepeatPlayers$ Player.Opponent | RepeatSubAbility$ DBA", svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(T8_265ForEachBranches, AGainLifeAmountOfThePassCardsPowerIsRead)
{
    // Luminate Primordial: each opponent gains life equal to the power of the creature exiled for them.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ GainLife | Defined$ RememberedController | LifeAmount$ TgtPower"},
        {"TgtPower", "RememberedLKI$CardPower"},
    };
    const RepeatEachPlan plan = planOf("DB$ RepeatEach | DefinedCards$ Targeted | RepeatSubAbility$ DBA", svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(T8_265ForEachBranches, AGainLifeAmountOfThePassPlayersRememberedManaValueIsRead)
{
    // Seeds of Innocence: the controller of each destroyed artifact gains life equal to its mana value.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ GainLife | Defined$ Player.IsRemembered | LifeAmount$ X"},
        {"X", "RememberedLKI$Valid Card.RememberedPlayerCtrl$CardManaCost"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(T8_265ForEachBranches, ALoseLifeAmountOfThePassPlayersRememberedManaValueIsRead)
{
    // Keen Duelist: each player loses life equal to the mana value of the card the other revealed. The count lists
    // the pass player's library with a filter and a property, which CountExpr only reads for the caster's own
    // library (count:ValidLibrary): carried to the next part.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X"},
        {"X", "Count$ValidLibrary Card.IsRemembered+!RememberedPlayerCtrl$CardManaCost"},
    };
    const CountExpr expr = CountExpr::parseAmount(QStringLiteral("X"), svars);
    EXPECT_FALSE(expr.isSupported());
    EXPECT_TRUE(expr.unsupported.contains(QStringLiteral("count:ValidLibrary")))
        << expr.unsupported.join(",").toStdString();
}

TEST(T8_265ForEachBranches, AStaticNamedByAnEffectIsNotAnAmount)
{
    // Raging River: each Effect hosts a CantBlockBy static over the pass player's creatures.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ Effect | EffectOwner$ Remembered | Name$ Left | StaticAbilities$ DBCantBlock | "
                "ImprintOnHost$ True | Duration$ UntilEndOfCombat | SubAbility$ DBB"},
        {"DBB", "DB$ Effect | EffectOwner$ Remembered | Name$ Right | StaticAbilities$ DBCantBlock | "
                "ImprintOnHost$ True | Duration$ UntilEndOfCombat"},
        {"DBCantBlock", "Mode$ CantBlockBy | ValidAttacker$ Creature.IsRemembered | "
                        "ValidBlocker$ Creature.withoutFlying+!IsImprinted+YouCtrl"},
    };
    const RepeatEachPlan plan = planOf("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA", svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}
