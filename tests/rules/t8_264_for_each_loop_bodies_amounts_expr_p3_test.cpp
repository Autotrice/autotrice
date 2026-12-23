// T8-264 (part 3): per-iteration amounts read through an SVar, the branch side of a pass body, and the
// ChooseNumber bound. A pass over players reads the pass player's hand and graveyard counts and the remembered
// cards its own links leave behind. Scripts are made-up card shapes, not card names.

#include <QMap>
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

TEST(T8_264ForEachAmounts, ABranchSideKeyNamesASubAbilityNotAnAmount)
{
    // Psychic Battle: the branch arms are links the Branch runs, judged by the Branch's own check; a side whose
    // chain mentions a remembered value must not be read as a per-pass amount.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ Branch | BranchConditionSVar$ NumRememberedCard | TrueSubAbility$ DBCheckImprinted"},
        {"DBCheckImprinted", "DB$ Branch | BranchConditionSVar$ NumImprintedCard | TrueSubAbility$ DBCompareCMC | "
                             "FalseSubAbility$ DBImprint"},
        {"DBCompareCMC", "DB$ Branch | BranchConditionSVar$ CMCRememberedCard | BranchConditionSVarCompare$ "
                         "GTCMCImprintedCard | TrueSubAbility$ DBImprintForget | FalseSubAbility$ DBCompareCMC2"},
        {"CMCRememberedCard", "Remembered$CardManaCost"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(T8_264ForEachAmounts, AChooseNumberMaxIsThePassPlayersGraveyardCount)
{
    // Grave Consequences: each player may exile any number of cards from their graveyard.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ ChooseNumber | Defined$ Player.IsRemembered | Min$ 0 | Max$ X"},
        {"X", "Count$ValidGraveyard Card.RememberedPlayerCtrl"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_TRUE(plan.amounts.first().count);
    const QList<ScriptAbility> chain = plan.instantiate(2, [](const QString &) { return 1; });
    EXPECT_EQ(chain.first().param("Max"), "1") << "the count is baked into the bound";
}

TEST(T8_264ForEachAmounts, ARememberedLastKnownChangeNumAndGate)
{
    // Winds of Abandon: the exiled creature's controller searches for one basic land.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land.Basic | "
                "ChangeNum$ X | DefinedPlayer$ Player.IsRemembered | ConditionCheckSVar$ X | "
                "ConditionSVarCompare$ GE1"},
        {"X", "RememberedLKI$Valid Card.RememberedPlayerCtrl"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(T8_264ForEachAmounts, AHandCountOfThePassPlayerThatCapsItsOwnPickIsPlannedWithoutACap)
{
    // Worlds Within Worlds (also Tempting Wurm): any number of matching cards from that hand. The count is exactly
    // the link's own candidate pool, so it only caps the pick: the chooser sees their own hand and the link is
    // planned with no cap (T8-599). A filtered hand count that is not the pick's own stays manual.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Land | "
                "DefinedPlayer$ Player.IsRemembered | ChangeNum$ X"},
        {"X", "Count$ValidHand Land.RememberedPlayerCtrl"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.amounts.isEmpty());
    EXPECT_EQ(plan.instantiate(2, [](const QString &) { return 0; }).first().param("ChangeNum"), "All");
}

TEST(T8_264ForEachAmounts, AManaCostSumOverTheRememberedLibraryCardsStaysManual)
{
    // Keen Duelist / Parker Luck: lose life equal to the mana value of the card the other player revealed. The
    // sum runs over cards in every player's library, but the board lists only the caster's library.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X"},
        {"X", "Count$ValidLibrary Card.IsRemembered+!RememberedPlayerCtrl$CardManaCost"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains("repeat:LoseLife.LifeAmount.expr")) << plan.reasons.join(",").toStdString();
}

TEST(T8_264ForEachAmounts, APassCountsItsPlayersLifeHandAndCreatures)
{
    // Pox: lose a third of your life, discard a third of your hand, then sacrifice a third of your creatures,
    // each rounded up. Every amount comes through an SVar.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ LoseLife | LifeAmount$ A | Defined$ Player.IsRemembered | SubAbility$ DBB"},
        {"DBB", "DB$ Discard | NumCards$ C | Defined$ Player.IsRemembered | Mode$ TgtChoose | SubAbility$ DBC"},
        {"DBC", "DB$ Sacrifice | SacValid$ Creature | Amount$ E | Defined$ Player.IsRemembered"},
        {"A", "PlayerCountRemembered$LifeTotal/ThirdUp"},
        {"C", "PlayerCountRemembered$CardsInHand/ThirdUp"},
        {"E", "PlayerCountRemembered$Valid Creature.RememberedPlayerCtrl/ThirdUp"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_EQ(plan.amounts.size(), 3);
}

TEST(T8_264ForEachAmounts, ALandCountAfterACreatureSacrificeStaysManual)
{
    // Pox's last link: a sacrifice writes every fact in the shared table, so a later count of lands is refused as
    // .after-iteration even though a creature sacrifice cannot change the land count.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ Sacrifice | SacValid$ Creature | Amount$ E | Defined$ Player.IsRemembered | SubAbility$ DBB"},
        {"DBB", "DB$ Sacrifice | SacValid$ Land | Amount$ G | Defined$ Player.IsRemembered"},
        {"E", "PlayerCountRemembered$Valid Creature.RememberedPlayerCtrl/ThirdUp"},
        {"G", "PlayerCountRemembered$Valid Land.RememberedPlayerCtrl/ThirdUp"},
    };
    const RepeatEachPlan plan = planOf(kPlayers, svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains("repeat:Sacrifice.Amount.after-iteration"))
        << plan.reasons.join(",").toStdString();
}
