// Phase trigger ValidPlayer$: You, Opponent, Player and Player.Active forms.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
TriggerSpec specOf(const char *who)
{
    return TriggerSpec::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ %1 | Execute$ X").arg(QString::fromLatin1(who))));
}
} // namespace

TEST(PhasevalidplayerSpecTest, NamedFormsAreReady)
{
    for (const char *who : {"You", "Opponent", "Player", "Player.Active"}) {
        const TriggerSpec spec = specOf(who);
        EXPECT_TRUE(spec.phaseReady) << who;
        EXPECT_TRUE(spec.unsupported.isEmpty()) << who;
    }
}

TEST(PhasevalidplayerSpecTest, FormsMapToPlayerFilters)
{
    EXPECT_EQ(specOf("You").player, TriggerSpec::PlayerFilter::You);
    EXPECT_EQ(specOf("Opponent").player, TriggerSpec::PlayerFilter::Opponent);
    EXPECT_EQ(specOf("Player").player, TriggerSpec::PlayerFilter::Any);
    // The active player owns the phase, so Player.Active watches every phase.
    EXPECT_EQ(specOf("Player.Active").player, TriggerSpec::PlayerFilter::Any);
}

TEST(PhasevalidplayerSpecTest, UnknownFormStaysManual)
{
    const TriggerSpec spec = specOf("Player.Bogus");
    EXPECT_FALSE(spec.phaseReady);
    EXPECT_TRUE(spec.unsupported.contains("trigger-param:Phase.ValidPlayer"));
}
