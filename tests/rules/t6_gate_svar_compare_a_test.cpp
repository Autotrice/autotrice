// T6 gate SVar compare A: a registered family's ConditionCheckSVar$ gate is judged with the context the resolver
// reads it in (the link's own target included), an activated ChangeZone is gated by the resolve like any other link,
// and the legacy SVar forms the count reader can't work out stay manual. Scripts are made-up cards.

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

TEST(T6GateSvarCompareA, ChangeZoneGateCountsItsOwnTarget)
{
    // Anoint with Affliction: the gate counts the poison counters of the creature the link itself targets. The
    // shared gate re-check must keep that target, not judge the gate as if the link took none.
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("TargetedController$Counters.Poison")}};
    const QStringList reasons =
        linkReasons(QStringLiteral("SP$ ChangeZone | Defined$ Targeted | ValidTgts$ Creature | "
                                   "ConditionCheckSVar$ X | ConditionSVarCompare$ GE3 | Origin$ Battlefield | "
                                   "Destination$ Exile"),
                    svars);
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:ChangeZone.ConditionCheckSVar")))
        << reasons.join(' ').toStdString();
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:ChangeZone.ConditionSVarCompare")))
        << reasons.join(' ').toStdString();
}

TEST(T6GateSvarCompareA, ChangeZoneGateReadsTheOtherComparisonToo)
{
    // The OrOther form tests the same checked SVar against a second operand.
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Targeted$CardPower")},
                                          {QStringLiteral("Y"), QStringLiteral("Count$Valid Creature.YouCtrl")}};
    const QStringList reasons = linkReasons(QStringLiteral("SP$ ChangeZone | Defined$ Targeted | ValidTgts$ Creature | "
                                                           "ConditionCheckSVar$ X | OrOtherConditionSVarCompare$ GEY | "
                                                           "Origin$ Battlefield | Destination$ Exile"),
                                            svars);
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:ChangeZone.OrOtherConditionSVarCompare")))
        << reasons.join(' ').toStdString();
}

TEST(T6GateSvarCompareA, ActivatedChangeZoneGateIsRead)
{
    // Agadeem Occultist: an activated ChangeZone is resolved by the link resolver, which measures the gate before
    // the move (server_card_effects), so it is no different from a spell's link.
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$Valid Ally.YouCtrl")},
                                          {QStringLiteral("Y"), QStringLiteral("Targeted$CardManaCost")}};
    const QStringList reasons =
        linkReasons(QStringLiteral("AB$ ChangeZone | Cost$ T | Origin$ Graveyard | Destination$ Battlefield | "
                                   "GainControl$ True | ValidTgts$ Creature.OppCtrl | ConditionCheckSVar$ Y | "
                                   "ConditionSVarCompare$ LEX"),
                    svars);
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:ChangeZone.ConditionCheckSVar")))
        << reasons.join(' ').toStdString();
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:ChangeZone.ConditionSVarCompare")))
        << reasons.join(' ').toStdString();
}

TEST(T6GateSvarCompareA, ChangeZoneGateOnAnUnreadableCountStaysManual)
{
    // Nothing the count reader can't work out is let through just because the link has a target: the reason is
    // attributed to the count head it can't read.
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$ChosenSize")}};
    EXPECT_TRUE(hasReason(linkReasons(QStringLiteral("SP$ ChangeZone | ValidTgts$ Creature | "
                                                     "ConditionCheckSVar$ X | Origin$ Battlefield | "
                                                     "Destination$ Exile"),
                                      svars),
                          QStringLiteral("count:ChosenSize")));
    // An operand the face does not define can't be counted either.
    EXPECT_TRUE(hasReason(linkReasons(QStringLiteral("SP$ ChangeZone | ValidTgts$ Creature | "
                                                     "ConditionCheckSVar$ X | ConditionSVarCompare$ GEY | "
                                                     "Origin$ Battlefield | Destination$ Exile"),
                                      {{QStringLiteral("X"), QStringLiteral("Count$Valid Creature.YouCtrl")}}),
                          QStringLiteral("param:ChangeZone.ConditionSVarCompare")));
}

TEST(T6GateSvarCompareA, BranchReadsAReadableCount)
{
    CardFace face;
    face.svars.insert(QStringLiteral("X"), QStringLiteral("Count$Valid Land.YouCtrl"));
    face.svars.insert(QStringLiteral("Side"), QStringLiteral("DB$ Draw | NumCards$ 1"));
    const QStringList reasons =
        chainReasons(face, QStringLiteral("DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | "
                                          "TrueSubAbility$ Side"));
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:Branch.BranchConditionSVar")))
        << reasons.join(' ').toStdString();
}

TEST(T6GateSvarCompareA, BranchLegacyCountFormsStayManual)
{
    // The dotless legacy SVar forms (a count head with no dot, a list head followed by `Valid`) are not read by
    // CountExpr yet: they need the count-expression / selector seams, not the gate. Listed in the PR's Still manual.
    for (const char *body :
         {"Count$ChosenSize", "Count$Intensity",
          "PlayerCountDefinedTriggeredPlayer$HasPropertyattackedYouTheirCurrentTurn",
          "Count$ValidCommand Effect.YouCtrl+namedWandering Effect", "Remembered$Valid Card.cmcLEY"}) {
        CardFace face;
        face.svars.insert(QStringLiteral("X"), QLatin1String(body));
        face.svars.insert(QStringLiteral("Side"), QStringLiteral("DB$ Draw | NumCards$ 1"));
        EXPECT_TRUE(hasReason(chainReasons(face, QStringLiteral("DB$ Branch | BranchConditionSVar$ X | "
                                                                "TrueSubAbility$ Side")),
                              QStringLiteral("param:Branch.BranchConditionSVar")))
            << body;
    }
    // Whether the spell was foretold is read since #3253.
    CardFace foretold;
    foretold.svars.insert(QStringLiteral("X"), QStringLiteral("Count$Foretold.1.0"));
    foretold.svars.insert(QStringLiteral("Side"), QStringLiteral("DB$ Draw | NumCards$ 1"));
    EXPECT_EQ(chainReasons(foretold, QStringLiteral("DB$ Branch | BranchConditionSVar$ X | TrueSubAbility$ Side")),
              QStringList{});
}

TEST(T6GateSvarCompareA, RuntimeStoredSVarGates)
{
    // A StoreSVar earlier in the chain writes the SVar, so a later gate on it is readable...
    CardFace face;
    face.svars.insert(QStringLiteral("Gate"), QStringLiteral("DB$ GainLife | LifeAmount$ 2 | ConditionCheckSVar$ X | "
                                                             "ConditionSVarCompare$ EQ1"));
    const QStringList stored =
        chainReasons(face, QStringLiteral("DB$ StoreSVar | SVar$ X | Type$ Number | Expression$ 1 | SubAbility$ Gate"));
    EXPECT_FALSE(hasReason(stored, QStringLiteral("param:GainLife.ConditionCheckSVar")))
        << stored.join(' ').toStdString();
    // ... but an SVar the face never defines (a runtime-only name) is not guessed.
    const QMap<QString, QString> none;
    for (const char *link : {"DB$ GainLife | LifeAmount$ 2 | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ1",
                             "DB$ Pump | Defined$ Self | KW$ Haste | ConditionCheckSVar$ Doubles",
                             "DB$ WinsGame | Defined$ You | ConditionCheckSVar$ MaxRolls | "
                             "ConditionSVarCompare$ EQ7"}) {
        const ScriptAbility ability = ScriptAbility::parse(QLatin1String(link));
        const QStringList reasons = checkAbilityLink(ability, false, &none);
        EXPECT_TRUE(hasReason(reasons, QStringLiteral("param:%1.ConditionCheckSVar").arg(ability.api)))
            << link << ": " << reasons.join(' ').toStdString();
    }
}

TEST(T6GateSvarCompareA, ModuloCompareIsReadWhenTheRemainderIsPossible)
{
    // Chaos Moon: `ConditionSVarCompare$ M21` holds for an odd count (#3551).
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$Valid Permanent")}};
    const QString line = QStringLiteral("DB$ Effect | Duration$ Permanent | ConditionCheckSVar$ X | "
                                        "ConditionSVarCompare$ %1");
    const QString reason = QStringLiteral("param:Effect.ConditionSVarCompare");
    const QStringList odd = linkReasons(line.arg(QStringLiteral("M21")), svars);
    EXPECT_FALSE(hasReason(odd, reason)) << odd.join(' ').toStdString();
    // No number leaves remainder 2 when divided by 2, so that compare stays manual.
    EXPECT_TRUE(hasReason(linkReasons(line.arg(QStringLiteral("M22")), svars), reason));
}

TEST(T6GateSvarCompareA, EveryRegisteredFamilyKeepsTheGateToTheResolver)
{
    // The registry is the list: no family has to be named by hand for the generic gate.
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
    }
}
