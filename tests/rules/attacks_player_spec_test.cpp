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

TEST(AttacksPlayerSpecTest, PropertyFormsJudgeTheServerFacts)
{
    using Facts = AttackTargets::Facts;
    const AttacksSpec monarch = specOf("ValidCard$ Card.Self | Attacked$ Player.isMonarch | Execute$ X");
    EXPECT_TRUE(monarch.unsupported.isEmpty());
    Facts facts;
    facts.kind = AttackTargets::Kind::Player;
    facts.isMonarch = true;
    EXPECT_TRUE(monarch.attacked.accepts(facts));
    facts.isMonarch = false;
    EXPECT_FALSE(monarch.attacked.accepts(facts));

    const AttacksSpec most = specOf("ValidCard$ Card.Self | Attacked$ Player.withMostLife | Execute$ X");
    EXPECT_TRUE(most.unsupported.isEmpty());
    facts.hasMostLife = true;
    EXPECT_TRUE(most.attacked.accepts(facts));

    // Combined props stay an AND inside one alternative: an opponent that is also the monarch.
    const AttacksSpec combined = specOf("ValidCard$ Card.Self | Attacked$ Player.Opponent+isMonarch | Execute$ X");
    EXPECT_TRUE(combined.unsupported.isEmpty());
    facts.kind = AttackTargets::Kind::Player;
    facts.isMonarch = true;
    facts.controlledByYou = true;
    EXPECT_FALSE(combined.attacked.accepts(facts)) << "you are not an opponent";
    facts.controlledByYou = false;
    EXPECT_TRUE(combined.attacked.accepts(facts));

    // A property without a server reader keeps the trigger manual.
    const AttacksSpec chosen = specOf("ValidCard$ Card.Self | Attacked$ Player.Chosen | Execute$ X");
    EXPECT_EQ(chosen.unsupported, QStringList{"trigger-param:Attacks.Attacked"});
}

TEST(AttacksPlayerSpecTest, EffectSourceNamesTheTriggersOwnSource)
{
    using Facts = AttackTargets::Facts;
    const AttacksSpec spec = specOf("ValidCard$ Card.Self | Attacked$ Card.EffectSource | Execute$ X");
    EXPECT_TRUE(spec.unsupported.isEmpty());
    Facts facts;
    facts.kind = AttackTargets::Kind::Planeswalker;
    EXPECT_FALSE(spec.attacked.accepts(facts)) << "a planeswalker that is not the source";
    facts.isEffectSource = true;
    EXPECT_TRUE(spec.attacked.accepts(facts)) << "the attacked permanent is the trigger's own source";
    facts.kind = AttackTargets::Kind::Battle;
    EXPECT_TRUE(spec.attacked.accepts(facts)) << "Card.EffectSource names no kind of attacked thing";
    facts.isEffectSource = false;
    EXPECT_FALSE(spec.attacked.accepts(facts));

    // The bare-kind helper judges the source fact too.
    EXPECT_TRUE(spec.attacked.accepts(AttackTargets::Kind::EffectSource, false));
}

TEST(AttacksPlayerSpecTest, ListsCombineAndUnknownFormsStayUnsupported)
{
    const AttacksSpec mixed = specOf("ValidCard$ Card.Self | Attacked$ Player.You,Battle | Execute$ X");
    EXPECT_TRUE(mixed.unsupported.isEmpty());
    EXPECT_TRUE(mixed.attacked.accepts(AttackTargets::Kind::Battle, false));
    EXPECT_TRUE(mixed.attacked.accepts(AttackTargets::Kind::Player, true));
    EXPECT_FALSE(mixed.attacked.accepts(AttackTargets::Kind::Player, false));

    const AttacksSpec odd = specOf("ValidCard$ Card.Self | Attacked$ Player.controlsLand_GE8 | Execute$ X");
    EXPECT_EQ(odd.unsupported, QStringList{"trigger-param:Attacks.Attacked"});
}
