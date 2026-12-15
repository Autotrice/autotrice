// BeginPhase replacement: skip a step: BeginPhase replacement: skip a step
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/begin_phase_skip.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport face(const char *replacement)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nR:") +
                         QString::fromLatin1(replacement) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

BeginPhaseSkip skip(const char *replacement)
{
    const CardScript script = CardScript::parse(QStringLiteral("Name:Test\nTypes:Enchantment\nR:") +
                                                QString::fromLatin1(replacement) + QLatin1Char('\n'));
    return BeginPhaseSkip::parse(script.faces[0].replacements[0]);
}

const char *kSkipDraw = "Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ Draw | Skip$ True | "
                        "Description$ Skip your draw step.";
} // namespace

TEST(ReplacementBeginphaseSpecTest, SkipYourDrawStepIsSupported)
{
    const BeginPhaseSkip s = skip(kSkipDraw);
    EXPECT_TRUE(s.supported);
    EXPECT_EQ(s.phase, 2);
    const FaceSupport support = face(kSkipDraw);
    EXPECT_FALSE(support.vetoedByReplacement);
    EXPECT_FALSE(support.vetoed);
}

TEST(ReplacementBeginphaseSpecTest, OtherFormsStayManual)
{
    for (const char *line : {
             "Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ Upkeep | Skip$ True",
             "Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ Opponent | Phase$ Draw | Skip$ True",
             "Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ Player | Phase$ Draw | Skip$ True",
             "Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Skip$ True",
             "Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ Draw",
             "Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ Draw | Skip$ True | "
             "ReplaceWith$ Gain",
             "Event$ BeginPhase | ActiveZones$ Graveyard | ValidPlayer$ You | Phase$ Draw | Skip$ True",
             "Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ Draw | Skip$ True | "
             "Condition$ X",
         }) {
        EXPECT_FALSE(skip(line).supported) << line;
        EXPECT_TRUE(face(line).vetoedByReplacement) << line;
    }
}
