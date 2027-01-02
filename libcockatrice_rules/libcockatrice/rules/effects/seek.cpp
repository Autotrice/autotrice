// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Seek: the support side. The resolve side is game/effects/seek_handler.cpp in the network library.
// The caster puts Num (default 1) random cards from their own library that match `Type$` into their hand. Only the
// shape is automated: an integer (or X) amount, one selector the server can read (`Type$`), or a `Types$` list that
// seeks Num cards for each of its comma-separated selectors, and `RememberFound$`. Another player's library and
// `DefinedCards$` stay manual.

#include "../chain_reads.h"
#include "../check_context.h"
#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../valid_selector.h"
#include "effect_spec_cache.h"
#include "seek_make_card.h"
#include "seek_spec.h"

namespace rules
{

SeekSpec SeekSpec::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    SeekSpec spec;
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    spec.defined = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    spec.definedRaw = ability.param(QStringLiteral("Defined")).trimmed();
    spec.hasDefinedCards = ability.has(QStringLiteral("DefinedCards"));
    if (spec.hasDefinedCards) {
        spec.definedCardsTopN = topNOfLibraryCount(ability.param(QStringLiteral("DefinedCards")));
    }
    spec.hasNum = ability.has(QStringLiteral("Num"));
    if (spec.hasNum) {
        spec.numRaw = ability.param(QStringLiteral("Num")).trimmed();
        bool ok = false;
        const int n = spec.numRaw.toInt(&ok);
        if (ok) {
            spec.fixedNum = n;
        }
        // An SVar name (`X`, `Y`, ...) the count parser reads is as good as `X`.
        const bool computable =
            svars && svars->contains(spec.numRaw) && CountExpr::parseAmount(spec.numRaw, *svars).isSupported();
        spec.numSupported = (ok && n >= 1 && n <= 100) || computable;
    }
    spec.hasType = ability.has(QStringLiteral("Type"));
    spec.typeOrCard = ability.param(QStringLiteral("Type"), QStringLiteral("Card"));
    spec.hasTypes = ability.has(QStringLiteral("Types"));
    if (spec.hasTypes) {
        spec.typesRaw = ability.param(QStringLiteral("Types"));
        spec.typesList = seekTypesList(spec.typesRaw);
    }
    spec.rememberFound = ability.param(QStringLiteral("RememberFound")).trimmed() == QLatin1String("True");
    return spec;
}

std::shared_ptr<const SeekSpec> SeekSpec::cached(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    return detail::cachedLinkSpecWithSVars<SeekSpec>(
        ability, svars, false,
        [](const ScriptAbility &item, const QMap<QString, QString> *map, bool) { return SeekSpec::parse(item, map); });
}

namespace
{

QStringList checkSeek(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Num", "Type", "Types", "RememberFound", "Defined", "DefinedCards"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const std::shared_ptr<const SeekSpec> spec = SeekSpec::cached(ability, svars);
    if (spec->hasValidTgts) {
        reasons.append(QStringLiteral("targets:Seek"));
    }
    if (spec->defined != QLatin1String("You")) {
        reasons.append(QStringLiteral("seek:player"));
    }
    if (spec->hasDefinedCards && spec->definedCardsTopN == 0) {
        reasons.append(QStringLiteral("param:Seek.DefinedCards"));
    }
    if (spec->hasNum && !spec->numSupported) {
        reasons.append(QStringLiteral("expr:Seek.Num"));
    }
    if (spec->hasType) {
        for (const QString &part : ValidSelector::unsupportedWithSVars(spec->typeOrCard, svars)) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    }
    if (spec->hasTypes) {
        if (spec->hasType) {
            reasons.append(QStringLiteral("seek:types+type"));
        }
        for (const QString &part : spec->typesList) {
            for (const QString &bad : ValidSelector::unsupportedWithSVars(part, svars)) {
                reasons.append(QStringLiteral("valid:") + bad);
            }
        }
    }
    return reasons;
}

} // namespace

namespace
{
/// Seek from an earlier target's player's library.
bool seekAnswers(const CheckContext &context, const RefusalReason &reason)
{
    if (reason.category != RefusalReason::Category::Other || reason.detail != QLatin1String("seek:player")) {
        return false;
    }
    const ScriptAbility &ability = context.ability;
    // A Seek reads the earlier target's player's library (seek_handler), so its player reason goes
    // for the forms the handler resolves (Defined$ Targeted / ParentTarget / TargetedController).
    if (context.hasTarget && !ability.has(QStringLiteral("ValidTgts"))) {
        const QString who = ability.param(QStringLiteral("Defined")).trimmed();
        return who == QLatin1String("Targeted") || who == QLatin1String("ParentTarget") ||
               who == QLatin1String("TargetedController");
    }
    return false;
}
} // namespace

void registerSeekChecks(EffectRegistry &registry)
{
    EffectCheck seek;
    seek.check = inContext(listCheck(checkSeek), {}, seekAnswers);
    seek.changesHand = true;
    seek.definedNamesPlayers = true; // Defined$ names players; a damaged permanent is no player
    registry.add(QStringLiteral("Seek"), seek);
}

} // namespace rules
