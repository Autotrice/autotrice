// t8-665: choice values read from defined objects. Grave Consequences-shaped chain: each player picks a number up to
// their own graveyard's size, then picks that many cards of it; picking changes no card, so the bound is stable.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QMap<QString, QString> graveSvars()
{
    return {
        {"DBChooseNum", "DB$ ChooseNumber | Defined$ Player.IsRemembered | Min$ 0 | Max$ X | SubAbility$ DBChooseCard"},
        {"DBChooseCard",
         "DB$ ChooseCard | Defined$ Player.IsRemembered | Amount$ Y | Choices$ Card.RememberedPlayerCtrl "
         "| ChoiceZone$ Graveyard | Mandatory$ True | RememberChosen$ True"},
        {"DBExile", "DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Graveyard | Destination$ Exile | "
                    "SubAbility$ DBRepeat"},
        {"DBRepeat", "DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBLoseLife | SubAbility$ DBDraw"},
        {"DBLoseLife", "DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X"},
        {"DBDraw", "DB$ Draw"},
        {"X", "Count$ValidGraveyard Card.RememberedPlayerCtrl"},
        {"Y", "Count$ChosenNumber"},
    };
}
} // namespace

TEST(T8_665Choices, AGraveyardBoundChosenByEachPlayerIsStableThroughThePick)
{
    const QMap<QString, QString> svars = graveSvars();
    const RepeatEachPlan plan = RepeatEachPlan::parse(
        ScriptAbility::parse(
            "SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChooseNum | SubAbility$ DBExile"),
        svars);
    EXPECT_FALSE(plan.reasons.contains(QStringLiteral("repeat:ChooseNumber.Max.after-iteration")))
        << plan.reasons.join(",").toStdString();
}

TEST(T8_665Choices, AnIterationLinkThatMovesGraveyardCardsStillBlocksTheBound)
{
    QMap<QString, QString> svars = graveSvars();
    svars.insert("DBChooseCard", "DB$ ChangeZone | Defined$ Player.IsRemembered | Origin$ Graveyard | "
                                 "Destination$ Exile | ChangeType$ Card.RememberedPlayerCtrl");
    const RepeatEachPlan plan = RepeatEachPlan::parse(
        ScriptAbility::parse(
            "SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChooseNum | SubAbility$ DBExile"),
        svars);
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:ChooseNumber.Max.after-iteration")))
        << plan.reasons.join(",").toStdString();
}
