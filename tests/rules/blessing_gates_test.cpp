// Rules tests for Slice 2 City's Blessing gates (Blessing$ True, Activation$ Blessing, DB$ ... | Condition$ Blessing).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TEST(BlessingGates, TriggerBlessingTrueSupportedAcrossModes)
{
    for (const char *line : {
             "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigDraw | Blessing$ True",
             "Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | Execute$ TrigDraw | Blessing$ True",
             "Mode$ ChangesZone | Origin$ Battlefield | ValidCard$ Creature.Other+YouCtrl | Destination$ Graveyard | TriggerZones$ Battlefield | Execute$ TrigDraw | Blessing$ True",
             "Mode$ Attacks | ValidCard$ Creature.Self | Execute$ TrigDraw | Blessing$ True",
         }) {
        const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(QString::fromUtf8(line)));
        EXPECT_TRUE(spec.unsupported.isEmpty()) << line << " -> " << spec.unsupported.join(", ").toStdString();
        EXPECT_TRUE(spec.gate.conditional) << line;
        EXPECT_EQ(spec.gate.named, QStringLiteral("Blessing")) << line;
    }

    const TriggerSpec badVal = TriggerSpec::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Attacks | ValidCard$ Creature.Self | Execute$ TrigDraw | Blessing$ False")));
    EXPECT_FALSE(badVal.unsupported.isEmpty());

    const TriggerSpec conflict = TriggerSpec::parse(ScriptAbility::parse(QStringLiteral(
        "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ TrigDraw | Blessing$ True | Condition$ Monarch")));
    EXPECT_FALSE(conflict.unsupported.isEmpty());
}

TEST(BlessingGates, ActivationBlessingSupportedOnAbOnly)
{
    const ActivationRestriction ok = ActivationRestriction::parse(
        ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ 5 T | Activation$ Blessing")));
    EXPECT_TRUE(ok.blessing);
    EXPECT_TRUE(ok.reasons.isEmpty());

    const ActivationRestriction bad = ActivationRestriction::parse(
        ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ T | Activation$ Threshold")));
    EXPECT_FALSE(bad.blessing);
    EXPECT_TRUE(bad.reasons.contains(QStringLiteral("param:Draw.Activation")));

    const CardScript card = CardScript::parse(QStringLiteral(
        "Name:Test Orazca Arch\nTypes:Land\nK:Ascend\n"
        "A:AB$ Draw | Cost$ 5 T | Activation$ Blessing\n"));
    const FaceSupport support = checkSupport(card.faces[0]);
    EXPECT_TRUE(support.vetoReasons.isEmpty());
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported);

    const CardScript spell = CardScript::parse(QStringLiteral(
        "Name:Test Bad Spell\nTypes:Sorcery\nA:SP$ Draw | Activation$ Blessing\n"));
    EXPECT_FALSE(checkSupport(spell.faces[0]).abilities[0].supported);
}

TEST(BlessingGates, LinkGateConditionBlessingSupportedInChains)
{
    const ScriptAbility link = ScriptAbility::parse(QStringLiteral("DB$ Draw | Condition$ Blessing"));
    const LinkGate gate = LinkGate::parse(link);
    EXPECT_TRUE(gate.present);
    EXPECT_TRUE(gate.blessing);
    EXPECT_FALSE(gate.hasPresence);
    EXPECT_FALSE(gate.onBattlefield);
    EXPECT_TRUE(gate.isSupported());

    const ScriptAbility stripped = LinkGate::without(link);
    EXPECT_FALSE(stripped.has(QStringLiteral("Condition")));

    const CardScript card = CardScript::parse(QStringLiteral(
        "Name:Test Pride\nTypes:Creature Cat\nPT:1/1\nK:Ascend\n"
        "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken\n"
        "SVar:TrigToken:DB$ Token | TokenAmount$ 1 | TokenScript$ w_1_1_cat | SubAbility$ DBDraw\n"
        "SVar:DBDraw:DB$ Draw | NumCards$ 1 | Condition$ Blessing\n"));
    const FaceSupport support = checkSupport(card.faces[0]);
    EXPECT_TRUE(support.vetoReasons.isEmpty()) << support.vetoReasons.join(", ").toStdString();
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(", ").toStdString();

    const ScriptAbility badCond = ScriptAbility::parse(QStringLiteral("DB$ Draw | Condition$ Unknown"));
    EXPECT_FALSE(checkAbilityLink(badCond).isEmpty());
}

} // namespace
