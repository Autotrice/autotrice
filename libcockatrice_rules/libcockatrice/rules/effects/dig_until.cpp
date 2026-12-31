// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// DigUntil: the support side. The resolve side is game/effects/dig_until_handler.cpp in the network library.
// The caster, each player or each opponent (`Defined$`) reveals cards from the top of their own library until one
// matches `Valid$`; that card goes to the hand, the battlefield (tapped with `Tapped$ True`), exile, the graveyard or
// the library (`FoundLibraryPosition$ 0`, the top), and the other revealed cards go to the bottom of the library (in a
// random order when the script says so, otherwise in an order that player picks), the graveyard, exile or hand;
// `RevealedLibraryPosition$ 0` puts them on top instead, in that same order, the
// first card being the topmost. A card that says "reveal" shows its cards to everyone, so these cards are
// public. `ValidTgts$ Player|Opponent` digs a targeted player's library; `Shuffle$ True` shuffles it afterwards (no
// undo). `GainControl$ True` puts the found card onto the caster's battlefield, whoever's library it came from; only
// the battlefield can change controllers, so it needs `FoundDestination$ Battlefield`. `RememberFound$` /
// `RememberRevealed$` feed `Defined$ Remembered`. `Amount$ N` (a literal) digs until N cards match. `ImprintFound$` /
// `ImprintRevealed$` keep those cards on the source permanent (or in the resolve's memory when it is a spell);
// `NoMoveRevealed$ True` leaves the revealed cards where they are (the found card too without a `FoundDestination$`);
// `OptionalFoundMove$ True` asks the
// caster whether the found card moves (a declined one goes with the rest); `ForgetOtherRemembered$ True` clears the
// remembered cards first. Trigger-named players and the other destinations stay manual and report `param:` / `dig:`
// reasons.

#include "../chain_reads.h"
#include "../check_context.h"
#include "../count_expr.h"
#include "../effect_registry.h"
#include "../refusal_reason.h"
#include "../target_spec.h"
#include "../valid_selector.h"
#include "../zone_move_spec.h"

#include <QSet>

namespace rules
{

namespace
{

QStringList checkDigUntil(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Valid",
                                          "ValidDescription",
                                          "FoundDestination",
                                          "FoundLibraryPosition",
                                          "RevealedDestination",
                                          "RevealedLibraryPosition",
                                          "RevealRandomOrder",
                                          "RememberFound",
                                          "RememberRevealed",
                                          "Amount",
                                          "Defined",
                                          "Tapped",
                                          "Attacking",
                                          "ValidTgts",
                                          "Shuffle",
                                          "GainControl",
                                          "ImprintFound",
                                          "ImprintRevealed",
                                          "NoMoveRevealed",
                                          "ForgetOtherRemembered",
                                          "OptionalFoundMove",
                                          "OptionalNoDestination",
                                          "MinTotalCMC",
                                          "MaxRevealed",
                                          "NoMoveFound",
                                          "NoneFoundDestination",
                                          "NoneFoundLibraryPosition",
                                          "ShuffleCondition"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    // The generic check doesn't know DigUntil reads a computed Amount$; the amount check below decides.
    settle(reasons, RefusalReason::expr(QStringLiteral("DigUntil"), QStringLiteral("Amount")));
    // DIG-VALIDTGTS: `ValidTgts$ Player|Opponent` names the player whose library is dug (instead of Defined$); it
    // can't also name cards or sit beside a Defined$. DIG-SHUFFLE: `Shuffle$ True` shuffles that library afterwards.
    if (ability.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec tgts = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        if (tgts.players == TargetSpec::None || tgts.hasCards || tgts.activeOnly) {
            reasons.append(QStringLiteral("param:DigUntil.ValidTgts"));
        }
        if (ability.has(QStringLiteral("Defined"))) {
            reasons.append(QStringLiteral("param:DigUntil.ValidTgts"));
        }
    }
    if (ability.has(QStringLiteral("Shuffle")) &&
        ability.param(QStringLiteral("Shuffle")).trimmed() != QLatin1String("True") &&
        ability.param(QStringLiteral("Shuffle")).trimmed() != QLatin1String("False")) {
        reasons.append(QStringLiteral("param:DigUntil.Shuffle"));
    }
    // Defined$ is checked by checkLinkParams against PlayerSpec / RepeatEach / Enchanted* / ChosenPlayer; any form
    // that failed there (unsupported, or a trigger/target-scoped form checked without its scope) keeps `dig:player`
    // until checkAbilityLink clears it when the scope supplies that player.
    const QString defined = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    if (reasons.contains(QStringLiteral("defined:DigUntil.") + defined)) {
        reasons.append(QStringLiteral("dig:player"));
    }
    if (ability.has(QStringLiteral("Amount"))) {
        // DIG-AMOUNT: a literal count of matching cards to find (the dig stops at the Nth match).
        // W22-13: an amount the server works out when the DigUntil resolves (`X`, `MassX`, `Count$...`) is read
        // like Scry's; zero or less then digs nothing. A literal below 1 stays manual.
        bool ok = false;
        const int amount = ability.param(QStringLiteral("Amount")).trimmed().toInt(&ok);
        if (ok) {
            if (amount < 1) {
                reasons.append(QStringLiteral("dig:amount"));
            }
        } else {
            const CountExpr num =
                svars ? CountExpr::parseAmount(ability.param(QStringLiteral("Amount")), *svars) : CountExpr();
            if (!num.isSupported() || num.usesTarget() || num.usesTriggerLifeAmount() ||
                num.usesTriggerDamageAmount() || num.usesTriggerAmount() || num.usesTriggeredCard()) {
                reasons.append(QStringLiteral("dig:amount"));
            }
        }
    }
    if (ability.has(QStringLiteral("Valid"))) {
        for (const QString &part : ValidSelector::unsupportedWithSVars(ability.param(QStringLiteral("Valid")), svars)) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    }
    // DIG-DESTINATIONS: the server moves the found card to any of its zones (dig_until_handler's zoneOf): the hand,
    // the battlefield, exile, the graveyard, or the library, where a card goes on top.
    const QString found = ability.param(QStringLiteral("FoundDestination"), QStringLiteral("Hand")).trimmed();
    static const QSet<QString> foundTo = {"Hand", "Battlefield", "Exile", "Graveyard", "Library"};
    if (!foundTo.contains(found)) {
        reasons.append(QStringLiteral("dig:found-destination"));
    }
    // FoundLibraryPosition$ places the found card in the library; the server only puts it on top (0).
    if (ability.has(QStringLiteral("FoundLibraryPosition"))) {
        const QString position = ability.param(QStringLiteral("FoundLibraryPosition")).trimmed();
        if (found != QLatin1String("Library") || position != QLatin1String("0")) {
            reasons.append(QStringLiteral("param:DigUntil.FoundLibraryPosition"));
        }
    }
    if (ability.has(QStringLiteral("Tapped")) &&
        (ability.param(QStringLiteral("Tapped")).trimmed() != QLatin1String("True") ||
         found != QLatin1String("Battlefield"))) {
        reasons.append(QStringLiteral("param:DigUntil.Tapped"));
    }
    if (ability.has(QStringLiteral("Attacking")) &&
        (ability.param(QStringLiteral("Attacking")).trimmed() != QLatin1String("True") ||
         found != QLatin1String("Battlefield"))) {
        reasons.append(QStringLiteral("param:DigUntil.Attacking"));
    }
    reasons.append(gainControlReasons(ability, found, QStringLiteral("DigUntil"), GainControlForms::TrueOnly));
    // OptionalNoDestination$: where a found card the caster declines to move goes; only with OptionalFoundMove$ True,
    // and to the hand, graveyard or exile of the dug library's owner (no control change).
    if (ability.has(QStringLiteral("OptionalNoDestination"))) {
        const QString none = ability.param(QStringLiteral("OptionalNoDestination")).trimmed();
        if (ability.param(QStringLiteral("OptionalFoundMove")).trimmed() != QLatin1String("True") ||
            ability.has(QStringLiteral("GainControl")) ||
            (none != QLatin1String("Hand") && none != QLatin1String("Graveyard") && none != QLatin1String("Exile"))) {
            reasons.append(QStringLiteral("param:DigUntil.OptionalNoDestination"));
        }
    }
    const QString rest = ability.param(QStringLiteral("RevealedDestination"), QStringLiteral("Library")).trimmed();
    static const QSet<QString> restTo = {"Library", "Graveyard", "Exile", "Hand"};
    if (!restTo.contains(rest)) {
        reasons.append(QStringLiteral("dig:revealed-destination"));
    }
    if (rest == QLatin1String("Library")) {
        const QString position =
            ability.param(QStringLiteral("RevealedLibraryPosition"), QStringLiteral("-1")).trimmed();
        if (position != QLatin1String("-1") && position != QLatin1String("0")) {
            reasons.append(QStringLiteral("dig:library-position")); // only the top and the bottom
        }
    }
    for (const QString &key :
         {QStringLiteral("RevealRandomOrder"), QStringLiteral("RememberFound"), QStringLiteral("RememberRevealed"),
          QStringLiteral("ImprintFound"), QStringLiteral("ImprintRevealed"), QStringLiteral("NoMoveRevealed"),
          QStringLiteral("ForgetOtherRemembered"), QStringLiteral("OptionalFoundMove"),
          QStringLiteral("NoMoveFound")}) {
        if (ability.has(key) && ability.param(key).trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:DigUntil.") + key);
        }
    }
    // MinTotalCMC$ / MaxRevealed$ are amounts the handler reads through amountOf (the same forms as Amount$).
    auto amountReadable = [&](const QString &key) {
        bool ok = false;
        const int value = ability.param(key).trimmed().toInt(&ok);
        if (ok) {
            return value >= 1;
        }
        const CountExpr num = svars ? CountExpr::parseAmount(ability.param(key), *svars) : CountExpr();
        return num.isSupported() && !num.usesTarget() && !num.usesTriggerLifeAmount() &&
               !num.usesTriggerDamageAmount() && !num.usesTriggerAmount() && !num.usesTriggeredCard();
    };
    for (const char *key : {"MinTotalCMC", "MaxRevealed"}) {
        const QString name = QLatin1String(key);
        if (ability.has(name) && !amountReadable(name)) {
            reasons.append(QStringLiteral("param:DigUntil.") + name);
        }
    }
    // NoneFoundDestination$ / NoneFoundLibraryPosition$ say where the revealed cards go when no card matched.
    if (ability.has(QStringLiteral("NoneFoundDestination")) &&
        !restTo.contains(ability.param(QStringLiteral("NoneFoundDestination")).trimmed())) {
        reasons.append(QStringLiteral("param:DigUntil.NoneFoundDestination"));
    }
    if (ability.has(QStringLiteral("NoneFoundLibraryPosition"))) {
        const QString position = ability.param(QStringLiteral("NoneFoundLibraryPosition")).trimmed();
        if (position != QLatin1String("0") && position != QLatin1String("-1")) {
            reasons.append(QStringLiteral("param:DigUntil.NoneFoundLibraryPosition"));
        }
    }
    // ShuffleCondition$ NoneFound shuffles only when the dig found nothing.
    if (ability.has(QStringLiteral("ShuffleCondition")) &&
        ability.param(QStringLiteral("ShuffleCondition")).trimmed() != QLatin1String("NoneFound")) {
        reasons.append(QStringLiteral("param:DigUntil.ShuffleCondition"));
    }
    return reasons;
}

} // namespace

void registerDigUntilChecks(EffectRegistry &registry)
{
    EffectCheck dig;
    dig.check = inContext(listCheck(checkDigUntil), detail::settleLibraryPlayer);
    dig.changesHand = true;
    dig.changesBoard = true;
    registry.add(QStringLiteral("DigUntil"), dig);
}

} // namespace rules
