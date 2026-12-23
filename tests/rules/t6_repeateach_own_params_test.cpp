// t6-repeateach-own-params (second pass): RepeatEach header shapes the resolver can plan once the
// earlier link's state is known, and the ones that still name a loop the rules layer can't hand it.
// Scripts are made-up cards unless they are the real shapes quoted from Forge.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

RepeatEachPlan planFor(const QString &header, const QMap<QString, QString> &svars = {})
{
    QMap<QString, QString> all{{"DBA", "DB$ Draw | Defined$ You | NumCards$ 1"}};
    for (auto it = svars.cbegin(); it != svars.cend(); ++it) {
        all.insert(it.key(), it.value());
    }
    return RepeatEachPlan::parse(
        ScriptAbility::parse(QStringLiteral("DB$ RepeatEach | %1 | RepeatSubAbility$ DBA").arg(header)), all);
}

bool reasonContains(const QStringList &reasons, const QString &part)
{
    for (const QString &reason : reasons) {
        if (reason.contains(part)) {
            return true;
        }
    }
    return false;
}

FaceSupport supportOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces[0]);
}

} // namespace

TEST(RepeatEachOwnParamsT6, ChosenCardIsADeferredChosenLoop)
{
    // `DefinedCards$ ChosenCard` is the cards an earlier ChooseCard of the same chain chose. The resolver plans the
    // chooser first, so the loop can be spliced there, like the remembered set.
    const RepeatEachPlan plan = planFor(QStringLiteral("DefinedCards$ ChosenCard"));
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_EQ(plan.over, RepeatEachPlan::Over::DefinedCards);
    EXPECT_TRUE(plan.deferred);
    EXPECT_TRUE(plan.fromChosen);
    EXPECT_FALSE(plan.fromRemembered);
}

TEST(RepeatEachOwnParamsT6, RememberedIsNotAChosenLoop)
{
    const RepeatEachPlan plan = planFor(QStringLiteral("DefinedCards$ Remembered"));
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.fromRemembered);
    EXPECT_FALSE(plan.fromChosen);
}

TEST(RepeatEachOwnParamsT6, ChosenCardLoopReadingTheIterationCardIsSupported)
{
    // The real shape (Magnetic Mountain, Mudslide): each chosen card is the remembered one for its pass, and its
    // controller is the payer.
    const FaceSupport s = supportOf(
        "SP$ RepeatEach | DefinedCards$ ChosenCard | RepeatSubAbility$ UntapEach | SubAbility$ DBCleanup",
        "SVar:UntapEach:DB$ Untap | Defined$ Remembered | UnlessCost$ 4 | UnlessPayer$ RememberedController | "
        "UnlessSwitched$ True | ShowCurrentCard$ Remembered\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

TEST(RepeatEachOwnParamsT6, ChosenCardWithChooseOrderStaysManual)
{
    // Ordering the chosen cards would need a second prompt over a list the resolver reads as one set.
    const RepeatEachPlan plan = planFor(QStringLiteral("DefinedCards$ ChosenCard | ChooseOrder$ True"));
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(reasonContains(plan.reasons, QStringLiteral("param:RepeatEach.ChooseOrder:targeted")))
        << plan.reasons.join(",").toStdString();
}

TEST(RepeatEachOwnParamsT6, ChosenCardWithACardAmountStaysManual)
{
    // An amount that reads the iteration card itself needs the card's power worked out per pass; the chosen splice
    // only frames the card.
    const RepeatEachPlan plan = planFor(
        QStringLiteral("DefinedCards$ ChosenCard"),
        {{QStringLiteral("DBA"), QStringLiteral("DB$ LoseLife | Defined$ RememberedController | LifeAmount$ X")},
         {QStringLiteral("X"), QStringLiteral("Remembered$CardPower")}});
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(reasonContains(plan.reasons, QStringLiteral("param:RepeatEach.DefinedCards:targeted-card-stat")))
        << plan.reasons.join(",").toStdString();
}

TEST(RepeatEachOwnParamsT6, LoopSourcesTheResolverCannotPlanStayManual)
{
    // Each names a different loop set or asks the RepeatEach itself to target: the resolver has no pass list for it.
    for (const char *header : {"RepeatPlayers$ You",
                               "RepeatPlayers$ NonOpponent",
                               "RepeatPlayers$ Player.YourTeam",
                               "RepeatPlayers$ Targeted",
                               "RepeatPlayers$ TargetedAndYou",
                               "RepeatPlayers$ TargetedController",
                               "RepeatPlayers$ ImprintedOwner",
                               "RepeatPlayers$ RememberedController",
                               "RepeatPlayers$ .Chosen",
                               "RepeatPlayers$ Opponent.LostLifeThisTurn",
                               "RepeatPlayers$ OppNonRememberedController",
                               "RepeatPlayers$ Player.Allies",
                               "RepeatPlayers$ Player.HasCardsInHand_Card_LTX",
                               "RepeatPlayers$ TriggeredAttackedTarget",
                               "RepeatTypesFrom$ Card",
                               "RepeatCards$ Creature | Zone$ Ante",
                               "RepeatPlayers$ Player | RepeatSpellAbilities$ Spell.OppCtrl",
                               "RepeatPlayers$ Player | RepeatTargeted$ True",
                               "RepeatPlayers$ Player | AmountFromVotes$ True",
                               "RepeatPlayers$ Player | NextTurnForEachPlayer$ True"}) {
        const RepeatEachPlan plan = planFor(QString::fromLatin1(header));
        EXPECT_FALSE(plan.isSupported()) << header;
    }
}

TEST(RepeatEachOwnParamsT6, AnOptionalPassPerPlayerIsPlanned)
{
    // Each player is asked about their own pass (#2700).
    const RepeatEachPlan plan = planFor(QStringLiteral("RepeatPlayers$ Player | RepeatOptionalForEachPlayer$ True"));
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.optionalForEachPlayer);
}

TEST(RepeatEachOwnParamsT6, NestedRepeatEachStaysManual)
{
    const RepeatEachPlan plan = RepeatEachPlan::parse(
        ScriptAbility::parse(QStringLiteral("DB$ RepeatEach | DefinedCards$ ChosenCard | RepeatSubAbility$ DBNest")),
        {{QStringLiteral("DBNest"),
          QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBDraw")},
         {QStringLiteral("DBDraw"), QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 1")}});
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("param:RepeatEach.nested")))
        << plan.reasons.join(",").toStdString();
}
