/** @file fix_2451_second_sacrifice_test.cpp
 *  @brief #2451: a RepeatEach over players is planned before any pass runs and never pauses, so the server can't ask a
 *         player to sacrifice once their board has changed in the loop, or to discard once their hand has. The check
 *         keeps those loops manual and still accepts the ones the server runs. Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

const QString kSacCreature = QStringLiteral("DB$ Sacrifice | Defined$ Player.IsRemembered | SacValid$ Creature");
const QString kSacLand = QStringLiteral("DB$ Sacrifice | Defined$ Player.IsRemembered | SacValid$ Land");
const QString kDiscard = QStringLiteral("DB$ Discard | Defined$ Player.IsRemembered | NumCards$ 1 | Mode$ TgtChoose");
const QString kToken = QStringLiteral("DB$ Token | TokenOwner$ Remembered | TokenAmount$ 1 | TokenScript$ c_1_1_g_cat");

/// The reasons the support check gives for a loop over all players that runs @p first, then @p second.
QStringList reasonsFor(const QString &first, const QString &second = {}, QMap<QString, QString> svars = {})
{
    svars.insert("DBFirst", second.isEmpty() ? first : first + " | SubAbility$ DBSecond");
    if (!second.isEmpty()) {
        svars.insert("DBSecond", second);
    }
    const auto loop = rules::ScriptAbility::parse("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBFirst");
    return rules::checkAbilityLink(loop, false, &svars);
}

/// The reasons the support check gives for a whole made-up sorcery with these script lines.
QStringList spellReasons(const QString &lines)
{
    const auto script = rules::CardScript::parse("Name:Test Loop\nManaCost:R\nTypes:Sorcery\n" + lines);
    const auto support = rules::checkSupport(script.faces.first());
    return support.abilities.isEmpty() ? QStringList{"no ability"} : support.abilities.first().reasons;
}

} // namespace

TEST(Fix2451SecondSacrifice, ASecondSacrificeByTheSamePlayerStaysManual)
{
    EXPECT_EQ(reasonsFor(kSacCreature, kSacLand), QStringList{"prompt:after-sacrifice"});
}

TEST(Fix2451SecondSacrifice, ASacrificeAfterTokensStaysManual)
{
    EXPECT_EQ(reasonsFor(kToken, kSacCreature), QStringList{"prompt:after-token"});
}

TEST(Fix2451SecondSacrifice, TokensAfterTheSacrificeStopTheNextPass)
{
    // The server doesn't track whose board a Token changes, so the next player can't be asked.
    EXPECT_EQ(reasonsFor(kSacCreature, kToken), QStringList{"prompt:after-token"});
    const QMap<QString, QString> half{{"Y", "Count$Valid Creature.RememberedPlayerCtrl/HalfUp"}};
    EXPECT_EQ(reasonsFor(kSacCreature + " | Amount$ Y", kToken, half),
              QStringList{"repeat:Sacrifice.Amount.after-iteration"});
}

TEST(Fix2451SecondSacrifice, ASecondDiscardByTheSamePlayerStaysManual)
{
    EXPECT_EQ(reasonsFor(kDiscard, kDiscard), QStringList{"prompt:after-discard"});
}

TEST(Fix2451SecondSacrifice, OnePickOfEachKindIsStillAccepted)
{
    EXPECT_EQ(reasonsFor(kSacCreature), QStringList());
    EXPECT_EQ(reasonsFor(kDiscard), QStringList());
    EXPECT_EQ(reasonsFor(kDiscard, kSacCreature), QStringList()); // the discard changes a hand, not the board
    EXPECT_EQ(reasonsFor(kSacCreature, kDiscard), QStringList());
    EXPECT_EQ(reasonsFor(kDiscard, kToken), QStringList());
}

TEST(Fix2451SecondSacrifice, ASacrificeAfterACountThatChangesNoBoardIsStillAccepted)
{
    // The creature count is read before the pass and the life loss leaves the board alone.
    const QMap<QString, QString> creatures{{"X", "Count$Valid Creature.RememberedPlayerCtrl"}};
    EXPECT_EQ(reasonsFor("DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X", kSacCreature, creatures),
              QStringList());
}

TEST(Fix2451SecondSacrifice, ADiscardThatAsksNobodyIsStillAccepted)
{
    // The server picks the whole hand when the step runs.
    EXPECT_EQ(reasonsFor(kDiscard, "DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand"), QStringList());
}

TEST(Fix2451SecondSacrifice, ALaterLinkWithItsOwnConditionIsStillAccepted)
{
    // Natural Balance: a player with too few lands searches after the sacrifice link. When nobody does, every
    // sacrifice runs, so the card keeps its support.
    const QMap<QString, QString> lands{{"L", "Count$Valid Land.RememberedPlayerCtrl"}};
    EXPECT_FALSE(reasonsFor(kSacLand, kToken + " | ConditionCheckSVar$ L | ConditionSVarCompare$ LT5", lands)
                     .contains("prompt:after-token"));
}

TEST(Fix2451SecondSacrifice, ALoopThatSacrificesAfterTheSpellChangedTheBoardStaysManual)
{
    // Omen of Fire: the Islands go back to hand before the loop, and the server refuses the loop after that.
    const QString loop = "SVar:DBLoop:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSac\n"
                         "SVar:DBSac:DB$ Sacrifice | Defined$ Player.IsRemembered | Amount$ X | SacValid$ Creature\n"
                         "SVar:X:Count$Valid Permanent.White+RememberedPlayerCtrl\n";
    const QString bounce =
        "A:SP$ ChangeZoneAll | ChangeType$ Island | Origin$ Battlefield | Destination$ Hand | SubAbility$ DBLoop\n";
    EXPECT_TRUE(spellReasons(bounce + loop).contains("prompt:after-changezoneall"));
    // Losing life first leaves the board alone.
    EXPECT_EQ(spellReasons("A:SP$ LoseLife | Defined$ You | LifeAmount$ 1 | SubAbility$ DBLoop\n" + loop),
              QStringList());
    // Vona's Hunger: the sacrifice before the loop has the opposite condition, so only one of them runs.
    const QString vona = "A:SP$ Sacrifice | SacValid$ Creature | Defined$ Player.Opponent | ConditionCheckSVar$ B | "
                         "ConditionSVarCompare$ EQ0 | SubAbility$ DBLoop\n"
                         "SVar:B:Count$Blessing.1.0\n";
    QString gatedLoop = loop;
    gatedLoop.replace("RepeatPlayers$ Player", "RepeatPlayers$ Opponent | ConditionCheckSVar$ B | "
                                               "ConditionSVarCompare$ EQ1");
    gatedLoop.replace("Permanent.White", "Creature.White");
    EXPECT_FALSE(spellReasons(vona + gatedLoop).join(',').contains("prompt:after"));
}
