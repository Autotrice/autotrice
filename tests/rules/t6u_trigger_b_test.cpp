// T6U-TRIGGER-B: trigger parameters and trigger selectors no earlier slice owned.
// Scripts are made-up cards written in Forge's script syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

CardFace faceOf(const char *lines)
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n") +
                             QString::fromLatin1(lines))
        .faces[0];
}

QStringList triggerReasons(const char *lines, int index = 0)
{
    const CardFace face = faceOf(lines);
    if (index >= face.triggers.size()) {
        return {QStringLiteral("(no trigger)")};
    }
    for (const AbilitySupport &a : checkSupport(face).abilities) {
        if (a.source == QStringLiteral("T:") + QString::number(index)) {
            return a.reasons;
        }
    }
    return checkTriggerLine(face, face.triggers[index]);
}

TriggerSpec specOf(const char *mode)
{
    return TriggerSpec::parse(ScriptAbility::parse(QStringLiteral("Mode$ ") + QString::fromLatin1(mode)));
}

/// The rule of mode @p modeName that listens for @p event, asked about @p context.
bool eventMatches(const char *modeName, TriggerSpec::Event event, const TriggerSpec &spec, const TriggerContext &ctx)
{
    for (const TriggerMode &m : TriggerModeRegistry::instance().modes()) {
        if (m.name != QLatin1String(modeName)) {
            continue;
        }
        for (const TriggerEventRule &e : m.events) {
            if (e.event == event) {
                return e.matches(spec, ctx);
            }
        }
    }
    ADD_FAILURE() << "no rule for " << modeName;
    return false;
}

} // namespace

TEST(T6uTriggerB, SpellAbilityCastSplitsValidSASpellsAndAbilities)
{
    // Bill Potts: `Instant.YouCtrl,Sorcery.YouCtrl,Activated.YouCtrl` - both sides of the ValidSA$ are read.
    const TriggerSpec spec =
        specOf("SpellAbilityCast | ValidSA$ Instant.YouCtrl,Sorcery.YouCtrl,Activated.YouCtrl | "
               "ValidActivatingPlayer$ You | IsSingleTarget$ True | TargetsValid$ Card.Self | ActivationLimit$ 1 | "
               "Execute$ TrigCopy");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(QLatin1Char(',')).toStdString();
    TriggerContext ctx;
    ctx.turnPlayerKnown = true;
    ctx.casterIsController = true;
    ctx.spell.card.typesKnown = true;
    ctx.spell.card.types = {QStringLiteral("Instant")};
    ctx.spell.card.youControl = true;
    ctx.spellTargetEvent = true;
    ctx.spellOnlyTarget = true;
    ctx.spellTarget.card.isSource = true;
    EXPECT_TRUE(eventMatches("SpellCast", TriggerSpec::Event::SpellCast, spec, ctx));
    // A creature spell is neither alternative.
    ctx.spell.card.types = {QStringLiteral("Creature")};
    EXPECT_FALSE(eventMatches("SpellCast", TriggerSpec::Event::SpellCast, spec, ctx));
    // The activation side: an ability this player controls.
    TriggerContext activation;
    activation.facts.youControl = true;
    activation.spellTargetEvent = true;
    activation.spellOnlyTarget = true;
    activation.spellTarget.card.isSource = true;
    EXPECT_TRUE(eventMatches("AbilityCast", TriggerSpec::Event::AbilityActivated, spec, activation));
    activation.facts.youControl = false;
    EXPECT_FALSE(eventMatches("AbilityCast", TriggerSpec::Event::AbilityActivated, spec, activation));
}

TEST(T6uTriggerB, SpellAbilityCastSpellOnlySideDoesNotMatchAnActivation)
{
    // Feather: `Spell.nonCreature` names spells only; the AbilityActivated event never matches it.
    const TriggerSpec spec = specOf("SpellAbilityCast | ValidSA$ Spell.nonCreature | ValidActivatingPlayer$ You | "
                                    "IsSingleTarget$ True | TargetsValid$ Card.Self | Execute$ TrigChoose");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(QLatin1Char(',')).toStdString();
    TriggerContext ctx;
    ctx.turnPlayerKnown = true;
    ctx.casterIsController = true;
    ctx.spell.card.typesKnown = true;
    ctx.spell.card.types = {QStringLiteral("Enchantment")};
    ctx.spellTargetEvent = true;
    ctx.spellOnlyTarget = true;
    ctx.spellTarget.card.isSource = true;
    EXPECT_TRUE(eventMatches("SpellCast", TriggerSpec::Event::SpellCast, spec, ctx));
    TriggerContext activation;
    activation.facts.youControl = true;
    EXPECT_FALSE(eventMatches("AbilityCast", TriggerSpec::Event::AbilityActivated, spec, activation));
}

TEST(T6uTriggerB, SpellAbilityCastActivatedOnlySideDoesNotMatchASpell)
{
    // Jaya's Phoenix delayed trigger: `Activated.Loyalty` names a loyalty ability only.
    const TriggerSpec spec =
        specOf("SpellAbilityCast | ValidSA$ Activated.Loyalty | ValidActivatingPlayer$ You | Execute$ EffTrigCopy");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(QLatin1Char(',')).toStdString();
    TriggerContext spell;
    spell.turnPlayerKnown = true;
    spell.casterIsController = true;
    EXPECT_FALSE(eventMatches("SpellCast", TriggerSpec::Event::SpellCast, spec, spell));
    TriggerContext activation;
    activation.facts.youControl = true;
    activation.activationKinds = {QStringLiteral("Loyalty")};
    EXPECT_TRUE(eventMatches("AbilityCast", TriggerSpec::Event::AbilityActivated, spec, activation));
    activation.activationKinds = {QStringLiteral("TapCost")};
    EXPECT_FALSE(eventMatches("AbilityCast", TriggerSpec::Event::AbilityActivated, spec, activation));
}

TEST(T6uTriggerB, SpellAbilityCastReadsValidCardForSpellAndSource)
{
    // Kai Winn: `ValidCard$ Card.NamedCard` judges the spell and the ability's source by the chosen name.
    const TriggerSpec spec = specOf("SpellAbilityCast | ValidCard$ Card.NamedCard | ValidSA$ Spell,Activated | "
                                    "ValidActivatingPlayer$ Opponent | Execute$ TrigLoseLife");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(QLatin1Char(',')).toStdString();
    TriggerContext spell;
    spell.turnPlayerKnown = true;
    spell.casterIsController = false;
    spell.spell.card.name = QStringLiteral("Grizzly Bears");
    spell.spell.card.nameKnown = true;
    spell.spell.card.sourceChosenKnown = true;
    spell.spell.card.sourceChosenName = QStringLiteral("Grizzly Bears");
    EXPECT_TRUE(eventMatches("SpellCast", TriggerSpec::Event::SpellCast, spec, spell));
    spell.spell.card.name = QStringLiteral("Bear Cub");
    EXPECT_FALSE(eventMatches("SpellCast", TriggerSpec::Event::SpellCast, spec, spell));
    TriggerContext activation;
    activation.facts.youControl = false;
    activation.facts.name = QStringLiteral("Grizzly Bears");
    activation.facts.nameKnown = true;
    activation.facts.sourceChosenKnown = true;
    activation.facts.sourceChosenName = QStringLiteral("Grizzly Bears");
    EXPECT_TRUE(eventMatches("AbilityCast", TriggerSpec::Event::AbilityActivated, spec, activation));
    activation.facts.name = QStringLiteral("Bear Cub");
    EXPECT_FALSE(eventMatches("AbilityCast", TriggerSpec::Event::AbilityActivated, spec, activation));
}

TEST(T6uTriggerB, DiscardedTriggerControllerIsReadForASelfDiscard)
{
    // Bartered Cow / Calim: the trigger belongs to the discarded card's controller, which is the watcher itself.
    EXPECT_TRUE(triggerReasons("T:Mode$ Discarded | ValidCard$ Card.Self | Execute$ TrigDraw | "
                               "TriggerController$ TriggeredCardController\n"
                               "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n")
                    .isEmpty());
    // A card that could belong to another player keeps an ordinary offer manual.
    EXPECT_EQ(triggerReasons("T:Mode$ Discarded | ValidCard$ Card | Execute$ TrigDraw | "
                             "TriggerController$ TriggeredCardController\n"
                             "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"),
              QStringList{QStringLiteral("trigger-param:Discarded.TriggerController")});
}

TEST(T6uTriggerB, DamageTriggerControllerIsReadForTheSourceItself)
{
    // Emperor's Vanguard and friends: the source's controller controls the trigger; for Card.Self that is the watcher.
    EXPECT_TRUE(triggerReasons("T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | "
                               "CombatDamage$ True | Execute$ TrigDraw | "
                               "TriggerController$ TriggeredSourceController\n"
                               "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n")
                    .isEmpty());
    // Another Sliver could deal the damage: its controller is not the watcher's, so the offer stays manual.
    EXPECT_EQ(triggerReasons("T:Mode$ DamageDone | ValidSource$ Sliver | ValidTarget$ Player | CombatDamage$ True | "
                             "Execute$ TrigDraw | TriggerController$ TriggeredSourceController\n"
                             "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"),
              QStringList{QStringLiteral("trigger-param:DamageDone.TriggerController")});
}

TEST(T6uTriggerB, DamageDoneOnceReadsActiveZonesAsTriggerZones)
{
    // Sower of Discord: `ActiveZones$ Battlefield` is where the source watches from, the default zone. (The line has
    // other gaps, so only this parameter is judged here.)
    const QStringList battlefield =
        triggerReasons("T:Mode$ DamageDoneOnce | ActiveZones$ Battlefield | ValidTarget$ Player.Chosen | "
                       "Execute$ TrigLoseLife\n"
                       "SVar:TrigLoseLife:DB$ LoseLife | Defined$ ChosenPlayer | LifeAmount$ 1\n");
    EXPECT_FALSE(battlefield.contains(QStringLiteral("trigger-param:DamageDoneOnce.ActiveZones")))
        << battlefield.join(QLatin1Char(',')).toStdString();
    // Another zone would change where the watcher sits; that stays manual.
    EXPECT_TRUE(triggerReasons("T:Mode$ DamageDoneOnce | ActiveZones$ Graveyard | ValidTarget$ Player | "
                               "Execute$ TrigLoseLife\n"
                               "SVar:TrigLoseLife:DB$ LoseLife | Defined$ Player | LifeAmount$ 1\n")
                    .contains(QStringLiteral("trigger-param:DamageDoneOnce.ActiveZones")));
}

TEST(T6uTriggerB, LandPlayedActivatingPlayerIsTheLandController)
{
    EXPECT_TRUE(triggerReasons("T:Mode$ LandPlayed | ValidCard$ Land.Legendary+YouCtrl | ValidActivatingPlayer$ You | "
                               "Execute$ TrigDraw\n"
                               "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n")
                    .isEmpty());
    const TriggerSpec spec =
        specOf("LandPlayed | ValidCard$ Land.Legendary | ValidActivatingPlayer$ You | Execute$ TrigDraw");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(QLatin1Char(',')).toStdString();
    TriggerContext ctx;
    ctx.facts.typesKnown = true;
    ctx.facts.types = {QStringLiteral("Land"), QStringLiteral("Legendary")};
    ctx.facts.youControl = true;
    EXPECT_TRUE(eventMatches("LandPlayed", TriggerSpec::Event::LandPlayed, spec, ctx));
    ctx.facts.youControl = false; // an opponent played it
    EXPECT_FALSE(eventMatches("LandPlayed", TriggerSpec::Event::LandPlayed, spec, ctx));
}

TEST(T6uTriggerB, RolledDieHighestResultMatchesTheDieTop)
{
    // Netherese Puzzle-Ward: `ValidResult$ Highest` is the die's highest natural result.
    const TriggerSpec spec = specOf("RolledDie | Natural$ True | ValidResult$ Highest | ValidPlayer$ You | "
                                    "Execute$ TrigDraw");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(QLatin1Char(',')).toStdString();
    TriggerContext ctx;
    ctx.subjectIsController = true;
    ctx.rolledSides = 6;
    ctx.rolledResult = 6;
    EXPECT_TRUE(eventMatches("RolledDie", TriggerSpec::Event::RolledDie, spec, ctx));
    ctx.rolledResult = 5;
    EXPECT_FALSE(eventMatches("RolledDie", TriggerSpec::Event::RolledDie, spec, ctx));
    // Without the die's sides the result cannot be judged as the top.
    ctx.rolledSides = 0;
    ctx.rolledResult = 6;
    EXPECT_FALSE(eventMatches("RolledDie", TriggerSpec::Event::RolledDie, spec, ctx));
}
