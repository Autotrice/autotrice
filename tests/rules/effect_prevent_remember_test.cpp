/** @file effect_prevent_remember_test.cpp
 *  @brief `DB$ Effect` whose damage prevention line names the remembered cards. Made-up lines.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

namespace
{
const QMap<QString, QString> kSvars{
    {"By", "Event$ DamageDone | Prevent$ True | IsCombat$ True | ValidSource$ Card.IsRemembered"},
    {"To", "Event$ DamageDone | Prevent$ True | ValidTarget$ Creature.IsRemembered+YouCtrl"},
    {"Mixed", "Event$ DamageDone | Prevent$ True | ValidTarget$ You,Card.IsRemembered"},
    {"Who", "Event$ DamageDone | Prevent$ True | ValidTarget$ Player.IsRemembered"},
    {"Free", "Event$ Untap | Layer$ CantHappen | ValidCard$ Land.YouCtrl"},
    {"Stuck", "Event$ Untap | Layer$ CantHappen | ValidCard$ Card.IsRemembered"},
};

EffectStaticSpec parse(const QString &replacement, const QString &remember = "RememberObjects$ Targeted | ")
{
    return EffectStaticSpec::parse(
        ScriptAbility::parse("DB$ Effect | ValidTgts$ Creature | " + remember + "ReplacementEffects$ " + replacement),
        kSvars);
}
} // namespace

TEST(EffectPreventRememberTest, RememberedSourceOrTargetIsSupported)
{
    EXPECT_EQ(parse("By,To").reasons, QStringList{});
    const EffectReplacementLine to = effectReplacementLine(kSvars.value("To"));
    EXPECT_TRUE(to.targetRemembered);
    EXPECT_FALSE(to.sourceRemembered);
    EXPECT_EQ(to.line.param("ValidTarget"), QString("Creature.YouCtrl"));
}

TEST(EffectPreventRememberTest, OtherRememberedShapesStayManual)
{
    // A mixed player/card selector is not stripped (one alternative names no held set).
    EXPECT_TRUE(parse("Mixed").reasons.contains("replacement:remembered"));
    // S5b: a remembered player is read too; the server matches it against the Effect's remembered players.
    const EffectReplacementLine who = effectReplacementLine(kSvars.value("Who"));
    EXPECT_TRUE(who.targetRemembered);
    EXPECT_EQ(who.line.param("ValidTarget"), QString("Player"));
    EXPECT_FALSE(parse("Who").reasons.contains("replacement:remembered"));
    // t8-408: a stepless untap line on the remembered cards holds them through untap effects too (Spider-Woman).
    EXPECT_FALSE(parse("Stuck").reasons.contains("replacement:Untap"));
    // Without a remembered subject there is no permanent whose untap effects an Effect could stop.
    EXPECT_TRUE(parse("Free").reasons.contains("replacement:Untap"));
    EXPECT_TRUE(parse("By", QString()).reasons.contains("replacement:remembered")) << "nothing is remembered";
}

// R1: an Effect that holds a selector of the owner's permanents tapped through its owner's next untap step.
TEST(EffectPreventRememberTest, SelectorUntapHoldNeedsNoRememberedCards)
{
    const QMap<QString, QString> svars{
        {"Hold", "Event$ Untap | ValidCard$ Land.YouCtrl | ValidStepTurnToController$ Player.Activator | "
                 "Layer$ CantHappen"},
        {"Mixed", "Event$ Untap | ValidCard$ Land.IsRemembered | ValidStepTurnToController$ Player.Activator | "
                  "Layer$ CantHappen"},
    };
    const auto parseHold = [&](const QString &name, const QString &extra) {
        return EffectStaticSpec::parse(ScriptAbility::parse("DB$ Effect | " + extra + "ReplacementEffects$ " + name +
                                                            " | Duration$ UntilTheEndOfYourNextUntap"),
                                       svars);
    };
    EXPECT_EQ(parseHold("Hold", QString()).reasons, QStringList{});
    // naming a remembered set while the line reads no `IsRemembered` is still refused, as is a mixed line
    EXPECT_TRUE(parseHold("Hold", "RememberObjects$ Targeted | ").reasons.contains("replacement:Untap"));
    EXPECT_TRUE(parseHold("Mixed", QString()).reasons.contains("replacement:Untap"));
}

TEST(EffectPreventRememberTest, NextUpkeepAndEndOfNextTurnAreSupportedOnEffects)
{
    for (const char *duration : {"UntilYourNextUpkeep", "UntilTheEndOfYourNextTurn", "UntilHostLeavesPlay"}) {
        const EffectStaticSpec spec = EffectStaticSpec::parse(
            ScriptAbility::parse(QString("DB$ Effect | StaticAbilities$ Pump | Duration$ ") + duration),
            {{"Pump", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1"}});
        EXPECT_EQ(spec.reasons, QStringList{}) << duration;
    }
    // #2557: a play permission alone ends with its host too; one that shares its link with another static does not.
    const EffectStaticSpec perm = EffectStaticSpec::parse(
        ScriptAbility::parse("DB$ Effect | RememberObjects$ Targeted | StaticAbilities$ Cast | "
                             "Duration$ UntilHostLeavesPlay"),
        {{"Cast", "Mode$ Continuous | Affected$ Card.IsRemembered | MayPlay$ True | AffectedZone$ Exile"}});
    EXPECT_EQ(perm.reasons, QStringList{});
    const EffectStaticSpec mixed = EffectStaticSpec::parse(
        ScriptAbility::parse("DB$ Effect | RememberObjects$ Targeted | StaticAbilities$ Cast,Pump | "
                             "Duration$ UntilHostLeavesPlay"),
        {{"Cast", "Mode$ Continuous | Affected$ Card.IsRemembered | MayPlay$ True | AffectedZone$ Exile"},
         {"Pump", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1"}});
    EXPECT_TRUE(mixed.reasons.contains("duration:UntilHostLeavesPlay"));
}
