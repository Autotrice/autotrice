// "This spell can't be countered" (Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen) is an
// applied replacement; conditional and global forms have their own kinds. Scripts are made-up cards.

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

TEST(SelfUncounterableSpecTest, ConditionalAndGlobalFormsAreRead)
{
    const auto kindOf = [](const char *line) {
        CardFace face;
        return parseReplacement(line, face).kind;
    };
    // A CheckSVar$ condition is judged when the counter resolves (CR 101.2), so the self form is still applied.
    EXPECT_EQ(kindOf("Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen | CheckSVar$ X | "
                     "SVarCompare$ GE5"),
              ReplacementSpec::SelfCantBeCountered);
    // A global form is a grant read for the spells its selector matches.
    for (const char *line : {"Event$ Counter | ValidSA$ Spell | Layer$ CantHappen",
                             "Event$ Counter | ValidCard$ Card.Other | ValidSA$ Spell | Layer$ CantHappen",
                             "Event$ Counter | ValidSA$ Spell.YouCtrl | Layer$ CantHappen"}) {
        EXPECT_EQ(kindOf(line), ReplacementSpec::GrantedCantBeCountered) << line;
    }
    // A ValidSA$ list naming more than one kind of thing to counter stays unsupported.
    EXPECT_EQ(kindOf("Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell,Activated | Layer$ CantHappen"),
              ReplacementSpec::Unsupported);
}

TEST(SelfUncounterableSpecTest, FaceIsAutomatedNotVetoed)
{
    CardFace face;
    face.name = QStringLiteral("Test Uncounterable");
    parseReplacement("Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen", face);
    EXPECT_FALSE(checkSupport(face).vetoedByReplacement);
}
