// T8-070: the rest of the combat-reference callers. Trigger card selectors, attack declarations, damage
// sources, the GainControl AllValid scan and the StoreSVar target reader read the combat-reference props the
// shared matcher already answers (they opt in to allowCombatRefs like ValidTgts and the combat group handlers).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    return f;
}

QStringList reasonsOf(const QString &link)
{
    return checkAbilityLink(ScriptAbility::parse(link), false);
}

} // namespace

// ChangesZone judges the card that moved. Its ValidCard$ now reads the combat-reference forms the facts can
// answer: goaded, enlisted and blocked-this-turn no longer refuse the whole trigger.
TEST(T8_070CombatRefs, TriggerValidCardReadsCombatProps)
{
    for (const char *valid :
         {"Creature.IsGoaded", "Creature.YouCtrl+enlistedThisCombat", "Card.Self+gotBlockedThisTurn"}) {
        const TriggerSpec spec = specOf(QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ "
                                                       "Graveyard | ValidCard$ %1 | Execute$ X")
                                            .arg(QLatin1String(valid)));
        EXPECT_TRUE(spec.unsupported.isEmpty()) << valid;
    }
}

// Attacks and AttackersDeclared judge the declared attackers, which are on the battlefield: the same
// combat-reference forms are read for ValidCard$ and ValidAttackers$.
TEST(T8_070CombatRefs, AttackTriggersReadCombatProps)
{
    const TriggerSpec attacks = specOf("Mode$ Attacks | ValidCard$ Creature.IsGoaded | Execute$ X");
    EXPECT_TRUE(attacks.attacks.unsupported.isEmpty());
    EXPECT_TRUE(attacks.unsupported.isEmpty());

    const TriggerSpec declared = specOf("Mode$ AttackersDeclared | ValidAttackers$ Creature.IsGoaded | Execute$ X");
    EXPECT_TRUE(declared.attacks.unsupported.isEmpty());
    EXPECT_TRUE(declared.unsupported.isEmpty());
}

// A damage trigger's ValidSource$ is the card that dealt the damage: goaded and had-to-attack are read there too.
TEST(T8_070CombatRefs, DamageTriggerSourceReadsCombatProps)
{
    for (const char *source : {"Creature.IsGoaded", "Creature.hadToAttackThisCombat"}) {
        const TriggerSpec spec = specOf(QStringLiteral("Mode$ DamageDone | ValidSource$ %1 | ValidTarget$ Opponent | "
                                                       "CombatDamage$ True | Execute$ X")
                                            .arg(QLatin1String(source)));
        EXPECT_TRUE(spec.damageDone.unsupported.isEmpty()) << source;
    }
}

// The matcher answers each form from the facts a caller fills, and only Unknown when the fact is missing.
TEST(T8_070CombatRefs, MatcherAnswersFromFilledFacts)
{
    CardFacts f = creature();
    for (const char *prop : {"Creature.IsGoaded", "Creature.enlistedThisCombat", "Creature.hadToAttackThisCombat"}) {
        EXPECT_EQ(ValidSelector::parse(QString::fromLatin1(prop), false, false, true).matches(f), Match::Unknown)
            << prop;
    }
    f.combat.goadedKnown = true;
    f.combat.goaded = true;
    EXPECT_EQ(ValidSelector::parse("Creature.IsGoaded", false, false, true).matches(f), Match::Yes);
    f.combat.enlistedKnown = true;
    f.combat.enlistedThisCombat = true;
    EXPECT_EQ(ValidSelector::parse("Creature.enlistedThisCombat", false, false, true).matches(f), Match::Yes);
    f.combat.hadToAttackKnown = true;
    f.combat.hadToAttackThisCombat = true;
    EXPECT_EQ(ValidSelector::parse("Creature.hadToAttackThisCombat", false, false, true).matches(f), Match::Yes);
}

// A caller that has not opted in still refuses them: the flag is the caller's, not the property's.
TEST(T8_070CombatRefs, WithoutTheCallerOptInTheyStayRefused)
{
    EXPECT_FALSE(ValidSelector::parse("Creature.IsGoaded").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.enlistedThisCombat").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.hadToAttackThisCombat").isSupported());
}
