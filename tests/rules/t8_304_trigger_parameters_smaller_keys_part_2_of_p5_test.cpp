// t8-304 part 5: Mode$ DamageDone TargetRelativeToSource$ Player.CardOwner (The Beast, Deathless Prince): the damaged
// thing must be the player who owns the damage source. Other values of the key stay refused.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const char *relative)
{
    return TriggerSpec::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ DamageDone | ValidSource$ Creature | TargetRelativeToSource$ ") +
        QString::fromLatin1(relative) +
        QStringLiteral(" | ValidTarget$ Player | CombatDamage$ True | TriggerZones$ Battlefield | Execute$ X")));
}

TriggerContext context(bool toPlayer, bool toOwner)
{
    TriggerContext c;
    c.damageToPlayer = toPlayer;
    c.damageCombat = true;
    c.damageAmount = 3;
    c.damageTargetIsSourceOwner = toOwner;
    c.facts.typesKnown = true;
    c.facts.types = {QStringLiteral("Creature")};
    return c;
}

bool matches(const TriggerSpec &spec, const TriggerContext &c)
{
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::DamageDone);
    return rule && rule->matches(spec, c);
}

} // namespace

TEST(T8304DamageDone, CardOwnerFormIsRead)
{
    const TriggerSpec spec = specOf("Player.CardOwner");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_TRUE(spec.damageDone.targetIsSourceOwner);
}

TEST(T8304DamageDone, OffersOnlyWhenTheOwnerIsHit)
{
    const TriggerSpec spec = specOf("Player.CardOwner");
    EXPECT_TRUE(matches(spec, context(true, true)));
    EXPECT_FALSE(matches(spec, context(true, false))) << "damage to another player";
    EXPECT_FALSE(matches(spec, context(false, true))) << "damage to a permanent";
}

TEST(T8304DamageDone, OtherRelativeFormsStayRefused)
{
    for (const char *form : {"Player.Controller", "Creature.Self"}) {
        const TriggerSpec spec = specOf(form);
        EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("trigger-param:DamageDone.TargetRelativeToSource")))
            << form;
    }
}
