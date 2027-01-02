// T8-339 (part 1 of 3): Draw replacement bodies. The optional draw skip (Obstinate Familiar: "If you would draw a
// card, you may skip that draw instead") is read as a DrawAmountLine that carries both `prevent` and `optional`, so
// the draw gate can ask its controller. Scripts are made-up cards unless a real card's line is quoted.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
struct Line
{
    CardFace face;
    ReplacementSpec spec;
};

Line line(const QString &text)
{
    Line out;
    out.face = CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\n") + text).faces[0];
    out.spec = ReplacementSpec::parse(out.face, out.face.replacements[0]);
    return out;
}

const QString kPrevent = QStringLiteral("R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | Prevent$ True");
} // namespace

TEST(T8_339ReplacementBodiesDrawP1, OptionalPreventIsRead)
{
    // Obstinate Familiar, verbatim: the two AI keys are hints and are ignored.
    const Line may = line(kPrevent + QStringLiteral(" | Optional$ True | AICheckSVar$ AIHandling | "
                                                    "AISVarCompare$ EQ0"));
    EXPECT_EQ(may.spec.kind, ReplacementSpec::DrawAmountLine);
    EXPECT_TRUE(may.spec.drawAmount().prevent);
    EXPECT_TRUE(may.spec.drawAmount().optional);
    EXPECT_TRUE(may.spec.isApplied());
    EXPECT_FALSE(checkSupport(may.face).vetoedByReplacement);
}

TEST(T8_339ReplacementBodiesDrawP1, PlainPreventIsNotOptional)
{
    // Living Conundrum: once the library is empty, the draw is skipped instead (no question).
    const Line skip = line(kPrevent + QStringLiteral(" | IsPresent$ Card.YouOwn | PresentZone$ Library | "
                                                     "PresentCompare$ EQ0"));
    EXPECT_TRUE(skip.spec.drawAmount().prevent);
    EXPECT_FALSE(skip.spec.drawAmount().optional);
    EXPECT_FALSE(checkSupport(skip.face).vetoedByReplacement);
}

TEST(T8_339ReplacementBodiesDrawP1, OptionalFalseIsAPlainPrevent)
{
    const Line skip = line(kPrevent + QStringLiteral(" | Optional$ False"));
    EXPECT_TRUE(skip.spec.drawAmount().prevent);
    EXPECT_FALSE(skip.spec.drawAmount().optional);
}

TEST(T8_339ReplacementBodiesDrawP1, OptionalPreventWithAnotherDeciderStaysManual)
{
    // Only the replacing permanent's controller is asked; another decider keeps the line manual.
    const Line other = line(kPrevent + QStringLiteral(" | Optional$ True | OptionalDecider$ Opponent"));
    EXPECT_FALSE(other.spec.drawAmount().prevent);
    EXPECT_TRUE(checkSupport(other.face).vetoedByReplacement);
}

TEST(T8_339ReplacementBodiesDrawP1, OptionalValueOtherThanTrueOrFalseStaysManual)
{
    const Line odd = line(kPrevent + QStringLiteral(" | Optional$ Maybe"));
    EXPECT_FALSE(odd.spec.drawAmount().prevent);
    EXPECT_TRUE(checkSupport(odd.face).vetoedByReplacement);
}

TEST(T8_339ReplacementBodiesDrawP1, OptionalPreventWithAnUnreadConditionStaysManual)
{
    const Line present = line(kPrevent + QStringLiteral(" | Optional$ True | IsPresent$ Creature.YouCtrl"));
    EXPECT_FALSE(present.spec.drawAmount().prevent);
    EXPECT_TRUE(checkSupport(present.face).vetoedByReplacement);
}
