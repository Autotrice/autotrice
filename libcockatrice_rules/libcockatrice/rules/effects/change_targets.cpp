// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// ChangeTargets: the support side. The resolve side is game/effects/change_targets_handler.cpp in the network library.
//
// Supported (CHANGE-TARGETS): change the targets of a spell on the stack, named by one target (`ValidTgts$` with
// `TargetType$ Spell`, `Spell.singleTarget`, `SpellAbility.singleTarget`, ...) or by `Defined$ TriggeredSpellAbility`,
// `TriggeredSourceSA`, `Targeted` or `Remembered`, optionally "you may" (`Optional$ True`). `TargetRestriction$`
// narrows the new target by player words and/or card selectors, `ChangeSingleTarget$ True` changes one target of a
// multi-target spell, `RandomTarget$ True` has the server pick (with `RandomTargetRestriction$` narrowing that pick),
// and `Chooser$ You` names the link's controller, who chooses anyway. `DefinedMagnet$ Self|Enchanted|...` makes the
// named permanent the new target when it is legal, with no choice. `ConditionTargetValidTargeting$` and
// `ConditionTargetsSingleTarget$` are conditions on the effect (the link does nothing when they fail, but still
// resolves). Everything else (another Chooser$, UnlessCost$, numTargets / IsTargeting filters, other Defined$ forms)
// stays manual.

#include "../change_targets.h"

#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../script_support.h"

#include <QSet>

namespace rules
{

namespace
{

bool isAbilityLevel(const QString &key)
{
    static const QSet<QString> keys = {"Cost",         "SubAbility", "SorcerySpeed", "ActivationLimit",
                                       "Planeswalker", "Ultimate",   "Secondary"};
    return keys.contains(key);
}

QStringList checkChangeTargets(const ScriptAbility &ability, bool, const QMap<QString, QString> *)
{
    ChangeTargetsSpec spec;
    if (!ChangeTargetsSpec::parse(ability, spec)) {
        return {QStringLiteral("unparsed")};
    }
    return spec.unsupported;
}

} // namespace

bool ChangeTargetsSpec::parse(const ScriptAbility &line, ChangeTargetsSpec &out)
{
    if (!line.isValid() || line.api != QLatin1String("ChangeTargets") ||
        (line.kind != QLatin1String("SP") && line.kind != QLatin1String("AB") && line.kind != QLatin1String("DB"))) {
        return false;
    }
    out = ChangeTargetsSpec();
    out.kind = line.kind;
    auto refuse = [&out](const QString &reason) {
        if (!out.unsupported.contains(reason)) {
            out.unsupported.append(reason);
        }
    };
    bool sawType = false;
    for (const auto &[key, rawValue] : line.params) {
        const QString value = rawValue.trimmed();
        if (isIgnoredParam(key) || isAbilityLevel(key)) {
            continue;
        }
        if (key == QLatin1String("Defined")) {
            out.defined = value;
            // The stack object: the spell a trigger is about, the source spell ability of the trigger's event,
            // what an earlier link targeted, what the resolve remembered, or every other spell and ability on the stack
            // (`ValidStack SpellAbility`, each with its own optional new target). Everything else
            // (DefinedMagnet$, SourceFirstSpell, ...) stays manual.
            if (value != QLatin1String("TriggeredSpellAbility") && value != QLatin1String("TriggeredSourceSA") &&
                value != QLatin1String("Targeted") && value != QLatin1String("Remembered") &&
                value != QLatin1String("ValidStack SpellAbility")) {
                refuse(QStringLiteral("defined:ChangeTargets.%1").arg(value));
            }
        } else if (key == QLatin1String("ValidTgts")) {
            out.validTgts = value;
            // The link's source may be a card or an emblem; the server's stack objects all come from cards, so the
            // Emblem alternative reads as one that never matches.
            QStringList parts = value.split(QLatin1Char(','), Qt::SkipEmptyParts);
            parts.removeIf([](const QString &part) { return part.trimmed() == QLatin1String("Emblem"); });
            out.tgts = ValidSelector::parse(parts.join(QLatin1Char(',')));
            for (const QString &part : out.tgts.unsupported) {
                refuse(QStringLiteral("valid:") + part);
            }
        } else if (key == QLatin1String("DefinedMagnet")) {
            // The new target is a named permanent, not a choice: the server resolves the form (Self, Enchanted, ...)
            // and changes the arrow only when that permanent is a legal target.
            out.definedMagnet = value;
            const DefinedSpec magnet = DefinedSpec::parse(value);
            if (!magnet.isSupported() || magnet.hasPlayerPart()) {
                refuse(QStringLiteral("definedmagnet:ChangeTargets.%1").arg(value));
            }
        } else if (key == QLatin1String("TargetType")) {
            out.targetType = value;
            sawType = true;
            // The shared stack-target reader (target_spec.h) reads the shape once for every effect: kinds, whose
            // object it is, `.singleTarget` / `.numTargets EQ1`, card words on a spell, and `+IsTargeting Self|You`.
            StackTargetKinds::Options options;
            options.spellAbilityBase = true;
            options.singleTarget = true;
            options.isTargeting = true;
            out.targetTypeSpec = StackTargetKinds::parse(value, options);
            for (const QString &part : out.targetTypeSpec.unsupported) {
                refuse(QStringLiteral("targettype:") + part);
            }
            // The early "several targets" refusal is safe only when every alternative restricts to one target;
            // targetTypeMatches() judges each alternative on its own when the arrows are known.
            bool all = !out.targetTypeSpec.terms.isEmpty();
            for (const StackTargetKinds::Term &term : out.targetTypeSpec.terms) {
                all = all && term.singleTarget;
            }
            out.singleTarget = all;
        } else if (key == QLatin1String("TargetValidTargeting")) {
            out.targetingText = value;
            QStringList cards;
            for (const QString &part : value.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const auto word = ValidSelector::parsePlayerWord(part.trimmed());
                if (word != ValidSelector::PlayerWord::None) {
                    out.targetingPlayers.append(word);
                } else {
                    cards.append(part.trimmed());
                }
            }
            if (!cards.isEmpty()) {
                out.targeting = ValidSelector::parse(cards.join(QLatin1Char(',')));
                for (const QString &part : out.targeting.unsupported) {
                    refuse(QStringLiteral("valid:") + part);
                }
            }
            if (out.targetingText.isEmpty()) {
                refuse(QStringLiteral("value:ChangeTargets.TargetValidTargeting"));
            }
        } else if (key == QLatin1String("ConditionTargetValidTargeting")) {
            // The same filter shape as TargetValidTargeting$, but a condition the resolve checks: when the
            // stack object's target doesn't match, the link does nothing (it still resolves).
            out.conditionTargetingText = value;
            QStringList cards;
            for (const QString &part : value.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const auto word = ValidSelector::parsePlayerWord(part.trimmed());
                if (word != ValidSelector::PlayerWord::None) {
                    out.conditionTargetingPlayers.append(word);
                } else {
                    cards.append(part.trimmed());
                }
            }
            if (!cards.isEmpty()) {
                out.conditionTargeting = ValidSelector::parse(cards.join(QLatin1Char(',')));
                for (const QString &part : out.conditionTargeting.unsupported) {
                    refuse(QStringLiteral("valid:") + part);
                }
            }
            if (out.conditionTargetingText.isEmpty()) {
                refuse(QStringLiteral("param:ChangeTargets.ConditionTargetValidTargeting"));
            }
        } else if (key == QLatin1String("ConditionTargetsSingleTarget")) {
            if (value == QLatin1String("True")) {
                out.conditionSingleTarget = true;
            } else if (value == QLatin1String("False")) {
                out.conditionSingleTarget = false;
            } else {
                refuse(QStringLiteral("value:ChangeTargets.ConditionTargetsSingleTarget"));
            }
        } else if (key == QLatin1String("TargetRestriction") || key == QLatin1String("RandomTargetRestriction")) {
            // Player words and card selectors (Meddle's `Creature.Other`): a player new target must be one of the
            // words, a card one must match the selector. A part read as neither refuses the whole link.
            const bool random = key == QLatin1String("RandomTargetRestriction");
            QString &text = random ? out.randomRestrictText : out.restrictText;
            QList<ValidSelector::PlayerWord> &players = random ? out.randomRestrictPlayers : out.restrictPlayers;
            ValidSelector &selector = random ? out.randomRestrict : out.restrict;
            bool &restrictsCards = random ? out.randomRestrictsCards : out.restrictsCards;
            text = value;
            QStringList cardParts;
            for (const QString &part : value.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const auto word = ValidSelector::parsePlayerWord(part.trimmed());
                if (word == ValidSelector::PlayerWord::None) {
                    cardParts.append(part.trimmed());
                } else {
                    players.append(word);
                }
            }
            if (!cardParts.isEmpty()) {
                restrictsCards = true;
                selector = ValidSelector::parse(cardParts.join(QLatin1Char(',')));
                for (const QString &bad : selector.unsupported) {
                    refuse(QStringLiteral("param:ChangeTargets.%1").arg(key));
                }
            }
        } else if (key == QLatin1String("ChangeSingleTarget")) {
            if (value == QLatin1String("True")) {
                out.changeSingleTarget = true;
            } else if (value != QLatin1String("False")) {
                refuse(QStringLiteral("value:ChangeTargets.ChangeSingleTarget"));
            }
        } else if (key == QLatin1String("RandomTarget")) {
            if (value == QLatin1String("True")) {
                out.randomTarget = true;
            } else if (value != QLatin1String("False")) {
                refuse(QStringLiteral("value:ChangeTargets.RandomTarget"));
            }
        } else if (key == QLatin1String("Chooser")) {
            // Who picks the new target. The server always has the link's controller pick, so only `You` is read.
            out.chooser = value;
            if (value != QLatin1String("You")) {
                refuse(QStringLiteral("param:ChangeTargets.Chooser"));
            }
        } else if (key == QLatin1String("Optional")) {
            if (value == QLatin1String("True")) {
                out.optional = true;
            } else if (value != QLatin1String("False")) {
                refuse(QStringLiteral("value:ChangeTargets.Optional"));
            }
        } else {
            refuse(QStringLiteral("param:ChangeTargets.%1").arg(key));
        }
    }
    Q_UNUSED(sawType);
    if (!out.randomTarget && out.hasRandomRestriction()) {
        // The restriction only narrows a random pick; without RandomTarget$ it would be ignored.
        refuse(QStringLiteral("param:ChangeTargets.RandomTargetRestriction"));
    }
    if (out.validTgts.isEmpty() && out.defined.isEmpty()) {
        refuse(QStringLiteral("source:ChangeTargets"));
    }
    if (!out.validTgts.isEmpty() && !out.defined.isEmpty()) {
        refuse(QStringLiteral("defined:ChangeTargets.%1").arg(out.defined));
    }
    return true;
}

bool ChangeTargetsSpec::playerAdmitted(const QList<ValidSelector::PlayerWord> &words, bool isYou)
{
    for (const auto word : words) {
        if (word == ValidSelector::PlayerWord::Player || (word == ValidSelector::PlayerWord::You && isYou) ||
            (word == ValidSelector::PlayerWord::Opponent && !isYou)) {
            return true;
        }
    }
    return false;
}

bool ChangeTargetsSpec::allowsKind(const QString &kind, bool youControl) const
{
    return targetTypeSpec.allowsKind(kind, youControl);
}

void registerChangeTargetsChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkChangeTargets(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkChangeTargets;
    check.changesBoard = true;
    registry.add(QStringLiteral("ChangeTargets"), check);
}

} // namespace rules
