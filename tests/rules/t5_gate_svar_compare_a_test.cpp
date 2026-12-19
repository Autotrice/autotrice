// T5a gate SVar compare: the resolver's generic ConditionCheckSVar$ / ConditionSVarCompare$ /
// OrOtherConditionSVarCompare$ gate runs for every registered effect family (not a hand-kept list),
// the shared parsers leave those parameters to it, and the OrOther form is read as an alternative
// comparison of the same SVar. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool hasReason(const QStringList &reasons, const QString &prefix)
{
    for (const QString &reason : reasons) {
        if (reason == prefix || reason.startsWith(prefix + QLatin1Char(':'))) {
            return true;
        }
    }
    return false;
}

QStringList linkReasons(const QString &text, const QMap<QString, QString> &svars = {})
{
    return checkAbilityLink(ScriptAbility::parse(text), false, &svars);
}

QStringList chainReasons(const QString &first, const QString &gate, const QMap<QString, QString> &svars)
{
    CardFace face;
    face.svars = svars;
    face.svars.insert(QStringLiteral("Gate"), gate);
    return checkAbilityChain(face, ScriptAbility::parse(first));
}

const QMap<QString, QString> kXPaid = {{QStringLiteral("X"), QStringLiteral("Count$xPaid")}};
} // namespace

TEST(T5GateSvarCompareA, EveryRegisteredFamilyRunsTheGate)
{
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$ResolvedThisTurn")}};
    const QStringList apis = EffectRegistry::instance().apis();
    EXPECT_FALSE(apis.isEmpty());
    for (const QString &api : apis) {
        const QStringList reasons =
            linkReasons(QStringLiteral("DB$ %1 | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1").arg(api), svars);
        EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:%1.ConditionCheckSVar").arg(api)))
            << api.toStdString() << ": " << reasons.join(' ').toStdString();
        EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:%1.ConditionSVarCompare").arg(api)))
            << api.toStdString() << ": " << reasons.join(' ').toStdString();
        EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:ConditionCheckSVar")))
            << api.toStdString() << ": " << reasons.join(' ').toStdString();
        EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:ConditionSVarCompare")))
            << api.toStdString() << ": " << reasons.join(' ').toStdString();
    }
}

TEST(T5GateSvarCompareA, FamiliesOutsideTheOldHandListRunTheGate)
{
    // These registered families were not in the hand-kept list, so their gate was refused.
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$ResolvedThisTurn")}};
    for (const char *api : {"Fight",          "Attach",           "Proliferate",   "Shuffle",
                            "DelayedTrigger", "Regenerate",       "ProtectionAll", "Play",
                            "AlterAttribute", "GainControl",      "StoreSVar",     "AddPhase",
                            "EachDamage",     "RemoveFromCombat", "Repeat",        "Branch",
                            "Animate",        "ChangeZone",       "Dig",           "Scry"}) {
        EXPECT_TRUE(EffectRegistry::instance().find(QLatin1String(api))) << api;
        const QStringList reasons =
            linkReasons(QStringLiteral("DB$ %1 | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1").arg(api), svars);
        EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:%1.Condition").arg(api)))
            << api << ": " << reasons.join(' ').toStdString();
        EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:Condition")))
            << api << ": " << reasons.join(' ').toStdString();
    }
}

TEST(T5GateSvarCompareA, ActivatedManaAndChangeZoneKeepTheGateManual)
{
    // A later slice widens the "only a link" test; an activated Mana or ChangeZone is still not gated by the resolver.
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$ResolvedThisTurn")}};
    EXPECT_FALSE(
        linkReasons(QStringLiteral("AB$ Mana | Cost$ T | Produced$ R | ConditionCheckSVar$ X"), svars).isEmpty());
    EXPECT_TRUE(hasReason(linkReasons(QStringLiteral("AB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | "
                                                     "ConditionCheckSVar$ X"),
                                      svars),
                          QStringLiteral("param:ChangeZone.ConditionCheckSVar")));
}

TEST(T5GateSvarCompareA, OrOtherCompareIsRead)
{
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$xPaid")},
                                          {QStringLiteral("Y"), QStringLiteral("Count$Valid Creature.YouCtrl")}};
    const QString base = QStringLiteral("DB$ Draw | NumCards$ 1 | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ1");
    // Both comparisons of the same SVar are readable.
    EXPECT_FALSE(hasReason(linkReasons(base + QStringLiteral(" | OrOtherConditionSVarCompare$ GE4"), svars),
                           QStringLiteral("param:Draw.")));
    // The operand of the other comparison is an SVar the server can count.
    EXPECT_FALSE(hasReason(linkReasons(base + QStringLiteral(" | OrOtherConditionSVarCompare$ GEY"), svars),
                           QStringLiteral("param:Draw.")));
    // An unreadable other comparison is refused under its own name.
    EXPECT_TRUE(hasReason(linkReasons(base + QStringLiteral(" | OrOtherConditionSVarCompare$ XX1"), svars),
                          QStringLiteral("param:Draw.OrOtherConditionSVarCompare")));
    // An operand SVar the face does not define can't be counted.
    EXPECT_TRUE(hasReason(linkReasons(base + QStringLiteral(" | OrOtherConditionSVarCompare$ GEZ"), svars),
                          QStringLiteral("param:Draw.OrOtherConditionSVarCompare")));
    // The other comparison needs the checked SVar.
    EXPECT_TRUE(
        hasReason(linkReasons(QStringLiteral("DB$ Draw | NumCards$ 1 | OrOtherConditionSVarCompare$ GE4"), svars),
                  QStringLiteral("param:Draw.OrOtherConditionSVarCompare")));
}

TEST(T5GateSvarCompareA, OrOtherCompareIsStableInAChain)
{
    const QString first = QStringLiteral("AB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | "
                                         "SubAbility$ Gate");
    const QString gate = QStringLiteral("DB$ Proliferate | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ1 | "
                                        "OrOtherConditionSVarCompare$ GE4");
    // A board count after an earlier link is guarded: the resolver re-reads it when the step runs.
    EXPECT_FALSE(
        hasReason(chainReasons(first, gate, {{QStringLiteral("X"), QStringLiteral("Count$Valid Creature.YouCtrl")}}),
                  QStringLiteral("condition:after-")));
    // A count the earlier link can't change stands.
    EXPECT_FALSE(hasReason(chainReasons(first, gate, {{QStringLiteral("X"), QStringLiteral("Count$ResolvedThisTurn")}}),
                           QStringLiteral("condition:after-")));
    // The other comparison's operand counts too: a Remembered read needs a producer.
    EXPECT_TRUE(hasReason(chainReasons(first,
                                       QStringLiteral("DB$ Proliferate | ConditionCheckSVar$ X | "
                                                      "OrOtherConditionSVarCompare$ GEY"),
                                       {{QStringLiteral("X"), QStringLiteral("Count$ResolvedThisTurn")},
                                        {QStringLiteral("Y"), QStringLiteral("Count$RememberedSize")}}),
                          QStringLiteral("condition:Remembered")));
}

TEST(T5GateSvarCompareA, SharedParsersLeaveTheGateToTheResolver)
{
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$ResolvedThisTurn")}};
    // GainControl and Animate are registered families read by small spec parsers; the gate is not their parameter.
    for (const char *link : {"DB$ GainControl | Defined$ Self | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1",
                             "DB$ Animate | Defined$ Self | Keywords$ Haste | ConditionCheckSVar$ X | "
                             "ConditionSVarCompare$ GE1"}) {
        const QStringList reasons = linkReasons(QLatin1String(link), svars);
        EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:ConditionCheckSVar")))
            << link << ": " << reasons.join(' ').toStdString();
        EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:ConditionSVarCompare")))
            << link << ": " << reasons.join(' ').toStdString();
    }
    // ... but an unreadable count is still refused (re-blamed to the count inside it).
    EXPECT_FALSE(linkReasons(QStringLiteral("DB$ GainControl | Defined$ Self | ConditionCheckSVar$ X"),
                             {{QStringLiteral("X"), QStringLiteral("Count$NoSuchThing")}})
                     .isEmpty());
}

TEST(T5GateSvarCompareA, BranchArmsInheritTheGate)
{
    // The Branch planner tags every link of an arm with the condition; the arm's own parser must not refuse it.
    CardFace face;
    face.svars.insert(QStringLiteral("X"), QStringLiteral("Count$Valid Card.Self"));
    face.svars.insert(QStringLiteral("Side"), QStringLiteral("DB$ Animate | Defined$ Self | Keywords$ Haste"));
    const QStringList reasons = checkAbilityChain(
        face, ScriptAbility::parse(QStringLiteral("DB$ Branch | BranchConditionSVar$ X | TrueSubAbility$ Side")));
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:ConditionCheckSVar"))) << reasons.join(' ').toStdString();
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:ConditionSVarCompare"))) << reasons.join(' ').toStdString();
}
