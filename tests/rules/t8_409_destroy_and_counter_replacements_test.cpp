// T8-409: Destroy and counter replacements. A `Card.Self` Destroy line with `Regeneration$ True` and a plain
// `DB$ Regeneration | Defined$ ReplacedCard` body is the card's own "if it would be destroyed, regenerate it"
// replacement (read as SelfRegeneration). An Effect-held AddCounter amount line parses as a CounterAmountLine.
// The counter grant still reads spell subjects only: shielding abilities needs the counter path to judge them.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
ReplacementSpec parseLine(const QString &line, const QString &extra = QString())
{
    const QString text = QStringLiteral("Name:Test\nTypes:Creature Troll\n") + line + QLatin1Char('\n') + extra;
    const CardFace face = CardScript::parse(text).faces[0];
    return ReplacementSpec::parse(face, face.replacements[0]);
}
} // namespace

TEST(DestroyAndCounterReplacements, SelfRegenerationShapeIsRead)
{
    const ReplacementSpec s =
        parseLine("R:Event$ Destroy | ActiveZones$ Battlefield | ValidCard$ Card.Self | Regeneration$ True | "
                  "ReplaceWith$ DBRegeneration | Description$ If CARDNAME would be destroyed, regenerate it.",
                  "SVar:DBRegeneration:DB$ Regeneration | Defined$ ReplacedCard");
    EXPECT_EQ(s.kind, ReplacementSpec::SelfRegeneration);
    EXPECT_TRUE(s.isApplied());
}

TEST(DestroyAndCounterReplacements, SelfRegenerationWithoutActiveZonesIsRead)
{
    const ReplacementSpec s =
        parseLine("R:Event$ Destroy | ValidCard$ Card.Self | Regeneration$ True | ReplaceWith$ DBRegeneration",
                  "SVar:DBRegeneration:DB$ Regeneration | Defined$ ReplacedCard");
    EXPECT_EQ(s.kind, ReplacementSpec::SelfRegeneration);
}

TEST(DestroyAndCounterReplacements, SelfRegenerationRefusesOtherShapes)
{
    // Another subject: only the card's own destruction is read here.
    EXPECT_EQ(parseLine("R:Event$ Destroy | ValidCard$ Creature | Regeneration$ True | ReplaceWith$ DBRegeneration",
                        "SVar:DBRegeneration:DB$ Regeneration | Defined$ ReplacedCard")
                  .kind,
              ReplacementSpec::Unsupported);
    // No Regeneration$ True flag.
    EXPECT_EQ(parseLine("R:Event$ Destroy | ValidCard$ Card.Self | ReplaceWith$ DBRegeneration",
                        "SVar:DBRegeneration:DB$ Regeneration | Defined$ ReplacedCard")
                  .kind,
              ReplacementSpec::Unsupported);
    // The body regenerates something else.
    EXPECT_EQ(parseLine("R:Event$ Destroy | ValidCard$ Card.Self | Regeneration$ True | ReplaceWith$ DBRegeneration",
                        "SVar:DBRegeneration:DB$ Regeneration | Defined$ Self")
                  .kind,
              ReplacementSpec::Unsupported);
    // The body does more than the plain regeneration.
    EXPECT_EQ(parseLine("R:Event$ Destroy | ValidCard$ Card.Self | Regeneration$ True | ReplaceWith$ DBRegeneration",
                        "SVar:DBRegeneration:DB$ Regeneration | Defined$ ReplacedCard | SubAbility$ DBOther\n"
                        "SVar:DBOther:DB$ Draw | NumCards$ 1")
                  .kind,
              ReplacementSpec::Unsupported);
    // A line active outside the battlefield.
    EXPECT_EQ(parseLine("R:Event$ Destroy | ActiveZones$ Graveyard | ValidCard$ Card.Self | Regeneration$ True | "
                        "ReplaceWith$ DBRegeneration",
                        "SVar:DBRegeneration:DB$ Regeneration | Defined$ ReplacedCard")
                  .kind,
              ReplacementSpec::Unsupported);
}

TEST(DestroyAndCounterReplacements, EffectHeldAddCounterAmountLineParses)
{
    // Brad Boimler, Eager Ensign / Prairie Dog: the Effect's replacement line is a counter amount line.
    const ReplacementSpec s =
        parseLine("R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
                  "ReplaceWith$ AddOneMoreCounters",
                  "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ChooseCounter$ True | Amount$ X\n"
                  "SVar:X:ReplaceCount$CounterNum/Plus.1");
    EXPECT_EQ(s.kind, ReplacementSpec::CounterAmountLine);
    EXPECT_TRUE(s.isApplied());
    EXPECT_EQ(s.counterAmount.mode, ReplacementSpec::CounterAmount::PlusOne);
}

TEST(DestroyAndCounterReplacements, CounterGrantStillOnlyReadsSpellSubjects)
{
    // Spider-Punk names ability subjects too. The counter path only judges shields for spells, so accepting the
    // line would let a countered ability through: it stays manual until abilities are shielded there too.
    EXPECT_EQ(parseLine("R:Event$ Counter | ValidSA$ Spell | Layer$ CantHappen | ActiveZones$ Battlefield").kind,
              ReplacementSpec::GrantedCantBeCountered);
    EXPECT_EQ(
        parseLine(
            "R:Event$ Counter | ValidSA$ Spell,Activated,Triggered | Layer$ CantHappen | ActiveZones$ Battlefield")
            .kind,
        ReplacementSpec::Unsupported);
}
