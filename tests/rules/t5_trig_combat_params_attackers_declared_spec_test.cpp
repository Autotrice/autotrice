// T5B-TRIG-COMBAT-PARAMS (attackers_declared.cpp part): the AttackedTarget$ and AttackingPlayer$ forms the batch
// modes read, and the server facts they judge. Scripts are made-up cards.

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

/// The event rule the server offers batch declarations with.
const TriggerEventRule &ruleFor(TriggerSpec::Event event)
{
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(event);
    EXPECT_NE(rule, nullptr);
    return *rule;
}

/// An attacker as the watcher sees it: a creature, controlled by the watcher's controller unless said otherwise.
CardFacts attacker(bool youControl = true)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Creature")};
    facts.youControl = youControl;
    return facts;
}

} // namespace

TEST(TrainT5bTrigCombatParamsAttackersDeclared, EveryAttackedTargetFormTheCorpusUsesParses)
{
    // The values Forge cards write on AttackersDeclared / AttackersDeclaredOneTarget (checked against the cardsfolder).
    for (const char *target :
         {"You", "Opponent", "Player", "Player.EnchantedBy", "Planeswalker.YouCtrl", "Planeswalker.OppCtrl",
          "Player,Planeswalker", "You,Planeswalker.YouCtrl", "Opponent,Planeswalker.OppCtrl", "Player.IsPoisoned",
          "Player.hasInitiative", "Planeswalker.EnchantedPlayerCtrl"}) {
        for (const char *mode : {"AttackersDeclared", "AttackersDeclaredOneTarget"}) {
            const TriggerSpec spec = specOf(QStringLiteral("Mode$ %1 | AttackedTarget$ %2 | Execute$ X")
                                                .arg(QLatin1String(mode), QLatin1String(target)));
            EXPECT_TRUE(spec.attacks.unsupported.isEmpty()) << mode << " AttackedTarget$ " << target;
            EXPECT_TRUE(spec.unsupported.isEmpty()) << mode << " AttackedTarget$ " << target;
        }
    }
}

TEST(TrainT5bTrigCombatParamsAttackersDeclared, LifeGreaterThanStaysManual)
{
    // `Opponent.lifeGTX` compares the attacked player's life with an SVar: not a fact the server hands the matcher.
    EXPECT_EQ(
        specOf("Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Opponent.lifeGTX | Execute$ X").attacks.unsupported,
        QStringList{"trigger-param:AttackersDeclaredOneTarget.AttackedTarget"});
}

TEST(TrainT5bTrigCombatParamsAttackersDeclared, AttackingPlayerForms)
{
    const auto who = [](const char *value) {
        return specOf(QStringLiteral("Mode$ AttackersDeclared | AttackingPlayer$ %1 | Execute$ X").arg(value))
            .attacks.attackingPlayer;
    };
    using Who = AttacksSpec::Who;
    EXPECT_EQ(who("You"), Who::You);
    EXPECT_EQ(who("Opponent"), Who::Opponent);
    EXPECT_EQ(who("Player.Opponent"), Who::Opponent);
    EXPECT_EQ(who("Player.Other"), Who::Opponent);
    EXPECT_EQ(who("Player"), Who::Any);
    EXPECT_EQ(who("Player.EnchantedBy"), Who::EnchantedBy);

    // Anything else keeps the parameter reason.
    EXPECT_EQ(specOf("Mode$ AttackersDeclared | AttackingPlayer$ Creature.YouCtrl | Execute$ X").attacks.unsupported,
              QStringList{"trigger-param:AttackersDeclared.AttackingPlayer"});
    // The single-attacker Attacks mode leaves AttackingPlayer alone (it is a batch key).
    EXPECT_EQ(specOf("Mode$ Attacks | ValidCard$ Card.Self | AttackingPlayer$ You | Execute$ X").attacks.unsupported,
              QStringList{"trigger-param:Attacks.AttackingPlayer"});
}

TEST(TrainT5bTrigCombatParamsAttackersDeclared, AttackedTargetFactsAreJudged)
{
    const TriggerEventRule &rule = ruleFor(TriggerSpec::Event::AttackersDeclared);
    TriggerContext context;
    context.facts = attacker();
    context.attackedKnown = true;

    const TriggerSpec poisoned = specOf("Mode$ AttackersDeclared | AttackedTarget$ Player.IsPoisoned | Execute$ X");
    EXPECT_FALSE(rule.matches(poisoned, context));
    context.attackedIsPoisoned = true;
    EXPECT_TRUE(rule.matches(poisoned, context));

    const TriggerSpec initiative =
        specOf("Mode$ AttackersDeclared | AttackedTarget$ Player.hasInitiative | Execute$ X");
    EXPECT_FALSE(rule.matches(initiative, context));
    context.attackedHasInitiative = true;
    EXPECT_TRUE(rule.matches(initiative, context));

    // `Planeswalker.EnchantedPlayerCtrl`: the attacked permanent is controlled by the player the watcher enchants.
    const TriggerSpec walker =
        specOf("Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Planeswalker.EnchantedPlayerCtrl | Execute$ X");
    const TriggerEventRule &oneTarget = ruleFor(TriggerSpec::Event::AttackersDeclaredOneTarget);
    context.attackedIsPlaneswalker = true;
    context.attackedKnown = true;
    EXPECT_FALSE(oneTarget.matches(walker, context));
    context.attackedEnchantedByYou = true;
    EXPECT_TRUE(oneTarget.matches(walker, context));
    // The player form of the same fact names the attacked player, not a planeswalker.
    EXPECT_FALSE(oneTarget.matches(
        specOf("Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Player.EnchantedBy | Execute$ X"), context));
}

TEST(TrainT5bTrigCombatParamsAttackersDeclared, AttackingPlayerFactsAreJudged)
{
    const TriggerEventRule &rule = ruleFor(TriggerSpec::Event::AttackersDeclared);
    TriggerContext context;
    context.facts = attacker();

    const TriggerSpec enchanted = specOf("Mode$ AttackersDeclared | AttackingPlayer$ Player.EnchantedBy | Execute$ X");
    EXPECT_FALSE(rule.matches(enchanted, context));
    context.attackerControllerIsEnchantedPlayer = true;
    EXPECT_TRUE(rule.matches(enchanted, context));

    // Player.Other is every player but you: the same as Opponent.
    const TriggerSpec other = specOf("Mode$ AttackersDeclared | AttackingPlayer$ Player.Other | Execute$ X");
    context.facts.youControl = false;
    EXPECT_TRUE(rule.matches(other, context));
    context.facts.youControl = true;
    EXPECT_FALSE(rule.matches(other, context));
    context.facts.youControl = false;
    EXPECT_TRUE(rule.matches(specOf("Mode$ AttackersDeclared | AttackingPlayer$ Opponent | Execute$ X"), context));
}
