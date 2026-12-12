// Focused rules-level tests for the Aminatou-ultimate shaped APIs: ChooseDirection (CHOOSE-DIRECTION) and
// GainControlVariant (CTRL-S1a), which reuse ChooseDirectionSpec/ChooseSpec and ControlSpec's GainControl parse
// under a different Api value. The cards below are made up, written in Forge's script syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/control_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
ChooseDirectionSpec direction(const QString &line)
{
    return ChooseDirectionSpec::parse(ScriptAbility::parse(line));
}

ControlSpec control(const QString &line)
{
    return ControlSpec::parse(ScriptAbility::parse(line));
}
} // namespace

TEST(ChooseDirectionSpecParse, DefaultingToYouIsSupported)
{
    EXPECT_TRUE(direction(QStringLiteral("AB$ ChooseDirection")).reasons.isEmpty());
    EXPECT_TRUE(direction(QStringLiteral("SP$ ChooseDirection | Defined$ You")).reasons.isEmpty());
}

TEST(ChooseDirectionSpecParse, AnotherPlayerChoosingStaysManual)
{
    EXPECT_FALSE(direction(QStringLiteral("AB$ ChooseDirection | Defined$ TriggeredPlayer")).reasons.isEmpty());
    EXPECT_FALSE(direction(QStringLiteral("AB$ ChooseDirection | Defined$ TargetedPlayer")).reasons.isEmpty());
}

TEST(ChooseDirectionSpecParse, SupportCheckDispatchesByTheRegisteredApi)
{
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("AB$ ChooseDirection | SubAbility$ DBControl")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("AB$ ChooseDirection | Defined$ TriggeredPlayer")).isEmpty());
}

TEST(ControlSpecGainVariant, SameShapeAsGainControlUnderADifferentApi)
{
    const ControlSpec s = control(QStringLiteral("DB$ GainControlVariant | ValidTgts$ Creature.OppCtrl | LoseControl$ EOT"));
    EXPECT_EQ(s.api, ControlSpec::Api::GainControlVariant);
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.validTgts, "Creature.OppCtrl");
    EXPECT_EQ(s.duration, ControlSpec::Duration::UntilEndOfTurn);
}

TEST(ControlSpecGainVariant, ANamedNewControllerIsReadJustLikeGainControl)
{
    const ControlSpec s = control(QStringLiteral("DB$ GainControlVariant | Defined$ Self | NewController$ TargetedPlayer"));
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.newController, "TargetedPlayer");
}

TEST(ControlSpecGainVariant, AnUnsupportedParamStillLeavesAReason)
{
    const ControlSpec s = control(QStringLiteral("DB$ GainControlVariant | AllValid$ Creature"));
    EXPECT_FALSE(s.isSupported());
}

TEST(ControlSpecGainVariant, SupportCheckDispatchesTheSameAsGainControl)
{
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("DB$ GainControlVariant | ValidTgts$ Creature.OppCtrl")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ GainControlVariant | AllValid$ Creature")).isEmpty());
}
