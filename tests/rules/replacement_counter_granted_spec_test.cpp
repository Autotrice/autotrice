// R:Event$ Counter | ValidSA$ Spell... | Layer$ CantHappen | ActiveZones$ Battlefield on a permanent: spells it names
// can't be countered. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
ReplacementSpec parseReplacement(const char *line, CardFace &face)
{
    face.replacements.append(ScriptAbility::parse(QString::fromLatin1(line)));
    return ReplacementSpec::parse(face, face.replacements.last());
}
} // namespace

TEST(ReplacementCounterGrantedSpecTest, ValidSaFormIsApplied)
{
    for (const char *line : {"Event$ Counter | ValidSA$ Spell.Creature+YouCtrl | Layer$ CantHappen | ActiveZones$ "
                             "Battlefield | Description$ Creature spells you control can't be countered.",
                             "Event$ Counter | ValidSA$ Spell.YouCtrl,Spell.Elf | Layer$ CantHappen | ActiveZones$ "
                             "Battlefield",
                             "Event$ Counter | ValidCard$ Card.nonCreature+YouCtrl | ValidSA$ Spell | Layer$ "
                             "CantHappen | ActiveZones$ Battlefield"}) {
        CardFace face;
        const ReplacementSpec spec = parseReplacement(line, face);
        EXPECT_EQ(spec.kind, ReplacementSpec::GrantedCantBeCountered) << line;
        EXPECT_TRUE(spec.isApplied()) << line;
        EXPECT_EQ(spec.events, ReplacementSpec::CounterEvent) << line;
        EXPECT_FALSE(checkSupport(face).vetoedByReplacement) << line;
    }
}

TEST(ReplacementCounterGrantedSpecTest, SelectorsAreKept)
{
    CardFace face;
    const ReplacementSpec spec = parseReplacement(
        "Event$ Counter | ValidSA$ Spell.Creature+YouCtrl,Spell.Elf | Layer$ CantHappen | ActiveZones$ Battlefield",
        face);
    EXPECT_EQ(spec.counterGrant.spells.size(), 2);
    EXPECT_FALSE(spec.counterGrant.hasValidCard);
}

TEST(ReplacementCounterGrantedSpecTest, OutOfScopeFormsStayUnsupported)
{
    for (const char *line :
         {"Event$ Counter | ValidSA$ Spell.YouCtrl | ValidCause$ Card.Other | Layer$ CantHappen | ActiveZones$ "
          "Battlefield",
          "Event$ Counter | ValidSA$ Spell.YouCtrl | Secondary$ True | Layer$ CantHappen | ActiveZones$ Battlefield",
          "Event$ Counter | ValidSA$ Spell,Activated | Layer$ CantHappen | ActiveZones$ Battlefield",
          "Event$ Counter | ValidSA$ Activated | Layer$ CantHappen | ActiveZones$ Battlefield",
          "Event$ Counter | ValidSA$ Spell.YouCtrl | Layer$ CantHappen",
          "Event$ Counter | ValidSA$ Spell.YouCtrl | Layer$ CantHappen | ActiveZones$ Graveyard",
          "Event$ Counter | ValidSA$ Spell.YouCtrl | ActiveZones$ Battlefield",
          "Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen | ActiveZones$ Battlefield"}) {
        CardFace face;
        EXPECT_EQ(parseReplacement(line, face).kind, ReplacementSpec::Unsupported) << line;
    }
}

TEST(ReplacementCounterGrantedSpecTest, SelfFormIsUnchanged)
{
    CardFace face;
    EXPECT_EQ(parseReplacement("Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen", face).kind,
              ReplacementSpec::SelfCantBeCountered);
}
