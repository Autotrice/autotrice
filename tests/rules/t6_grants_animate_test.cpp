// T6-GRANTS-ANIMATE: the second pass over what an Animate hands the animated permanent: replacement
// effects, static abilities (and their sub-modes), Abilities$ cost / restriction forms, triggers that
// live in exile, and sVars. Each script below is the shape a real Forge card uses, with a made-up card.
// The cases at the end assert what intentionally stays manual, with its reason.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>

using namespace rules;

namespace
{
AnimateSpec parseAnimate(const QString &line, const QString &extra = {})
{
    const CardScript script = CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + line +
                                                QLatin1Char('\n') + extra);
    return AnimateSpec::parse(script.faces[0].abilities.value(0), script.faces[0].svars);
}

void expectSupported(const QString &line, const QString &extra = {})
{
    const AnimateSpec spec = parseAnimate(line, extra);
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
}

void expectRefused(const QString &reason, const QString &line, const QString &extra = {})
{
    const AnimateSpec spec = parseAnimate(line, extra);
    EXPECT_FALSE(spec.isSupported());
    EXPECT_TRUE(spec.unsupported.join(",").contains(reason))
        << reason.toStdString() << " in " << spec.unsupported.join(",").toStdString();
}
} // namespace

// A static that sets P/T from a live count on the permanent itself (Beorn's Hospitality, Chimeric Mass,
// Myth Realized, Ms. Marvel).
TEST(T6GrantsAnimate, SelfPtStaticReadsALiveCount)
{
    expectSupported("Animate | Defined$ Self | Types$ Creature,Bear | staticAbilities$ St | Duration$ Permanent",
                    "SVar:St:Mode$ Continuous | AffectedDefined$ Self | SetPower$ X | SetToughness$ X\n"
                    "SVar:X:Count$Valid Land.YouCtrl");
    expectSupported("Animate | Defined$ Self | staticAbilities$ St",
                    "SVar:St:Mode$ Continuous | AffectedDefined$ Self | EffectZone$ Battlefield | SetPower$ Y | "
                    "SetToughness$ Y\nSVar:Y:Count$CardCounters.CHARGE");
    expectSupported(
        "Animate | Defined$ Self | staticAbilities$ St",
        "SVar:St:Mode$ Continuous | AffectedDefined$ Self | SetPower$ X\nSVar:X:Count$ValidHand Card.YouOwn");
}

// A combat-mode static granted to the permanent itself (Garruk, Savage Herald; Full Steam Ahead).
TEST(T6GrantsAnimate, CombatStaticModes)
{
    expectSupported("AnimateAll | ValidCards$ Creature.YouCtrl | staticAbilities$ St",
                    "SVar:St:Mode$ AssignCombatDamageAsUnblocked | ValidCard$ Card.Self | Optional$ True");
    expectSupported("AnimateAll | ValidCards$ Creature.YouCtrl | staticAbilities$ St",
                    "SVar:St:Mode$ MinMaxBlocker | ValidCard$ Card.Self | Max$ 1");
}

// A granted CantRegenerate whose ValidCard names a combat relation is not read: the selector cannot be judged
// from the granted static.
TEST(T6GrantsAnimate, CantRegenerateOnCombatRelationStaysManual)
{
    expectRefused("grants:staticAbilities.CantRegenerate", "Animate | Defined$ Self | staticAbilities$ St",
                  "SVar:St:Mode$ CantRegenerate | ValidCard$ Creature.blockingSource");
}

// A granted CantSacrifice protects the permanent itself; one about other permanents is not read.
TEST(T6GrantsAnimate, CantSacrificeOnlyForThePermanentItself)
{
    expectSupported("Animate | ValidTgts$ Creature | staticAbilities$ St",
                    "SVar:St:Mode$ CantSacrifice | ValidCard$ Card.Self");
    expectRefused("grants:staticAbilities.CantSacrifice", "Animate | ValidTgts$ Creature | staticAbilities$ St",
                  "SVar:St:Mode$ CantSacrifice | ValidCard$ Creature.YouCtrl");
}

// Abilities$ whose cost the payer can read: an X mana cost (Lavaclaw Reaches). The X is announced by the
// activator.
TEST(T6GrantsAnimate, AbilityCostX)
{
    expectSupported("Animate | Defined$ Self | Abilities$ A",
                    "SVar:A:AB$ Pump | Cost$ X | Defined$ Self | NumAtt$ +X\nSVar:X:Count$xPaid");
}

// Removing a counter from the permanent as a cost (Life Matrix) is not paid by the activate path yet.
TEST(T6GrantsAnimate, AbilityCostSubCounterStaysManual)
{
    expectRefused("grants:Abilities.cost", "Animate | Defined$ Targeted | Abilities$ A",
                  "SVar:A:AB$ Regenerate | Cost$ SubCounter<1/MATRIX>");
}

// A static's ReduceCost is priced for the receiver like a Continuous AddStaticAbility$ one.
TEST(T6GrantsAnimate, ReduceCostStatic)
{
    expectSupported("Animate | ValidTgts$ Creature | staticAbilities$ St",
                    "SVar:St:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1");
}

// A trigger that lives in exile while the animated card is exiled (Tawnos Endures; Cosima) is offered from there since
// #2964. One that lives in the graveyard stays manual.
TEST(T6GrantsAnimate, TriggerZonesExileIsReadAndGraveyardStaysManual)
{
    const QString line = "Animate | Defined$ Remembered | Duration$ Permanent | Triggers$ T";
    const QString trigger = "SVar:T:Mode$ Phase | Phase$ Upkeep | TriggerZones$ %1 | Execute$ D | ValidPlayer$ You\n"
                            "SVar:D:DB$ ChangeZone | Defined$ Self | Origin$ %1 | Destination$ Battlefield";
    expectSupported(line, trigger.arg(QStringLiteral("Exile")));
    expectRefused("grants:Triggers.zone:Graveyard", line, trigger.arg(QStringLiteral("Graveyard")));
}

// Replacements$ from an animation buff: "if it would die, exile it instead" (Can't Stay Away, Geth) is carried by the
// buff (#2682). There is no general replacement grant, so any other replacement stays manual.
TEST(T6GrantsAnimate, OnlyExileInsteadReplacementsAreGranted)
{
    const QString line = "Animate | Defined$ ParentTarget | Duration$ Permanent | Replacements$ R";
    const QString event = "SVar:R:Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | "
                          "Destination$ Graveyard | ValidCard$ Card.Self | ReplaceWith$ E\n"
                          "SVar:E:DB$ ChangeZone | Origin$ Battlefield | Destination$ %1 | Defined$ ReplacedCard";
    expectSupported(line, event.arg(QStringLiteral("Exile")));
    EXPECT_TRUE(parseAnimate(line, event.arg(QStringLiteral("Exile"))).exileIfDies);
    expectRefused("grants:Replacements", line, event.arg(QStringLiteral("Hand")));
}
