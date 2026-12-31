// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "copy_spec.h"

#include "choose_spec.h"
#include "cost_modifier.h"
#include "defined_spec.h"
#include "effect_registry.h"
#include "keyword_grant.h"
#include "replacement_spec.h"
#include "rules_primitives.h"
#include "script_support.h"
#include "target_spec.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

namespace
{
const QString kTrue = QStringLiteral("True");

QString apiName(CopySpec::Api api)
{
    switch (api) {
        case CopySpec::Api::CopyPermanent:
            return QStringLiteral("CopyPermanent");
        case CopySpec::Api::Clone:
            return QStringLiteral("Clone");
        case CopySpec::Api::CopySpellAbility:
            return QStringLiteral("CopySpellAbility");
    }
    return {};
}

/// Parameters that belong to the ability as a whole (cost, speed, chaining, loyalty), handled by the caller
/// of the spec and not by the copy itself.
bool isAbilityLevel(const QString &key)
{
    // ActivationZone$ is read by the activation command (the zone the card is activated from: Embalm, Eternalize).
    static const QSet<QString> keys = {"Cost",         "SubAbility", "SorcerySpeed", "ActivationLimit",
                                       "Planeswalker", "Ultimate",   "Secondary",    "ActivationZone"};
    return keys.contains(key);
}

bool parseInt(const QString &text, int &value)
{
    bool ok = false;
    const int v = text.trimmed().toInt(&ok);
    if (ok) {
        value = v;
    }
    return ok;
}

/// A `Triggered*` form (live or `LKICopy`) names the object a trigger's event hands over. A `CloneTarget$` names the
/// permanent that becomes the copy, so any of them can be its subject; `Defined$` keeps the LKICopy-only rule in
/// CopySpec::isSubjectForm.
bool namesTriggeredPermanent(const QString &value)
{
    const DefinedSpec subject = DefinedSpec::parse(value);
    switch (subject.kind) {
        case DefinedSpec::Triggered:
        case DefinedSpec::TriggeredNew:
        case DefinedSpec::TriggeredAttacker:
        case DefinedSpec::TriggeredBlocker:
        case DefinedSpec::TriggeredTarget:
        case DefinedSpec::TriggeredSource:
            return true;
        default:
            return false;
    }
}

QStringList splitList(const QString &text)
{
    QStringList out;
    for (const QString &part : text.split(QRegularExpression(QStringLiteral("[&,]")), Qt::SkipEmptyParts)) {
        out.append(part.trimmed());
    }
    return out;
}

QStringList splitAmp(const QString &text)
{
    QStringList out;
    for (const QString &part : text.split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
        out.append(part.trimmed());
    }
    return out;
}

struct Parser
{
    CopySpec &spec;
    const QMap<QString, QString> &svars;
    const QString api;
    /// `ValidTgts$` as a card selector text (CopySpellAbility's Emblem dropped), judged after every parameter so the
    /// player-target gate can read a `Defined$` written later in the line.
    QString pendingValidTgts;
    bool hasPendingValidTgts = false;

    void refuse(const QString &reason)
    {
        if (!spec.unsupported.contains(reason)) {
            spec.unsupported.append(reason);
        }
    }

    bool allowed(const QString &key) const
    {
        static const QSet<QString> common = {"Defined", "ValidTgts", "TargetMin", "TargetMax", "Optional"};
        static const QSet<QString> permanent = {"NumCopies",
                                                "TokenTapped",
                                                "TokenAttacking",
                                                "TokenBlocking",
                                                "PumpKeywords",
                                                "AddTypes",
                                                "SetPower",
                                                "SetToughness",
                                                "PumpDuration",
                                                "Populate",
                                                "AddKeywords",
                                                "RemoveKeywords",
                                                "NonLegendary",
                                                "AtEOT",
                                                "Controller",
                                                "DefinedName",
                                                "ValidSupportedCopy",
                                                "RandomCopied",
                                                "RandomNum",
                                                "SetColor",
                                                "SetManaCost",
                                                "AddColors",
                                                "SetCreatureTypes",
                                                "RemoveCardTypes",
                                                "RemoveSubTypes",
                                                "RememberTokens",
                                                "ImprintTokens",
                                                "TgtZone",
                                                "NewName",
                                                "Choices",
                                                "WithCountersType",
                                                "WithCountersAmount",
                                                "AtEOTTrig",
                                                "DoesntHaveThisAbility",
                                                "SetLoyalty",
                                                "AtEOTCondition",
                                                "MustAttackPlayer"};
        static const QSet<QString> clone = {"Choices",          "CloneTarget",     "Duration",
                                            "AddTypes",         "SetPower",        "SetToughness",
                                            "AddKeywords",      "NonLegendary",    "SetColor",
                                            "SetCreatureTypes", "RemoveCardTypes", "RemoveSubTypes",
                                            "IntoPlayTapped",   "ChoiceZone",      "NewName",
                                            "TargetUnique",     "TgtZone",         "ImprintRememberedNoCleanup",
                                            "AddColors",        "CloneZone",       "ChoiceOptional",
                                            "ExcludeChosen"};
        // NonLegendary: the copy of a legendary permanent spell isn't legendary (CR 707.9b), applied by
        // copy_spell_handler to the copy token's mods.
        static const QSet<QString> spell = {
            "Amount",         "MayChooseTarget",      "TargetType",    "NonLegendary", "RememberNewCard",
            "RememberCopies", "TargetValidTargeting", "AddTypes",      "SetPower",     "SetToughness",
            "SetColor",       "CopyForEachCanTarget", "DefinedTarget", "CantCopy"};
        if (common.contains(key)) {
            return true;
        }
        switch (spec.api) {
            case CopySpec::Api::CopyPermanent:
                return permanent.contains(key);
            case CopySpec::Api::Clone:
                return clone.contains(key);
            case CopySpec::Api::CopySpellAbility:
                return spell.contains(key);
        }
        return false;
    }

    void boolFlag(const QString &key, const QString &value, bool &flag)
    {
        if (value == kTrue) {
            flag = true;
        } else if (value != QLatin1String("False")) {
            refuse(QStringLiteral("value:%1.%2").arg(api, key));
        }
    }

    void defined(const QString &value)
    {
        spec.defined = value;
        static const QSet<QString> permanent = {"Self",           "Targeted",  "TriggeredCard", "TriggeredCardLKICopy",
                                                "TriggeredCards", "Remembered"};
        static const QSet<QString> spell = {"TriggeredSpellAbility", "Targeted"};
        // STACK-OBJECTS: another spell or ability on a stack, a remembering, or the ability that spawned this link.
        static const QSet<QString> stack = {"TriggeredSourceSA", "Parent", "Remembered"};
        // Q5a: a Clone names the card it copies from more places than a CopyPermanent does (cards an earlier link
        // remembered, imprinted or chose), and never a batch (`TriggeredCards`).
        static const QSet<QString> clone = {"Self",        "Targeted",      "TriggeredCard", "TriggeredCardLKICopy",
                                            "Remembered",  "RememberedLKI", "Imprinted",     "ChosenCard",
                                            "TopOfLibrary"};
        // T5A-COPY-SUBJECT: the subject forms the two APIs share (Enchanted, Exiled/ExiledWith, Valid <selector>
        // and Triggered*LKICopy) are read through the shared DefinedSpec reader instead of one list per API. A
        // Valid selector's own unreadable parts are reported here for every API, the same reasons the support
        // check in effects/copy_permanent.cpp asks DefinedSpec for.
        const DefinedSpec subject = DefinedSpec::parse(value);
        // A subject form's own selector must be fully understood: report its `valid:` parts. The form itself is
        // judged by isSubjectForm below, so the reader's per-API `defined:` reason is not this check's.
        for (const QString &reason : subject.reasons(api, true)) {
            if (reason.startsWith(QLatin1String("valid:"))) {
                refuse(reason);
            }
        }
        const bool shared = CopySpec::isSubjectForm(value);
        // STACK-OBJECTS: `ValidStack <selector>` names stack objects; the selector is judged by the resolve.
        const bool validStackForm =
            spec.api == CopySpec::Api::CopySpellAbility && subject.kind == DefinedSpec::StackObject &&
            subject.stackRef == DefinedSpec::StackRef::ValidStack && subject.selectorErrors.isEmpty();
        // SPAWNER-REF: `Spawner>TriggeredSpellAbility` names the spell that spawned a reflex trigger, read from
        // the spawning trigger's record the offer carries.
        const bool spawnerSpell = spec.api == CopySpec::Api::CopySpellAbility && subject.spawner &&
                                  subject.kind == DefinedSpec::StackObject &&
                                  subject.stackRef == DefinedSpec::StackRef::TriggeredSpellAbility;
        const bool ok = spec.api == CopySpec::Api::CopySpellAbility
                            ? (spell.contains(value) || stack.contains(value) || validStackForm || spawnerSpell)
                        : spec.api == CopySpec::Api::Clone ? (clone.contains(value) || shared)
                                                           : (permanent.contains(value) || shared);
        if (!ok) {
            refuse(QStringLiteral("defined:%1.%2").arg(api, value));
        }
    }

    /// `DefinedName$ <card name>`: a token copy of the named card. The same key also takes a Defined$-style word
    /// (`Targeted`, `ChosenCard`, ...), which names a card of the game rather than a card name: those stay manual.
    void definedName(const QString &value)
    {
        static const QStringList words = {"Targeted",         "Remembered", "Imprinted", "ChosenCard", "ChosenName",
                                          "ThisTargetedCard", "Self",       "Enchanted", "Exiled",     "Revealed"};
        const bool word = value.isEmpty() || words.contains(value) || value.startsWith(QLatin1String("Triggered")) ||
                          value.startsWith(QLatin1String("Valid")) || value.contains(QLatin1Char('$'));
        if (word || !spec.defined.isEmpty()) {
            refuse(QStringLiteral("defined:%1.%2").arg(api, value));
            return;
        }
        spec.definedName = value;
    }

    void count(const QString &key, const QString &value)
    {
        spec.numCopiesText = value;
        int n = 0;
        if (parseInt(value, n)) {
            if (n < 1) {
                refuse(QStringLiteral("expr:%1.%2").arg(api, key));
            }
            spec.numCopies = n;
            return;
        }
        static const QRegularExpression name(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
        const bool isExpr = value.startsWith(QLatin1String("Count$")) || value.startsWith(QLatin1String("Number$")) ||
                            value.startsWith(QLatin1String("SVar$"));
        if (!isExpr && !name.match(value).hasMatch()) {
            refuse(QStringLiteral("expr:%1.%2").arg(api, key));
            return;
        }
        spec.numCopiesIsExpr = true;
        spec.numCopiesExpr = CountExpr::parse(isExpr ? value : QStringLiteral("SVar$") + value, svars);
        if (!spec.numCopiesExpr.isSupported()) {
            refuse(QStringLiteral("expr:%1.%2").arg(api, key));
        }
    }

    void duration(const QString &value)
    {
        spec.durationText = value;
        if (value == QLatin1String("Permanent")) {
            spec.duration = CopySpec::Duration::Permanent;
        } else if (value == QLatin1String("UntilEndOfTurn") || value == QLatin1String("EOT")) {
            spec.duration = CopySpec::Duration::EndOfTurn;
        } else if (value == QLatin1String("UntilYourNextTurn") &&
                   (spec.api == CopySpec::Api::Clone || spec.api == CopySpec::Api::CopyPermanent)) {
            // A Clone reverts at its controller's next turn; a CopyPermanent's token stays and only a haste
            // `PumpDuration$` ends then (effects/copy_permanent.cpp refuses any other pump keyword).
            spec.duration = CopySpec::Duration::UntilYourNextTurn;
        } else if (value == QLatin1String("UntilUnattached") && spec.api == CopySpec::Api::Clone) {
            spec.duration = CopySpec::Duration::UntilUnattached;
        } else if (value == QLatin1String("UntilHostLeavesPlay") && spec.api == CopySpec::Api::Clone) {
            spec.duration = CopySpec::Duration::UntilHostLeavesPlay;
        } else if (value.compare(QLatin1String("UntilFacedown"), Qt::CaseInsensitive) == 0 &&
                   spec.api == CopySpec::Api::Clone) {
            // T8-511: the copy ends when the permanent is turned face down (the turn-up path reads it; the ordinary
            // Clone handler still refuses it, as it has no face-down hook).
            spec.duration = CopySpec::Duration::UntilFaceDown;
        } else {
            spec.duration = CopySpec::Duration::Other;
            refuse(QStringLiteral("duration:") + value);
        }
    }

    void power(const QString &key, const QString &value, bool &sets, int &out)
    {
        sets = parseInt(value, out);
        if (!sets) {
            refuse(QStringLiteral("expr:%1.%2").arg(api, key));
        }
    }

    void validOf(const QString &text, ValidSelector &out, bool allowX = false, bool allowCombatRefs = false)
    {
        // SELX: a targeted copy reads the SVar its selector names (`Creature.cmcLEX`), which the server works out
        // from the ability's SVar when it reads the legal targets. Other selector slots (Choices$, CloneTarget$)
        // have no X binding, so they keep the plain parse.
        // COMBAT-REFS: a CopyPermanent targets a battlefield permanent, whose combat entry the target picker fills
        // (`Creature.attacking TriggeredAttackedTarget`), so its target may read them.
        out = allowX ? ValidSelector::parseWithSVars(text, &svars, allowCombatRefs)
                     : ValidSelector::parse(text, false, false, allowCombatRefs);
        for (const QString &part : out.unsupported) {
            refuse(QStringLiteral("valid:") + part);
        }
    }

    void cloneTarget(const QString &value)
    {
        spec.cloneTarget = value;
        static const QSet<QString> known = {"Self", "ParentTarget", "ReplacedCard", "Targeted"};
        if (value.startsWith(QLatin1String("Valid "))) {
            // "each <selector> becomes a copy": `NotDefinedTargeted` ("other than the target") is read here, as it
            // needs the link's target; the rest is an ordinary selector.
            QString text = value.mid(6).trimmed();
            const QString flag = QStringLiteral("NotDefinedTargeted");
            for (const QString &glue : {QStringLiteral("+"), QStringLiteral(".")}) {
                if (text.endsWith(glue + flag)) {
                    text.chop(flag.size() + 1);
                    spec.cloneExcludesTarget = true;
                    break;
                }
            }
            spec.cloneTargetIsValid = true;
            validOf(text, spec.cloneTargetSelector);
        } else if (!known.contains(value) && !CopySpec::isSubjectForm(value) && !namesTriggeredPermanent(value)) {
            refuse(QStringLiteral("clonetarget:") + value.section(QLatin1Char(' '), 0, 0));
        }
    }

    /// Clone `GainThisAbility$ True`: the copy keeps the line that made it ("except it has this ability"). Read for an
    /// activated (`AB$`) line, and for a triggered `DB$` line that lists its own SVar in `AddSVars$` (the copy keeps
    /// the trigger that runs it; the server finds the trigger on the host's face). `AddSVars$` names the host SVars
    /// the copy keeps. A false value, a spell form, a temporary clone, another API or an `AddSVars$` that does not
    /// go with `GainThisAbility$` stays manual.
    void gainThisAbility(const ScriptAbility &line, const QMap<QString, QString> &svars)
    {
        const bool hasGain = line.has(QStringLiteral("GainThisAbility"));
        const bool hasSvars = line.has(QStringLiteral("AddSVars"));
        if (!hasGain) {
            return; // a bare AddSVars$ is judged by grantedModifiers()
        }
        const QString value = line.param(QStringLiteral("GainThisAbility")).trimmed();
        // A line some SVar holds is run by a trigger or another ability of the host (`Execute$` / `SubAbility$`), not
        // an activated ability of its own, whatever its `AB$` / `DB$` says: the copy keeps what runs it.
        static const QRegularExpression name(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
        QString selfSvar;
        for (auto it = svars.cbegin(); it != svars.cend() && selfSvar.isEmpty(); ++it) {
            if (name.match(it.key()).hasMatch() && lineText(ScriptAbility::parse(it.value())) == lineText(line)) {
                selfSvar = it.key();
            }
        }
        for (const QString &part : line.param(QStringLiteral("AddSVars")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            if (!name.match(part.trimmed()).hasMatch() || !svars.contains(part.trimmed())) {
                refuse(QStringLiteral("value:%1.AddSVars").arg(api));
                return;
            }
        }
        const bool activated = spec.kind == QLatin1String("AB") && selfSvar.isEmpty();
        const bool triggered = !selfSvar.isEmpty();
        // A non-permanent Clone duration is fine: the copy (with its granted ability) is undone at cleanup or at the
        // controller's next turn start, the same temp-copy record that restores the copy's other mods.
        if (spec.api != CopySpec::Api::Clone || value != kTrue || (!activated && !triggered) ||
            (activated && hasSvars)) {
            refuse(QStringLiteral("param:%1.GainThisAbility").arg(api));
            return;
        }
        spec.gainThisAbility = true;
        if (activated) {
            spec.grantedAbility = lineText(line);
            return;
        }
        QStringList encoded;
        for (const QString &part : line.param(QStringLiteral("AddSVars")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString svar = part.trimmed();
            if (!name.match(svar).hasMatch() || !svars.contains(svar)) {
                refuse(QStringLiteral("value:%1.AddSVars").arg(api));
                return;
            }
            spec.addSVars.append(svar);
            encoded.append(QStringLiteral("SVar:%1:%2").arg(svar, svars.value(svar)));
        }
        spec.grantedSelfSvar = selfSvar;
        if (!spec.addSVars.contains(selfSvar)) {
            encoded.append(QStringLiteral("SVar:%1:%2").arg(selfSvar, svars.value(selfSvar)));
        }
        spec.grantedAbility = encoded.join(QLatin1Char('\n'));
    }

    /// CopyPermanent `DoesntHaveThisAbility$ True`: the copy lacks the ability that made it. Read only for a line some
    /// SVar holds (a trigger's `Execute$` or an ability's `SubAbility$` runs it): that SVar is what the server removes
    /// from the copy's face. Any other value, API or line stays manual; so does a copy that also keeps lines granted
    /// by GainThisAbility$ / AddTriggers$ / AddAbilities$ (the two edits would share one granted-lines record).
    void doesntHaveThisAbility(const ScriptAbility &line, const QMap<QString, QString> &svars)
    {
        if (!line.has(QStringLiteral("DoesntHaveThisAbility"))) {
            return;
        }
        static const QRegularExpression name(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
        QString selfSvar;
        for (auto it = svars.cbegin(); it != svars.cend() && selfSvar.isEmpty(); ++it) {
            if (name.match(it.key()).hasMatch() && lineText(ScriptAbility::parse(it.value())) == lineText(line)) {
                selfSvar = it.key();
            }
        }
        // Another SVar that runs this one through SubAbility$ is an indirect link the server does not unpick.
        bool indirect = false;
        for (auto it = svars.cbegin(); it != svars.cend() && !selfSvar.isEmpty(); ++it) {
            indirect = indirect ||
                       (it.key() != selfSvar &&
                        ScriptAbility::parse(it.value()).param(QStringLiteral("SubAbility")).trimmed() == selfSvar);
        }
        if (spec.api != CopySpec::Api::CopyPermanent || indirect ||
            line.param(QStringLiteral("DoesntHaveThisAbility")).trimmed() != kTrue || selfSvar.isEmpty() ||
            !spec.grantedAbility.isEmpty() || line.has(QStringLiteral("AddTriggers")) ||
            line.has(QStringLiteral("AddAbilities")) || line.has(QStringLiteral("AddSVars"))) {
            refuse(QStringLiteral("param:%1.DoesntHaveThisAbility").arg(api));
            return;
        }
        spec.withoutSelfSvar = selfSvar;
    }

    /// Copy `AddTriggers$ A,B`, `AddAbilities$ A` and `AddSVars$ A,B`: the copy keeps those lines of the host face.
    /// They are encoded in `grantedAbility` as what the server merges into the copy's face (server_rules_support.cpp
    /// withGrantedAbility): `T:<trigger>` for a trigger, the ability line itself for an activated ability, and
    /// `SVar:<name>:<text>` for each SVar the granted lines run. A name the face does not define, a non-trigger under
    /// AddTriggers$, a non-activated line under AddAbilities$, or AddSVars$ with nothing granted that runs them, stays
    /// manual. A granted line's `Execute$` / `SubAbility$` chain must also stay inside the granted SVars: the copy's
    /// face only defines those, so a link naming another one would fail at resolution.
    void grantedModifiers(const ScriptAbility &line, const QMap<QString, QString> &svars)
    {
        if (spec.api == CopySpec::Api::CopySpellAbility) {
            return; // a copied spell has no face to grant lines to
        }
        static const QRegularExpression name(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
        const auto list = [](const QString &value) {
            QStringList out;
            for (const QString &part : value.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                out.append(part.trimmed());
            }
            return out;
        };
        const QStringList triggers = list(line.param(QStringLiteral("AddTriggers")));
        const QStringList abilities = list(line.param(QStringLiteral("AddAbilities")));
        const QStringList addSvars = list(line.param(QStringLiteral("AddSVars")));
        const QStringList statics = list(line.param(QStringLiteral("AddStaticAbilities")));
        if (triggers.isEmpty() && abilities.isEmpty() && statics.isEmpty()) {
            if (!addSvars.isEmpty() && !spec.gainThisAbility) {
                refuse(QStringLiteral("param:%1.AddSVars").arg(api));
            }
            return;
        }
        // The SVars the copy's merged face defines: what AddSVars$ names, plus what GainThisAbility$ granted. A
        // granted line that runs anything else would carry a reference the copy cannot resolve.
        QSet<QString> kept;
        for (const QString &svar : addSvars) {
            kept.insert(svar);
        }
        for (const QString &svar : spec.addSVars) {
            kept.insert(svar);
        }
        if (!spec.grantedSelfSvar.isEmpty()) {
            kept.insert(spec.grantedSelfSvar);
        }
        const auto runsOnlyKept = [&](const ScriptAbility &start) {
            QStringList pending;
            for (const char *key : {"Execute", "SubAbility"}) {
                const QString next = start.param(QLatin1String(key)).trimmed();
                if (!next.isEmpty()) {
                    pending.append(next);
                }
            }
            QSet<QString> seen;
            while (!pending.isEmpty()) {
                const QString svar = pending.takeFirst();
                if (seen.contains(svar)) {
                    continue; // a cycle runs nothing new
                }
                seen.insert(svar);
                if (!kept.contains(svar)) {
                    return false;
                }
                QString text = svars.value(svar).trimmed();
                if (text.startsWith(QLatin1String("T:"))) {
                    text = text.mid(2).trimmed();
                }
                const ScriptAbility link = ScriptAbility::parse(text);
                for (const char *key : {"Execute", "SubAbility"}) {
                    const QString next = link.param(QLatin1String(key)).trimmed();
                    if (!next.isEmpty()) {
                        pending.append(next);
                    }
                }
            }
            return true;
        };
        QStringList granted;
        for (const QString &trigger : triggers) {
            QString text = svars.value(trigger).trimmed();
            if (text.startsWith(QLatin1String("T:"))) {
                text = text.mid(2).trimmed();
            }
            const ScriptAbility parsed = ScriptAbility::parse(text);
            const bool isTrigger =
                (parsed.kind == QLatin1String("Mode") && parsed.api != QLatin1String("Continuous")) ||
                parsed.kind == QLatin1String("Event");
            if (!name.match(trigger).hasMatch() || !svars.contains(trigger) || text.contains(QLatin1Char('\n')) ||
                !isTrigger) {
                refuse(QStringLiteral("value:%1.AddTriggers").arg(api));
                continue;
            }
            if (!runsOnlyKept(parsed)) {
                refuse(QStringLiteral("value:%1.AddTriggers").arg(api));
                continue;
            }
            granted.append(QStringLiteral("T:") + text);
        }
        // `AddStaticAbilities$ A`: the copy's merged face gets the `S:` line, so the static runs for the copy like a
        // printed one ("Self" in it is the copy). The line must pass the same static checks a printed one does; the
        // SVars its parameters name (an `X` amount) ride along so the copy can answer them.
        for (const QString &staticName : statics) {
            const QString text = svars.value(staticName).trimmed();
            const ScriptAbility parsed = ScriptAbility::parse(text);
            if (!name.match(staticName).hasMatch() || !svars.contains(staticName) || text.contains(QLatin1Char('\n')) ||
                !parsed.isValid() || parsed.kind != QLatin1String("Mode")) {
                refuse(QStringLiteral("value:%1.AddStaticAbilities").arg(api));
                continue;
            }
            CardFace scratch; // the checks read only the SVars of the face the line came from
            scratch.svars = svars;
            if (!checkStaticLine(scratch, parsed).isEmpty()) {
                refuse(QStringLiteral("value:%1.AddStaticAbilities").arg(api));
                continue;
            }
            // A cost change aimed at activated abilities is priced by the server only for Equip abilities
            // (`ValidSpell$ Activated.Equip`, Firion): any other ability filter would promise a reduction nobody
            // pays, so it stays manual.
            if (CostModifier::isCostModifier(parsed) &&
                parsed.param(QStringLiteral("ValidSpell")).contains(QLatin1String("Activated"))) {
                const CostModifier mod = CostModifier::parse(parsed, svars);
                const QSet<QString> kinds = mod.validSpellSelector.namedActivatedKinds();
                if (!mod.isSupported() || mod.applies != CostModifier::Applies::Ability || kinds.size() != 1 ||
                    !kinds.contains(QStringLiteral("Equip")) || mod.validSpellSelector.namesSpell()) {
                    refuse(QStringLiteral("value:%1.AddStaticAbilities").arg(api));
                    continue;
                }
            }
            QStringList carried;
            bool ok = true;
            static const QRegularExpression word(QStringLiteral("[A-Za-z_][A-Za-z0-9_]*"));
            for (const auto &param : parsed.params) {
                for (auto it = word.globalMatch(param.second); it.hasNext();) {
                    const QString token = it.next().captured();
                    if (token != staticName && svars.contains(token) && !carried.contains(token)) {
                        if (svars.value(token).contains(QLatin1Char('\n'))) {
                            ok = false;
                        }
                        carried.append(token);
                    }
                }
            }
            if (!ok) {
                refuse(QStringLiteral("value:%1.AddStaticAbilities").arg(api));
                continue;
            }
            granted.append(QStringLiteral("S:") + text);
            for (const QString &token : carried) {
                granted.append(QStringLiteral("SVar:%1:%2").arg(token, svars.value(token)));
            }
        }
        for (const QString &ability : abilities) {
            const QString text = svars.value(ability).trimmed();
            const ScriptAbility parsed = ScriptAbility::parse(text);
            if (!name.match(ability).hasMatch() || !svars.contains(ability) || text.contains(QLatin1Char('\n')) ||
                parsed.kind != QLatin1String("AB")) {
                refuse(QStringLiteral("value:%1.AddAbilities").arg(api));
                continue;
            }
            if (!runsOnlyKept(parsed)) {
                refuse(QStringLiteral("value:%1.AddAbilities").arg(api));
                continue;
            }
            granted.append(text);
        }
        for (const QString &svar : addSvars) {
            const QString text = svars.value(svar);
            if (!name.match(svar).hasMatch() || !svars.contains(svar) || text.contains(QLatin1Char('\n'))) {
                refuse(QStringLiteral("value:%1.AddSVars").arg(api));
                continue;
            }
            granted.append(QStringLiteral("SVar:%1:%2").arg(svar, text));
        }
        // Never grant a line twice: the same SVar may be named by AddTriggers$ and AddSVars$ (or already by
        // GainThisAbility$).
        QStringList lines = spec.grantedAbility.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &entry : granted) {
            if (!lines.contains(entry)) {
                lines.append(entry);
            }
        }
        spec.grantedAbility = lines.join(QLatin1Char('\n'));
    }

    /// `AtEOTTrig$ Sacrifice|Exile`: the token's own end-step trigger, granted the way AddTriggers$ lines are. The
    /// SVar name is ours (a copied face never defines it), so the merged face runs our trigger, not one of its own.
    void atEotTrig()
    {
        if (spec.atEotTrig.isEmpty()) {
            return;
        }
        const CopyEndStepTrigger trigger = CopyEndStepTrigger::of(spec.atEotTrig);
        QStringList lines = spec.grantedAbility.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        lines.append(QStringLiteral("T:") + trigger.line);
        lines.append(QStringLiteral("SVar:%1:%2").arg(trigger.execute, trigger.chain));
        spec.grantedAbility = lines.join(QLatin1Char('\n'));
    }

    static QString lineText(const ScriptAbility &line)
    {
        QString text = line.kind + QStringLiteral("$ ") + line.api;
        for (const auto &[key, rawValue] : line.params) {
            text += QStringLiteral(" | ") + key + QStringLiteral("$ ") + rawValue.trimmed();
        }
        return text;
    }

    void targetType(const QString &value)
    {
        spec.targetType = value;
        // The shared stack-target reader (target_spec.h): kinds (`SpellAbility` = all three), whose object it is,
        // `.singleTarget` / `.numTargets EQ1` and card words on a spell. `+IsTargeting` is not enforced by the copy
        // handler, so it stays refused here.
        StackTargetKinds::Options options;
        options.spellAbilityBase = true;
        options.singleTarget = true;
        spec.targetTypeSpec = StackTargetKinds::parse(value, options);
        for (const QString &part : spec.targetTypeSpec.unsupported) {
            refuse(QStringLiteral("targettype:") + part);
        }
    }

    void targets()
    {
        // A CopyPermanent makes the tokens for each targeted permanent. Not so for a permanent that becomes a copy, a
        // copied spell, tokens for a targeted player, or attacking tokens (one question per target).
        const bool each = spec.api == CopySpec::Api::CopyPermanent && !spec.validTgts.isEmpty() &&
                          !spec.targetsController() && !spec.attacking;
        if (spec.targetMinIsExpr || spec.targetMaxIsExpr) {
            // The resolver reads the bound and checks the arrows against it; only the per-target CopyPermanent form
            // can act on more than one arrow without knowing the bound here.
            if (!each) {
                refuse(QStringLiteral("targets:many"));
            }
            return;
        }
        const int max = spec.targetMax < 0 ? 1 : spec.targetMax; // -1: not written
        if (max < 1 || spec.targetMin > max || (max > 1 && !each)) {
            refuse(QStringLiteral("targets:many"));
        }
    }

    /// Cross-parameter checks of `Controller$`, once every parameter is read.
    void controller()
    {
        const QString &who = spec.controller;
        if (who.isEmpty()) {
            return;
        }
        if (spec.defined == QLatin1String("TriggeredCards")) {
            // one token per batch card, each copying its own controller: Controller$ has no single card to read.
            refuse(QStringLiteral("param:%1.Controller").arg(api));
            return;
        }
        // RepeatEach hands its inner links the iteration player as `RepeatEachPlayer[:id]` (the resolver frames the
        // pass with it): over the cards it iterates, that is the remembered card's controller.
        const bool iterationPlayer = who.startsWith(QLatin1String("RepeatEachPlayer"));
        if ((spec.defined == QLatin1String("Remembered") || spec.defined.startsWith(QLatin1String("Valid "))) &&
            who != QLatin1String("You") &&
            !(spec.defined == QLatin1String("Remembered") &&
              (who == QLatin1String("RememberedController") || who == QLatin1String("RememberedOwner") ||
               iterationPlayer))) {
            // one token per remembered card, each possibly copying a different controller's card. The owner or
            // controller of the remembered cards is read when they all agree (definedresolver refuses otherwise);
            // `Remembered` itself (the players a discard remembered) is not a card's controller.
            refuse(QStringLiteral("param:%1.Controller").arg(api));
            return;
        }
        bool ok =
            who == QLatin1String("You") || who == QLatin1String("Opponent") || who == QLatin1String("ParentTarget");
        if (who == QLatin1String("TriggeredCardController")) {
            ok = spec.defined.startsWith(QLatin1String("TriggeredCard")); // so the trigger is known to have a card
        } else if (spec.targetsController()) {
            // The target may be this link's own (`ValidTgts$ Player`) or one an earlier link took (Arcane Artisan
            // targets a player, then copies the imprinted card for them; RepeatEach hands its player to the inner
            // link). The handler reads the chain's target player, and refuses when there is none.
            const TargetSpec tgt = TargetSpec::parse(spec.validTgts);
            const bool playerTarget = spec.validTgts.isEmpty()
                                          ? (!spec.defined.isEmpty() || !spec.definedName.isEmpty()) &&
                                                spec.defined != QLatin1String("Targeted")
                                          : tgt.players != TargetSpec::None && !tgt.hasCards && tgt.isSupported();
            ok = playerTarget;
        } else if (!ok) {
            // Named players the copy handler resolves: the targeted card's controller, the controller of a card an
            // earlier link remembered, the player a ChoosePlayer picked, and the parent link's target's controller.
            static const QSet<QString> named = {"TargetedController", "RememberedController", "RememberedOwner",
                                                "ChosenPlayer", "ParentTarget"};
            ok = named.contains(who) || iterationPlayer;
            if (!ok && who == QLatin1String("NonTargetedController")) {
                // Every player but the target's controller (Fractured Identity): the target is this link's own or
                // one an earlier link took (Defined$ Targeted).
                ok = spec.api == CopySpec::Api::CopyPermanent &&
                     (!spec.validTgts.isEmpty() || spec.defined == QLatin1String("Targeted"));
            }
        }
        if (!ok || spec.populate) {
            refuse(QStringLiteral("param:%1.Controller").arg(api));
        }
    }

    /// Judges `ValidTgts$` once `Defined$` and `Controller$` are known.
    void validTgts()
    {
        if (!hasPendingValidTgts) {
            return;
        }
        hasPendingValidTgts = false;
        // A player target is not a card selector: `Controller$ TargetedPlayer`, or a copy of the targeted player's
        // cards (it would report `valid:Player`).
        if (!spec.targetsController() && !spec.targetsPlayerOfDefined()) {
            validOf(pendingValidTgts, spec.tgts, /*allowX=*/true,
                    /*allowCombatRefs=*/spec.api == CopySpec::Api::CopyPermanent);
        }
    }

    void one(const QString &key, const QString &value)
    {
        if (key == QLatin1String("Defined")) {
            defined(value);
        } else if (key == QLatin1String("ValidTgts")) {
            spec.validTgts = value;
            // COPY-SPELL: a copied ability's source may be a card or an emblem. The server's stack objects all come
            // from cards, so the Emblem alternative is read as one that never matches rather than as an unknown
            // selector.
            QString cards = value;
            if (spec.api == CopySpec::Api::CopySpellAbility) {
                QStringList parts = value.split(QLatin1Char(','), Qt::SkipEmptyParts);
                parts.removeIf([](const QString &part) { return part.trimmed() == QLatin1String("Emblem"); });
                cards = parts.join(QLatin1Char(','));
            }
            // A player target is not a card selector, but `Defined$` may be written after this parameter: both are
            // judged once every parameter is read (validTgts below).
            pendingValidTgts = cards;
            hasPendingValidTgts = true;
        } else if (key == QLatin1String("Controller")) {
            // already read: ValidTgts$ depends on it
        } else if (key == QLatin1String("DefinedName")) {
            definedName(value);
        } else if (key == QLatin1String("ValidSupportedCopy")) {
            // POOL-COPY: the copy source is picked from the card scripts by a selector (Momir, Pool of Vigorous
            // Growth). Only a random pick (RandomCopied$ True, one card) is run; a chosen pick stays manual.
            spec.validSupportedCopy = value;
        } else if (key == QLatin1String("RandomCopied")) {
            boolFlag(key, value, spec.randomCopied);
        } else if (key == QLatin1String("RandomNum")) {
            if (value != QLatin1String("1")) {
                refuse(QStringLiteral("value:%1.RandomNum").arg(api));
            }
        } else if (key == QLatin1String("TargetMin") || key == QLatin1String("TargetMax")) {
            int n = 0;
            const bool isMin = key == QLatin1String("TargetMin");
            if (parseInt(value, n)) {
                (isMin ? spec.targetMin : spec.targetMax) = n;
            } else {
                // A bound the server can count at resolve (`X`, `Count$...`), the same shape script_support's
                // targetBoundIsComputable accepts. It must not read a target, and it is only allowed for an effect that
                // acts on every arrow (targets() checks that).
                const CountExpr expr = CountExpr::parseAmount(value, svars);
                if (!expr.isSupported() || expr.usesTarget()) {
                    refuse(QStringLiteral("expr:%1.%2").arg(api, key));
                } else if (isMin) {
                    spec.targetMinIsExpr = true;
                    spec.targetMinExpr = expr;
                } else {
                    spec.targetMaxIsExpr = true;
                    spec.targetMaxExpr = expr;
                }
            }
        } else if (key == QLatin1String("TargetValidTargeting")) {
            // Read as written: the shared filter reader judges the value in effects/copy_spell.cpp.
            spec.targetValidTargeting = value;
        } else if (key == QLatin1String("Optional")) {
            boolFlag(key, value, spec.optional);
        } else if (key == QLatin1String("NumCopies") || key == QLatin1String("Amount")) {
            count(key, value);
        } else if (key == QLatin1String("Populate")) {
            boolFlag(key, value, spec.populate);
        } else if (key == QLatin1String("AtEOT")) {
            // The same end-step duty names Token/Animate/Pump read (Exile, Sacrifice, Destroy, ExileCombat,
            // SacrificeCombat, YourSacrifice, ...); the duty runner runs them all.
            spec.atEot = TokenEffect::endStepFromName(value);
            if (spec.atEot == TokenEffect::EndStep::None) {
                refuse(QStringLiteral("param:%1.AtEOT").arg(api)); // Hand, Library, ...
            }
        } else if (key == QLatin1String("AtEOTCondition")) {
            spec.atEotCondition = TokenEffect::endStepConditionFromSVar(value, &svars);
            if (spec.atEotCondition == TokenEffect::EndStepCondition::Unsupported) {
                refuse(QStringLiteral("param:%1.AtEOTCondition").arg(api));
            }
        } else if (key == QLatin1String("AtEOTTrig")) {
            // The token itself gets "At the beginning of the end step, sacrifice/exile this": a repeating trigger
            // that follows its controller, unlike AtEOT$'s one-shot duty bound to the creator. Other values
            // (`You_Sacrifice`, ...) act at a different moment and stay manual.
            if (value == QLatin1String("Sacrifice") || value == QLatin1String("Exile")) {
                spec.atEotTrig = value;
            } else {
                refuse(QStringLiteral("param:%1.AtEOTTrig").arg(api));
            }
        } else if (key == QLatin1String("NonLegendary")) {
            boolFlag(key, value, spec.nonLegendary);
        } else if (key == QLatin1String("CantCopy")) {
            // "This ability can't be copied": a flag on the line itself. The copy handler leaves such a line out of
            // the stack objects it copies (copy_spell_handler); the line's own resolve is unchanged.
            bool flag = false;
            boolFlag(key, value, flag);
        } else if (key == QLatin1String("ImprintTokens")) {
            boolFlag(key, value, spec.imprintTokens);
        } else if (key == QLatin1String("RememberTokens")) {
            boolFlag(key, value, spec.rememberTokens);
        } else if (key == QLatin1String("RememberNewCard")) {
            boolFlag(key, value, spec.rememberNewCard);
        } else if (key == QLatin1String("RememberCopies")) {
            boolFlag(key, value, spec.rememberCopies);
        } else if (key == QLatin1String("WithCountersType")) {
            // Forge's counter names as written (`P1P1`, `M1M1`, `LOYALTY`), like Dig's WithCounters$.
            spec.withCountersType = value.toUpper();
            if (spec.withCountersType.isEmpty()) {
                refuse(QStringLiteral("value:%1.WithCountersType").arg(api));
            }
        } else if (key == QLatin1String("WithCountersAmount")) {
            // A fixed number only: the server puts them on the tokens it just made.
            if (!parseInt(value, spec.withCountersAmount) || spec.withCountersAmount < 1) {
                refuse(QStringLiteral("expr:%1.WithCountersAmount").arg(api));
            }
        } else if (key == QLatin1String("NewName")) {
            // A literal card name only; a chosen or computed one (`ChosenName`, `Count$...`) stays manual.
            if (value.isEmpty() || value.contains(QLatin1Char('$')) || value == QLatin1String("ChosenName")) {
                refuse(QStringLiteral("value:%1.NewName").arg(api));
            } else {
                spec.newName = value;
            }
        } else if (key == QLatin1String("ChoiceZone")) {
            if (value == QLatin1String("Graveyard") || value == QLatin1String("Exile")) {
                spec.choiceZone = value;
            } else if (value != QLatin1String("Battlefield")) {
                refuse(QStringLiteral("value:%1.ChoiceZone").arg(api));
            }
        } else if (key == QLatin1String("TgtZone")) {
            // Read from the line by the shared rules::TargetZones reader (target_spec.cpp), like ChangeZone and the
            // counter families: the zones a target is chosen in. copy_permanent.cpp judges the values it can act on.
        } else if (key == QLatin1String("IntoPlayTapped")) {
            boolFlag(key, value, spec.intoPlayTapped);
        } else if (key == QLatin1String("TokenTapped")) {
            boolFlag(key, value, spec.tapped);
        } else if (key == QLatin1String("TokenAttacking")) {
            if (value == QLatin1String("TriggeredAttackedTarget")) {
                // The defender is the player the trigger saw attacked: the handler reads it from the event record.
                spec.attacking = true;
                spec.attackingTriggeredTarget = true;
            } else if (value.startsWith(QLatin1String("RepeatEachPlayer"))) {
                // The player the RepeatEach pass is on (Myriad): repeat_each.cpp rewrites `Remembered` to this name
                // and instantiate() appends the player's id. A plain `Remembered` outside a pass never gets here.
                spec.attacking = true;
                const qsizetype colon = value.indexOf(QLatin1Char(':'));
                if (colon >= 0) {
                    bool ok = false;
                    const int id = value.mid(colon + 1).section(QLatin1Char('&'), 0, 0).toInt(&ok);
                    if (!ok) {
                        refuse(QStringLiteral("value:%1.TokenAttacking").arg(api));
                    } else {
                        spec.attackingRememberedPlayerId = id;
                    }
                }
            } else {
                boolFlag(key, value, spec.attacking);
            }
        } else if (key == QLatin1String("MustAttackPlayer")) {
            // Only the player a RepeatEach pass is on: repeat_each.cpp rewrites `Remembered` to `RepeatEachPlayer`
            // and instantiate() appends the player's id. Anything else (a bare `Remembered` outside a pass) is manual.
            if (!value.startsWith(QLatin1String("RepeatEachPlayer"))) {
                refuse(QStringLiteral("value:%1.MustAttackPlayer").arg(api));
            } else {
                spec.mustAttackPlayer = true;
                const qsizetype colon = value.indexOf(QLatin1Char(':'));
                if (colon >= 0) {
                    bool ok = false;
                    const int id = value.mid(colon + 1).toInt(&ok);
                    if (!ok) {
                        refuse(QStringLiteral("value:%1.MustAttackPlayer").arg(api));
                    } else {
                        spec.mustAttackPlayerId = id;
                    }
                }
            }
        } else if (key == QLatin1String("TokenBlocking")) {
            // The card the new tokens block, as a card reference (`Imprinted` for Mirror Match's pass attacker).
            // `True` has no card to block, so it is refused rather than read as a block of something arbitrary.
            if (value.isEmpty() || value == QLatin1String("True") || value == QLatin1String("False")) {
                refuse(QStringLiteral("value:%1.TokenBlocking").arg(api));
            } else {
                spec.blocking = true;
                spec.blockingDefined = value;
            }
        } else if (key == QLatin1String("PumpKeywords")) {
            QStringList bad;
            spec.pumpKeywords = pumpKeywords(value, &bad);
            if (!bad.isEmpty()) {
                refuse(QStringLiteral("keyword:") + bad.first());
            }
        } else if (key == QLatin1String("AddTypes")) {
            static const QRegularExpression word(QStringLiteral("^[A-Za-z]+( [A-Za-z]+)?$"));
            spec.addTypes = splitAmp(value);
            for (const QString &t : spec.addTypes) {
                if (!word.match(t).hasMatch()) {
                    refuse(QStringLiteral("value:%1.AddTypes").arg(api));
                    break;
                }
            }
        } else if (key == QLatin1String("AddKeywords")) {
            // A plain keyword word or two ("Haste", "First Strike"), or one with a parameter the keyword machinery
            // grants ("Toxic:1", "Ward:PayLife<2>"); anything else (a quote, a chosen parameter) is left alone.
            static const QRegularExpression word(QStringLiteral("^[A-Za-z]+( [A-Za-z]+)?$"));
            spec.addKeywords = splitAmp(value);
            for (const QString &k : spec.addKeywords) {
                if (!word.match(k).hasMatch() && !isGrantableParamKeyword(k)) {
                    refuse(QStringLiteral("value:%1.AddKeywords").arg(api));
                    break;
                }
            }
        } else if (key == QLatin1String("RemoveKeywords")) {
            // The same keyword forms AddKeywords$ reads, taken away from the copy instead.
            static const QRegularExpression word(QStringLiteral("^[A-Za-z]+( [A-Za-z]+)?$"));
            spec.removeKeywords = splitAmp(value);
            for (const QString &k : spec.removeKeywords) {
                if (!word.match(k).hasMatch() && !isGrantableParamKeyword(k)) {
                    refuse(QStringLiteral("value:%1.RemoveKeywords").arg(api));
                    break;
                }
            }
        } else if (key == QLatin1String("SetColor")) {
            // Literal colour names only; a chosen or computed colour (`ChosenColor`, `Count$...`) is left manual.
            spec.setsColor = true;
            for (const QString &name : splitList(value)) { // `Blue & Black` and `Black,Green`
                if (!isWubrgOrColorlessName(name)) {
                    refuse(QStringLiteral("value:%1.SetColor").arg(api));
                    break;
                }
                if (name != QLatin1String("Colorless") && !spec.setColors.contains(name)) {
                    spec.setColors.append(name);
                }
            }
            if (splitList(value).isEmpty()) {
                refuse(QStringLiteral("value:%1.SetColor").arg(api));
            }
        } else if (key == QLatin1String("SetManaCost")) {
            // Only "has no mana cost" (Embalm, Eternalize); a cost given by value stays manual.
            if (value.trimmed() == QLatin1String("None")) {
                spec.setsNoManaCost = true;
            } else {
                refuse(QStringLiteral("value:%1.SetManaCost").arg(api));
            }
        } else if (key == QLatin1String("AddColors")) {
            // "in addition to its other colors": literal colour names only, like SetColor$.
            for (const QString &name : splitList(value)) { // `Black & Red` and `Black,Red`
                if (!isWubrgName(name)) {
                    refuse(QStringLiteral("value:%1.AddColors").arg(api));
                    break;
                }
                if (!spec.addColors.contains(name)) {
                    spec.addColors.append(name);
                }
            }
            if (splitList(value).isEmpty()) {
                refuse(QStringLiteral("value:%1.AddColors").arg(api));
            }
        } else if (key == QLatin1String("SetCreatureTypes")) {
            // Literal creature type words only (`Zombie`, `Zombie & Horror`); a chosen or computed type stays manual.
            static const QRegularExpression word(QStringLiteral("^[A-Z][A-Za-z'-]*$"));
            static const QRegularExpression computed(
                QStringLiteral("^(Chosen|Imprinted|Remembered|Targeted|Triggered|Count|Defined)"));
            spec.setsCreatureTypes = true;
            spec.setCreatureTypes = splitList(value);
            for (const QString &t : spec.setCreatureTypes) {
                if (!word.match(t).hasMatch() || computed.match(t).hasMatch()) {
                    refuse(QStringLiteral("value:%1.SetCreatureTypes").arg(api));
                    break;
                }
            }
            if (spec.setCreatureTypes.isEmpty()) {
                refuse(QStringLiteral("value:%1.SetCreatureTypes").arg(api));
            }
        } else if (key == QLatin1String("RemoveCardTypes")) {
            boolFlag(key, value, spec.removeCardTypes);
        } else if (key == QLatin1String("RemoveSubTypes")) {
            boolFlag(key, value, spec.removeSubTypes);
        } else if (key == QLatin1String("SetPower")) {
            power(key, value, spec.setsPower, spec.setPower);
        } else if (key == QLatin1String("SetToughness")) {
            power(key, value, spec.setsToughness, spec.setToughness);
        } else if (key == QLatin1String("SetLoyalty")) {
            // A fixed number of at least one: the copy's planeswalker face enters with that many loyalty counters.
            spec.setsLoyalty = parseInt(value, spec.setLoyalty) && spec.setLoyalty >= 1;
            if (!spec.setsLoyalty) {
                refuse(QStringLiteral("expr:%1.SetLoyalty").arg(api));
            }
        } else if (key == QLatin1String("Duration") || key == QLatin1String("PumpDuration")) {
            duration(value);
        } else if (key == QLatin1String("MayChooseTarget")) {
            boolFlag(key, value, spec.mayChooseTarget);
        } else if (key == QLatin1String("DefinedTarget")) {
            // The copy is aimed at the ability's own source. Every other form (a chosen or per-opponent object)
            // stays manual.
            if (value == QLatin1String("Self")) {
                spec.definedTargetSelf = true;
            } else {
                refuse(QStringLiteral("param:CopySpellAbility.DefinedTarget"));
            }
        } else if (key == QLatin1String("CopyForEachCanTarget")) {
            spec.copyForEachCanTarget = value;
            validOf(value, spec.copyForEachSelector);
        } else if (key == QLatin1String("TargetType")) {
            targetType(value);
        } else if (key == QLatin1String("Choices")) {
            spec.choices = value;
            validOf(value, spec.choicesSelector);
        } else if (key == QLatin1String("CloneTarget")) {
            cloneTarget(value);
        } else if (key == QLatin1String("ChoiceOptional")) {
            boolFlag(key, value, spec.choiceOptional);
        } else if (key == QLatin1String("ExcludeChosen")) {
            boolFlag(key, value, spec.excludeChosen);
        } else if (key == QLatin1String("CloneZone")) {
            if (value == QLatin1String("Battlefield")) {
                spec.cloneZoneBattlefield = true;
            } else {
                refuse(QStringLiteral("value:Clone.CloneZone"));
            }
        } else if (key == QLatin1String("TargetUnique")) {
            boolFlag(key, value, spec.targetUnique);
        } else if (key == QLatin1String("ImprintRememberedNoCleanup")) {
            // The copied card stays imprinted on the source after the resolve (the server never clears imprints
            // by itself), so the flag is read and kept for the handler's decision, not acted on separately.
            boolFlag(key, value, spec.imprintRememberedNoCleanup);
        }
    }
};
} // namespace

bool CopySpec::clonesOntoNamedCard() const
{
    if (api != Api::Clone || !cloneZoneBattlefield || defined != QLatin1String("Self") || !validTgts.isEmpty() ||
        !choices.isEmpty() || cloneTargetIsValid || optional || duration != Duration::Permanent) {
        return false;
    }
    if (cloneTarget == QLatin1String("ParentTarget")) {
        return true;
    }
    const DefinedSpec becomer = DefinedSpec::parse(cloneTarget);
    return becomer.kind == DefinedSpec::TriggeredTarget && !becomer.plural && becomer.isSupported();
}

bool CopySpec::isCopyApi(const QString &api)
{
    return api == QLatin1String("CopyPermanent") || api == QLatin1String("Clone") ||
           api == QLatin1String("CopySpellAbility");
}

CopyEndStepTrigger CopyEndStepTrigger::of(const QString &value)
{
    const bool exile = value == QLatin1String("Exile");
    if (!exile && value != QLatin1String("Sacrifice")) {
        return {};
    }
    CopyEndStepTrigger trigger;
    trigger.execute = exile ? QStringLiteral("AutotriceEndStepExile") : QStringLiteral("AutotriceEndStepSacrifice");
    trigger.svar = trigger.execute + QStringLiteral("Trigger");
    trigger.line = QStringLiteral("Mode$ Phase | Phase$ End of Turn | TriggerZones$ Battlefield | Execute$ %1 | "
                                  "TriggerDescription$ At the beginning of the end step, %2 CARDNAME.")
                       .arg(trigger.execute, exile ? QStringLiteral("exile") : QStringLiteral("sacrifice"));
    trigger.chain = exile ? QStringLiteral("DB$ ChangeZone | Defined$ Self | Origin$ Battlefield | Destination$ Exile")
                          : QStringLiteral("DB$ Sacrifice | SacValid$ Self");
    return trigger;
}

bool CopySpec::numCopiesComputable() const
{
    const CountExpr &n = numCopiesExpr;
    const bool targetsPermanent = !validTgts.isEmpty() && !targetsController();
    return n.isSupported() && (!n.usesTarget() || targetsPermanent) && !n.usesParentTarget() &&
           !n.usesTriggerRememberedCmc() && !n.usesTriggerLifeAmount() && !n.usesTriggerDamageAmount() &&
           !n.usesTriggerAmount() && !n.usesTriggerStormCount() && !n.usesTriggerAttackerCount() &&
           !n.usesTriggerOpponentsAttackedCount() && !n.usesTriggeredCard() && !n.usesTriggeredAttacker() &&
           !n.usesTriggeredSpell() && !n.usesTriggeredDefendingPlayer() && !n.usesTriggeredPlayer();
}

/// COPY-PLAYER-TARGET: `ValidTgts$ Player | Defined$ Valid Creature.TargetedPlayerCtrl` targets a player and copies
/// that player's cards. The arrow is a player, not a card, so the card selector never reads it; the copy handler
/// matches the cards with the targeted player set.
bool CopySpec::targetsPlayerOfDefined() const
{
    if (api != Api::CopyPermanent || !defined.startsWith(QLatin1String("Valid "))) {
        return false;
    }
    const TargetSpec tgt = TargetSpec::parse(validTgts);
    return tgt.players != TargetSpec::None && !tgt.hasCards && tgt.isSupported() &&
           (defined.contains(QLatin1String("TargetedPlayerCtrl")) ||
            defined.contains(QLatin1String("ControlledBy Targeted")));
}

bool CopySpec::isSubjectForm(const QString &value)
{
    if (value == QLatin1String("Exiled")) {
        return true; // Forge's other spelling of ExiledWith
    }
    const DefinedSpec subject = DefinedSpec::parse(value);
    switch (subject.kind) {
        // T6-COPY-SUBJECT: the card-valued subject forms the shared reader names and a copy can act on: the host of
        // the source's attachment, an earlier link's chosen / imprinted / remembered / sacrificed card, this link's
        // own or the previous link's target, and the cards a selector names.
        case DefinedSpec::Enchanted:
        case DefinedSpec::Equipped:
        case DefinedSpec::ChosenCard:
        case DefinedSpec::ExiledWith:
        case DefinedSpec::Imprinted:
        case DefinedSpec::Remembered:
        case DefinedSpec::Sacrificed:
            return true;
        case DefinedSpec::Targeted:
            // The exact `Targeted` form is judged by each API's own target checks (a link with no arrow has
            // nothing to name); the other spellings (ThisTargetedCard, ParentTarget, filters) are subjects here.
            return value != QLatin1String("Targeted");
        case DefinedSpec::ValidCards:
        case DefinedSpec::ValidGraveyard:
        case DefinedSpec::ValidZone:
            return true;
        // The trigger's event object and the triggering spell's targets. The live Triggered* forms stay with the
        // trigger-context slices here; cloneTarget() reads them too, since a CloneTarget$ names a permanent.
        case DefinedSpec::Triggered:
        case DefinedSpec::TriggeredNew:
        case DefinedSpec::TriggeredAttacker:
        case DefinedSpec::TriggeredBlocker:
        case DefinedSpec::TriggeredTarget:
        case DefinedSpec::TriggeredSource:
            return subject.lkiCopy;
        case DefinedSpec::TriggeredSpellAbilityTargets:
            return true;
        default:
            return false;
    }
}

/// What the links after @p line (its `SubAbility$` chain) do with the cards it remembers. Q5b: counters put on the
/// remembered tokens (`PutCounter | Defined$ Remembered`, the same shape a Token link's tail reads) are acted on by the
/// server through a token group; the Cleanup that forgets is ignored; any other link naming them stays manual.
enum class RememberedTail
{
    None,
    CountersOnly,
    /// T8-593: a Goad / Animate link that names the tokens (`Defined$ Remembered`). The resolve pauses before it and
    /// plans it in the resumed segment, once the tokens exist and are remembered (the Token link's TOKEN-MEMORY path).
    Paused,
    Other
};

/// t8-927: true for a link whose only read of the remembered tokens is `ConditionDefined$ Remembered` with a
/// `ConditionPresent$ Card.<Type>` test (one capitalised type word, no count compare, no other condition key).
static bool gatesOnRememberedType(const ScriptAbility &link)
{
    if (link.param(QStringLiteral("ConditionDefined")).trimmed() != QLatin1String("Remembered")) {
        return false;
    }
    static const QRegularExpression typeSelector(QStringLiteral("^Card\\.(Aura|Enchantment|Creature|Artifact|Land)$"));
    if (!typeSelector.match(link.param(QStringLiteral("ConditionPresent")).trimmed()).hasMatch()) {
        return false;
    }
    for (const auto &param : link.params) {
        if (param.first == QLatin1String("ConditionDefined") || param.first == QLatin1String("ConditionPresent")) {
            continue;
        }
        if (param.first.startsWith(QLatin1String("Condition")) || param.second.contains(QLatin1String("Remembered"))) {
            return false;
        }
    }
    return true;
}

static RememberedTail rememberedTail(const ScriptAbility &line, const QMap<QString, QString> &svars, bool *gated)
{
    QSet<QString> seen;
    RememberedTail result = RememberedTail::None;
    QString next = line.param(QStringLiteral("SubAbility")).trimmed();
    while (!next.isEmpty() && !seen.contains(next)) {
        seen.insert(next);
        const ScriptAbility link = ScriptAbility::parse(svars.value(next));
        if (!link.isValid()) {
            return RememberedTail::Other; // a link the check can't read: assume it reads them
        }
        if (link.api != QLatin1String("Cleanup")) {
            bool reads = false;
            for (const auto &param : link.params) {
                reads = reads || param.second.contains(QLatin1String("Remembered"));
            }
            if (reads && gatesOnRememberedType(link)) {
                *gated = true;
                reads = false;
            }
            if (reads) {
                const bool counters = link.api == QLatin1String("PutCounter") &&
                                      link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") &&
                                      !link.has(QStringLiteral("ValidTgts")) &&
                                      !link.has(QStringLiteral("ConditionDefined")) &&
                                      !link.has(QStringLiteral("Optional"));
                const bool pausedReader =
                    (link.api == QLatin1String("Goad") || link.api == QLatin1String("Animate")) &&
                    link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") &&
                    !link.has(QStringLiteral("ValidTgts")) && !link.has(QStringLiteral("ConditionDefined")) &&
                    !link.has(QStringLiteral("Optional"));
                if (!counters && !pausedReader) {
                    return RememberedTail::Other;
                }
                if (pausedReader || result == RememberedTail::None) {
                    result = pausedReader ? RememberedTail::Paused : RememberedTail::CountersOnly;
                }
            }
        }
        next = link.param(QStringLiteral("SubAbility")).trimmed();
    }
    return result;
}

bool CopySpec::parse(const ScriptAbility &line, const QMap<QString, QString> &svars, CopySpec &out)
{
    if (!line.isValid() || !isCopyApi(line.api) ||
        (line.kind != QLatin1String("SP") && line.kind != QLatin1String("AB") && line.kind != QLatin1String("DB"))) {
        return false;
    }
    out = CopySpec();
    out.kind = line.kind;
    out.api = line.api == QLatin1String("Clone")              ? Api::Clone
              : line.api == QLatin1String("CopySpellAbility") ? Api::CopySpellAbility
                                                              : Api::CopyPermanent;
    Parser p{out, svars, apiName(out.api)};
    // Controller$ is judged by Parser::controller below (which player makes the copy / token). The copy spell reads
    // it at resolve, so it is kept for every copy API.
    out.controller = line.param(QStringLiteral("Controller")).trimmed();
    for (const auto &[key, rawValue] : line.params) {
        const QString value = rawValue.trimmed();
        if (key == QLatin1String(kTokensReadAfterLoop) && out.api == Api::CopyPermanent) {
            out.tokensReadAfterLoop = true;
            continue;
        }
        if (isIgnoredParam(key) || isAbilityLevel(key)) {
            continue;
        }
        if (key == QLatin1String("GainThisAbility") || key == QLatin1String("DoesntHaveThisAbility") ||
            ((key == QLatin1String("AddSVars") || key == QLatin1String("AddTriggers") ||
              key == QLatin1String("AddAbilities") || key == QLatin1String("AddStaticAbilities")) &&
             out.api != Api::CopySpellAbility)) {
            continue; // read by Parser::gainThisAbility / grantedModifiers once every parameter is known
        }
        // A Branch's two sides arrive as links carrying ConditionCheckSVar$; the resolver's generic gate (a registered
        // family, see hasRegisteredCondition) runs it before the copy is planned, so the copy itself ignores it. A
        // Clone with its own condition ("if you're not the monarch, this becomes a copy") is gated the same way; the
        // enters-as-a-copy form has no such gate, and EtbCopySpec refuses the keys itself.
        if ((out.api == Api::CopyPermanent || out.api == Api::Clone) &&
            (key == QLatin1String("ConditionCheckSVar") || key == QLatin1String("ConditionSVarCompare"))) {
            continue;
        }
        if (!p.allowed(key)) {
            p.refuse(QStringLiteral("param:%1.%2").arg(p.api, key));
            continue;
        }
        p.one(key, value);
    }
    p.gainThisAbility(line, svars);
    p.grantedModifiers(line, svars);
    p.doesntHaveThisAbility(line, svars);
    p.atEotTrig();
    p.targets();
    p.controller();
    p.validTgts();
    if (!out.withCountersType.isEmpty() && out.withCountersAmount == 0) {
        out.withCountersAmount = 1; // `WithCountersType$` alone: one counter
    }
    if (out.rememberTokens) {
        bool gated = false;
        const RememberedTail tail = rememberedTail(line, svars, &gated);
        // The tokens copy the target's types, so a type gate is read from the target. Any type exception, a copy
        // that isn't of one chosen permanent, or a count/ownership change keeps it manual.
        const bool typesKept = out.defined == QLatin1String("Targeted") && !out.validTgts.isEmpty() &&
                               !out.removeCardTypes && !out.removeSubTypes && !line.has(QStringLiteral("AddTypes")) &&
                               !out.populate && out.definedName.isEmpty() && out.api == Api::CopyPermanent &&
                               !out.numCopiesIsExpr && out.numCopies == 1 && !out.tokensReadAfterLoop &&
                               !line.has(QStringLiteral("Optional")) && !out.targetMinIsExpr && out.targetMin != 0;
        if (gated && typesKept) {
            out.tokensGatedLater = true;
        } else if (gated) {
            p.refuse(QStringLiteral("param:%1.RememberTokens").arg(p.api));
        }
        out.tokensReadLater =
            out.tokensReadAfterLoop || tail == RememberedTail::CountersOnly || tail == RememberedTail::Paused;
        if (tail == RememberedTail::Other) {
            p.refuse(QStringLiteral("param:%1.RememberTokens").arg(p.api));
        }
    }
    if (!out.definedName.isEmpty() &&
        (!out.defined.isEmpty() || out.populate || (!out.validTgts.isEmpty() && !out.targetsController()))) {
        p.refuse(QStringLiteral("defined:%1.%2").arg(p.api, out.definedName));
    }
    // Something must say what is copied. Clone may name it with Choices$, CopySpellAbility only with Defined$ or a
    // target. POPULATE: `Populate$ True` names it too (a creature token the caster controls, chosen on resolution).
    if (!out.validSupportedCopy.isEmpty()) {
        if (!out.randomCopied || !out.defined.isEmpty() || !out.definedName.isEmpty() || !out.validTgts.isEmpty() ||
            !out.choices.isEmpty() || out.populate || !nameFilterSupportedAtRandom(out.validSupportedCopy, &svars)) {
            p.refuse(QStringLiteral("param:%1.ValidSupportedCopy").arg(p.api));
        }
    } else if (out.randomCopied) {
        p.refuse(QStringLiteral("param:%1.RandomCopied").arg(p.api));
    }
    if (out.defined.isEmpty() && out.definedName.isEmpty() && out.validTgts.isEmpty() && out.choices.isEmpty() &&
        out.validSupportedCopy.isEmpty() && !out.populate) {
        p.refuse(QStringLiteral("source:%1").arg(p.api));
    }
    // Forge's Clone with `Choices$` and `ValidTgts$` (and no `CloneTarget$`) makes the spell's target the permanent
    // that becomes a copy of the chosen card (Cytoshape, Duplication Device): the same shape as
    // `CloneTarget$ Targeted`. Record it explicitly so the check and the handler agree.
    if (out.api == Api::Clone && out.cloneTarget.isEmpty() && !out.choices.isEmpty() && !out.validTgts.isEmpty() &&
        out.defined.isEmpty()) {
        out.cloneTarget = QStringLiteral("Targeted");
    }
    return true;
}

QList<CopySpec> CopySpec::parseFace(const CardFace &face)
{
    QList<CopySpec> specs;
    CopySpec spec;
    for (const ScriptAbility &line : face.abilities) {
        if (parse(line, face.svars, spec)) {
            specs.append(spec);
        }
    }
    for (auto it = face.svars.cbegin(); it != face.svars.cend(); ++it) {
        if (parse(ScriptAbility::parse(it.value()), face.svars, spec)) {
            specs.append(spec);
        }
    }
    return specs;
}

EtbCopySpec EtbCopySpec::parse(const CardFace &face)
{
    EtbCopySpec out;
    for (const QString &keyword : face.keywords) {
        const QStringList parts = keyword.split(QLatin1Char(':'));
        if (parts.value(0).trimmed() != QLatin1String("ETBReplacement") ||
            parts.value(1).trimmed() != QLatin1String("Copy") ||
            EtbChooseSpec::parseLine(keyword, face).exileChoice) { // Living Lore's exile copies nothing
            continue;
        }
        if (out.present) {
            out.unsupported.append(QStringLiteral("etbcopy:several"));
            return out;
        }
        out.present = true;
        out.svar = parts.value(2).trimmed();
        if (parts.size() == 4 && parts.value(3).trimmed() == QLatin1String("Optional")) {
            out.optional = true;
        } else if (parts.size() != 3) {
            out.unsupported.append(QStringLiteral("etbcopy:variant"));
            return out;
        }
    }
    // T5B: an `R:Event$ Moved | Destination$ Battlefield | Layer$ Copy | ReplaceWith$ <Clone>` line asks the same
    // enters-as-a-copy question as the keyword (Protean Raider).
    for (const ScriptAbility &r : face.replacements) {
        const ReplacementSpec spec = ReplacementSpec::parse(face, r);
        if (spec.enterPrompt.kind != ReplacementSpec::EnterPrompt::Kind::Copy) {
            continue;
        }
        if (out.present) {
            out.unsupported.append(QStringLiteral("etbcopy:several"));
            return out;
        }
        out.present = true;
        out.svar = spec.enterPrompt.svar;
        out.optional = spec.enterPrompt.optional;
        out.checkSvar = spec.enterPrompt.checkSvar;
        out.unsupported.append(spec.enterPrompt.reasons);
    }
    if (!out.present) {
        return out;
    }
    const ScriptAbility line = ScriptAbility::parse(face.svars.value(out.svar));
    if (!line.isValid() || line.api != QLatin1String("Clone") || line.kind != QLatin1String("DB")) {
        out.unsupported.append(QStringLiteral("etbcopy:not-clone"));
        return out;
    }
    static const QSet<QString> plain = {
        "Choices",         "Optional",       "SpellDescription", "StackDescription", "ChoiceTitle", "AddTypes",
        "AddKeywords",     "SetPower",       "SetToughness",     "NonLegendary",     "SetColor",    "SetCreatureTypes",
        "RemoveCardTypes", "RemoveSubTypes", "IntoPlayTapped",   "ChoiceZone",       "NewName",     "AddSVars"};
    for (const auto &param : line.params) {
        if (!plain.contains(param.first) && !param.first.startsWith(QLatin1String("AI"))) {
            const QString reason = QStringLiteral("etbcopy:param:%1").arg(param.first);
            if (!out.unsupported.contains(reason)) {
                out.unsupported.append(reason);
            }
        }
    }
    if (!CopySpec::parse(line, face.svars, out.clone)) {
        out.unsupported.append(QStringLiteral("etbcopy:not-clone"));
        return out;
    }
    // The enter-as-a-copy pick reads the battlefield or a graveyard only; a card in exile is copied by the ability
    // form.
    if (out.clone.choiceZone == QLatin1String("Exile")) {
        out.unsupported.append(QStringLiteral("etbcopy:param:Clone.ChoiceZone"));
    }
    // AddSVars$: a bare list of SVar names defined on this face. The generic Clone refuses the key (nothing there keeps
    // the SVars); the ETB form reads it, so that one reason is dropped and the names are checked here instead.
    out.clone.unsupported.removeAll(QStringLiteral("param:Clone.AddSVars"));
    if (out.clone.gainThisAbility) {
        out.unsupported.append(QStringLiteral("etbcopy:param:Clone.GainThisAbility"));
    }
    if (line.has(QStringLiteral("AddSVars"))) {
        static const QRegularExpression name(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
        bool bad = false;
        for (const QString &part : line.param(QStringLiteral("AddSVars")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString svar = part.trimmed();
            if (!name.match(svar).hasMatch() || !face.svars.contains(svar)) {
                bad = true;
                break;
            }
            if (!out.clone.addSVars.contains(svar)) {
                out.clone.addSVars.append(svar);
            }
        }
        if (bad || out.clone.addSVars.isEmpty()) {
            out.unsupported.append(QStringLiteral("etbcopy:value:Clone.AddSVars"));
        }
    }
    for (const QString &reason : out.clone.unsupported) {
        out.unsupported.append(QStringLiteral("etbcopy:%1").arg(reason));
    }
    if (out.clone.choices.isEmpty() || !out.clone.defined.isEmpty() || !out.clone.validTgts.isEmpty() ||
        !out.clone.cloneTarget.isEmpty() || out.clone.duration != CopySpec::Duration::Permanent) {
        out.unsupported.append(QStringLiteral("etbcopy:shape"));
    }
    if (out.clone.optional) {
        out.optional = true;
    }
    return out;
}

} // namespace rules
