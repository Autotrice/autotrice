#include <gtest/gtest.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
ReplacementSpec parseLine(const QString &line)
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(line));
    return ReplacementSpec::parse(f, f.replacements[0]);
}
} // namespace

TEST(UntapCantHappen, BareLineBlocksEveryUntap)
{
    const ReplacementSpec s =
        parseLine("Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Creature.Bear | Layer$ CantHappen");
    EXPECT_EQ(s.kind, ReplacementSpec::UntapPrevention);
    EXPECT_FALSE(s.untapBlock.stepOnly);
    EXPECT_TRUE(s.isApplied());
}

TEST(UntapCantHappen, SelfBareLineIsAlsoApplied)
{
    const ReplacementSpec s = parseLine("Event$ Untap | ValidCard$ Card.Self | Layer$ CantHappen");
    EXPECT_EQ(s.kind, ReplacementSpec::UntapPrevention);
    EXPECT_FALSE(s.untapBlock.stepOnly);
}

TEST(UntapCantHappen, StepLineStaysStepOnly)
{
    const ReplacementSpec s = parseLine(
        "Event$ Untap | ValidCard$ Creature.Bear | ValidStepTurnToController$ You | Layer$ CantHappen");
    EXPECT_EQ(s.kind, ReplacementSpec::UntapPrevention);
    EXPECT_TRUE(s.untapBlock.stepOnly);
}

TEST(UntapCantHappen, OtherStepControllerOrMissingLayerStaysManual)
{
    EXPECT_EQ(parseLine("Event$ Untap | ValidCard$ Creature.Bear | ValidStepTurnToController$ Opp | Layer$ CantHappen")
                  .kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parseLine("Event$ Untap | ValidCard$ Creature.Bear").kind, ReplacementSpec::Unsupported);
}
