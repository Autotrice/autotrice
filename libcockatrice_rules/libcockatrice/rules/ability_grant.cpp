// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "ability_grant.h"

#include "ability_facts.h"
#include "alt_cast_spec.h"
#include "cost.h"
#include "cost_modifier.h"
#include "cost_payment.h"
#include "effect_registry.h"
#include "keyword_grant.h"
#include "mana_ability.h"
#include "panharmonicon_static.h"
#include "play_permission_static.h"
#include "replacement_spec.h"
#include "script_support.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace rules
{

namespace
{

QStringList namesOf(const ScriptAbility &ability, const QString &key)
{
    // Forge writes both `A & B` and `A,B` (the latter for AddSVar$).
    static const QRegularExpression separator(QStringLiteral("[&,]"));
    QStringList names;
    for (const QString &raw : ability.param(key).split(separator)) {
        const QString name = raw.trimmed();
        if (!name.isEmpty()) {
            names.append(name);
        }
    }
    return names;
}

bool hasReplacementGrant(const ScriptAbility &line)
{
    // Forge writes both the singular (cardsfolder) and the plural (older scripts).
    return line.has(QStringLiteral("AddReplacementEffect")) || line.has(QStringLiteral("AddReplacementEffects"));
}

bool grantsMore(const ScriptAbility &line)
{
    return line.has(QStringLiteral("AddAbility")) || line.has(QStringLiteral("AddTrigger")) ||
           line.has(QStringLiteral("AddStaticAbility")) || hasReplacementGrant(line);
}

/// STATION-ADDSTATIC: the keys of a granted static whose readers expand the source's live statics (keyword walk,
/// P/T statics, land plays). Anything else (types, play permissions, control) is not expanded, so it stays manual.
bool readAsLiveStatic(const ScriptAbility &line)
{
    static const QSet<QString> read = {"Affected", "AffectedDefined", "AffectedZone", "AddKeyword", "AddPower",
                                       "AddToughness", "SetPower", "SetToughness", "Condition", "CheckSVar",
                                       "SVarCompare", "IsPresent", "PresentCompare", "PresentZone", "AdjustLandPlays",
                                       // UNTAP-GRANT: the untap step reads a granted UntapOtherPlayer line from
                                       // the walk (Server_Game::untapForOtherPlayerStatics).
                                       "ValidCard"};
    if (line.kind != QLatin1String("Mode") ||
        (line.api != QLatin1String("Continuous") && line.api != QLatin1String("UntapOtherPlayer"))) {
        return false;
    }
    for (const auto &param : line.params) {
        if (!isIgnoredParam(param.first) && !read.contains(param.first)) {
            return false;
        }
    }
    return true;
}

/// TOP-CARD-GATE: the one reader of `TopCardOfLibraryIs$` for AbilityGrant and GainedAbilities. Returns false when the
/// selector is unreadable (the caller refuses the line).
bool readTopCardGate(const ScriptAbility &ability, bool &hasTopCard, ValidSelector &topCard)
{
    if (!ability.has(QStringLiteral("TopCardOfLibraryIs"))) {
        return true;
    }
    hasTopCard = true;
    topCard = ValidSelector::parse(ability.param(QStringLiteral("TopCardOfLibraryIs")).trimmed());
    return topCard.unsupported.isEmpty();
}

} // namespace

bool isGrantedCombatMode(const QString &mode)
{
    static const QSet<QString> modes = {"MustAttack", "CantBlockBy", "CantBlock", "CantAttack", "CantAttackUnless",
                                        "CantBlockUnless", "MinMaxBlocker", "CanAttackDefender",
                                        "AssignCombatDamageAsUnblocked",
                                        // R6a: a granted AttackRestrict (Tomik: "no more than one creature can
                                        // attack this planeswalker") is read by the combat restriction holders.
                                        "AttackRestrict"};
    return modes.contains(mode);
}

AbilityGrant AbilityGrant::parse(const ScriptAbility &ability, const CardFace &grantorFace)
{
    AbilityGrant result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        !(grantsMore(ability) || ability.has(QStringLiteral("AddSVar")))) {
        return result;
    }
    if (ability.has(QStringLiteral("AffectedZone")) &&
        ability.param(QStringLiteral("AffectedZone")).trimmed() != QLatin1String("Battlefield")) {
        return result;
    }
    result.present = true;

    static const QSet<QString> allowed = {
        "Affected", "AffectedDefined", "AddAbility", "AddTrigger", "AddStaticAbility", "AddReplacementEffect",
        "AddReplacementEffects", "AddSVar", "AddKeyword", "AddPower", "AddToughness", "AddType", "AffectedZone",
        "EffectZone", "CheckSVar", "SVarCompare", "IsPresent", "PresentCompare", "PresentZone", "Condition", "Station",
        "SetPower", "SetToughness", "SetColor", "TopCardOfLibraryIs",
        // PHASES-GATE: `Phases$` on a Continuous line is read by StaticCondition (measured against the current phase).
        "Phases",
        // STATIC-CONDITIONS: the rest of the gate StaticCondition reads (whose zone, a second count, a second
        // presence).
        "PresentPlayer", "PresentDefined", "CheckSecondSVar", "SecondSVarCompare", "IsPresent2", "PresentCompare2",
        "PresentZone2", "PresentPlayer2",
        // J2d: layers 4 to 6 of the same line (the grant is applied after its own line's removal): their readers judge
        // these
        "RemoveAllAbilities", "RemoveCardTypes", "RemoveArtifactTypes", "RemoveCreatureTypes", "RemoveLandTypes",
        "RemoveType"}; // the Add* / Set* of other grants are judged by theirs
    for (const auto &param : ability.params) {
        // AG1: `Secondary$ True` on the outer line only says its text is printed elsewhere; `LockInText$ True` says
        // the same about a modal line's text (Mirrodin Besieged).
        if ((param.first == QLatin1String("Secondary") || param.first == QLatin1String("LockInText")) &&
            param.second.trimmed() == QLatin1String("True")) {
            continue;
        }
        if (!isIgnoredParam(param.first) && !allowed.contains(param.first) &&
            !(param.first == QLatin1String("SetName") && NameStatic::parse(ability).supported)) {
            result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:") + param.first));
        }
    }
    if (!readTopCardGate(ability, result.hasTopCard, result.topCard)) {
        result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:TopCardOfLibraryIs")));
    }
    result.condition = StaticCondition::parse(ability);
    if (result.condition.conditional) {
        result.unsupported.append(result.condition.reasons);
        if (result.condition.isSupported()) {
            result.unsupported.append(result.condition.unmeasurable(grantorFace.svars));
        }
    }
    if (!effectZonesWalked(ability)) {
        result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:EffectZone")));
    }
    const QString selector = continuousAffectedSelector(ability, result.unsupported);
    if (!selector.isEmpty()) {
        result.affected = ValidSelector::parse(selector);
        for (const QString &part : result.affected.unsupported) {
            result.unsupported.append(QStringLiteral("valid:") + part);
        }
    }

    // AddAbility$: each name is an SVar holding an `AB$` / `SP$`-style line; checked with its whole SubAbility$ chain.
    result.abilities = namesOf(ability, QStringLiteral("AddAbility"));
    // A name that is also the Execute$ of one of this line's AddTrigger$ lines is that granted trigger's body (a Forge
    // idiom for text-printed grants), judged with the trigger below; it is not an activated ability of its own.
    {
        QStringList bodies;
        for (const QString &triggerName : namesOf(ability, QStringLiteral("AddTrigger"))) {
            const ScriptAbility triggerLine = grantedAbilityLine(grantorFace, triggerName);
            if (triggerLine.isValid()) {
                bodies.append(triggerLine.param(QStringLiteral("Execute")).trimmed());
            }
        }
        QStringList kept;
        for (const QString &name : result.abilities) {
            if (!bodies.contains(name)) {
                kept.append(name);
            }
        }
        result.abilities = kept;
    }
    QStringList abilityReasons; // the AddAbility$ lines' own reasons, kept apart from the outer line's
    for (const QString &name : result.abilities) {
        const ScriptAbility line = grantedAbilityLine(grantorFace, name);
        bool bad = !line.isValid();
        QStringList inner;
        if (!bad) {
            // T5b-CONT-ADDABILITY: a granted mana ability is run by the mana path, so that reader judges it: the
            // generic chain check refuses forms only the mana path reads (and misses the ones it refuses).
            if (line.kind == QLatin1String("AB") && isManaAbility(grantorFace, line)) {
                inner = parseGrantedMana(grantorFace, line, name).unsupported;
            } else {
                inner = checkGrantedChain(grantorFace, line);
            }
            bad = !inner.isEmpty();
        }
        if (bad) {
            abilityReasons.append(QStringLiteral("static-param:Continuous.AddAbility") +
                                  (line.isValid() ? QStringLiteral(".") + line.api : QString()));
            // AG1: the reasons the granted line itself fails with, so coverage names the real blocker.
            for (const QString &why : inner) {
                abilityReasons.append(QStringLiteral("granted:") + why);
            }
        }
    }
    result.unsupported.append(abilityReasons);
    // AddTrigger$: each name is an SVar holding a `Mode$ ...` trigger line whose Execute$ is on the grantor's face.
    result.triggers = namesOf(ability, QStringLiteral("AddTrigger"));
    for (const QString &name : result.triggers) {
        // R6b: the same marker strip and `#<n>` form as the other grants read.
        const ScriptAbility line = grantedAbilityLine(grantorFace, name);
        const QStringList inner = line.isValid() ? checkTriggerLine(grantorFace, line) : QStringList();
        if (!line.isValid() || !inner.isEmpty()) {
            result.unsupported.append(QStringLiteral("static-param:Continuous.AddTrigger"));
            for (const QString &why : inner) {
                result.unsupported.append(QStringLiteral("granted:") + why);
            }
        }
    }
    // AddStaticAbility$: one pass only, a granted static may not itself grant abilities.
    result.statics = namesOf(ability, QStringLiteral("AddStaticAbility"));
    const bool hasStation = ability.has(QStringLiteral("Station"));
    result.stationStatics = !result.statics.isEmpty() && hasStation &&
                            ability.param(QStringLiteral("AffectedDefined")).trimmed() == QLatin1String("Self");
    // GRANT-STATIC: no Station$, and only a zone the server walks (a static granted from another zone is not
    // walked). The command zone is walked for vanguard, plane and commander statics.
    const QString grantorZone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    const bool grantorWalked = grantorZone == QLatin1String("Battlefield") || grantorZone == QLatin1String("Command");
    result.otherStatics = !result.statics.isEmpty() && !hasStation && grantorWalked;
    result.costStatics = result.otherStatics;
    result.combatStatics = result.otherStatics;
    // R6a: the categories with their own server reader. Each line has to be one of them; a mixed grant stays manual.
    result.playStatics = !result.statics.isEmpty() && !hasStation && grantorWalked;
    result.panharmoniconStatics =
        !result.statics.isEmpty() && !hasStation && grantorZone == QLatin1String("Battlefield");
    for (const QString &name : result.statics) {
        // J2c: a `Secondary$ True` marker on the granted line only says its text is printed elsewhere.
        const ScriptAbility line = grantedAbilityLine(grantorFace, name);
        result.costStatics = result.costStatics && line.isValid() && CostModifier::isCostModifier(line);
        // CantSacrifice: the sacrifice check reads a granted line for the receiver alone (as an Animate's buff line),
        // so only a `ValidCard$ Card.Self` line is taken: one naming other permanents would protect nothing.
        const bool grantedCantSacrifice =
            line.isValid() && line.kind == QLatin1String("Mode") && line.api == QLatin1String("CantSacrifice") &&
            line.param(QStringLiteral("ValidCard")).trimmed() == QLatin1String("Card.Self");
        result.combatStatics = result.combatStatics && line.isValid() && line.kind == QLatin1String("Mode") &&
                               (isGrantedCombatMode(line.api) || grantedCantSacrifice);
        const bool playLine = line.isValid() && line.kind == QLatin1String("Mode") &&
                              line.api == QLatin1String("Continuous") && line.has(QStringLiteral("MayPlay")) &&
                              PlayPermissionStatic::parse(line).isSupported();
        result.playStatics = result.playStatics && playLine;
        result.panharmoniconStatics =
            result.panharmoniconStatics && line.isValid() && PanharmoniconStatic::parse(line).isSupported();
        if (!line.isValid()) {
            result.unsupported.append(QStringLiteral("static-param:Continuous.AddStaticAbility"));
        } else if (grantsMore(line)) {
            result.unsupported.append(QStringLiteral("grant:nested"));
        } else {
            const QStringList inner = checkStaticLine(grantorFace, line);
            if (!inner.isEmpty()) {
                result.unsupported.append(QStringLiteral("static-param:Continuous.AddStaticAbility"));
                // AG1 for statics: the granted line's own reasons, so coverage names the real blocker (its reader's
                // family) instead of only the grant.
                for (const QString &why : inner) {
                    result.unsupported.append(QStringLiteral("granted:") + why);
                }
            }
        }
        result.stationStatics = result.stationStatics && line.isValid() && (readAsLiveStatic(line) || playLine);
        // Land plays are read from the source's own live statics only, so a granted one would be ignored.
        result.otherStatics = result.otherStatics && line.isValid() && readAsLiveStatic(line) &&
                              !line.has(QStringLiteral("AdjustLandPlays"));
    }
    // AddReplacementEffect$: each name is an `Event$ ...` line the replacement readers can apply.
    result.replacements = namesOf(ability, QStringLiteral("AddReplacementEffect")) +
                          namesOf(ability, QStringLiteral("AddReplacementEffects"));
    result.replacementStatics = !result.replacements.isEmpty() && !hasStation && grantorWalked;
    // TOP-CARD-GATE: only AddAbility$ / AddTrigger$ are gated by the server; granted statics and replacements are read
    // from the face's statics unconditionally, so the gate on such a line would be silently ignored.
    if (result.hasTopCard && (!result.statics.isEmpty() || !result.replacements.isEmpty())) {
        result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:TopCardOfLibraryIs")));
    }
    for (const QString &name : result.replacements) {
        const ScriptAbility line = ScriptAbility::parse(grantorFace.svars.value(name));
        const ReplacementSpec spec = ReplacementSpec::parse(grantorFace, line);
        const bool applied = line.isValid() && (spec.isApplied() || spec.bodySupported(grantorFace));
        result.replacementStatics = result.replacementStatics && applied;
        if (!applied) {
            result.unsupported.append(QStringLiteral("static-param:Continuous.AddReplacementEffect"));
            // AG1 for replacements: the replacement reader's own label, so coverage names its family.
            if (line.isValid()) {
                result.unsupported.append(QStringLiteral("granted:") + spec.reason());
            }
        }
    }
    // AG1: AddSVar$ never refuses on its own. A name the grantor face lacks, or one whose value is no ability or
    // trigger line, is an AI hint the server never reads.
    result.addSvars = namesOf(ability, QStringLiteral("AddSVar"));
    result.unsupported.removeDuplicates();
    for (const QString &name : result.abilities) {
        const ScriptAbility line = grantedAbilityLine(grantorFace, name);
        if (parseGrantedMana(grantorFace, line, name).unsupported.isEmpty()) {
            result.manaAbilities.append(name);
        } else if (grantedActivationRuns(grantorFace, line, true)) {
            result.activatedAbilities.append(name);
        }
    }
    const bool clean = result.present && result.unsupported.isEmpty();
    const bool everyAbility = result.manaAbilities.size() + result.activatedAbilities.size() == result.abilities.size();
    result.abilitiesRun = result.present && !result.abilities.isEmpty() && everyAbility && abilityReasons.isEmpty();
    result.hintOnly = clean && result.abilities.isEmpty() && result.triggers.isEmpty() && result.statics.isEmpty() &&
                      result.replacements.isEmpty() && !result.addSvars.isEmpty();
    result.stationStatics = result.stationStatics && clean;
    result.otherStatics = result.otherStatics && clean;
    result.costStatics = result.costStatics && clean;
    result.combatStatics = result.combatStatics && clean;
    result.playStatics = result.playStatics && clean;
    result.panharmoniconStatics = result.panharmoniconStatics && clean;
    result.replacementStatics = result.replacementStatics && clean;
    result.runs = clean &&
                  (result.statics.isEmpty() || result.stationStatics || result.otherStatics || result.costStatics ||
                   result.combatStatics || result.playStatics || result.panharmoniconStatics) &&
                  (result.replacements.isEmpty() || result.replacementStatics) && everyAbility && !result.hintOnly &&
                  !(result.abilities.isEmpty() && result.triggers.isEmpty() && result.statics.isEmpty() &&
                    result.replacements.isEmpty());
    result.manaOnly = result.present && !result.abilities.isEmpty() && result.triggers.isEmpty() &&
                      result.statics.isEmpty() && result.replacements.isEmpty() &&
                      result.manaAbilities.size() == result.abilities.size();
    result.triggerOnly = result.present && !result.triggers.isEmpty() && result.abilities.isEmpty() &&
                         result.statics.isEmpty() && result.replacements.isEmpty();
    result.activatedOnly = result.present && !result.abilities.isEmpty() && result.triggers.isEmpty() &&
                           result.statics.isEmpty() && result.replacements.isEmpty() &&
                           result.activatedAbilities.size() == result.abilities.size();
    return result;
}

ScriptAbility grantedAbilityLine(const CardFace &grantor, const QString &svar)
{
    ScriptAbility line;
    if (svar.startsWith(QLatin1Char('#'))) {
        bool ok = false;
        const int index = svar.mid(1).toInt(&ok);
        if (ok && index >= 0 && index < grantor.abilities.size()) {
            line = grantor.abilities[index];
        }
    } else {
        line = ScriptAbility::parse(grantor.svars.value(svar));
    }
    const auto marker = [](const QPair<QString, QString> &param) {
        return param.first == QLatin1String("Secondary") && param.second.trimmed() == QLatin1String("True");
    };
    line.params.erase(std::remove_if(line.params.begin(), line.params.end(), marker), line.params.end());
    return line;
}

bool grantedActivationRuns(const CardFace &grantor, const ScriptAbility &line, bool allowLoyalty)
{
    if (!line.isValid() || line.kind != QLatin1String("AB") || isManaAbility(grantor, line) ||
        line.has(QStringLiteral("ActivationZone")) || line.has(QStringLiteral("Activator"))) {
        return false;
    }
    if (line.has(QStringLiteral("Planeswalker")) &&
        line.param(QStringLiteral("Planeswalker")).trimmed() != QLatin1String("True")) {
        return false;
    }
    if (isLoyaltyAbility(line)) {
        // A loyalty ability: only with a cost of exactly one loyalty part (nothing else to pay).
        // LOYALTY-X: `SubCounter<X/LOYALTY>` (Kasmina's -X) too, with no mana X: CostPayer takes the announced X.
        if (!allowLoyalty) {
            return false;
        }
        const Cost loyalty = Cost::parse(line.param(QStringLiteral("Cost")));
        const bool loyaltyX = loyalty.hasLoyaltyX() && loyalty.mana.xCount() == 0;
        if ((!loyalty.loyaltyDelta().has_value() && !loyaltyX) || !loyalty.mana.isEmpty() || loyalty.tap ||
            loyalty.untap || loyalty.parts.size() != 1 || !loyalty.unknownTokens.isEmpty()) {
            return false;
        }
    }
    const ActivationRestriction restriction = ActivationRestriction::parse(line);
    const StaticCondition gate = StaticCondition::parseParams(line);
    if (gate.conditional && (!gate.isSupported() || !gate.unmeasurable(grantor.svars).isEmpty())) {
        return false;
    }
    // D2: `PlayerTurn$` / `OpponentTurn$` are part of the activation gate, which the grant is offered under
    // (activationGateHolds), so a gate that parses and measures answers them. Every other reason stays a refusal.
    for (const QString &reason : restriction.reasons) {
        const bool turnGate =
            reason.endsWith(QLatin1String(".PlayerTurn")) || reason.endsWith(QLatin1String(".OpponentTurn"));
        // ONCE-PER-GAME: a `GameActivationLimit$ 1` is counted on the receiving permanent by the activate path.
        if (reason.endsWith(QLatin1String(".GameActivationLimit")) && restriction.oncePerGame) {
            continue;
        }
        if (!turnGate || !gate.conditional) {
            return false;
        }
    }
    // D2: a whole-number `ActivationLimit$ N` is counted on the receiving permanent per grant (server_abilities.cpp).
    return grantedCostPayable(line.param(QStringLiteral("Cost")));
}

bool GainedAbilities::AbilityFilter::accepts(const ScriptAbility &line, const CardFace &face) const
{
    const bool isMana = isManaAbility(face, line);
    const bool isLoyalty = isLoyaltyAbility(line);
    if (mana && *mana != isMana) {
        return false;
    }
    if (loyalty && *loyalty != isLoyalty) {
        return false;
    }
    return true;
}

bool GainedAbilities::ownsKey(const QString &key)
{
    static const QSet<QString> owned = {"Affected",
                                        "AffectedDefined",
                                        "EffectZone",
                                        "GainsAbilitiesOf",
                                        "GainsAbilitiesOfDefined",
                                        "GainsAbilitiesOfZones",
                                        "GainsTriggerAbsOf",
                                        "GainsValidAbilities",
                                        "TopCardOfLibraryIs",
                                        "GainsAbilitiesLimitPerTurn",
                                        "ManaConversion"};
    return owned.contains(key) || StaticCondition::isGateKey(key);
}

GainedAbilities GainedAbilities::parse(const ScriptAbility &ability, const CardFace &face)
{
    GainedAbilities result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        (!ability.has(QStringLiteral("GainsAbilitiesOf")) && !ability.has(QStringLiteral("GainsAbilitiesOfDefined")) &&
         !ability.has(QStringLiteral("GainsTriggerAbsOf")))) {
        return result;
    }
    result.present = true;
    // Records a key this parse did not read and why; unsupported stays the aggregate supported() reads.
    const auto refuse = [&result](const QString &key, const QStringList &why) {
        result.unreadKeys.insert(key, why);
        for (const QString &reason : why) {
            if (!result.unsupported.contains(reason)) {
                result.unsupported.append(reason);
            }
        }
    };
    // Everything else on such a line (a per-turn limit, loyalty-only, spend-any-colour, triggers, P/T) is not read.
    static const QSet<QString> allowed = {"Affected",
                                          "AffectedDefined",
                                          "EffectZone",
                                          "GainsAbilitiesOf",
                                          "GainsAbilitiesOfDefined",
                                          "GainsAbilitiesOfZones",
                                          "GainsTriggerAbsOf",
                                          "GainsValidAbilities",
                                          "TopCardOfLibraryIs",
                                          "GainsAbilitiesLimitPerTurn",
                                          "ManaConversion"};
    for (const auto &param : ability.params) {
        if (!isIgnoredParam(param.first) && !allowed.contains(param.first) &&
            !StaticCondition::isGateKey(param.first, ability)) {
            refuse(param.first, {attributedParamReason(ability.api, QStringLiteral("param:") + param.first)});
        }
    }
    result.condition = StaticCondition::parse(ability);
    if (result.condition.conditional) {
        QStringList why = result.condition.reasons;
        if (result.condition.isSupported()) {
            why.append(result.condition.unmeasurable(face.svars));
        }
        if (!why.isEmpty()) {
            for (const auto &param : ability.params) {
                if (StaticCondition::isGateKey(param.first, ability)) {
                    refuse(param.first, why); // every gate key of the line reads the same condition
                }
            }
        }
    }
    // TOP-CARD-GATE: "as long as the top card of your library is ..." is matched against the controller's live top
    // card, like KeywordGrant and PtStatic.
    if (!readTopCardGate(ability, result.hasTopCard, result.topCard)) {
        refuse(QStringLiteral("TopCardOfLibraryIs"),
               {attributedParamReason(ability.api, QStringLiteral("param:TopCardOfLibraryIs"))});
    }
    // EffectZone$ is where the line is hosted; the walk reads it from any zone it hosts statics in.
    if (!effectZonesWalked(ability)) {
        refuse(QStringLiteral("EffectZone"), {attributedParamReason(ability.api, QStringLiteral("param:EffectZone"))});
    }
    QStringList affectedWhy;
    result.affected = ValidSelector::parse(continuousAffectedSelector(ability, affectedWhy));
    if (!affectedWhy.isEmpty()) {
        if (ability.has(QStringLiteral("AffectedDefined"))) {
            refuse(QStringLiteral("AffectedDefined"), affectedWhy);
        } else {
            result.unsupported.append(affectedWhy); // Affected$ is judged by continuous.cpp's own selector check
        }
    }
    // GainsValidAbilities$: Forge's `Activated[.Loyalty|.!Loyalty|.ManaAbility|.!ManaAbility]`. The offer path keeps
    // exactly these; a category or predicate it doesn't know keeps the line manual.
    if (ability.has(QStringLiteral("GainsValidAbilities"))) {
        const QString text = ability.param(QStringLiteral("GainsValidAbilities")).trimmed();
        const QStringList words = text.split(QLatin1Char('.'));
        bool read = words.value(0) == QLatin1String("Activated");
        for (int i = 1; read && i < words.size(); ++i) {
            const QString &word = words[i];
            if (word == QLatin1String("Loyalty")) {
                result.filter.loyalty = true;
            } else if (word == QLatin1String("!Loyalty")) {
                result.filter.loyalty = false;
            } else if (word == QLatin1String("ManaAbility")) {
                result.filter.mana = true;
            } else if (word == QLatin1String("!ManaAbility")) {
                result.filter.mana = false;
            } else {
                read = false;
            }
        }
        if (!read) {
            refuse(QStringLiteral("GainsValidAbilities"),
                   {attributedParamReason(ability.api, QStringLiteral("param:GainsValidAbilities"))});
        }
    }
    // GainsAbilitiesLimitPerTurn$ N: each gained ability may be activated N times each turn. The activate path
    // counts it on the receiving permanent (server_abilities.cpp), like ActivationLimit$ on the gained line.
    if (ability.has(QStringLiteral("GainsAbilitiesLimitPerTurn"))) {
        bool ok = false;
        const int limit = ability.param(QStringLiteral("GainsAbilitiesLimitPerTurn")).trimmed().toInt(&ok);
        if (ok && limit > 0) {
            result.limitPerTurn = limit;
        } else {
            refuse(QStringLiteral("GainsAbilitiesLimitPerTurn"),
                   {attributedParamReason(ability.api, QStringLiteral("param:GainsAbilitiesLimitPerTurn"))});
        }
    }
    // `ManaConversion$ AnyType->AnyColor`: "you may spend mana as though it were mana of any color to activate
    // those abilities". The server merges it into the payment of an ability this static gave (boardSpendConversion).
    if (ability.has(QStringLiteral("ManaConversion"))) {
        const QString text = ability.param(QStringLiteral("ManaConversion")).trimmed();
        if (ManaConversion::parse(text)) {
            result.manaConversion = text;
        } else {
            refuse(QStringLiteral("ManaConversion"),
                   {attributedParamReason(ability.api, QStringLiteral("param:ManaConversion"))});
        }
    }
    const bool hasFrom = ability.has(QStringLiteral("GainsAbilitiesOf"));
    const bool hasDefined = ability.has(QStringLiteral("GainsAbilitiesOfDefined"));
    result.hasFrom = hasFrom || hasDefined;
    // A library is read from its top card only, so `GainsAbilitiesOfZones$ Library` is accepted when the selector
    // names `TopLibrary` (set below): the zone itself is then the link, not a missing one.
    bool libraryTop = false;
    if (hasFrom && hasDefined) {
        refuse(QStringLiteral("GainsAbilitiesOfDefined"),
               {attributedParamReason(ability.api, QStringLiteral("param:GainsAbilitiesOfDefined"))});
    } else if (hasDefined) {
        const QString defined = ability.param(QStringLiteral("GainsAbilitiesOfDefined")).trimmed();
        if (defined == QLatin1String("Self")) {
            result.fromDefined = FromDefined::Self;
        } else if (defined == QLatin1String("ChosenCard")) {
            result.fromDefined = FromDefined::ChosenCard;
        } else {
            refuse(QStringLiteral("GainsAbilitiesOfDefined"),
                   {attributedParamReason(ability.api, QStringLiteral("param:GainsAbilitiesOfDefined"))});
        }
    } else if (hasFrom) {
        const QString from = ability.param(QStringLiteral("GainsAbilitiesOf")).trimmed();
        result.from = ValidSelector::parse(from);
        libraryTop = ability.param(QStringLiteral("GainsAbilitiesOfZones"), QStringLiteral("Battlefield")).trimmed() ==
                         QLatin1String("Library") &&
                     from.contains(QLatin1String("TopLibrary"));
        QStringList why;
        for (const QString &part : result.from.unsupported) {
            why.append(QStringLiteral("valid:") + part);
        }
        // The links between the source and a card (exiled with it, imprinted, remembered, the top of a library) are
        // not recorded for these statics. Chosen* properties are: factsOf reads the source's chosen cards and state.
        // MYR-WELDER: `Card.IsImprinted+ExiledWithSource` is the one link readFrom can answer, from the source's
        // imprint record for a card sitting in exile.
        const bool imprintLink = from == QLatin1String("Card.IsImprinted+ExiledWithSource");
        // EXILED-WITH: a card in exile answers `ExiledWithSource` from the server's exile record, which is made
        // when the source's own script reads ExiledWith. Only the Exile zone holds those cards.
        const bool exileZones = ability.param(QStringLiteral("GainsAbilitiesOfZones"), QStringLiteral("Battlefield"))
                                    .split(QLatin1Char(','))
                                    .contains(QLatin1String("Exile"));
        for (const char *link : {"ExiledWith", "Imprinted", "Remembered", "TopLibrary"}) {
            if (libraryTop && QLatin1String(link) == QLatin1String("TopLibrary")) {
                continue; // the top card of a library is read from the Library zone
            }
            if (QLatin1String(link) == QLatin1String("ExiledWith") && exileZones) {
                continue;
            }
            if (!imprintLink && from.contains(QLatin1String(link))) {
                why.append(QStringLiteral("valid:") + from);
                break;
            }
        }
        why.removeDuplicates();
        if (!why.isEmpty()) {
            refuse(QStringLiteral("GainsAbilitiesOf"), why);
        }
    }
    // GainsTriggerAbsOf$: the same card set, for its triggered abilities. It is its own selector (a line may gain
    // activated abilities of one card and triggered abilities of another) and is judged like GainsAbilitiesOf$.
    if (ability.has(QStringLiteral("GainsTriggerAbsOf"))) {
        const QString text = ability.param(QStringLiteral("GainsTriggerAbsOf")).trimmed();
        result.hasTriggersFrom = true;
        result.triggersFrom = ValidSelector::parse(text);
        QStringList why;
        for (const QString &part : result.triggersFrom.unsupported) {
            why.append(QStringLiteral("valid:") + part);
        }
        // EXILED-WITH: a card in exile answers ExiledWithSource from the server's exile record, which is made when
        // the source's own script reads ExiledWith (the same read GainsAbilitiesOf allows for the Exile zone).
        const bool exileZones = ability.param(QStringLiteral("GainsAbilitiesOfZones"), QStringLiteral("Battlefield"))
                                    .split(QLatin1Char(','))
                                    .contains(QLatin1String("Exile"));
        for (const char *link : {"ExiledWith", "Imprinted", "Remembered", "TopLibrary"}) {
            if (QLatin1String(link) == QLatin1String("ExiledWith") && exileZones) {
                continue;
            }
            if (text.contains(QLatin1String(link))) {
                why.append(QStringLiteral("valid:") + text);
                break;
            }
        }
        why.removeDuplicates();
        if (!why.isEmpty()) {
            refuse(QStringLiteral("GainsTriggerAbsOf"), why);
        }
    }
    static const QSet<QString> readable = {"Battlefield", "Graveyard", "Exile"};
    QStringList zoneWhy;
    for (const QString &raw : ability.param(QStringLiteral("GainsAbilitiesOfZones"), QStringLiteral("Battlefield"))
                                  .split(QLatin1Char(','))) {
        const QString zone = raw.trimmed();
        if (readable.contains(zone) || (libraryTop && zone == QLatin1String("Library"))) {
            result.zones.append(zone);
        } else {
            zoneWhy.append(QStringLiteral("zone:") + zone);
        }
    }
    if (!zoneWhy.isEmpty()) {
        refuse(QStringLiteral("GainsAbilitiesOfZones"), zoneWhy);
    }
    result.zones.removeDuplicates();
    result.unsupported.removeDuplicates();
    return result;
}

int grantedActivationLimit(int lineLimit, int grantLimit)
{
    if (lineLimit > 0 && grantLimit > 0) {
        return qMin(lineLimit, grantLimit); // both cap it: the tighter one holds
    }
    return qMax(lineLimit, grantLimit); // the positive one, or 0 for no limit
}

bool grantedCostPayable(const QString &costText)
{
    // GRANTED-COST: `Q` and `SubCounter<N/TYPE>` are paid on the receiver by the activation.
    Cost cost = Cost::parse(costText).withoutGrantPaid();
    // An `X` in the cost is announced by the activator and charged through Cost::withX, so it is payable
    // whatever it stands for; the rest of the cost decides.
    const auto payable = [](const Cost &c) { return c.isSupported() || c.withX(0).isSupported(); };
    if (payable(cost)) {
        return true;
    }
    QList<CostPart> rest;
    int picks = 0;
    for (const CostPart &part : cost.parts) {
        // UNATTACH-COST: the granting card comes off the permanent; the activation path pays it, asking nobody.
        if (part.kind == QLatin1String("Unattach") &&
            part.amountText.trimmed().startsWith(QLatin1String("OriginalHost"))) {
            ++picks;
            continue;
        }
        // A `;` in a pick selector is Forge's "or" (`Sac<1/Creature.Other;Artifact>`): each kind must be readable.
        const QStringList alternatives = part.selector.split(QLatin1Char(';'), Qt::SkipEmptyParts);
        if (alternatives.size() > 1) {
            bool everyKind = true;
            for (const QString &alternative : alternatives) {
                CostPart one = part;
                one.selector = alternative.trimmed();
                AltCostPick pick;
                QStringList why;
                everyKind = everyKind && AltCostPick::fromAbilityCostPart(one, pick, why) && why.isEmpty();
            }
            if (everyKind) {
                ++picks;
            } else {
                rest.append(part);
            }
            continue;
        }
        AltCostPick pick;
        QStringList why;
        if (AltCostPick::fromAbilityCostPart(part, pick, why) && why.isEmpty()) {
            ++picks;
        } else {
            rest.append(part);
        }
    }
    cost.parts = rest;
    return picks == 1 && payable(cost);
}

} // namespace rules
