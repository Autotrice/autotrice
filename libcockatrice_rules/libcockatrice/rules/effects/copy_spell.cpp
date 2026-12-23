// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// CopySpellAbility: the support side. The resolve side is game/effects/copy_spell_handler.cpp in the network library.
// The parsing is rules::CopySpec (COPY-S1a).
//
// Supported (COPY-SPELL): copy one spell or ability on a stack, named by `Defined$ TriggeredSpellAbility` (the spell a
// "whenever you cast" trigger is about) or by one target (`ValidTgts$` with `TargetType$ Spell`, `Activated` or
// `Triggered`, optionally `.YouCtrl`). `Amount$` may be an integer or an amount the server computes. The copies are
// put on the caster's stack with the original's targets as arrows; with `MayChooseTarget$` the player redraws them by
// hand (the existing target path). Copies are not cast. `Controller$ You` (the default) and, with
// `Defined$ TriggeredSpellAbility`, `Controller$ TriggeredCardController` (the copy goes on the stack of whoever
// controls the copied spell) are read here: CopySpec refuses every Controller$ on this API, so the check drops that one
// reason for those two values. `NonLegendary$ True` is read too: the copy of a legendary permanent spell isn't
// legendary (the copy token's mods carry it). Everything else CopySpec refuses (other Controller$ values,
// RememberNewCard$, CopyForEachCanTarget$, ChooseOnlyOne$, UseOriginalHost$, CantCopy$, numTargets type filters,
// several targets, ...) stays manual.

#include "../copy_spec.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../script_support.h"

namespace rules
{

namespace
{

QStringList checkCopySpell(const ScriptAbility &ability, bool, const QMap<QString, QString> *svars)
{
    const QMap<QString, QString> none;
    CopySpec spec;
    if (!CopySpec::parse(ability, svars ? *svars : none, spec) || spec.api != CopySpec::Api::CopySpellAbility) {
        return {QStringLiteral("unparsed")};
    }
    QStringList reasons = spec.unsupported;
    const DefinedSpec definedSubject = DefinedSpec::parse(spec.defined);
    // SPAWNER-REF: `Spawner>TriggeredSpellAbility` is the spell that spawned a reflex trigger, read from the
    // spawning trigger's record the offer carries.
    const bool spawnerStack = definedSubject.spawner && definedSubject.kind == DefinedSpec::StackObject &&
                              definedSubject.stackRef == DefinedSpec::StackRef::TriggeredSpellAbility;
    const QString controller = ability.param(QStringLiteral("Controller")).trimmed();
    const bool controllerReadable =
        controller == QLatin1String("You") ||
        (controller == QLatin1String("TriggeredCardController") && spec.validTgts.isEmpty() &&
         (spec.defined == QLatin1String("TriggeredSpellAbility") || spawnerStack));
    if (controllerReadable) {
        reasons.removeAll(QStringLiteral("param:CopySpellAbility.Controller"));
    }
    const bool targeted = !spec.validTgts.isEmpty();
    if (!spec.targetValidTargeting.isEmpty()) {
        // T5-TARGET-KEYS: the copied stack object must itself target what the filter names (Mirror Sheen: "that
        // targets you"). The server checks it on the offered stack objects and on the drawn arrow, so only a
        // targeted link with a filter the shared reader understands is read.
        const QStringList filter = targetValidTargetingReasons(
            spec.targetValidTargeting, QStringLiteral("param:CopySpellAbility.TargetValidTargeting"));
        if (!targeted || !filter.isEmpty()) {
            reasons.append(QStringLiteral("param:CopySpellAbility.TargetValidTargeting"));
        }
    }
    // STACK-OBJECTS: another stack object, a remembering, the spawning ability or what an earlier link targeted as
    // the copy's source.
    static const QSet<QString> stackForms = {"TriggeredSpellAbility", "TriggeredSourceSA", "Parent", "Remembered",
                                             "Targeted"};
    const bool stackDefined =
        stackForms.contains(spec.defined) || spec.defined.startsWith(QLatin1String("ValidStack ")) || spawnerStack;
    if (targeted && !spec.defined.isEmpty() && spec.defined != QLatin1String("Targeted")) {
        reasons.append(QStringLiteral("defined:CopySpellAbility.%1").arg(spec.defined));
    }
    if (!targeted && !stackDefined) {
        reasons.append(QStringLiteral("source:CopySpellAbility"));
    }
    if (targeted && spec.targetType.isEmpty() && !spec.tgts.isSupported()) {
        reasons.append(QStringLiteral("valid:CopySpellAbility.ValidTgts"));
    }
    if (!spec.numCopiesIsExpr && spec.numCopies > 20) {
        reasons.append(QStringLiteral("expr:CopySpellAbility.Amount"));
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerCopySpellChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkCopySpell(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkCopySpell;
    check.changesBoard = true;
    registry.add(QStringLiteral("CopySpellAbility"), check);
}

} // namespace rules
