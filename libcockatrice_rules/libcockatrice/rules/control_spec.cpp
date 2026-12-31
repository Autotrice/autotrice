// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "control_spec.h"

#include "count_expr.h"
#include "defined_spec.h"
#include "player_spec.h"
#include "script_support.h"
#include "target_spec.h"

#include <QRegularExpression>
#include <QSet>
#include <utility>

namespace rules
{

namespace
{
/// Params that change nothing the spec models (text, AI hints, activation restrictions handled with the
/// ability, the chain link) and so are not reasons.
bool isBenignParam(const QString &key)
{
    static const QStringList benign = {
        QStringLiteral("SpellDescription"),
        QStringLiteral("StackDescription"),
        QStringLiteral("TgtPrompt"),
        QStringLiteral("ValidTgtsDesc"),
        QStringLiteral("AILogic"),
        QStringLiteral("AITgts"),
        QStringLiteral("AITgtsStrict"),
        QStringLiteral("CostDesc"),
        QStringLiteral("PrecostDesc"),
        QStringLiteral("ChoiceTitle"),
        QStringLiteral("Cost"),
        QStringLiteral("SorcerySpeed"),
        QStringLiteral("ActivationLimit"),
        QStringLiteral("Planeswalker"),
        QStringLiteral("Ultimate"),
        QStringLiteral("SubAbility"),
        QStringLiteral("Description"),
    };
    return benign.contains(key);
}

/// References to a player the server can resolve from the effect's context.
bool isPlayerRef(const QString &v)
{
    return isSinglePlayerRef(v);
}

/// `Defined$` values naming a card the server can resolve.
bool isCardRef(const QString &v)
{
    static const QStringList refs = {
        QStringLiteral("Self"),
        QStringLiteral("Targeted"),
        QStringLiteral("ParentTarget"),
        QStringLiteral("Enchanted"),
        QStringLiteral("Equipped"),
        QStringLiteral("TriggeredCard"),
        QStringLiteral("TriggeredCardLKICopy"),
        QStringLiteral("TriggeredTarget"),
        QStringLiteral("TriggeredTargetLKICopy"),
        // Both are read by the shared Defined reader: the card kept by a ChooseCard link and the effect's own
        // source with the controller corrected to the effect's.
        QStringLiteral("ChosenCard"),
        QStringLiteral("CorrectedSelf"),
        QStringLiteral("Imprinted"),
        // T6u: the card that granted a granted ability; the shared Defined reader names it on the ability token,
        // and nobody on a printed ability (like Enchanted/Equipped when the source isn't attached).
        QStringLiteral("OriginalHost"),
    };
    return refs.contains(v);
}

void addReason(ControlSpec &s, const QString &reason)
{
    if (!s.reasons.contains(reason)) {
        s.reasons.append(reason);
    }
}

void readTargetCounts(const ScriptAbility &line, ControlSpec &s, const QMap<QString, QString> *svars = nullptr)
{
    for (const char *key : {"TargetMin", "TargetMax"}) {
        const QString k = QString::fromLatin1(key);
        if (!line.has(k)) {
            continue;
        }
        const QString value = line.param(k).trimmed();
        bool ok = false;
        const int v = value.toInt(&ok);
        if (ok && v >= 0) {
            if (k == QLatin1String("TargetMin")) {
                s.targetMin = v;
            } else {
                s.targetMax = v;
            }
            continue;
        }
        // TGT-COUNT-BOUNDS: a target bound the resolve works out (`OneEach` from `PlayerCountOpponents$Amount`)
        // is read when the face's SVars make it a count that names no target. The server's target-range reader
        // computes the real number; the resolve only needs to know the form is readable.
        const CountExpr expr =
            svars && line.has(QStringLiteral("ValidTgts")) ? CountExpr::parseAmount(value, *svars) : CountExpr();
        if (svars && line.has(QStringLiteral("ValidTgts")) && expr.isSupported() && !expr.usesTarget()) {
            if (k == QLatin1String("TargetMin")) {
                s.targetMinComputed = true;
            } else {
                s.targetMaxComputed = true;
            }
            continue;
        }
        addReason(s, attributedParamReason(line.api, QStringLiteral("param:") + k));
    }
}

void readValidTgts(const ScriptAbility &line,
                   ControlSpec &s,
                   bool allowX = false,
                   const QMap<QString, QString> *svars = nullptr)
{
    s.validTgts = line.param(QStringLiteral("ValidTgts")).trimmed();
    if (s.validTgts.isEmpty()) {
        return;
    }
    if (s.validTgts == QLatin1String("Player") || s.validTgts == QLatin1String("Opponent")) {
        s.targetsPlayer = true;
        s.opponentOnly = s.validTgts == QLatin1String("Opponent");
        return;
    }
    // Any other player-only form the shared target reader enforces (`Player.!CardOwner`, `Player.ActivePlayer`,
    // `Opponent.withMoreLandsThanYou`): the target is a player, and the picker reads the same restrictions.
    const TargetSpec playerTargets = TargetSpec::parse(s.validTgts, allowX);
    if (playerTargets.players != TargetSpec::None && !playerTargets.hasCards && playerTargets.isSupported()) {
        s.targetsPlayer = true;
        s.opponentOnly = playerTargets.players == TargetSpec::OpponentsOnly;
        return;
    }
    // J5c: a target is judged with the source's combat entry (cardTargetLegality fills the relations), so the
    // combat-reference forms are readable. An ability whose cost sacrifices its source has no entry to read at
    // resolve, so it keeps the old refusal (the same guard as script_support's ValidTgts check).
    const QString cost = line.param(QStringLiteral("Cost"));
    const bool sacSource = cost.contains(QStringLiteral("Sac<")) && cost.contains(QStringLiteral("CARDNAME"));
    // SELX: with the face's SVars, X, Y and named-value stat tests are read like the target picker reads them
    // (`Creature.powerLTZ` with `Z:Count$CardPower`); without them the plain parse keeps only X.
    s.tgts = svars ? ValidSelector::parseWithSVars(s.validTgts, svars, !sacSource)
                   : ValidSelector::parse(s.validTgts, {.allowX = allowX, .allowCombatRefs = !sacSource});
    for (const QString &u : s.tgts.unsupported) {
        addReason(s, QStringLiteral("valid:") + u);
    }
}

void readLoseControl(const ScriptAbility &line, ControlSpec &s)
{
    const QString raw = line.param(QStringLiteral("LoseControl")).trimmed();
    if (raw.isEmpty()) {
        return;
    }
    for (QString v : raw.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        v = v.trimmed();
        s.loseControl.append(v);
        if (v == QLatin1String("EOT")) {
            s.endOfTurn = true;
        } else if (v == QLatin1String("UntilTheEndOfYourNextTurn")) {
            s.untilNextTurnEnd = true;
        } else if (v == QLatin1String("EndOfCombat")) {
            s.endOfCombat = true;
        } else if (v == QLatin1String("LeavesPlay")) {
            s.leavesPlay = true;
        } else if (v == QLatin1String("LoseControl")) {
            s.loseControlCondition = true;
        } else if (v == QLatin1String("Untap")) {
            s.untapCondition = true;
        } else if (v == QLatin1String("StaticCommandCheck")) {
            s.staticCommandCheck = true;
        } else {
            addReason(s, QStringLiteral("loseControl:") + v);
        }
    }
    if (s.endOfTurn) {
        s.duration = ControlSpec::Duration::UntilEndOfTurn;
    } else if (s.untilNextTurnEnd) {
        s.duration = ControlSpec::Duration::UntilYourNextTurnEnd;
    } else if (s.endOfCombat) {
        s.duration = ControlSpec::Duration::UntilEndOfCombat;
    } else if (s.leavesPlay || s.loseControlCondition || s.untapCondition || s.staticCommandCheck) {
        s.duration = ControlSpec::Duration::WhileSource;
    }
}

void readKeywords(const ScriptAbility &line, ControlSpec &s)
{
    for (QString kw : line.param(QStringLiteral("AddKWs")).split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
        kw = kw.trimmed();
        if (!kw.isEmpty()) {
            s.addKeywords.append(kw);
        }
    }
}

/// Keys of an activated ability that describe when or by whom it may be activated, not what it does: the activation
/// gate reads them (ActivationRestriction / StaticCondition) where the ability is activated. A chain link has none.
bool isActivationOnlyParam(const ScriptAbility &line, const QString &key)
{
    if (line.kind != QLatin1String("AB")) {
        return false;
    }
    static const QSet<QString> keys = {QStringLiteral("ActivationPhases"), QStringLiteral("ActivationFirstCombat"),
                                       QStringLiteral("ActivationZone"),   QStringLiteral("PlayerTurn"),
                                       QStringLiteral("OpponentTurn"),     QStringLiteral("Activator")};
    return keys.contains(key);
}

/// Reasons for every param the spec does not know. `known` are the keys this API reads.
void flagUnknownParams(const ScriptAbility &line, const QStringList &known, ControlSpec &s)
{
    for (const auto &p : line.params) {
        // The resolver's generic gate runs these on a link; script_support judges their count. A static has no gate.
        const bool genericGate =
            line.kind != QLatin1String("Mode") &&
            (p.first == QLatin1String("ConditionCheckSVar") || p.first == QLatin1String("ConditionSVarCompare") ||
             p.first == QLatin1String("OrOtherConditionSVarCompare"));
        if (!known.contains(p.first) && !isBenignParam(p.first) && !isActivationOnlyParam(line, p.first) &&
            !genericGate) {
            addReason(s, attributedParamReason(line.api, QStringLiteral("param:") + p.first));
        }
    }
}

ControlSpec parseGainControl(const ScriptAbility &line,
                             bool allowX,
                             const QMap<QString, QString> *svars,
                             ControlSpec::Api api = ControlSpec::Api::GainControl)
{
    ControlSpec s;
    s.api = api;
    s.kind = line.kind;
    flagUnknownParams(line,
                      {QStringLiteral("ValidTgts"), QStringLiteral("Defined"), QStringLiteral("NewController"),
                       QStringLiteral("LoseControl"), QStringLiteral("Untap"), QStringLiteral("AddKWs"),
                       QStringLiteral("TargetMin"), QStringLiteral("TargetMax"), QStringLiteral("TargetingPlayer"),
                       QStringLiteral("TargetingPlayerControls"), QStringLiteral("RememberControlled"),
                       // The arrow reader takes one target per player (readLinkTargets).
                       QStringLiteral("TargetsForEachPlayer"),
                       // M374: the resolver's generic "may" asks the caster before the link runs (True only).
                       QStringLiteral("Optional")},
                      s);
    if (line.has(QStringLiteral("Optional")) &&
        line.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True")) {
        addReason(s, attributedParamReason(line.api, QStringLiteral("param:Optional")));
    }
    readValidTgts(line, s, allowX, svars);
    if (s.targetsPlayer && line.has(QStringLiteral("TargetingPlayer"))) {
        // S1a2: another player picking a target player is a different choice; the server reads card targets only.
        addReason(s, QStringLiteral("shape:playerTargetWithTargetingPlayer"));
    }
    readTargetCounts(line, s, svars);
    s.defined = line.param(QStringLiteral("Defined")).trimmed();
    readLoseControl(line, s);
    s.untap = isTrue(line, "Untap");
    s.rememberControlled = isTrue(line, "RememberControlled");
    readKeywords(line, s);

    if (line.has(QStringLiteral("NewController"))) {
        s.newController = line.param(QStringLiteral("NewController")).trimmed();
        // T8-653: `Opponent` is the one opponent of a two-player game; newControllerOf refuses at resolve when more
        // than one player qualifies. The mass take (parseGainControlMassTake) keeps refusing it.
        if (!isPlayerRef(s.newController) && s.newController != QLatin1String("Opponent")) {
            addReason(s, QStringLiteral("newController:") + s.newController);
        }
    }
    // `A & B` (DEFINED-MORE): every part must be a card form the shared resolver reads, and none a Valid selector.
    const DefinedSpec named = DefinedSpec::parse(s.defined);
    const bool combinedOk =
        named.kind == DefinedSpec::Combined && named.reasons(QStringLiteral("GainControl"), false).isEmpty();
    // TRIGGERED-SA-TARGETS: the triggering spell's targets are cards the shared Defined reader names; script_support
    // keeps it to a trigger whose event put the spell's arrows in the record.
    const bool triggeredSpellTargets = named.kind == DefinedSpec::TriggeredSpellAbilityTargets;
    // ATTACHED-TO: the cards attached to the object the nested defined names (Fumble, Murderous Spoils) are read by
    // the shared Defined reader; the handler resolves them through definedresolver.
    const bool attachedTo = named.kind == DefinedSpec::AttachedTo && named.isSupported();
    if (!s.defined.isEmpty() && !isCardRef(s.defined) &&
        !(named.kind == DefinedSpec::Remembered && named.isSupported()) && !combinedOk && !triggeredSpellTargets &&
        !attachedTo) {
        addReason(s, QStringLiteral("defined:") + s.defined);
    }
    if (s.targetsPlayer) {
        // `Defined$ Self | ValidTgts$ Opponent`: the target player is handed the card.
        if (s.defined.isEmpty()) {
            // S1a2: with no Defined$, Forge acts on the effect's own permanent, as it does with no target at all.
            s.defined = QStringLiteral("Self");
        }
        if (line.has(QStringLiteral("NewController"))) {
            addReason(s, QStringLiteral("shape:playerTargetWithNewController"));
        } else {
            s.controllerIsTarget = true;
        }
    } else if (!s.validTgts.isEmpty() && !s.defined.isEmpty()) {
        // DONATE: a card target beside `Defined$ Targeted` is read when `NewController$` names the player an
        // earlier link targeted: the handler acts on its own target and hands it to that player. Any other
        // pairing leaves two subjects for one change.
        if (!(s.defined == QLatin1String("Targeted") && isPlayerRef(s.newController))) {
            addReason(s, QStringLiteral("shape:targetAndDefined"));
        }
    } else if (s.validTgts.isEmpty() && s.defined.isEmpty()) {
        // A1: with neither ValidTgts$ nor Defined$, Forge acts on the effect's own permanent (Defined$ Self).
        s.defined = QStringLiteral("Self");
    }
    if (s.validTgts.isEmpty() && (s.targetMin >= 0 || s.targetMax >= 0)) {
        addReason(s, QStringLiteral("shape:targetCountWithoutTarget"));
    }
    return s;
}

/// W21-8 GAINCONTROL-MASS: `GainControl | AllValid$ <selector>` with no target and no Defined$: the caster takes every
/// matching permanent on the battlefield now, for good, `LoseControl$ EOT`, or while its source stays (`LeavesPlay` /
/// `LoseControl` / `Untap`), optionally untapped and with `AddKWs$` (Insurrection, Mob Rule). `NewController$` is one
/// player (You by default; a player read from a target only beside this link's own player target); a condition, a
/// static command check or any mix with EOT keeps the line manual. Which permanents match is decided at resolve; an
/// unknown test refuses.
ControlSpec parseGainControlMassTake(const ScriptAbility &line)
{
    ControlSpec s;
    s.api = ControlSpec::Api::GainControl;
    s.kind = line.kind;
    flagUnknownParams(line,
                      {QStringLiteral("AllValid"), QStringLiteral("NewController"), QStringLiteral("LoseControl"),
                       QStringLiteral("Untap"), QStringLiteral("AddKWs"), QStringLiteral("ValidTgts"),
                       QStringLiteral("RememberControlled")},
                      s);
    s.allValid = line.param(QStringLiteral("AllValid")).trimmed();
    // COMBAT-REFS: the mass scan judges every permanent on the battlefield and the resolve refuses an Unknown
    // answer ("change control by hand"), so the combat-reference forms are read.
    s.allSelector = ValidSelector::parse(s.allValid, {.allowCombatRefs = true});
    for (const QString &u : s.allSelector.unsupported) {
        addReason(s, QStringLiteral("valid:") + u);
    }
    // M2-2: `ValidTgts$ Player|Opponent | AllValid$ Creature.TargetedPlayerCtrl`: the caster takes every match that the
    // targeted player controls. Only a plain player target can name that player; any other target stays manual.
    readValidTgts(line, s);
    if (line.has(QStringLiteral("ValidTgts")) && !s.targetsPlayer) {
        addReason(s, QStringLiteral("shape:massTakeCardTarget"));
    }
    // `Artifact.ControlledBy TriggeredTarget` (Hellkite Tyrant): the trigger's own player is read from the offered
    // event by the mass scan, so a `ControlledBy Triggered<player>` property is not an unnamed player. Any other
    // Triggered word (a card, a spell) still is.
    static const QRegularExpression triggeredControllerRe(
        QStringLiteral("ControlledBy Triggered(Target|Player|DefendingPlayer)(?![A-Za-z])"));
    QString allValidOtherTriggered = s.allValid;
    if (s.allSelector.isSupported()) {
        allValidOtherTriggered.remove(triggeredControllerRe);
    }
    if (allValidOtherTriggered.contains(QStringLiteral("Triggered")) ||
        (s.allValid.contains(QStringLiteral("Targeted")) && !s.targetsPlayer)) {
        addReason(s, QStringLiteral("valid:") + s.allValid); // names a player no one has chosen here
    }
    // The handler hands every taken permanent to one player, read by the shared player resolver: You, the chosen
    // player of an earlier ChoosePlayer, or another single-player form (a tie refuses at resolve).
    s.newController = line.param(QStringLiteral("NewController"), QStringLiteral("You")).trimmed();
    const PlayerSpec::Kind taker = PlayerSpec::parse(s.newController).kind;
    if (!isSinglePlayerRef(s.newController)) {
        addReason(s, QStringLiteral("newController:") + s.newController);
    } else if (taker == PlayerSpec::Kind::TargetedOwner || taker == PlayerSpec::Kind::TargetedController ||
               (!s.targetsPlayer &&
                (taker == PlayerSpec::Kind::TargetedPlayer || s.newController == QLatin1String("ParentTarget")))) {
        // #2306: a player read from a target is this link's own player target. gain_control_handler planAll refuses a
        // mass take with no target of its own once the chain has targeted, so nothing else names that player, and a
        // player target is no card with an owner or a controller (#2449).
        addReason(s, QStringLiteral("newController:") + s.newController);
    }
    // GAINCONTROL-MASS-DURATION: the same LoseControl reader as the single-card form. `EOT` still runs, and the
    // while-source forms (`LeavesPlay` / `LoseControl` / `Untap`) are read since planAll gives those effects the same
    // while-source duration the single-card path does. A static command check and any mix with EOT stay manual.
    if (line.has(QStringLiteral("LoseControl"))) {
        readLoseControl(line, s);
        if (s.staticCommandCheck) {
            addReason(s, QStringLiteral("loseControl:StaticCommandCheck"));
        } else if (s.untilNextTurnEnd || s.endOfCombat) {
            // the mass handler reads only EOT and the while-source forms; the end-of-combat form is the single-card one
            addReason(s, QStringLiteral("loseControl:") + line.param(QStringLiteral("LoseControl")).trimmed());
        }
        if ((s.endOfTurn || s.untilNextTurnEnd || s.endOfCombat) && s.loseControl.size() > 1) {
            addReason(s, QStringLiteral("loseControl:combined"));
        }
    }
    s.untap = isTrue(line, "Untap");
    s.rememberControlled = isTrue(line, "RememberControlled");
    readKeywords(line, s);
    if (!s.addKeywords.isEmpty() && s.duration != ControlSpec::Duration::UntilEndOfTurn) {
        addReason(s, QStringLiteral("param:GainControl.AddKWs")); // keywords only apply until end of turn
    }
    return s;
}

/// GAINCONTROL-DIRECTION, GAINCONTROL-OWNER: the mass form. It names no target or Defined$ card and the change is for
/// good, so every other param keeps the line manual.
ControlSpec parseGainControlAll(const ScriptAbility &line)
{
    ControlSpec s;
    s.api = ControlSpec::Api::GainControlVariant;
    s.kind = line.kind;
    flagUnknownParams(line, {QStringLiteral("AllValid"), QStringLiteral("ChangeController")}, s);
    s.allValid = line.param(QStringLiteral("AllValid")).trimmed();
    s.toOwner = line.param(QStringLiteral("ChangeController")).trimmed() == QLatin1String("CardOwner");
    s.randomPlayer = line.param(QStringLiteral("ChangeController")).trimmed() == QLatin1String("Random");
    s.allSelector = ValidSelector::parse(s.allValid);
    for (const QString &u : s.allSelector.unsupported) {
        addReason(s, QStringLiteral("valid:") + u);
    }
    return s;
}

ControlSpec parseExchangeControl(const ScriptAbility &line)
{
    ControlSpec s;
    s.api = ControlSpec::Api::ExchangeControl;
    s.kind = line.kind;
    flagUnknownParams(line,
                      {QStringLiteral("ValidTgts"), QStringLiteral("Defined"), QStringLiteral("TargetMin"),
                       QStringLiteral("TargetMax"), QStringLiteral("TargetUnique"),
                       QStringLiteral("TargetsWithSameCardType"), QStringLiteral("TargetsWithDifferentControllers"),
                       QStringLiteral("TargetsWithSharedCardType"), QStringLiteral("TargetsWithSharedTypes"),
                       QStringLiteral("TargetsWithRelatedProperty"), QStringLiteral("RememberExchanged"),
                       // True only: the ability still resolves when its target is illegal (read by the resolve).
                       QStringLiteral("CantFizzle"),
                       // The resolver's generic "may" asks the caster before the link runs (True only).
                       QStringLiteral("Optional")},
                      s);
    if (line.has(QStringLiteral("Optional")) &&
        line.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True")) {
        addReason(s, attributedParamReason(line.api, QStringLiteral("param:Optional")));
    }
    s.sameCardType = isTrue(line, "TargetsWithSameCardType");
    s.differentControllers = isTrue(line, "TargetsWithDifferentControllers");
    s.rememberExchanged = isTrue(line, "RememberExchanged");
    if (line.has(QStringLiteral("CantFizzle")) && !isTrue(line, "CantFizzle")) {
        addReason(s, QStringLiteral("param:ExchangeControl.CantFizzle"));
    }
    readValidTgts(line, s);
    readTargetCounts(line, s);
    s.defined = line.param(QStringLiteral("Defined")).trimmed();
    if (!s.defined.isEmpty() && !isCardRef(s.defined) && s.defined != QLatin1String("Remembered")) {
        addReason(s, QStringLiteral("defined:") + s.defined);
    }
    // The shared-type keys compare this link's target with the card the exchange names beside it, so both must name
    // the same card: `Defined$ ParentTarget` (the earlier link's target) or `Defined$ TriggeredCard` (the permanent
    // whose entry set the trigger off).
    s.sharedCardType = line.param(QStringLiteral("TargetsWithSharedCardType")).trimmed();
    static const QSet<QString> sharedTypeRefs = {QStringLiteral("ParentTarget"), QStringLiteral("TriggeredCard")};
    if (!s.sharedCardType.isEmpty() && (s.sharedCardType != s.defined || !sharedTypeRefs.contains(s.sharedCardType))) {
        addReason(s, QStringLiteral("param:ExchangeControl.TargetsWithSharedCardType"));
    }
    for (const QString &raw :
         line.param(QStringLiteral("TargetsWithSharedTypes")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        s.sharedTypes.append(raw.trimmed());
    }
    static const QSet<QString> typeWords = {QStringLiteral("Artifact"), QStringLiteral("Battle"),
                                            QStringLiteral("Creature"), QStringLiteral("Enchantment"),
                                            QStringLiteral("Instant"),  QStringLiteral("Kindred"),
                                            QStringLiteral("Land"),     QStringLiteral("Planeswalker"),
                                            QStringLiteral("Sorcery"),  QStringLiteral("Tribal")};
    bool readableTypes = !s.sharedTypes.isEmpty();
    for (const QString &type : std::as_const(s.sharedTypes)) {
        readableTypes = readableTypes && typeWords.contains(type);
    }
    if (!s.sharedTypes.isEmpty() && (!readableTypes || s.sharedCardType != QLatin1String("ParentTarget"))) {
        addReason(s, QStringLiteral("param:ExchangeControl.TargetsWithSharedTypes"));
    }
    s.relatedProperty = line.param(QStringLiteral("TargetsWithRelatedProperty")).trimmed();
    if (!s.relatedProperty.isEmpty() &&
        ((s.relatedProperty != QLatin1String("LEPower") && s.relatedProperty != QLatin1String("LECMC")) ||
         s.defined != QLatin1String("ParentTarget"))) {
        addReason(s, QStringLiteral("param:ExchangeControl.TargetsWithRelatedProperty"));
    }
    if (s.targetsPlayer) {
        addReason(s, QStringLiteral("shape:playerTarget"));
    }
    if (s.validTgts.isEmpty() && s.defined == QLatin1String("Remembered") && s.targetMin < 0 && s.targetMax < 0) {
        // No-target exchange of the chain's Remembered pair (two cards picked by earlier links); the server swaps them
        // only when exactly two remembered permanents have different controllers.
    } else if (s.validTgts.isEmpty()) {
        addReason(s, QStringLiteral("shape:noTarget"));
    } else if (s.defined.isEmpty()) {
        // Two targets, chosen together.
        if (s.targetMin != 2 || s.targetMax != 2) {
            addReason(s, QStringLiteral("shape:exchangeTargetCount"));
        }
    } else if ((s.targetMin >= 0 || s.targetMax >= 0) &&
               !(s.targetMax == 1 && (s.targetMin == 0 || s.targetMin == 1))) {
        // The defined card swaps with one target (up to one is read: with no target nothing is exchanged); a larger
        // target count is not modelled.
        addReason(s, QStringLiteral("shape:exchangeTargetCount"));
    }
    return s;
}

ControlSpec parseControlPlayer(const ScriptAbility &line)
{
    ControlSpec s;
    s.api = ControlSpec::Api::ControlPlayer;
    s.kind = line.kind;
    s.duration = ControlSpec::Duration::NextTurn;
    flagUnknownParams(line,
                      {QStringLiteral("ValidTgts"), QStringLiteral("Defined"), QStringLiteral("Controller"),
                       QStringLiteral("Combat")},
                      s);
    if (line.has(QStringLiteral("Combat"))) {
        if (line.param(QStringLiteral("Combat")).trimmed() == QLatin1String("True")) {
            s.combatOnly = true;
        } else {
            addReason(s, QStringLiteral("param:Combat"));
        }
    }
    readValidTgts(line, s);
    s.defined = line.param(QStringLiteral("Defined")).trimmed();
    if (line.has(QStringLiteral("Controller"))) {
        s.newController = line.param(QStringLiteral("Controller")).trimmed();
        if (!isPlayerRef(s.newController)) {
            addReason(s, QStringLiteral("newController:") + s.newController);
        }
    }
    if (!s.defined.isEmpty() && !isPlayerRef(s.defined)) {
        addReason(s, QStringLiteral("defined:") + s.defined);
    }
    if (!s.validTgts.isEmpty() && !s.targetsPlayer) {
        addReason(s, QStringLiteral("shape:nonPlayerTarget"));
    }
    if (s.validTgts.isEmpty() == s.defined.isEmpty()) {
        addReason(s, QStringLiteral("shape:controlPlayerSubject"));
    }
    return s;
}

ControlSpec parseStatic(const ScriptAbility &line)
{
    ControlSpec s;
    s.api = ControlSpec::Api::Static;
    s.kind = line.kind;
    s.duration = ControlSpec::Duration::WhileSource;
    flagUnknownParams(line,
                      {QStringLiteral("GainControl"), QStringLiteral("Affected"), QStringLiteral("AffectedDefined"),
                       QStringLiteral("EffectZone")},
                      s);
    // EffectZone$ Battlefield is the default zone; another zone stays manual.
    if (line.has(QStringLiteral("EffectZone")) &&
        line.param(QStringLiteral("EffectZone")).trimmed() != QLatin1String("Battlefield")) {
        addReason(s, attributedParamReason(line.api, QStringLiteral("param:EffectZone")));
    }
    s.newController = line.param(QStringLiteral("GainControl")).trimmed();
    // `GainControl$ Player.isMonarch`: the monarch holds the permanent while the static applies (Fealty to the Realm).
    if (!isPlayerRef(s.newController) && s.newController != QLatin1String("Player.isMonarch")) {
        addReason(s, QStringLiteral("newController:") + s.newController);
    }
    s.affected = line.param(QStringLiteral("Affected")).trimmed();
    s.affectedDefined = line.param(QStringLiteral("AffectedDefined")).trimmed();
    if (!s.affected.isEmpty()) {
        s.affectedSelector = ValidSelector::parse(s.affected);
        for (const QString &u : s.affectedSelector.unsupported) {
            addReason(s, QStringLiteral("valid:") + u);
        }
    }
    if (!s.affectedDefined.isEmpty() && s.affectedDefined != QLatin1String("Enchanted") &&
        s.affectedDefined != QLatin1String("Equipped") && s.affectedDefined != QLatin1String("Self")) {
        addReason(s, QStringLiteral("affected:") + s.affectedDefined);
    }
    if (s.affected.isEmpty() && s.affectedDefined.isEmpty()) {
        addReason(s, QStringLiteral("shape:noAffected"));
    }
    return s;
}
} // namespace

bool ControlSpellSpec::parse(const ScriptAbility &line, ControlSpellSpec &out)
{
    if (!line.isValid() || line.api != QLatin1String("ControlSpell") ||
        (line.kind != QLatin1String("SP") && line.kind != QLatin1String("AB") && line.kind != QLatin1String("DB"))) {
        return false;
    }
    out = ControlSpellSpec();
    out.kind = line.kind;
    auto refuse = [&out](const QString &reason) {
        if (!out.reasons.contains(reason)) {
            out.reasons.append(reason);
        }
    };
    for (const auto &[key, rawValue] : line.params) {
        const QString value = rawValue.trimmed();
        if (isIgnoredParam(key) || isBenignParam(key) || isActivationOnlyParam(line, key)) {
            continue;
        }
        if (key == QLatin1String("ValidTgts")) {
            out.validTgts = value;
            out.tgts = TargetSpec::parse(value);
            for (const QString &part : out.tgts.unsupported) {
                refuse(QStringLiteral("valid:") + part);
            }
        } else if (key == QLatin1String("TargetType")) {
            out.targetType = value;
            StackTargetKinds::Options options;
            options.singleTarget = true;
            out.targetKinds = StackTargetKinds::parse(value, options);
            for (const QString &part : out.targetKinds.unsupported) {
                refuse(QStringLiteral("targettype:") + part);
            }
        } else if (key == QLatin1String("Defined")) {
            out.defined = value;
            // The spell an earlier link targeted, the spell a SpellCast trigger is about, or what the resolve
            // remembered. Everything else stays manual.
            if (value != QLatin1String("Targeted") && value != QLatin1String("TriggeredSpellAbility") &&
                value != QLatin1String("Remembered")) {
                refuse(QStringLiteral("defined:ControlSpell.%1").arg(value));
            }
        } else if (key == QLatin1String("Mode")) {
            out.mode = value;
            if (value != QLatin1String("Gain") && value != QLatin1String("Exchange")) {
                refuse(QStringLiteral("value:ControlSpell.Mode"));
            }
        } else if (key == QLatin1String("NewController")) {
            out.newController = value;
            if (!isSinglePlayerRef(value)) {
                refuse(QStringLiteral("newController:") + value);
            }
        } else if (key == QLatin1String("Remember") || key == QLatin1String("RememberTargets")) {
            bool &flag = key == QLatin1String("Remember") ? out.remember : out.rememberTargets;
            if (value.compare(QLatin1String("True"), Qt::CaseInsensitive) == 0) {
                flag = true;
            } else if (value.compare(QLatin1String("False"), Qt::CaseInsensitive) != 0) {
                refuse(QStringLiteral("value:ControlSpell.%1").arg(key));
            }
        } else if (key == QLatin1String("TargetValidTargeting")) {
            // t8-644: the targeted spell must itself target what the filter names; the server judges it on the
            // offered spells and the drawn arrow, so only a targeted link with a readable filter is accepted.
            out.targetValidTargeting = value;
            if (line.param(QStringLiteral("ValidTgts")).trimmed().isEmpty() ||
                !targetValidTargetingReasons(value, QStringLiteral("param:ControlSpell.TargetValidTargeting"))
                     .isEmpty()) {
                refuse(QStringLiteral("param:ControlSpell.TargetValidTargeting"));
            }
        } else if (key == QLatin1String("TargetMin") || key == QLatin1String("TargetMax")) {
            bool ok = false;
            const int amount = value.toInt(&ok);
            if (!ok || amount < 0) {
                refuse(attributedParamReason(line.api, QStringLiteral("param:") + key));
            } else if (key == QLatin1String("TargetMin")) {
                out.targetMin = amount;
            } else {
                out.targetMax = amount;
            }
        } else {
            refuse(QStringLiteral("param:ControlSpell.%1").arg(key));
        }
    }
    if (out.validTgts.isEmpty() && out.defined.isEmpty()) {
        refuse(QStringLiteral("source:ControlSpell"));
    }
    if (!out.validTgts.isEmpty() && !out.defined.isEmpty()) {
        refuse(QStringLiteral("defined:ControlSpell.%1").arg(out.defined));
    }
    return true;
}

bool isSinglePlayerRef(const QString &value)
{
    static const QStringList refs = {
        QStringLiteral("You"),
        QStringLiteral("TargetedPlayer"),
        QStringLiteral("TargetedController"),
        QStringLiteral("ParentTarget"),
        QStringLiteral("Targeted"),
        QStringLiteral("TriggeredPlayer"),
        QStringLiteral("TriggeredAttackingPlayer"),
        QStringLiteral("TriggeredSourceController"),
        QStringLiteral("TriggeredTarget"),
        QStringLiteral("TriggeredActivator"),
        QStringLiteral("ChosenPlayer"),
        QStringLiteral("Player.Chosen"),
    };
    if (refs.contains(value)) {
        return true;
    }
    // The forms PlayerSpec reads that name one player (a filter naming several, like `Player.Opponent`, is not one
    // controller: gain_control_handler refuses it).
    switch (PlayerSpec::parse(value).kind) {
        case PlayerSpec::Kind::ChosenPlayer:
        // BID-LIFE: the remembered player (the high bidder, a Clash's other clasher). script_support still asks for an
        // earlier link that remembers one; several remembered players are refused at resolve.
        case PlayerSpec::Kind::RememberedPlayers:
        // A RepeatEach pass's own player (`RepeatEachPlayer:<id>`): the pass loop writes the one it picked (Dack
        // Fayden's per-card opponent) in place of ChosenPlayer.
        case PlayerSpec::Kind::RememberedPlayer:
        case PlayerSpec::Kind::HighestLife: // a tie names several: the handler refuses it at resolve
        case PlayerSpec::Kind::SourceController:
        case PlayerSpec::Kind::CardOwner:
        case PlayerSpec::Kind::ActivePlayer:
        case PlayerSpec::Kind::NextPlayerToYourRight:
        case PlayerSpec::Kind::ChoosingPlayer:
        case PlayerSpec::Kind::EnchantedPlayer:
        case PlayerSpec::Kind::EnchantedController:
        case PlayerSpec::Kind::EnchantedOwner:
        case PlayerSpec::Kind::EquippedController:
        case PlayerSpec::Kind::EquippedOwner:
        // The most of a type, or of a hand size, and an exact life total: one player unless tied, and the handler
        // refuses a tie.
        case PlayerSpec::Kind::MostOfType:
        case PlayerSpec::Kind::MostCardsInHand:
        case PlayerSpec::Kind::LifeEquals:
        // The owner of the link's single target: definedresolver reads it from the target.
        case PlayerSpec::Kind::TargetedOwner:
        // The player an earlier link remembered (Sudden Substitution's exchange): the handler takes it only when
        // exactly one is named.
        case PlayerSpec::Kind::IsRemembered:
        // The controller of the cards an earlier link of the chain remembered: script_support keeps it to a chain
        // with such a producer, and definedresolver reads the set at resolve.
        case PlayerSpec::Kind::RememberedController:
        // The controller of a card imprinted on the source (Sudden Substitution's exchange): definedresolver names
        // it from the imprinted set.
        case PlayerSpec::Kind::ImprintedController:
            return true;
        default:
            return false;
    }
}

ControlSpec ControlSpec::parse(const ScriptAbility &line, bool allowX, const QMap<QString, QString> *svars)
{
    if (!line.isValid()) {
        return {};
    }
    if (line.kind == QLatin1String("Mode")) {
        if (line.api == QLatin1String("Continuous") && line.has(QStringLiteral("GainControl"))) {
            return parseStatic(line);
        }
        return {};
    }
    if (line.kind != QLatin1String("AB") && line.kind != QLatin1String("SP") && line.kind != QLatin1String("DB")) {
        return {};
    }
    if (line.api == QLatin1String("GainControl")) {
        if (line.has(QStringLiteral("AllValid")) && !line.has(QStringLiteral("Defined"))) {
            return parseGainControlMassTake(line);
        }
        return parseGainControl(line, allowX, svars);
    }
    if (line.api == QLatin1String("GainControlVariant")) {
        const QString change = line.param(QStringLiteral("ChangeController")).trimmed();
        if (!line.param(QStringLiteral("AllValid")).trimmed().isEmpty() &&
            (change == QLatin1String("NextPlayerInChosenDirection") || change == QLatin1String("CardOwner") ||
             change == QLatin1String("Random"))) {
            return parseGainControlAll(line);
        }
        return parseGainControl(line, allowX, svars, ControlSpec::Api::GainControlVariant);
    }
    if (line.api == QLatin1String("ExchangeControl")) {
        return parseExchangeControl(line);
    }
    if (line.api == QLatin1String("ControlPlayer")) {
        return parseControlPlayer(line);
    }
    return {};
}

QList<ControlSpec> ControlSpec::parseFace(const CardFace &face)
{
    QList<ControlSpec> out;
    const auto take = [&out, &face](const ScriptAbility &line) {
        const ControlSpec s = parse(line, false, &face.svars);
        if (s.api != Api::None) {
            out.append(s);
        }
    };
    for (const ScriptAbility &line : face.abilities) {
        take(line);
    }
    for (const ScriptAbility &line : face.statics) {
        take(line);
    }
    for (auto it = face.svars.cbegin(); it != face.svars.cend(); ++it) {
        take(ScriptAbility::parse(it.value()));
    }
    return out;
}

} // namespace rules
