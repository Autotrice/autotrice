// EachDamage with player recipients: EachDamage with player recipients
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(EachDamagePlayersSpecTest, PlayerTargets)
{
    EXPECT_TRUE(supported("EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ Count$CardPower | ValidTgts$ Player"));
    EXPECT_TRUE(supported("EachDamage | DefinedDamagers$ Valid Creature.YouCtrl | NumDmg$ Count$CardPower | "
                          "ValidTgts$ Opponent"));
    EXPECT_TRUE(supported("EachDamage | DefinedDamagers$ ParentTarget | NumDmg$ 2 | ValidTgts$ Player"));
    // a player or a planeswalker is read (t8-844); a creature or a player stays manual
    EXPECT_TRUE(supported("EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ 1 | ValidTgts$ Player,Planeswalker"));
    EXPECT_FALSE(supported("EachDamage | DefinedDamagers$ ParentTarget | ValidTgts$ Creature,Player | NumDmg$ 2"));
    EXPECT_FALSE(supported("EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ 1 | ValidTgts$ Any"));
}

TEST(EachDamagePlayersSpecTest, DefinedPlayers)
{
    for (const char *who : {"You", "Opponent", "TargetedPlayer"}) {
        const QByteArray line = QByteArray("EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ Count$CardPower | "
                                           "Defined$ ") +
                                who;
        EXPECT_TRUE(supported(line.constData())) << who;
    }
    EXPECT_TRUE(supported("EachDamage | DefinedDamagers$ ParentTarget | Defined$ Opponent | NumDmg$ 2"));
    EXPECT_FALSE(supported("EachDamage | DefinedDamagers$ ParentTarget | Defined$ Bogus | NumDmg$ 2"));
    // Defined$ together with a target is still refused
    EXPECT_FALSE(supported("EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ 1 | Defined$ You | ValidTgts$ Player"));
}

TEST(EachDamagePlayersSpecTest, ToEachOther)
{
    EXPECT_TRUE(
        supported("EachDamage | ValidTgts$ Creature.OppCtrl | ToEachOther$ True | NumDmg$ Count$CardToughness"));
    EXPECT_TRUE(
        supported("EachDamage | ValidTgts$ Creature.OppCtrl | ToEachOther$ Targeted | NumDmg$ Count$CardPower"));
    EXPECT_FALSE(supported("EachDamage | ToEachOther$ True | NumDmg$ Count$CardPower"));
    EXPECT_FALSE(supported("EachDamage | ValidTgts$ Creature | ToEachOther$ False | NumDmg$ Count$CardPower"));
    EXPECT_FALSE(supported("EachDamage | ValidTgts$ Creature | ToEachOther$ True | DefinedDamagers$ ParentTarget | "
                           "NumDmg$ 1"));
    EXPECT_FALSE(supported("EachDamage | ValidTgts$ Player | ToEachOther$ True | NumDmg$ 1"));
}

TEST(EachDamagePlayersSpecTest, PlaneswalkerAndBattleTargets)
{
    EXPECT_TRUE(supported("EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ 2 | ValidTgts$ Planeswalker"));
    EXPECT_TRUE(supported("EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ 2 | ValidTgts$ Battle"));
    EXPECT_TRUE(supported("EachDamage | DefinedDamagers$ ParentTarget | NumDmg$ 2 | ValidTgts$ Creature,Planeswalker"));
    EXPECT_TRUE(supported("EachDamage | DefinedDamagers$ Valid Creature.YouCtrl | NumDmg$ 2 | ValidTgts$ Permanent"));
    // a player beside a planeswalker or battle is read (t8-844); any other mix stays manual
    EXPECT_TRUE(supported("EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ 1 | ValidTgts$ Planeswalker,Player"));
    EXPECT_TRUE(supported("EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ 1 | ValidTgts$ Battle,Opponent"));
    EXPECT_FALSE(supported("EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ 1 | ValidTgts$ Any"));
}
