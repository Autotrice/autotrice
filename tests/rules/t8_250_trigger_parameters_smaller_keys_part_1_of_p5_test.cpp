// t8-250 (part 5 of 5): trigger parameters, smaller keys. A Phase trigger reads `NotPlayerTurn$` as the shared
// named condition, printed or granted by a Continuous static. The keys this part cannot judge (Always'
// remembered-player gate, an AttackersDeclared gate over a runtime-stored SVar, the attacked player's land count and
// life comparison) keep their reasons. Scripts are made-up cards in Forge syntax; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec parseTrigger(const char *line)
{
    return TriggerSpec::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

bool hasModeReason(const TriggerSpec &spec, const QString &key)
{
    return spec.unsupported.contains(QStringLiteral("trigger-param:") + spec.mode + QLatin1Char('.') + key);
}

/// One made-up card with one T: line and the SVars that give its counts.
CardFace faceOf(const QString &triggerLine, const QMap<QString, QString> &svars)
{
    QString text = QStringLiteral("Name:Test\nManaCost:R\nTypes:Creature Human\nPT:2/2\nT:") + triggerLine +
                   QStringLiteral(" | TriggerDescription$ x\n");
    for (auto it = svars.constBegin(); it != svars.constEnd(); ++it) {
        text += QStringLiteral("SVar:") + it.key() + QLatin1Char(':') + it.value() + QLatin1Char('\n');
    }
    return CardScript::parse(text).faces[0];
}

} // namespace

// Lighthouse Chronologist: a granted `Mode$ Phase | Phase$ End of Turn | NotPlayerTurn$ True` is "not your turn",
// the named condition the shared gate already judges (`Condition$ NotPlayerTurn`).
TEST(T8250TriggerParameters, PhaseNotPlayerTurnIsTheNamedGate)
{
    const CardFace face =
        faceOf(QStringLiteral("Mode$ Phase | Phase$ End of Turn | NotPlayerTurn$ True | Execute$ TrigExtraTurn | "
                              "TriggerZones$ Battlefield | Secondary$ True"),
               {{QStringLiteral("TrigExtraTurn"), QStringLiteral("DB$ AddTurn | NumTurns$ 1")}});
    ASSERT_EQ(face.triggers.size(), 1);
    const TriggerSpec spec = TriggerSpec::parse(face.triggers.first());
    EXPECT_EQ(spec.gate.named, QStringLiteral("NotPlayerTurn"));
    const QStringList reasons = checkTriggerLine(face, face.triggers.first());
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

// The same line granted by a Continuous static (`AddTrigger$`) is read through the grant, so the `granted:` reason
// goes away with it.
TEST(T8250TriggerParameters, GrantedPhaseNotPlayerTurnIsRead)
{
    const CardFace face = CardScript::parse(QStringLiteral(
                                               "Name:Test\nManaCost:2 U\nTypes:Creature Human\nPT:1/3\n"
                                               "S:Mode$ Continuous | AffectedDefined$ Self | AddTrigger$ "
                                               "TriggerExtraTurn | Description$ x\n"
                                               "SVar:TriggerExtraTurn:Mode$ Phase | Phase$ End of Turn | "
                                               "NotPlayerTurn$ True | Execute$ TrigExtraTurn | TriggerZones$ "
                                               "Battlefield | Secondary$ True\n"
                                               "SVar:TrigExtraTurn:DB$ AddTurn | NumTurns$ 1\n"))
                                               .faces[0];
    ASSERT_EQ(face.statics.size(), 1);
    const AbilityGrant grant = AbilityGrant::parse(face.statics.first(), face);
    EXPECT_TRUE(grant.supported()) << grant.unsupported.join(QLatin1Char(',')).toStdString();
}

// A value the named condition doesn't read keeps its reason: only `NotPlayerTurn$ True` is the condition.
TEST(T8250TriggerParameters, PhaseNotPlayerTurnReadsOnlyTrue)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ Phase | Phase$ End of Turn | NotPlayerTurn$ Maybe | Execute$ X | TriggerZones$ Battlefield");
    EXPECT_TRUE(hasModeReason(spec, QStringLiteral("NotPlayerTurn"))) << joined(spec.unsupported).toStdString();
}

// The attacked player's land count (`Player.controlsLand_GE8`) and life comparison (`lifeGTX`) need facts of the
// attacked player's board and life the offer does not fill yet; both forms stay manual.
TEST(T8250TriggerParameters, AttackedCountAndLifeFormsStayManual)
{
    const TriggerSpec lands =
        parseTrigger("Mode$ Attacks | ValidCard$ Card.Self | Attacked$ Player.controlsLand_GE8 | Execute$ X");
    EXPECT_EQ(lands.attacks.unsupported, QStringList{"trigger-param:Attacks.Attacked"});
    const TriggerSpec life =
        parseTrigger("Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Opponent.lifeGTX | Execute$ X");
    EXPECT_EQ(life.attacks.unsupported, QStringList{"trigger-param:AttackersDeclaredOneTarget.AttackedTarget"});
}

// Miss Highwater: an Always state trigger gated on a remembered player's counters (plus Static$ True and an
// Effect-hosted chain) is not something the state trigger can judge yet; the (none) tag is only a symptom.
TEST(T8250TriggerParameters, AlwaysRememberedPlayerGateStaysManual)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ Always | TriggerZones$ Battlefield | CheckDefinedPlayer$ Player.IsRemembered+counters_EQ0_Contract | "
        "Execute$ RemoveEffect | Static$ True");
    EXPECT_TRUE(hasModeReason(spec, QStringLiteral("(none)"))) << joined(spec.unsupported).toStdString();
    EXPECT_FALSE(spec.supported());
}

// Desert Were-Worm: the gate is the shared CheckSVar reader, but its count multiplies by an SVar the card stores
// only at runtime (StoreSVar), which the board never keeps, so the trigger stays manual.
TEST(T8250TriggerParameters, AttackersDeclaredCheckSVarOverARuntimeSVarStaysManual)
{
    const CardFace face = faceOf(
        QStringLiteral(
            "Mode$ AttackersDeclared | ValidAttackers$ Creature.YouCtrl | Execute$ TrigUntap | "
            "TriggerZones$ Battlefield | CheckSVar$ PackTactics | SVarCompare$ GE12 | NoResolvingCheck$ True"),
        {{QStringLiteral("TrigUntap"), QStringLiteral("DB$ UntapAll | ValidCards$ Creature.YouCtrl+attacking")},
         {QStringLiteral("PackTactics"), QStringLiteral("Count$Valid Creature.attacking$CardPower/Times.TrigSwitch")}});
    ASSERT_EQ(face.triggers.size(), 1);
    const TriggerSpec spec = TriggerSpec::parse(face.triggers.first());
    EXPECT_TRUE(spec.gate.hasSVarCheck);
    EXPECT_EQ(spec.gate.svarName, QStringLiteral("PackTactics"));
    const QStringList reasons = checkTriggerLine(face, face.triggers.first());
    EXPECT_TRUE(reasons.contains(QStringLiteral("trigger-param:AttackersDeclared.CheckSVar")))
        << joined(reasons).toStdString();
}
