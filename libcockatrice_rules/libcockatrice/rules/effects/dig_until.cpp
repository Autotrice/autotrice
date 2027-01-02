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
#include "dig_until_spec.h"
#include "effect_spec_cache.h"

#include <QSet>

namespace rules
{

DigUntilSpec DigUntilSpec::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    DigUntilSpec spec;
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    spec.validTgtsRaw = ability.param(QStringLiteral("ValidTgts"));

    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    spec.definedRaw = ability.param(QStringLiteral("Defined"));
    spec.defined = spec.definedRaw.trimmed();
    spec.definedOrYou = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();

    spec.hasValid = ability.has(QStringLiteral("Valid"));
    spec.validOrCard = ability.param(QStringLiteral("Valid"), QStringLiteral("Card")).trimmed();

    spec.hasFoundDestination = ability.has(QStringLiteral("FoundDestination"));
    spec.foundDestination = ability.param(QStringLiteral("FoundDestination"), QStringLiteral("Hand")).trimmed();

    spec.hasFoundLibraryPosition = ability.has(QStringLiteral("FoundLibraryPosition"));
    spec.foundLibraryPosition = ability.param(QStringLiteral("FoundLibraryPosition")).trimmed();

    spec.revealedDestination =
        ability.param(QStringLiteral("RevealedDestination"), QStringLiteral("Library")).trimmed();
    spec.revealedLibraryPosition =
        ability.param(QStringLiteral("RevealedLibraryPosition"), QStringLiteral("-1")).trimmed();

    spec.hasRevealRandomOrder = ability.has(QStringLiteral("RevealRandomOrder"));
    spec.revealRandomOrder = ability.param(QStringLiteral("RevealRandomOrder")).trimmed();

    spec.hasRememberFound = ability.has(QStringLiteral("RememberFound"));
    spec.rememberFound = ability.param(QStringLiteral("RememberFound")).trimmed();
    spec.rememberFoundFlag = ability.flag(QStringLiteral("RememberFound"));

    spec.hasRememberRevealed = ability.has(QStringLiteral("RememberRevealed"));
    spec.rememberRevealed = ability.param(QStringLiteral("RememberRevealed")).trimmed();
    spec.rememberRevealedFlag = ability.flag(QStringLiteral("RememberRevealed"));

    spec.hasAmount = ability.has(QStringLiteral("Amount"));
    if (spec.hasAmount) {
        spec.amountRaw = ability.param(QStringLiteral("Amount")).trimmed();
        bool ok = false;
        const int amount = spec.amountRaw.toInt(&ok);
        if (ok) {
            spec.fixedAmount = amount;
            spec.amountSupported = amount >= 1;
        } else {
            CountExpr num = svars ? CountExpr::parseAmount(spec.amountRaw, *svars) : CountExpr();
            spec.amountSupported = num.isSupported() && !num.usesTarget() && !num.usesTriggerLifeAmount() &&
                                   !num.usesTriggerDamageAmount() && !num.usesTriggerAmount() &&
                                   !num.usesTriggeredCard();
            spec.amountExpr = std::move(num);
        }
    }

    spec.hasTapped = ability.has(QStringLiteral("Tapped"));
    spec.tapped = ability.param(QStringLiteral("Tapped")).trimmed();
    spec.hasAttacking = ability.has(QStringLiteral("Attacking"));
    spec.attacking = ability.param(QStringLiteral("Attacking")).trimmed();
    spec.hasShuffle = ability.has(QStringLiteral("Shuffle"));
    spec.shuffle = ability.param(QStringLiteral("Shuffle")).trimmed();
    spec.hasGainControl = ability.has(QStringLiteral("GainControl"));
    spec.gainControl = ability.param(QStringLiteral("GainControl")).trimmed();

    spec.hasImprintFound = ability.has(QStringLiteral("ImprintFound"));
    spec.imprintFound = ability.param(QStringLiteral("ImprintFound")).trimmed();
    spec.imprintFoundFlag = ability.flag(QStringLiteral("ImprintFound"));

    spec.hasImprintRevealed = ability.has(QStringLiteral("ImprintRevealed"));
    spec.imprintRevealed = ability.param(QStringLiteral("ImprintRevealed")).trimmed();
    spec.imprintRevealedFlag = ability.flag(QStringLiteral("ImprintRevealed"));

    spec.hasNoMoveRevealed = ability.has(QStringLiteral("NoMoveRevealed"));
    spec.noMoveRevealed = ability.param(QStringLiteral("NoMoveRevealed")).trimmed();
    spec.noMoveRevealedFlag = ability.flag(QStringLiteral("NoMoveRevealed"));

    spec.hasForgetOtherRemembered = ability.has(QStringLiteral("ForgetOtherRemembered"));
    spec.forgetOtherRemembered = ability.param(QStringLiteral("ForgetOtherRemembered")).trimmed();

    spec.hasOptionalFoundMove = ability.has(QStringLiteral("OptionalFoundMove"));
    spec.optionalFoundMove = ability.param(QStringLiteral("OptionalFoundMove")).trimmed();
    spec.optionalFoundMoveFlag = ability.flag(QStringLiteral("OptionalFoundMove"));

    spec.hasOptionalNoDestination = ability.has(QStringLiteral("OptionalNoDestination"));
    spec.optionalNoDestination = ability.param(QStringLiteral("OptionalNoDestination")).trimmed();

    const auto amountReadable = [&](const QString &key) {
        bool ok = false;
        const int value = ability.param(key).trimmed().toInt(&ok);
        if (ok) {
            return value >= 1;
        }
        const CountExpr num = svars ? CountExpr::parseAmount(ability.param(key), *svars) : CountExpr();
        return num.isSupported() && !num.usesTarget() && !num.usesTriggerLifeAmount() &&
               !num.usesTriggerDamageAmount() && !num.usesTriggerAmount() && !num.usesTriggeredCard();
    };
    spec.hasMinTotalCMC = ability.has(QStringLiteral("MinTotalCMC"));
    if (spec.hasMinTotalCMC) {
        spec.minTotalCMCValid = amountReadable(QStringLiteral("MinTotalCMC"));
    }
    spec.hasMaxRevealed = ability.has(QStringLiteral("MaxRevealed"));
    if (spec.hasMaxRevealed) {
        spec.maxRevealedValid = amountReadable(QStringLiteral("MaxRevealed"));
    }

    spec.hasNoMoveFound = ability.has(QStringLiteral("NoMoveFound"));
    spec.noMoveFound = ability.param(QStringLiteral("NoMoveFound")).trimmed();
    spec.noMoveFoundFlag = ability.flag(QStringLiteral("NoMoveFound"));

    spec.hasNoneFoundDestination = ability.has(QStringLiteral("NoneFoundDestination"));
    spec.noneFoundDestination = ability.param(QStringLiteral("NoneFoundDestination")).trimmed();
    spec.hasNoneFoundLibraryPosition = ability.has(QStringLiteral("NoneFoundLibraryPosition"));
    spec.noneFoundLibraryPosition =
        ability.param(QStringLiteral("NoneFoundLibraryPosition"), QStringLiteral("-1")).trimmed();

    spec.hasShuffleCondition = ability.has(QStringLiteral("ShuffleCondition"));
    spec.shuffleCondition = ability.param(QStringLiteral("ShuffleCondition")).trimmed();
    return spec;
}

std::shared_ptr<const DigUntilSpec> DigUntilSpec::cached(const ScriptAbility &ability,
                                                         const QMap<QString, QString> *svars)
{
    return detail::cachedLinkSpecWithSVars<DigUntilSpec>(
        ability, svars, false, [](const ScriptAbility &item, const QMap<QString, QString> *map, bool) {
            return DigUntilSpec::parse(item, map);
        });
}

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
    const std::shared_ptr<const DigUntilSpec> spec = DigUntilSpec::cached(ability, svars);
    // The generic check doesn't know DigUntil reads a computed Amount$; the amount check below decides.
    settle(reasons, RefusalReason::expr(QStringLiteral("DigUntil"), QStringLiteral("Amount")));
    // `ValidTgts$ Player|Opponent` names the player whose library is dug (instead of Defined$); it
    // can't also name cards or sit beside a Defined$. `Shuffle$ True` shuffles that library afterwards.
    if (spec->hasValidTgts) {
        const TargetSpec tgts = TargetSpec::parse(spec->validTgtsRaw);
        if (tgts.players == TargetSpec::None || tgts.hasCards || tgts.activeOnly) {
            reasons.append(QStringLiteral("param:DigUntil.ValidTgts"));
        }
        if (spec->hasDefined) {
            reasons.append(QStringLiteral("param:DigUntil.ValidTgts"));
        }
    }
    if (spec->hasShuffle && spec->shuffle != QLatin1String("True") && spec->shuffle != QLatin1String("False")) {
        reasons.append(QStringLiteral("param:DigUntil.Shuffle"));
    }
    // Defined$ is checked by checkLinkParams against PlayerSpec / RepeatEach / Enchanted* / ChosenPlayer; any form
    // that failed there (unsupported, or a trigger/target-scoped form checked without its scope) keeps `dig:player`
    // until checkAbilityLink clears it when the scope supplies that player.
    if (reasons.contains(QStringLiteral("defined:DigUntil.") + spec->definedOrYou)) {
        reasons.append(QStringLiteral("dig:player"));
    }
    if (spec->hasAmount && !spec->amountSupported) {
        reasons.append(QStringLiteral("dig:amount"));
    }
    if (spec->hasValid) {
        for (const QString &part : ValidSelector::unsupportedWithSVars(ability.param(QStringLiteral("Valid")), svars)) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    }
    // The server moves the found card to any of its zones (dig_until_handler's zoneOf): the hand,
    // the battlefield, exile, the graveyard, or the library, where a card goes on top.
    const QString &found = spec->foundDestination;
    static const QSet<QString> foundTo = {"Hand", "Battlefield", "Exile", "Graveyard", "Library"};
    if (!foundTo.contains(found)) {
        reasons.append(QStringLiteral("dig:found-destination"));
    }
    // FoundLibraryPosition$ places the found card in the library; the server only puts it on top (0).
    if (spec->hasFoundLibraryPosition &&
        (found != QLatin1String("Library") || spec->foundLibraryPosition != QLatin1String("0"))) {
        reasons.append(QStringLiteral("param:DigUntil.FoundLibraryPosition"));
    }
    if (spec->hasTapped && (spec->tapped != QLatin1String("True") || found != QLatin1String("Battlefield"))) {
        reasons.append(QStringLiteral("param:DigUntil.Tapped"));
    }
    if (spec->hasAttacking && (spec->attacking != QLatin1String("True") || found != QLatin1String("Battlefield"))) {
        reasons.append(QStringLiteral("param:DigUntil.Attacking"));
    }
    reasons.append(gainControlReasons(ability, found, QStringLiteral("DigUntil"), GainControlForms::TrueOnly));
    // OptionalNoDestination$: where a found card the caster declines to move goes; only with OptionalFoundMove$ True,
    // and to the hand, graveyard or exile of the dug library's owner (no control change).
    if (spec->hasOptionalNoDestination) {
        const QString &none = spec->optionalNoDestination;
        if (spec->optionalFoundMove != QLatin1String("True") || spec->hasGainControl ||
            (none != QLatin1String("Hand") && none != QLatin1String("Graveyard") && none != QLatin1String("Exile"))) {
            reasons.append(QStringLiteral("param:DigUntil.OptionalNoDestination"));
        }
    }
    const QString &rest = spec->revealedDestination;
    static const QSet<QString> restTo = {"Library", "Graveyard", "Exile", "Hand"};
    if (!restTo.contains(rest)) {
        reasons.append(QStringLiteral("dig:revealed-destination"));
    }
    if (rest == QLatin1String("Library") && spec->revealedLibraryPosition != QLatin1String("-1") &&
        spec->revealedLibraryPosition != QLatin1String("0")) {
        reasons.append(QStringLiteral("dig:library-position")); // only the top and the bottom
    }
    const auto checkTrue = [&](const char *key, bool present, const QString &val) {
        if (present && val != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:DigUntil.") + QLatin1String(key));
        }
    };
    checkTrue("RevealRandomOrder", spec->hasRevealRandomOrder, spec->revealRandomOrder);
    checkTrue("RememberFound", spec->hasRememberFound, spec->rememberFound);
    checkTrue("RememberRevealed", spec->hasRememberRevealed, spec->rememberRevealed);
    checkTrue("ImprintFound", spec->hasImprintFound, spec->imprintFound);
    checkTrue("ImprintRevealed", spec->hasImprintRevealed, spec->imprintRevealed);
    checkTrue("NoMoveRevealed", spec->hasNoMoveRevealed, spec->noMoveRevealed);
    checkTrue("ForgetOtherRemembered", spec->hasForgetOtherRemembered, spec->forgetOtherRemembered);
    checkTrue("OptionalFoundMove", spec->hasOptionalFoundMove, spec->optionalFoundMove);
    checkTrue("NoMoveFound", spec->hasNoMoveFound, spec->noMoveFound);
    if (spec->hasMinTotalCMC && !spec->minTotalCMCValid) {
        reasons.append(QStringLiteral("param:DigUntil.MinTotalCMC"));
    }
    if (spec->hasMaxRevealed && !spec->maxRevealedValid) {
        reasons.append(QStringLiteral("param:DigUntil.MaxRevealed"));
    }
    // NoneFoundDestination$ / NoneFoundLibraryPosition$ say where the revealed cards go when no card matched.
    if (spec->hasNoneFoundDestination && !restTo.contains(spec->noneFoundDestination)) {
        reasons.append(QStringLiteral("param:DigUntil.NoneFoundDestination"));
    }
    if (spec->hasNoneFoundLibraryPosition && spec->noneFoundLibraryPosition != QLatin1String("0") &&
        spec->noneFoundLibraryPosition != QLatin1String("-1")) {
        reasons.append(QStringLiteral("param:DigUntil.NoneFoundLibraryPosition"));
    }
    // ShuffleCondition$ NoneFound shuffles only when the dig found nothing.
    if (spec->hasShuffleCondition && spec->shuffleCondition != QLatin1String("NoneFound")) {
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
