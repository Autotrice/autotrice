/** @file repeat_each_choose_controlledby_test.cpp
 *  @brief RepeatEach over players: `ChooseCard | ControlledByPlayer$ Remembered` rewrites to the iteration player's
 *         ChoiceController; other controllers (Chooser, Left, Right, You) refuse.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>

namespace
{

rules::RepeatEachPlan planFor(const QString &choose)
{
    const QMap<QString, QString> svars{{"DBA", choose}};
    return rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA"), svars);
}

} // namespace

TEST(RepeatEachChooseControlledBy, RememberedBecomesTheIterationPlayersCards)
{
    const auto plan = planFor("DB$ ChooseCard | Defined$ You | Choices$ Creature | ControlledByPlayer$ Remembered | "
                              "ChoiceTitle$ Choose a creature this player controls | Mandatory$ True | Reveal$ True | "
                              "ImprintChosen$ True");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    const auto chain = plan.instantiate(4, [](const QString &) { return 0; });
    EXPECT_EQ(chain.first().param("ChoiceController"), "RepeatEachPlayer:4");
    EXPECT_FALSE(chain.first().has("ControlledByPlayer"));
    EXPECT_EQ(chain.first().param("Defined"), "You");
}

TEST(RepeatEachChooseControlledBy, PlayerIsRememberedFormAndChooseEachAreAccepted)
{
    const auto plan = planFor("DB$ ChooseCard | Defined$ You | Choices$ Permanent.nonLand | ChooseEach$ Artifact & "
                              "Creature | ControlledByPlayer$ Player.IsRemembered | RememberChosen$ True | Mandatory$ True");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_EQ(plan.instantiate(1, [](const QString &) { return 0; }).first().param("ChoiceController"),
              "RepeatEachPlayer:1");
}

TEST(RepeatEachChooseControlledBy, OtherControllersRefuse)
{
    for (const char *who : {"Chooser", "Left", "Right", "You", "Remembered.Opponent"}) {
        const auto plan = planFor(QString("DB$ ChooseCard | Defined$ You | Choices$ Creature | ControlledByPlayer$ %1 | "
                                          "Mandatory$ True")
                                      .arg(who));
        EXPECT_FALSE(plan.isSupported()) << who;
    }
}
