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

// ChangesZone judges the card that moved. Its ValidCard$ reads the combat-reference forms a server fact fills
// (blocked this turn). Enlisted has no fact in a real game yet, so it keeps its reason (#2426); goaded is filled for a
// leaver (t8-1058).
TEST(T8_070CombatRefs, TriggerValidCardReadsOnlyFilledCombatProps)
{
    const auto reasons = [](const char *valid) {
        return specOf(QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                     "ValidCard$ %1 | Execute$ X")
                          .arg(QLatin1String(valid)))
            .unsupported;
    };
    EXPECT_TRUE(reasons("Card.Self+gotBlockedThisTurn").isEmpty());
    // A leaver's pre-move facts carry the goad fill (t8-1058).
    EXPECT_TRUE(reasons("Creature.IsGoaded").isEmpty());
    EXPECT_EQ(reasons("Creature.YouCtrl+enlistedThisCombat"), QStringList{QStringLiteral("valid:enlistedThisCombat")});
}

// Attacks and AttackersDeclared judge the declared attackers, which are on the battlefield: the same rule holds for
// ValidCard$ and ValidAttackers$. Goaded has a fact for them (t8-634); enlisted has none yet (#2426).
TEST(T8_070CombatRefs, AttackTriggersKeepUnfilledCombatPropsManual)
{
    const TriggerSpec attacks = specOf("Mode$ Attacks | ValidCard$ Creature.IsGoaded | Execute$ X");
    EXPECT_TRUE(attacks.attacks.unsupported.isEmpty());
    EXPECT_TRUE(attacks.unsupported.isEmpty());

    const TriggerSpec enlisted = specOf("Mode$ Attacks | ValidCard$ Creature.enlistedThisCombat | Execute$ X");
    EXPECT_EQ(enlisted.attacks.unsupported, QStringList{QStringLiteral("valid:enlistedThisCombat")});

    const TriggerSpec declared =
        specOf("Mode$ AttackersDeclared | ValidAttackers$ Creature.hadToAttackThisCombat | Execute$ X");
    EXPECT_EQ(declared.attacks.unsupported, QStringList{QStringLiteral("valid:hadToAttackThisCombat")});
    EXPECT_EQ(declared.unsupported, QStringList{QStringLiteral("valid:hadToAttackThisCombat")});

    const TriggerSpec goadedBatch = specOf("Mode$ AttackersDeclared | ValidAttackers$ Creature.IsGoaded | Execute$ X");
    EXPECT_TRUE(goadedBatch.unsupported.isEmpty()); // t8-696: the declared attackers carry the goad fact too
}

// A damage trigger's ValidSource$ is the card that dealt the damage: enlisted and had-to-attack have no fact there
// either (goaded is filled: t8-670), so they keep their reason (#2426).
TEST(T8_070CombatRefs, DamageTriggerSourceKeepsUnfilledCombatPropsManual)
{
    for (const char *prop : {"enlisted", "hadToAttackThisCombat"}) {
        const TriggerSpec spec = specOf(QStringLiteral("Mode$ DamageDone | ValidSource$ Creature.%1 | "
                                                       "ValidTarget$ Opponent | CombatDamage$ True | Execute$ X")
                                            .arg(QLatin1String(prop)));
        EXPECT_EQ(spec.damageDone.unsupported,
                  QStringList{QStringLiteral("trigger-valid:ValidSource.") + QLatin1String(prop)})
            << prop;
    }
}

// The matcher answers each form from the facts a caller fills, and only Unknown when the fact is missing.
TEST(T8_070CombatRefs, MatcherAnswersFromFilledFacts)
{
    CardFacts f = creature();
    for (const char *prop : {"Creature.IsGoaded", "Creature.enlistedThisCombat", "Creature.hadToAttackThisCombat"}) {
        EXPECT_EQ(ValidSelector::parse(QString::fromLatin1(prop), {.allowCombatRefs = true}).matches(f), Match::Unknown)
            << prop;
    }
    f.combat.goadedKnown = true;
    f.combat.goaded = true;
    EXPECT_EQ(ValidSelector::parse("Creature.IsGoaded", {.allowCombatRefs = true}).matches(f), Match::Yes);
    f.combat.enlistedKnown = true;
    f.combat.enlistedThisCombat = true;
    EXPECT_EQ(ValidSelector::parse("Creature.enlistedThisCombat", {.allowCombatRefs = true}).matches(f), Match::Yes);
    f.combat.hadToAttackKnown = true;
    f.combat.hadToAttackThisCombat = true;
    EXPECT_EQ(ValidSelector::parse("Creature.hadToAttackThisCombat", {.allowCombatRefs = true}).matches(f), Match::Yes);
}

// A caller that has not opted in still refuses them: the flag is the caller's, not the property's.
TEST(T8_070CombatRefs, WithoutTheCallerOptInTheyStayRefused)
{
    EXPECT_FALSE(ValidSelector::parse("Creature.IsGoaded").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.enlistedThisCombat").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.hadToAttackThisCombat").isSupported());
}
