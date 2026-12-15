// BecomesTarget ValidSource$ Spell[.YouCtrl|.OppCtrl]: parsed as spell-only; Spell.Aura / Spell.Self stay manual.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
TriggerSpec specOf(const char *source)
{
    return TriggerSpec::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ BecomesTarget | ValidTarget$ Card.Self | ValidSource$ ") + QString::fromLatin1(source) +
        QStringLiteral(" | TriggerZones$ Battlefield | Execute$ X")));
}

TriggerContext context(bool known, bool yours, bool spell)
{
    TriggerContext c;
    c.sourceKnown = known;
    c.sourceIsController = yours;
    c.sourceIsSpell = spell;
    c.facts.typesKnown = true;
    c.facts.types = {QStringLiteral("Creature")};
    c.facts.isSource = true;
    c.facts.youControl = true;
    return c;
}

bool matches(const TriggerSpec &spec, const TriggerContext &c)
{
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::BecomesTarget);
    return rule && rule->matches(spec, c);
}
} // namespace

TEST(BecomesTargetSpellSpecTest, SpellFormsAreSupported)
{
    for (const char *form : {"Spell", "Spell.YouCtrl", "Spell.OppCtrl"}) {
        const TriggerSpec spec = specOf(form);
        EXPECT_TRUE(spec.unsupported.isEmpty()) << form << ": " << spec.unsupported.join(",").toStdString();
        EXPECT_TRUE(spec.sourceSpellOnly) << form;
    }
    EXPECT_FALSE(specOf("SpellAbility.YouCtrl").sourceSpellOnly);
}

TEST(BecomesTargetSpellSpecTest, OtherSpellFormsStayManual)
{
    for (const char *form : {"Spell.Aura", "Spell.Self", "Spell.Creature"}) {
        EXPECT_FALSE(specOf(form).unsupported.isEmpty()) << form;
    }
}

TEST(BecomesTargetSpellSpecTest, SpellRequiresASpellSource)
{
    const TriggerSpec any = specOf("Spell");
    EXPECT_TRUE(matches(any, context(true, true, true)));
    EXPECT_TRUE(matches(any, context(true, false, true)));
    EXPECT_FALSE(matches(any, context(true, true, false))) << "an ability is not a spell";
    const TriggerSpec you = specOf("Spell.YouCtrl");
    EXPECT_TRUE(matches(you, context(true, true, true)));
    EXPECT_FALSE(matches(you, context(true, false, true)));
    EXPECT_FALSE(matches(you, context(true, true, false)));
    const TriggerSpec opp = specOf("Spell.OppCtrl");
    EXPECT_TRUE(matches(opp, context(true, false, true)));
    EXPECT_FALSE(matches(opp, context(true, true, true)));
    EXPECT_FALSE(matches(opp, context(false, false, true))) << "unknown controller never matches OppCtrl";
}

TEST(BecomesTargetSpellSpecTest, SpellAbilityStillAcceptsAbilities)
{
    EXPECT_TRUE(matches(specOf("SpellAbility.YouCtrl"), context(true, true, false)));
}
