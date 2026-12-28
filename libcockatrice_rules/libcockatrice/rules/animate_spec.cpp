// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "animate_spec.h"

#include "ability_facts.h"
#include "ability_grant.h"
#include "attach_spec.h"
#include "combat_restriction.h"
#include "cost_modifier.h"
#include "defined_spec.h"
#include "effect_registry.h"
#include "effects/effect_static.h"
#include "keyword_grant.h"
#include "land_play_static.h"
#include "mana_ability.h"
#include "play_permission_static.h"
#include "replacement_spec.h"
#include "script_support.h"
#include "trigger_mode.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

namespace
{

void refuse(AnimateSpec &spec, const QString &reason)
{
    if (!spec.unsupported.contains(reason)) {
        spec.unsupported.append(reason);
    }
}

bool isTrue(const QString &value)
{
    return value.trimmed() == QLatin1String("True"); // takes a bare value (not a key), so no ScriptAbility::flag
}

/// A power or toughness: an integer, or the name of an SVar CountExpr can read.
void parsePtSide(AnimateSpec &spec,
                 const QString &key,
                 const QString &raw,
                 const QMap<QString, QString> &svars,
                 bool &has,
                 int &value,
                 bool &isExpr,
                 CountExpr &expr)
{
    const QString text = raw.trimmed();
    has = true;
    bool ok = false;
    value = text.toInt(&ok);
    if (ok) {
        return;
    }
    static const QRegularExpression nameRegex(QStringLiteral("^[A-Za-z][A-Za-z0-9_]*$"));
    if (!nameRegex.match(text).hasMatch()) {
        refuse(spec, QStringLiteral("pt:") + key + QLatin1Char('=') + text);
        return;
    }
    expr = CountExpr::parse(QStringLiteral("SVar$") + text, svars);
    isExpr = true;
    if (!expr.isSupported()) {
        for (const QString &reason : expr.unsupported) {
            refuse(spec, reason);
        }
        if (expr.unsupported.isEmpty()) {
            refuse(spec, QStringLiteral("pt:") + key + QLatin1Char('=') + text);
        }
    }
}

bool isCardTypeOrSupertype(const QString &name)
{
    static const QSet<QString> known = {"Artifact", "Creature", "Enchantment", "Land",    "Planeswalker",
                                        "Battle",   "Kindred",  "Instant",     "Sorcery", "Legendary",
                                        "Snow",     "Basic",    "World",       "Tribal"};
    return known.contains(name);
}

/// `Triggers$ A,B`: each name is an SVar holding a `Mode$` trigger line the affected permanent gets for the
/// duration. The server offers it like a printed trigger of that permanent, so it must be one it can offer and run
/// from a battlefield watcher: a supported mode, an Execute chain it can run, nothing remembered, and not a mode that
/// fires as the permanent leaves.
bool playsNotedCard(const ScriptAbility &link)
{
    return link.api == QLatin1String("Play") &&
           link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("RememberedLKI") &&
           link.param(QStringLiteral("CopyCard")).trimmed() == QLatin1String("True");
}

void parseTriggers(AnimateSpec &spec,
                   const QString &value,
                   const QMap<QString, QString> &svars,
                   bool imprintedHost = false)
{
    const QStringList names = value.split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (names.isEmpty() || names.size() > 8) {
        refuse(spec, QStringLiteral("grants:Triggers.count"));
        return;
    }
    // A trigger whose chain holds another Animate is read, not recursed forever.
    static thread_local int depth = 0;
    if (depth > 2) {
        refuse(spec, QStringLiteral("grants:Triggers.depth"));
        return;
    }
    struct DepthGuard
    {
        DepthGuard()
        {
            ++depth;
        }
        ~DepthGuard()
        {
            --depth;
        }
    } guard;
    CardFace scratch; // checkChain reads only the SVars of the face the trigger came from
    scratch.svars = svars;
    for (const QString &raw : names) {
        const QString name = raw.trimmed();
        if (name.isEmpty() || name.contains(QLatin1Char(' ')) || spec.triggers.contains(name)) {
            refuse(spec, QStringLiteral("grants:Triggers.count"));
            continue;
        }
        if (!svars.contains(name)) {
            refuse(spec, QStringLiteral("svar-missing:") + name);
            continue;
        }
        const ScriptAbility trigger = effectTriggerLine(svars.value(name));
        if (!trigger.isValid() || trigger.kind != QLatin1String("Mode") || isDelayedTriggerLine(svars.value(name))) {
            refuse(spec, QStringLiteral("grants:Triggers.unparsed"));
            continue;
        }
        // ANIM-EXILE (t8-507): a trigger granted to a card kept in exile watches from there (TriggerZones$ Exile),
        // and a battlefield grant keeps its own zone. Any other zone is still refused: the server offers a granted
        // trigger only for a card on the battlefield or in exile.
        const QStringList triggerZones = triggerZoneNames(trigger);
        bool zonesReadable = true;
        for (const QString &zone : triggerZones) {
            zonesReadable = zonesReadable && (zone == QLatin1String("Battlefield") || zone == QLatin1String("Exile"));
        }
        if (!zonesReadable) {
            refuse(spec, QStringLiteral("grants:Triggers.zone:") + triggerZones.join(QLatin1Char(',')));
        }
        for (const QString &reason : checkTriggerLine(scratch, trigger)) {
            refuse(spec, reason);
        }
        const TriggerSpec parsed = TriggerSpec::parse(trigger);
        const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(parsed.event);
        // A leaves-the-battlefield trigger of the permanent itself ("when this dies / leaves": Dies or ChangesZone from
        // the battlefield, ValidCard$ Card.Self) is judged after it left from the buff the game keeps for that command
        // (Server_Game::departedTriggerBuffs). Any other leaver form (others dying, batches, sacrifices) stays manual.
        if (rule && (rule->watchesLeavers || rule->subjectIsBatch)) {
            const bool selfLeaver =
                !rule->subjectIsBatch &&
                (parsed.event == TriggerSpec::Event::Dies || parsed.event == TriggerSpec::Event::ZoneChanged) &&
                trigger.param(QStringLiteral("ValidCard")).trimmed() == QLatin1String("Card.Self");
            if (!selfLeaver) {
                refuse(spec, QStringLiteral("grants:Triggers.leaves"));
            }
        }
        // The Execute chain: nothing remembered. A target is chosen when the offer resolves, like a printed trigger's.
        QString execute = trigger.param(QStringLiteral("Execute")).trimmed();
        // A memory the chain itself fills (`RememberChanged$ True` on a Dig, then an Effect reading
        // `RememberObjects$ Remembered`, then the Cleanup) is the resolve's own set, so it may be read after the link
        // that made it; a read with nothing earlier in the chain remembering stays refused.
        bool chainRemembers = false;
        for (int step = 0; !execute.isEmpty() && step < 12; ++step) {
            const QString link = svars.value(execute);
            const ScriptAbility parsedLink = ScriptAbility::parse(link);
            // An imprinted token remembers the card its maker's cost exiled, so a trigger granted to it reads that
            // list (the chain check asks for the Token link that wrote it, grantsRememberedReader).
            if (link.contains(QLatin1String("Remembered")) && !playsNotedCard(parsedLink) && !chainRemembers &&
                !imprintedHost) {
                refuse(spec, QStringLiteral("trigger:remembered"));
            }
            for (const QString &key : {QStringLiteral("RememberChanged"), QStringLiteral("RememberTargets"),
                                       QStringLiteral("RememberMilled"), QStringLiteral("RememberDrawn")}) {
                chainRemembers = chainRemembers || parsedLink.param(key).trimmed() == QLatin1String("True");
            }
            execute = parsedLink.param(QStringLiteral("SubAbility")).trimmed();
        }
        spec.triggers.append(name);
    }
}

/// ACTIVATION-ZONE (t8-507): whether every zone an `ActivationZone$` names is one the activation command can
/// activate from. Granted abilities are only offered from the battlefield or exile (matching the trigger zone check),
/// so any other zone is a restriction that stays manual.
bool activationZoneReadable(const QString &value)
{
    static const QStringList zones = {QStringLiteral("Battlefield"), QStringLiteral("Exile")};
    for (const QString &raw : value.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString part = raw.trimmed();
        bool known = false;
        for (const QString &zone : zones) {
            known = known || part.compare(zone, Qt::CaseInsensitive) == 0;
        }
        if (!known) {
            return false;
        }
    }
    return true;
}

/// CONT-GRANTS-5: `Abilities$ A, B`. Each name is an SVar holding an `AB$` line the activate or mana path can run
/// for the permanent (the shapes a static's AddAbility$ grants): a mana line parseGrantedMana reads, or an activated
/// line with a cost the server pays, a limit the activate path counts and a chain that passes. A printed-only
/// restriction (boast, activation zone, phases, activator) stays manual, as for a static's grant.
void parseAbilities(AnimateSpec &spec, const QString &value, const QMap<QString, QString> &svars)
{
    const QStringList names = value.split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (names.isEmpty() || names.size() > 8) {
        refuse(spec, QStringLiteral("grants:Abilities.count"));
        return;
    }
    CardFace scratch; // the chain check reads only the SVars of the face the line came from
    scratch.svars = svars;
    for (const QString &raw : names) {
        const QString name = raw.trimmed();
        if (name.isEmpty() || name.contains(QLatin1Char(' ')) || spec.abilities.contains(name)) {
            refuse(spec, QStringLiteral("grants:Abilities.count"));
            continue;
        }
        if (!svars.contains(name)) {
            refuse(spec, QStringLiteral("svar-missing:") + name);
            continue;
        }
        const ScriptAbility line = ScriptAbility::parse(svars.value(name));
        if (!line.isValid() || line.kind != QLatin1String("AB")) {
            refuse(spec, QStringLiteral("grants:Abilities.unparsed"));
            continue;
        }
        if (isManaAbility(scratch, line)) {
            // GRANTED-MANA: the mana path reads a buff's mana lines like a static's AddAbility$ ones; a rider, a
            // condition or a limit it can't place on the receiver stays manual.
            const ManaAbility mana = parseGrantedMana(scratch, line, name);
            if (!mana.unsupported.isEmpty()) {
                refuse(spec, QStringLiteral("grants:Abilities.mana"));
                continue;
            }
            spec.abilities.append(name);
            continue;
        }
        const ActivationRestriction ar = ActivationRestriction::parse(line);
        // ANIM-EXILE (t8-507): the activation command reads ActivationZone$, so a zone it can activate from (exile
        // for a card kept there) is not a restriction; an unreadable zone still is.
        const QString activationZone = line.param(QStringLiteral("ActivationZone")).trimmed();
        bool restricted = (!activationZone.isEmpty() && !activationZoneReadable(activationZone)) ||
                          line.has(QStringLiteral("Activator"));
        // ACTIVATION-WORD: PlayerTurn$ / OpponentTurn$ are read by the offer's gate, which is checked for a granted
        // line; every other reason is only enforced on a printed ability.
        const StaticCondition gate = StaticCondition::parseParams(line);
        for (const QString &reason : ar.reasons) {
            const bool turnGate =
                reason.endsWith(QLatin1String(".PlayerTurn")) || reason.endsWith(QLatin1String(".OpponentTurn"));
            // ONCE-PER-GAME: a `GameActivationLimit$ 1` is counted on the receiving permanent by the activate path.
            const bool oncePerGame = reason.endsWith(QLatin1String(".GameActivationLimit")) && ar.oncePerGame;
            if (oncePerGame) {
                continue;
            }
            if (!turnGate || !gate.conditional) {
                restricted = true;
            }
        }
        if (restricted) {
            refuse(spec, QStringLiteral("grants:Abilities.restricted"));
            continue;
        }
        // GRANTED-COST: `Q` and own counters are paid on the battlefield only.
        if (!grantedCostPayable(line.param(QStringLiteral("Cost"))) ||
            (line.has(QStringLiteral("ActivationZone")) &&
             Cost::parse(line.param(QStringLiteral("Cost"))).hasGrantPaidPart())) {
            refuse(spec, QStringLiteral("grants:Abilities.cost"));
            continue;
        }
        // The activate path runs it: a whole-number ActivationLimit$ is counted on the receiver and a loyalty-only
        // cost is paid there. Anything else it refuses (an unreadable gate, a loyalty marker with more to pay).
        // ANIM-EXILE: grantedActivationRuns judges a grant activated from the battlefield and refuses any
        // ActivationZone$; the command reads the zone, so the probe leaves that one parameter out.
        ScriptAbility probe;
        probe.kind = line.kind;
        probe.api = line.api;
        for (const auto &param : line.params) {
            if (param.first != QLatin1String("ActivationZone")) {
                probe.params.append(param);
            }
        }
        if (!grantedActivationRuns(scratch, probe, true)) {
            refuse(spec, QStringLiteral("grants:Abilities.restricted"));
            continue;
        }
        const QStringList why = checkGrantedChain(scratch, line);
        for (const QString &reason : why) {
            refuse(spec, reason);
        }
        if (why.isEmpty()) {
            spec.abilities.append(name);
        }
    }
}

/// `staticAbilities$ A, B`: each name is an SVar holding a `Mode$ Continuous` static that only gives the animated
/// permanent itself keywords (`Affected$ Card.Self | AddKeyword$ ...`). For the animation's duration that is what
/// `Keywords$` does, so the keywords join spec.keywords and the buff the server already applies. Any other static
/// (P/T, types, other affected permanents, conditions) stays manual as `grants:staticAbilities`.
void parseStaticAbilities(AnimateSpec &spec, const QString &value, const QMap<QString, QString> &svars)
{
    const QStringList names = value.split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (names.isEmpty() || names.size() > 8) {
        refuse(spec, QStringLiteral("grants:staticAbilities"));
        return;
    }
    QStringList seen;
    for (const QString &raw : names) {
        const QString name = raw.trimmed();
        if (name.isEmpty() || name.contains(QLatin1Char(' ')) || seen.contains(name)) {
            refuse(spec, QStringLiteral("grants:staticAbilities"));
            continue;
        }
        seen.append(name);
        if (!svars.contains(name)) {
            refuse(spec, QStringLiteral("svar-missing:") + name);
            continue;
        }
        const ScriptAbility line = ScriptAbility::parse(svars.value(name));
        // AG2: a combat mode, or CantRegenerate, is the receiver's own static for the animation's duration: the
        // server keeps the SVar name on the buff and the combat readers take the line from the grantor's face.
        if (line.isValid() && line.kind == QLatin1String("Mode") &&
            (isGrantedCombatMode(line.api) || line.api == QLatin1String("CantRegenerate") ||
             line.api == QLatin1String("CantSacrifice"))) {
            // Only the receiver reads the granted line, so one about other permanents would protect nothing.
            if (line.api == QLatin1String("CantSacrifice") &&
                line.param(QStringLiteral("ValidCard")) != QLatin1String("Card.Self")) {
                refuse(spec, QStringLiteral("grants:staticAbilities.") + line.api);
                continue;
            }
            CardFace scratch; // the checks read only the SVars of the face the line came from
            scratch.svars = svars;
            const QStringList why = checkStaticLine(scratch, line);
            if (!why.isEmpty()) {
                refuse(spec, QStringLiteral("grants:staticAbilities.") + line.api);
                for (const QString &reason : why) {
                    refuse(spec, QStringLiteral("granted:") + reason);
                }
                continue;
            }
            // Two faces' SVars are never merged: a line naming an SVar is only read from the animating card's own
            // face, so it needs the animation on that card (checked once the target is known).
            for (const auto &param : line.params) {
                if (isIgnoredParam(param.first)) {
                    continue;
                }
                // A cost SVar the combat reader prices is read from this same face (CombatRestriction::costVar),
                // so it does not name a second face's SVar.
                if (param.first == QLatin1String("Cost") && !CombatRestriction::parse(line, svars).costVar.isEmpty()) {
                    continue;
                }
                static const QRegularExpression word(QStringLiteral("[A-Za-z_][A-Za-z0-9_]*"));
                for (auto it = word.globalMatch(param.second); it.hasNext();) {
                    const QString token = it.next().captured();
                    // `Creature.powerGTX` names X as a suffix; reading too much only refuses more.
                    for (auto svar = svars.constBegin(); svar != svars.constEnd(); ++svar) {
                        if (svar.key() != name && token.endsWith(svar.key())) {
                            spec.staticsNameSvars = true;
                        }
                    }
                }
            }
            if (!spec.statics.contains(name)) {
                spec.statics.append(name);
            }
            continue;
        }
        // MAYPLAY-GRANT: `Mode$ Continuous | Affected$ <selector> | MayPlay$ True | AffectedZone$ <zone>` is the
        // animated permanent's own play permission for the animation's duration. The server lists it from the buff
        // (playPermissionsOf reads StaticGrants::of with the receiver as host), so it ends with the buff, the
        // receiver leaving or the resolve being undone. Only the plain permission for the host's controller is read:
        // a limit, another player, a price word or any other key stays manual. A `CheckSVar$` gate is read only for a
        // card kept in exile (`EffectZone$ Exile`, Monk Class): the server judges it each time the card is offered
        // (CR 611.3), and the gate must be a count the rules can read.
        if (line.isValid() && line.kind == QLatin1String("Mode") && line.api == QLatin1String("Continuous") &&
            line.has(QStringLiteral("MayPlay"))) {
            static const QSet<QString> plainKeys = {"Mode", "Affected", "MayPlay", "AffectedZone", "EffectZone"};
            static const QSet<QString> exileGateKeys = {"CheckSVar", "SVarCompare"};
            const PlayPermissionStatic permission = PlayPermissionStatic::parse(line);
            const QString effectZone = permission.effectZone.trimmed();
            const bool inExile = effectZone == QLatin1String("Exile");
            bool plain = true;
            for (const auto &param : line.params) {
                plain = plain && (isIgnoredParam(param.first) || plainKeys.contains(param.first) ||
                                  (inExile && exileGateKeys.contains(param.first)));
            }
            // A kept-in-exile grant must carry a readable gate; an ungated one stays manual.
            bool gateOk = inExile ? false : !permission.condition.conditional;
            if (inExile && permission.condition.conditional) {
                const StaticCondition &gate = permission.condition;
                gateOk = gate.hasSVarCheck && !gate.hasSecondSVarCheck && !gate.hasThirdSVarCheck &&
                         !gate.hasPresence && gate.named.isEmpty() && gate.phases.isEmpty() && gate.isSupported() &&
                         CountExpr::parseAmount(gate.svarName, svars).isSupported();
            }
            plain = plain && permission.isSupported() && permission.who == PlayPermissionStatic::Who::You && gateOk &&
                    permission.limit == 0 && !permission.laterTurn && !permission.topOnly &&
                    !permission.zone.isEmpty() &&
                    (effectZone.isEmpty() || effectZone == QLatin1String("Battlefield") || inExile);
            if (!plain) {
                refuse(spec, QStringLiteral("grants:staticAbilities.MayPlay"));
                for (const QString &reason : permission.reasons) {
                    refuse(spec, QStringLiteral("granted:") + reason);
                }
                continue;
            }
            if (!spec.statics.contains(name)) {
                spec.statics.append(name);
            }
            continue;
        }
        // AG3: `Mode$ Continuous | Affected$ You | AdjustLandPlays$ N` is a land-play static of the animated
        // permanent's controller for the animation's duration. The server reads it from the buff (maxLandPlays), so
        // it ends with the buff; a gated, off-battlefield or otherwise unreadable line stays manual.
        if (line.isValid() && line.kind == QLatin1String("Mode") && line.api == QLatin1String("Continuous") &&
            line.has(QStringLiteral("AdjustLandPlays"))) {
            const LandPlayStatic lands = LandPlayStatic::parse(line);
            if (!lands.isSupported() || lands.forbids) {
                refuse(spec, QStringLiteral("grants:staticAbilities.AdjustLandPlays"));
                for (const QString &reason : lands.reasons) {
                    refuse(spec, QStringLiteral("granted:") + reason);
                }
                continue;
            }
            if (!spec.statics.contains(name)) {
                spec.statics.append(name);
            }
            continue;
        }
        // AG4: a cost static (`Mode$ ReduceCost` / `RaiseCost`, ValidCard self) is priced for the animated
        // permanent like a Continuous `AddStaticAbility$` one: the cost readers read the buff's statics and
        // "Self" in the line is the receiver. A gated line or one affecting other permanents stays manual.
        if (line.isValid() && CostModifier::isCostModifier(line) &&
            line.param(QStringLiteral("ValidCard")).trimmed() == QLatin1String("Card.Self")) {
            CardFace scratch; // the checks read only the SVars of the face the line came from
            scratch.svars = svars;
            const QStringList why = checkStaticLine(scratch, line);
            if (!why.isEmpty()) {
                refuse(spec, QStringLiteral("grants:staticAbilities.ReduceCost"));
                for (const QString &reason : why) {
                    refuse(spec, QStringLiteral("granted:") + reason);
                }
                continue;
            }
            if (!spec.statics.contains(name)) {
                spec.statics.append(name);
            }
            continue;
        }
        // 687b: `Mode$ Continuous | AffectedDefined$ Enchanted | RemoveKeyword$ K` (Earthbind) is the holder's own
        // static aimed at the permanent it is attached to. The server reads it from the buff like any granted line
        // (ContinuousWalk::forEach), with the holder as the line's source, so it ends with the buff. Only the plain
        // removal of the attached permanent is read: another selector, a gate or any other key stays manual.
        if (line.isValid() && line.kind == QLatin1String("Mode") && line.api == QLatin1String("Continuous") &&
            line.has(QStringLiteral("RemoveKeyword"))) {
            const QString defined = line.param(QStringLiteral("AffectedDefined")).trimmed();
            bool plain = defined == QLatin1String("Enchanted") || defined == QLatin1String("Equipped");
            for (const auto &param : line.params) {
                const QString &key = param.first;
                if (!isIgnoredParam(key) && key != QLatin1String("AffectedDefined") &&
                    key != QLatin1String("RemoveKeyword")) {
                    plain = false;
                }
            }
            if (plain) {
                const KeywordRemoval removal = KeywordRemoval::parse(line);
                if (!removal.supported()) {
                    refuse(spec, QStringLiteral("grants:staticAbilities"));
                    for (const QString &reason : removal.unsupported) {
                        refuse(spec, QStringLiteral("granted:") + reason);
                    }
                    continue;
                }
                if (!spec.statics.contains(name)) {
                    spec.statics.append(name);
                }
                continue;
            }
        }
        // `Mode$ Continuous | AffectedDefined$ Equipped | AddPower$ N | AddToughness$ M` ("Equipped creature gets
        // +N/+M"): the granted Equipment's own pump, read from the buff by the P/T pass with the holder as the line's
        // source. Only plain integers on the permanent it is attached to are read; a gate, a count, another key or
        // another selector stays manual.
        if (line.isValid() && line.kind == QLatin1String("Mode") && line.api == QLatin1String("Continuous") &&
            line.param(QStringLiteral("AffectedDefined")).trimmed() == QLatin1String("Equipped") &&
            (line.has(QStringLiteral("AddPower")) || line.has(QStringLiteral("AddToughness")))) {
            bool plain = true;
            for (const auto &param : line.params) {
                const QString &key = param.first;
                if (key == QLatin1String("AddPower") || key == QLatin1String("AddToughness")) {
                    bool ok = false;
                    param.second.trimmed().toInt(&ok);
                    plain = plain && ok;
                } else if (key == QLatin1String("Affected")) {
                    plain = plain && param.second.trimmed() == QLatin1String("Creature");
                } else if (!isIgnoredParam(key) && key != QLatin1String("AffectedDefined")) {
                    plain = false;
                }
            }
            if (plain) {
                if (!spec.statics.contains(name)) {
                    spec.statics.append(name);
                }
                continue;
            }
        }
        const bool setsPt = line.has(QStringLiteral("SetPower")) || line.has(QStringLiteral("SetToughness"));
        const bool addsPt = line.has(QStringLiteral("AddPower")) || line.has(QStringLiteral("AddToughness"));
        bool selfKeywordsOnly = line.isValid() && line.kind == QLatin1String("Mode") &&
                                line.api == QLatin1String("Continuous") &&
                                (line.has(QStringLiteral("AddKeyword")) || setsPt || addsPt);
        bool namesSelf = false;
        bool playerTurnOnly = false; // `Condition$ PlayerTurn`: the keyword holds on the controller's turn only
        bool cda = false;
        bool anyAffected = false;
        for (const auto &param : line.params) {
            const QString &key = param.first;
            const QString val = param.second.trimmed();
            if (isIgnoredParam(key) || key == QLatin1String("AddKeyword")) {
                continue;
            }
            if (key == QLatin1String("Condition") && val == QLatin1String("PlayerTurn") && !setsPt && !addsPt) {
                playerTurnOnly = true;
                continue;
            }
            if (key == QLatin1String("CharacteristicDefining") && val == QLatin1String("True")) {
                cda = true; // layer 7a, below any base P/T an animation or static sets
                continue;
            }
            if (key == QLatin1String("EffectZone") &&
                (val == QLatin1String("Battlefield") || val == QLatin1String("All"))) {
                continue; // the animation's duration, not the zone, bounds the permanent
            }
            if (key == QLatin1String("SetPower") || key == QLatin1String("SetToughness") ||
                key == QLatin1String("AddPower") || key == QLatin1String("AddToughness")) {
                // D2: a base P/T the static sets on the permanent itself is what Power$ / Toughness$ say; a plain
                // bonus is the buff's addPower / addToughness (layer 7c).
                continue;
            }
            anyAffected = anyAffected || key == QLatin1String("Affected") || key == QLatin1String("AffectedDefined");
            const bool self = (key == QLatin1String("Affected") && val == QLatin1String("Card.Self")) ||
                              (key == QLatin1String("AffectedDefined") && val == QLatin1String("Self"));
            if (!self) {
                selfKeywordsOnly = false;
            }
            namesSelf = namesSelf || self;
        }
        // A characteristic-defining line has no Affected$: it is the permanent's own.
        namesSelf = namesSelf || (cda && !anyAffected);
        if (!selfKeywordsOnly || !namesSelf) {
            // AG2: a mode no reader takes names itself, so the coverage dump shows what is left per mode.
            refuse(spec, line.isValid() && line.kind == QLatin1String("Mode") && line.api != QLatin1String("Continuous")
                             ? QStringLiteral("grants:staticAbilities.") + line.api
                             : QStringLiteral("grants:staticAbilities"));
            continue;
        }
        if (addsPt) {
            // Only a plain number; a live count (CDA or an SVar amount) stays manual.
            for (const QString &key : {QStringLiteral("AddPower"), QStringLiteral("AddToughness")}) {
                if (!line.has(key)) {
                    continue;
                }
                bool ok = false;
                const QString text = line.param(key).trimmed();
                const int amount = text.toInt(&ok);
                static const QRegularExpression svarName(QStringLiteral("^[A-Za-z][A-Za-z0-9_]*$"));
                if (!ok && !line.has(QStringLiteral("CharacteristicDefining")) && svarName.match(text).hasMatch()) {
                    // A live count (`AddPower$ X`, X an SVar the board answers): followed on every recompute.
                    const bool power = key == QLatin1String("AddPower");
                    CountExpr expr = CountExpr::parse(QStringLiteral("SVar$") + text, svars);
                    if (!expr.isSupported() || expr.usesTarget()) {
                        refuse(spec, QStringLiteral("grants:staticAbilities"));
                        continue;
                    }
                    (power ? spec.liveAddPower : spec.liveAddToughness) = true;
                    (power ? spec.addPowerExpr : spec.addToughnessExpr) = expr;
                    continue;
                }
                if (!ok || line.has(QStringLiteral("CharacteristicDefining"))) {
                    refuse(spec, QStringLiteral("grants:staticAbilities"));
                    continue;
                }
                (key == QLatin1String("AddPower") ? spec.addPower : spec.addToughness) += amount;
            }
            spec.addsPtStatic = true;
        }
        if (setsPt) {
            if (cda && (!line.has(QStringLiteral("SetPower")) || !line.has(QStringLiteral("SetToughness")))) {
                refuse(spec,
                       QStringLiteral("grants:staticAbilities")); // a characteristic-defining line sets both sides
                continue;
            }
            for (const bool power : {true, false}) {
                const QString key = QLatin1String(power ? "SetPower" : "SetToughness");
                if (!line.has(key)) {
                    continue;
                }
                bool &has = power ? spec.hasPower : spec.hasToughness;
                if (has) {
                    refuse(spec, QStringLiteral("grants:staticAbilities")); // the animation already sets it
                    continue;
                }
                if (power) {
                    parsePtSide(spec, key, line.param(key), svars, spec.hasPower, spec.power, spec.powerIsExpr,
                                spec.powerExpr);
                } else {
                    parsePtSide(spec, key, line.param(key), svars, spec.hasToughness, spec.toughness,
                                spec.toughnessIsExpr, spec.toughnessExpr);
                }
                // A static's count follows the board for as long as the animation lasts (the Animate line's own
                // `Power$ X` is worked out once). The server can't read a target the static has no way to name.
                const bool isExpr = power ? spec.powerIsExpr : spec.toughnessIsExpr;
                const CountExpr &expr = power ? spec.powerExpr : spec.toughnessExpr;
                if (isExpr) {
                    (power ? spec.livePower : spec.liveToughness) = true;
                    spec.livePt = true;
                    if (expr.usesTarget()) {
                        refuse(spec, QStringLiteral("grants:staticAbilities"));
                    }
                }
                if (cda) {
                    if (!isExpr) {
                        refuse(spec, QStringLiteral("grants:staticAbilities")); // a plain number isn't a count
                    }
                    spec.livePtCda = true;
                }
            }
        }
        if (line.has(QStringLiteral("AddKeyword"))) {
            const KeywordGrant parsed = KeywordGrant::parse(line);
            for (const QString &reason : parsed.unsupported) {
                refuse(spec, reason);
            }
            for (const QString &reason : parsed.manualReasons) {
                if (!spec.manualReasons.contains(reason)) {
                    spec.manualReasons.append(reason);
                }
            }
            for (const QString &keyword : parsed.keywords) {
                QStringList &into = playerTurnOnly ? spec.controllerTurnKeywords : spec.keywords;
                if (!into.contains(keyword)) {
                    into.append(keyword);
                }
            }
        }
    }
}

} // namespace

QString subtypeOwner(const QString &subtype)
{
    static const QSet<QString> land = {"Plains", "Island", "Swamp",       "Mountain", "Forest", "Desert",
                                       "Gate",   "Lair",   "Locus",       "Cave",     "Town",   "Sphere",
                                       "Urza's", "Mine",   "Power-Plant", "Tower"};
    static const QSet<QString> artifact = {"Equipment",   "Vehicle",    "Treasure",   "Clue",  "Food", "Fortification",
                                           "Blood",       "Map",        "Powerstone", "Gold",  "Junk", "Incubator",
                                           "Contraption", "Attraction", "Spacecraft", "Lander"};
    static const QSet<QString> enchantment = {"Aura", "Saga", "Class",      "Curse", "Shrine",
                                              "Room", "Case", "Background", "Role",  "Cartouche"};
    if (land.contains(subtype)) {
        return QStringLiteral("Land");
    }
    if (artifact.contains(subtype)) {
        return QStringLiteral("Artifact");
    }
    if (enchantment.contains(subtype)) {
        return QStringLiteral("Enchantment");
    }
    if (subtype == QLatin1String("Siege")) {
        return QStringLiteral("Battle");
    }
    return QStringLiteral("Creature");
}

bool isCardTypeWord(const QString &word)
{
    return isCardTypeOrSupertype(word);
}

void applyTypeChange(QStringList &types,
                     bool removeCardTypes,
                     bool removeSubTypes,
                     bool removeCreatureTypes,
                     const QStringList &add,
                     bool removeLandTypes,
                     const QStringList &remove)
{
    static const QSet<QString> supertypes = {"Legendary", "Snow", "Basic", "World"};
    QStringList kept;
    for (const QString &type : types) {
        if (remove.contains(type)) {
            continue; // RemoveTypes$: exactly the named type goes
        }
        const bool isWord = isCardTypeWord(type);
        const bool isSuper = supertypes.contains(type);
        if (isWord && !isSuper) { // a card type
            if (!removeCardTypes) {
                kept.append(type);
            }
        } else if (isSuper) {
            kept.append(type);
        } else if (!removeSubTypes && !(removeCreatureTypes && subtypeOwner(type) == QLatin1String("Creature")) &&
                   !(removeLandTypes && subtypeOwner(type) == QLatin1String("Land"))) {
            kept.append(type);
        }
    }
    for (const QString &type : add) {
        if (!kept.contains(type)) {
            kept.append(type);
        }
    }
    if (removeCardTypes || !remove.isEmpty()) {
        // A creature type needs Creature or Kindred; a land type needs Land; and so on.
        QStringList sane;
        for (const QString &type : kept) {
            if (isCardTypeWord(type) || add.contains(type)) {
                sane.append(type);
                continue;
            }
            const QString owner = subtypeOwner(type);
            const bool ok = owner == QLatin1String("Creature") ? kept.contains(QStringLiteral("Creature")) ||
                                                                     kept.contains(QStringLiteral("Kindred")) ||
                                                                     kept.contains(QStringLiteral("Tribal"))
                                                               : kept.contains(owner);
            if (ok) {
                sane.append(type);
            }
        }
        kept = sane;
    }
    types = kept;
}

/// The params of the SVar @p name without its kind key or Description$; empty when the line is not of the wanted
/// kind and api.
QMap<QString, QString>
lineParams(const QMap<QString, QString> &svars, const QString &name, const char *kind, const char *api)
{
    const ScriptAbility line = svars.contains(name) ? ScriptAbility::parse(svars.value(name)) : ScriptAbility();
    QMap<QString, QString> params;
    if (!line.isValid() || line.kind != QLatin1String(kind) || line.api != QLatin1String(api)) {
        return params;
    }
    for (const auto &[key, value] : line.params) {
        if (key != QLatin1String(kind) && key != QLatin1String("Description")) {
            params.insert(key, value.trimmed());
        }
    }
    return params;
}

/// `Replacements$ A`: one SVar holding "instead of the move, exile it": `Event$ Moved`, from the battlefield, on
/// the animated permanent itself, whose `ReplaceWith$` is a `ChangeZone` from the battlefield to exile of the
/// replaced card. With no `Destination$` the permanent is exiled whenever it would leave the battlefield (the
/// buff's exileIfLeaves); with `Destination$ Graveyard` only when it would die (exileIfDies, so a bounce still
/// moves it normally). `ActiveZones$ Battlefield`, `ExcludeDestination$ Exile` and `Description$` are allowed;
/// any other shape (another event, destination or body) stays manual.
void parseReplacements(AnimateSpec &spec, const QString &value, const QMap<QString, QString> &svars)
{
    const QStringList names = value.split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (names.size() == 2) {
        // The can't-lose / can't-win pair: GameLoss for You and GameWin for Opponent, both CantHappen.
        bool loss = false;
        bool win = false;
        for (const QString &raw : names) {
            const QString part = raw.trimmed();
            QMap<QString, QString> lossLine = lineParams(svars, part, "Event", "GameLoss");
            QMap<QString, QString> winLine = lineParams(svars, part, "Event", "GameWin");
            for (QMap<QString, QString> *line : {&lossLine, &winLine}) {
                line->remove(QStringLiteral("Secondary"));
                if (line->value(QStringLiteral("ActiveZones")) == QLatin1String("Battlefield")) {
                    line->remove(QStringLiteral("ActiveZones"));
                }
            }
            const QMap<QString, QString> wantedLoss = {{QStringLiteral("ValidPlayer"), QStringLiteral("You")},
                                                       {QStringLiteral("Layer"), QStringLiteral("CantHappen")}};
            const QMap<QString, QString> wantedWin = {{QStringLiteral("ValidPlayer"), QStringLiteral("Opponent")},
                                                      {QStringLiteral("Layer"), QStringLiteral("CantHappen")}};
            if (lossLine == wantedLoss && !loss) {
                loss = true;
            } else if (winLine == wantedWin && !win) {
                win = true;
            }
        }
        if (!loss || !win) {
            refuse(spec, QStringLiteral("grants:Replacements"));
            return;
        }
        spec.grantsCantLoseShield = true;
        return;
    }
    if (names.size() != 1) {
        refuse(spec, QStringLiteral("grants:Replacements"));
        return;
    }
    const QString name = names.first().trimmed();
    if (!svars.contains(name)) {
        refuse(spec, QStringLiteral("svar-missing:") + name);
        return;
    }
    // "Doesn't untap during your untap step while it has a <TYPE> counter" (Glyph of Delusion, Mindbender Spores).
    {
        const QMap<QString, QString> untap = lineParams(svars, name, "Event", "Untap");
        static const QRegularExpression held(QStringLiteral("^Card\\.Self\\+counters_GE1_([A-Za-z0-9_]+)$"));
        const QRegularExpressionMatch m = held.match(untap.value(QStringLiteral("ValidCard")));
        if (!untap.isEmpty() && m.hasMatch() && untap.size() == 3 &&
            untap.value(QStringLiteral("ValidStepTurnToController")) == QLatin1String("You") &&
            untap.value(QStringLiteral("Layer")) == QLatin1String("CantHappen")) {
            spec.untapHeldCounter = m.captured(1);
            return;
        }
    }
    // "If this creature would deal combat damage to a player, prevent that damage" and run a body in its place
    // (Sokrates: its controller and that player each draw half that many cards). The line is the creature's own
    // (`ValidSource$ Card.Self`), read by the same DamageDone body reader a printed line goes through; the server holds
    // it on the buff and offers it as the creature's line until the buff ends.
    {
        const QMap<QString, QString> damage = lineParams(svars, name, "Event", "DamageDone");
        if (!damage.isEmpty()) {
            CardFace face;
            face.svars = svars;
            const ScriptAbility line = ScriptAbility::parse(svars.value(name));
            const ReplacementSpec read = ReplacementSpec::parse(face, line);
            if (damage.value(QStringLiteral("ValidSource")) == QLatin1String("Card.Self") &&
                damage.value(QStringLiteral("ValidTarget")) == QLatin1String("Player") &&
                damage.value(QStringLiteral("IsCombat")) == QLatin1String("True") &&
                damage.value(QStringLiteral("Prevent")) == QLatin1String("True") &&
                read.kind == ReplacementSpec::DamageBodyLine &&
                read.damageBody.api == ReplacementSpec::DamageBody::Chain && read.bodySupported(face)) {
                spec.damageDrawReplacements.append(name);
            } else {
                refuse(spec, QStringLiteral("grants:Replacements"));
            }
            return;
        }
    }
    QMap<QString, QString> event = lineParams(svars, name, "Event", "Moved");
    const QString bodyName = event.take(QStringLiteral("ReplaceWith"));
    if (event.value(QStringLiteral("ActiveZones")) == QLatin1String("Battlefield")) {
        event.remove(QStringLiteral("ActiveZones"));
    }
    if (event.value(QStringLiteral("ExcludeDestination")) == QLatin1String("Exile")) {
        event.remove(QStringLiteral("ExcludeDestination"));
    }
    const QString destination = event.take(QStringLiteral("Destination"));
    const QMap<QString, QString> wantedEvent = {{QStringLiteral("Origin"), QStringLiteral("Battlefield")},
                                                {QStringLiteral("ValidCard"), QStringLiteral("Card.Self")}};
    const QMap<QString, QString> wantedBody = {{QStringLiteral("Origin"), QStringLiteral("Battlefield")},
                                               {QStringLiteral("Destination"), QStringLiteral("Exile")},
                                               {QStringLiteral("Defined"), QStringLiteral("ReplacedCard")}};
    if (event != wantedEvent || lineParams(svars, bodyName, "DB", "ChangeZone") != wantedBody ||
        (!destination.isEmpty() && destination != QLatin1String("Graveyard"))) {
        refuse(spec, QStringLiteral("grants:Replacements"));
        return;
    }
    if (destination == QLatin1String("Graveyard")) {
        spec.exileIfDies = true;
    } else {
        spec.exileIfLeaves = true;
    }
}

bool grantsRememberedReader(const ScriptAbility &animate, const QMap<QString, QString> &svars)
{
    if (animate.api != QLatin1String("Animate") ||
        animate.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Imprinted")) {
        return false;
    }
    for (const QString &raw : animate.param(QStringLiteral("Triggers")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const ScriptAbility trigger = effectTriggerLine(svars.value(raw.trimmed()));
        QString execute = trigger.param(QStringLiteral("Execute")).trimmed();
        for (int step = 0; !execute.isEmpty() && step < 12; ++step) {
            const ScriptAbility link = ScriptAbility::parse(svars.value(execute));
            if (svars.value(execute).contains(QLatin1String("Remembered")) && !playsNotedCard(link)) {
                return true;
            }
            execute = link.param(QStringLiteral("SubAbility")).trimmed();
        }
    }
    return false;
}

AnimateSpec AnimateSpec::parse(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    AnimateSpec spec;
    const bool isAnimate = ability.api == QLatin1String("Animate");
    const bool isAnimateAll = ability.api == QLatin1String("AnimateAll");
    if (!ability.isValid() || (!isAnimate && !isAnimateAll) ||
        (ability.kind != QLatin1String("AB") && ability.kind != QLatin1String("SP") &&
         ability.kind != QLatin1String("DB"))) {
        return spec;
    }
    spec.present = true;
    spec.all = isAnimateAll;

    static const QRegularExpression typeRegex(QStringLiteral("^[A-Z][A-Za-z'-]*( [A-Z][A-Za-z'-]*)*$"));
    static const QSet<QString> colorNames = {"White", "Blue", "Black", "Red", "Green", "Colorless"};
    // Parsed by other code (the cost and the chain), or only for the AI and the text.
    static const QSet<QString> passive = {"Cost", "SubAbility", "TgtPrompt", "SpellDescription", "StackDescription"};

    bool hasDefined = false;
    bool definedTargeted = false; ///< `Defined$ Targeted`: the same card ValidTgts$ names, not a second subject
    bool hasValidTgts = false;
    bool hasValidCards = false;
    QStringList cantHave;
    for (const auto &[key, rawValue] : ability.params) {
        const QString value = rawValue.trimmed();
        if (isIgnoredParam(key) || key == QLatin1String("Cost") || key == QLatin1String("SubAbility")) {
            continue;
        }
        if (key == QLatin1String("TargetMax") || key == QLatin1String("TargetMin")) {
            continue; // targetCountReasons, below
        } else if (isAnimate && ability.has(QStringLiteral("ValidTgts")) && value == QLatin1String("True") &&
                   (key == QLatin1String("TargetUnique") || key == QLatin1String("TargetsForEachPlayer") ||
                    key == QLatin1String("TargetsWithSameController") ||
                    key == QLatin1String("TargetsWithDifferentControllers"))) {
            continue; // checked when the targets are read (readLinkTargets)
        } else if (passive.contains(key)) {
            continue;
        } else if (key == QLatin1String("ConditionCheckSVar") || key == QLatin1String("ConditionSVarCompare") ||
                   key == QLatin1String("OrOtherConditionSVarCompare")) {
            continue; // the resolver's generic gate, judged by script_support for every registered family
        } else if (key == QLatin1String("Triggers")) {
            parseTriggers(spec, value, svars,
                          ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Imprinted"));
        } else if (key == QLatin1String("Abilities")) {
            parseAbilities(spec, value, svars);
        } else if (key == QLatin1String("staticAbilities")) {
            parseStaticAbilities(spec, value, svars);
        } else if (key == QLatin1String("RememberObjects") && isAnimate && value == QLatin1String("RememberedLKI")) {
            spec.noteRemembered = true;
        } else if (key == QLatin1String("ImprintCards") && isAnimate && value == QLatin1String("Remembered")) {
            // The cards an earlier link of this resolve remembered become the animated permanent's imprinted set
            // (Massimo: its granted trigger reads them as `Defined$ Imprinted`).
            spec.imprintRemembered = true;
        } else if (key == QLatin1String("RememberAnimated") || key == QLatin1String("RememberTargets")) {
            // MEMORY-PRODUCERS: the animated permanents are what this link remembers (the same set for both
            // spellings: Animate acts on its targets), read by later links as `Defined$ Remembered`.
            if (isTrue(value)) {
                spec.remembersAffected = true;
            } else if (value != QLatin1String("False")) {
                refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        } else if (key == QLatin1String("sVars")) {
            // ANIM-SVARS: the SVars are handed to the permanent, but every granted line is read from the
            // animating card's face, where they already live. A name the face lacks is the only refusal.
            for (const QString &raw : value.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const QString name = raw.trimmed();
                if (!name.isEmpty() && !svars.contains(name)) {
                    refuse(spec, QStringLiteral("svar-missing:") + name);
                }
            }
        } else if (key == QLatin1String("Replacements")) {
            parseReplacements(spec, value, svars);
        } else if (key == QLatin1String("Defined")) {
            hasDefined = true;
            definedTargeted = value == QLatin1String("Targeted");
            if (value == QLatin1String("Self")) {
                spec.defineSelf = true;
            } else if (value == QLatin1String("Targeted") || value == QLatin1String("ParentTarget")) {
                spec.defineTargeted = true; // a target an earlier link of the chain chose
                spec.defineTargetedForm = value;
            } else if (value == QLatin1String("TriggeredCard") || value == QLatin1String("TriggeredCardLKICopy") ||
                       value == QLatin1String("TriggeredAttacker") ||
                       value == QLatin1String("TriggeredAttackerLKICopy") ||
                       value == QLatin1String("TriggeredBlocker") ||
                       value == QLatin1String("TriggeredBlockerLKICopy") || value == QLatin1String("TriggeredTarget") ||
                       value == QLatin1String("TriggeredTargetLKICopy")) {
                spec.defineTriggered = true; // script_support wants a trigger whose event names the object
                spec.defineTriggeredForm = value;
            } else if (value == QLatin1String("Remembered")) {
                spec.defineRemembered = true; // script_support wants an earlier link that remembers
            } else if (value == QLatin1String("Enchanted") || value == QLatin1String("Equipped") ||
                       value == QLatin1String("ChosenCard") || value == QLatin1String("Imprinted")) {
                // MEMORY-DEFINED: the shared Defined reader names the card (an attachment's host or one kept by an
                // earlier link of the chain or on the source permanent).
                spec.defineMemory = true;
                spec.defineMemoryForm = value;
            } else if (const DefinedSpec shared = DefinedSpec::parse(value);
                       shared.isSupported() && !shared.hasPlayerPart() &&
                       (shared.kind == DefinedSpec::Targeted || shared.kind == DefinedSpec::Self ||
                        shared.kind == DefinedSpec::Remembered ||
                        (shared.kind == DefinedSpec::ValidCards &&
                         shared.reasons(QStringLiteral("Animate"), true).isEmpty()))) {
                // MEMORY-DEFINED: every other card form the shared reader resolves names the card the same way
                // (`Targeted.<selector>`, `Self.<selector>`, `RememberedLKI`, `Valid <selector>` battlefield cards).
                spec.defineMemory = true;
                spec.defineMemoryForm = value;
            } else {
                refuse(spec, QStringLiteral("defined:") + value);
            }
        } else if (key == QLatin1String("ValidTgts")) {
            hasValidTgts = true;
            spec.hasTargets = true;
            spec.targets = TargetSpec::parse(value);
            for (const QString &part : spec.targets.unsupported) {
                refuse(spec, QStringLiteral("valid:") + part);
            }
            if (!isAnimateAll && spec.targets.players != TargetSpec::None) {
                refuse(spec, QStringLiteral("target:player"));
            }
        } else if (key == QLatin1String("ValidCards")) {
            hasValidCards = true;
            spec.validCards = ValidSelector::parse(value);
            for (const QString &part : spec.validCards.unsupported) {
                refuse(spec, QStringLiteral("valid:") + part);
            }
        } else if (key == QLatin1String("Power")) {
            parsePtSide(spec, key, value, svars, spec.hasPower, spec.power, spec.powerIsExpr, spec.powerExpr);
        } else if (key == QLatin1String("Toughness")) {
            parsePtSide(spec, key, value, svars, spec.hasToughness, spec.toughness, spec.toughnessIsExpr,
                        spec.toughnessExpr);
        } else if (key == QLatin1String("Name")) {
            // NAME-IN-EFFECT: the animation renames the permanent. Only a plain name is kept: a name a choice or an
            // imprint fills in can't be read here, and CARDNAME is the card's own name, which the buff need not set.
            if (value.isEmpty() || value == QLatin1String("CARDNAME") || value.startsWith(QLatin1String("Chosen")) ||
                value.startsWith(QLatin1String("Imprint")) || value.startsWith(QLatin1String("Remembered"))) {
                refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:") + key));
            } else {
                spec.newName = value;
            }
        } else if (key == QLatin1String("Types")) {
            for (const QString &raw : value.split(QLatin1Char(','))) {
                const QString name = raw.trimmed();
                if (name == QLatin1String("ChosenType")) {
                    spec.chosenType = true; // CONT-GRANTS-4: the server reads the source's chosen type at resolve
                } else if (!typeRegex.match(name).hasMatch() || name.startsWith(QLatin1String("Chosen")) ||
                           name.startsWith(QLatin1String("Imprint")) || name.startsWith(QLatin1String("Remembered"))) {
                    refuse(spec, QStringLiteral("types:") + name);
                } else if (isCardTypeOrSupertype(name)) {
                    spec.types.append(name);
                } else {
                    spec.subTypes.append(name);
                }
            }
        } else if (key == QLatin1String("RemoveCardTypes")) {
            if (isTrue(value)) {
                spec.removeCardTypes = true;
            } else {
                refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        } else if (key == QLatin1String("RemoveCreatureTypes") || key == QLatin1String("RemoveSubTypes")) {
            if (isTrue(value)) {
                (key == QLatin1String("RemoveSubTypes") ? spec.removeSubTypes : spec.removeCreatureTypes) = true;
            } else {
                refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        } else if (key == QLatin1String("RemoveAllAbilities")) {
            if (isTrue(value)) {
                spec.removeAllAbilities = true;
            } else {
                refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        } else if (key == QLatin1String("RemoveLandTypes") || key == QLatin1String("AddAllCreatureTypes")) {
            if (isTrue(value)) {
                (key == QLatin1String("RemoveLandTypes") ? spec.removeLandTypes : spec.addAllCreatureTypes) = true;
            } else {
                refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        } else if (key == QLatin1String("Colors")) {
            static const QStringList allColors = {QStringLiteral("White"), QStringLiteral("Blue"),
                                                  QStringLiteral("Black"), QStringLiteral("Red"),
                                                  QStringLiteral("Green")};
            for (const QString &raw : value.split(QLatin1Char(','))) {
                const QString name = raw.trimmed();
                if (name == QLatin1String("ChosenColor")) {
                    spec.chosenColor = true;
                } else if (name == QLatin1String("All")) {
                    // "becomes all colours": the five colours, added like the named ones (a colourless card becomes
                    // all five, and a coloured one only gains the rest).
                    for (const QString &color : allColors) {
                        if (!spec.colors.contains(color)) {
                            spec.colors.append(color);
                        }
                    }
                } else if (colorNames.contains(name)) {
                    spec.colors.append(name);
                } else {
                    refuse(spec, QStringLiteral("colors:") + name);
                }
            }
        } else if (key == QLatin1String("OverwriteColors")) {
            spec.overwriteColors = isTrue(value);
            if (!spec.overwriteColors && value != QLatin1String("False")) {
                refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        } else if (key == QLatin1String("Keywords")) {
            QStringList plain;
            for (const QString &raw : value.split(QLatin1Char('&'))) {
                const QString keyword = raw.trimmed();
                if (keyword.isEmpty()) {
                    continue;
                }
                // M5c: `Enchant:Creature` is the Aura's enchant restriction, not a keyword the keyword walk grants.
                AttachSpec::Enchant enchant;
                if (AttachSpec::parseEnchant(keyword, enchant)) {
                    if (!enchant.isSupported() || enchant.playerTarget) {
                        refuse(spec, QStringLiteral("keyword:") + keyword);
                    } else if (!spec.enchantKeywords.contains(keyword)) {
                        spec.enchantKeywords.append(keyword);
                    }
                    continue;
                }
                plain.append(keyword);
            }
            if (!plain.isEmpty()) {
                ScriptAbility grant;
                grant.kind = QStringLiteral("Mode");
                grant.api = QStringLiteral("Continuous");
                grant.params = {{QStringLiteral("Affected"), QStringLiteral("Card.Self")},
                                {QStringLiteral("AddKeyword"), plain.join(QLatin1Char('&'))}};
                // T6-KW-COMBAT-TEXT: the animation puts the keywords on a battlefield permanent, so the
                // parameterised keywords the keyword walk reads from the board (Bushido:1, Toxic:9, ...) are as
                // readable as on a permanent's own static line.
                const KeywordGrant parsed = KeywordGrant::parse(grant, {}, true, false, true);
                for (const QString &keyword : parsed.keywords) {
                    if (!spec.keywords.contains(keyword)) {
                        spec.keywords.append(keyword);
                    }
                }
                for (const QString &reason : parsed.unsupported) {
                    refuse(spec, reason);
                }
                for (const QString &reason : parsed.manualReasons) {
                    if (!spec.manualReasons.contains(reason)) {
                        spec.manualReasons.append(reason);
                    }
                }
                // Keywords that put counters on a card as it enters (CR 702.44a Sunburst and kin) are read from the
                // printed keywords only; a granted one would do nothing, so it stays manual.
                static const QStringList etbCounterKeywords{
                    QStringLiteral("sunburst"), QStringLiteral("bloodthirst"), QStringLiteral("ravenous"),
                    QStringLiteral("modular"),  QStringLiteral("graft"),       QStringLiteral("fabricate"),
                    QStringLiteral("riot"),     QStringLiteral("unleash"),     QStringLiteral("amplify"),
                    QStringLiteral("devour"),   QStringLiteral("mutate"),      QStringLiteral("reconfigure")};
                for (const QString &keyword : plain) {
                    if (etbCounterKeywords.contains(keyword.section(QLatin1Char(':'), 0, 0).trimmed().toLower())) {
                        refuse(spec, QStringLiteral("keyword:") + keyword);
                    }
                }
            }
        } else if (key == QLatin1String("RemoveThisAbility")) {
            // M5c: the ability that made this animation is removed while it stands (a Licid's aura animation).
            if (isTrue(value)) {
                spec.removeThisAbility = true;
            } else {
                refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        } else if (key == QLatin1String("RevertCost")) {
            // M5c: what may be paid to end the animation early. Read and kept on the buff; the payment is by hand.
            if (value.isEmpty()) {
                refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:") + key));
            } else {
                spec.revertCost = value;
            }
        } else if (key == QLatin1String("RemoveEnchantmentTypes")) {
            // M5c: the enchantment subtypes go (layer 4), like RemoveSubTypes: the added ones come after.
            if (isTrue(value)) {
                spec.removeEnchantmentTypes = true;
            } else {
                refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        } else if (key == QLatin1String("Zone") && isAnimateAll && (value == QLatin1String("Hand"))) {
            spec.zoneHand = true;
        } else if (key == QLatin1String("Zone") && isAnimateAll && value == QLatin1String("Battlefield")) {
            continue; // the default, spelled out
        } else if (key == QLatin1String("Duration")) {
            if (value == QLatin1String("Perpetual")) {
                spec.perpetual = true;
            } else if (value == QLatin1String("UntilEndOfTurn")) {
                spec.duration = EndOfTurn;
            } else if (value == QLatin1String("Permanent")) {
                spec.duration = Permanent;
            } else if (value == QLatin1String("UntilHostLeavesPlay")) {
                spec.duration = UntilHostLeavesPlay;
            } else if (value == QLatin1String("UntilYourNextTurn")) {
                spec.duration = UntilYourNextTurn;
            } else if (value == QLatin1String("UntilUntaps")) {
                spec.duration = UntilUntaps;
            } else if (value == QLatin1String("AsLongAsControl")) {
                spec.duration = AsLongAsControl;
            } else if (value == QLatin1String("AsLongAsInPlay")) {
                spec.duration = AsLongAsInPlay;
            } else if (value == QLatin1String("UntilTheEndOfYourNextTurn") ||
                       value == QLatin1String("UntilEndOfYourNextTurn")) {
                spec.duration = UntilEndOfYourNextTurn;
            } else if (value == QLatin1String("UntilYourNextUpkeep")) {
                spec.duration = UntilYourNextUpkeep;
            } else if (value == QLatin1String("UntilTheEndOfYourNextUpkeep")) {
                spec.duration = UntilEndOfYourNextUpkeep;
            } else if (value == QLatin1String("UntilAnimatedFaceup")) {
                spec.duration = UntilAnimatedFaceup;
            } else if (value == QLatin1String("UntilEndOfCombat")) {
                spec.duration = UntilEndOfCombat;
            } else {
                refuse(spec, QStringLiteral("duration:") + value);
            }
        } else if (key == QLatin1String("AtEOT")) {
            // The end-step duty left on the animated permanent, shared with Token/CopyPermanent/ChangeZone: the
            // actions Server_Game's EndStepDuty runs. Library, ... stay manual.
            spec.atEot = TokenEffect::endStepFromName(value);
            if (spec.atEot == TokenEffect::EndStep::None) {
                refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        } else if (key == QLatin1String("TgtZone")) {
            // L6c: the shared TgtZone$ reader and the server's target pick (target_spec.cpp). Animate may pick a
            // spell on the stack ("target spell or permanent becomes red") as well as a permanent.
            if (!targetZonesSupported(ability)) {
                refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        } else if (key == QLatin1String("Optional")) {
            // "You may have it become...": asked at resolve, and the answer is part of the plan.
            if (isTrue(value)) {
                spec.optional = true;
            } else {
                refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        } else if (key == QLatin1String("LeaveBattlefield")) {
            // "If it would leave the battlefield, exile it instead" is the buff's exileIfLeaves flag.
            if (value == QLatin1String("Exile")) {
                spec.exileIfLeaves = true;
            } else {
                refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        } else if (key == QLatin1String("RemoveKeywords")) {
            for (const QString &raw : value.split(QLatin1Char('&'))) {
                const QString name = raw.trimmed();
                if (name.isEmpty()) {
                    continue;
                }
                // The Aura's enchant restriction is not one of the walk's keywords: it is taken off the Aura's
                // effective enchant list (effectiveEnchantKeywords), so only an unreadable selector stays manual.
                AttachSpec::Enchant enchant;
                if (AttachSpec::parseEnchant(name, enchant)) {
                    if (!enchant.isSupported() || enchant.playerTarget) {
                        refuse(spec, QStringLiteral("keyword:") + name);
                    } else if (!spec.removeEnchantKeywords.contains(name)) {
                        spec.removeEnchantKeywords.append(name);
                    }
                    continue;
                }
                // Any keyword the walk carries can be taken away: the removal lists match it by name, and a bare
                // `Protection` / `Ward` matches every parameterised form (keywordRemovalMatches).
                spec.removeKeywords.append(name);
            }
        } else if (key == QLatin1String("CantHaveKeyword") && isAnimateAll) {
            // CANT-HAVE-KEYWORD on an Animate: the server takes removeKeywords off after every grant (static or end
            // of turn), so "lose X and can't have X" is exactly the removal as long as the same line names each
            // keyword in RemoveKeywords$ (checked after the walk). Anything else stays manual.
            for (const QString &raw : value.split(QLatin1Char('&'))) {
                const QString name = raw.trimmed();
                if (!name.isEmpty()) {
                    cantHave.append(name);
                    spec.cantHaveKeywords.append(name);
                }
            }
            if (cantHave.isEmpty()) {
                refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        } else if (key == QLatin1String("HiddenKeywords")) {
            // ANIM-SPEC-KEYS: hidden keyword text ("CARDNAME can't attack or block.") is a keyword the permanent
            // gains, only not shown. Normalise it like a Pump's `HIDDEN ...` line so the keyword walk reads it.
            for (const QString &raw : value.split(QLatin1Char('&'))) {
                const QString text = raw.trimmed();
                if (text.isEmpty()) {
                    continue;
                }
                QStringList why;
                const QStringList names = pumpKeywords(QStringLiteral("HIDDEN ") + text, &why);
                if (!why.isEmpty() || names.isEmpty()) {
                    refuse(spec, QStringLiteral("keyword:HIDDEN ") + text);
                    continue;
                }
                for (const QString &name : names) {
                    if (!spec.keywords.contains(name)) {
                        spec.keywords.append(name);
                    }
                }
            }
        } else if (key == QLatin1String("RemoveTypes")) {
            // ANIM-SPEC-KEYS: named types go (layer 4), the counterpart of Types$.
            for (const QString &raw : value.split(QRegularExpression(QStringLiteral("[&,]")))) {
                const QString name = raw.trimmed();
                if (name.isEmpty()) {
                    continue;
                }
                if (!typeRegex.match(name).hasMatch() || name.startsWith(QLatin1String("Chosen")) ||
                    name.startsWith(QLatin1String("Imprint")) || name.startsWith(QLatin1String("Remembered"))) {
                    refuse(spec, QStringLiteral("types:") + name);
                } else if (!spec.removeTypes.contains(name)) {
                    spec.removeTypes.append(name);
                }
            }
        } else {
            // Conditions, RemoveKeywords$, Planeswalker$, AtEOT$, Zone$, ...
            refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:") + key));
        }
    }

    for (const QString &name : cantHave) {
        if (!spec.removeKeywords.contains(name)) {
            refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:CantHaveKeyword")));
            break;
        }
    }

    // A keyword, activated-ability or static grant on the same line is one effect with the removal: the removal applies
    // first and the grant after it (grantedSurvives reads the buff as the same line), so all ride the buff; each
    // buff reader passes the buff's removeAllAbilities. Triggers granted by the same line would have to outlast the
    // removal through another reader, and a leaving replacement would contradict it: those stay manual.
    if (spec.removeAllAbilities && (!spec.triggers.isEmpty() || spec.exileIfLeaves || spec.exileIfDies)) {
        refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:RemoveAllAbilities+grants")));
    }

    // A bonus needs a base to add to: the animation sets both sides (a land has none of its own).
    if (spec.addsPtStatic && !(spec.hasPower && spec.hasToughness)) {
        refuse(spec, QStringLiteral("grants:staticAbilities"));
    }

    if (spec.zoneHand || spec.perpetual) {
        // ANIMATE-HAND-PERPETUAL: only "cards in hand perpetually gain a self cost reduction" is run; the buff holds
        // nothing else, and every granted line prices a spell (not a special action).
        bool plain = isAnimateAll && spec.zoneHand && spec.perpetual && !spec.statics.isEmpty() &&
                     spec.triggers.isEmpty() && spec.abilities.isEmpty() && spec.keywords.isEmpty() &&
                     spec.types.isEmpty() && spec.subTypes.isEmpty() && spec.colors.isEmpty() && !spec.hasPower &&
                     !spec.hasToughness && !spec.removeAllAbilities && !spec.exileIfLeaves && !spec.exileIfDies &&
                     spec.newName.isEmpty() && spec.atEot == TokenEffect::EndStep::None && !spec.addsPtStatic &&
                     !spec.remembersAffected && !spec.optional && !spec.hasTargets;
        for (const QString &name : spec.statics) {
            const ScriptAbility line = ScriptAbility::parse(svars.value(name));
            plain = plain && line.isValid() && CostModifier::isCostModifier(line) &&
                    CostModifier::parse(line, svars).applies == CostModifier::Applies::Spell;
        }
        // PERPETUAL-KEYWORD-LOSS (Double team): one card perpetually loses named keywords, and the line grants nothing.
        const bool keywordLoss =
            !isAnimateAll && spec.defineRemembered && !spec.zoneHand && spec.perpetual &&
            !spec.removeKeywords.isEmpty() && spec.triggers.isEmpty() && spec.abilities.isEmpty() &&
            spec.statics.isEmpty() && spec.keywords.isEmpty() && spec.types.isEmpty() && spec.subTypes.isEmpty() &&
            spec.colors.isEmpty() && !spec.hasPower && !spec.hasToughness && !spec.removeAllAbilities &&
            !spec.exileIfLeaves && !spec.exileIfDies && spec.newName.isEmpty() &&
            spec.atEot == TokenEffect::EndStep::None && !spec.addsPtStatic && !spec.remembersAffected &&
            !spec.optional && !spec.hasTargets && spec.cantHaveKeywords.isEmpty() && spec.enchantKeywords.isEmpty() &&
            spec.removeEnchantKeywords.isEmpty();
        if (!plain && !keywordLoss) {
            refuse(spec, spec.zoneHand ? attributedParamReason(ability.api, QStringLiteral("param:Zone"))
                                       : QStringLiteral("duration:Perpetual"));
        }
    }
    if (isAnimateAll && spec.staticsNameSvars) {
        refuse(spec, QStringLiteral("grants:staticAbilities.svars"));
    }
    if (isAnimateAll) {
        if (!hasValidCards) {
            refuse(spec, QStringLiteral("target:missing"));
        }
        if (hasDefined) {
            refuse(spec, QStringLiteral("target:unexpected"));
        }
        if (hasValidTgts) {
            // ANIMATE-ALL-PLAYER: the matching permanents of one targeted player (Jolrael, Mass Diminish,
            // Polymorphist's Jest). The handler scopes ValidCards$ to that player's battlefield and the shared target
            // prompt draws its one arrow. A card target, a mixed one, or a target count beyond one stays manual.
            const bool playerOnlyTarget =
                spec.targets.isSupported() && spec.targets.players != TargetSpec::None && !spec.targets.hasCards;
            const TargetCountBounds bounds = targetCountBounds(ability);
            const bool fixedSingleTarget =
                bounds.amounts.isEmpty() && bounds.min <= 1 && bounds.max == 1 && spec.targets.hasCards == false;
            if (!playerOnlyTarget || !fixedSingleTarget) {
                if (playerOnlyTarget || spec.targets.players != TargetSpec::None) {
                    refuse(spec, QStringLiteral("target:player"));
                }
                refuse(spec, QStringLiteral("target:unexpected"));
            } else {
                for (const QString &reason : targetCountReasons(ability, svars)) {
                    refuse(spec, reason);
                }
            }
        }
    } else {
        // The note goes from this chain's remembering onto the permanents of that same remembering.
        if (spec.imprintRemembered && (spec.defineRemembered || spec.noteRemembered)) {
            refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:ImprintCards")));
        }
        if (spec.noteRemembered && !spec.defineRemembered) {
            refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:RememberObjects")));
        }
        if (hasValidCards) {
            refuse(spec, attributedParamReason(ability.api, QStringLiteral("param:ValidCards")));
        }
        if (hasDefined && hasValidTgts && !definedTargeted) {
            // Two subjects for one animation. `Defined$ Targeted` is the exception: it names the very card
            // ValidTgts$ already chose (Asymmetry Sage's "target creature you control ... base power 3").
            refuse(spec, QStringLiteral("target:ambiguous"));
        } else if (!hasDefined && !hasValidTgts) {
            spec.defineSelf = true; // Forge defaults to the host card
        }
        if (spec.staticsNameSvars && !spec.defineSelf) {
            refuse(spec, QStringLiteral("grants:staticAbilities.svars"));
        }
        for (const QString &reason : targetCountReasons(ability, svars)) {
            refuse(spec, reason);
        }
        // "Their power becomes their mana value" is one number per target; only one is worked out.
        if (mayTakeSeveralTargets(ability) && ((spec.powerIsExpr && spec.powerExpr.usesTarget()) ||
                                               (spec.toughnessIsExpr && spec.toughnessExpr.usesTarget()))) {
            refuse(spec, QStringLiteral("targets:many"));
        }
    }
    return spec;
}

} // namespace rules
