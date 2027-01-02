// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// PeekAndReveal: the support side. The resolve side is game/effects/peek_reveal_handler.cpp in the network library.
// Automated: the caster looks at the top N cards (N a number up to kMaxPeek) of their own library, or of each library
// `Defined$` names, in private, reveals them to everyone (`NoPeek$ True`), or both, and the cards can be remembered
// for the links after it. `RevealValid$` reveals (and remembers) only the matching cards, and `RevealOptional$ True`
// lets the caster keep their own hidden. `ValidTgts$` names the target players (each one's library) and
// `ImprintRevealed$ True` keeps the revealed cards on the source permanent (or in the resolve's memory when the
// source is a spell).

#include "../check_context.h"
#include "../count_expr.h"
#include "../effect_limits.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../target_spec.h"
#include "../valid_selector.h"
#include "effect_spec_cache.h"
#include "peek_reveal_spec.h"

namespace rules
{

PeekRevealSpec PeekRevealSpec::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    PeekRevealSpec spec;
    spec.hasPeekAmount = ability.has(QStringLiteral("PeekAmount"));
    if (spec.hasPeekAmount) {
        spec.peekAmountRaw = ability.param(QStringLiteral("PeekAmount")).trimmed();
        bool ok = false;
        const int n = spec.peekAmountRaw.toInt(&ok);
        if (ok) {
            spec.fixedPeekAmount = n;
        } else if (svars) {
            CountExpr expr = CountExpr::parseAmount(ability.param(QStringLiteral("PeekAmount")), *svars);
            spec.peekAmountComputedOk = expr.isSupported() && !expr.usesTarget();
            spec.peekAmountExpr = std::move(expr);
        }
    }

    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
    spec.definedOrYou = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    if (!spec.defined.isEmpty()) {
        spec.definedPlayer = PlayerSpec::parse(spec.defined);
    }

    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    spec.validTgtsRaw = ability.param(QStringLiteral("ValidTgts"));
    if (spec.hasValidTgts) {
        spec.validTgts = TargetSpec::parse(spec.validTgtsRaw);
    }

    spec.hasNoPeek = ability.has(QStringLiteral("NoPeek"));
    spec.noPeekRaw = ability.param(QStringLiteral("NoPeek")).trimmed();
    spec.noPeekFlag = ability.flag(QStringLiteral("NoPeek"));

    spec.hasNoReveal = ability.has(QStringLiteral("NoReveal"));
    spec.noRevealRaw = ability.param(QStringLiteral("NoReveal")).trimmed();
    spec.noRevealFlag = ability.flag(QStringLiteral("NoReveal"));

    spec.hasRememberPeeked = ability.has(QStringLiteral("RememberPeeked"));
    spec.rememberPeekedRaw = ability.param(QStringLiteral("RememberPeeked")).trimmed();
    spec.rememberPeekedFlag = ability.flag(QStringLiteral("RememberPeeked"));

    spec.hasRememberRevealed = ability.has(QStringLiteral("RememberRevealed"));
    spec.rememberRevealedRaw = ability.param(QStringLiteral("RememberRevealed")).trimmed();
    spec.rememberRevealedFlag = ability.flag(QStringLiteral("RememberRevealed"));

    spec.hasRevealOptional = ability.has(QStringLiteral("RevealOptional"));
    spec.revealOptionalRaw = ability.param(QStringLiteral("RevealOptional")).trimmed();
    spec.revealOptionalFlag = ability.flag(QStringLiteral("RevealOptional"));

    spec.hasImprintRevealed = ability.has(QStringLiteral("ImprintRevealed"));
    spec.imprintRevealedRaw = ability.param(QStringLiteral("ImprintRevealed")).trimmed();
    spec.imprintRevealedFlag = ability.flag(QStringLiteral("ImprintRevealed"));

    spec.hasRevealValid = ability.has(QStringLiteral("RevealValid"));
    spec.revealValidRaw = ability.param(QStringLiteral("RevealValid")).trimmed();
    if (spec.hasRevealValid) {
        spec.revealValidSelector = ValidSelector::parse(spec.revealValidRaw);
    }
    return spec;
}

std::shared_ptr<const PeekRevealSpec> PeekRevealSpec::cached(const ScriptAbility &ability,
                                                             const QMap<QString, QString> *svars)
{
    return detail::cachedLinkSpecWithSVars<PeekRevealSpec>(
        ability, svars, false, [](const ScriptAbility &item, const QMap<QString, QString> *map, bool) {
            return PeekRevealSpec::parse(item, map);
        });
}

namespace
{

QStringList checkPeekAndReveal(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"PeekAmount",       "NoPeek",         "NoReveal",    "RememberPeeked",
                                          "RememberRevealed", "Defined",        "RevealValid", "RevealOptional",
                                          "ValidTgts",        "ImprintRevealed"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const std::shared_ptr<const PeekRevealSpec> spec = PeekRevealSpec::cached(ability, svars);
    if (spec->hasPeekAmount) {
        if (!spec->fixedPeekAmount && spec->peekAmountComputedOk) {
            // computed: the resolver judges it
        } else if (!spec->fixedPeekAmount || *spec->fixedPeekAmount < 1) {
            reasons.append(QStringLiteral("expr:PeekAndReveal.PeekAmount"));
        } else if (*spec->fixedPeekAmount > kMaxPeek) {
            reasons.append(QStringLiteral("cap:PeekAndReveal.PeekAmount"));
        }
    }
    // Which players Defined$ may name (and in which trigger) is checkLinkParams' business. The "may reveal" question
    // is only asked of the caster about their own library.
    if (spec->definedOrYou != QLatin1String("You") && spec->revealOptionalRaw == QLatin1String("True")) {
        reasons.append(QStringLiteral("param:PeekAndReveal.Defined"));
    }
    // A target is one player (`ValidTgts$ Player` / `Opponent`) whose library is looked at; it replaces Defined$, and
    // the "may reveal" question is only asked about the caster's own library. Card targets stay manual.
    if (spec->hasValidTgts) {
        if (spec->validTgts.players == TargetSpec::None || !spec->validTgts.cardTerms.isEmpty() ||
            !spec->validTgts.isSupported()) {
            reasons.append(QStringLiteral("valid:%1").arg(spec->validTgtsRaw));
        }
        if (spec->hasDefined) {
            // Defined$ may name the libraries looked at too, beside the target that looks
            // (Phyrexian Portal: "target opponent looks at the top ten cards of your library"; Keen Duelist:
            // "you and target opponent each reveal"). The handler reads it in place of the target when it
            // names players; another form stays manual.
            if (!spec->definedPlayer.namesOnePlayer()) {
                reasons.append(QStringLiteral("param:PeekAndReveal.Defined"));
            }
        }
        if (spec->revealOptionalRaw == QLatin1String("True")) {
            reasons.append(QStringLiteral("param:PeekAndReveal.RevealOptional"));
        }
    }
    auto checkBool = [&](const char *key, bool present, const QString &raw) {
        if (present && raw != QLatin1String("True") && raw != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:PeekAndReveal.%1").arg(QLatin1String(key)));
        }
    };
    checkBool("NoPeek", spec->hasNoPeek, spec->noPeekRaw);
    checkBool("NoReveal", spec->hasNoReveal, spec->noRevealRaw);
    checkBool("RememberPeeked", spec->hasRememberPeeked, spec->rememberPeekedRaw);
    checkBool("RememberRevealed", spec->hasRememberRevealed, spec->rememberRevealedRaw);
    checkBool("RevealOptional", spec->hasRevealOptional, spec->revealOptionalRaw);
    checkBool("ImprintRevealed", spec->hasImprintRevealed, spec->imprintRevealedRaw);
    if (spec->hasRevealValid) {
        for (const QString &part : spec->revealValidSelector.unsupported) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    }
    // ImprintRevealed$ keeps the revealed cards on the source permanent, or in the resolve's memory when the source
    // is a spell (no permanent to keep them on).
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerPeekAndRevealChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkPeekAndReveal);
    check.definedNamesPlayers = true; // Defined$ names players; a damaged permanent is no player
    registry.add(QStringLiteral("PeekAndReveal"), check);
}

} // namespace rules
