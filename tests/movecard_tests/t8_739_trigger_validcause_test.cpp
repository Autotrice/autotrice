/** @file t8_739_trigger_validcause_test.cpp
 *  @brief ValidCause$ SpellAbility[.YouCtrl|.OppCtrl] on Mode$ LifeLost: the parser reads it, the server records who
 *         controlled the spell or ability that made the player lose life, and damage or a hand change has no cause.
 *         Scripts are made up.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
// Grouped test: `RNG_Abstract *rng` is defined once for the group (movecard_rng.cpp); flash-gate looks for this
// mention.
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

namespace
{

rules::TriggerSpec parseTrigger(const QString &params)
{
    return rules::TriggerSpec::parse(rules::ScriptAbility::parse(params));
}

TEST(T8739TriggerValidCause, LifeLostReadsSpellAbilityCause)
{
    const auto you = parseTrigger(QStringLiteral(
        "Mode$ LifeLost | ValidPlayer$ You | ValidCause$ SpellAbility.YouCtrl | LifeAmount$ EQ1 | Execute$ X"));
    EXPECT_TRUE(you.unsupported.isEmpty()) << you.unsupported.join(", ").toStdString();
    EXPECT_TRUE(you.validCauseSpellAbility);
    EXPECT_EQ(you.validCausePlayer, rules::TriggerSpec::PlayerFilter::You);

    const auto opp = parseTrigger(
        QStringLiteral("Mode$ LifeLost | ValidPlayer$ You | ValidCause$ SpellAbility.OppCtrl | Execute$ X"));
    EXPECT_TRUE(opp.unsupported.isEmpty());
    EXPECT_EQ(opp.validCausePlayer, rules::TriggerSpec::PlayerFilter::Opponent);
}

TEST(T8739TriggerValidCause, LifeLostOtherCausesStayManual)
{
    for (const char *cause : {"Card.YouCtrl", "SpellAbility.Foo", "Spell"}) {
        const auto spec = parseTrigger(QStringLiteral("Mode$ LifeLost | ValidPlayer$ You | ValidCause$ %1 | Execute$ X")
                                           .arg(QLatin1String(cause)));
        EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("trigger-param:LifeLost.ValidCause"))) << cause;
    }
}

TEST(T8739TriggerValidCause, LifeLostMatchJudgesTheCauseController)
{
    const auto spec = parseTrigger(
        QStringLiteral("Mode$ LifeLost | ValidPlayer$ You | ValidCause$ SpellAbility.YouCtrl | Execute$ X"));
    const rules::TriggerMode *mode = rules::TriggerModeRegistry::instance().find(QStringLiteral("LifeLost"));
    ASSERT_NE(mode, nullptr);
    rules::TriggerContext context;
    context.subjectIsController = true;
    context.sourceKnown = true;
    context.sourceIsController = true;
    EXPECT_TRUE(mode->events.first().matches(spec, context));
    context.sourceIsController = false; // an opponent's spell made them lose life
    EXPECT_FALSE(mode->events.first().matches(spec, context));
    context.sourceKnown = false; // damage and hand changes name no cause
    context.sourceIsController = true;
    EXPECT_FALSE(mode->events.first().matches(spec, context));
}

TEST(T8739TriggerValidCause, SahirLikeCardIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral(
        "Name:Sample\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
        "T:Mode$ LifeLost | ValidPlayer$ You | TriggerZones$ Battlefield | ValidCause$ SpellAbility.YouCtrl | "
        "LifeAmount$ EQ1 | Execute$ Pc\n"
        "SVar:Pc:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"));
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(", ").toStdString();
}

} // namespace
