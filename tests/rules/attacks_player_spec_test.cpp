// W23-2: Attacks trigger Attacked$ Player.* forms parse like the bare You / Opponent forms.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_attacks.h>

using namespace rules;

namespace
{
AttacksSpec specOf(const char *params)
{
    ScriptAbility trigger;
    trigger.kind = QStringLiteral("T");
    trigger.api = QStringLiteral("Attacks");
    for (const QString &part : QString::fromLatin1(params).split(QStringLiteral(" | "))) {
        const int at = part.indexOf(QStringLiteral("$ "));
        trigger.params.append({part.left(at), part.mid(at + 2)});
    }
    return AttacksSpec::parse(trigger);
}
} // namespace

TEST(AttacksPlayerSpecTest, PlayerYouAcceptsOnlyYourOwnPlayer)
{
    const AttacksSpec s = specOf("ValidCard$ Card.Self | Attacked$ Player.You | Execute$ X");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.attacked.accepts(AttackTargets::Kind::Player, true));
    EXPECT_FALSE(s.attacked.accepts(AttackTargets::Kind::Player, false));
    EXPECT_FALSE(s.attacked.accepts(AttackTargets::Kind::Planeswalker, true));
    EXPECT_FALSE(s.attacked.accepts(AttackTargets::Kind::Battle, false));
}

TEST(AttacksPlayerSpecTest, PlayerOtherAndOpponentAcceptOtherPlayers)
{
    for (const char *form : {"Player.Other", "Player.Opponent"}) {
        const AttacksSpec s =
            specOf((std::string("ValidCard$ Card.Self | Attacked$ ") + form + " | Execute$ X").c_str());
        EXPECT_TRUE(s.unsupported.isEmpty()) << form;
        EXPECT_TRUE(s.attacked.accepts(AttackTargets::Kind::Player, false)) << form;
        EXPECT_FALSE(s.attacked.accepts(AttackTargets::Kind::Player, true)) << form;
        EXPECT_FALSE(s.attacked.accepts(AttackTargets::Kind::Planeswalker, false)) << form;
    }
}

TEST(AttacksPlayerSpecTest, ListsCombineAndUnknownFormsStayUnsupported)
{
    const AttacksSpec mixed = specOf("ValidCard$ Card.Self | Attacked$ Player.You,Battle | Execute$ X");
    EXPECT_TRUE(mixed.unsupported.isEmpty());
    EXPECT_TRUE(mixed.attacked.accepts(AttackTargets::Kind::Battle, false));
    EXPECT_TRUE(mixed.attacked.accepts(AttackTargets::Kind::Player, true));
    EXPECT_FALSE(mixed.attacked.accepts(AttackTargets::Kind::Player, false));

    const AttacksSpec odd = specOf("ValidCard$ Card.Self | Attacked$ Player.withMostLife | Execute$ X");
    EXPECT_EQ(odd.unsupported, QStringList{"trigger-param:Attacks.Attacked"});
}
