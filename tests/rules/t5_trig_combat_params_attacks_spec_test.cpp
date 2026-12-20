// T5B-TRIG-COMBAT-PARAMS (attacks.cpp part): the declaration facts FirstAttack$, AttackDifferentPlayers$ and
// DefendingPlayerPoisoned$ on a Mode$ Attacks trigger. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

/// The attacker as the watcher sees it: a creature you control, the source when Card.Self was written.
CardFacts attacker(bool isSource = true)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Creature")};
    facts.youControl = true;
    facts.isSource = isSource;
    return facts;
}

/// The Attacks event rule the server offers attackers with.
const TriggerEventRule &attackRule()
{
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Attacks);
    EXPECT_NE(rule, nullptr);
    return *rule;
}

} // namespace

TEST(TrainT5bTrigCombatParamsAttacks, TheDeclarationFactsParse)
{
    const TriggerSpec all = specOf("Mode$ Attacks | ValidCard$ Creature | FirstAttack$ True | "
                                   "AttackDifferentPlayers$ True | DefendingPlayerPoisoned$ True | Execute$ X");
    EXPECT_TRUE(all.attacks.unsupported.isEmpty());
    EXPECT_TRUE(all.unsupported.isEmpty());
    EXPECT_TRUE(all.attacks.firstAttack);
    EXPECT_TRUE(all.attacks.attackDifferentPlayers);
    EXPECT_TRUE(all.attacks.defendingPlayerPoisoned);

    const TriggerSpec plain = specOf("Mode$ Attacks | ValidCard$ Creature | Execute$ X");
    EXPECT_FALSE(plain.attacks.firstAttack);
    EXPECT_FALSE(plain.attacks.attackDifferentPlayers);
    EXPECT_FALSE(plain.attacks.defendingPlayerPoisoned);
}

TEST(TrainT5bTrigCombatParamsAttacks, OnlyTrueAndFalseAreAnswered)
{
    const TriggerSpec off = specOf("Mode$ Attacks | ValidCard$ Creature | FirstAttack$ False | "
                                   "AttackDifferentPlayers$ False | DefendingPlayerPoisoned$ False | Execute$ X");
    EXPECT_TRUE(off.attacks.unsupported.isEmpty());
    EXPECT_FALSE(off.attacks.firstAttack);
    EXPECT_FALSE(off.attacks.attackDifferentPlayers);
    EXPECT_FALSE(off.attacks.defendingPlayerPoisoned);

    EXPECT_EQ(specOf("Mode$ Attacks | ValidCard$ Creature | FirstAttack$ Maybe | Execute$ X").attacks.unsupported,
              QStringList{"trigger-param:Attacks.FirstAttack"});
    EXPECT_EQ(
        specOf("Mode$ Attacks | ValidCard$ Creature | AttackDifferentPlayers$ 1 | Execute$ X").attacks.unsupported,
        QStringList{"trigger-param:Attacks.AttackDifferentPlayers"});
    EXPECT_EQ(
        specOf("Mode$ Attacks | ValidCard$ Creature | DefendingPlayerPoisoned$ Player.Opponent | Execute$ X")
            .attacks.unsupported,
        QStringList{"trigger-param:Attacks.DefendingPlayerPoisoned"});
}

TEST(TrainT5bTrigCombatParamsAttacks, FirstAttackNeedsTheFirstDeclaration)
{
    const TriggerSpec spec = specOf("Mode$ Attacks | ValidCard$ Creature | FirstAttack$ True | Execute$ X");
    TriggerContext context;
    context.facts = attacker();
    EXPECT_FALSE(attackRule().matches(spec, context));
    context.firstAttack = true;
    EXPECT_TRUE(attackRule().matches(spec, context));

    // A trigger that doesn't name it is offered on every attack.
    context.firstAttack = false;
    EXPECT_TRUE(attackRule().matches(specOf("Mode$ Attacks | ValidCard$ Creature | Execute$ X"), context));
}

TEST(TrainT5bTrigCombatParamsAttacks, AttackDifferentPlayersNeedsAnotherDefender)
{
    const TriggerSpec spec = specOf("Mode$ Attacks | ValidCard$ Creature | AttackDifferentPlayers$ True | Execute$ X");
    TriggerContext context;
    context.facts = attacker();
    EXPECT_FALSE(attackRule().matches(spec, context));
    context.attackDifferentPlayers = true;
    EXPECT_TRUE(attackRule().matches(spec, context));
}

TEST(TrainT5bTrigCombatParamsAttacks, DefendingPlayerPoisonedNeedsThePoisonedDefender)
{
    const TriggerSpec spec =
        specOf("Mode$ Attacks | ValidCard$ Creature | DefendingPlayerPoisoned$ True | Execute$ X");
    TriggerContext context;
    context.facts = attacker();
    EXPECT_FALSE(attackRule().matches(spec, context));
    context.defendingPlayerPoisoned = true;
    EXPECT_TRUE(attackRule().matches(spec, context));
}

TEST(TrainT5bTrigCombatParamsAttacks, TheyCombineWithAttackedAndAlone)
{
    const TriggerSpec spec = specOf("Mode$ Attacks | ValidCard$ Card.Self | Attacked$ Player.Opponent | "
                                    "Alone$ True | FirstAttack$ True | Execute$ X");
    EXPECT_TRUE(spec.attacks.unsupported.isEmpty());
    TriggerContext context;
    context.facts = attacker();
    context.attackedKnown = true;
    context.attackedYours = false;
    context.attackAlone = true;
    context.firstAttack = true;
    EXPECT_TRUE(attackRule().matches(spec, context));
    // Each fact is required on its own.
    context.firstAttack = false;
    EXPECT_FALSE(attackRule().matches(spec, context));
    context.firstAttack = true;
    context.attackedYours = true;
    EXPECT_FALSE(attackRule().matches(spec, context));
    context.attackedYours = false;
    context.attackAlone = false;
    EXPECT_FALSE(attackRule().matches(spec, context));
}

TEST(TrainT5bTrigCombatParamsAttacks, BatchModesKeepThemManual)
{
    // The batch modes judge a declaration, not one attacker: the facts stay unsupported there.
    for (const char *mode : {"AttackersDeclared", "AttackersDeclaredOneTarget"}) {
        const TriggerSpec spec =
            specOf(QStringLiteral("Mode$ %1 | FirstAttack$ True | Execute$ X").arg(QLatin1String(mode)));
        EXPECT_EQ(spec.attacks.unsupported, QStringList{QStringLiteral("trigger-param:%1.FirstAttack")
                                                           .arg(QLatin1String(mode))})
            << mode;
    }
}
