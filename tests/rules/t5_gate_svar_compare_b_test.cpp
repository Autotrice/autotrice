// T5a gate SVar compare B: CheckSVar$ / SVarCompare$ are read outside the plain activated-ability
// activation path too. A registered family's activated ability is gated by the activation command, a
// spell's by the cast timing check, and a Branch's BranchConditionSVar$ is the condition it plans on;
// a chained link has no such reader and stays manual. Scripts are made-up cards.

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

QStringList chainReasons(const CardFace &face, const QString &text)
{
    return checkAbilityChain(face, ScriptAbility::parse(text));
}
} // namespace

TEST(T5GateSvarCompareB, RegisteredFamiliesReadActivationGates)
{
    // The activation command measures CheckSVar$ / SVarCompare$ through StaticCondition, whichever
    // family resolves the effect, so the family's own parser must not refuse them.
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$ResolvedThisTurn")}};
    for (const char *api :
         {"Dig", "Scry", "RepeatEach", "CopySpellAbility", "ChooseColor", "MustBlock", "Regenerate"}) {
        EXPECT_TRUE(EffectRegistry::instance().find(QLatin1String(api))) << api;
        const QString text = QStringLiteral("AB$ %1 | CheckSVar$ X | SVarCompare$ GE1").arg(QLatin1String(api));
        const QStringList reasons = linkReasons(text, svars);
        EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:%1.CheckSVar").arg(QLatin1String(api))))
            << text.toStdString() << ": " << reasons.join(' ').toStdString();
        EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:%1.SVarCompare").arg(QLatin1String(api))))
            << text.toStdString() << ": " << reasons.join(' ').toStdString();
    }
}

TEST(T5GateSvarCompareB, AnUnreadableCountStillBlocksTheActivationGate)
{
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$NoSuchThing")}};
    EXPECT_TRUE(hasReason(
        linkReasons(QStringLiteral("AB$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | CheckSVar$ X"),
                    svars),
        QStringLiteral("param:Dig.CheckSVar")));
    // A comparison without a checked SVar says nothing.
    EXPECT_TRUE(hasReason(linkReasons(QStringLiteral("AB$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
                                                     "SVarCompare$ GE1"),
                                      svars),
                          QStringLiteral("param:Dig.SVarCompare")));
}

TEST(T5GateSvarCompareB, SpellCastGatesAreRead)
{
    // "Cast this spell only if ...": the cast timing check measures the SP link's gate.
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$ResolvedThisTurn")}};
    for (const char *text : {"SP$ Draw | NumCards$ 1 | CheckSVar$ X | SVarCompare$ GE1",
                             "SP$ Effect | CheckSVar$ X | ActivationPhases$ Declare Attackers",
                             "SP$ PumpAll | ValidCards$ Creature.YouCtrl | CheckSVar$ X"}) {
        const ScriptAbility ability = ScriptAbility::parse(QLatin1String(text));
        const QStringList reasons = checkAbilityLink(ability, false, &svars);
        EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:%1.CheckSVar").arg(ability.api)))
            << text << ": " << reasons.join(' ').toStdString();
    }
}

TEST(T5GateSvarCompareB, AnUnreadableSpellGateStaysManual)
{
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$NoSuchThing")}};
    EXPECT_TRUE(hasReason(linkReasons(QStringLiteral("SP$ Draw | NumCards$ 1 | CheckSVar$ X"), svars),
                          QStringLiteral("param:Draw.CheckSVar")));
    // No SVars at all: the gate can't be looked at.
    EXPECT_TRUE(hasReason(linkReasons(QStringLiteral("SP$ Draw | NumCards$ 1 | CheckSVar$ X")),
                          QStringLiteral("param:Draw.CheckSVar")));
}

TEST(T5GateSvarCompareB, AChainedLinkKeepsTheGateManual)
{
    // Nothing reads a resolving link's CheckSVar: only an activation or a cast is gated.
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$ResolvedThisTurn")}};
    EXPECT_TRUE(hasReason(linkReasons(QStringLiteral("DB$ Draw | NumCards$ 1 | CheckSVar$ X"), svars),
                          QStringLiteral("param:Draw.CheckSVar")));
    EXPECT_TRUE(hasReason(linkReasons(QStringLiteral("DB$ Draw | NumCards$ 1 | SVarCompare$ GE1"), svars),
                          QStringLiteral("param:Draw.SVarCompare")));
    // A registered family is no different: its link is not an activation.
    EXPECT_TRUE(hasReason(
        linkReasons(QStringLiteral("DB$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | CheckSVar$ X"),
                    svars),
        QStringLiteral("param:Dig.CheckSVar")));
}

TEST(T5GateSvarCompareB, BranchConditionSVarIsPlanned)
{
    CardFace face;
    face.svars.insert(QStringLiteral("X"), QStringLiteral("Count$YourLifeTotal"));
    face.svars.insert(QStringLiteral("Side"), QStringLiteral("DB$ Draw | NumCards$ 1"));
    const QString branch =
        QStringLiteral("DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | TrueSubAbility$ Side");
    EXPECT_FALSE(hasReason(chainReasons(face, branch), QStringLiteral("param:Branch.BranchConditionSVar")));
    face.svars.insert(QStringLiteral("X"), QStringLiteral("Count$NoSuchThing"));
    EXPECT_TRUE(hasReason(chainReasons(face, branch), QStringLiteral("param:Branch.BranchConditionSVar")));
}
