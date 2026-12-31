// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "token_effect.h"

#include "cost.h"
#include "count_expr.h"
#include "defined_spec.h"
#include "repeat_each.h"
#include "rules_primitives.h"
#include "script_support.h"
#include "static_condition.h"
#include "target_spec.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace rules
{

namespace
{
/// Same limit as the client's text fields (MAX_TEXT_LENGTH in libcockatrice_utility).
constexpr int kMaxAnnotation = 0xfff;

/// `DB$ DestroyAll | ValidCards$ Creature.!IsRemembered`: "destroy all other creatures"; `DB$ PutCounterAll |
/// ValidCards$ Wizard.!IsRemembered+token`: "each other Wizard token". The new tokens don't exist while the chain is
/// planned, so the sweep never includes them.
bool sparesTokens(const ScriptAbility &link)
{
    if ((link.api != QLatin1String("DestroyAll") && link.api != QLatin1String("PutCounterAll")) ||
        link.has(QStringLiteral("ValidTgts"))) {
        return false;
    }
    for (const auto &[key, value] : link.params) {
        if (key == QLatin1String("ValidCards")) {
            for (const QString &part : value.split(QLatin1Char(','))) {
                if (!part.contains(QLatin1String("!IsRemembered")) ||
                    QString(part).remove(QLatin1String("!IsRemembered")).contains(QLatin1String("Remembered"))) {
                    return false;
                }
            }
        } else if (!isIgnoredParam(key) && value.contains(QLatin1String("Remembered"))) {
            return false;
        }
    }
    return true;
}

/// `DB$ Pump | Defined$ Remembered` or `DB$ PumpAll | ValidCards$ Creature.IsRemembered`: the new tokens gain power,
/// toughness or keywords. Params that need the token at planning time (AtEOT, KWChoice, Double) stay manual.
bool pumpsTokens(const ScriptAbility &link)
{
    const bool pump = link.api == QLatin1String("Pump") &&
                      link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered");
    const QString valid = link.param(QStringLiteral("ValidCards")).trimmed();
    const bool pumpAll = link.api == QLatin1String("PumpAll") && (valid == QLatin1String("Creature.IsRemembered") ||
                                                                  valid == QLatin1String("Card.IsRemembered"));
    if (!pump && !pumpAll) {
        return false;
    }
    static const QSet<QString> allowed = {"Defined",
                                          "ValidCards",
                                          "NumAtt",
                                          "NumDef",
                                          "KW",
                                          "Duration",
                                          "Condition",
                                          "ConditionCheckSVar",
                                          "ConditionSVarCompare",
                                          "SubAbility"};
    for (const auto &[key, value] : link.params) {
        if (isIgnoredParam(key)) {
            continue;
        }
        if (!allowed.contains(key) || value.trimmed() == QLatin1String("Double")) {
            return false;
        }
    }
    return true;
}

/// True when @p link names the tokens an earlier Token link of this chain made, as `Remembered` or `Imprinted`.
bool readsTokenMemory(const ScriptAbility &link)
{
    for (const auto &[key, value] : link.params) {
        if (!isIgnoredParam(key) &&
            (value.contains(QLatin1String("Remembered")) || value.contains(QLatin1String("Imprinted")))) {
            return true;
        }
    }
    return false;
}

/// Link APIs the resolve can plan against the real tokens: it pauses after the Token link, runs it, and plans these
/// on the battlefield the tokens are on. Each reads `Defined$ Remembered` / `Imprinted` through the shared Defined
/// resolver (or repeats over them), so with the tokens there it runs like any other link. Anything else stays manual.
bool readsTokensAfterPause(const ScriptAbility &link)
{
    static const QSet<QString> apis = {"AlterAttribute",
                                       "Animate",
                                       "Attach",
                                       "ChangeZone",
                                       "ChangeZoneAll",
                                       "ChooseCard",
                                       "CopyPermanent",
                                       "DelayedTrigger",
                                       "Destroy",
                                       "DestroyAll",
                                       "Dig",
                                       "Discard",
                                       "Effect",
                                       "Exile",
                                       "Fight",
                                       "GainControl",
                                       "Goad",
                                       "ImmediateTrigger",
                                       "Mill",
                                       "Pump",
                                       "PumpAll",
                                       "PutCounter",
                                       "PutCounterAll",
                                       "RepeatEach",
                                       "Sacrifice",
                                       "Suspect",
                                       "Tap",
                                       "TapAll",
                                       "Untap",
                                       "UntapAll",
                                       "Zone"};
    return apis.contains(link.api);
}

} // namespace

TokenEffect::EndStepCondition TokenEffect::endStepConditionFromSVar(const QString &name,
                                                                    const QMap<QString, QString> *svars)
{
    if (!svars || !svars->contains(name)) {
        return EndStepCondition::Unsupported;
    }
    const QString text = svars->value(name).trimmed();
    if (text == QLatin1String("Count$Blessing.0.1")) {
        return EndStepCondition::NoCitysBlessing;
    }
    if (text == QLatin1String("Count$Compare X EQ0.1.0") &&
        svars->value(QStringLiteral("X")).trimmed() == QLatin1String("Count$Valid Card.Self+IsRingbearer")) {
        return EndStepCondition::SourceNotRingBearer;
    }
    return EndStepCondition::Unsupported;
}

TokenEffect::EndStep TokenEffect::endStepFromName(const QString &name)
{
    const QString v = name.trimmed();
    if (v == QLatin1String("Exile")) {
        return EndStep::Exile;
    }
    if (v == QLatin1String("Sacrifice") || v == QLatin1String("SacrificeCtrl")) {
        return EndStep::Sacrifice;
    }
    if (v == QLatin1String("Destroy")) {
        return EndStep::Destroy;
    }
    if (v == QLatin1String("ExileCombat")) {
        return EndStep::ExileCombat;
    }
    if (v == QLatin1String("SacrificeCombat")) {
        return EndStep::SacrificeCombat;
    }
    if (v == QLatin1String("YourSacrifice")) {
        return EndStep::YourSacrifice;
    }
    if (v == QLatin1String("YourExile")) {
        return EndStep::YourExile;
    }
    if (v == QLatin1String("YourSacrificeUpkeep")) {
        return EndStep::YourSacrificeUpkeep;
    }
    if (v == QLatin1String("YourExileUpkeep")) {
        return EndStep::YourExileUpkeep;
    }
    if (v == QLatin1String("Hand")) {
        return EndStep::ReturnToHand;
    }
    if (v == QLatin1String("SacrificeUpkeep")) {
        return EndStep::SacrificeUpkeep;
    }
    return EndStep::None; // Library, ...: no end-step duty runs them
}

bool tokenParamReadsTarget(const QString &text, const QMap<QString, QString> *svars)
{
    const QString value = text.trimmed();
    if (value.isEmpty()) {
        return false;
    }
    static const QMap<QString, QString> none;
    const CountExpr expr = CountExpr::parseAmount(value, svars ? *svars : none);
    if (expr.isSupported() && expr.usesTarget()) {
        return true;
    }
    // A selector inside the count names the target too (`Valid Creature.ControlledBy TargetedPlayer`,
    // `Valid Creature.TargetedPlayerCtrl`, `ValidGraveyard Card.OwnedBy TargetedPlayer`), but CountExpr keeps it
    // as selector text rather than a target node. A bare SVar name is looked up once.
    const QString var = svars ? svars->value(value) : QString();
    return (var.isEmpty() ? value : var).contains(QLatin1String("Targeted"));
}

bool tokenSharesParam(const QString &key)
{
    // The generic reader's keys: checkParams handles them for every API, so the Token reader must not refuse them
    // first (a gate or timing it can't read is its reason, named param:Token.<key>, not token-param:<key>).
    return isIgnoredParam(key) || StaticCondition::isGateKey(key) || key == QLatin1String("Cost") ||
           key == QLatin1String("SubAbility") || key == QLatin1String("Optional") ||
           key == QLatin1String("OptionalDecider") || key == QLatin1String("ConditionCheckSVar") ||
           key == QLatin1String("ConditionSVarCompare") || key == QLatin1String("ActivationZone") ||
           key == QLatin1String("Activator") || key == QLatin1String("ActivationGameTypes") ||
           key == QLatin1String("PlayerTurn") || key == QLatin1String("OpponentTurn") ||
           key == QLatin1String("ValidTgts") || key == QLatin1String("TargetMin") ||
           key == QLatin1String("TargetMax") || key == QLatin1String("XMin") || key == QLatin1String("XMax");
}

bool readCostExilePart(const CostPart &part, AltCostPick &pick)
{
    if (part.kind != QLatin1String("Exile") || part.amountText.trimmed() != QLatin1String("1")) {
        return false;
    }
    if (part.targetsSelf()) {
        pick = AltCostPick();
        pick.kind = AltCostPick::ReturnToHand;
        pick.self = true;
        pick.raw = part.raw;
        return true;
    }
    CostPart battlefield = part;
    battlefield.kind = QStringLiteral("Return");
    pick = AltCostPick();
    QStringList reasons;
    return AltCostPick::fromAbilityCostPart(battlefield, pick, reasons);
}

TokenEffect TokenEffect::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    static const QRegularExpression nameRegex{QStringLiteral("^[A-Za-z0-9_]+$")};
    TokenEffect effect;
    bool sawScript = false;
    const bool sawValidTgts = ability.has(QStringLiteral("ValidTgts"));
    // The computed amount, power or toughness counts the target (`Count$Valid Creature.TargetedPlayerCtrl`,
    // `Targeted$CardPower`): the ValidTgts$ is the target that expression reads.
    bool readsTargetExpr = false;
    QSet<QString> seen;
    auto refuse = [&](const QString &reason) {
        // REBLAME: name the API in each tag (`token-param:Token.<key>`) so the coverage dump can blame it.
        const QString named = attributedParamReason(ability.api, reason);
        if (!seen.contains(named)) {
            seen.insert(named);
            effect.unsupported.append(named);
        }
    };

    for (const auto &[key, rawValue] : ability.params) {
        const QString value = rawValue.trimmed();
        if (tokenSharesParam(key)) {
            continue; // the generic link reader judges it for every API (checkParams)
        }
        if (key == QLatin1String("LockTokenScript")) {
            // Forge's flag that stops a replacement effect swapping the created token for a different one. This
            // server applies no token-substitution replacement (the amount replacements change the count, never
            // the script), so there is nothing to skip: accepted as a no-op. Revisit if a substitution is added.
            if (value != QLatin1String("True") && value != QLatin1String("False")) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("AddTriggersFrom")) {
            const Cost cost = Cost::parse(ability.param(QStringLiteral("Cost")));
            effect.addTriggersFromExiled = ability.kind == QLatin1String("AB") &&
                                           value == QLatin1String("ExiledCards") && !cost.parts.isEmpty() &&
                                           std::all_of(cost.parts.begin(), cost.parts.end(), [](const CostPart &part) {
                                               AltCostPick pick;
                                               return readCostExilePart(part, pick);
                                           });
            if (!effect.addTriggersFromExiled) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("TokenScript")) {
            sawScript = true;
            for (const QString &part : value.split(QLatin1Char(','))) {
                const QString name = part.trimmed();
                if (!nameRegex.match(name).hasMatch()) {
                    refuse(QStringLiteral("token-script:") + value);
                } else {
                    effect.scripts.append(name);
                }
            }
        } else if (key == QLatin1String("TokenAmount")) {
            bool ok = false;
            const int amount = value.toInt(&ok);
            const CountExpr expr = ok || !svars ? CountExpr() : CountExpr::parseAmount(value, *svars);
            if (!ok && expr.isSupported()) {
                effect.amountExpr = value; // a count of the target also needs an earlier target (checkParams)
                readsTargetExpr = readsTargetExpr || tokenParamReadsTarget(value, svars);
            } else if (!ok || amount < 1) {
                refuse(QStringLiteral("expr:Token.TokenAmount"));
            } else {
                effect.amount = amount;
            }
        } else if (key == QLatin1String("TokenPower") || key == QLatin1String("TokenToughness")) {
            // EXPR-COUNT-2: an X/X token (Forge sets the made token's base power and toughness). The amount is worked
            // out once for every token made (CR 111.4: as the token is created). A count of the target reads the target
            // an earlier link took (checkParams decides whether one exists).
            bool ok = false;
            const int fixed = value.toInt(&ok);
            const CountExpr expr = ok || !svars ? CountExpr() : CountExpr::parseAmount(value, *svars);
            if ((ok && fixed >= 0) || (!ok && expr.isSupported())) {
                (key == QLatin1String("TokenPower") ? effect.powerExpr : effect.toughnessExpr) = value;
                readsTargetExpr = readsTargetExpr || tokenParamReadsTarget(value, svars);
            } else {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("WithCountersType")) {
            // TOKEN-COUNTERS: Forge's counter name as written (`P1P1`, `M1M1`, `CHARGE`), uppercased like CopyPermanent
            // and Dig read it. What kind it is is judged when the counters are put on the new token.
            effect.counterType = value.toUpper();
            if (effect.counterType.isEmpty()) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("WithCountersAmount")) {
            // A fixed number or an amount CountExpr can read (as TokenAmount$): the count is worked out when the
            // tokens are made.
            bool ok = false;
            const int amount = value.toInt(&ok);
            const CountExpr expr = ok || !svars ? CountExpr() : CountExpr::parseAmount(value, *svars);
            if (!ok && expr.isSupported()) {
                effect.counterAmountExpr = value;
                readsTargetExpr = readsTargetExpr || tokenParamReadsTarget(value, svars);
            } else if (!ok || amount < 1) {
                refuse(QStringLiteral("token-param:") + key);
            } else {
                effect.counterAmount = amount;
            }
        } else if (key == QLatin1String("TokenOwner")) {
            // `Targeted` and `TargetedPlayer` both parse to Kind::TargetedPlayer now (PlayerSpec::parse);
            // the ValidTgts gate above still decides whether this link's own target is actually available.
            // `ParentTarget`: the player the lone targeting link before this one took (checkChain judges the chain).
            PlayerSpec parsed =
                PlayerSpec::parse(value == QLatin1String("ParentTarget") ? QStringLiteral("Targeted") : value);
            parsed.form = value;
            if (parsed.kind == PlayerSpec::Kind::Unsupported) {
                refuse(QStringLiteral("token-owner:") + value);
            } else {
                effect.owner = parsed;
            }
        } else if (key == QLatin1String("PumpKeywords")) {
            QStringList unknown;
            effect.pumpKeywords = rules::pumpKeywords(value, &unknown);
            const bool hidden = value.contains(QLatin1String("HIDDEN"));
            if (!unknown.isEmpty() || hidden || effect.pumpKeywords.isEmpty()) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("PumpDuration")) {
            if (value == QLatin1String("EOT") || value == QLatin1String("EndOfTurn")) {
                effect.pumpUntilEndOfTurn = true;
            } else if (value != QLatin1String("Permanent")) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("TokenTapped")) {
            if (value == QLatin1String("True")) {
                effect.tapped = true;
            } else if (value != QLatin1String("False")) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("AtEOT")) {
            // The shared end-step reader names the action and its moment.
            effect.atEot = TokenEffect::endStepFromName(value);
            if (effect.atEot == TokenEffect::EndStep::None) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("AtEOTCondition")) {
            // A Token link has no source permanent the duty could read, so the Ring-bearer shape stays manual here.
            effect.endStepCondition = TokenEffect::endStepConditionFromSVar(value, svars);
            if (effect.endStepCondition != TokenEffect::EndStepCondition::NoCitysBlessing) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("RememberTokens") || key == QLatin1String("RememberOriginalTokens")) {
            if (value == QLatin1String("True")) {
                // RememberOriginalTokens$ remembers the tokens before a replacement swaps them. This server applies
                // no token-substitution replacement (the amount replacements change the count, never the script),
                // so the original tokens are exactly the tokens made and the two are the same here.
                effect.rememberTokens = true;
                // Walk the chain: only the links below (and the Cleanup that clears them) may read the tokens.
                QString next = ability.param(QStringLiteral("SubAbility")).trimmed();
                QSet<QString> visited;
                while (!next.isEmpty() && !visited.contains(next)) {
                    visited.insert(next);
                    const QString text = svars ? svars->value(next) : QString();
                    if (text.isEmpty()) {
                        refuse(QStringLiteral("token-param:") + key); // a chain the parser can't read
                        break;
                    }
                    const ScriptAbility link = ScriptAbility::parse(text);
                    const bool reads = readsTokenMemory(link);
                    const bool counterOnTokens =
                        link.api == QLatin1String("PutCounter") &&
                        link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") &&
                        !link.has(QStringLiteral("ValidTgts"));
                    const bool cleanup =
                        link.api == QLatin1String("Cleanup") &&
                        link.param(QStringLiteral("ClearRemembered")).trimmed() == QLatin1String("True");
                    // TOKEN-TAIL: `DB$ Attach | Defined$ Remembered` (the equipment or Aura goes onto the new token) or
                    // `Object$ Remembered | Defined$ Self` (the new token goes onto this permanent). `Optional$` and a
                    // condition on another object are the resolver's own; a card pick or a condition on the
                    // not-yet-made token stays manual.
                    bool attachesToken = false;
                    if (link.api == QLatin1String("Attach") && !link.has(QStringLiteral("ValidTgts")) &&
                        !link.has(QStringLiteral("Choices")) && !link.has(QStringLiteral("Move")) &&
                        !link.param(QStringLiteral("ConditionDefined")).contains(QLatin1String("Remembered")) &&
                        (!link.has(QStringLiteral("ConditionPresent")) ||
                         link.has(QStringLiteral("ConditionDefined")))) {
                        const QString defined = link.param(QStringLiteral("Defined")).trimmed();
                        const QString object = link.param(QStringLiteral("Object"), QStringLiteral("Self")).trimmed();
                        attachesToken =
                            (defined == QLatin1String("Remembered") && object != QLatin1String("Remembered")) ||
                            (object == QLatin1String("Remembered") && defined != QLatin1String("Remembered"));
                        if (attachesToken) {
                            effect.attachesRemembered = true;
                        }
                    }
                    if (reads && !counterOnTokens && !cleanup && !attachesToken && !sparesTokens(link) &&
                        !pumpsTokens(link) && !readsTokensAfterPause(link)) {
                        refuse(QStringLiteral("token-param:") + key);
                        break;
                    }
                    next = link.param(QStringLiteral("SubAbility")).trimmed();
                }
            } else if (value != QLatin1String("False")) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("TokenTypes") || key == QLatin1String("TokenColors")) {
            // Only the host's own choice: a named type or colour list stays manual.
            const bool types = key == QLatin1String("TokenTypes");
            if (value == (types ? QLatin1String("ChosenType") : QLatin1String("ChosenColor"))) {
                (types ? effect.chosenType : effect.chosenColor) = true;
            } else {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("RememberSource")) {
            // TOKEN-REMEMBER-SOURCE: the token remembers the permanent that made it, so its own static
            // (`Remembered$CardCounters.<KIND>`) reads that card's counters. The memory is written on the
            // token when it enters (the token handler), not merged into this resolve's remembered set.
            if (value == QLatin1String("True")) {
                effect.rememberSource = true;
            } else if (value != QLatin1String("False")) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("TokenRemembered")) {
            // The server reads the exiled cards from the cost's ExileAnyGrave payment, which runs before this link
            // when the ability is a trigger's root `AB$` (the trigger checker hands this reader that link without its
            // Cost$; a plain activated ability still shows its own Cost$). With no payment the server refuses at
            // resolve (nothing was exiled to remember). Accepted only when no later link reads `Remembered`: the
            // resolve's own memory is not the token's.
            const Cost cost = Cost::parse(ability.param(QStringLiteral("Cost")));
            const bool exilesFromGrave = !ability.has(QStringLiteral("Cost")) ||
                                         std::any_of(cost.parts.begin(), cost.parts.end(), [](const CostPart &part) {
                                             return part.kind == QLatin1String("ExileAnyGrave");
                                         });
            bool chainReadable = true;
            QString next = ability.param(QStringLiteral("SubAbility")).trimmed();
            QSet<QString> visited;
            while (!next.isEmpty() && !visited.contains(next)) {
                visited.insert(next);
                const QString text = svars ? svars->value(next) : QString();
                if (text.isEmpty()) {
                    chainReadable = false;
                    break;
                }
                const ScriptAbility later = ScriptAbility::parse(text);
                // An `Animate | Defined$ Imprinted` after an imprinting Token link reads the tokens themselves (each
                // one's own memory is the exiled card), which is how a granted trigger reaches it.
                const bool readsTokens =
                    ability.param(QStringLiteral("ImprintTokens")).trimmed() == QLatin1String("True") &&
                    later.api == QLatin1String("Animate") &&
                    later.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Imprinted");
                for (const auto &pair : later.params) {
                    const bool tokenRead = readsTokens && pair.first == QLatin1String("Defined");
                    if (!tokenRead && (pair.second.contains(QLatin1String("Remembered")) ||
                                       pair.second.contains(QLatin1String("Imprinted")))) {
                        chainReadable = false;
                    }
                }
                next = later.param(QStringLiteral("SubAbility")).trimmed();
            }
            if (value == QLatin1String("ExiledCards") && ability.kind == QLatin1String("AB") && exilesFromGrave &&
                chainReadable) {
                effect.rememberExiled = true;
            } else {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("ImprintTokens")) {
            // IMPRINT-TOKENS: the new tokens are imprinted on the source permanent, where a later link reads them as
            // `Defined$ Imprinted` (the resolve pauses and plans that link on the real tokens).
            if (value == QLatin1String("True")) {
                effect.imprintTokens = true;
            } else if (value != QLatin1String("False")) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("AttachedTo")) {
            // TOKEN-ATTACHED: an Aura or Equipment token enters already attached to the one permanent this names. The
            // host is resolved through the shared Defined resolver when the token is made, so any form it reads (and
            // that names cards, not only players) is accepted; a form with several hosts is refused at resolve.
            const QString form = value == QLatin1String("ThisTargetedCard") ? QStringLiteral("Targeted") : value;
            // t8-683: a Curse token enters attached to the player an attack is aimed at (`TriggeredDefendingPlayer`).
            // The player is the one host; the server checks the token enchants a player when it is made.
            if (PlayerSpec::parse(form).kind == PlayerSpec::Kind::TriggeredDefendingPlayer) {
                effect.attachedTo = form;
                effect.attachedToPlayer = true;
                continue;
            }
            const DefinedSpec spec = DefinedSpec::parse(form);
            using Kind = DefinedSpec::Kind;
            const bool namesOne = spec.kind == Kind::Self || spec.kind == Kind::Targeted ||
                                  spec.kind == Kind::Triggered || spec.kind == Kind::ChosenCard ||
                                  spec.kind == Kind::Remembered || spec.kind == Kind::TriggeredNew ||
                                  spec.kind == Kind::Imprinted;
            const bool unionOfCards = spec.kind == Kind::Combined && !spec.hasPlayerPart();
            const bool validCards = spec.kind == Kind::ValidCards && spec.selectorErrors.isEmpty();
            if (spec.isSupported() && (namesOne || unionOfCards || validCards)) {
                effect.attachedTo = form;
            } else {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("TargetUnique")) {
            // "Each mode must target a different player": the resolver leaves out what an earlier link already
            // targets (wantsUniqueTargets), as for every other targeting link.
            if (value != QLatin1String("True") || !ability.has(QStringLiteral("ValidTgts"))) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("TokenAttacking")) {
            QString mode = value;
            if (const qsizetype amp = mode.indexOf(QLatin1String(" & Valid Planeswalker")); amp >= 0) {
                effect.attackPlaneswalkers = true;
                mode = mode.left(amp).trimmed();
            }
            if (mode.endsWith(QLatin1String("&PW"))) {
                effect.attackPlaneswalkers = true;
                mode.chop(3);
            }
            if (mode == QLatin1String("True") && !effect.attackPlaneswalkers) {
                effect.attacking = TokenEffect::Attacking::Source;
            } else if (mode == QLatin1String("TriggeredAttackedTarget") && !effect.attackPlaneswalkers) {
                effect.attacking = TokenEffect::Attacking::TriggeredTarget;
            } else if (mode == QLatin1String("TriggeredDefender") && !effect.attackPlaneswalkers) {
                effect.attacking = TokenEffect::Attacking::TriggeredDefender;
            } else if (isRememberedPlayer(mode)) {
                // Only a RepeatEach gives "Remembered" a player; RepeatEachPlan::parse rewrites the value.
                effect.attacking = TokenEffect::Attacking::Player;
                effect.attackPlayerId = rememberedPlayerId(mode);
            } else if (value != QLatin1String("False")) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("TokenBlocking")) {
            // The token enters blocking the creature the trigger's event named. The other forms (a target, an
            // imprinted card) stay manual.
            if (value == QLatin1String("TriggeredAttacker")) {
                effect.blockingTriggeredAttacker = true;
            } else {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("Secondary") || key == QLatin1String("LockInText")) {
            // AG1/Z6: text markers (the line's text is printed elsewhere); they change nothing about the token.
            if (value != QLatin1String("True")) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else {
            refuse(QStringLiteral("token-param:") + key);
        }
    }
    if (!sawScript) {
        refuse(QStringLiteral("token-script:"));
    }
    // "Target (opponent|player) creates a token": a players-only ValidTgts on a link whose owner is the default `You`
    // (no TokenOwner) or the bare `Opponent` form names the targeted player as the owner, as `TokenOwner$ Targeted`
    // does.
    if (sawValidTgts && !readsTargetExpr && effect.attachedTo.isEmpty() &&
        (!ability.has(QStringLiteral("TokenOwner")) || effect.owner.kind == PlayerSpec::Kind::Opponents)) {
        const TargetSpec tgts = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        if (tgts.players != TargetSpec::None && !tgts.hasCards) {
            const QString form = effect.owner.form;
            effect.owner = PlayerSpec::parse(QStringLiteral("Targeted"));
            effect.owner.form = form.isEmpty() ? QStringLiteral("Targeted") : form;
        }
    }
    if (sawValidTgts && effect.attachedTo != QLatin1String("Targeted") &&
        effect.owner.kind != PlayerSpec::Kind::TargetedPlayer &&
        effect.owner.kind != PlayerSpec::Kind::TargetedAndYou &&
        // `TokenOwner$ NonTargeted` is every player but this link's target, so the target is its subject: the
        // Token owner check in script_support requires it to be a player target.
        effect.owner.kind != PlayerSpec::Kind::NotTargetedPlayer && !readsTargetExpr) {
        refuse(QStringLiteral("token-param:ValidTgts"));
    }
    if (effect.pumpKeywords.isEmpty() && ability.has(QStringLiteral("PumpDuration"))) {
        refuse(QStringLiteral("token-param:PumpDuration"));
    }
    if (!effect.attachedTo.isEmpty() && !effect.pumpKeywords.isEmpty()) {
        refuse(QStringLiteral("token-param:PumpKeywords")); // the attached-token path grants nothing
    }
    // "Your" is the one who makes the tokens: for another owner's tokens the player the duty belongs to is not the one
    // who controls them, so those forms stay manual.
    if ((effect.atEot == EndStep::YourSacrifice || effect.atEot == EndStep::YourExile ||
         effect.atEot == EndStep::YourSacrificeUpkeep) &&
        effect.owner.kind != PlayerSpec::Kind::You) {
        refuse(QStringLiteral("token-param:AtEOT"));
    }
    if (!effect.attachedTo.isEmpty() && (effect.imprintTokens || effect.atEot != EndStep::None ||
                                         effect.attacking != Attacking::None || effect.tapped)) {
        refuse(QStringLiteral("token-param:AttachedTo")); // an attached token is made alone: nothing else reads it
    }
    // `TokenPower$ X` alone (an X/1 token): the other side stays what the token script prints; the server reads it
    // from the script when the tokens are made (a script that prints no plain number there stays manual).
    // TOKEN-COUNTERS: `WithCountersType$` alone means one counter; an amount without a type has nothing to put them on.
    if (!effect.counterType.isEmpty() && effect.counterAmount == 0 && effect.counterAmountExpr.isEmpty()) {
        effect.counterAmount = 1;
    }
    if (effect.counterType.isEmpty() && (effect.counterAmount > 0 || !effect.counterAmountExpr.isEmpty())) {
        refuse(QStringLiteral("token-param:WithCountersAmount"));
    }
    return effect;
}

TokenAppearance tokenAppearance(const CardFace &face)
{
    TokenAppearance look;
    look.name = face.name;
    look.pt = face.pt;

    QStringList colors;
    for (const QString &part : face.colors.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString name = part.trimmed().toLower();
        if (name == QLatin1String("all")) {
            for (const QChar letter : wubrgLowerLetters()) {
                colors.append(letter);
            }
            break;
        }
        const int index = static_cast<int>(wubrgLowerNames().indexOf(name));
        if (index < 0) {
            continue;
        }
        const QString letter(wubrgLetters().at(index).toLower());
        if (!colors.contains(letter)) {
            colors.append(letter);
        }
    }
    look.color = colors.size() == 1 ? colors.first() : (colors.isEmpty() ? QString() : QStringLiteral("m"));

    QStringList parts;
    const QString keywords = face.keywords.join(QStringLiteral(", "));
    if (!keywords.isEmpty()) {
        parts.append(keywords);
    }
    if (!face.oracle.trimmed().isEmpty()) {
        parts.append(face.oracle.trimmed());
    }
    look.annotation = parts.join(QLatin1Char('\n')).left(kMaxAnnotation);

    const QStringList types = face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    look.types = face.types;
    look.row = tableGridRow(types);
    return look;
}

int tableGridRow(const QStringList &types)
{
    if (types.contains(QStringLiteral("Creature"))) {
        return 0;
    }
    return types.contains(QStringLiteral("Land")) ? 2 : 1;
}

} // namespace rules
