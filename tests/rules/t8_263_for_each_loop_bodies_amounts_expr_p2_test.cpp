// T8-263 (part 2): per-iteration amounts whose value comes through an SVar. A pass over players reads
// PlayerCountRemembered$ stats (life, library), the condition gates, the remembered set its own links fill, and the
// remembered/LKI amounts its effects consume. Scripts are made-up card shapes, not card names.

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

TEST(T8_263ForEachAmounts, APlayerStatNamedByAnSVarIsBaked)
{
    // Dire Fleet Ravager: each player loses a third of their life, rounded up.
    const RepeatEachPlan plan =
        planOf(kPlayers, {
                             {"DBA", "DB$ LoseLife | LifeAmount$ CntLife | Defined$ Player.IsRemembered"},
                             {"CntLife", "PlayerCountRemembered$LifeTotal/ThirdUp"},
                         });
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_EQ(plan.amounts.first().stat, "LifeTotal");
    EXPECT_EQ(plan.amounts.first().round, "ThirdUp");
    const QList<ScriptAbility> chain =
        plan.instantiate(2, [](const QString &name) { return name == QLatin1String("LifeTotal") ? 10 : -1; });
    EXPECT_EQ(chain.first().param("LifeAmount"), "4") << "a third of 10, rounded up";
}

TEST(T8_263ForEachAmounts, APlayerStatWrittenOnTheLinkIsBaked)
{
    // Skull Storm: each opponent loses half their life, rounded up.
    const RepeatEachPlan plan = planOf(
        kPlayers, {{"DBA", "DB$ LoseLife | Defined$ Remembered | LifeAmount$ PlayerCountRemembered$LifeTotal/HalfUp"}});
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_EQ(plan.amounts.first().stat, "LifeTotal");
    const QList<ScriptAbility> chain =
        plan.instantiate(2, [](const QString &name) { return name == QLatin1String("LifeTotal") ? 10 : -1; });
    EXPECT_EQ(chain.first().param("LifeAmount"), "5") << "half of 10, rounded up";
}

TEST(T8_263ForEachAmounts, AConditionOnThePassPlayersRememberedCardsIsRead)
{
    // Kroxa, Titan of Death's Hunger: lose 3 life unless you discarded a nonland card.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ LoseLife | LifeAmount$ 3 | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | "
                "Defined$ Player.IsRemembered"},
        {"X", "Remembered$Valid Card.nonLand+RememberedPlayerOwn"},
    };
    const RepeatEachPlan plan =
        planOf("DB$ RepeatEach | RepeatPlayers$ Player.Opponent | RepeatSubAbility$ DBA", svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(T8_263ForEachAmounts, AConditionOnThePassPlayersRememberedCreaturesIsRead)
{
    // Strongarm Tactics: lose 4 life unless you discarded a creature card.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ LoseLife | LifeAmount$ 4 | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | "
                "Defined$ Player.IsRemembered"},
        {"X", "Remembered$Valid Creature.RememberedPlayerCtrl"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(T8_263ForEachAmounts, ARememberedLkiPowerIsAnAmount)
{
    // Oversimplify: a counter for the total power of the creatures the pass player controlled that were exiled.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ Token | TokenScript$ gu_0_0_fractal | TokenOwner$ Player.IsRemembered | ImprintTokens$ True | "
                "SubAbility$ DBB"},
        {"DBB", "DB$ PutCounter | Defined$ Imprinted | CounterType$ P1P1 | CounterNum$ X | "
                "Placer$ Player.IsRemembered | SubAbility$ DBC"},
        {"DBC", "DB$ Cleanup | ClearImprinted$ True"},
        {"X", "RememberedLKI$Valid Card.RememberedPlayerCtrl$CardPower"},
    };
    const RepeatEachPlan plan =
        planOf("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA | SubAbility$ DBD", svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(T8_263ForEachAmounts, AManaAmountFromTheRememberedSetIsLeftToTheResolver)
{
    // Organ Harvest: one black mana for each creature sacrificed this way.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ Sacrifice | Defined$ Remembered | Amount$ SacX | SacValid$ Creature | "
                "RememberSacrificed$ True | Optional$ True | SubAbility$ DBB"},
        {"DBB", "DB$ Mana | Produced$ B | Amount$ ManaX | SubAbility$ DBC"},
        {"DBC", "DB$ Cleanup | ClearRemembered$ True"},
        {"SacX", "Count$Valid Creature"},
        {"ManaX", "Remembered$Amount/Twice"},
    };
    const RepeatEachPlan plan = planOf("SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA", svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}
TEST(T8_263ForEachAmounts, TheCountFormsTheCardsReadAreSupported)
{
    // The count text Kroxa, Strongarm Tactics and Oversimplify pass to the amount reader, directly and through the
    // SVar name the script writes on the link.
    const QList<QPair<QString, QMap<QString, QString>>> forms = {
        {"Remembered$Valid Card.nonLand+RememberedPlayerOwn", {}},
        {"Remembered$Valid Creature.RememberedPlayerCtrl", {}},
        {"RememberedLKI$Valid Card.RememberedPlayerCtrl$CardPower", {}},
        {"Remembered$Amount/Twice", {}},
        {"X", {{"X", "Remembered$Valid Card.nonLand+RememberedPlayerOwn"}}},
        {"X", {{"X", "RememberedLKI$Valid Card.RememberedPlayerCtrl$CardPower"}}},
    };
    for (const auto &[text, svars] : forms) {
        const CountExpr expr = CountExpr::parseAmount(text, svars);
        EXPECT_TRUE(expr.isSupported()) << text.toStdString() << ": " << expr.unsupported.join(",").toStdString();
    }
}

TEST(T8_263ForEachAmounts, ALibraryCountOfThePassPlayerIsAnAmount)
{
    // Singularity Rupture: each targeted player mills half their library, rounded down.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ Mill | Defined$ Remembered | NumCards$ X"},
        {"X", "Count$ValidLibrary Card.RememberedPlayerOwn/HalfDown"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}
