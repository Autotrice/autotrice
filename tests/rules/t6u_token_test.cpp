// T6U-TOKEN: the Token parameters the long tail still blocked. A `ValidTgts$` is read when the token's computed
// `TokenAmount$` / `TokenPower$` / `TokenToughness$` counts the target (Ferrafor, Wreck Hunter, Call the Coppercoats),
// and a `RememberTokens$` chain may hand the new tokens to a later `Goad$` or `AlterAttribute$` link. Scripts are
// made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QString reasons(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const auto &a : s.abilities) {
        all.append(a.reasons);
    }
    return all.join(QStringLiteral(","));
}
} // namespace

TEST(T6uToken, ValidTgtsIsReadWhenTheAmountCountsTheTarget)
{
    // Ferrafor, Young Yew: "create a number of 1/1 green Saproling tokens equal to the number of counters among
    // creatures target player controls."
    const QString ferrafor = reasons("SP$ Token | TokenScript$ g_1_1_saproling | ValidTgts$ Player | TokenOwner$ You | "
                                     "TokenAmount$ Count$Valid Creature.ControlledBy TargetedPlayer$CardCounters.ALL");
    EXPECT_FALSE(ferrafor.contains(QStringLiteral("token-param:Token.ValidTgts"))) << ferrafor.toStdString();
    // Call the Coppercoats: X is the number of creatures those opponents control. Its many targets stay a reason of
    // their own (targets:many), so only the Token one is checked here.
    const QString coppercoats =
        reasons("SP$ Token | TokenScript$ w_1_1_human_soldier | ValidTgts$ Opponent | TargetMin$ 0 | "
                "TargetMax$ MaxTargets | TokenOwner$ You | TokenAmount$ X",
                "SVar:X:Count$Valid Creature.TargetedPlayerCtrl\n");
    EXPECT_FALSE(coppercoats.contains(QStringLiteral("token-param:Token.ValidTgts"))) << coppercoats.toStdString();
    // Wreck Hunter: X counts a graveyard of the chosen player.
    const QString wreckHunter =
        reasons("SP$ Token | TokenScript$ c_a_powerstone | ValidTgts$ Player | TokenOwner$ You | TokenTapped$ True | "
                "TokenAmount$ X",
                "SVar:X:Count$ValidGraveyard Card.nonLand+ThisTurnEnteredFrom_Battlefield+OwnedBy TargetedPlayer\n");
    EXPECT_FALSE(wreckHunter.contains(QStringLiteral("token-param:Token.ValidTgts"))) << wreckHunter.toStdString();
}

TEST(T6uToken, ValidTgtsIsReadWhenPowerOrToughnessCountsTheTarget)
{
    const QString reasonsText =
        reasons("SP$ Token | TokenScript$ u_x_x_illusion | ValidTgts$ Player | TokenOwner$ You | "
                "TokenPower$ Targeted$CardPower | TokenToughness$ 1");
    EXPECT_FALSE(reasonsText.contains(QStringLiteral("token-param:Token.ValidTgts"))) << reasonsText.toStdString();
}

TEST(T6uToken, ValidTgtsWithNothingReadingTheTargetStaysManual)
{
    // The owner is named: without TokenOwner$ the targeted player would be it.
    EXPECT_TRUE(reasons("SP$ Token | TokenScript$ w_1_1_soldier | ValidTgts$ Player | TokenOwner$ You")
                    .contains(QStringLiteral("token-param:Token.ValidTgts")));
    // A plain integer amount does not read the target either.
    EXPECT_TRUE(reasons("SP$ Token | TokenScript$ w_1_1_soldier | ValidTgts$ Player | TokenOwner$ You | TokenAmount$ 2")
                    .contains(QStringLiteral("token-param:Token.ValidTgts")));
}

TEST(T6uToken, ValidTgtsOfATargetedOwnerIsRead)
{
    EXPECT_EQ(reasons("SP$ Token | TokenScript$ c_1_1_spirit | ValidTgts$ Opponent | TokenOwner$ Targeted"), QString());
    EXPECT_EQ(reasons("SP$ Token | TokenScript$ c_1_1_spirit | ValidTgts$ Opponent | TokenOwner$ TargetedAndYou"),
              QString());
}

TEST(T6uToken, RememberedTokensGoToGoad)
{
    // Nettling Nuisance / Rendmaw, Creaking Nest: the Pirate is made, remembered, then goaded for the rest of the game.
    EXPECT_EQ(reasons("SP$ Token | TokenScript$ r_4_2_pirate_noblock | TokenOwner$ You | RememberTokens$ True | "
                      "SubAbility$ DBGoad",
                      "SVar:DBGoad:DB$ Goad | Defined$ Remembered | Duration$ Permanent | SubAbility$ DBCleanup\n"
                      "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"),
              QString());
}

TEST(T6uToken, RememberedTokensGoToAlterAttribute)
{
    // Case of the Stashed Skeleton: the Skeleton is made, remembered, then suspected.
    EXPECT_EQ(reasons("SP$ Token | TokenScript$ b_2_1_skeleton | RememberTokens$ True | SubAbility$ DBSuspect",
                      "SVar:DBSuspect:DB$ AlterAttribute | Defined$ Remembered | Attributes$ Suspected | "
                      "SubAbility$ DBCleanup\n"
                      "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"),
              QString());
}

TEST(T6uToken, RememberedTokensStillRefuseALinkTheResolveCantPlan)
{
    // Manifest is not one of the links the resumed segment can plan against the made tokens.
    EXPECT_TRUE(reasons("SP$ Token | TokenScript$ g_1_1_saproling | RememberTokens$ True | SubAbility$ D",
                        "SVar:D:DB$ Manifest | Defined$ Remembered\n")
                    .contains(QStringLiteral("token-param:Token.RememberTokens")));
}
