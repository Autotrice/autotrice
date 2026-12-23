// t8-250 (part 5 of 5): trigger parameters, smaller keys. A Phase trigger reads `NotPlayerTurn$` as the shared
// named condition, and an `Attacked$` / `AttackedTarget$` alternative reads the attacked player's land count
// (`controlsLand_GE8`) and life comparison (`lifeGTX`). The keys this part cannot judge (Always' remembered-player
// gate, an AttackersDeclared gate over a runtime-stored SVar) keep their reasons. Scripts are made-up cards in Forge
// syntax; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/trigger_attacks.h>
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

// A value the named condition doesn't read keeps its reason: only `NotPlayerTurn$ True` is the condition.
TEST(T8250TriggerParameters, PhaseNotPlayerTurnReadsOnlyTrue)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ Phase | Phase$ End of Turn | NotPlayerTurn$ Maybe | Execute$ X | TriggerZones$ Battlefield");
    EXPECT_TRUE(hasModeReason(spec, QStringLiteral("NotPlayerTurn"))) << joined(spec.unsupported).toStdString();
}

// Owlbear Cub: `Attacked$ Player.controlsLand_GE8` is the attacked player controlling eight or more lands.
TEST(T8250TriggerParameters, AttackedReadsTheDefendersLandCount)
{
    const TriggerSpec spec =
        parseTrigger("Mode$ Attacks | ValidCard$ Card.Self | Attacked$ Player.controlsLand_GE8 | Execute$ X");
    EXPECT_TRUE(spec.attacks.unsupported.isEmpty()) << joined(spec.attacks.unsupported).toStdString();
    AttackTargets::Facts facts;
    facts.kind = AttackTargets::Kind::Player;
    facts.landsControlled = 8;
    EXPECT_TRUE(spec.attacks.attacked.accepts(facts));
    facts.landsControlled = 7;
    EXPECT_FALSE(spec.attacks.attacked.accepts(facts));
    facts.landsControlled = -1; // the board could not be read: never a match
    EXPECT_FALSE(spec.attacks.attacked.accepts(facts));
}

// The count comparison is read in every operator, and a type word the server does not count keeps the reason.
TEST(T8250TriggerParameters, AttackedLandCountOperatorsAndOtherTypes)
{
    auto accepts = [](const char *prop, int lands) {
        const QString line = QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | Attacked$ Player.%1 | Execute$ X")
                                 .arg(QString::fromLatin1(prop));
        const TriggerSpec spec = parseTrigger(line.toUtf8().constData());
        AttackTargets::Facts facts;
        facts.kind = AttackTargets::Kind::Player;
        facts.landsControlled = lands;
        return spec.attacks.attacked.accepts(facts);
    };
    EXPECT_TRUE(accepts("controlsLand_LE3", 3));
    EXPECT_FALSE(accepts("controlsLand_LE3", 4));
    EXPECT_TRUE(accepts("controlsLand_EQ0", 0));
    EXPECT_TRUE(accepts("controlsLand_LT2", 1));

    const TriggerSpec artifact =
        parseTrigger("Mode$ Attacks | ValidCard$ Card.Self | Attacked$ Player.controlsArtifact_GE1 | Execute$ X");
    EXPECT_EQ(artifact.attacks.unsupported, QStringList{"trigger-param:Attacks.Attacked"});
}

// Breena, the Demagogue: `AttackedTarget$ Opponent.lifeGTX` is that opponent having more life than another opponent.
TEST(T8250TriggerParameters, AttackedTargetReadsLifeGTX)
{
    const TriggerSpec spec =
        parseTrigger("Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Opponent.lifeGTX | Execute$ X");
    EXPECT_TRUE(spec.attacks.unsupported.isEmpty()) << joined(spec.attacks.unsupported).toStdString();
    AttackTargets::Facts facts;
    facts.kind = AttackTargets::Kind::Player;
    facts.hasMoreLifeThanAnotherOpponent = true;
    EXPECT_TRUE(spec.attacks.attacked.accepts(facts));
    facts.hasMoreLifeThanAnotherOpponent = false;
    EXPECT_FALSE(spec.attacks.attacked.accepts(facts));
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
