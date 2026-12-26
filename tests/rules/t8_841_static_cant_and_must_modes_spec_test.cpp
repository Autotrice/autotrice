// TRAIN-T8-841-STATIC-CANT-AND-MUST-MODES: `unless you have max speed` gate on a combined CantAttack,CantBlock
// static. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{
const char *kFace = "Name:Test\nManaCost:1 R\nTypes:Creature God\nPT:5/3\n"
                    "S:Mode$ CantAttack,CantBlock | ValidCard$ Card.Self | CheckSVar$ PlayerCountPropertyYou$"
                    "HasPropertyMaxSpeed | SVarCompare$ NE1 | Description$ x\n";

CardFace parseFace()
{
    return CardScript::parse(QString::fromLatin1(kFace)).faces[0];
}

Match gateAt(std::optional<int> speed)
{
    const CardFace face = parseFace();
    const ScriptAbility ability = ScriptAbility::parse(QStringLiteral(
        "Mode$ CantAttack,CantBlock | ValidCard$ Card.Self | CheckSVar$ PlayerCountPropertyYou$HasPropertyMaxSpeed | "
        "SVarCompare$ NE1"));
    const StaticCondition condition = StaticCondition::parseParams(ability);
    BoardView board;
    board.yourSpeed = speed;
    return condition.evaluate(condition.measure(board, face.svars));
}
} // namespace

TEST(T8841StaticCantAndMustModesSpecTest, MaxSpeedGateOnCantAttackCantBlockIsSupported)
{
    const FaceSupport s = checkSupport(parseFace());
    EXPECT_FALSE(s.vetoed) << s.vetoReasons.join(QLatin1Char(';')).toStdString();
}

TEST(T8841StaticCantAndMustModesSpecTest, MaxSpeedGateHoldsUntilSpeedFour)
{
    EXPECT_EQ(gateAt(3), Match::Yes); // static applies: can't attack or block
    EXPECT_EQ(gateAt(4), Match::No);  // max speed lifts it
    EXPECT_EQ(gateAt(std::nullopt), Match::Unknown);
}
