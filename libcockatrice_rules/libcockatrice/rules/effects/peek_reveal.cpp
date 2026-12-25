// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// PeekAndReveal: the support side. The resolve side is game/effects/peek_reveal_handler.cpp in the network library.
// Automated: the caster looks at the top N cards (N a number up to kMaxPeek) of their own library, or of each library
// `Defined$` names, in private, reveals them to everyone (`NoPeek$ True`), or both, and the cards can be remembered
// for the links after it. `RevealValid$` reveals (and remembers) only the matching cards, and `RevealOptional$ True`
// lets the caster keep their own hidden. `ValidTgts$` names the target players (each one's library) and
// `ImprintRevealed$ True` keeps the revealed cards on the source permanent (or in the resolve's memory when the
// source is a spell).

#include "../count_expr.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../target_spec.h"
#include "../valid_selector.h"

namespace rules
{

namespace
{

/// The most cards one look may cover (design approach, principle 8); a larger N stays manual.
constexpr int kMaxPeek = 20;

QStringList checkPeekAndReveal(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"PeekAmount",       "NoPeek",         "NoReveal",    "RememberPeeked",
                                          "RememberRevealed", "Defined",        "RevealValid", "RevealOptional",
                                          "ValidTgts",        "ImprintRevealed"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (ability.has(QStringLiteral("PeekAmount"))) {
        bool ok = false;
        const int n = ability.param(QStringLiteral("PeekAmount")).trimmed().toInt(&ok);
        // An amount the server counts when the effect resolves (`X`, `Count$...`) is checked against the cap then; a
        // count it can't read (or one that reads a target) stays manual, as unknown is never 0. A trigger value it
        // reads (`X` is the triggering spell's mana value for Sunbird's Invocation) is worked out by the resolver,
        // which refuses the effect when the trigger has no such value.
        const CountExpr computed =
            (!ok && svars) ? CountExpr::parseAmount(ability.param(QStringLiteral("PeekAmount")), *svars) : CountExpr();
        if (!ok && computed.isSupported() && !computed.usesTarget()) {
            // computed: the resolver judges it
        } else if (!ok || n < 1) {
            reasons.append(QStringLiteral("expr:PeekAndReveal.PeekAmount"));
        } else if (n > kMaxPeek) {
            reasons.append(QStringLiteral("cap:PeekAndReveal.PeekAmount"));
        }
    }
    // Which players Defined$ may name (and in which trigger) is checkLinkParams' business. The "may reveal" question
    // is only asked of the caster about their own library.
    const QString who = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    if (who != QLatin1String("You") &&
        ability.param(QStringLiteral("RevealOptional")).trimmed() == QLatin1String("True")) {
        reasons.append(QStringLiteral("param:PeekAndReveal.Defined"));
    }
    // A target is one player (`ValidTgts$ Player` / `Opponent`) whose library is looked at; it replaces Defined$, and
    // the "may reveal" question is only asked about the caster's own library. Card targets stay manual.
    if (ability.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        if (spec.players == TargetSpec::None || !spec.cardTerms.isEmpty() || !spec.isSupported()) {
            reasons.append(QStringLiteral("valid:%1").arg(ability.param(QStringLiteral("ValidTgts"))));
        }
        if (ability.has(QStringLiteral("Defined"))) {
            // ACTING-PLAYER: Defined$ may name the libraries looked at too, beside the target that looks
            // (Phyrexian Portal: "target opponent looks at the top ten cards of your library"; Keen Duelist:
            // "you and target opponent each reveal"). The handler reads it in place of the target when it
            // names players; another form stays manual.
            const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
            if (!PlayerSpec::parse(defined).namesOnePlayer()) {
                reasons.append(QStringLiteral("param:PeekAndReveal.Defined"));
            }
        }
        if (ability.param(QStringLiteral("RevealOptional")).trimmed() == QLatin1String("True")) {
            reasons.append(QStringLiteral("param:PeekAndReveal.RevealOptional"));
        }
    }
    for (const char *key :
         {"NoPeek", "NoReveal", "RememberPeeked", "RememberRevealed", "RevealOptional", "ImprintRevealed"}) {
        const QString v = ability.param(QLatin1String(key)).trimmed();
        if (ability.has(QLatin1String(key)) && v != QLatin1String("True") && v != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:PeekAndReveal.%1").arg(QLatin1String(key)));
        }
    }
    if (ability.has(QStringLiteral("RevealValid"))) {
        for (const QString &part : ValidSelector::parse(ability.param(QStringLiteral("RevealValid"))).unsupported) {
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
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkPeekAndReveal(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkPeekAndReveal;
    check.definedNamesPlayers = true; // #2283: Defined$ names players; a damaged permanent is no player
    registry.add(QStringLiteral("PeekAndReveal"), check);
}

} // namespace rules
