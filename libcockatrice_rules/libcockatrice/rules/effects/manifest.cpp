// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Manifest, ManifestDread and Incubate: the support side. The resolve side is game/effects/manifest_handler.cpp in
// the network library.

#include "../chain_reads.h"
#include "../check_context.h"
#include "../count_expr.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../script_support.h"
#include "../target_spec.h"
#include "../valid_selector.h"

namespace rules
{

namespace
{

/// The caster's own effect with an `Amount$` that is a number or an amount worked out at resolve time (or none).
/// `Defined$ Remembered` manifests the cards an earlier link remembered; other `Defined$` forms, `Choices$` and
/// repeats (`Times$`) stay manual.
QStringList checkAmountOnly(const ScriptAbility &ability,
                            bool playerChosen,
                            const QMap<QString, QString> *svars,
                            bool parentTargetController = false)
{
    // Shuffle$ is judged below (it is only a no-op on a remembered pile).
    static const QSet<QString> base = {"Amount",    "DefinedPlayer", "RememberManifested", "ValidTgts", "TargetMin",
                                       "TargetMax", "Shuffle"};
    QSet<QString> allowed = base;
    const bool cloak = ability.api == QLatin1String("Cloak");
    const bool incubate = ability.api == QLatin1String("Incubate");
    // A Cloak remembers the cards it cloaked (`RememberCloaked$ True`) for a later link, like
    // RememberManifested.
    if (cloak) {
        allowed.insert(QStringLiteral("RememberCloaked"));
        // The cloaked card enters the battlefield tapped (it is always a battlefield entry).
        allowed.insert(QStringLiteral("Tapped"));
    }
    if (incubate) {
        // `Times$ N` repeats the incubate, making N Incubator tokens (the handler plans each).
        allowed.insert(QStringLiteral("Times"));
    }
    // `Defined$ Remembered` manifests (or cloaks) the cards an earlier link remembered instead of
    // the top of the library (the chain check in script_support.cpp insists a Remembered read has a producer). Only
    // plain Manifest and Cloak read it: dread, Incubate, filtered rememberings and every other form stay manual.
    // Cloak also names its default source (`Defined$ TopOfLibrary`), which is the same as no Defined$.
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    // With `ValidLibrary Card.TopLibrary+ControlledBy P` (or OwnedBy) the caster manifests the top card
    // of P's library. Only that one card, for the caster: another manifester, a target or an amount stays manual.
    if ((ability.api == QLatin1String("Manifest") || cloak) && !PlayerSpec::topOfLibraryPlayer(defined).isEmpty()) {
        if (!ability.has(QStringLiteral("ValidTgts")) &&
            ability.param(QStringLiteral("DefinedPlayer"), QStringLiteral("You")).trimmed() == QLatin1String("You") &&
            ability.param(QStringLiteral("Amount"), QStringLiteral("1")).trimmed() == QLatin1String("1")) {
            allowed.insert(QStringLiteral("Defined"));
        }
    } else if ((ability.api == QLatin1String("Manifest") || cloak) && defined == QLatin1String("Remembered")) {
        allowed.insert(QStringLiteral("Defined"));
    } else if (cloak && defined == QLatin1String("TopOfLibrary")) {
        allowed.insert(QStringLiteral("Defined"));
    } else if (incubate && !ability.has(QStringLiteral("ValidTgts")) && PlayerSpec::parse(defined).namesOnePlayer()) {
        // Incubate's `Defined$` names the player who incubates (Excise the Imperfect: the exiled
        // permanent's controller). Only a form naming one player is read; the server plans the Incubator for them.
        allowed.insert(QStringLiteral("Defined"));
    }
    // `Choices$ Card.YouCtrl (or Card.YouOwn) | ChoiceZone$ Hand` on a plain Manifest picks cards
    // of the caster's own hand (Scroll of Fate); the handler asks the hand's owner and manifests the picks. A
    // trailing filter narrows the pool; an unsupported term is reported as `valid:`.
    const QString choices = ability.param(QStringLiteral("Choices")).trimmed();
    const auto namesOwnHand = [](const QString &value) {
        for (const QString &base : {QStringLiteral("Card.YouCtrl"), QStringLiteral("Card.YouOwn")}) {
            if (value == base || value.startsWith(base + QLatin1Char('+'))) {
                return true;
            }
        }
        return false;
    };
    // Cloak's `Choices$` names the hand without a `ChoiceZone$` (Vannifar); Manifest writes it out.
    const QString choiceZone = ability.param(QStringLiteral("ChoiceZone")).trimmed();
    const bool handChoices =
        (ability.api == QLatin1String("Manifest") || cloak) && namesOwnHand(choices) &&
        (choiceZone == QLatin1String("Hand") || (cloak && !ability.has(QStringLiteral("ChoiceZone")))) &&
        !ability.has(QStringLiteral("DefinedPlayer")) && !ability.has(QStringLiteral("ValidTgts")) &&
        !ability.has(QStringLiteral("Defined"));
    // `Choices$ Card.TargetedPlayerOwn | ChoiceZone$ Hand` with `ValidTgts$ Player` and
    // `DefinedPlayer$ Targeted` (Kozilek, the Broken Reality): each target player picks Amount cards of their own
    // hand. Only plain Manifest and exactly that term (no further filter) are read; the pool is the whole hand.
    const bool targetedHandChoices =
        ability.api == QLatin1String("Manifest") && choices == QLatin1String("Card.TargetedPlayerOwn") &&
        choiceZone == QLatin1String("Hand") && ability.has(QStringLiteral("ValidTgts")) &&
        ability.param(QStringLiteral("DefinedPlayer")).trimmed() == QLatin1String("Targeted") &&
        !ability.has(QStringLiteral("Defined"));
    if (targetedHandChoices) {
        allowed.insert(QStringLiteral("Choices"));
        allowed.insert(QStringLiteral("ChoiceZone"));
    }
    if (handChoices) {
        allowed.insert(QStringLiteral("Choices"));
        if (ability.has(QStringLiteral("ChoiceZone"))) {
            allowed.insert(QStringLiteral("ChoiceZone"));
        }
    }
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (handChoices) {
        for (const QString &part : ValidSelector::parse(choices).unsupported) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    }
    // A flag (True taps the cloaked card); any other value is not read.
    const QString tapped = ability.param(QStringLiteral("Tapped")).trimmed();
    if (cloak && ability.has(QStringLiteral("Tapped")) && tapped != QLatin1String("True") &&
        tapped != QLatin1String("False")) {
        reasons.append(QStringLiteral("param:Cloak.Tapped"));
    }
    // `Shuffle$ True` on a remembered pile (Manifest or Cloak): the server shuffles the pile, so nobody
    // else can tell which face-down card is which. Shuffling a library after taking its top card would break the
    // effect's undo, so that form stays manual.
    const QString shuffle = ability.param(QStringLiteral("Shuffle")).trimmed();
    if (ability.has(QStringLiteral("Shuffle")) && shuffle != QLatin1String("False") &&
        !(shuffle == QLatin1String("True") && defined == QLatin1String("Remembered"))) {
        reasons.append(QStringLiteral("param:%1.Shuffle").arg(ability.api));
    }
    // RememberManifested is Manifest's and RememberCloaked is Cloak's: each stays manual on the other.
    if (cloak && ability.has(QStringLiteral("RememberManifested"))) {
        reasons.append(QStringLiteral("param:Cloak.RememberManifested"));
    }
    // `DefinedPlayer$` is the caster (You), the opponents or every player, the controller of an
    // earlier link's single target (TargetedController), or this link's own player targets (Targeted; the chain
    // check in script_support.cpp insists that target exists). Others stay manual.
    if (ability.has(QStringLiteral("DefinedPlayer"))) {
        const QString who = ability.param(QStringLiteral("DefinedPlayer")).trimmed();
        const PlayerSpec spec = PlayerSpec::parse(who);
        // The owner or controller of the cards an earlier link remembered (Unexplained Absence: each exiled
        // permanent's controller cloaks); the chain check in script_support.cpp insists something was remembered.
        const bool ofRemembered =
            !ability.has(QStringLiteral("ValidTgts")) &&
            (spec.kind == PlayerSpec::Kind::RememberedController || spec.kind == PlayerSpec::Kind::RememberedOwner) &&
            !spec.negated;
        // "the exiled card's owner": the players with a card in exile that the source exiled.
        const bool ofExiledWithSource = who == QLatin1String("Player.HasCardsInExile_Card.ExiledWithSource_GE1") &&
                                        !ability.has(QStringLiteral("ValidTgts"));
        const bool namedPlayers = who == QLatin1String("You") || who == QLatin1String("Player") ||
                                  spec.isOpponentsOnly() || who == QLatin1String("Targeted") || parentTargetController;
        if (ability.api == QLatin1String("Incubate") || !(namedPlayers || ofRemembered || ofExiledWithSource)) {
            reasons.append(QStringLiteral("param:%1.DefinedPlayer").arg(ability.api));
        }
    }
    // The manifested cards are remembered for later links (`Defined$ Remembered`). Incubate has
    // none.
    if (ability.has(QStringLiteral("RememberManifested")) && ability.api == QLatin1String("Incubate")) {
        reasons.append(QStringLiteral("param:Incubate.RememberManifested"));
    }
    // `ValidTgts$ Player` (or Opponent): each target player manifests from their own library.
    // Only Manifest, fixed bounds (TargetMin$ / TargetMax$ numbers, min not above max) and a DefinedPlayer$ that is
    // the targets themselves (Targeted) or absent. Dread, Incubate, card targets and computed bounds stay manual.
    bool targetsOk = true;
    if (ability.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec target = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        const QString definedPlayer = ability.param(QStringLiteral("DefinedPlayer")).trimmed();
        targetsOk = ability.api == QLatin1String("Manifest") && target.players != TargetSpec::None &&
                    !target.hasCards && target.isSupported() &&
                    (definedPlayer.isEmpty() || definedPlayer == QLatin1String("Targeted"));
        int bounds[2] = {0, 1};
        int i = 0;
        for (const char *key : {"TargetMin", "TargetMax"}) {
            if (ability.has(QLatin1String(key))) {
                bool ok = false;
                bounds[i] = ability.param(QLatin1String(key)).trimmed().toInt(&ok);
                targetsOk = targetsOk && ok && bounds[i] >= 0;
            }
            ++i;
        }
        targetsOk = targetsOk && bounds[1] >= 1 && bounds[0] <= bounds[1];
    } else if (ability.has(QStringLiteral("TargetMin")) || ability.has(QStringLiteral("TargetMax"))) {
        targetsOk = false;
    }
    if (!targetsOk) {
        reasons.append(QStringLiteral("targets:%1").arg(ability.api));
    }
    if (ability.has(QStringLiteral("Amount")) && !detail::isComputedAmount(ability, QStringLiteral("Amount"), svars)) {
        bool ok = false;
        const int amount = ability.param(QStringLiteral("Amount")).trimmed().toInt(&ok);
        const QString reason = QStringLiteral("expr:%1.Amount").arg(ability.api);
        if ((!ok || amount < 1) && !reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
    if (incubate && ability.has(QStringLiteral("Times"))) {
        // A repeat count is a number of at least zero or an amount worked out at resolve.
        bool ok = false;
        const int times = ability.param(QStringLiteral("Times")).trimmed().toInt(&ok);
        if ((ok && times < 0) || (!ok && !detail::isComputedAmount(ability, QStringLiteral("Times"), svars))) {
            reasons.append(QStringLiteral("param:Incubate.Times"));
        }
    }
    return reasons;
}

} // namespace

namespace
{
/// Manifest for an earlier target's controller.
void checkManifestInContext(const CheckContext &context, CheckResult &out)
{
    const ScriptAbility &ability = context.ability;
    // Manifest for an earlier target's controller.
    const bool parentTargetController =
        context.scope && (ability.api == QLatin1String("Manifest") || ability.api == QLatin1String("ManifestDread")) &&
        context.hasTarget && !ability.has(QStringLiteral("ValidTgts")) &&
        ability.param(QStringLiteral("DefinedPlayer")).trimmed() == QLatin1String("TargetedController");
    out.refuse(checkAmountOnly(ability, context.playerChosen, context.svars, parentTargetController));
}
} // namespace

void registerManifestChecks(EffectRegistry &registry)
{
    for (const QString &api : {QStringLiteral("Manifest"), QStringLiteral("ManifestDread"), QStringLiteral("Incubate"),
                               QStringLiteral("Cloak")}) {
        EffectCheck check;
        check.check = checkManifestInContext;
        check.changesBoard = true;
        registry.add(api, check);
    }
}

} // namespace rules
