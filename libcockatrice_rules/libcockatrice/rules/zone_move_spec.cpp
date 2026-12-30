// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "zone_move_spec.h"

#include "player_spec.h"
#include "script_support.h"

#include <QSet>

namespace rules
{

bool ZoneMoveSpec::zoneFromName(const QString &name, Zone &out)
{
    struct Entry
    {
        const char *name;
        Zone zone;
    };
    static const Entry table[] = {
        {"Battlefield", Zone::Battlefield},
        {"Hand", Zone::Hand},
        {"Graveyard", Zone::Graveyard},
        {"Library", Zone::Library},
        {"Exile", Zone::Exile},
        {"Stack", Zone::Stack},
        {"Command", Zone::Command},
        {"Ante", Zone::Ante},
        {"Sideboard", Zone::Sideboard},
        {"Any", Zone::Any},
        {"All", Zone::Any},
    };
    for (const Entry &e : table) {
        if (name == QLatin1String(e.name)) {
            out = e.zone;
            return true;
        }
    }
    return false;
}

QString ZoneMoveSpec::serverZoneName(const QString &forgeZone)
{
    Zone zone;
    if (!zoneFromName(forgeZone.trimmed(), zone)) {
        return {};
    }
    // The zone names of the protocol (ZoneNames): the rules library has no dependency on the utility library, so
    // they are spelled here once instead of in each effect's if-chain.
    switch (zone) {
        case Zone::Battlefield:
            return QStringLiteral("table");
        case Zone::Hand:
            return QStringLiteral("hand");
        case Zone::Graveyard:
            return QStringLiteral("grave");
        case Zone::Library:
            return QStringLiteral("deck");
        case Zone::Exile:
            return QStringLiteral("rfg");
        case Zone::Stack:
            return QStringLiteral("stack");
        case Zone::Command:
            return QStringLiteral("command");
        case Zone::Sideboard:
            return QStringLiteral("sb");
        case Zone::Ante:
        case Zone::Any: // `Any` / `All`: no single server zone
            return {};
    }
    return {};
}

bool ZoneMoveSpec::serverZoneNames(const QString &forgeZones, QStringList &out)
{
    QStringList names;
    for (const QString &part : forgeZones.split(QLatin1Char(','))) {
        const QString name = serverZoneName(part);
        if (name.isEmpty()) {
            return false;
        }
        if (!names.contains(name)) {
            names.append(name);
        }
    }
    out = names;
    return !out.isEmpty();
}

/// True when the SVar @p name is exactly "if this would leave the battlefield, exile it instead".
static bool isExileInsteadOfLeaving(const QString &name, const QMap<QString, QString> &svars)
{
    // The line's params without its description; empty when the line is not of the wanted kind and api.
    auto paramsOf = [&](const QString &svar, const char *kind, const char *api) {
        const ScriptAbility line = ScriptAbility::parse(svars.value(svar));
        QMap<QString, QString> params;
        if (line.isValid() && line.kind == QLatin1String(kind) && line.api == QLatin1String(api)) {
            for (const auto &[key, value] : line.params) {
                if (key != QLatin1String(kind) && key != QLatin1String("Description")) {
                    params.insert(key, value.trimmed());
                }
            }
        }
        return params;
    };
    QMap<QString, QString> replacement = paramsOf(name, "Event", "Moved");
    const QString body = replacement.take(QStringLiteral("ReplaceWith"));
    if (replacement.value(QStringLiteral("ActiveZones")) == QLatin1String("Battlefield")) {
        replacement.remove(QStringLiteral("ActiveZones"));
    }
    const QMap<QString, QString> wantedReplacement = {{QStringLiteral("Origin"), QStringLiteral("Battlefield")},
                                                      {QStringLiteral("ExcludeDestination"), QStringLiteral("Exile")},
                                                      {QStringLiteral("ValidCard"), QStringLiteral("Card.Self")}};
    const QMap<QString, QString> wantedBody = {{QStringLiteral("Origin"), QStringLiteral("Battlefield")},
                                               {QStringLiteral("Destination"), QStringLiteral("Exile")},
                                               {QStringLiteral("Defined"), QStringLiteral("ReplacedCard")}};
    return replacement == wantedReplacement && paramsOf(body, "DB", "ChangeZone") == wantedBody;
}

AnimateSpec ZoneMoveSpec::animateOfStaticEffect(const QString &svarName,
                                                const QMap<QString, QString> &svars,
                                                QStringList &reasons,
                                                bool *creaturesOnly)
{
    const QString bad = QStringLiteral("param:ChangeZone.StaticEffect");
    const ScriptAbility line = svars.contains(svarName) ? ScriptAbility::parse(svars.value(svarName)) : ScriptAbility();
    const QString affected = line.param(QStringLiteral("Affected")).trimmed();
    const bool creatures = affected == QLatin1String("Creature.IsRemembered");
    if (creaturesOnly) {
        *creaturesOnly = creatures;
    }
    if (!line.isValid() || line.kind != QLatin1String("Mode") || line.api != QLatin1String("Continuous") ||
        (!creatures && affected != QLatin1String("Card.IsRemembered"))) {
        reasons.append(bad);
        return {};
    }
    ScriptAbility animate;
    animate.kind = QStringLiteral("DB");
    animate.api = QStringLiteral("Animate");
    animate.params.append({QStringLiteral("Defined"), QStringLiteral("Self")});
    animate.params.append({QStringLiteral("Duration"), QStringLiteral("Permanent")});
    bool exileIfLeaves = false;
    auto list = [](QString v) { return v.replace(QLatin1String(" & "), QLatin1String(",")); };
    for (const auto &[key, rawValue] : line.params) {
        const QString value = rawValue.trimmed();
        if (key == QLatin1String("Mode") || key == QLatin1String("Affected") || key == QLatin1String("Description")) {
            continue;
        }
        if (key == QLatin1String("AddType")) {
            animate.params.append({QStringLiteral("Types"), list(value)});
        } else if (key == QLatin1String("AddColor")) {
            animate.params.append({QStringLiteral("Colors"), list(value)});
        } else if (key == QLatin1String("SetColor")) {
            animate.params.append({QStringLiteral("Colors"), list(value)});
            animate.params.append({QStringLiteral("OverwriteColors"), QStringLiteral("True")});
        } else if (key == QLatin1String("SetPower")) {
            animate.params.append({QStringLiteral("Power"), value});
        } else if (key == QLatin1String("SetToughness")) {
            animate.params.append({QStringLiteral("Toughness"), value});
        } else if (key == QLatin1String("AddKeyword")) {
            animate.params.append({QStringLiteral("Keywords"), value});
        } else if (key == QLatin1String("AddAbility")) {
            animate.params.append({QStringLiteral("Abilities"), list(value)});
        } else if (key == QLatin1String("AddTrigger")) {
            animate.params.append({QStringLiteral("Triggers"), list(value)});
        } else if (key == QLatin1String("AddReplacementEffect") && isExileInsteadOfLeaving(value, svars)) {
            exileIfLeaves = true;
        } else if (key == QLatin1String("RemoveCardTypes") || key == QLatin1String("RemoveSubTypes") ||
                   key == QLatin1String("RemoveCreatureTypes") || key == QLatin1String("RemoveAllAbilities")) {
            animate.params.append({key, value});
        } else {
            reasons.append(bad); // static abilities, other replacements, RemoveAllAbilities, names...: stay manual
            return {};
        }
    }
    AnimateSpec spec = AnimateSpec::parse(animate, svars);
    spec.exileIfLeaves = exileIfLeaves;
    if (!spec.isSupported() || spec.chosenType || spec.powerIsExpr || spec.toughnessIsExpr ||
        spec.hasPower != spec.hasToughness) {
        reasons.append(bad);
        return {};
    }
    return spec;
}

ZoneMoveSpec ZoneMoveSpec::parse(const ScriptAbility &ability)
{
    ZoneMoveSpec spec;
    QSet<QString> seen;
    auto refuse = [&](const QString &reason) {
        if (!seen.contains(reason)) {
            seen.insert(reason);
            spec.unsupported.append(reason);
        }
    };

    if (ability.api == QLatin1String("ChangeZoneAll")) {
        spec.all = true;
    } else if (ability.api != QLatin1String("ChangeZone")) {
        refuse(QStringLiteral("api:") + ability.api);
        return spec;
    }

    // Parameters that only affect targeting prompts, text or bookkeeping, not where cards go.
    static const QSet<QString> harmless = {
        QStringLiteral("Cost"),
        QStringLiteral("SubAbility"),
        QStringLiteral("ValidTgts"),
        QStringLiteral("TgtPrompt"),
        QStringLiteral("TargetMin"),
        QStringLiteral("TargetMax"),
        QStringLiteral("TargetsForEachPlayer"),
        QStringLiteral("Mandatory"),
        QStringLiteral("AnyNumber"),   // judged by the support check; the pick handler reads it
        QStringLiteral("MinTotalCMC"), // CollectEvidence: the graveyard pick handler reads the least total
        // Set constraints on the graveyard pick, read by that handler (checkChangeZoneFromGraveyard admits them).
        QStringLiteral("DifferentCMC"),
        QStringLiteral("WithTotalPower"),
        QStringLiteral("WithTotalCardTypes"),
        QStringLiteral("ChangeTypeDesc"),
        QStringLiteral(
            "AbilityCount"), // t8-757: names the ChangeType$ test's SVar; the ChangeZoneAll support check judges it
        QStringLiteral("Announce"), // the announced cost count is read from the paid X (dropCostAnnounceReasons)
        QStringLiteral("IsCurse"),
        QStringLiteral("ActivationZone"),           // checked where the ability is activated
        QStringLiteral("AdditionalActivationZone"), // t8-779: read beside ActivationZone by the activation command
        QStringLiteral("SelectPrompt"),
        QStringLiteral("TgtZone"),            // checked against Origin by the support check
        QStringLiteral("ConditionCheckSVar"), // H4a: the resolver gate measures it before the move
        QStringLiteral("ConditionSVarCompare"),
        QStringLiteral("OrOtherConditionSVarCompare"),
        QStringLiteral("ActivationZone"), // where an activated ability may be activated; read by the activation command
        // T5A-REVEAL-VISIBILITY: the visibility parameters say who is shown the moved cards, never which cards
        // move. The support side judges their values (checkVisibilityParams); a library search's handler reads
        // Reveal / NoReveal / NoLooking itself.
        QStringLiteral("Reveal"),
        QStringLiteral("NoReveal"),
        QStringLiteral("AlreadyRevealed"),
        QStringLiteral("NoLooking"),
    };

    // An activated ability's activation gate: the support check accepts only the readable ones, and the server enforces
    // them when the ability is activated, so the move itself ignores them.
    auto activationGate = [&](const QString &key) {
        static const QSet<QString> gates = {QStringLiteral("PlayerTurn"),     QStringLiteral("OpponentTurn"),
                                            QStringLiteral("IsPresent"),      QStringLiteral("PresentZone"),
                                            QStringLiteral("PresentCompare"), QStringLiteral("CheckSVar"),
                                            QStringLiteral("SVarCompare")};
        return ability.kind == QLatin1String("AB") && gates.contains(key);
    };

    auto isTrue = [&](const QString &key, const QString &value, bool &out) {
        if (value == QLatin1String("True")) {
            out = true;
        } else if (value != QLatin1String("False")) {
            refuse(QStringLiteral("zone-param:") + key);
        }
    };

    for (const auto &[key, rawValue] : ability.params) {
        const QString value = rawValue.trimmed();
        if (isIgnoredParam(key) || harmless.contains(key) || activationGate(key)) {
            continue;
        }
        if (key == QLatin1String("Origin")) {
            for (const QString &part : value.split(QLatin1Char(','))) {
                Zone z;
                if (zoneFromName(part.trimmed(), z)) {
                    spec.origins.append(z);
                } else {
                    refuse(QStringLiteral("zone-zone:") + part.trimmed());
                }
            }
        } else if (key == QLatin1String("OriginAlternative") && !spec.all) {
            static const QSet<QString> searchable = {QStringLiteral("Graveyard"), QStringLiteral("Hand"),
                                                     QStringLiteral("Sideboard")};
            for (const QString &part : value.split(QLatin1Char(','))) {
                if (searchable.contains(part.trimmed())) {
                    spec.originAlternatives.append(part.trimmed());
                } else {
                    refuse(QStringLiteral("zone-param:OriginAlternative"));
                }
            }
        } else if (key == QLatin1String("Destination")) {
            if (zoneFromName(value, spec.destination) && spec.destination != Zone::Any) {
                spec.hasDestination = true;
            } else {
                refuse(QStringLiteral("zone-zone:") + value);
            }
        } else if (key == QLatin1String("RememberChanged")) {
            isTrue(key, value, spec.rememberChanged);
        } else if (key == QLatin1String("RememberSearcher")) {
            // T6: a search's RememberSearcher$ keeps the found cards for the later links, as RememberChanged$ does.
            isTrue(key, value, spec.rememberChanged);
        } else if (key == QLatin1String("ForgetChanged")) {
            isTrue(key, value, spec.forgetChanged); // the moved cards are dropped from the remembered set
        } else if (key == QLatin1String("ChooseFromDefined") && !spec.all && !value.isEmpty()) {
            spec.chooseFromDefined = value; // the cards to pick among, named by a Defined$ value
        } else if (key == QLatin1String("ForgetOtherRemembered")) {
            isTrue(key, value, spec.forgetOtherRemembered);
        } else if (key == QLatin1String("ForgetOtherTargets") && !spec.all) {
            isTrue(key, value, spec.forgetOtherRemembered); // the targeted move's name for the same flag
        } else if (key == QLatin1String("RememberTargets") && !spec.all) {
            isTrue(key, value, spec.rememberTargets);
        } else if (key == QLatin1String("RememberLKI")) {
            isTrue(key, value, spec.rememberLki);
        } else if (key == QLatin1String("Tapped")) {
            isTrue(key, value, spec.tapped);
        } else if (key == QLatin1String("Shuffle")) {
            // ZONE-MOVE-OPTIONS: every variant reads it (ChangeZoneAll shuffles after the batch too).
            isTrue(key, value, spec.shuffle);
        } else if (key == QLatin1String("ShuffleNonMandatory")) {
            isTrue(key, value, spec.shuffleNonMandatory);
        } else if (key == QLatin1String("DifferentNames") && !spec.all) {
            isTrue(key, value, spec.differentNames);
        } else if (key == QLatin1String("Exactly") && !spec.all) {
            isTrue(key, value, spec.exactly);
        } else if (key == QLatin1String("SameNameAsEach") && !spec.all) {
            spec.sameNameAsEach = value;
        } else if (key == QLatin1String("ShareLandType") && !spec.all) {
            isTrue(key, value, spec.shareLandType);
        } else if (key == QLatin1String("DifferentPower") && !spec.all) {
            isTrue(key, value, spec.differentPowers);
        } else if (key == QLatin1String("NoShuffle")) {
            // Only a library search has anything to not shuffle (checked below, with its origin).
            isTrue(key, value, spec.noShuffle);
        } else if (key == QLatin1String("Attacking")) {
            isTrue(key, value, spec.attacking);
        } else if (key == QLatin1String("Blocking") && !spec.all) {
            // The attacker the entered creature blocks; the ChangeZone shape reader judges which values it reads.
            spec.blocking = value;
        } else if (key == QLatin1String("GainControl")) {
            // ZONE-MOVE-OPTIONS: the value names who controls the moved card; it is carried here and judged by
            // gainControlReasons() in each shape's reader.
            if (value == QLatin1String("True") || value == QLatin1String("You")) {
                spec.gainControl = true;
                spec.gainControlWho = value;
            } else if (value != QLatin1String("False") && !value.isEmpty()) {
                spec.gainControlWho = value;
            } else if (value.isEmpty()) {
                refuse(QStringLiteral("zone-param:GainControl"));
            }
        } else if (key == QLatin1String("AttachedTo") && !spec.all && !value.isEmpty()) {
            spec.attachedTo = value;
        } else if (key == QLatin1String("AttachAfter") && !spec.all) {
            // The host is chosen after the found card is picked (library_search_handler); an empty value names nothing.
            if (value.isEmpty()) {
                refuse(QStringLiteral("param:ChangeZone.AttachAfter"));
            } else {
                spec.attachAfter = value;
            }
        } else if (key == QLatin1String("AttachedToPlayer") && !spec.all && !value.isEmpty()) {
            spec.attachedToPlayer = value;
        } else if (key == QLatin1String("Transformed") && !spec.all) {
            isTrue(key, value, spec.transformed);
        } else if (key == QLatin1String("FaceDown") && !spec.all) {
            isTrue(key, value, spec.faceDown); // FACEDOWN
        } else if (key == QLatin1String("FaceDownPower") && !spec.all) {
            bool ok = false;
            const int n = value.toInt(&ok);
            if (ok) {
                spec.faceDownPower = n;
                spec.hasFaceDownPower = true;
            } else {
                refuse(QStringLiteral("expr:ChangeZone.FaceDownPower"));
            }
        } else if (key == QLatin1String("FaceDownToughness") && !spec.all) {
            bool ok = false;
            const int n = value.toInt(&ok);
            if (ok) {
                spec.faceDownToughness = n;
                spec.hasFaceDownToughness = true;
            } else {
                refuse(QStringLiteral("expr:ChangeZone.FaceDownToughness"));
            }
        } else if (key == QLatin1String("FaceDownSetType") && !spec.all) {
            for (const QString &part : value.split(QLatin1Char('&'))) {
                spec.faceDownSetType.append(part.trimmed());
            }
            // A face-down permanent is a creature unless the list makes it a land instead (Yedora: `Land & Forest`).
            if (!spec.faceDownSetType.contains(QStringLiteral("Creature")) &&
                !spec.faceDownSetType.contains(QStringLiteral("Land"))) {
                refuse(QStringLiteral("param:ChangeZone.FaceDownSetType"));
            }
        } else if (key == QLatin1String("ExileFaceDown")) {
            // ZONE-MOVE-OPTIONS: the cards go to exile face down, for every variant that can exile (ChangeZone,
            // ChangeZoneAll, Dig). Only a move into exile reads it (checked below).
            isTrue(key, value, spec.exileFaceDown);
        } else if (key == QLatin1String("Foretold") || key == QLatin1String("ForetoldCost")) {
            // The card exiled becomes foretold. Only the hand pick to face-down exile reads it (zone_handler removes
            // this reason there); every other move keeps it unsupported.
            isTrue(key, value, key == QLatin1String("Foretold") ? spec.foretold : spec.foretoldCost);
            if (value == QLatin1String("True")) {
                refuse(QStringLiteral("zone-param:") + key);
            }
        } else if (key == QLatin1String("StaticEffect")) {
            spec.staticEffect = value; // CHANGEZONE-STATIC (ChangeZone and ChangeZoneAll)
        } else if (key == QLatin1String("StaticEffectCheckSVar") && !spec.all) {
            spec.staticEffectCheck = value;
        } else if (key == QLatin1String("StaticEffectSVarCompare") && !spec.all) {
            if (!ConditionCompare::parse(value, spec.staticEffectCompare) ||
                !spec.staticEffectCompare.operandSVar.isEmpty()) {
                refuse(QStringLiteral("param:ChangeZone.StaticEffectSVarCompare"));
            }
        } else if (key == QLatin1String("Imprint")) {
            isTrue(key, value, spec.imprint); // CHOSEN-STATE: the moved cards are imprinted on the source
        } else if (key == QLatin1String("Unimprint") && !spec.all) {
            // The cards imprinted before this move are dropped from the source (Duplicant, Distant Memories).
            isTrue(key, value, spec.unimprint);
        } else if (key == QLatin1String("ImprintLast") && !spec.all) {
            isTrue(key, value, spec.imprintLast); // ChangeZone: only the last moved card is imprinted (needs Imprint$)
        } else if (key == QLatin1String("Duration") && value == QLatin1String("UntilHostLeavesPlay")) {
            spec.untilHostLeaves =
                true; // CHANGEZONE-DURATION: the exiled card returns when the source leaves the battlefield
        } else if (key == QLatin1String("ReturnAbility") && !spec.all) {
            spec.returnAbility = value.trimmed(); // t8-777: the support check reads the shape and the chain
        } else if (key == QLatin1String("ReturnValid") && !spec.all) {
            spec.returnValid = value.trimmed();
        } else if (key == QLatin1String("Haunting") && !spec.all) {
            isTrue(key, value, spec.haunting); // KW-HAUNT: exile the defined card haunting the targets
        } else if (key == QLatin1String("LeaveBattlefield")) {
            // CHANGEZONE-LEAVE: "if it would leave the battlefield, exile it instead" on an entering card.
            if (value == QLatin1String("Exile") && !spec.all) {
                spec.leaveExile = true;
            } else {
                refuse(QStringLiteral("param:%1.LeaveBattlefield").arg(ability.api));
            }
        } else if (key == QLatin1String("AtEOT")) {
            // The end-step duty on the moved permanents, shared with Token/Animate/Pump: only actions the duty
            // runner knows.
            spec.atEot = TokenEffect::endStepFromName(value);
            if (spec.atEot == TokenEffect::EndStep::None) {
                refuse(QStringLiteral("param:%1.AtEOT").arg(ability.api));
            }
        } else if (key == QLatin1String("TargetsWithDefinedController") && !spec.all) {
            spec.targetsController = value;
        } else if (key == QLatin1String("MaxTotalTargetCMC") && !spec.all && !value.trimmed().isEmpty()) {
            spec.maxTotalTargetCmc = value.trimmed();
        } else if (key == QLatin1String("MaxTotalTargetPower") && !spec.all && !value.trimmed().isEmpty()) {
            spec.maxTotalTargetPower = value.trimmed();
        } else if (key == QLatin1String("TargetsWithDifferentCMC") && !spec.all) {
            isTrue(key, value, spec.targetsWithDifferentCmc);
        } else if (key == QLatin1String("TargetsWithSameCreatureType") && !spec.all) {
            isTrue(key, value, spec.targetsWithSameCreatureType);
        } else if (key == QLatin1String("TargetsWithDifferentNames") && !spec.all) {
            isTrue(key, value, spec.targetsWithDifferentNames);
        } else if (key == QLatin1String("WithCountersType")) {
            // ZONE-MOVE-OPTIONS: every variant reads the counters the moved cards land with (ChangeZoneAll too).
            spec.withCountersType = value.toUpper();
        } else if (key == QLatin1String("WithCountersAmount")) {
            bool ok = false;
            const int n = value.toInt(&ok);
            if (ok && n >= 1) {
                spec.withCountersAmount = n;
            } else if (!ok && !value.trimmed().isEmpty()) {
                // W13-COUNTERS-EXPR: `X` / `Count$...`; the server works it out when the move is planned (the support
                // check only lets a computable one through).
                spec.withCountersAmountExpr = value.trimmed();
            } else {
                refuse(QStringLiteral("expr:ChangeZone.WithCountersAmount"));
            }
        } else if (key == QLatin1String("AlternativeDecider") && !spec.all) {
            spec.alternativeDecider =
                value.trimmed() == QLatin1String("ThisTargetedOwner") ? QStringLiteral("TargetedOwner") : value;
        } else if (key == QLatin1String("DestinationAlternative") && !spec.all) {
            Zone zone;
            if (!ZoneMoveSpec::zoneFromName(value, zone)) {
                refuse(QStringLiteral("zone-param:DestinationAlternative"));
            } else {
                spec.alternativeDestination = zone;
                if (value == QLatin1String("Library") || value == QLatin1String("Graveyard")) {
                    spec.hasAlternative = true;
                    spec.alternativeGraveyard = value == QLatin1String("Graveyard");
                }
            }
        } else if (key == QLatin1String("DestAltSVar") && !spec.all) {
            // T8-131: `[MANDATORY] <count expression>`; the expression picks the alternative destination.
            QString text = value.trimmed();
            if (text.startsWith(QLatin1String("MANDATORY "))) {
                spec.destAltSVarMandatory = true;
                text = text.mid(10).trimmed();
            }
            if (text.isEmpty()) {
                refuse(QStringLiteral("param:ChangeZone.DestAltSVar"));
            } else {
                spec.destAltSVar = text;
            }
        } else if (key == QLatin1String("DestAltSVarCompare") && !spec.all) {
            ConditionCompare compare;
            if (!ConditionCompare::parse(value, compare) || !compare.operandSVar.isEmpty()) {
                refuse(QStringLiteral("expr:ChangeZone.DestAltSVarCompare"));
            } else {
                spec.destAltSVarCompare = compare;
            }
        } else if (key == QLatin1String("LibraryPositionAlternative") && !spec.all) {
            bool ok = false;
            spec.libraryPositionAlternative = value.toInt(&ok);
            if (!ok || spec.libraryPositionAlternative < -1) {
                refuse(QStringLiteral("expr:ChangeZone.LibraryPositionAlternative"));
            }
        } else if (key == QLatin1String("ThisDefinedAndTgts") && !spec.all &&
                   (value == QLatin1String("Self") || value == QLatin1String("ParentTarget"))) {
            spec.sourceMovesToo = true;      // the shape is checked below, once everything is read
            spec.sourceMovesTooForm = value; // Self: the ability's source; ParentTarget: the parent link's target
        } else if (key == QLatin1String("AtRandom") && !spec.all) {
            isTrue(key, value, spec.atRandom);
        } else if (key == QLatin1String("Hidden")) {
            isTrue(key, value, spec.hidden);
        } else if (key == QLatin1String("ChangeType")) {
            spec.changeType = value;
        } else if (key == QLatin1String("Chooser") && !spec.all) {
            spec.chooser = value;
        } else if (key == QLatin1String("Defined")) {
            spec.defined = value;
        } else if (key == QLatin1String("ChangeNum")) {
            bool ok = false;
            const int n = value.toInt(&ok);
            if (ok && n >= 0) {
                spec.changeNum = n;
                spec.hasChangeNum = true;
            } else {
                refuse(QStringLiteral("expr:ChangeZone.ChangeNum"));
            }
        } else if (key == QLatin1String("Reorder")) {
            isTrue(key, value, spec.reorder);
        } else if (key == QLatin1String("LibraryPosition")) {
            bool ok = false;
            const int n = value.toInt(&ok);
            if (ok && n >= -1) {
                spec.libraryPosition = n;
                spec.hasLibraryPosition = true;
            } else if (!ok && !value.isEmpty()) {
                // CHANGEZONE-V8: `X` / `Count$...`; the server works it out when the move is planned (the support
                // check only lets a computable one through).
                spec.libraryPositionExpr = value;
                spec.hasLibraryPosition = true;
            } else {
                refuse(QStringLiteral("expr:ChangeZone.LibraryPosition"));
            }
        } else {
            refuse(QStringLiteral("zone-param:") + key);
        }
    }
    // T8-308-S3: a pick out of the caster's sideboard that only reveals and remembers the cards (`Exactly$ True`, no
    // Destination$): a later link moves one of them. Only that shape may leave the destination out.
    const bool sideboardRevealPick = spec.exactly && !spec.all && spec.origins.size() == 1 &&
                                     spec.origins.first() == Zone::Sideboard && spec.rememberChanged;
    if (spec.exactly && !sideboardRevealPick) {
        refuse(QStringLiteral("zone-param:Exactly"));
    }
    if (!spec.hasDestination && !sideboardRevealPick) {
        refuse(QStringLiteral("zone-zone:"));
    }
    // Only a library search reads NoShuffle; any other origin leaves it as an unsupported parameter. DifferentNames
    // is read by a library search and by the untargeted graveyard pick (planChosen), so it is kept for both.
    const bool fromLibrary = spec.origins.size() == 1 && spec.origins.first() == Zone::Library;
    if (spec.noShuffle && !fromLibrary) {
        refuse(QStringLiteral("zone-param:NoShuffle"));
    }
    for (const auto &[key, set] : {std::pair{QStringLiteral("SameNameAsEach"), !spec.sameNameAsEach.isEmpty()},
                                   std::pair{QStringLiteral("ShareLandType"), spec.shareLandType},
                                   std::pair{QStringLiteral("DifferentPower"), spec.differentPowers}}) {
        if (set && !fromLibrary) {
            refuse(QStringLiteral("zone-param:") + key);
        }
    }
    if (spec.sourceMovesToo) {
        // Read only for a plain targeted move of an ability's source. `TargetMin$ 0` is allowed: the resolver runs
        // the link for the source alone when no target was chosen (namesItselfBesideTargets in
        // server_card_effects.cpp). Two cards put into a library without a shuffle would need an order.
        static const QSet<QString> plain = {
            QStringLiteral("Origin"),         QStringLiteral("Destination"),        QStringLiteral("LibraryPosition"),
            QStringLiteral("Shuffle"),        QStringLiteral("ThisDefinedAndTgts"), QStringLiteral("Tapped"),
            QStringLiteral("RememberChanged")};
        auto atLeast = [&](const QString &key, int least) {
            bool ok = false;
            const int n = ability.param(key).trimmed().toInt(&ok);
            return !ability.has(key) || (ok && n >= least);
        };
        bool supported = ability.kind != QLatin1String("SP") && ability.has(QStringLiteral("ValidTgts")) &&
                         atLeast(QStringLiteral("TargetMin"), 0) && atLeast(QStringLiteral("TargetMax"), 1) &&
                         spec.origins.size() == 1 &&
                         (spec.origins.first() == Zone::Battlefield || spec.origins.first() == Zone::Graveyard) &&
                         (spec.destination != Zone::Library || spec.shuffle);
        for (const auto &[key, rawValue] : ability.params) {
            supported = supported &&
                        (isIgnoredParam(key) || harmless.contains(key) || activationGate(key) || plain.contains(key));
        }
        if (!supported) {
            refuse(QStringLiteral("zone-param:ThisDefinedAndTgts"));
        }
    }
    if (!spec.withCountersType.isEmpty() && !ability.has(QStringLiteral("WithCountersAmount")) &&
        spec.withCountersAmountExpr.isEmpty()) {
        spec.withCountersAmount = 1; // Forge's default amount
    }
    // Q6c: a decider is optional (without one the player making the move chooses), but it needs a destination to
    // choose between.
    if (!spec.alternativeDecider.isEmpty() && !spec.hasAlternative) {
        refuse(QStringLiteral("zone-param:AlternativeDecider"));
    }
    // T8-131: the SVar choice needs a second destination. A second destination nobody chooses between stays
    // manual (only the Library/Graveyard forms above are read without a DestAltSVar).
    if (!spec.destAltSVar.isEmpty()) {
        if (!spec.alternativeDestination || *spec.alternativeDestination == spec.destination) {
            refuse(QStringLiteral("param:ChangeZone.DestAltSVar"));
        }
        if (!ability.has(QStringLiteral("DestAltSVarCompare"))) {
            spec.destAltSVarCompare.op = ConditionCompare::NE; // Forge's default: "not zero"
            spec.destAltSVarCompare.value = 0;
        }
    } else if (spec.alternativeDestination && !spec.hasAlternative) {
        refuse(QStringLiteral("zone-param:DestinationAlternative"));
    }
    if (ability.has(QStringLiteral("DestAltSVarCompare")) && spec.destAltSVar.isEmpty()) {
        refuse(QStringLiteral("param:ChangeZone.DestAltSVarCompare"));
    }
    if (spec.hasFaceDownPower != spec.hasFaceDownToughness) { // FACEDOWN: given together or not at all
        refuse(QStringLiteral("param:ChangeZone.FaceDownPower"));
    }
    if (!spec.faceDownSetType.isEmpty() && !spec.faceDown) {
        refuse(QStringLiteral("param:ChangeZone.FaceDownSetType"));
    }
    if (spec.exileFaceDown && spec.destination != Zone::Exile) {
        // only an exile can be face down
        refuse(QStringLiteral("param:%1.ExileFaceDown").arg(ability.api));
    }
    return spec;
}

/// GainControl: true when @p spec names exactly one player (the server's named-taker path takes one).
static bool namesOnePlayer(const PlayerSpec &spec)
{
    using K = PlayerSpec::Kind;
    switch (spec.kind) {
        case K::Unsupported:
        case K::Each:
        case K::Opponents:
        case K::RememberedPlayers:
        case K::TargetedAndYou:
        case K::ChosenAndYou:
        case K::TriggeredCardOpponent:
        case K::NonTriggeredCardController:
        case K::NonTriggeredCardOwner:
        case K::TriggeredTargets:
        case K::TriggeredOpponentVotedSame:
        case K::TriggeredOpponentVotedDiff:
        case K::OppNonTriggeredTarget:
        case K::IsRemembered:
        case K::IsCorrupted:
        case K::AtMaxSpeed:
        case K::NotAtMaxSpeed:
        case K::ControlsCreature:
        case K::ControlsPermanent:
        case K::MostOfType:
        case K::MostCardsInHand:
        case K::HandCount:
        case K::LostLifeThisTurn:
        case K::CardsInHandAtTurnStart:
        case K::LifeEquals:
        case K::HighestLife:
        case K::OpponentOf:
        case K::Combined:
            return false;
        default:
            return true;
    }
}

QStringList
gainControlReasons(const ScriptAbility &ability, const QString &destination, const QString &api, GainControlForms forms)
{
    if (!ability.has(QStringLiteral("GainControl"))) {
        return {};
    }
    const QString who = ability.param(QStringLiteral("GainControl")).trimmed();
    const PlayerSpec player = PlayerSpec::parse(who);
    bool ok = destination == QLatin1String("Battlefield") && !who.isEmpty() && who != QLatin1String("False");
    switch (forms) {
        case GainControlForms::TrueOnly:
            ok = ok && who == QLatin1String("True");
            break;
        case GainControlForms::Caster:
            ok = ok && (who == QLatin1String("True") || who == QLatin1String("You"));
            break;
        case GainControlForms::Triggered:
            ok = ok && (who == QLatin1String("True") || who == QLatin1String("You") ||
                        who == QLatin1String("ParentTarget") || player.usesTriggered());
            break;
        case GainControlForms::NamedTaker:
            ok = ok && (who == QLatin1String("True") || who == QLatin1String("You") ||
                        who == QLatin1String("ParentTarget") || player.usesTriggered() || namesOnePlayer(player) ||
                        // t8-684: the player a delayed trigger carries beside the card it returns (Plague Reaver).
                        who == QLatin1String("DelayTriggerRemembered"));
            break;
    }
    return ok ? QStringList() : QStringList{QStringLiteral("param:%1.GainControl").arg(api)};
}

QStringList checkVisibilityParams(const ScriptAbility &ability)
{
    QStringList reasons;
    auto refuse = [&](const QString &key) { reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key)); };
    const QString reveal = ability.param(QStringLiteral("Reveal")).trimmed();
    // Reveal$ True shows the moved cards, False keeps them private. The resolvers read no other value (`All` is
    // treated as absent), so it stays manual.
    if (ability.has(QStringLiteral("Reveal")) && reveal != QLatin1String("True") && reveal != QLatin1String("False")) {
        refuse(QStringLiteral("Reveal"));
    }
    // NoReveal$ True keeps them private; it contradicts Reveal$ True.
    if (ability.has(QStringLiteral("NoReveal")) &&
        (ability.param(QStringLiteral("NoReveal")).trimmed() != QLatin1String("True") ||
         reveal == QLatin1String("True"))) {
        refuse(QStringLiteral("NoReveal"));
    }
    // AlreadyRevealed$ True says an earlier link showed them, NoLooking$ True that the mover already knows them:
    // both only suppress a display the server does not do again.
    for (const char *key : {"AlreadyRevealed", "NoLooking"}) {
        if (ability.has(QLatin1String(key)) && ability.param(QLatin1String(key)).trimmed() != QLatin1String("True")) {
            refuse(QLatin1String(key));
        }
    }
    return reasons;
}

} // namespace rules
