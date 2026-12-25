// Combat statics whose gate or selector the combat check cannot judge. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &line, const QString &extra = QString())
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Human\nPT:2/2\n") + line +
                         QLatin1Char('\n') + extra + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.vetoReasons;
}

bool supported(const char *line, const char *extra = "")
{
    return reasonsOf(QString::fromLatin1(line), QString::fromLatin1(extra)).isEmpty();
}

bool hasReason(const char *line, const QString &reason)
{
    return reasonsOf(QString::fromLatin1(line)).contains(reason);
}
} // namespace

TEST(T8109Combat, GoadedCreaturesCantBlockIsRead)
{
    EXPECT_TRUE(supported("S:Mode$ CantBlock | ValidCard$ Creature.IsGoaded+OppCtrl"));
    EXPECT_TRUE(supported("S:Mode$ CantBlock | ValidCard$ Creature.!IsGoaded"));
    EXPECT_TRUE(supported("S:Mode$ CantAttack | ValidCard$ Creature.IsGoaded"));
}

TEST(T8109Combat, CastSpellThisTurnControllerIsRead)
{
    EXPECT_TRUE(supported("S:Mode$ CantAttack | ValidCard$ Creature.ControlledBy Opponent.castSpellThisTurn"));
    EXPECT_TRUE(supported("S:Mode$ CantAttack | ValidCard$ Creature.ControlledBy You.castSpellThisTurn"));
}

TEST(T8109Combat, OtherPlayerPropertiesStayManualWithTheirOwnReason)
{
    EXPECT_FALSE(supported("S:Mode$ CantAttack | ValidCard$ Creature.ControlledBy Opponent.hasMaxSpeed"));
    EXPECT_TRUE(hasReason("S:Mode$ CantAttack | ValidCard$ Creature.ControlledBy Opponent.hasMaxSpeed",
                          QStringLiteral("static:CantAttack:selector:ControlledBy Opponent.hasMaxSpeed")));
}

TEST(T8109Combat, UnreadableCombatStaticsNameTheirReasonNotTheBareMode)
{
    EXPECT_TRUE(hasReason("S:Mode$ CantAttack | ValidCard$ Card.Self | Condition$ SolidTurn",
                          QStringLiteral("static:CantAttack:condition:SolidTurn")));
    EXPECT_TRUE(hasReason("S:Mode$ MustAttack | ValidCreature$ Card.Self | MustAttack$ Opponent.lifeEQX",
                          QStringLiteral("static:MustAttack:defender:Opponent.lifeEQX")));
    EXPECT_FALSE(hasReason("S:Mode$ CantAttack | ValidCard$ Card.Self | Condition$ SolidTurn",
                           QStringLiteral("static:CantAttack")));
}

TEST(T8109Combat, HoodedHorrorShapeIsRead)
{
    EXPECT_TRUE(
        supported("S:Mode$ CantBlockBy | ValidAttacker$ Card.Self+attacking | CheckSVar$ X | SVarCompare$ EQY",
                  "SVar:X:Count$Valid Creature.DefenderCtrl\nSVar:Y:PlayerCountPlayers$HighestValid Creature.YouCtrl"));
}
