// t5b-static-cost-mod: the ReduceCost / RaiseCost shapes the static cost check reads on its own, and the ones that
// still need a fact only the pricing seam (server_mana.cpp) can carry. Lines are `S:` values as in Forge scripts;
// the cards are not copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
QStringList reasons(const char *line, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.svars = svars;
    return checkStaticLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
}

CostModifier mod(const char *line, const QMap<QString, QString> &svars = {})
{
    return CostModifier::parse(ScriptAbility::parse(QString::fromLatin1(line)), svars);
}

bool hasReason(const QStringList &list, const char *reason)
{
    return list.contains(QString::fromLatin1(reason));
}

CardFacts creature(const QStringList &types)
{
    CardFacts card;
    card.typesKnown = true;
    card.types = types;
    return card;
}
} // namespace

TEST(StaticCostMod, PlainSpellFilterIsSupported)
{
    // `ValidSpell$ Spell` only says the static prices spells: every spell matches it, so it adds no filter.
    const char *line = "Mode$ RaiseCost | ValidCard$ Card | Activator$ Opponent | ValidSpell$ Spell | Amount$ 1 | "
                       "Condition$ PlayerTurn";
    EXPECT_TRUE(reasons(line).isEmpty()) << reasons(line).join(',').toStdString();
    const CostModifier m = mod(line);
    EXPECT_TRUE(m.isSupported());
    EXPECT_EQ(m.applies, CostModifier::Applies::Spell);
    EXPECT_EQ(m.validSpell, "Spell");
    EXPECT_EQ(m.amount, 1);

    // The same filter on a ReduceCost is plain too, and a typed spell price keeps its type.
    EXPECT_TRUE(
        reasons("Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Spell | Activator$ You | Amount$ 2").isEmpty());
    EXPECT_EQ(mod("Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | ValidSpell$ Spell | Amount$ 2").applies,
              CostModifier::Applies::Spell);
}

TEST(StaticCostMod, SpellFiltersTheServerCannotTestStayManual)
{
    // A cast mode the pricing seam knows (Flashback is offered) is read by the shared selector.
    EXPECT_TRUE(reasons("Mode$ RaiseCost | ValidCard$ Card | ValidSpell$ Spell.Flashback | Activator$ Opponent | "
                        "Amount$ 2")
                    .isEmpty());
    EXPECT_EQ(mod("Mode$ RaiseCost | ValidCard$ Card | ValidSpell$ Spell.Flashback | Activator$ Opponent | Amount$ 2")
                  .applies,
              CostModifier::Applies::Spell);
    // `Static.MorphUp` is a special action (turning a morph face up), not a spell: it gets its own kind so it never
    // prices an ordinary spell.
    const CostModifier morph =
        mod("Mode$ RaiseCost | ValidCard$ Creature.faceDown | ValidSpell$ Static.MorphUp | Amount$ 2");
    EXPECT_TRUE(morph.isSupported()) << morph.reasons.join(',').toStdString();
    EXPECT_EQ(morph.applies, CostModifier::Applies::SpecialAction);
    // A mixed list is not half-applied: the Activated alternative is not checked when pricing a spell.
    EXPECT_TRUE(hasReason(reasons("Mode$ RaiseCost | ValidCard$ Card | Activator$ Opponent | ValidSpell$ "
                                  "Spell,Activated.!ManaAbility | Amount$ 1 | Condition$ PlayerTurn"),
                          "static:RaiseCost:validSpell:Spell,Activated.!ManaAbility"));
}

TEST(StaticCostMod, LemurIsACreatureTypeSoNonLemurMatches)
{
    // The subtype table is the official list: a missing type made `nonLemur` an unsupported property.
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Creature.nonLemur"));
    ASSERT_TRUE(sel.isSupported()) << sel.unsupported.join(',').toStdString();
    EXPECT_EQ(sel.matches(creature({"Creature", "Lemur"})), Match::No);
    EXPECT_EQ(sel.matches(creature({"Creature", "Elf"})), Match::Yes);
    // Types the server does not know stay Unknown, never a guessed Yes/No.
    CardFacts unknown;
    EXPECT_EQ(sel.matches(unknown), Match::Unknown);
}

TEST(StaticCostMod, NonLemurCostLineIsFullyRead)
{
    // "The first non-Lemur creature spell with flying you cast during each of your turns costs {1} less."
    const char *line = "Mode$ ReduceCost | ValidCard$ Creature.nonLemur+withFlying+YouCtrl | Type$ Spell | Activator$ "
                       "You | Amount$ 1 | Condition$ PlayerTurn | CheckSVar$ X | SVarCompare$ EQ0";
    EXPECT_TRUE(reasons(line).isEmpty()) << reasons(line).join(',').toStdString();
    EXPECT_TRUE(mod(line).isSupported());
}

TEST(StaticCostMod, PricingSeamLeftoversStayManual)
{
    // Each of these needs a fact the pricing seam (server_mana.cpp) owns, so it is listed rather than half-read.

    // The spell was cast through the static's own play permission: read as `ValidSpell$ Spell.MayPlaySource`.
    EXPECT_TRUE(reasons("Mode$ RaiseCost | ValidCard$ Card.IsRemembered+CastSa Spell.MayPlaySource | "
                        "AffectedZone$ Exile | Type$ Spell | Amount$ 2")
                    .isEmpty());

    // The activator is the player the Aura enchants: read since #3454. A player the seam can't name stays listed.
    EXPECT_TRUE(reasons("Mode$ RaiseCost | ValidCard$ Card.NamedCard | Type$ Spell | Activator$ Player.EnchantedBy | "
                        "Amount$ 2")
                    .isEmpty());
    EXPECT_TRUE(hasReason(reasons("Mode$ RaiseCost | ValidCard$ Card.NamedCard | Type$ Spell | Activator$ "
                                  "Player.Chosen | Amount$ 2"),
                          "static:RaiseCost:activator:Player.Chosen"));

    // An amount with no SVar behind it names nothing the server can count.
    EXPECT_TRUE(hasReason(reasons("Mode$ RaiseCost | ValidCard$ Card.Self | Type$ Spell | Amount$ IncreaseCost | "
                                  "Relative$ True | Cost$ W U | EffectZone$ All"),
                          "static:RaiseCost:amount:IncreaseCost"));

    // "for each target they have": the spell's own targets, read since #3454, but only with `Relative$ True`.
    EXPECT_TRUE(reasons("Mode$ RaiseCost | Activator$ Opponent | Type$ Spell | Amount$ X | Relative$ True",
                        {{"X", "TargetedObjectsDistinct$Amount"}})
                    .isEmpty());
    EXPECT_TRUE(hasReason(reasons("Mode$ RaiseCost | Activator$ Opponent | Type$ Spell | Amount$ X",
                                  {{"X", "TargetedObjectsDistinct$Amount"}}),
                          "static:RaiseCost:amount:X"));

    // The amount is what a linked cost paid during this cast, not something on the board.
    EXPECT_TRUE(hasReason(reasons("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ Tapped | "
                                  "EffectZone$ All | Relative$ True",
                                  {{"Tapped", "Number$0"}}),
                          "static:ReduceCost:cond:Relative"));
}

TEST(StaticCostMod, BoardCountsAndTalliesAreAlreadyRead)
{
    // Re-checked against the current tree: these shapes from the coverage report no longer block.
    EXPECT_TRUE(reasons("Mode$ RaiseCost | Activator$ Player | Type$ Spell | Amount$ X | Relative$ True",
                        {{"X", "Count$ThisTurnCast_Card.YouCtrl"}})
                    .isEmpty());
    EXPECT_TRUE(reasons("Mode$ RaiseCost | ValidCard$ Artifact | Activator$ Player | Type$ Spell | Amount$ X | "
                        "Relative$ True",
                        {{"X", "Count$Valid Artifact.YouCtrl"}})
                    .isEmpty());
    EXPECT_TRUE(reasons("Mode$ RaiseCost | ValidCard$ Card.Self+wasCastFromCommand | Type$ Spell | Cost$ PayLife<X> | "
                        "EffectZone$ Stack")
                    .isEmpty());
}

// #2533: X isn't known where a cost is priced, so a filter on it stays manual.
TEST(StaticCostMod, AnXCostSpellFilterStaysManual)
{
    EXPECT_FALSE(reasons("Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Spell.XCostGE3 | Activator$ You | Amount$ 1")
                     .isEmpty());
}
