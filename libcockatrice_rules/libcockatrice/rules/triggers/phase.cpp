// Mode$ Phase: offered by the server when the turn reaches the phase (TRIG-S3b).

#include "../effects/effect_static.h"
#include "../script_support.h"
#include "../static_condition.h"
#include "../trigger_mode.h"

#include <QHash>
#include <QSet>

namespace rules
{

namespace
{

/// Shapes the server can't judge keep a trigger-param:Phase.<Key> reason.
void parsePhase(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Phase;
    bool ready = true;
    static const QSet<QString> knownPhase = {"Phase",
                                             "ValidPlayer",
                                             "Execute",
                                             "TriggerZones",
                                             "OptionalDecider",
                                             "PhaseCount",
                                             "CheckSVar",
                                             "SVarCompare",
                                             "IsPresent",
                                             "PresentCompare",
                                             "PresentZone",
                                             "Condition",
                                             "CheckDefinedPlayer",
                                             "WerewolfTransformCondition",
                                             "WerewolfUntransformCondition",
                                             "Revolt",
                                             "Delirium",
                                             "LifeTotal",
                                             "LifeAmount",
                                             "RememberNumber"}; // a delayed trigger's carried number
    for (const auto &param : trigger.params) {
        const QString &key = param.first;
        if (isIgnoredParam(key) || key == QLatin1String("Secondary")) {
            continue;
        }
        // "You may": declining the offered token is the choice, as for ChangesZone. Other deciders need a prompt.
        if (!knownPhase.contains(key) ||
            (key == QLatin1String("OptionalDecider") && param.second.trimmed() != QLatin1String("You"))) {
            spec.unsupported.append(QStringLiteral("trigger-param:Phase.") + key);
            ready = false;
        }
    }
    // LifeTotal$ You with a literal LifeAmount$ is read by the shared gate (parseGate); any other form stays manual.
    if ((trigger.has(QStringLiteral("LifeTotal")) || trigger.has(QStringLiteral("LifeAmount"))) &&
        !lifeGateCompare(trigger)) {
        spec.unsupported.append(QStringLiteral("trigger-param:Phase.LifeTotal"));
        ready = false;
    }
    // Forge spells the end step "End of Turn" and "End Of Turn".
    static const QHash<QString, int> phases = {{"Upkeep", 1},       {"Draw", 2},        {"Main1", 3},
                                               {"BeginCombat", 4},  {"EndCombat", 8},   {"Main2", 9},
                                               {"End of Turn", 10}, {"End Of Turn", 10}};
    const QString step = trigger.param(QStringLiteral("Phase")).trimmed();
    // "At the beginning of each of your main phases": both of them.
    if (step == QLatin1String("Main") || step == QLatin1String("Main1,Main2")) {
        spec.phase = 3;
        spec.secondPhase = 9;
    } else if ((step == QLatin1String("Untap") || step == QLatin1String("Cleanup")) &&
               (trigger.param(QStringLiteral("Static")).trimmed() == QLatin1String("True") ||
                trigger.param(QStringLiteral("Execute")).trimmed() == QLatin1String(kEndsEffectNoopSvar))) {
        // M1-3: no player gets priority in these steps, so only a `Static$ True` line (one the server runs, or an
        // Effect's that ends itself, which effectEndsTriggerLine rewrites to Execute$ EndsEffectNoop) has a number:
        // Untap 0, Cleanup 11. An ordinary line stays manual.
        spec.phase = step == QLatin1String("Untap") ? 0 : 11;
    } else {
        spec.phase = phases.value(step, -1);
    }
    if (spec.phase < 0) {
        spec.unsupported.append(QStringLiteral("trigger-param:Phase.Phase"));
        ready = false;
    }
    if (trigger.has(QStringLiteral("PhaseCount"))) {
        // A literal count only: "the first combat phase of the turn". Anything computed stays manual.
        bool ok = false;
        const int count = trigger.param(QStringLiteral("PhaseCount")).trimmed().toInt(&ok);
        if (ok && count >= 1 && count <= 9) {
            spec.phaseCount = count;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:Phase.PhaseCount"));
            ready = false;
        }
    }
    QString who = trigger.param(QStringLiteral("ValidPlayer")).trimmed();
    if (who == QLatin1String("You.descended")) {
        // "If you descended this turn" is "you" plus an intervening-if (CR 603.4) the shared gate judges as a count
        // of the permanent cards put into your graveyard this turn. The shared gate holds one condition, so a
        // trigger with a gate of its own stays manual rather than judging only one of the two.
        static const QStringList otherGates = {
            "CheckSVar",      "SVarCompare",     "IsPresent",         "PresentCompare", "PresentZone",
            "Condition",      "IsPresent2",      "PresentCompare2",   "PresentZone2",   "PresentPlayer",
            "PresentDefined", "CheckSecondSVar", "SecondSVarCompare", "CheckThirdSVar", "ThirdSVarCompare",
            "IsPresent3",     "PresentCompare3", "PresentZone3",      "PresentPlayer2", "Delirium",
            "LifeTotal",      "LifeAmount",      "Blessing",          "PlayerTurn",     "Threshold",
            "Hellbent",       "Metalcraft"};
        bool alone = true;
        for (const QString &key : otherGates) {
            alone = alone && !trigger.has(key);
        }
        if (alone) {
            ScriptAbility gate;
            gate.kind = QStringLiteral("Mode");
            gate.api = QStringLiteral("Continuous");
            gate.params.append({QStringLiteral("CheckSVar"), QStringLiteral("Count$Descended.1.0")});
            gate.params.append({QStringLiteral("SVarCompare"), QStringLiteral("EQ1")});
            spec.gate = StaticCondition::parseParams(gate);
            if (spec.gate.isSupported()) {
                who = QStringLiteral("You");
            }
        }
    }
    // Player.Active: a phase belongs to the active player, so every phase's player already is the active one.
    if (who.isEmpty() || who == QLatin1String("Player") || who == QLatin1String("Player.Active")) {
        spec.player = TriggerSpec::PlayerFilter::Any;
    } else if (who == QLatin1String("You")) {
        spec.player = TriggerSpec::PlayerFilter::You;
    } else if (who == QLatin1String("Opponent") || who == QLatin1String("Player.Opponent") ||
               who == QLatin1String("Player.Other")) {
        // Player.Other: any player but the trigger's controller, which is the opponents' phases.
        spec.player = TriggerSpec::PlayerFilter::Opponent;
    } else if (who == QLatin1String("Player.isMonarch")) {
        spec.player = TriggerSpec::PlayerFilter::Monarch;
    } else if (who == QLatin1String("Player.EnchantedBy")) {
        spec.player = TriggerSpec::PlayerFilter::EnchantedPlayer;
    } else if (who == QLatin1String("Opponent.EnchantedBy")) {
        spec.player = TriggerSpec::PlayerFilter::EnchantedOpponent;
    } else if (who == QLatin1String("Player.EnchantedController")) {
        spec.player = TriggerSpec::PlayerFilter::EnchantedController;
    } else if (who == QLatin1String("Player.IsRemembered")) {
        spec.player = TriggerSpec::PlayerFilter::Remembered; // only an Effect's own trigger knows the player
    } else if (who == QLatin1String("Player.controlsCard.IsRemembered")) {
        // Only an Effect's own trigger knows its remembered cards.
        spec.player = TriggerSpec::PlayerFilter::ControlsRememberedCard;
    } else {
        spec.unsupported.append(QStringLiteral("trigger-param:Phase.ValidPlayer"));
        ready = false;
    }
    const QString zones = trigger.param(QStringLiteral("TriggerZones")).trimmed();
    // A card in its owner's graveyard, exile or the command zone watches too (the offer loop walks those zones for the
    // zones a trigger names; TriggerSpec::watchZones carries them). A zone list may mix them with the battlefield.
    for (const QString &raw : zones.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString zone = raw.trimmed();
        if (zone != QLatin1String("Battlefield") && zone != QLatin1String("Graveyard") &&
            zone != QLatin1String("Exile") && zone != QLatin1String("Command")) {
            spec.unsupported.append(QStringLiteral("trigger-param:Phase.TriggerZones"));
            ready = false;
            break;
        }
    }
    // Werewolf: "if no spells were cast last turn" / "if a player cast two or more spells last turn"; the server
    // judges it from the spells the previous turn recorded.
    if (trigger.param(QStringLiteral("WerewolfTransformCondition")).trimmed() == QLatin1String("True")) {
        spec.werewolf = TriggerSpec::WerewolfCondition::NoSpellsLastTurn;
    } else if (trigger.param(QStringLiteral("WerewolfUntransformCondition")).trimmed() == QLatin1String("True")) {
        spec.werewolf = TriggerSpec::WerewolfCondition::TwoSpellsLastTurn;
    }
    // Revolt$ True / Delirium$ True: "if a permanent you controlled left the battlefield this turn" / "if there are
    // four or more card types in your graveyard". Only the True form is judged; Delirium is read by the shared gate.
    for (const char *key : {"Revolt", "Delirium"}) {
        const QString name = QString::fromLatin1(key);
        if (trigger.has(name) && (trigger.param(name).trimmed() != QLatin1String("True") ||
                                  (name == QLatin1String("Delirium") && trigger.has(QStringLiteral("Condition"))))) {
            spec.unsupported.append(QStringLiteral("trigger-param:Phase.") + name);
            ready = false;
        }
    }
    spec.revolt = trigger.param(QStringLiteral("Revolt")).trimmed() == QLatin1String("True");
    if (trigger.has(QStringLiteral("CheckDefinedPlayer"))) {
        static const QHash<QString, TriggerSpec::DesignationCondition> designations = {
            {"You.isMonarch", TriggerSpec::DesignationCondition::YouAreMonarch},
            {"Opponent.isMonarch", TriggerSpec::DesignationCondition::OpponentIsMonarch},
            {"You.hasInitiative", TriggerSpec::DesignationCondition::YouHaveInitiative}};
        spec.designation = designations.value(trigger.param(QStringLiteral("CheckDefinedPlayer")).trimmed(),
                                              TriggerSpec::DesignationCondition::None);
        if (spec.designation == TriggerSpec::DesignationCondition::None) {
            spec.unsupported.append(QStringLiteral("trigger-param:Phase.CheckDefinedPlayer"));
            ready = false;
        }
    }
    spec.phaseReady = ready;
}

/// A phase began: the trigger names that phase and its player filter accepts the turn player. No card moved, so
/// there is no subject and no ValidCard$ to judge.
bool phaseMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (context.phase < 0 || (spec.phase != context.phase && spec.secondPhase != context.phase)) {
        return false;
    }
    if (spec.phaseCount > 0) {
        // Both mains count as one kind when the trigger names them together; an unknown count never matches.
        const int seen = spec.secondPhase >= 0 ? context.mainPhaseCount : context.phaseCount;
        if (seen != spec.phaseCount) {
            return false;
        }
    }
    switch (spec.player) {
        case TriggerSpec::PlayerFilter::Any:
            return true;
        case TriggerSpec::PlayerFilter::You:
            return context.controllerIsTurnPlayer;
        case TriggerSpec::PlayerFilter::Opponent:
            return !context.controllerIsTurnPlayer;
        case TriggerSpec::PlayerFilter::Monarch:
            return context.turnPlayerIsMonarch;
        case TriggerSpec::PlayerFilter::EnchantedPlayer:
            return context.turnPlayerIsEnchanted;
        case TriggerSpec::PlayerFilter::EnchantedOpponent:
            return context.turnPlayerIsEnchanted && !context.controllerIsTurnPlayer;
        case TriggerSpec::PlayerFilter::EnchantedController:
            return context.turnPlayerControlsEnchanted;
        case TriggerSpec::PlayerFilter::Remembered:
            return context.turnPlayerIsRemembered;
        case TriggerSpec::PlayerFilter::ControlsRememberedCard:
            return context.turnPlayerControlsRemembered;
    }
    return false;
}

} // namespace

void registerPhaseTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Phase");
    mode.apis = {QStringLiteral("Phase")};
    mode.parse = parsePhase;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Phase;
    rule.matches = phaseMatches;
    rule.subjectless = true;
    rule.defaultText = QStringLiteral("At the beginning of a step.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
