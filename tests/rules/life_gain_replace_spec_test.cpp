/** @file life_gain_replace_spec_test.cpp
 *  @brief LIFE-GAIN-REPLACE: `Event$ GainLife` lines that add N to or double the life gained parse as
 *         LifeGainAmountLine; every near shape stays Unsupported.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
ReplacementSpec parse(const QString &line, const QString &body, const QString &value)
{
    CardFace face;
    face.replacements.append(ScriptAbility::parse(line));
    face.svars.insert("Body", body);
    face.svars.insert("X", value);
    return ReplacementSpec::parse(face, face.replacements[0]);
}

const QString kLine = QStringLiteral("Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Body");
const QString kBody = QStringLiteral("DB$ ReplaceEffect | VarName$ LifeGained | VarValue$ X");
} // namespace

TEST(LifeGainReplaceSpec, PlusN)
{
    const ReplacementSpec spec = parse(kLine + " | AILogic$ DoubleLife | Description$ x", kBody,
                                       "ReplaceCount$LifeGained/Plus.3");
    ASSERT_EQ(spec.kind, ReplacementSpec::LifeGainAmountLine);
    EXPECT_EQ(spec.lifeGain.add, 3);
    EXPECT_EQ(spec.lifeGain.multiplier, 1);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_TRUE(spec.events & ReplacementSpec::LifeGainEvent);
}

TEST(LifeGainReplaceSpec, Twice)
{
    const ReplacementSpec spec = parse(kLine, kBody, "ReplaceCount$LifeGained/Twice");
    ASSERT_EQ(spec.kind, ReplacementSpec::LifeGainAmountLine);
    EXPECT_EQ(spec.lifeGain.add, 0);
    EXPECT_EQ(spec.lifeGain.multiplier, 2);
}

TEST(LifeGainReplaceSpec, NearShapesStayUnsupported)
{
    const QString twice = "ReplaceCount$LifeGained/Twice";
    EXPECT_EQ(parse(QString(kLine).replace("ValidPlayer$ You", "ValidPlayer$ Opponent"), kBody, twice).kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parse(kLine, kBody, "ReplaceCount$LifeGained/Plus.X").kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(parse(kLine, kBody, "ReplaceCount$LifeGained/Plus.0").kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(parse(kLine, kBody, "ReplaceCount$LifeGained").kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(parse(kLine, "DB$ ReplaceEffect | VarName$ Other | VarValue$ X", twice).kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parse(kLine, "DB$ LoseLife | LifeAmount$ X", "ReplaceCount$LifeGained").kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parse(kLine + " | CheckSVar$ X | SVarCompare$ LE5", kBody, twice).kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(parse(QString(kLine).replace("ActiveZones$ Battlefield", "ActiveZones$ Graveyard"), kBody, twice).kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parse(kLine, kBody + " | Extra$ 1", twice).kind, ReplacementSpec::Unsupported);
}
