// "This spell can't be countered" (Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen) is an
// applied replacement; conditional or global forms stay Unsupported. Scripts are made-up cards.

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

TEST(SelfUncounterableSpecTest, PlainSelfFormIsApplied)
{
    CardFace face;
    const ReplacementSpec spec = parseReplacement(
        "Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen | Description$ This spell can't be "
        "countered.",
        face);
    EXPECT_EQ(spec.kind, ReplacementSpec::SelfCantBeCountered);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_TRUE(spec.selfOnly);
    EXPECT_EQ(spec.events, ReplacementSpec::CounterEvent);
}

TEST(SelfUncounterableSpecTest, ConditionalAndGlobalFormsStayUnsupported)
{
    for (const char *line :
         {// A condition whose comparison is not read.
          "Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen | CheckSVar$ X | SVarCompare$ XX5",
          // A zone where the shield never is.
          "Event$ Counter | ValidSA$ Spell | Layer$ CantHappen | ActiveZones$ Graveyard",
          // An ability kind in ValidSA$.
          "Event$ Counter | ValidCard$ Card.Other | ValidSA$ Activated | Layer$ CantHappen",
          "Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell,Activated | Layer$ CantHappen"}) {
        CardFace face;
        EXPECT_EQ(parseReplacement(line, face).kind, ReplacementSpec::Unsupported) << line;
    }
}

TEST(SelfUncounterableSpecTest, ReadableConditionalAndGlobalFormsAreApplied)
{
    // automated by #1793: a readable condition on the self form, and battlefield grants without ActiveZones$.
    {
        CardFace face;
        EXPECT_EQ(parseReplacement("Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen | "
                                   "CheckSVar$ X | SVarCompare$ GE5",
                                   face)
                      .kind,
                  ReplacementSpec::SelfCantBeCountered);
    }
    for (const char *line : {"Event$ Counter | ValidSA$ Spell | Layer$ CantHappen",
                             "Event$ Counter | ValidCard$ Card.Other | ValidSA$ Spell | Layer$ CantHappen",
                             "Event$ Counter | ValidSA$ Spell.YouCtrl | Layer$ CantHappen"}) {
        CardFace face;
        EXPECT_EQ(parseReplacement(line, face).kind, ReplacementSpec::GrantedCantBeCountered) << line;
    }
}

TEST(SelfUncounterableSpecTest, FaceIsAutomatedNotVetoed)
{
    CardFace face;
    face.name = QStringLiteral("Test Uncounterable");
    parseReplacement("Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen", face);
    EXPECT_FALSE(checkSupport(face).vetoedByReplacement);
}
