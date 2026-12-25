// T8-599: loop amounts and remembered objects in loops. A ChangeZone's ChangeNum$ that counts exactly the cards the
// link itself picks from is only a cap: the chooser sees their own hand (or graveyard), so the pass plans the link
// with no cap instead of baking the count. Scripts are the real card shapes, not card names.

#include <QMap>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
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

TEST(T8_599LoopAmounts, ATemptingWurmsChangeNumIsTheCapOfItsOwnHandPick)
{
    // Tempting Wurm: each opponent may put any number of artifact, creature, enchantment and/or land cards from
    // their hand onto the battlefield. X counts exactly those alternatives of that player's hand.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | "
                "ChangeType$ Artifact,Creature,Enchantment,Land | DefinedPlayer$ Remembered | ChangeNum$ X"},
        {"X", "Count$ValidHand Artifact.RememberedPlayerCtrl,Creature.RememberedPlayerCtrl,"
              "Enchantment.RememberedPlayerCtrl,Land.RememberedPlayerCtrl"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.amounts.isEmpty()) << "the count is a cap, nothing is baked";
    const QList<ScriptAbility> chain = plan.instantiate(2, [](const QString &) { return 1; });
    EXPECT_EQ(chain.first().param("ChangeNum"), "All") << "the pick is planned with no cap";
    EXPECT_EQ(chain.first().param("DefinedPlayer"), "RepeatEachPlayer:2");
}

TEST(T8_599LoopAmounts, AWorldsWithinWorldsChangeNumIsTheCapOfItsOwnHandPick)
{
    // Worlds Within Worlds: each player may put any number of creature cards from their hand onto the battlefield.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ ChangeZone | DefinedPlayer$ Remembered | Origin$ Hand | Destination$ Battlefield | "
                "ChangeType$ Creature | ChangeNum$ X"},
        {"X", "Count$ValidHand Creature.RememberedPlayerCtrl"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.amounts.isEmpty());
    EXPECT_EQ(plan.instantiate(1, [](const QString &) { return 0; }).first().param("ChangeNum"), "All");
}

TEST(T8_599LoopAmounts, AGraveSiftersChangeNumIsTheCapOfItsOwnGraveyardPick)
{
    // Grave Sifter: each player chooses a creature type and returns any number of cards of that type from their
    // graveyard to their hand. The chosen type stays in ChangeType$, read per pass.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ ChooseType | Defined$ Player.IsRemembered | Type$ Creature | SubAbility$ DBB"},
        {"DBB", "DB$ ChangeZone | ChangeType$ Card.RememberedPlayerCtrl+ChosenType | Hidden$ True | "
                "Origin$ Graveyard | Destination$ Hand | DefinedPlayer$ Remembered | Chooser$ Remembered | "
                "ChangeNum$ X"},
        {"X", "Count$ValidGraveyard Card.RememberedPlayerCtrl+ChosenType"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.amounts.isEmpty());
    const QList<ScriptAbility> chain = plan.instantiate(3, [](const QString &) { return 0; });
    const auto pick = std::find_if(chain.cbegin(), chain.cend(),
                                   [](const ScriptAbility &sub) { return sub.api == QLatin1String("ChangeZone"); });
    ASSERT_NE(pick, chain.cend());
    EXPECT_EQ(pick->param("ChangeNum"), "All");
    EXPECT_EQ(pick->param("ChangeType"), "Card.RememberedPlayerCtrl+ChosenType");
}

TEST(T8_599LoopAmounts, ACountOfSomethingElseKeepsTheReason)
{
    // Wizard-style: the type words of the count are not the pick's own, so the number is not a cap.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                "DefinedPlayer$ Remembered | ChangeNum$ X"},
        {"X", "Count$ValidHand Land.RememberedPlayerCtrl"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains("repeat:ChangeZone.ChangeNum.expr")) << plan.reasons.join(",").toStdString();
}

TEST(T8_599LoopAmounts, ACountWithMathKeepsTheReason)
{
    const QMap<QString, QString> svars{
        {"DBA", "DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                "DefinedPlayer$ Remembered | ChangeNum$ X"},
        {"X", "Count$ValidHand Creature.RememberedPlayerCtrl/Times.2"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains("repeat:ChangeZone.ChangeNum.expr")) << plan.reasons.join(",").toStdString();
}

TEST(T8_599LoopAmounts, ACountOfAnotherPlayerKeepsTheReason)
{
    // DefinedPlayer$ You: the count is not of the player the pick belongs to.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                "DefinedPlayer$ You | ChangeNum$ X"},
        {"X", "Count$ValidHand Creature.RememberedPlayerCtrl"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains("repeat:ChangeZone.ChangeNum.expr")) << plan.reasons.join(",").toStdString();
}
