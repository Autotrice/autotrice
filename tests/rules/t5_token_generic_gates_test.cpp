// T5A-TOKEN-GENERIC-GATES: a Token link is judged on the shared gate, activation, target and X-bound keys
// (Condition, IsPresent, CheckSVar, PresentCompare, XMin/XMax, ActivationZone, ValidTgts, TargetMax) by the
// generic link reader, instead of the Token reader refusing them before it runs.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QString reasons(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Elf\nPT:1/1\nA:") +
                         QString::fromLatin1(ability) + QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const auto &a : s.abilities) {
        all.append(a.reasons);
    }
    return all.join(QStringLiteral(","));
}

bool supported(const char *ability, const char *extra = "")
{
    return reasons(ability, extra).isEmpty();
}
} // namespace

TEST(T5TokenGenericGates, ActivationGateKeysAreReadForAnActivatedToken)
{
    // IsPresent$ / PresentCompare$, CheckSVar$ / SVarCompare$, Condition$ and PlayerTurn$ are the activation
    // gate the server measures through StaticCondition when the ability is activated.
    EXPECT_TRUE(supported("AB$ Token | Cost$ T | TokenScript$ w_1_1_soldier | IsPresent$ Creature.YouCtrl | "
                          "PresentCompare$ EQ0"));
    EXPECT_TRUE(supported("AB$ Token | Cost$ T | TokenScript$ w_1_1_soldier | CheckSVar$ X | SVarCompare$ GE2",
                          "SVar:X:Count$Valid Creature.YouCtrl\n"));
    EXPECT_TRUE(supported("AB$ Token | Cost$ T | TokenScript$ w_1_1_soldier | Condition$ Threshold"));
    EXPECT_TRUE(supported("AB$ Token | Cost$ T | TokenScript$ w_1_1_soldier | IsPresent$ Creature.YouCtrl | "
                          "PlayerTurn$ True"));
}

TEST(T5TokenGenericGates, ActivationKeysAreReadForAnActivatedToken)
{
    // ActivationZone$ is read by the activation command (every zone the server has), Activator$ by
    // ActivationRestriction; the Token reader must not refuse them first.
    EXPECT_TRUE(supported("AB$ Token | Cost$ 3 | TokenScript$ c_1_1_sliver | ActivationZone$ Command"));
    EXPECT_TRUE(supported("AB$ Token | Cost$ 1 Discard<1/Card> | TokenScript$ g_1_1_saproling | Activator$ Player"));
}

TEST(T5TokenGenericGates, XBoundsAreRead)
{
    EXPECT_TRUE(supported("AB$ Token | Cost$ 1 B ExileFromGrave<X/Creature> | XMin$ 1 | TokenScript$ b_x_x_zombie",
                          "SVar:X:Count$xPaid\n"));
    EXPECT_TRUE(supported("AB$ Token | Cost$ X | TokenAmount$ X | TokenScript$ b_2_2_zombie | XMax$ LifeLost",
                          "SVar:X:Count$xPaid\nSVar:LifeLost:Count$LifeYouLostThisTurn\n"));
    // A bound the server can't count keeps the link manual.
    EXPECT_EQ(reasons("AB$ Token | Cost$ X | TokenAmount$ X | TokenScript$ b_2_2_zombie | XMax$ NoSuchSVar",
                      "SVar:X:Count$xPaid\n"),
              "expr:Token.XMax");
}

TEST(T5TokenGenericGates, TargetKeysAreRead)
{
    // The owner reads the target, so its ValidTgts$ is read like any targeting link's.
    EXPECT_TRUE(supported("AB$ Token | Cost$ T | ValidTgts$ Opponent | TokenScript$ c_a_treasure_sac | "
                          "TokenOwner$ Targeted"));
    EXPECT_TRUE(supported("AB$ Token | Cost$ T | ValidTgts$ Opponent | TargetMax$ 1 | TokenScript$ c_a_treasure_sac | "
                          "TokenOwner$ Targeted"));
    // A Token makes one batch of tokens, so several targets stay manual.
    EXPECT_EQ(reasons("AB$ Token | Cost$ T | ValidTgts$ Opponent | TargetMax$ 2 | TokenScript$ c_a_treasure_sac | "
                      "TokenOwner$ Targeted"),
              "targets:many");
    // With no TokenOwner$ a player target is the owner ("target player creates a token").
    EXPECT_TRUE(supported("SP$ Token | ValidTgts$ Player | TokenScript$ g_1_1_squirrel"));
    // The owner is you and nothing reads the target: the token can't use it. The tag names the API (#1878).
    EXPECT_EQ(reasons("SP$ Token | ValidTgts$ Player | TokenOwner$ You | TokenScript$ g_1_1_squirrel"),
              "token-param:Token.ValidTgts");
}

TEST(T5TokenGenericGates, GatesOutsideAnActivatedAbilityStayManual)
{
    // A spell's IsPresent$ is its cast restriction (castTimingRefusal), so it is read, not manual. A sub-ability's
    // named Condition is the link gate's (LinkGate measures it at resolution; automated by #1921); a name the
    // gate can't read stays manual.
    EXPECT_TRUE(reasons("SP$ Token | TokenScript$ w_1_1_soldier | IsPresent$ Creature.attackingYou").isEmpty());
    EXPECT_TRUE(supported("DB$ Token | TokenScript$ w_1_1_soldier | Condition$ Delirium"));
    EXPECT_TRUE(reasons("DB$ Token | TokenScript$ w_1_1_soldier | Condition$ NoSuchCondition")
                    .contains(QStringLiteral("param:Token.Condition")));
}

TEST(T5TokenGenericGates, TokenSpecificParametersAreStillJudged)
{
    EXPECT_EQ(reasons("DB$ Token | TokenScript$ g_1_1_saproling | Bogus$ 1"), "token-param:Token.Bogus"); // #1878
    EXPECT_EQ(reasons("DB$ Token | TokenAmount$ 1"), "token-script:");
    EXPECT_EQ(reasons("DB$ Token | TokenAmount$ X | TokenScript$ g_1_1_saproling"), "expr:Token.TokenAmount");
    EXPECT_EQ(reasons("DB$ Token | TokenScript$ g_1_1_saproling | TokenOwner$ ChosenPlayer"),
              "token-owner:ChosenPlayer");
}

TEST(T5TokenGenericGates, TextMarkersChangeNothing)
{
    EXPECT_TRUE(supported("DB$ Token | TokenScript$ g_1_1_saproling | Secondary$ True"));
    EXPECT_EQ(reasons("DB$ Token | TokenScript$ g_1_1_saproling | Secondary$ False"),
              "token-param:Token.Secondary"); // the tag names the API (#1878)
    EXPECT_TRUE(supported("DB$ Token | TokenScript$ wasp | LockInText$ True"));
    EXPECT_TRUE(supported("SP$ Token | Cost$ U B Sac<X/Creature/creature> | TokenScript$ ub_x_x_zombie_menace | "
                          "AnnounceTitle$ number of creatures to sacrifice",
                          "SVar:X:Count$xPaid\n"));
}
