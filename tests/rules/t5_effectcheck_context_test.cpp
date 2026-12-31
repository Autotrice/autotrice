// T5-EFFECTCHECK-CONTEXT: a registered effect family checks one link without the chain's context - the face's
// SVars (its plain `check`), the offered trigger or an earlier link's target - so one shared post-pass re-judges
// its reasons for those instead of a patch per API.
// Scripts are made-up cards; the families below are made-up too (the registry lets a test add and remove its own).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/check_context.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

ScriptAbility link(const char *text)
{
    return ScriptAbility::parse(QString::fromLatin1(text));
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", "));
}

/// Registers a made-up family for the test and removes it again in TearDown.
class EffectCheckContextTest : public ::testing::Test
{
protected:
    void registerFamily(const char *api, EffectCheck check)
    {
        const QString name = QString::fromLatin1(api);
        EffectRegistry::instance().add(name, std::move(check));
        registered.append(name);
    }

    void TearDown() override
    {
        for (const QString &api : registered) {
            EffectRegistry::instance().remove(api);
        }
        registered.clear();
    }

private:
    QStringList registered;
};

/// A family that refuses every non-integer amount of @p key, like the families that can't evaluate an
/// expression without the chain.
EffectCheck amountFamily(const char *api, const char *key)
{
    EffectCheck check;
    const QString apiName = QString::fromLatin1(api);
    const QString keyName = QString::fromLatin1(key);
    check.check = listCheck([apiName, keyName](const ScriptAbility &ability, bool) {
        bool integer = false;
        ability.param(keyName).trimmed().toInt(&integer);
        return integer ? QStringList() : QStringList{QStringLiteral("expr:%1.%2").arg(apiName, keyName)};
    });
    return check;
}

TEST_F(EffectCheckContextTest, AmountFromSvarsSettles)
{
    registerFamily("TestZap", amountFamily("TestZap", "NumDmg"));
    const QMap<QString, QString> svars = {{"X", "Count$Valid Creature.YouCtrl"}};
    const QStringList reasons = checkAbilityLink(link("DB$ TestZap | NumDmg$ X"), false, &svars);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

TEST_F(EffectCheckContextTest, AmountWithoutSvarsStaysRefused)
{
    registerFamily("TestZap", amountFamily("TestZap", "NumDmg"));
    const QStringList reasons = checkAbilityLink(link("DB$ TestZap | NumDmg$ X"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("expr:TestZap.NumDmg"))) << joined(reasons).toStdString();
}

TEST_F(EffectCheckContextTest, AmountReadingATriggerValueNeedsTheTrigger)
{
    registerFamily("TestZap", amountFamily("TestZap", "NumDmg"));
    const QMap<QString, QString> svars = {{"X", "TriggerCount$DamageAmount"}};
    TriggerScope scope;
    const QStringList refused = checkAbilityLink(link("DB$ TestZap | NumDmg$ X"), false, &svars, scope);
    EXPECT_TRUE(refused.contains(QStringLiteral("expr:TestZap.NumDmg"))) << joined(refused).toStdString();
    scope.hasDamageAmount = true;
    const QStringList reasons = checkAbilityLink(link("DB$ TestZap | NumDmg$ X"), false, &svars, scope);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

TEST_F(EffectCheckContextTest, AmountReadingTheChainTargetNeedsOne)
{
    registerFamily("TestZap", amountFamily("TestZap", "NumDmg"));
    const QMap<QString, QString> svars = {{"X", "Targeted$CardPower"}};
    const QStringList refused = checkAbilityLink(link("DB$ TestZap | NumDmg$ X"), false, &svars);
    EXPECT_TRUE(refused.contains(QStringLiteral("expr:TestZap.NumDmg"))) << joined(refused).toStdString();
    const QStringList reasons = checkAbilityLink(link("DB$ TestZap | NumDmg$ X"), false, &svars, {}, true);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

TEST_F(EffectCheckContextTest, RegisteredTokenCountReadsSvars)
{
    // Poison reads Num through the server's amount reader, so a computed one stands with the face's SVars.
    const QMap<QString, QString> svars = {{"X", "Count$Valid Creature.YouCtrl"}};
    const QStringList reasons = checkAbilityLink(link("SP$ Poison | ValidTgts$ Player | Num$ X"), false, &svars);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

TEST_F(EffectCheckContextTest, DefinedTriggeredPlayerNeedsTheTrigger)
{
    EffectCheck check;
    check.check = listCheck([](const ScriptAbility &ability, bool) {
        return ability.param(QStringLiteral("Defined")) == QLatin1String("TriggeredPlayer")
                   ? QStringList{QStringLiteral("defined:TestWhisper.TriggeredPlayer")}
                   : QStringList();
    });
    registerFamily("TestWhisper", check);
    TriggerScope scope;
    const QStringList refused = checkAbilityLink(link("DB$ TestWhisper | Defined$ TriggeredPlayer"), false, {}, scope);
    EXPECT_TRUE(refused.contains(QStringLiteral("defined:TestWhisper.TriggeredPlayer")))
        << joined(refused).toStdString();
    scope.hasTriggeredPlayer = true;
    const QStringList reasons = checkAbilityLink(link("DB$ TestWhisper | Defined$ TriggeredPlayer"), false, {}, scope);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

TEST_F(EffectCheckContextTest, DefinedChainTargetFollowsTheSharedTable)
{
    // RevealHand is in playerDefinedApis (the table the resolver reads), so an earlier target supplies Targeted.
    const ScriptAbility reveal = link("DB$ RevealHand | Defined$ Targeted");
    const QStringList refused = checkAbilityLink(reveal, false);
    EXPECT_TRUE(refused.contains(QStringLiteral("defined:RevealHand.Targeted"))) << joined(refused).toStdString();
    const QStringList reasons = checkAbilityLink(reveal, false, nullptr, {}, true);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

TEST_F(EffectCheckContextTest, DefinedChainTargetSettlesForEveryRegisteredFamily)
{
    // The server's playerDefinedApis table says which handlers rewrite ParentTarget, not which
    // family may read a chain target: resolvePlayers answers the target forms for any family.
    EffectCheck check;
    check.check = listCheck([](const ScriptAbility &ability, bool) {
        return ability.param(QStringLiteral("Defined")) == QLatin1String("Targeted")
                   ? QStringList{QStringLiteral("defined:TestWhisper.Targeted")}
                   : QStringList();
    });
    registerFamily("TestWhisper", check);
    const QStringList reasons = checkAbilityLink(link("DB$ TestWhisper | Defined$ Targeted"), false, nullptr, {}, true);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

TEST_F(EffectCheckContextTest, GateRunsForEveryRegisteredFamily)
{
    EffectCheck check;
    check.check = listCheck([](const ScriptAbility &ability, bool) {
        return ability.has(QStringLiteral("ConditionCheckSVar"))
                   ? QStringList{QStringLiteral("param:TestGate.ConditionCheckSVar")}
                   : QStringList();
    });
    registerFamily("TestGate", check);
    const QMap<QString, QString> readable = {{"X", "Count$Valid Creature.YouCtrl"}};
    const QStringList ok = checkAbilityLink(link("DB$ TestGate | ConditionCheckSVar$ X"), false, &readable);
    EXPECT_TRUE(ok.isEmpty()) << joined(ok).toStdString();
    const QMap<QString, QString> unreadable = {{"X", "TriggerCount$DamageAmount"}};
    const QStringList refused = checkAbilityLink(link("DB$ TestGate | ConditionCheckSVar$ X"), false, &unreadable);
    EXPECT_TRUE(refused.contains(QStringLiteral("param:TestGate.ConditionCheckSVar"))) << joined(refused).toStdString();
}

TEST_F(EffectCheckContextTest, GateOnARealFamilyOutsideTheOldList)
{
    // Poison is registered; its gate is the resolver's generic one, so an unreadable count refuses the link.
    const QMap<QString, QString> unreadable = {{"X", "TriggerCount$DamageAmount"}};
    const QStringList refused =
        checkAbilityLink(link("SP$ Poison | ValidTgts$ Player | Num$ 2 | ConditionCheckSVar$ X"), false, &unreadable);
    EXPECT_TRUE(refused.contains(QStringLiteral("param:Poison.ConditionCheckSVar"))) << joined(refused).toStdString();
    const QMap<QString, QString> readable = {{"X", "Count$Valid Creature.YouCtrl"}};
    const QStringList ok =
        checkAbilityLink(link("SP$ Poison | ValidTgts$ Player | Num$ 2 | ConditionCheckSVar$ X"), false, &readable);
    EXPECT_TRUE(ok.isEmpty()) << joined(ok).toStdString();
}

TEST_F(EffectCheckContextTest, TargetsWithDefinedControllerReadsTheTrigger)
{
    EffectCheck check;
    check.check = listCheck([](const ScriptAbility &ability, bool) {
        return ability.has(QStringLiteral("TargetsWithDefinedController"))
                   ? QStringList{QStringLiteral("param:TestGoad.TargetsWithDefinedController")}
                   : QStringList();
    });
    registerFamily("TestGoad", check);
    const ScriptAbility goad =
        link("DB$ TestGoad | ValidTgts$ Creature | TargetsWithDefinedController$ TriggeredDefendingPlayer");
    TriggerScope scope;
    const QStringList refused = checkAbilityLink(goad, false, nullptr, scope);
    EXPECT_TRUE(refused.contains(QStringLiteral("param:TestGoad.TargetsWithDefinedController")))
        << joined(refused).toStdString();
    scope.hasTriggeredDefendingPlayer = true;
    const QStringList reasons = checkAbilityLink(goad, false, nullptr, scope);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

TEST_F(EffectCheckContextTest, ChangeZoneKeepsItsOwnTargetsWithDefinedControllerRefusal)
{
    // zone.cpp judges this key for ChangeZone itself; checkParams deliberately skips it there, so the shared
    // gate must not re-run it and settle the reason. (ParentTargetedController is a player word since #2396.)
    const ScriptAbility move = link("DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Card | "
                                    "TargetsWithDefinedController$ Player.NoSuchProperty");
    const QStringList refused = checkAbilityLink(move, false);
    EXPECT_TRUE(refused.contains(QStringLiteral("param:ChangeZone.TargetsWithDefinedController")))
        << joined(refused).toStdString();
    // ParentTarget is the chain form zone.cpp leaves to checkChain, so the bare link stays supported.
    EXPECT_TRUE(checkAbilityLink(link("DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Card | "
                                      "TargetsWithDefinedController$ ParentTarget"),
                                 false)
                    .isEmpty());
}

TEST_F(EffectCheckContextTest, SeekPlayerReasonGoesOnlyForTheFormsTheHandlerResolves)
{
    // seek_handler resolves Defined$ Targeted / ParentTarget / TargetedController from the chain; any other form
    // (Opponent, TriggeredPlayer) is refused at resolve, so its player reason stays.
    const ScriptAbility opponent = link("DB$ Seek | Defined$ Opponent");
    const QStringList refused = checkAbilityLink(opponent, false, nullptr, {}, true);
    EXPECT_TRUE(refused.contains(QStringLiteral("seek:player"))) << joined(refused).toStdString();

    const ScriptAbility triggered = link("DB$ Seek | Defined$ TriggeredPlayer");
    TriggerScope scope;
    scope.hasTriggeredPlayer = true;
    const QStringList stillRefused = checkAbilityLink(triggered, false, nullptr, scope, true);
    EXPECT_TRUE(stillRefused.contains(QStringLiteral("seek:player"))) << joined(stillRefused).toStdString();

    const ScriptAbility targeted = link("DB$ Seek | Defined$ Targeted");
    const QStringList reasons = checkAbilityLink(targeted, false, nullptr, {}, true);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

} // namespace
