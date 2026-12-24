// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// RearrangeTopOfLibrary and RevealHand: the support side. The resolve side is game/effects/reveal_look_handler.cpp in
// the network library.
// RearrangeTopOfLibrary: the caster looks at the top N cards (a number up to kMaxLook) of their own library or a
// targeted player's (`Defined$`, default You) and puts them back in any order, optionally shuffling instead
// (`MayShuffle$ True`). Having another player do the rearranging (`RearrangePlayer$`) stays manual and reports
// `param:RearrangeTopOfLibrary.RearrangePlayer`. RevealHand: the named players show their whole hand to everyone, or
// (`Look$ True`) only to the caster, and the cards can be remembered for the links after it. Imprinting, remembering
// or the targeted players (`RememberRevealedPlayer$`, `RememberTargets$`) for `Defined$ Remembered`, and `Optional$
// True` lets the caster decline (the resolver's confirm). Imprinting and the unless payment stay manual and report
// `param:RevealHand.<key>`.
// Reveal: the named player (default the controller) picks cards from their hand that match `RevealValid$` (any card
// without it) and shows them to everyone: `NumCards$` of them (default 1), `AnyNumber$ True` (none up to all),
// `Optional$ True` (none or the number) or `RevealAll$ True` (every match, nobody chooses). `Random$ True` has the
// server pick the `NumCards$` instead; combined with one of those three it stays manual. `RememberRevealed$ True`
// remembers them. `RevealDefined$` shows the cards a Defined set names wherever they are and `RevealAllValid$` every
// card of the named player matching a selector; the other options stay manual and report `param:Reveal.<key>`.

#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../target_spec.h"
#include "../valid_selector.h"

namespace rules
{

namespace
{

/// The most cards one look may cover (design approach, principle 8); a larger N stays manual.
constexpr int kMaxRearrange = 20;

QStringList checkRearrange(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"NumCards", "Defined", "ValidTgts", "MayShuffle"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    bool ok = false;
    const int n = ability.param(QStringLiteral("NumCards")).trimmed().toInt(&ok);
    // A count the server works out when the effect resolves (`X`, `Count$...`) is checked against the cap then.
    const CountExpr expr =
        (!ok && svars) ? CountExpr::parseAmount(ability.param(QStringLiteral("NumCards")), *svars) : CountExpr();
    if (!ok && expr.isSupported() && !expr.usesTarget()) {
        // computed at resolve time
    } else if (!ok || n < 1) {
        reasons.append(QStringLiteral("expr:RearrangeTopOfLibrary.NumCards"));
    } else if (n > kMaxRearrange) {
        reasons.append(QStringLiteral("cap:RearrangeTopOfLibrary.NumCards"));
    }
    // A1: with neither ValidTgts$ nor Defined$ the player is Defined$ You, as the resolver reads it.
    const QString shuffle = ability.param(QStringLiteral("MayShuffle")).trimmed();
    if (ability.has(QStringLiteral("MayShuffle")) && shuffle != QLatin1String("True") &&
        shuffle != QLatin1String("False")) {
        reasons.append(QStringLiteral("param:RearrangeTopOfLibrary.MayShuffle"));
    }
    reasons.removeDuplicates();
    return reasons;
}

QStringList checkRevealHand(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Defined",
                                          "ValidTgts",
                                          "Look",
                                          "RememberRevealed",
                                          "IsCurse",
                                          "Optional",
                                          "RememberTargets",
                                          "RememberRevealedPlayer",
                                          "ImprintRevealed"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    // A1: with neither ValidTgts$ nor Defined$ the player is Defined$ You, as the resolver reads it.
    for (const char *key : {"Look", "RememberRevealed", "IsCurse", "Optional", "RememberTargets",
                            "RememberRevealedPlayer", "ImprintRevealed"}) {
        const QString v = ability.param(QLatin1String(key)).trimmed();
        if (ability.has(QLatin1String(key)) && v != QLatin1String("True") && v != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:RevealHand.%1").arg(QLatin1String(key)));
        }
    }
    // The common parameters the server would otherwise skip over: the reveal can't be filtered by hand.
    for (const char *key : {"RevealType", "PlayerTurn"}) {
        if (ability.has(QLatin1String(key))) {
            reasons.append(QStringLiteral("param:RevealHand.%1").arg(QLatin1String(key)));
        }
    }
    // Forge's RememberRevealedPlayer / RememberTargets / Optional / UnlessCost fall outside `allowed`.
    reasons.removeDuplicates();
    return reasons;
}

QStringList checkReveal(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    // PayerIsYou$: an unless payment link, where "you" in RevealValid$ is the payer (CR 118.3).
    static const QSet<QString> allowed = {"Defined",  "ValidTgts", "RevealValid", "RevealDefined",    "RevealAllValid",
                                          "NumCards", "AnyNumber", "RevealAll",   "RememberRevealed", "Optional",
                                          "IsCurse",  "Random",    "PayerIsYou"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    for (const char *key :
         {"AnyNumber", "RevealAll", "RememberRevealed", "Optional", "IsCurse", "Random", "PayerIsYou"}) {
        const QString v = ability.param(QLatin1String(key)).trimmed();
        if (ability.has(QLatin1String(key)) && v != QLatin1String("True") && v != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:Reveal.%1").arg(QLatin1String(key)));
        }
    }
    // A random pick is exactly NumCards$ cards: "any number", "all" or "you may" at random has no rule here, and
    // neither has a random pick of a Defined or AllValid set (Forge ignores them then).
    if (ability.param(QStringLiteral("Random")).trimmed() == QLatin1String("True")) {
        for (const char *key : {"AnyNumber", "RevealAll", "Optional"}) {
            if (ability.param(QLatin1String(key)).trimmed() == QLatin1String("True")) {
                reasons.append(QStringLiteral("param:Reveal.Random"));
            }
        }
        if (ability.has(QStringLiteral("RevealDefined")) || ability.has(QStringLiteral("RevealAllValid"))) {
            reasons.append(QStringLiteral("param:Reveal.Random"));
        }
    }
    if (ability.has(QStringLiteral("NumCards"))) {
        bool ok = false;
        const int n = ability.param(QStringLiteral("NumCards")).trimmed().toInt(&ok);
        const CountExpr expr =
            (!ok && svars) ? CountExpr::parseAmount(ability.param(QStringLiteral("NumCards")), *svars) : CountExpr();
        if (!(ok && n >= 1) && !(expr.isSupported() && !expr.usesTarget())) {
            reasons.append(QStringLiteral("expr:Reveal.NumCards"));
        }
    }
    // RevealDefined$ names cards, not a player: only the forms the shared Defined reader answers are read.
    if (ability.has(QStringLiteral("RevealDefined"))) {
        const DefinedSpec defined = DefinedSpec::parse(ability.param(QStringLiteral("RevealDefined")));
        if (!defined.reasons(QStringLiteral("Reveal"), false).isEmpty()) {
            reasons.append(QStringLiteral("param:Reveal.RevealDefined"));
        }
    }
    // RevealAllValid$ is a card selector the server evaluates for the named player's cards.
    if (ability.has(QStringLiteral("RevealAllValid"))) {
        if (!ValidSelector::parse(ability.param(QStringLiteral("RevealAllValid"))).isSupported()) {
            reasons.append(QStringLiteral("param:Reveal.RevealAllValid"));
        }
    }
    // Forge's RevealToAll, RevealTitle, PlayerTurn, OptionalDecider and BecomeStartingPlayer fall outside `allowed`.
    reasons.removeDuplicates();
    return reasons;
}

/// LookAt: the caster looks at cards privately, nothing moves. `ValidTgts$` names one card (a face-down creature)
/// and `Defined$` a card set the shared Defined reader finds (a hand, the top card of a library, face-down creatures).
/// Showing more than the cards themselves (ShowManaCost, ...) stays manual.
QStringList checkLookAt(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Defined", "ValidTgts", "TgtPrompt", "TargetMin", "TargetMax"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        if (spec.players != TargetSpec::None || spec.cardTerms.isEmpty() || !spec.isSupported()) {
            reasons.append(QStringLiteral("targets:LookAt"));
        }
        if (ability.has(QStringLiteral("Defined"))) {
            reasons.append(QStringLiteral("param:LookAt.Defined"));
        }
    } else {
        // No Defined$ is Forge's `Defined$ You`: a player, not cards, so the Defined reader refuses it.
        const QString raw = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
        const DefinedSpec defined = DefinedSpec::parse(raw);
        // checkLinkParams refuses a card-valued Defined$ for APIs it doesn't know read cards; this family does.
        reasons.removeAll(QStringLiteral("defined:%1.%2").arg(ability.api, raw));
        if (defined.kind == DefinedSpec::ValidZone) {
            // A hand or library set: the reader finds it in that zone, so only its selector has to be understood.
            for (const QString &part : defined.selectorErrors) {
                reasons.append(QStringLiteral("valid:") + part);
            }
        } else {
            reasons.append(defined.reasons(QStringLiteral("LookAt"), true));
        }
    }
    reasons.removeDuplicates();
    return reasons;
}

/// ReorderZone: puts a public zone (the graveyard) into a new order, chosen (`Random$ False`) or shuffled
/// (`Random$ True`). The player whose zone it is must be `You`; a hidden zone and another player stay manual.
QStringList checkReorderZone(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Zone", "Defined", "Random"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.param(QStringLiteral("Zone")).trimmed() != QLatin1String("Graveyard")) {
        reasons.append(QStringLiteral("param:ReorderZone.Zone"));
    }
    if (ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed() != QLatin1String("You")) {
        reasons.append(QStringLiteral("param:ReorderZone.Defined"));
    }
    const QString random = ability.param(QStringLiteral("Random")).trimmed();
    if (ability.has(QStringLiteral("Random")) && random != QLatin1String("True") && random != QLatin1String("False")) {
        reasons.append(QStringLiteral("param:ReorderZone.Random"));
    }
    reasons.removeDuplicates();
    return reasons;
}
} // namespace

void registerRearrangeTopChecks(EffectRegistry &registry)
{
    EffectCheck rearrange;
    rearrange.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkRearrange(ability, playerChosen, nullptr);
    };
    rearrange.checkWithSvars = checkRearrange;
    registry.add(QStringLiteral("RearrangeTopOfLibrary"), rearrange);
    EffectCheck reveal;
    reveal.check = checkRevealHand;
    reveal.definedNamesPlayers = true; // #2283: Defined$ names players; a damaged permanent is no player
    registry.add(QStringLiteral("RevealHand"), reveal);
    EffectCheck revealCards;
    revealCards.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkReveal(ability, playerChosen, nullptr);
    };
    revealCards.checkWithSvars = checkReveal;
    registry.add(QStringLiteral("Reveal"), revealCards);
    EffectCheck look;
    look.check = checkLookAt;
    registry.add(QStringLiteral("LookAt"), look);
    EffectCheck reorder;
    reorder.check = checkReorderZone;
    registry.add(QStringLiteral("ReorderZone"), reorder);
}

} // namespace rules
