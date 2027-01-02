// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// ChangeZone: the support side. The resolve side is game/effects/zone_handler.cpp in the network library.
// One targeted card moves out of the battlefield (to the graveyard, exile, hand or library: what the resolver
// always did) or out of a graveyard (to exile, hand, library or the battlefield). Hand, library and exile
// origins, several cards (`ChangeNum$` above 1) and untargeted moves stay manual. Exception: an untargeted
// move out of the caster's own hand to the battlefield or the top or bottom of their library, one card picked by the
// caster from the cards matching `ChangeType$`.
// A search's `Shuffle$ False` / `NoShuffle$ True` is honoured (the handler does not shuffle).

#include "../chain_reads.h"
#include "../check_context.h"
#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../link_condition.h"
#include "../player_spec.h"
#include "../repeat_each.h"
#include "../rules_primitives.h"
#include "../script_support.h"
#include "../static_condition.h"
#include "../target_spec.h"
#include "../token_effect.h"
#include "../valid_selector.h"
#include "../zone_move_spec.h"

#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace rules
{

namespace
{

/// `Imprint$ True`: the moved cards are imprinted on the source permanent. Any other value is refused by
/// imprintReasons().
bool imprints(const ScriptAbility &ability)
{
    return ability.param(QStringLiteral("Imprint")).trimmed() == QLatin1String("True");
}

QStringList imprintReasons(const ScriptAbility &ability)
{
    if (ability.has(QStringLiteral("Imprint")) && !imprints(ability)) {
        return {QStringLiteral("param:ChangeZone.Imprint")};
    }
    // Unimprint$ True: ZoneMoveSpec::parse refuses any other value at resolve time, so refuse it here too.
    // Without an Imprint$ on the same link (Distant Memories: a GenericChoice branch, which the resolver expands before
    // the library search runs, behind a gate on the imprinted card) the server can't run it in order: it stays manual.
    if (ability.has(QStringLiteral("Unimprint")) &&
        (ability.param(QStringLiteral("Unimprint")).trimmed() != QLatin1String("True") || !imprints(ability))) {
        return {QStringLiteral("param:ChangeZone.Unimprint")};
    }
    // ImprintLast$ narrows what Imprint$ keeps: without an Imprint$ on the same link there is nothing to narrow, and
    // the server would silently ignore it.
    if (ability.has(QStringLiteral("ImprintLast")) &&
        ability.param(QStringLiteral("ImprintLast")).trimmed() != QLatin1String("False") && !imprints(ability)) {
        return {QStringLiteral("param:ChangeZone.ImprintLast")};
    }
    return {};
}

} // namespace

/// `WithCountersType$` / `WithCountersAmount$` on a move onto the battlefield ("return it
/// with a +1/+1 counter on it"), on a targeted, `Defined$`, or untargeted hand/graveyard pick move. One counter type
/// (any Forge counter name — keyword, P1P1, FINALITY, TIME...); the amount is an integer (1 when left out) or an `X` /
/// `Count$...` expression that doesn't depend on targets or trigger values. A comma list of types places each one;
/// decayed/exalted counters stay manual. The hand shapes are checked by checkChangeZoneDefined. @p
/// origins is the move's allowed origins for this shape; @p destination is the single destination the server grants the
/// counters on (`Battlefield` for every caller but the self-exile shape, which grants them on the way to `Exile`). @p
/// api names the effect the reason is reported under (ChangeZoneAll shares this reader).
/// @p spawnerCard: the amount may read the card that set off the trigger which made this delayed trigger
/// (`Spawner>TriggeredCard$CardCounters.REVIVAL/Minus.1`): the server keeps that record and its last-known counters.
static QStringList counterShapeReasonsImpl(const ScriptAbility &ability,
                                           const QSet<QString> &origins,
                                           const QString &destination,
                                           const QMap<QString, QString> *svars,
                                           const QString &api,
                                           bool spawnerCard)
{
    if (!ability.has(QStringLiteral("WithCountersType")) && !ability.has(QStringLiteral("WithCountersAmount"))) {
        return {};
    }
    // CR 122.1b: the server grants these from the counter on a permanent. Decayed and exalted stay manual (it does not
    // run those keywords' rules), as does any keyword counter on a card that is not entering the battlefield.
    static const QSet<QString> keywordCounters = {
        "flying",         "firststrike", "doublestrike", "deathtouch", "decayed", "exalted", "haste",    "hexproof",
        "indestructible", "lifelink",    "menace",       "reach",      "shadow",  "trample", "vigilance"};
    const QString type = ability.param(QStringLiteral("WithCountersType")).trimmed();
    bool ok = true;
    bool computed = false;
    int amount = 1;
    if (ability.has(QStringLiteral("WithCountersAmount"))) {
        const QString text = ability.param(QStringLiteral("WithCountersAmount")).trimmed();
        amount = text.toInt(&ok);
        if (!ok && svars && !text.isEmpty()) {
            // `X` / `Count$...`, worked out when the move is planned; anything reading a target or a
            // trigger's values stays manual.
            const CountExpr expr = CountExpr::parseAmount(text, *svars);
            // Only a `Spawner>TriggeredCard$` amount may read the trigger's card; a plain `TriggeredCard$`
            // would read the delayed trigger's own (card-less) event.
            QString resolved = text;
            if (svars->contains(text)) {
                resolved = svars->value(text).trimmed();
            }
            const bool spawnerRead =
                spawnerCard && resolved.startsWith(QLatin1String("Spawner>TriggeredCard$CardCounters."));
            computed = expr.isSupported() && !expr.usesTarget() && (spawnerRead || !expr.usesTriggeredCard()) &&
                       !expr.usesTriggeredAttacker() && !expr.usesTriggeredSpell() &&
                       !expr.usesTriggeredDefendingPlayer() && !expr.usesTriggeredPlayer() &&
                       !expr.usesTriggerRememberedCmc() && !expr.usesTriggerLifeAmount() &&
                       !expr.usesTriggerDamageAmount() && !expr.usesTriggerAmount() && !expr.usesTriggerStormCount() &&
                       !expr.usesTriggerAttackerCount();
            ok = computed;
            amount = 1;
        }
    }
    // A comma list ("P1P1,FLYING") places each type with the same amount on Battlefield moves; other destinations
    // (such as Stack -> Exile self-exile) keep single-type counter placement.
    bool typesOk = !type.isEmpty() && !(type.contains(QLatin1Char(',')) && destination != QLatin1String("Battlefield"));
    for (const QString &part : type.split(QLatin1Char(','))) {
        const QString name = part.trimmed();
        const bool keyword = keywordCounters.contains(name.toLower().remove(QLatin1Char(' ')));
        if (name.isEmpty() || (keyword && (destination != QLatin1String("Battlefield") ||
                                           name.compare(QLatin1String("decayed"), Qt::CaseInsensitive) == 0 ||
                                           name.compare(QLatin1String("exalted"), Qt::CaseInsensitive) == 0))) {
            typesOk = false;
            break;
        }
    }
    if (!typesOk || !ok || amount < 1 || !origins.contains(ability.param(QStringLiteral("Origin")).trimmed()) ||
        ability.param(QStringLiteral("Destination")).trimmed() != destination) {
        return {QStringLiteral("param:%1.WithCounters").arg(api)};
    }
    return {};
}

QStringList counterShapeReasons(const ScriptAbility &ability,
                                const QSet<QString> &origins,
                                const QString &destination,
                                const QMap<QString, QString> *svars,
                                const QString &api)
{
    return counterShapeReasonsImpl(ability, origins, destination, svars, api, false);
}

namespace
{

/// The `ReturnValid$` words answerable for a card just returned to the battlefield.
bool returnValidRead(const QString &text)
{
    static const QSet<QString> words = {"IsTriggerRemembered", "YouCtrl", "nonToken"};
    if (!ValidSelector::parse(text).isSupported()) {
        return false;
    }
    for (const QString &alternative : text.split(QLatin1Char(','))) {
        for (const QString &word :
             alternative.trimmed().section(QLatin1Char('.'), 1).split(QLatin1Char('+'), Qt::SkipEmptyParts)) {
            if (!words.contains(word)) {
                return false;
            }
        }
    }
    return true;
}

/// `ReturnAbility$` / `ReturnValid$` are read on a targeted battlefield-to-exile move that lasts until the host
/// leaves (the one shape whose link carries them). The named chain itself is judged with the face (script_support.cpp).
bool returnLinkedShape(const ScriptAbility &ability)
{
    return ability.param(QStringLiteral("Duration")).trimmed() == QLatin1String("UntilHostLeavesPlay") &&
           ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Battlefield") &&
           ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Exile") &&
           ability.has(QStringLiteral("ValidTgts")) && !ability.has(QStringLiteral("Defined")) &&
           !ability.has(QStringLiteral("Hidden"));
}

void checkReturnParams(const ScriptAbility &ability, const QMap<QString, QString> *svars, QStringList &reasons)
{
    const QString abilityReason = QStringLiteral("param:ChangeZone.ReturnAbility");
    const QString validReason = QStringLiteral("param:ChangeZone.ReturnValid");
    const bool hasAbility = ability.has(QStringLiteral("ReturnAbility"));
    const bool hasValid = ability.has(QStringLiteral("ReturnValid"));
    if (!hasAbility && !hasValid) {
        return;
    }
    const bool linked = returnLinkedShape(ability);
    if (hasAbility &&
        (!linked || !svars || !svars->contains(ability.param(QStringLiteral("ReturnAbility")).trimmed())) &&
        !reasons.contains(abilityReason)) {
        reasons.append(abilityReason);
    }
    if (hasValid && (!hasAbility || !linked || !returnValidRead(ability.param(QStringLiteral("ReturnValid")))) &&
        !reasons.contains(validReason)) {
        reasons.append(validReason);
    }
}

/// Calls checkLinkParams() after folding in @p shared (ChangeZone keys judged centrally) and stripping @p stripped
/// (keys validated directly by the calling shape). Preserves checkLinkParams()'s Mandatory$+Optional$ conflict refusal.
QStringList checkZoneLinkParams(const ScriptAbility &ability,
                                const QSet<QString> &allowed,
                                bool playerChosen,
                                const QMap<QString, QString> *svars,
                                const QSet<QString> &shared,
                                const QSet<QString> &stripped = {})
{
    QSet<QString> allowedHere = allowed;
    allowedHere.unite(shared);
    ScriptAbility checked = ability;
    if (!stripped.isEmpty()) {
        checked.params.removeIf([&](const QPair<QString, QString> &pair) { return stripped.contains(pair.first); });
    }
    QStringList reasons = checkLinkParams(checked, allowedHere, playerChosen, svars);
    if (stripped.contains(QStringLiteral("Optional")) && ability.has(QStringLiteral("Optional")) &&
        allowedHere.contains(QStringLiteral("Mandatory")) && ability.has(QStringLiteral("Mandatory")) &&
        !reasons.contains(QStringLiteral("param:ChangeZone.Mandatory"))) {
        reasons.append(QStringLiteral("param:ChangeZone.Mandatory"));
    }
    return reasons;
}

/// `Duration$ UntilHostLeavesPlay` is read for a move into exile whose origin is the
/// battlefield, or the hand when `ChangeType$` names the cards to pick there. Every origin part counts: the exile
/// link rides the moved cards whichever pick supplied them (a two-zone `Hand,Battlefield` pick links both), so a
/// comma list of those zones is the same shape. Any other origin or destination stays manual.
bool untilHostShapeRead(const ScriptAbility &ability)
{
    if (ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Exile") ||
        !ability.has(QStringLiteral("Origin"))) {
        return false;
    }
    for (const QString &part : ability.param(QStringLiteral("Origin")).split(QLatin1Char(','))) {
        const QString zone = part.trimmed();
        if (zone == QLatin1String("Battlefield")) {
            continue;
        }
        if (zone != QLatin1String("Hand") || !ability.has(QStringLiteral("ChangeType"))) {
            return false;
        }
    }
    return true;
}

/// `pick`: the untargeted hand or graveyard pick also shuffles the cards it puts into a library ("shuffle any number
/// of cards from your hand into your library"); it never combines with `Reorder$`.
/// `Shuffle$ True` on a move into a library ("its owner shuffles it into their library"): the cards come
/// off the battlefield, out of a graveyard or out of exile, and each owner's library is shuffled once after the move.
QStringList shuffleReasons(const ScriptAbility &ability, bool pick = false)
{
    if (!ability.has(QStringLiteral("Shuffle"))) {
        return {};
    }
    const QString value = ability.param(QStringLiteral("Shuffle")).trimmed();
    const QString origin = ability.param(QStringLiteral("Origin")).trimmed();
    if (value == QLatin1String("False")) {
        return {};
    }
    // A spell shuffled into its owner's library from the stack.
    // The server does not shuffle an origin-less move, even of a card defined anywhere (planMove shuffles only after a
    // move from a named zone).
    if (value != QLatin1String("True") ||
        ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Library") ||
        (origin != QLatin1String("Battlefield") && origin != QLatin1String("Graveyard") &&
         origin != QLatin1String("Exile") && origin != QLatin1String("Stack") &&
         !(pick && (origin == QLatin1String("Hand") || origin == QLatin1String("Sideboard")))) ||
        (pick && ability.has(QStringLiteral("Reorder")))) {
        return {QStringLiteral("param:ChangeZone.Shuffle")};
    }
    return {};
}

/// `Shuffle$ False` / `NoShuffle$ True` on a library search are deferred to the handler; see
/// checkChangeZoneFromLibraryDeferred().

/// `Tapped$ True` is only for a move onto the battlefield.
QStringList tappedReasons(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("Tapped"))) {
        return {};
    }
    const QString tapped = ability.param(QStringLiteral("Tapped")).trimmed();
    // When `DestAltSVar$` may send the card to the battlefield instead, `Tapped$ True` is honoured there
    // (and ignored on the way to the other destination, as Forge does).
    const bool alternativeBattlefield =
        ability.has(QStringLiteral("DestAltSVar")) &&
        ability.param(QStringLiteral("DestinationAlternative")).trimmed() == QLatin1String("Battlefield");
    if ((tapped != QLatin1String("True") && tapped != QLatin1String("False")) ||
        (tapped == QLatin1String("True") &&
         ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") &&
         !alternativeBattlefield)) {
        return {QStringLiteral("param:ChangeZone.Tapped")};
    }
    return {};
}

QStringList graveyardCounterReasons(const ScriptAbility &ability, const QMap<QString, QString> *svars = nullptr)
{
    if (!ability.has(QStringLiteral("WithCountersType")) && !ability.has(QStringLiteral("WithCountersAmount"))) {
        return {};
    }
    // Counters on a card exiled from a graveyard, the battlefield or the stack (a suspend-like exile, a hit
    // counter) read the same shapes as counters on a card returned to the battlefield; any other destination keeps
    // the old refusal.
    const QString origin = ability.param(QStringLiteral("Origin")).trimmed();
    const QString destination = ability.param(QStringLiteral("Destination")).trimmed();
    if (destination != QLatin1String("Battlefield") && destination != QLatin1String("Exile")) {
        return {QStringLiteral("param:ChangeZone.WithCounters")};
    }
    // A targeted card in exile returns to the battlefield with counters (the server's planFromExile puts them
    // on).
    if (origin == QLatin1String("Graveyard") || origin == QLatin1String("Battlefield") ||
        origin == QLatin1String("Stack") ||
        (origin == QLatin1String("Exile") && destination == QLatin1String("Battlefield"))) {
        return counterShapeReasons(ability, {origin}, destination, svars);
    }
    return {QStringLiteral("param:ChangeZone.WithCounters")};
}

/// param:ChangeZone.Attacking (not ninjutsu): `Attacking$ True` on a move onto the battlefield from the caster's
/// hand or graveyard, or a Remembered$ / ExiledWith$ card: the card enters attacking a defending player (rule 508.4),
/// chosen at resolve time (the only opponent, or asked when there is more than one; game/effects/zone_handler.cpp).
/// Only for a move onto the battlefield, like Tapped$. `Attacking$ TriggeredDefender` (Kaalia of the Vast) is read
/// only where @p triggeredDefenderOk says the resolver can find the trigger's defending player: a hand pick.
QStringList
attackingReasons(const ScriptAbility &ability, bool triggeredDefenderOk = false, bool triggeredTargetOk = false)
{
    if (!ability.has(QStringLiteral("Attacking"))) {
        return {};
    }
    const QString attacking = ability.param(QStringLiteral("Attacking")).trimmed();
    const bool triggeredDefender = triggeredDefenderOk && attacking == QLatin1String("TriggeredDefender");
    // `Attacking$ TriggeredTarget` attacks the player the trigger's target was (a
    // combat-damage trigger); the server reads that player from the offered event (defined_resolver.cpp). It only
    // resolves for a targeted graveyard return, so any other origin stays manual here.
    const bool triggeredTarget = triggeredTargetOk && attacking == QLatin1String("TriggeredTarget") &&
                                 ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Graveyard");
    // `Attacking$ DefendingPlayer & Valid Planeswalker.ControlledBy DefendingPlayer` (Zara, Renegade
    // Recruiter): the creature enters attacking the trigger's defending player or a planeswalker they control, chosen
    // by its controller. Read only where the trigger supplies a defending player, and only for a hand pick onto the
    // battlefield (zone_handler planChosen).
    if (triggeredDefenderOk && attacking == attackingDefenderOrPlaneswalkerForm()) {
        const QString origin = ability.param(QStringLiteral("Origin")).trimmed();
        if (origin == QLatin1String("Hand") &&
            ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Battlefield")) {
            return {};
        }
        return {QStringLiteral("param:ChangeZone.Attacking")};
    }
    const bool fromTrigger = triggeredDefender || triggeredTarget;
    if ((!fromTrigger && attacking != QLatin1String("True") && attacking != QLatin1String("False")) ||
        ((fromTrigger || attacking == QLatin1String("True")) &&
         ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield"))) {
        return {QStringLiteral("param:ChangeZone.Attacking")};
    }
    return {};
}

/// param:ChangeZone.Blocking: `Blocking$ TriggeredAttacker` on the hand pick onto the battlefield (Aetherplasm): the
/// picked creature enters blocking the attacker of the trigger this chain executes for (the record
/// `Defined$ TriggeredAttacker` reads; script_support judges the trigger scope). One card and no other option that
/// changes how it enters: the server joins the combat after the enter (game/effects/zone_handler.cpp).
QStringList blockingReasons(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("Blocking"))) {
        return {};
    }
    if (ability.param(QStringLiteral("Blocking")).trimmed() != QLatin1String("TriggeredAttacker") ||
        ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") ||
        !ability.has(QStringLiteral("ChangeType")) || ability.has(QStringLiteral("ChangeNum")) ||
        ability.has(QStringLiteral("DefinedPlayer")) || ability.has(QStringLiteral("Chooser")) ||
        ability.has(QStringLiteral("GainControl")) || ability.has(QStringLiteral("Attacking"))) {
        return {QStringLiteral("param:ChangeZone.Blocking")};
    }
    return {};
}

/// param:ChangeZone.Attacking: `Attacking$ True` on a targeted or Defined$ Self return from a graveyard (Alesha,
/// Warcry Phoenix). Only the plain return, tapped or not: a parameter that remembers the card or changes how it
/// enters stays manual. `GainControl$` rides along: the card enters under the taker's control and that taker is the
/// attacking player (game/effects/zone_handler.cpp). The resolver (plainReturnAttacks in game/effects/zone_handler.cpp)
/// reads the same list.
QStringList returnAttackingReasons(const ScriptAbility &ability, bool triggeredTargetOk = false)
{
    QStringList reasons = attackingReasons(ability, false, triggeredTargetOk);
    if (!reasons.isEmpty() || ability.param(QStringLiteral("Attacking")).trimmed() != QLatin1String("True")) {
        return reasons;
    }
    bool plain = ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Graveyard");
    // Remembering the card (`RememberChanged$`, Olivia, Crimson Bride) and counters put on as it enters
    // (Phoenix Chick) are planned before the attack, so they ride along.
    for (const char *key :
         {"RememberTargets", "RememberLKI", "ForgetOtherRemembered", "ForgetOtherTargets", "Imprint", "DefinedPlayer",
          "TargetsWithDefinedController", "StaticEffect", "FaceDown", "Transformed", "AttachedTo"}) {
        plain = plain && !ability.has(QLatin1String(key));
    }
    if (!plain) {
        reasons.append(QStringLiteral("param:ChangeZone.Attacking"));
    }
    return reasons;
}

/// Who controls a card put from a graveyard onto the battlefield by a targeted or Defined$ move:
/// `True` (the caster), `You`, the parent link's target ("target opponent ... under their control") or a Triggered*
/// player. Any other form (a chosen or remembered player) stays manual.
bool gainControlForm(const QString &who)
{
    return who == QLatin1String("True") || who == QLatin1String("You") || who == QLatin1String("ParentTarget") ||
           PlayerSpec::parse(who).usesTriggered();
}

/// `AttachedTo$ Creature.YouCtrl`: a plain card selector (no reference to another card of the chain) names
/// the permanents the returned Aura may enter attached to; the caster picks one when the move resolves.
bool isChosenHostSelector(const QString &host, bool allowTriggeredRef = false)
{
    static const QRegularExpression word(QStringLiteral("^[A-Z][A-Za-z]*(\\.[A-Za-z!]+)*$"));
    static const QRegularExpression sharesTrigger(
        QStringLiteral("^[A-Z][A-Za-z]*(\\.[A-Za-z!]+)*\\.sharesCreatureTypeWith TriggeredCardLKICopy$"));
    if (allowTriggeredRef && sharesTrigger.match(host).hasMatch()) {
        // Reins of the Vinesteed: a creature that shares a type with the one that died (the trigger's card).
        return ValidSelector::parse(host).isSupported();
    }
    if (!word.match(host).hasMatch()) {
        return false;
    }
    for (const char *bad : {"Triggered", "Remembered", "Targeted", "Chosen", "Imprinted", "Parent", "Self", "Defined",
                            "Valid", "Enchanted", "Equipped", "Delay"}) {
        if (host.contains(QLatin1String(bad))) {
            return false;
        }
    }
    return ValidSelector::parse(host).isSupported();
}

/// `Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | AttachedTo$ <host>`: the Aura
/// or Equipment returns attached to the parent link's target (`ParentTarget`), the permanent that set the trigger off
/// (`TriggeredCardLKICopy`), a card chosen earlier (`ChosenCard`) or the card a delayed trigger remembers
/// (`DelayTriggerRememberedLKI`). `GainControl$` rides along only with `ChosenCard` (the certificate is chosen among
/// any creature). It carries none of the other entering states; every other host or shape stays manual.
QStringList
attachedToReasons(const ScriptAbility &ability, bool self, const QString &origin, const QString &destination)
{
    if (!ability.has(QStringLiteral("AttachedTo"))) {
        return {};
    }
    const QString host = ability.param(QStringLiteral("AttachedTo")).trimmed();
    bool ok = (host == QLatin1String("ParentTarget") || host == QLatin1String("TriggeredCardLKICopy") ||
               host == QLatin1String("ChosenCard") || host == QLatin1String("DelayTriggerRememberedLKI")) &&
              self && origin == QLatin1String("Graveyard") && destination == QLatin1String("Battlefield");
    // The caster picks the host among the permanents a plain selector names (Reins of the Vinesteed).
    if (!ok && isChosenHostSelector(host, true) && self && origin == QLatin1String("Graveyard") &&
        destination == QLatin1String("Battlefield") && !ability.has(QStringLiteral("GainControl"))) {
        ok = true;
    }
    // Counters may ride along (the server puts them on as the card enters, before it is attached);
    // counterShapeReasons judges them.
    for (const char *key : {"Transformed", "FaceDown", "Attacking", "Tapped", "StaticEffect", "Imprint", "Shuffle"}) {
        ok = ok && !ability.has(QLatin1String(key));
    }
    if (ability.has(QStringLiteral("GainControl"))) {
        ok = ok && host == QLatin1String("ChosenCard") &&
             (ability.param(QStringLiteral("GainControl")).trimmed() == QLatin1String("True") ||
              ability.param(QStringLiteral("GainControl")).trimmed() == QLatin1String("You"));
    }
    return ok ? QStringList() : QStringList{QStringLiteral("param:ChangeZone.AttachedTo")};
}

/// `ValidTgts$ ... | Origin$ Graveyard | Destination$ Battlefield | AttachedTo$ Self | ParentTarget`: a targeted
/// Aura or Equipment returns attached to the source (Hakim, Magnetic Snuffler, Unfinished Business) or to the parent
/// link's target. `GainControl$ True/You` and counters ride along; any other entering state stays manual.
QStringList targetedAttachedToReasons(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("AttachedTo"))) {
        return {};
    }
    const QString host = ability.param(QStringLiteral("AttachedTo")).trimmed();
    // `Valid Creature.EnchantedBy` is the creature the source Aura enchants (Mantle of the Ancients), any
    // number of targets return attached to it.
    bool ok =
        (host == QLatin1String("Self") || host == QLatin1String("ParentTarget") ||
         host == QLatin1String("DelayTriggerRememberedLKI") || host == QLatin1String("Valid Creature.EnchantedBy") ||
         (isChosenHostSelector(host) &&
          ability.param(QStringLiteral("TargetMax"), QStringLiteral("1")).trimmed() == QLatin1String("1"))) &&
        ability.has(QStringLiteral("ValidTgts")) &&
        ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Graveyard") &&
        ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Battlefield");
    for (const char *key : {"Transformed", "FaceDown", "Attacking", "Tapped", "StaticEffect", "Imprint", "Shuffle"}) {
        ok = ok && !ability.has(QLatin1String(key));
    }
    if (ability.has(QStringLiteral("GainControl"))) {
        const QString gain = ability.param(QStringLiteral("GainControl")).trimmed();
        ok = ok && (gain == QLatin1String("True") || gain == QLatin1String("You"));
    }
    return ok ? QStringList() : QStringList{QStringLiteral("param:ChangeZone.AttachedTo")};
}

/// `AttachedTo$ Self | ParentTarget | TriggeredSourceLKICopy` on the caster's own pick from their hand onto the
/// battlefield: the one card picked enters attached to the source, the parent link's target or the source of the
/// trigger's damage (Holy Avenger). The server checks each card the pick may take can be attached to that host.
/// `Tapped$ True` rides along (it enters tapped). Another host, several cards, another chooser or any other entering
/// state stays manual.
QStringList handPickAttachedToReasons(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("AttachedTo"))) {
        return {};
    }
    const QString host = ability.param(QStringLiteral("AttachedTo")).trimmed();
    bool ok = (host == QLatin1String("Self") || host == QLatin1String("ParentTarget") ||
               host == QLatin1String("TriggeredSourceLKICopy")) &&
              ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Hand") &&
              ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Battlefield") &&
              ability.param(QStringLiteral("ChangeNum"), QStringLiteral("1")).trimmed() == QLatin1String("1");
    for (const char *key : {"DefinedPlayer", "Chooser", "Reorder", "Attacking", "Imprint", "Shuffle", "AtRandom",
                            "ForgetOtherRemembered"}) {
        ok = ok && !ability.has(QLatin1String(key));
    }
    return ok ? QStringList() : QStringList{QStringLiteral("param:ChangeZone.AttachedTo")};
}

/// The two-destination forms:
/// - "put it on the top or the bottom of their library": `Destination$ Library | DestinationAlternative$ Library |
///   LibraryPositionAlternative$ -1` (with `LibraryPosition$` the top's index), with `AlternativeDecider$
///   TargetedOwner` (the target's owner picks, Power of Persuasion) or no decider (the player making the move picks,
///   Dream Cache, Arashin Sovereign);
/// - "put it into your hand or graveyard": `Destination$ Hand | DestinationAlternative$ Graveyard` on a search;
/// - "put it into your hand or onto the battlefield instead": `DestAltSVar$` picks between the two (Caravan Vigil,
///   From Father to Son, Zuko's Conviction). The expression is judged where the SVars are known.
QStringList alternativeReasons(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("AlternativeDecider")) && !ability.has(QStringLiteral("DestinationAlternative")) &&
        !ability.has(QStringLiteral("LibraryPositionAlternative")) && !ability.has(QStringLiteral("DestAltSVar"))) {
        return {};
    }
    const QString decider = ability.param(QStringLiteral("AlternativeDecider")).trimmed();
    const QString destination = ability.param(QStringLiteral("Destination")).trimmed();
    const QString alternative = ability.param(QStringLiteral("DestinationAlternative")).trimmed();
    const bool deciderOk =
        decider.isEmpty() || decider == QLatin1String("TargetedOwner") || decider == QLatin1String("ThisTargetedOwner");
    const bool libraryChoice =
        deciderOk && destination == QLatin1String("Library") && alternative == QLatin1String("Library") &&
        ability.has(QStringLiteral("LibraryPositionAlternative")) && !ability.has(QStringLiteral("DestAltSVar"));
    const bool graveChoice = decider.isEmpty() && destination == QLatin1String("Hand") &&
                             alternative == QLatin1String("Graveyard") &&
                             !ability.has(QStringLiteral("LibraryPositionAlternative"));
    // The SVar picks between the hand and the battlefield (either way round); the server evaluates it when
    // the move is planned and asks the mover when the script doesn't say MANDATORY.
    const bool svarChoice = decider.isEmpty() && ability.has(QStringLiteral("DestAltSVar")) &&
                            ((destination == QLatin1String("Hand") && alternative == QLatin1String("Battlefield")) ||
                             (destination == QLatin1String("Battlefield") && alternative == QLatin1String("Hand")));
    if (!libraryChoice && !graveChoice && !svarChoice) {
        return {QStringLiteral("param:ChangeZone.AlternativeDecider")};
    }
    return {};
}

/// A pick from a hand or graveyard that lands in a public zone (battlefield or exile): the moved card can still be
/// found there by a later link, whoever's it is.
bool publicPick(const ScriptAbility &ability)
{
    const QString origin = ability.param(QStringLiteral("Origin")).trimmed();
    const QString destination = ability.param(QStringLiteral("Destination")).trimmed();
    return (origin == QLatin1String("Hand") || origin == QLatin1String("Graveyard") ||
            origin == QLatin1String("Hand,Graveyard") || origin == QLatin1String("Graveyard,Hand")) &&
           (destination == QLatin1String("Battlefield") || destination == QLatin1String("Exile"));
}

/// A player named by what the source is attached to (a Curse's enchanted player, an Aura's or
/// Equipment's controller or owner). Each names exactly one player, or nobody when the source isn't attached.
bool attachedPlayerForm(const QString &who)
{
    switch (PlayerSpec::parse(who).kind) {
        case PlayerSpec::Kind::EnchantedPlayer:
        case PlayerSpec::Kind::EnchantedController:
        case PlayerSpec::Kind::EnchantedOwner:
        case PlayerSpec::Kind::EquippedController:
        case PlayerSpec::Kind::EquippedOwner:
            return true;
        default:
            return false;
    }
}

/// `DefinedPlayer$` on an untargeted pick or search: each named player picks from their own zone. The
/// forms are the ones that need no trigger record (also Targeted, TargetedPlayer, ParentTarget) (You, Player,
/// Opponent, Player.Opponent, Player.Other) and the targeted spell's or permanent's controller; another player's pick
/// can't be imprinted, and is remembered only for a publicPick(). Also read: the
/// trigger's players (TriggeredPlayer, TriggeredCardController...) and the parent link's target.
/// A pick from another player's hidden zone (hand or library) may be imprinted or remembered for
/// `Targeted` / `TargetedOwner` / `TriggeredTarget`: the server keeps the picked cards on the source once the pick is
/// answered.
QStringList definedPlayerReasons(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("DefinedPlayer"))) {
        return {};
    }
    const QString who = ability.param(QStringLiteral("DefinedPlayer")).trimmed();
    static const QSet<QString> forms = {
        "You",           "Player",         "Opponent",      "Player.Opponent", "Player.Other", "TargetedController",
        "Targeted",      "TargetedPlayer", "TargetedOwner", "ParentTarget",
        "ChosenPlayer",    // ChosenPlayer needs a ChoosePlayer link
        "ReplacedTarget"}; // The damaged player of a replacement body
    const bool others = who != QLatin1String("You");
    const PlayerSpec spec = PlayerSpec::parse(who);
    // A Triggered* form; checkChain keeps them to the chains that have one.
    // `RepeatEachPlayer:<id>` is how an unless cost names the one player who paid it (UnlessSpec::paymentLinks).
    // `RememberedOwner` / `RememberedController` is the owner (controller) of the cards an earlier link
    // remembered; checkChain keeps them to chains that remember something.
    const bool chained = spec.usesTriggered() || attachedPlayerForm(who) || isRememberedPlayer(who) ||
                         spec.kind == PlayerSpec::Kind::RememberedOwner ||
                         spec.kind == PlayerSpec::Kind::RememberedController;
    const bool keepsPick = who == QLatin1String("Targeted") || who == QLatin1String("TargetedOwner") ||
                           spec.kind == PlayerSpec::Kind::TriggeredTarget;
    // With `Chooser$ You` the caster picks the cards (from each player's library, say), so the pick may be
    // imprinted or remembered on the source even when the zone's player is someone else.
    const bool casterChooses = ability.param(QStringLiteral("Chooser")).trimmed() == QLatin1String("You");
    const bool remembersPick = (keepsPick || casterChooses) && (ability.has(QStringLiteral("Imprint")) ||
                                                                ability.has(QStringLiteral("RememberChanged")));
    if (!(forms.contains(who) || chained) ||
        (others && !remembersPick &&
         (ability.has(QStringLiteral("Imprint")) ||
          (!publicPick(ability) && ability.has(QStringLiteral("RememberChanged")))))) {
        return {QStringLiteral("param:ChangeZone.DefinedPlayer")};
    }
    return {};
}

/// `ForgetOtherRemembered$ True`: only the cards this link moves stay remembered. Read with `RememberChanged$ True`,
/// or on a `Defined$ Remembered` move (which then remembers nothing). Several players' picks stay manual, as do
/// `Defined$ Imprinted` / `ChosenCard` moves out of a graveyard or exile, which don't remember what they move.
QStringList forgetOtherReasons(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("ForgetOtherRemembered"))) {
        return {};
    }
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    const QString origin = ability.param(QStringLiteral("Origin")).trimmed();
    const bool movesRemembered = defined == QLatin1String("Remembered") && !ability.has(QStringLiteral("ValidTgts"));
    const bool forgetful = (defined == QLatin1String("Imprinted") || defined == QLatin1String("ChosenCard")) &&
                           (origin == QLatin1String("Exile") || origin == QLatin1String("Graveyard"));
    const bool ownHand = defined == QLatin1String("Self") && origin == QLatin1String("Hand"); // nor does this one
    // The producers that keep what they moved: RememberChanged, RememberLKI and Imprint.
    const bool remembersMoved = ability.param(QStringLiteral("RememberChanged")).trimmed() == QLatin1String("True") ||
                                ability.param(QStringLiteral("RememberLKI")).trimmed() == QLatin1String("True") ||
                                ability.param(QStringLiteral("Imprint")).trimmed() == QLatin1String("True");
    const PlayerSpec picker = PlayerSpec::parse(ability.param(QStringLiteral("DefinedPlayer")).trimmed());
    // One player named by an earlier target picks (or owns) the cards: the pick path reads that player.
    const bool oneTargetedPlayer = picker.kind == PlayerSpec::Kind::TargetedPlayer ||
                                   picker.kind == PlayerSpec::Kind::TargetedOwner ||
                                   picker.kind == PlayerSpec::Kind::TargetedController;
    if (ability.param(QStringLiteral("ForgetOtherRemembered")).trimmed() != QLatin1String("True") || forgetful ||
        ownHand || (!movesRemembered && !remembersMoved) ||
        (ability.has(QStringLiteral("DefinedPlayer")) &&
         ability.param(QStringLiteral("DefinedPlayer")).trimmed() != QLatin1String("You") && !oneTargetedPlayer)) {
        return {QStringLiteral("param:ChangeZone.ForgetOtherRemembered")};
    }
    return {};
}

/// The link's `ValidTgts$` names players only ("target player ... from their hand"), so the cards are
/// picked, not targeted.
bool targetsPlayersOnly(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("ValidTgts"))) {
        return false;
    }
    const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")), true);
    return spec.isSupported() && spec.players != TargetSpec::None && !spec.hasCards;
}

/// `Chooser$` names who picks, `DefinedPlayer$` whose zone it is (the chooser by default). Read: `You`,
/// the targeted player, or the zone's own player (the same word as DefinedPlayer$). "An opponent", a chosen player and
/// the trigger's players stay manual. A library search (@p ownOnly) reads a Chooser$ that is the searcher, or
/// `You` or `Opponent` searching another player's library into a public or hidden owner's zone (see below).
QStringList chooserReasons(const ScriptAbility &ability, bool ownOnly)
{
    if (!ability.has(QStringLiteral("Chooser"))) {
        return {};
    }
    const QString chooser = ability.param(QStringLiteral("Chooser")).trimmed();
    const QString owner = ability.param(QStringLiteral("DefinedPlayer")).trimmed();
    const bool you = chooser == QLatin1String("You");
    const bool targeted = chooser == QLatin1String("Targeted") || chooser == QLatin1String("TargetedPlayer");
    // "target player searches their library": the targeted player is the searcher and the chooser.
    // Only the library search: the server reads it for a library origin only (planLibrarySearch).
    const bool targetSearches = targeted && owner.isEmpty() && targetsPlayersOnly(ability) &&
                                ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Library");
    const bool same = chooser == owner || (you && owner.isEmpty() && !targetsPlayersOnly(ability)) || targetSearches;
    // A chooser who is exactly one player the link already knows: one of the trigger's players, or
    // the player the source is attached to. `DefendingPlayer` is Forge's spelling of the attacked player, read only
    // next to the same player as DefinedPlayer$. "An opponent" and a chosen or remembered player stay manual.
    const bool named = PlayerSpec::parse(chooser).usesTriggered() || attachedPlayerForm(chooser) ||
                       (chooser == QLatin1String("DefendingPlayer") &&
                        PlayerSpec::parse(owner).kind == PlayerSpec::Kind::TriggeredDefendingPlayer);
    // `Opponent` is the caster's one opponent, or the one the caster picks. A library search read by another
    // chooser
    // (`You` or an opponent, searching the named player's library) only moves cards into the owner's hand, graveyard or
    // exile; the server reads the same shapes in planSearchBy.
    // A targeted card move (`ValidTgts$` naming cards) or a `Defined$` move has no pick for an opponent to make:
    // manual.
    const bool movesNamedCards = ability.has(QStringLiteral("Defined")) ||
                                 (ability.has(QStringLiteral("ValidTgts")) && !targetsPlayersOnly(ability));
    // "an opponent" is PlayerSpec's every-opponent word (Opponent, Player.Opponent, Player.Other).
    const bool opponent = PlayerSpec::parse(chooser).isOpponentsOnly() && !movesNamedCards;
    const QString destination = ability.param(QStringLiteral("Destination")).trimmed();
    // The pick may also go on top or at the bottom of the owner's library (`Reorder$` then lets the chooser order
    // several); the server reads the same shape (SearchMode::Position in planSearchBy).
    const QString position = ability.param(QStringLiteral("LibraryPosition")).trimmed();
    const bool toPosition = destination == QLatin1String("Library") &&
                            (position == QLatin1String("0") || position == QLatin1String("-1")) &&
                            !ability.has(QStringLiteral("RememberChanged")) && !ability.has(QStringLiteral("Tapped"));
    // Another chooser picks a card to keep in the library and remember (`Reveal$ True`, no position): the copy
    // link plays it later (Knowledge Exploitation).
    const bool rememberInLibrary = destination == QLatin1String("Library") &&
                                   !ability.has(QStringLiteral("LibraryPosition")) &&
                                   !ability.has(QStringLiteral("Tapped")) &&
                                   ability.param(QStringLiteral("RememberChanged")).trimmed() == QLatin1String("True");
    const bool otherSearch =
        (you || opponent) && !ability.has(QStringLiteral("OriginAlternative")) &&
        (toPosition || rememberInLibrary ||
         (!ability.has(QStringLiteral("Reorder")) &&
          (destination == QLatin1String("Hand") || destination == QLatin1String("Graveyard") ||
           destination == QLatin1String("Exile") ||
           // Onto the battlefield under the owner's control (no GainControl$ read here)
           (destination == QLatin1String("Battlefield") && !ability.has(QStringLiteral("GainControl"))))));
    // The caster searches another named player's library and takes the found card onto their own battlefield
    // (Mimeofacture's `DefinedPlayer$ TargetedController | Chooser$ You | GainControl$ True`): planLibrarySearch
    // reads that pair, with the caster answering the pick.
    const bool gainFromOther = you && !owner.isEmpty() && chooserNamesOnePlayer(owner) &&
                               destination == QLatin1String("Battlefield") &&
                               ability.param(QStringLiteral("GainControl")).trimmed() == QLatin1String("True");
    if (ownOnly ? !(same || otherSearch || gainFromOther) : !(same || you || targeted || named || opponent)) {
        return {QStringLiteral("param:ChangeZone.Chooser")};
    }
    return {};
}

/// The params an untargeted pick reads on top of its own, and what a pick aimed at a target player can't
/// do.
QSet<QString> pickParams(const ScriptAbility &ability, QSet<QString> allowed)
{
    allowed.insert(QStringLiteral("Chooser"));
    if (targetsPlayersOnly(ability)) {
        allowed.unite({QStringLiteral("ValidTgts"), QStringLiteral("TargetMin"), QStringLiteral("TargetMax")});
    }
    return allowed;
}

QStringList playerTargetPickReasons(const ScriptAbility &ability)
{
    if (!targetsPlayersOnly(ability)) {
        return {};
    }
    // Another player's hidden pick may be imprinted or remembered for these forms (definedPlayerReasons).
    const QString who = ability.param(QStringLiteral("DefinedPlayer")).trimmed();
    // With no DefinedPlayer$, `Chooser$ Targeted` on a hand pick is the same targeted player (Parallax Nexus).
    const QString chooser = ability.param(QStringLiteral("Chooser")).trimmed();
    // `Chooser$ You` on a hand pick into exile is the caster looking at the target's hand (Thought Prison,
    // Elite Spellbinder): the imprint is kept the same way (the server reads it in the same shape, zone_handler.cpp).
    const bool casterExiles = chooser == QLatin1String("You") &&
                              ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Exile") &&
                              !ability.has(QStringLiteral("RememberChanged"));
    const bool chooserKeeps =
        who.isEmpty() && ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Hand") &&
        (chooser == QLatin1String("Targeted") || chooser == QLatin1String("TargetedPlayer") || casterExiles);
    const bool keepsPick = chooserKeeps || who == QLatin1String("Targeted") || who == QLatin1String("TargetedOwner") ||
                           PlayerSpec::parse(who).kind == PlayerSpec::Kind::TriggeredTarget;
    const bool remembersPick =
        keepsPick && (ability.has(QStringLiteral("Imprint")) || ability.has(QStringLiteral("RememberChanged")));
    if ((!remembersPick && (ability.has(QStringLiteral("Imprint")) ||
                            (!publicPick(ability) && ability.has(QStringLiteral("RememberChanged"))))) ||
        ability.has(QStringLiteral("ForgetOtherRemembered")) || ability.has(QStringLiteral("ForgetOtherTargets"))) {
        return {QStringLiteral("param:ChangeZone.DefinedPlayer")};
    }
    return {};
}

/// `TargetsWithDefinedController$` on a targeted move: the targets must be in the named player's zone
/// (controlled, or owned for a card outside the battlefield). The named player is a player form or a Triggered* form;
/// whether the chain has a triggered player is checked where the chain is (checkChain).
/// `ParentTarget` names the players the earlier link targeted (checkChain needs that link).
QStringList targetsControllerReasons(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("TargetsWithDefinedController"))) {
        return {};
    }
    const QString who = ability.param(QStringLiteral("TargetsWithDefinedController")).trimmed();
    if (who != QLatin1String("ParentTarget") && PlayerSpec::parse(who).kind == PlayerSpec::Kind::Unsupported) {
        return {QStringLiteral("param:ChangeZone.TargetsWithDefinedController")};
    }
    return {};
}

/// `MaxTotalTargetCMC$` / `MaxTotalTargetPower$` on a targeted card move is read by the shared targetLimitReasons()
/// (script_support.cpp), also for Destroy.

/// `TargetsWithDifferentCMC$ True` / `TargetsWithSameCreatureType$ True` / `TargetsWithDifferentNames$ True` on a
/// targeted card move: the targets are compared with each other, so each needs several arrows and cards.
QStringList targetsComparedReasons(const ScriptAbility &ability, const QString &key)
{
    if (!ability.has(key)) {
        return {};
    }
    if (!ability.has(QStringLiteral("ValidTgts")) || ability.has(QStringLiteral("Defined")) ||
        targetsPlayersOnly(ability) || ability.param(key).trimmed() != QLatin1String("True")) {
        return {QStringLiteral("param:ChangeZone.") + key};
    }
    return {};
}

/// `AtRandom$ True` on an untargeted hand, graveyard or sideboard pick: the server picks the cards at random, so
/// nothing a player chooses (`Chooser$`, `Reorder$`, `Optional$`, `Imprint$`, a player target) may be combined with it.
/// `DefinedPlayer$` only names whose zone it is (definedPlayerReasons checks the player), so it may be combined with
/// it.
QStringList atRandomReasons(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("AtRandom"))) {
        return {};
    }
    const QString origin = ability.param(QStringLiteral("Origin")).trimmed();
    // A random creature from a random graveyard entering under the caster's control (Call from the Grave) reads the
    // control change like the hand pick does.
    const bool gainControlOk = ability.param(QStringLiteral("GainControl")).trimmed() == QLatin1String("True") &&
                               origin == QLatin1String("Graveyard");
    // A random card from a targeted player's graveyard (Tariel): the server takes it from that player's zone.
    const bool playerTargetBad =
        ability.has(QStringLiteral("ValidTgts")) &&
        (origin != QLatin1String("Graveyard") || !targetsPlayersOnly(ability) ||
         ability.has(QStringLiteral("Defined")) || ability.has(QStringLiteral("DefinedPlayer")));
    if (ability.param(QStringLiteral("AtRandom")).trimmed() != QLatin1String("True") ||
        (origin != QLatin1String("Hand") && origin != QLatin1String("Graveyard") &&
         origin != QLatin1String("Sideboard")) ||
        ability.has(QStringLiteral("Chooser")) || ability.has(QStringLiteral("Reorder")) ||
        ability.has(QStringLiteral("Optional")) || ability.has(QStringLiteral("Imprint")) ||
        (ability.has(QStringLiteral("GainControl")) && !gainControlOk) || playerTargetBad) {
        return {QStringLiteral("param:ChangeZone.AtRandom")};
    }
    return {};
}

/// `Origin$ Hand,Graveyard` aimed at a target player ("you choose a nonland card from that player's graveyard or
/// hand and exile it"): one card from the two zones of the targeted player, to exile. The server reads the same shape
/// in planChosen.
bool handOrGravePlayerPick(const ScriptAbility &ability)
{
    QStringList zones = ability.param(QStringLiteral("Origin")).split(QLatin1Char(','));
    for (QString &zone : zones) {
        zone = zone.trimmed();
    }
    zones.sort();
    return zones == QStringList{QStringLiteral("Graveyard"), QStringLiteral("Hand")} && targetsPlayersOnly(ability) &&
           !ability.has(QStringLiteral("Defined"));
}

/// Whether `Origin$` names exactly @p zones, in any order.
bool originIs(const ScriptAbility &ability, QStringList zones)
{
    QStringList written = ability.param(QStringLiteral("Origin")).split(QLatin1Char(','));
    for (QString &zone : written) {
        zone = zone.trimmed();
    }
    written.sort();
    zones.sort();
    return written == zones;
}

/// `Origin$ Hand,Graveyard | Library,Graveyard | Hand,Library | Hand,Command`, untargeted and of the caster's own
/// zones: one pick across both zones (the hidden one shown only to the chooser). Of the command zone only commanders
/// are cards. `DefinedPlayer$` / `Chooser$` name whose zones they are and are read by their own paths; `Defined$`
/// leaves the pick to the defined-card paths.
bool ownTwoZonePick(const ScriptAbility &ability)
{
    if (ability.has(QStringLiteral("ValidTgts")) || ability.has(QStringLiteral("Defined")) ||
        ability.has(QStringLiteral("DefinedPlayer")) || ability.has(QStringLiteral("Chooser"))) {
        return false;
    }
    QStringList zones = ability.param(QStringLiteral("Origin")).split(QLatin1Char(','));
    for (QString &zone : zones) {
        zone = zone.trimmed();
    }
    zones.sort();
    return zones == QStringList{QStringLiteral("Command"), QStringLiteral("Hand")} ||
           zones == QStringList{QStringLiteral("Graveyard"), QStringLiteral("Hand")} ||
           zones == QStringList{QStringLiteral("Graveyard"), QStringLiteral("Library")} ||
           zones == QStringList{QStringLiteral("Hand"), QStringLiteral("Library")};
}

QStringList faceDownReasons(const ScriptAbility &ability, const QString &origin, const QString &destination);

/// The untargeted hand-origin move: one card of a hand (the caster's, or DefinedPlayer$'s), picked by it or by
/// Chooser$, to the battlefield, the library (top or bottom) or exile. `Optional$ You` and `Mandatory$` only decide
/// whether the caster may decline. @p fromSideboard reads the same pick out of a sideboard ("outside the game"), which
/// may also go to the hand.
QStringList checkChangeZoneFromHand(const ScriptAbility &ability,
                                    bool playerChosen,
                                    const QMap<QString, QString> *svars,
                                    const QSet<QString> &shared,
                                    bool fromSideboard = false)
{
    static const QSet<QString> allowed = {"ForgetOtherRemembered",
                                          "Origin",
                                          "Destination",
                                          "LibraryPosition",
                                          "ChangeNum",
                                          "ChangeType",
                                          "Mandatory",
                                          "Optional",
                                          "Tapped",
                                          "Attacking",
                                          "Blocking",
                                          "Hidden",
                                          "RememberChanged",
                                          "SelectPrompt",
                                          "ChangeTypeDesc",
                                          "Imprint",
                                          "DefinedPlayer",
                                          "Reorder",
                                          "Shuffle",
                                          "WithCountersType",
                                          "WithCountersAmount",
                                          "AtRandom",
                                          "AttachedTo",
                                          "ExileFaceDown",
                                          "FaceDown",
                                          "FaceDownPower",
                                          "FaceDownToughness",
                                          "FaceDownSetType",
                                          "WithMayLook",
                                          "NoReveal",
                                          "GainControl",
                                          "ForgetChanged",
                                          "Foretold",
                                          "ForetoldCost",
                                          "Unimprint"};
    // A sideboard pick with no Destination$ only reveals and remembers the cards (Extrapolate the
    // Impossible); the server asks for exactly ChangeNum$ cards with different names and keeps them for the next link.
    const bool revealPick = fromSideboard && !ability.has(QStringLiteral("Destination"));
    QSet<QString> readable = allowed;
    if (revealPick) {
        readable.insert(QStringLiteral("Exactly"));
        readable.insert(QStringLiteral("DifferentNames"));
    }
    QStringList reasons =
        checkZoneLinkParams(ability, pickParams(ability, readable), playerChosen, nullptr, shared, {"Optional"});
    if (revealPick) {
        bool numeric = false;
        const int num = ability.param(QStringLiteral("ChangeNum")).trimmed().toInt(&numeric);
        const bool plain = ability.param(QStringLiteral("Exactly")).trimmed() == QLatin1String("True") &&
                           ability.param(QStringLiteral("DifferentNames")).trimmed() == QLatin1String("True") &&
                           ability.param(QStringLiteral("RememberChanged")).trimmed() == QLatin1String("True") &&
                           ability.param(QStringLiteral("Hidden")).trimmed() == QLatin1String("True") && numeric &&
                           num >= 2 && ability.param(QStringLiteral("Reveal")).trimmed() == QLatin1String("True");
        static const QSet<QString> readKeys = {"Origin",     "ChangeNum",      "ChangeType",      "Exactly",
                                               "Hidden",     "Reveal",         "RememberChanged", "DifferentNames",
                                               "SubAbility", "ChangeTypeDesc", "SelectPrompt"};
        bool otherKey = false;
        for (const auto &param : ability.params) {
            otherKey = otherKey || (!readKeys.contains(param.first) && !isIgnoredParam(param.first));
        }
        if (!plain || otherKey) {
            reasons.append(QStringLiteral("param:ChangeZone.Exactly"));
        }
    }
    // `ForgetChanged$ True` drops the moved cards from the remembered set (read by planChosen).
    if (ability.has(QStringLiteral("ForgetChanged")) &&
        ability.param(QStringLiteral("ForgetChanged")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.ForgetChanged"));
    }
    // `NoReveal$ True` on a pick from a hand ("put a card from your hand on top of your library", Sylvan
    // Library): the server shows nothing for a hand pick, so the opt-out only repeats what happens anyway.
    if (ability.has(QStringLiteral("NoReveal")) &&
        ability.param(QStringLiteral("NoReveal")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.NoReveal"));
    }
    reasons.append(handPickAttachedToReasons(ability));
    // "put a creature card from your hand onto the battlefield with a counter on it". A card
    // exiled from the hand with counters (a suspend-like exile) reads the same single-type shapes.
    const QString counterDestination = ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Exile")
                                           ? QStringLiteral("Exile")
                                           : QStringLiteral("Battlefield");
    reasons.append(counterShapeReasons(ability, {fromSideboard ? QStringLiteral("Sideboard") : QStringLiteral("Hand")},
                                       counterDestination, svars));
    // "put a creature card from that player's hand onto the battlefield under your control" (Treacherous Urge).
    // The pick is not planned through the named-taker path, so only the caster is read.
    reasons.append(gainControlReasons(ability, ability.param(QStringLiteral("Destination")).trimmed()));
    reasons.append(shuffleReasons(ability, true));
    reasons.append(atRandomReasons(ability));
    reasons.append(reorderReasons(ability));
    reasons.append(chooserReasons(ability, false));
    reasons.append(playerTargetPickReasons(ability));
    reasons.append(definedPlayerReasons(ability));
    // An optional pick. The server asks with a zero minimum (planChosen): the caster for True / You, the targeted
    // player for Targeted (only beside Chooser$ Targeted, who is the one asked).
    if (ability.has(QStringLiteral("Optional"))) {
        const QString optional = ability.param(QStringLiteral("Optional")).trimmed();
        const bool targetedChooser = ability.param(QStringLiteral("Chooser")).trimmed() == QLatin1String("Targeted");
        if (optional != QLatin1String("True") && optional != QLatin1String("You") &&
            !(optional == QLatin1String("Targeted") && targetedChooser)) {
            reasons.append(QStringLiteral("param:ChangeZone.Optional"));
        }
    }
    reasons.append(checkChangeNum(ability, svars)); // Several cards, or an X amount
    reasons.append(imprintReasons(ability));
    if (ability.has(QStringLiteral("Hidden")) &&
        ability.param(QStringLiteral("Hidden")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.Hidden"));
    }
    // `EACH A & B` on the caster's own hand onto the battlefield (Yuna's Decision) is one optional pick per
    // type, up to one card each, read like the graveyard form. Any other destination or origin stays manual.
    const QStringList eachTypes = eachChangeTypes(ability.param(QStringLiteral("ChangeType")));
    if (eachTypes.isEmpty()) {
        reasons.append(checkChangeType(ability, svars));
    } else {
        if (fromSideboard || ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield")) {
            reasons.append(QStringLiteral("valid:EACH"));
        }
        for (const QString &part : eachTypes) {
            if (part.isEmpty()) {
                reasons.append(QStringLiteral("valid:EACH"));
                continue;
            }
            ScriptAbility one = ability;
            for (auto &pair : one.params) {
                if (pair.first == QLatin1String("ChangeType")) {
                    pair.second = part;
                }
            }
            reasons.append(checkChangeType(one, svars));
        }
        for (const char *key :
             {"ChangeNum", "Reorder", "AtRandom", "Mandatory", "GainControl", "Chooser", "DefinedPlayer", "ValidTgts",
              "Attacking", "Imprint", "AttachedTo", "FaceDown", "WithCountersType"}) {
            if (ability.has(QLatin1String(key))) {
                reasons.append(QStringLiteral("param:ChangeZone.EACH-with-%1").arg(QLatin1String(key)));
            }
        }
    }
    const QString destination = ability.param(QStringLiteral("Destination"), QStringLiteral("(none)")).trimmed();
    // A hand pick into a graveyard (Song of Seasons: "put one of them into your graveyard")
    // moves a card out of the caster's hand, which the server plans like the battlefield or library pick.
    const bool handToGraveyard =
        destination == QLatin1String("Graveyard") && !fromSideboard && originIs(ability, {QStringLiteral("Hand")});
    // Join the Group: "put a legendary creature card from your hand into the command zone" (the card is picked from
    // the caster's own hand; the AlterAttribute link after it makes it the commander).
    const bool handToCommand =
        destination == QLatin1String("Command") && !fromSideboard && originIs(ability, {QStringLiteral("Hand")});
    if (destination != QLatin1String("Battlefield") && destination != QLatin1String("Library") &&
        destination != QLatin1String("Exile") && !handToGraveyard && !handToCommand &&
        !(fromSideboard && destination == QLatin1String("Hand")) && !revealPick) {
        reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
    }
    // A card exiled from the hand goes face down (known to its owner alone). Only exile reads it.
    if (ability.has(QStringLiteral("ExileFaceDown")) &&
        (destination != QLatin1String("Exile") ||
         ability.param(QStringLiteral("ExileFaceDown")).trimmed() != QLatin1String("True"))) {
        reasons.append(QStringLiteral("param:ChangeZone.ExileFaceDown"));
    }
    // `FaceDown$ True` on a pick from the caster's hand onto the battlefield (Tezzeret, Cruel Machinist): the
    // cards enter face down, with the custom P/T and set types faceDownReasons reads.
    reasons.append(
        faceDownReasons(ability, fromSideboard ? QStringLiteral("Sideboard") : QStringLiteral("Hand"), destination));
    // `Foretold$ True` (Ethereal Valkyrie): the card exiled face down from the hand becomes foretold; the server marks
    // it, and `ForetoldCost$ True` gives it the foretell cost "its mana cost reduced by {2}". Only that shape reads
    // them.
    for (const QString &key : {QStringLiteral("Foretold"), QStringLiteral("ForetoldCost")}) {
        if (ability.has(key) &&
            (ability.param(key).trimmed() != QLatin1String("True") || destination != QLatin1String("Exile") ||
             fromSideboard || ability.param(QStringLiteral("ExileFaceDown")).trimmed() != QLatin1String("True") ||
             (key == QLatin1String("ForetoldCost") &&
              ability.param(QStringLiteral("Foretold")).trimmed() != QLatin1String("True")))) {
            reasons.append(QStringLiteral("param:ChangeZone.") + key);
        }
    }
    // `WithMayLook$ True` keeps the face-down exiled card lookable by the chooser (Scroll Rack); only that shape
    // reads it (planChosen keeps the permission, zone_handler).
    if (ability.has(QStringLiteral("WithMayLook")) &&
        (ability.param(QStringLiteral("WithMayLook")).trimmed() != QLatin1String("True") ||
         destination != QLatin1String("Exile") ||
         ability.param(QStringLiteral("ExileFaceDown")).trimmed() != QLatin1String("True"))) {
        reasons.append(QStringLiteral("param:ChangeZone.WithMayLook"));
    }
    const QString tapped = ability.param(QStringLiteral("Tapped"), QStringLiteral("False")).trimmed();
    if ((tapped != QLatin1String("True") && tapped != QLatin1String("False")) ||
        (tapped == QLatin1String("True") && destination != QLatin1String("Battlefield"))) {
        reasons.append(QStringLiteral("param:ChangeZone.Tapped"));
    }
    reasons.append(attackingReasons(ability, true)); // param:ChangeZone.Attacking (not ninjutsu)
    reasons.append(blockingReasons(ability));        // param:ChangeZone.Blocking (TriggeredAttacker)
    reasons.append(forgetOtherReasons(ability));
    return reasons;
}

} // namespace

bool picksOneOfEachFromGraveyard(const ScriptAbility &ability)
{
    const QString from = ability.param(QStringLiteral("Origin")).trimmed();
    return ability.api == QLatin1String("ChangeZone") && !ability.has(QStringLiteral("Defined")) &&
           !ability.has(QStringLiteral("ValidTgts")) &&
           (from == QLatin1String("Graveyard") || from == QLatin1String("Graveyard,Exile") ||
            from == QLatin1String("Hand") || from == QLatin1String("Exile,Graveyard")) &&
           !eachChangeTypes(ability.param(QStringLiteral("ChangeType"))).isEmpty();
}

/// `Origin$ Exile | Destination$ Battlefield | ChangeType$ Land.IsRemembered | Hidden$ True | GainControl$
/// True` (Rona, Tolarian Obliterator): the pick is bounded by the cards an earlier link remembered (every alternative
/// of ChangeType$ names `IsRemembered`), wherever those are exiled, and the one picked enters under the caster's
/// control (CR 110.2a). The server reads the pool in planChosen.
bool rememberedGainControlPick(const ScriptAbility &ability)
{
    if (ability.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Exile") ||
        ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") ||
        ability.param(QStringLiteral("Hidden")).trimmed() != QLatin1String("True") ||
        ability.has(QStringLiteral("DefinedPlayer")) || ability.has(QStringLiteral("ChooseFromDefined"))) {
        return false;
    }
    const QStringList alternatives = ability.param(QStringLiteral("ChangeType")).split(QLatin1Char(','));
    return std::all_of(alternatives.cbegin(), alternatives.cend(), [](const QString &each) {
        return each.contains(QLatin1String("IsRemembered")) && !each.contains(QLatin1String("!IsRemembered"));
    });
}

/// Whether the cards @p type (one alternative of a `ChangeType$`) matches are all the picker's own.
static bool namesOwnCards(const QString &type, const QMap<QString, QString> *svars)
{
    static const QRegularExpression own(QStringLiteral("(?<!!)You(Own|Ctrl)\\b"));
    if (type.contains(own)) {
        return true;
    }
    // `Creature.cmcEQV` with `V:Count$ValidGraveyard Creature.YouOwn$GreatestCardManaCost` (Davriel, Soul Broker): "the
    // highest mana value from among cards in your graveyard" says whose graveyard it is only in the SVar.
    static const QRegularExpression equalTo(QStringLiteral("[.+]\\w+?EQ([A-Za-z]\\w*)"));
    const QRegularExpressionMatch match = equalTo.match(type);
    if (!match.hasMatch() || !svars) {
        return false;
    }
    const QString amount = svars->value(match.captured(1)).trimmed();
    return amount.startsWith(QLatin1String("Count$ValidGraveyard ")) && amount.contains(QLatin1String("$Greatest")) &&
           amount.contains(own);
}

bool picksFromEveryGraveyard(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    const QStringList origins = splitTrimmed(ability.param(QStringLiteral("Origin")), QLatin1Char(','));
    if (!origins.contains(QLatin1String("Graveyard")) ||
        !std::all_of(origins.cbegin(), origins.cend(), [](const QString &zone) {
            return zone == QLatin1String("Graveyard") || zone == QLatin1String("Exile");
        })) {
        return false;
    }
    for (const char *key : {"DefinedPlayer", "ValidTgts", "Defined", "ChooseFromDefined"}) {
        if (ability.has(QLatin1String(key))) {
            return false;
        }
    }
    const QString changeType = ability.param(QStringLiteral("ChangeType")).trimmed();
    if (changeType.isEmpty()) {
        return ability.has(QStringLiteral("GainControl"));
    }
    const QStringList each = eachChangeTypes(changeType);
    const QStringList alternatives = each.isEmpty() ? changeType.split(QLatin1Char(',')) : each;
    return !std::all_of(alternatives.cbegin(), alternatives.cend(),
                        [&](const QString &type) { return namesOwnCards(type, svars); });
}

namespace
{

/// The caster picks cards from a graveyard, untargeted (`Hidden$ True`, `ChangeType$`, `ChangeNum$`):
/// "return up to two creature cards from your graveyard to your hand". The graveyard is public, so the options are
/// shown to the chooser only as a courtesy of the prompt. Destinations: hand, battlefield (`Tapped$`), library (top or
/// bottom) and exile. `DefinedPlayer$` / `Chooser$` name whose graveyard and who picks; picksFromEveryGraveyard() says
/// when it is any player's. `GainControl$ True` puts the card onto the battlefield under the caster's
/// control.
QStringList checkChangeZoneFromGraveyard(const ScriptAbility &ability,
                                         bool playerChosen,
                                         const QMap<QString, QString> *svars,
                                         const QSet<QString> &shared)
{
    static const QSet<QString> allowed = {"ForgetOtherRemembered",
                                          "Origin",
                                          "Destination",
                                          "LibraryPosition",
                                          "ChangeNum",
                                          "ChangeType",
                                          "Mandatory",
                                          "Tapped",
                                          "Attacking",
                                          "Hidden",
                                          "Optional",
                                          "OptionalPrompt", // only the question text; the pick is the same
                                          "RememberChanged",
                                          "RememberLKI",
                                          "SelectPrompt",
                                          "ChangeTypeDesc",
                                          "Imprint",
                                          "DefinedPlayer",
                                          "Reorder",
                                          "GainControl",
                                          "Shuffle",
                                          "WithCountersType",
                                          "WithCountersAmount",
                                          "AtRandom",
                                          "ChooseFromDefined",
                                          "DifferentNames",
                                          "ForgetChanged",
                                          "Unimprint",
                                          "AnyNumber",
                                          "MinTotalCMC",
                                          "DifferentCMC",
                                          "WithTotalPower",
                                          "WithTotalCardTypes"};
    QStringList reasons =
        checkZoneLinkParams(ability, pickParams(ability, allowed), playerChosen, nullptr, shared, {"Optional"});
    // `MinTotalCMC$ N` is a CollectEvidence payment: a literal least total mana value for an exile pick out of
    // the graveyard (planChosen checks the total).
    if (ability.has(QStringLiteral("MinTotalCMC"))) {
        bool literal = false;
        const int least = ability.param(QStringLiteral("MinTotalCMC")).trimmed().toInt(&literal);
        if (!literal || least < 1 || ability.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Graveyard") ||
            ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Exile") ||
            ability.param(QStringLiteral("Hidden")).trimmed() != QLatin1String("True") ||
            ability.has(
                QStringLiteral("ChangeNum"))) { // planChosen ignores ChangeNum$ here, so don't pretend it counts
            reasons.append(QStringLiteral("param:ChangeZone.MinTotalCMC"));
        }
    }
    // `DifferentCMC$`, `WithTotalPower$` and `WithTotalCardTypes$` shape the pick out of the graveyard
    // as a whole (planChosen checks the set). A forced, random or per-type pick could have no legal answer or more
    // than one reading, so it stays manual.
    const bool wholePick = ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Graveyard") &&
                           !ability.has(QStringLiteral("Mandatory")) && !ability.has(QStringLiteral("AtRandom")) &&
                           eachChangeTypes(ability.param(QStringLiteral("ChangeType"))).isEmpty();
    for (const char *key : {"DifferentCMC", "WithTotalPower", "WithTotalCardTypes"}) {
        const QString name = QLatin1String(key);
        if (!ability.has(name)) {
            continue;
        }
        const QString value = ability.param(name).trimmed();
        bool readable = false;
        if (name == QLatin1String("DifferentCMC")) {
            readable = value == QLatin1String("True");
        } else if (name == QLatin1String("WithTotalCardTypes")) {
            readable = value.toInt() >= 1;
        } else {
            bool literal = false;
            const int most = value.toInt(&literal);
            const CountExpr expr = svars ? CountExpr::parseAmount(value, *svars) : CountExpr();
            readable = literal ? most >= 0 : svars && expr.isSupported() && !expr.usesTargetBeyondController();
        }
        if (!wholePick || !readable) {
            reasons.append(QStringLiteral("param:ChangeZone.") + name);
        }
    }
    // `AnyNumber$ True` lets the chooser take none up to every matching card (up to ChangeNum$ when
    // it is given); read by planChosen. Another value stays manual.
    if (ability.has(QStringLiteral("AnyNumber")) &&
        ability.param(QStringLiteral("AnyNumber")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.AnyNumber"));
    }
    // `ForgetChanged$ True` drops the moved cards from the remembered set (read by planChosen).
    if (ability.has(QStringLiteral("ForgetChanged")) &&
        ability.param(QStringLiteral("ForgetChanged")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.ForgetChanged"));
    }
    // `DifferentNames$ True` on the pick: no two picked cards share a name (planChosen refuses a
    // repeated name, like a library search). Any other value stays manual.
    if (ability.has(QStringLiteral("DifferentNames")) &&
        ability.param(QStringLiteral("DifferentNames")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.DifferentNames"));
    }
    // The moved cards are remembered (the server keeps them like RememberChanged).
    if (ability.has(QStringLiteral("RememberLKI")) &&
        ability.param(QStringLiteral("RememberLKI")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.RememberLKI"));
    }
    // The pick is made among the cards a Defined$ value names (`TriggeredCards`, `Remembered`...), which the
    // server resolves in planChosen. A value it can't read stays manual.
    if (ability.has(QStringLiteral("ChooseFromDefined"))) {
        const QString value = ability.param(QStringLiteral("ChooseFromDefined")).trimmed();
        if (value.isEmpty() || !DefinedSpec::parse(value).isSupported()) {
            reasons.append(QStringLiteral("param:ChangeZone.ChooseFromDefined"));
        }
    }
    // "return a creature card from your graveyard to the battlefield with a counter on it".
    reasons.append(counterShapeReasons(ability, {QStringLiteral("Graveyard")}, QStringLiteral("Battlefield"), svars));
    reasons.append(shuffleReasons(ability, true));
    reasons.append(atRandomReasons(ability));
    reasons.append(reorderReasons(ability));
    reasons.append(chooserReasons(ability, false));
    reasons.append(playerTargetPickReasons(ability));
    reasons.append(definedPlayerReasons(ability));
    // An optional pick. The server asks with a zero minimum (planChosen): the caster for True / You, the
    // targeted player for Targeted (only beside Chooser$ Targeted, who is the one asked).
    if (ability.has(QStringLiteral("Optional"))) {
        const QString optional = ability.param(QStringLiteral("Optional")).trimmed();
        const bool targetedChooser = ability.param(QStringLiteral("Chooser")).trimmed() == QLatin1String("Targeted");
        if (optional != QLatin1String("True") && optional != QLatin1String("You") &&
            !(optional == QLatin1String("Targeted") && targetedChooser)) {
            reasons.append(QStringLiteral("param:ChangeZone.Optional"));
        }
    }
    // The caster (`True` / `You`) gets a card picked from a graveyard onto the battlefield. The pick
    // is not a targeted or Defined$ move, so a named taker is not planned here.
    reasons.append(gainControlReasons(ability, ability.param(QStringLiteral("Destination")).trimmed()));
    // Forge reads a move with no ValidTgts$ and no Defined$ as a hidden pick even when Hidden$ is left out; the
    // server does the same. Only a link that has an arrow (a player target) without Hidden$ names its card by it.
    if (ability.param(QStringLiteral("Hidden")).trimmed() != QLatin1String("True") &&
        ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:none")); // a graveyard card is named by an arrow unless Hidden$ is set
    }
    reasons.append(checkChangeNum(ability, svars));
    reasons.append(imprintReasons(ability));
    // `EACH A & B` ("a creature card and/or a land card") is one pick per type, up to one card each. A
    // count, an order, a random pick, a forced pick or another player's graveyard would need its own reading.
    const QStringList each = eachChangeTypes(ability.param(QStringLiteral("ChangeType")));
    if (each.isEmpty()) {
        reasons.append(checkChangeType(ability, svars));
    } else {
        for (const QString &part : each) {
            if (part.isEmpty()) {
                reasons.append(QStringLiteral("valid:EACH"));
                continue;
            }
            ScriptAbility one = ability;
            for (auto &pair : one.params) {
                if (pair.first == QLatin1String("ChangeType")) {
                    pair.second = part;
                }
            }
            reasons.append(checkChangeType(one, svars));
        }
        for (const char *key : {"ChangeNum", "Reorder", "AtRandom", "Mandatory", "GainControl", "Chooser",
                                "DefinedPlayer", "ValidTgts", "Attacking"}) {
            if (ability.has(QLatin1String(key))) {
                reasons.append(QStringLiteral("param:ChangeZone.EACH-with-%1").arg(QLatin1String(key)));
            }
        }
    }
    const QString destination = ability.param(QStringLiteral("Destination"), QStringLiteral("(none)")).trimmed();
    static const QSet<QString> destinations = {"Hand", "Battlefield", "Library", "Exile"};
    if (!destinations.contains(destination)) {
        reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
    }
    const QString tapped = ability.param(QStringLiteral("Tapped"), QStringLiteral("False")).trimmed();
    if ((tapped != QLatin1String("True") && tapped != QLatin1String("False")) ||
        (tapped == QLatin1String("True") && destination != QLatin1String("Battlefield"))) {
        reasons.append(QStringLiteral("param:ChangeZone.Tapped"));
    }
    reasons.append(attackingReasons(ability)); // param:ChangeZone.Attacking (not ninjutsu)
    reasons.append(forgetOtherReasons(ability));
    return reasons;
}

/// An untargeted `Origin$ Graveyard,Exile` move that names no card (no `Defined$`, `ChangeType$`, chooser or
/// `ChooseFromDefined$`) moves the source card itself. The resolver reads it as `Defined$ Self`.
bool selfFromGraveyardOrExile(const ScriptAbility &ability)
{
    // Only an activated ability: a trigger (Quagnoth's Discarded) has no source permanent to read `Self` from.
    if (ability.kind != QLatin1String("AB")) {
        return false;
    }
    const QString zones = ability.param(QStringLiteral("Origin")).trimmed();
    if (zones != QLatin1String("Graveyard,Exile") && zones != QLatin1String("Exile,Graveyard")) {
        return false;
    }
    for (const char *key : {"ValidTgts", "Defined", "ChangeType", "Chooser", "DefinedPlayer", "ChooseFromDefined",
                            "AtRandom", "ChangeNum"}) {
        if (ability.has(QLatin1String(key))) {
            return false;
        }
    }
    return true;
}

/// `Origin$ Graveyard,Exile`: the graveyard pick among the cards this resolve remembered ("a land card from among the
/// cards milled this way"), wherever of the two they went. Only an all-`IsRemembered`/`IsImprinted` type: any other
/// pick across both zones, and a move to exile, stay manual.
QStringList checkChangeZoneFromGraveyardOrExile(const ScriptAbility &ability,
                                                bool playerChosen,
                                                const QMap<QString, QString> *svars,
                                                const QSet<QString> &shared)
{
    QStringList reasons = checkChangeZoneFromGraveyard(ability, playerChosen, svars, shared);
    if (ability.has(QStringLiteral("AtRandom"))) {
        reasons.append(QStringLiteral("param:ChangeZone.AtRandom")); // origin is two zones: a pick, not a random card
    }
    QStringList types = eachChangeTypes(ability.param(QStringLiteral("ChangeType"))); // EACH A & B, else A,B
    if (types.isEmpty()) {
        types = ability.param(QStringLiteral("ChangeType")).split(QLatin1Char(','));
    }
    const bool remembered = std::all_of(types.cbegin(), types.cend(), [](const QString &type) {
        static const QRegularExpression selectorSep(QStringLiteral("[.+]"));
        const QStringList words = type.trimmed().split(selectorSep);
        // `IsImprinted` names the cards a Mill link kept on the source ("a land card milled this way",
        // Blanchwood Prowler); the server reads it like the remembered cards.
        return words.contains(QLatin1String("IsRemembered")) || words.contains(QLatin1String("IsImprinted"));
    });
    if (!remembered) {
        reasons.append(QStringLiteral("zone:ChangeZone.Origin.") + ability.param(QStringLiteral("Origin")).trimmed());
    }
    if (ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Exile")) {
        reasons.append(QStringLiteral("zone:ChangeZone.Destination.Exile"));
    }
    return reasons;
}

/// `AttachedTo$ Self | ParentTarget` on the caster's own two-zone pick onto the battlefield ("put an Aura or
/// Equipment card from your hand or graveyard onto the battlefield attached to NICKNAME"): the one card picked enters
/// attached to the source or to the parent link's target. Another host, several cards or another entering state stays
/// manual. Like handPickAttachedToReasons, but the pick spans two zones.
QStringList twoZonePickAttachedToReasons(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("AttachedTo"))) {
        return {};
    }
    const QString host = ability.param(QStringLiteral("AttachedTo")).trimmed();
    bool ok = (host == QLatin1String("Self") || host == QLatin1String("ParentTarget")) &&
              ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Battlefield") &&
              ability.param(QStringLiteral("ChangeNum"), QStringLiteral("1")).trimmed() == QLatin1String("1");
    for (const char *key : {"DefinedPlayer", "Chooser", "Reorder", "Attacking", "Imprint", "Shuffle", "AtRandom",
                            "RememberChanged", "ForgetOtherRemembered"}) {
        ok = ok && !ability.has(QLatin1String(key));
    }
    return ok ? QStringList() : QStringList{QStringLiteral("param:ChangeZone.AttachedTo")};
}

/// The caster picks from two of their own zones, untargeted (`Origin$ Hand,Graveyard | Library,Graveyard |
/// Hand,Library`): one pick across both, the hidden zone's cards shown only to the chooser. It goes to the battlefield
/// (`Tapped$`), the hand, exile or the library (top or bottom). `Hidden$ True` repeats what a pick does (private); a
/// library pick reads `ChangeNum$`, `ChangeType$`, `Mandatory$`/`Optional$`, `AttachedTo$` (to the battlefield),
/// counters, `RememberChanged$` and a shuffle into the library, as the single-zone picks do.
QStringList checkChangeZoneOwnTwoZonePick(const ScriptAbility &ability,
                                          bool playerChosen,
                                          const QMap<QString, QString> *svars,
                                          const QSet<QString> &shared)
{
    static const QSet<QString> allowed = {"Origin",           "Destination",
                                          "LibraryPosition",  "ChangeNum",
                                          "ChangeType",       "ChangeTypeDesc",
                                          "Mandatory",        "Tapped",
                                          "Hidden",           "RememberChanged",
                                          "SelectPrompt",     "Imprint",
                                          "Reorder",          "Shuffle",
                                          "AttachedTo",       "Optional",
                                          "NoReveal",         "ForgetOtherRemembered",
                                          "WithCountersType", "WithCountersAmount"};
    // Hand,Command is read only as a pick onto the battlefield (Next of Kin): a commander leaving the command zone any
    // other way, or with an entry rider, stays manual.
    static const QSet<QString> commandAllowed = {"Origin",    "Destination",     "ChangeType",   "ChangeTypeDesc",
                                                 "Mandatory", "RememberChanged", "SelectPrompt", "Hidden"};
    const bool withCommand = originIs(ability, {QStringLiteral("Command"), QStringLiteral("Hand")});
    QStringList reasons =
        checkZoneLinkParams(ability, withCommand ? commandAllowed : allowed, playerChosen, svars, shared, {"Optional"});
    reasons.append(checkChangeNum(ability, svars));
    reasons.append(checkChangeType(ability, svars));
    reasons.append(tappedReasons(ability));
    reasons.append(attackingReasons(ability));
    reasons.append(forgetOtherReasons(ability));
    reasons.append(shuffleReasons(ability, true));
    reasons.append(reorderReasons(ability));
    reasons.append(twoZonePickAttachedToReasons(ability));
    // A pick is private: Hidden$ False would name the card to the table.
    if (ability.has(QStringLiteral("Hidden")) &&
        ability.param(QStringLiteral("Hidden")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.Hidden"));
    }
    // The pick shows nothing to the others, so NoReveal$ only repeats it; it can't say so beside Reveal$ True.
    if (ability.has(QStringLiteral("NoReveal")) &&
        (ability.param(QStringLiteral("NoReveal")).trimmed() != QLatin1String("True") ||
         ability.param(QStringLiteral("Reveal")).trimmed() == QLatin1String("True"))) {
        reasons.append(QStringLiteral("param:ChangeZone.NoReveal"));
    }
    // `Optional$ You` asks the caster like `Optional$ True` (Kastral, the Windcrested): the generic param check
    // refuses anything but True, so accept both here.
    if (ability.has(QStringLiteral("Optional"))) {
        const QString optional = ability.param(QStringLiteral("Optional")).trimmed();
        if (optional != QLatin1String("True") && optional != QLatin1String("You")) {
            reasons.append(QStringLiteral("param:ChangeZone.Optional"));
        }
    }
    // The counters go onto a battlefield entry, from either zone (the pick reads both).
    reasons.append(counterShapeReasons(ability, {QStringLiteral("Hand,Graveyard"), QStringLiteral("Graveyard,Hand")},
                                       QStringLiteral("Battlefield"), svars));
    const QString destination = ability.param(QStringLiteral("Destination"), QStringLiteral("(none)")).trimmed();
    const bool toLibrary = destination == QLatin1String("Library");
    static const QSet<QString> destinations = {"Hand", "Battlefield", "Library", "Exile"};
    if (!destinations.contains(destination) || (withCommand && destination != QLatin1String("Battlefield"))) {
        reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
    }
    // A card put into the library lands on the top or bottom; several cards picked need an order or a shuffle.
    if (ability.has(QStringLiteral("LibraryPosition")) && !toLibrary) {
        reasons.append(QStringLiteral("param:ChangeZone.LibraryPosition"));
    }
    return reasons;
}

/// `Origin$ Battlefield,Hand` or `Battlefield,Hand,Graveyard` to exile, untargeted: each acting player
/// (`DefinedPlayer$ You | Player`, or none for the caster) picks X cards of their own across those zones, a permanent
/// they control among them, and every pick leaves together (Descent into Madness, Lich's Mastery). Only a mandatory
/// pick is read: a "may" or a random pick stays manual.
bool acrossBattlefieldPick(const ScriptAbility &ability)
{
    if (ability.has(QStringLiteral("ValidTgts")) || ability.has(QStringLiteral("Defined")) ||
        ability.has(QStringLiteral("Chooser"))) {
        return false;
    }
    return originIs(ability, {QStringLiteral("Battlefield"), QStringLiteral("Hand")}) ||
           originIs(ability, {QStringLiteral("Battlefield"), QStringLiteral("Hand"), QStringLiteral("Graveyard")});
}

QStringList checkChangeZoneAcrossBattlefield(const ScriptAbility &ability,
                                             bool playerChosen,
                                             const QMap<QString, QString> *svars,
                                             const QSet<QString> &shared)
{
    static const QSet<QString> allowed = {"Origin",    "Destination", "ChangeNum",    "ChangeType",
                                          "Mandatory", "Hidden",      "DefinedPlayer"};
    QStringList reasons = checkZoneLinkParams(ability, allowed, playerChosen, svars, shared);
    reasons.append(checkChangeNum(ability, svars));
    reasons.append(checkChangeType(ability, svars));
    const QString who = ability.param(QStringLiteral("DefinedPlayer")).trimmed();
    // Every opponent (Nicol Bolas, Dragon-God: "each opponent exiles a card from their hand or a permanent they
    // control"): each opponent in turn order picks one card of their own across both zones. The words are
    // read through PlayerSpec, as the server's acrossBattlefield reads them.
    const PlayerSpec acting = PlayerSpec::parse(who);
    if (ability.has(QStringLiteral("DefinedPlayer")) && acting.kind != PlayerSpec::Kind::You &&
        acting.kind != PlayerSpec::Kind::Each && !acting.isOpponentsOnly()) {
        reasons.append(QStringLiteral("param:ChangeZone.DefinedPlayer"));
    }
    // The pick is forced (nobody may decline) and private, and it only ever goes to exile.
    if (ability.param(QStringLiteral("Mandatory")).trimmed() != QLatin1String("True") ||
        !ability.has(QStringLiteral("ChangeNum"))) {
        reasons.append(QStringLiteral("zone:ChangeZone.Origin.") + ability.param(QStringLiteral("Origin")).trimmed());
    }
    if (ability.has(QStringLiteral("Hidden")) &&
        ability.param(QStringLiteral("Hidden")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.Hidden"));
    }
    if (ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Exile")) {
        reasons.append(QStringLiteral("zone:ChangeZone.Destination.") +
                       ability.param(QStringLiteral("Destination")).trimmed());
    }
    reasons.removeDuplicates();
    return reasons;
}

/// The caster picks from their own exile (or their command zone), untargeted ("you may put a land
/// card from among the exiled cards onto the battlefield", "return a creature card you own from exile to your hand").
/// Forge reads a move with no `ValidTgts$` and no `Defined$` as a hidden pick even when `Hidden$` is left out, so
/// only `Hidden$ False` (or a target or a Defined$ card) leaves this form. An exile pick needs a `ChangeType$` (it may
/// or may not name the remembered cards); a command-zone pick may leave it out (every commander is a candidate). To the
/// hand or the battlefield; `ForgetChanged$ True` drops the picked cards from the remembered set. Another chooser and
/// any other entering state stay manual.
bool exilePickForm(const ScriptAbility &ability)
{
    const QString from = ability.param(QStringLiteral("Origin")).trimmed();
    if (ability.has(QStringLiteral("ValidTgts")) || ability.has(QStringLiteral("Defined")) ||
        (from != QLatin1String("Exile") && from != QLatin1String("Command"))) {
        return false;
    }
    const QString hidden = ability.param(QStringLiteral("Hidden")).trimmed();
    // `ChooseFromDefined$` names the cards to pick among (`ExiledWithSource`), so no `ChangeType$` is needed.
    // A command-zone pick names no type either: every commander there is a candidate (the server's commandPick).
    const bool namesCards = !ability.param(QStringLiteral("ChangeType")).trimmed().isEmpty() ||
                            ability.has(QStringLiteral("ChooseFromDefined"));
    return (namesCards || from == QLatin1String("Command")) &&
           (hidden == QLatin1String("True") || !ability.has(QStringLiteral("Hidden")));
}

/// An untargeted exile pick whose `DefinedPlayer$` is the trigger's player, who is also the chooser when
/// `Chooser$` is given. Only a pick onto the battlefield or into the hand, with no control change.
bool triggeredPickerForm(const ScriptAbility &ability)
{
    const QString destination = ability.param(QStringLiteral("Destination")).trimmed();
    return ability.param(QStringLiteral("DefinedPlayer")).trimmed() == QLatin1String("TriggeredPlayer") &&
           (!ability.has(QStringLiteral("Chooser")) ||
            ability.param(QStringLiteral("Chooser")).trimmed() == QLatin1String("TriggeredPlayer")) &&
           ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Exile") &&
           (destination == QLatin1String("Battlefield") || destination == QLatin1String("Hand")) &&
           !ability.has(QStringLiteral("GainControl")) && !ability.has(QStringLiteral("AtRandom")) &&
           !ability.has(QStringLiteral("ChooseFromDefined"));
}

QStringList checkChangeZoneFromExilePick(const ScriptAbility &ability,
                                         bool playerChosen,
                                         const QMap<QString, QString> *svars,
                                         const QSet<QString> &shared)
{
    static const QSet<QString> allowed = {"ForgetOtherRemembered",
                                          "Origin",
                                          "Destination",
                                          "ChangeNum",
                                          "ChangeType",
                                          "Mandatory",
                                          "Tapped",
                                          "Hidden",
                                          "RememberChanged",
                                          "ForgetChanged",
                                          "Unimprint",
                                          "Imprint",
                                          "SelectPrompt",
                                          "ChangeTypeDesc",
                                          "GainControl",
                                          "ChooseFromDefined",
                                          "AtRandom",
                                          "WithCountersType",
                                          "WithCountersAmount"};
    // `DefinedPlayer$ TriggeredPlayer` (with no Chooser$ or the same one) names whose exile is searched and who
    // picks: the player whose step the trigger is (Omen Machine, Dimensional Breach). The server asks that player.
    const bool triggeredPicker = triggeredPickerForm(ability);
    QSet<QString> pickAllowed = pickParams(ability, allowed);
    if (triggeredPicker) {
        pickAllowed.insert(QStringLiteral("DefinedPlayer"));
    }
    QStringList reasons = checkZoneLinkParams(ability, pickAllowed, playerChosen, nullptr, shared);
    // The pick is made among the cards a Defined$ value names (`ExiledWithSource`); `AtRandom$ True` picks one
    // of them at random instead of asking. Both read by planChosen.
    if (ability.has(QStringLiteral("ChooseFromDefined"))) {
        const QString value = ability.param(QStringLiteral("ChooseFromDefined")).trimmed();
        if (value.isEmpty() || !DefinedSpec::parse(value).isSupported()) {
            reasons.append(QStringLiteral("param:ChangeZone.ChooseFromDefined"));
        }
    }
    // A random pick is read among a bounded pool: the cards a Defined$ value names, or the source's exiled-with
    // cards (both known to the effect).
    if (ability.has(QStringLiteral("AtRandom")) &&
        (ability.param(QStringLiteral("AtRandom")).trimmed() != QLatin1String("True") ||
         (!ability.has(QStringLiteral("ChooseFromDefined")) &&
          !ability.param(QStringLiteral("ChangeType")).contains(QLatin1String("ExiledWithSource"))))) {
        reasons.append(QStringLiteral("param:ChangeZone.AtRandom"));
    }
    // The chooser answers the pick (Invasion of Alara: the caster picks one of the exiled cards), which
    // the server's pick reads through planForChoosers. A DefinedPlayer$ is not read by this pick's pool, and a set of
    // players can't answer as one.
    if ((ability.has(QStringLiteral("DefinedPlayer")) && !triggeredPicker) ||
        (ability.has(QStringLiteral("Chooser")) && !chooserNamesOnePlayer(ability.param(QStringLiteral("Chooser"))))) {
        reasons.append(QStringLiteral("param:ChangeZone.Chooser"));
    }
    // `GainControl$ True` takes the cards exiled with the source (any player's exile) onto the battlefield under
    // the caster's control; the server reads no other exile pick with it.
    if (ability.has(QStringLiteral("GainControl")) &&
        (!gainControlReasons(ability, ability.param(QStringLiteral("Destination")).trimmed(),
                             QStringLiteral("ChangeZone"), GainControlForms::TrueOnly)
              .isEmpty() ||
         ability.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Exile") ||
         ability.has(QStringLiteral("ForgetChanged")) ||
         (!ability.param(QStringLiteral("ChangeType")).contains(QLatin1String("ExiledWithSource")) &&
          !rememberedGainControlPick(ability)))) {
        reasons.append(QStringLiteral("param:ChangeZone.GainControl"));
    }
    reasons.append(checkChangeNum(ability, svars));
    reasons.append(checkChangeType(ability, svars));
    // Counters on the picked cards as they enter (a card exiled with the source returning to the
    // battlefield with a finality counter). The command zone is the same pick. The shared reader judges the rest.
    reasons.append(counterShapeReasons(ability, {QStringLiteral("Exile"), QStringLiteral("Command")},
                                       QStringLiteral("Battlefield"), svars));
    if (ability.has(QStringLiteral("ForgetChanged")) &&
        ability.param(QStringLiteral("ForgetChanged")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.ForgetChanged"));
    }
    // `Imprint$ True` keeps the picked cards on the source (planChosen does it after the move).
    if (ability.has(QStringLiteral("Imprint")) &&
        ability.param(QStringLiteral("Imprint")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.Imprint"));
    }
    reasons.append(imprintReasons(ability).filter(QStringLiteral("Unimprint")));
    const QString destination = ability.param(QStringLiteral("Destination"), QStringLiteral("(none)")).trimmed();
    // "put a card an opponent owns from exile into its owner's graveyard": Origin$ Exile only, every alternative
    // of ChangeType$ naming `OppOwn` so the pick spans the opponents' exile, and nothing that decides how it moves.
    bool oppOwnToGrave = false;
    if (destination == QLatin1String("Graveyard") &&
        ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Exile") &&
        ability.param(QStringLiteral("Hidden")).trimmed() == QLatin1String("True")) {
        const QStringList alternatives = ability.param(QStringLiteral("ChangeType")).split(QLatin1Char(','));
        oppOwnToGrave = std::all_of(alternatives.cbegin(), alternatives.cend(), [](const QString &each) {
            return each.contains(QLatin1String("OppOwn")) && !each.contains(QLatin1String("!OppOwn"));
        });
        for (const char *key : {"GainControl", "ForgetChanged", "RememberChanged", "Tapped"}) {
            oppOwnToGrave = oppOwnToGrave && !ability.has(QLatin1String(key));
        }
    }
    if (destination != QLatin1String("Hand") && destination != QLatin1String("Battlefield") && !oppOwnToGrave &&
        !(destination == QLatin1String("Graveyard") &&
          ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Exile"))) {
        reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
    }
    const QString tapped = ability.param(QStringLiteral("Tapped"), QStringLiteral("False")).trimmed();
    if ((tapped != QLatin1String("True") && tapped != QLatin1String("False")) ||
        (tapped == QLatin1String("True") && destination != QLatin1String("Battlefield"))) {
        reasons.append(QStringLiteral("param:ChangeZone.Tapped"));
    }
    reasons.append(forgetOtherReasons(ability));
    // `Origin$ Command` is the same pick from the caster's command zone (their commanders). Nothing there is
    // remembered, so ForgetChanged$ has nothing to forget.
    if (ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Command") &&
        ability.has(QStringLiteral("ForgetChanged"))) {
        reasons.append(QStringLiteral("param:ChangeZone.ForgetChanged"));
    }
    return reasons;
}

/// The caster picks permanents off the battlefield, untargeted (`Hidden$ True`, `ChangeType$`, `ChangeNum$`):
/// "return a creature you control to its owner's hand". The candidates are every permanent matching `ChangeType$`
/// (`YouCtrl` and the like narrow it), picked by the caster, then moved like a targeted battlefield move. Destinations:
/// hand, graveyard, exile and library (top or bottom). Another player choosing (`Chooser$`, `DefinedPlayer$`) stays
/// manual.
QStringList checkChangeZoneFromBattlefieldPick(const ScriptAbility &ability,
                                               bool playerChosen,
                                               const QMap<QString, QString> *svars,
                                               const QSet<QString> &shared)
{
    static const QSet<QString> allowed = {
        "Origin",   "Destination",      "LibraryPosition",    "ChangeNum",     "ChangeType",      "Mandatory",
        "Hidden",   "SelectPrompt",     "ChangeTypeDesc",     "DefinedPlayer", "RememberChanged", "RememberLKI",
        "Optional", "WithCountersType", "WithCountersAmount", "ExileFaceDown"};
    QStringList reasons =
        checkZoneLinkParams(ability, pickParams(ability, allowed), playerChosen, nullptr, shared, {"Optional"});
    // The picked permanents are exiled face down (Expose the Culprit); only a move to exile reads it.
    if (ability.has(QStringLiteral("ExileFaceDown")) &&
        (ability.param(QStringLiteral("ExileFaceDown")).trimmed() != QLatin1String("True") ||
         ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Exile"))) {
        reasons.append(QStringLiteral("param:ChangeZone.ExileFaceDown"));
    }
    // The picked permanents are exiled with counters on them ("exile a creature you control and put a takeover
    // counter on it"); the server's pick puts them on in the same step (planChosen). Another destination stays manual.
    reasons.append(counterShapeReasons(ability, {QStringLiteral("Battlefield")}, QStringLiteral("Exile"), svars));
    // The picked permanents are remembered for the later links of the resolve ("return it to your hand, then
    // draw a card for each card returned this way").
    for (const char *key : {"RememberChanged", "RememberLKI"}) {
        const QString name = QLatin1String(key);
        if (ability.has(name) && ability.param(name).trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:ChangeZone.") + name);
        }
    }
    reasons.append(chooserReasons(ability, false));
    reasons.append(playerTargetPickReasons(ability));
    reasons.append(definedPlayerReasons(ability));
    // The caster may decline the pick; the server asks with a zero minimum (planChosen).
    if (ability.has(QStringLiteral("Optional"))) {
        const QString optional = ability.param(QStringLiteral("Optional")).trimmed();
        if (optional != QLatin1String("True") && optional != QLatin1String("You")) {
            reasons.append(QStringLiteral("param:ChangeZone.Optional"));
        }
    }
    reasons.append(checkChangeNum(ability, svars));
    if (ability.param(QStringLiteral("Hidden")).trimmed() != QLatin1String("True") &&
        ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:none")); // Without ValidTgts$ the pick is hidden by default
    }
    reasons.append(checkChangeType(ability, svars));
    const QString destination = ability.param(QStringLiteral("Destination"), QStringLiteral("(none)")).trimmed();
    static const QSet<QString> destinations = {"Hand", "Graveyard", "Exile", "Library"};
    if (!destinations.contains(destination)) {
        reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
    }
    return reasons;
}

QStringList staticEffectReasons(const ScriptAbility &ability, const QMap<QString, QString> *svars);

/// Every card remembered earlier in the same resolve moves out of a graveyard or exile. Which cards were
/// remembered is the resolver's to know; a link whose remembering comes from another resolve is refused there.
QStringList checkChangeZoneRemembered(const ScriptAbility &ability,
                                      bool playerChosen,
                                      const QMap<QString, QString> *svars,
                                      const QSet<QString> &shared)
{
    static const QSet<QString> allowed = {"ForgetOtherRemembered",
                                          "Origin",
                                          "Destination",
                                          "LibraryPosition",
                                          "Defined",
                                          "Tapped",
                                          "Transformed",
                                          "GainControl",
                                          "WithCountersType",
                                          "WithCountersAmount",
                                          "Attacking",
                                          "RememberChanged",
                                          "RememberLKI",
                                          "ForgetChanged",
                                          "Unimprint",
                                          "Imprint",
                                          "AttachedTo",
                                          "AttachedToPlayer",
                                          "Shuffle",
                                          "StaticEffect",
                                          "StaticEffectCheckSVar",
                                          "StaticEffectSVarCompare",
                                          "Hidden"};
    // `Defined$ Remembered` is read here; strip it before checkLinkParams.
    QStringList reasons = checkZoneLinkParams(ability, allowed, playerChosen, nullptr, shared, {"Defined"});
    // The server's planCards applies it to the remembered cards returned from a graveyard.
    reasons.append(staticEffectReasons(ability, svars));
    if (ability.has(QStringLiteral("RememberChanged")) &&
        ability.param(QStringLiteral("RememberChanged")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.RememberChanged"));
    }
    // Remembering the moved cards for the later links (the server keeps them like RememberChanged).
    if (ability.has(QStringLiteral("RememberLKI")) &&
        ability.param(QStringLiteral("RememberLKI")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.RememberLKI"));
    }
    // `ForgetChanged$ True` drops the moved cards from the remembered set (the remembered return they end).
    if (ability.has(QStringLiteral("ForgetChanged")) &&
        ability.param(QStringLiteral("ForgetChanged")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.ForgetChanged"));
    }
    reasons.append(imprintReasons(ability)); // the moved cards are imprinted on the source
    // "return it with a +1/+1 counter on it" on a remembered move from a graveyard or
    // exile to the battlefield (a blink, a Saga return, a suspend-like exile return...).
    // A flicker's return link says `Origin$ All` ("exile it, then return it with a +1/+1 counter"): the card is
    // wherever the earlier link left it, so the counters are placed whichever of the two zones it is found in.
    // Or from either of the two (Heart-Shaped Herb: `Origin$ Graveyard,Exile`), with an amount that may read
    // the counters the dying card had (Nine-Lives Familiar: `Spawner>TriggeredCard$CardCounters.REVIVAL/Minus.1`).
    reasons.append(counterShapeReasonsImpl(ability,
                                           {QStringLiteral("Graveyard"), QStringLiteral("Exile"), QStringLiteral("All"),
                                            QStringLiteral("Graveyard,Exile"), QStringLiteral("Exile,Graveyard")},
                                           QStringLiteral("Battlefield"), svars, QStringLiteral("ChangeZone"), true));
    // A remembered card returned to the battlefield with no `Origin$` ("return it at the next end step", Cosmic
    // Intervention) is wherever the earlier link left it, the same as the flicker's `Origin$ All`.
    const bool unnamedOrigin = !ability.has(QStringLiteral("Origin")) &&
                               ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Battlefield");
    // `Origin$ Exile,Command` on a delayed trigger's remembered card (Norin the Wary, Obzedat): Forge lists the
    // command zone as a fallback, the exiled card is in exile, so it reads as the plain exile origin.
    QStringList listedOrigin = splitTrimmed(ability.param(QStringLiteral("Origin")), QLatin1Char(','));
    listedOrigin.sort();
    const bool exileOrCommand = listedOrigin == QStringList{QStringLiteral("Command"), QStringLiteral("Exile")};
    // A remembered card listed over the graveyard and exile is found in whichever holds it (planCards).
    const bool graveOrExile = listedOrigin == QStringList{QStringLiteral("Exile"), QStringLiteral("Graveyard")};
    const QString origin = unnamedOrigin    ? QStringLiteral("All")
                           : exileOrCommand ? QStringLiteral("Exile")
                           : graveOrExile   ? QStringLiteral("Graveyard")
                                          : ability.param(QStringLiteral("Origin"), QStringLiteral("(none)")).trimmed();
    const QString destination = ability.param(QStringLiteral("Destination"), QStringLiteral("(none)")).trimmed();
    // BLINK: `Origin$ All` (a flicker's return link): the card is wherever the earlier link left it. The resolver finds
    // it in exile or a graveyard when the move runs; a card that isn't in either is skipped.
    // A remembered card in its owner's hand (a Seek's find) goes to the battlefield, graveyard, exile
    // or library. The move is plain: no counters, control change or transform (those read a graveyard/exile card).
    static const QSet<QString> origins = {"Graveyard", "Exile", "All", "Hand"};
    // Command: a remembered permanent returns to the command zone (a commander a delayed trigger put onto the
    // battlefield, Hellkite Courser); the handler moves it from the battlefield there.
    static const QSet<QString> destinations = {"Battlefield", "Hand", "Graveyard", "Exile", "Library", "Command"};
    // "Exile it at the beginning of the next end step": a remembered permanent leaves the battlefield. Only the plain
    // move; any enters-the-battlefield parameter has nothing to apply to.
    const bool leaves = origin == QLatin1String("Battlefield");
    if (leaves) {
        for (const char *key : {"Tapped", "Transformed", "GainControl", "Attacking"}) {
            if (ability.has(QString::fromLatin1(key))) {
                reasons.append(QStringLiteral("param:ChangeZone.") + QString::fromLatin1(key));
            }
        }
    }
    if (!leaves && !origins.contains(origin)) {
        reasons.append(QStringLiteral("zone:ChangeZone.Origin.") + origin);
    }
    if (!destinations.contains(destination) || destination == origin) {
        reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
    }
    // `Shuffle$ True` on the named cards going into a library: the move shuffles each owner's library
    // after the cards are put there (zone_handler's planCards reads it for a hand, graveyard, exile or battlefield
    // origin). It has nothing to shuffle for another destination, and `Shuffle$ False` changes nothing.
    static const QSet<QString> shuffledOrigins = {"Hand", "Graveyard", "Exile", "All", "Battlefield"};
    if (ability.has(QStringLiteral("Shuffle")) &&
        (ability.param(QStringLiteral("Shuffle")).trimmed() == QLatin1String("True")
             ? destination != QLatin1String("Library") || !shuffledOrigins.contains(origin)
             : ability.param(QStringLiteral("Shuffle")).trimmed() != QLatin1String("False"))) {
        reasons.append(QStringLiteral("param:ChangeZone.Shuffle"));
    }
    const QString tapped = ability.param(QStringLiteral("Tapped"), QStringLiteral("False")).trimmed();
    if ((tapped != QLatin1String("True") && tapped != QLatin1String("False")) ||
        (tapped == QLatin1String("True") && destination != QLatin1String("Battlefield"))) {
        reasons.append(QStringLiteral("param:ChangeZone.Tapped"));
    }
    // Transformed$ True: the card returns from exile with its back face up. GainControl$ True (the caster controls it
    // on the battlefield) is only read together with it; on its own it stays manual.
    // A remembered card returns transformed from exile (a Saga's final chapter) or from a graveyard (a
    // double-faced card that died transformed back).
    const bool transformed = ability.param(QStringLiteral("Transformed")).trimmed() == QLatin1String("True");
    if (ability.has(QStringLiteral("Transformed")) &&
        (!transformed || (origin != QLatin1String("Exile") && origin != QLatin1String("Graveyard")) ||
         destination != QLatin1String("Battlefield"))) {
        reasons.append(QStringLiteral("param:ChangeZone.Transformed"));
    }
    // A remembered card returned transformed may enter attached to the parent link's target (a
    // permanent or a player) or to the permanent that set the trigger off. The server finds that host when the move
    // runs; a different host or shape stays manual. A player host also works when the card returns from a graveyard
    // (a double-faced Curse that died transformed back, attached to the player it targets).
    if (ability.has(QStringLiteral("AttachedTo")) || ability.has(QStringLiteral("AttachedToPlayer"))) {
        const bool one = ability.has(QStringLiteral("AttachedTo")) != ability.has(QStringLiteral("AttachedToPlayer"));
        const QString host =
            one ? ability
                      .param(ability.has(QStringLiteral("AttachedTo")) ? QStringLiteral("AttachedTo")
                                                                       : QStringLiteral("AttachedToPlayer"))
                      .trimmed()
                : QString();
        const bool hostOk = ability.has(QStringLiteral("AttachedTo"))
                                ? host == QLatin1String("ParentTarget") || host == QLatin1String("TriggeredCardLKICopy")
                                : host == QLatin1String("ParentTarget");
        const bool originOk = origin == QLatin1String("Exile") ||
                              (origin == QLatin1String("Graveyard") && ability.has(QStringLiteral("AttachedToPlayer")));
        // The cards a delayed trigger carries return from a graveyard attached to the caster (`Defined$
        // Remembered | AttachedToPlayer$ You`, Lynde). The server checks each is an Aura that can enchant a player.
        bool returnedToYou = one && ability.has(QStringLiteral("AttachedToPlayer")) && host == QLatin1String("You") &&
                             !transformed &&
                             ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") &&
                             origin == QLatin1String("Graveyard") && destination == QLatin1String("Battlefield");
        for (const char *key : {"Transformed", "FaceDown", "Attacking", "Tapped", "StaticEffect", "Imprint", "Shuffle",
                                "GainControl", "DefinedPlayer", "Chooser", "ValidTgts"}) {
            returnedToYou = returnedToYou && !ability.has(QLatin1String(key));
        }
        if (!returnedToYou &&
            (!one || !hostOk || !transformed || !originOk || destination != QLatin1String("Battlefield"))) {
            reasons.append(QStringLiteral("param:ChangeZone.AttachedTo"));
        }
    }
    // BLINK: `GainControl$ True` on a move to the battlefield puts the card under the caster's control ("return it
    // under your control"); without it a returned card stays under its owner's control, whichever player runs it.
    // A hand pick is judged by its own reader, which reads the caster.
    // `Origin$ All` ("exile it, then return it under an opponent's control": Solkanar the Tainted, Zuko) is
    // wherever the earlier link left the card; the server reads the single named player it enters under.
    if (origin == QLatin1String("All")) {
        reasons.append(
            gainControlReasons(ability, destination, QStringLiteral("ChangeZone"), GainControlForms::NamedTaker));
    } else if (origin == QLatin1String("Graveyard") &&
               ability.param(QStringLiteral("GainControl")).trimmed() == QLatin1String("DelayTriggerRemembered")) {
        // A delayed trigger that carries the card and a player (Plague Reaver) returns it under that player.
        reasons.append(
            gainControlReasons(ability, destination, QStringLiteral("ChangeZone"), GainControlForms::NamedTaker));
    } else if (origin != QLatin1String("Hand")) {
        reasons.append(
            gainControlReasons(ability, destination, QStringLiteral("ChangeZone"), GainControlForms::TrueOnly));
    } else if (ability.has(QStringLiteral("GainControl"))) {
        reasons.append(QStringLiteral("param:ChangeZone.GainControl"));
    }
    reasons.append(attackingReasons(ability)); // param:ChangeZone.Attacking (not ninjutsu)
    reasons.append(forgetOtherReasons(ability));
    return reasons;
}

/// `StaticEffect$ <SVar>` on a move that names its cards (Defined$ or a target) onto the
/// battlefield: the SVar is a permanent continuous effect on the moved cards (a type, colour, P/T or keyword change).
/// Any other shape stays manual.
QStringList staticEffectReasons(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    const bool checked = ability.has(QStringLiteral("StaticEffectCheckSVar"));
    const bool compared = ability.has(QStringLiteral("StaticEffectSVarCompare"));
    if (!ability.has(QStringLiteral("StaticEffect"))) {
        return checked || compared ? QStringList{QStringLiteral("param:ChangeZone.StaticEffect")} : QStringList();
    }
    QStringList reasons;
    static const QMap<QString, QString> none;
    (void)ZoneMoveSpec::animateOfStaticEffect(ability.param(QStringLiteral("StaticEffect")).trimmed(),
                                              svars ? *svars : none, reasons);
    const QString check = ability.param(QStringLiteral("StaticEffectCheckSVar")).trimmed();
    if (checked && (!svars || !svars->contains(check) || !CountExpr::parseAmount(check, *svars).isSupported())) {
        reasons.append(QStringLiteral("param:ChangeZone.StaticEffectCheckSVar"));
    }
    ConditionCompare compare;
    if (compared &&
        (!checked || !ConditionCompare::parse(ability.param(QStringLiteral("StaticEffectSVarCompare")), compare) ||
         !compare.operandSVar.isEmpty())) {
        reasons.append(QStringLiteral("param:ChangeZone.StaticEffectSVarCompare"));
    }
    // The server applies it only to a card moved from the battlefield or a graveyard (zone_handler.cpp), without
    // Attacking$ or Transformed$. The moved cards are named by a target, Defined$, or a pick; a shape that names
    // none has nothing to animate. A remembered, imprinted or chosen card (planCards) gets it only from a graveyard.
    const QString origin = ability.param(QStringLiteral("Origin")).trimmed();
    const bool targeted = ability.has(QStringLiteral("ValidTgts"));
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    const bool namedCards = defined == QLatin1String("Remembered") || defined == QLatin1String("Imprinted") ||
                            defined == QLatin1String("ChosenCard");
    // A chosen / remembered card may also come out of exile (Ashiok, Nightmare Weaver's Nightmare).
    const bool namedOriginOk = origin == QLatin1String("Graveyard") ||
                               (origin == QLatin1String("Exile") && !ability.has(QStringLiteral("ValidTgts")));
    if (ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") ||
        (origin != QLatin1String("Battlefield") && origin != QLatin1String("Graveyard") &&
         !(origin == QLatin1String("Exile") && namedCards)) ||
        ability.has(QStringLiteral("Attacking")) || ability.has(QStringLiteral("Transformed")) ||
        (!targeted && defined.isEmpty()) || (!targeted && namedCards && !namedOriginOk)) {
        reasons.append(QStringLiteral("param:ChangeZone.StaticEffect"));
    }
    reasons.removeDuplicates();
    return reasons;
}

/// "return the exiled cards": every card the source's own abilities exiled that is still in exile
/// (CR 607.2a) leaves exile. `GainControl$ True` is read for a move to the battlefield.
QStringList checkChangeZoneExiledWith(const ScriptAbility &ability, bool playerChosen, const QSet<QString> &shared)
{
    static const QSet<QString> allowed = {"Origin",    "Destination",      "LibraryPosition",
                                          "Defined",   "Tapped",           "GainControl",
                                          "Attacking", "WithCountersType", "WithCountersAmount"};
    QStringList reasons = checkZoneLinkParams(ability, allowed, playerChosen, nullptr, shared);
    const QString origin = ability.param(QStringLiteral("Origin"), QStringLiteral("(none)")).trimmed();
    const QString destination = ability.param(QStringLiteral("Destination"), QStringLiteral("(none)")).trimmed();
    static const QSet<QString> destinations = {"Graveyard", "Hand", "Library", "Battlefield"};
    if (origin != QLatin1String("Exile")) {
        reasons.append(QStringLiteral("zone:ChangeZone.Origin.") + origin);
    }
    if (!destinations.contains(destination)) {
        reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
    }
    // "return the exiled cards ... with a counter on it" to the battlefield.
    reasons.append(counterShapeReasons(ability, {QStringLiteral("Exile")}, QStringLiteral("Battlefield")));
    for (const char *key : {"Tapped", "Attacking"}) {
        const QString name = QLatin1String(key);
        if (ability.has(name) &&
            (ability.param(name).trimmed() != QLatin1String("True") || destination != QLatin1String("Battlefield"))) {
            reasons.append(QStringLiteral("param:ChangeZone.") + name);
        }
    }
    reasons.append(gainControlReasons(ability, destination, QStringLiteral("ChangeZone"), GainControlForms::TrueOnly));
    return reasons;
}

/// FACEDOWN: `FaceDown$ True` (ChangeZone only) on a targeted or `Defined$` graveyard-to-battlefield move (Yarus,
/// Roar of the Old Gods; Ashcloud Phoenix): the card enters face down (CR 708.2a) as a 2/2 with no text or types
/// unless `FaceDownPower$`/`FaceDownToughness$` give it a custom P/T (both or neither). `FaceDownSetType$` gives it
/// more types while face down; the list must include `Creature`, or `Land` (a face-down land: it loses Creature).
QStringList faceDownReasons(const ScriptAbility &ability, const QString &origin, const QString &destination)
{
    const bool hasSetType = ability.has(QStringLiteral("FaceDownSetType"));
    if (!ability.has(QStringLiteral("FaceDown")) && !ability.has(QStringLiteral("FaceDownPower")) &&
        !ability.has(QStringLiteral("FaceDownToughness")) && !hasSetType) {
        return {};
    }
    const bool hasPower = ability.has(QStringLiteral("FaceDownPower"));
    bool powerOk = false;
    ability.param(QStringLiteral("FaceDownPower")).trimmed().toInt(&powerOk);
    bool toughnessOk = false;
    ability.param(QStringLiteral("FaceDownToughness")).trimmed().toInt(&toughnessOk);
    QStringList reasons;
    // The server does not turn a remembered card face down (zone_handler.cpp).
    if (ability.param(QStringLiteral("FaceDown")).trimmed() != QLatin1String("True") ||
        (origin != QLatin1String("Graveyard") && origin != QLatin1String("Hand")) ||
        destination != QLatin1String("Battlefield") ||
        ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") ||
        hasPower != ability.has(QStringLiteral("FaceDownToughness")) || (hasPower && (!powerOk || !toughnessOk))) {
        reasons.append(QStringLiteral("param:ChangeZone.FaceDown"));
    }
    if (hasSetType) {
        QStringList types = ability.param(QStringLiteral("FaceDownSetType")).split(QLatin1Char('&'));
        for (QString &type : types) {
            type = type.trimmed();
        }
        if (!types.contains(QStringLiteral("Creature")) && !types.contains(QStringLiteral("Land"))) {
            reasons.append(QStringLiteral("param:ChangeZone.FaceDownSetType"));
        }
    }
    return reasons;
}

/// `Defined$ TopOfLibrary | Origin$ Library` moves the top card of the caster's library (none if empty) to the
/// hand, the graveyard, exile (`ExileFaceDown$ True` for face down) or back to the bottom of the library
/// (`LibraryPosition$ -1`). `Optional$ True` asks first; `ConditionDefined$ Remembered` gates it on the cards an
/// earlier link remembered. `Destination$ Ante` and every other shape stay manual.
QStringList checkChangeZoneTopOfLibrary(const ScriptAbility &ability, bool playerChosen, const QSet<QString> &shared)
{
    static const QSet<QString> allowed = {"Origin",           "Destination",    "Defined",          "LibraryPosition",
                                          "ExileFaceDown",    "Optional",       "ConditionDefined", "ConditionPresent",
                                          "ConditionCompare", "RememberChanged"};
    // `Defined$ TopOfLibrary`/`BottomOfLibrary` and `Optional$` are read here; strip them before checkLinkParams.
    QStringList reasons = checkZoneLinkParams(ability, allowed, playerChosen, nullptr, shared, {"Defined", "Optional"});
    // The exiled top card is remembered for a later link ("you may play that card this turn").
    if (ability.has(QStringLiteral("RememberChanged")) &&
        ability.param(QStringLiteral("RememberChanged")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.RememberChanged"));
    }
    reasons.append(LinkCondition::parse(ability).reasons);
    if (ability.has(QStringLiteral("Optional")) &&
        ability.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.Optional"));
    }
    const QString destination = ability.param(QStringLiteral("Destination"), QStringLiteral("(none)")).trimmed();
    if (destination != QLatin1String("Hand") && destination != QLatin1String("Graveyard") &&
        destination != QLatin1String("Exile") && destination != QLatin1String("Library")) {
        reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
    }
    if (ability.has(QStringLiteral("LibraryPosition")) &&
        (destination != QLatin1String("Library") ||
         ability.param(QStringLiteral("LibraryPosition")).trimmed() != QLatin1String("-1"))) {
        reasons.append(QStringLiteral("param:ChangeZone.LibraryPosition"));
    }
    if (destination == QLatin1String("Library") && !ability.has(QStringLiteral("LibraryPosition"))) {
        reasons.append(QStringLiteral("param:ChangeZone.LibraryPosition")); // the top of the library to the top: no-op
    }
    if (ability.has(QStringLiteral("ExileFaceDown")) &&
        (destination != QLatin1String("Exile") ||
         ability.param(QStringLiteral("ExileFaceDown")).trimmed() != QLatin1String("True"))) {
        reasons.append(QStringLiteral("param:ChangeZone.ExileFaceDown"));
    }
    reasons.removeDuplicates();
    return reasons;
}

/// The move names its card with `Defined$` (Self, Targeted, Enchanted, Equipped; defined_spec.h) instead of
/// an arrow of its own. The card moves out of the battlefield or a graveyard, as for a targeted move.
QStringList checkChangeZoneDefined(const ScriptAbility &ability,
                                   bool playerChosen,
                                   const QMap<QString, QString> *svars,
                                   const QSet<QString> &shared)
{
    if (ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("ExiledWith")) {
        return checkChangeZoneExiledWith(ability, playerChosen, shared);
    }
    static const QSet<QString> allowed = {"ForgetOtherRemembered",
                                          "ForgetChanged",
                                          "Unimprint",
                                          "Origin",
                                          "Destination",
                                          "LibraryPosition",
                                          "Defined",
                                          "DefinedPlayer",
                                          "Mandatory", // a defined card has nothing to decline
                                          "Tapped",
                                          "RememberChanged",
                                          "Imprint",
                                          "Attacking",
                                          "WithCountersType",
                                          "WithCountersAmount",
                                          "Shuffle",
                                          "StaticEffect",
                                          "FaceDown",
                                          "FaceDownPower",
                                          "FaceDownToughness",
                                          "GainControl",
                                          "Transformed",
                                          "FaceDownSetType",
                                          "StaticEffectCheckSVar",
                                          "StaticEffectSVarCompare",
                                          "AttachedTo",
                                          "AttachedToPlayer",
                                          "Hidden"};
    QSet<QString> allowedHere = allowed;
    QSet<QString> stripped;
    if (ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Library")) {
        const QString libDefined = ability.param(QStringLiteral("Defined")).trimmed();
        if (libDefined == QLatin1String("ChosenCard") || libDefined == QLatin1String("Imprinted")) {
            stripped.insert(QStringLiteral("Defined"));
        }
        if (libDefined == QLatin1String("Imprinted") && isRandomLibraryBottom(ability)) {
            stripped.insert(QStringLiteral("LibraryPosition"));
            stripped.insert(QStringLiteral("RandomOrder"));
        }
        if (LinkCondition::parse(ability).reasons.isEmpty()) {
            for (const char *key : {"ConditionDefined", "ConditionPresent", "ConditionCompare"}) {
                allowedHere.insert(QLatin1String(key));
            }
            stripped.insert(QStringLiteral("ConditionCheckSVar"));
            stripped.insert(QStringLiteral("ConditionSVarCompare"));
        }
        const QString optional = ability.param(QStringLiteral("Optional")).trimmed();
        if (ability.has(QStringLiteral("Optional")) &&
            (optional == QLatin1String("True") || optional == QLatin1String("You"))) {
            stripped.insert(QStringLiteral("Optional"));
        }
    }
    QStringList reasons = checkZoneLinkParams(ability, allowedHere, playerChosen, nullptr, shared, stripped);
    // `ForgetChanged$ True` drops the moved cards from the remembered set (planChosen does it after the move);
    // any other value changes nothing and is refused. The library branch below reads it again per origin.
    if (ability.has(QStringLiteral("ForgetChanged")) &&
        ability.param(QStringLiteral("ForgetChanged")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.ForgetChanged"));
    }
    // A card named by `Defined$` is moved by the effect's controller: `DefinedPlayer$ You` restates that and is
    // read by nothing on the resolve path. Any other player would mean someone else's zone or pick, which the
    // server does not read here.
    if (ability.has(QStringLiteral("DefinedPlayer")) &&
        ability.param(QStringLiteral("DefinedPlayer")).trimmed() != QLatin1String("You")) {
        reasons.append(QStringLiteral("param:ChangeZone.DefinedPlayer"));
    }
    reasons.append(staticEffectReasons(ability, svars));
    reasons.append(imprintReasons(ability));
    reasons.append(shuffleReasons(ability));
    const QString origin = ability.param(QStringLiteral("Origin"), QStringLiteral("(none)")).trimmed();
    const QString destination = ability.param(QStringLiteral("Destination"), QStringLiteral("(none)")).trimmed();
    const DefinedSpec definedSpec = DefinedSpec::parse(ability.param(QStringLiteral("Defined")));
    const DefinedSpec::Kind kind = definedSpec.kind;
    // A move that names its card with `Defined$ TriggeredNewCardLKICopy` and gives no `Origin$`
    // ("when enchanted creature dies, return that card to the battlefield under your control": Kaya's Ghostform,
    // Necrogen Communion). The card is wherever the trigger left it (a graveyard, or exile), and the server finds it
    // there from the trigger record (planCards reads it as an "any zone" origin).
    const bool originFromDefined = !ability.has(QStringLiteral("Origin")) && kind == DefinedSpec::TriggeredNew;
    // A trigger card, a chosen card or a plain remembered card moves out of whichever of the listed zones holds it
    // (Ashnod's Intervention: Graveyard,Exile; Malfegor Avatar: Exile; Dreams of Steel and Oil: Graveyard,Hand). The
    // server finds the named card in those zones and moves it from the one that holds it, like the origin-less form
    // above.
    QStringList originParts = splitTrimmed(ability.param(QStringLiteral("Origin")), QLatin1Char(','));
    // The source card itself, listed over the graveyard and exile (Quagnoth, Mister Immortal).
    const bool selfInGraveOrExile = kind == DefinedSpec::Self && originParts.size() == 2 &&
                                    originParts.contains(QStringLiteral("Graveyard")) &&
                                    originParts.contains(QStringLiteral("Exile"));
    // The cards an earlier link imprinted on the source (Queen Kayla bin-Kroog's three picks), listed over
    // the graveyard and exile; each is moved from whichever of the two holds it, one in neither stays put.
    const bool imprintedInGraveOrExile = kind == DefinedSpec::Imprinted && originParts.size() == 2 &&
                                         originParts.contains(QStringLiteral("Graveyard")) &&
                                         originParts.contains(QStringLiteral("Exile"));
    const bool namedCard = kind == DefinedSpec::Triggered || kind == DefinedSpec::TriggeredNew ||
                           kind == DefinedSpec::ChosenCard || selfInGraveOrExile || imprintedInGraveOrExile ||
                           (kind == DefinedSpec::Remembered && definedSpec.selector.source.isEmpty() &&
                            definedSpec.selectorErrors.isEmpty());
    static const QSet<QString> namedOriginZones = {"Graveyard", "Exile", "Hand"};
    const bool originFromList = namedCard && !originParts.isEmpty() &&
                                std::all_of(originParts.cbegin(), originParts.cend(),
                                            [](const QString &part) { return namedOriginZones.contains(part); });
    // `Origin$ All` names wherever the card is now: the trigger's card (Edea, Possessed Sorceress) or an
    // imprinted one (Siren's Ruse: exile it, then return the imprinted card). The server finds each card's zone.
    const bool originFromAny =
        originParts == QStringList{QStringLiteral("All")} && (namedCard || kind == DefinedSpec::Imprinted);
    // A card an earlier ChooseCard link picked from the hand or the top of the library (Eladamri, Korvecdal:
    // `Origin$ Library,Hand`; Chief Montgomery Scott's variant link names no origin) goes to the battlefield from
    // whichever of the two holds it when the move runs.
    const bool chosenFromHandOrLibrary =
        kind == DefinedSpec::ChosenCard && destination == QLatin1String("Battlefield") &&
        (originParts.isEmpty() || (originParts.size() == 2 && originParts.contains(QStringLiteral("Hand")) &&
                                   originParts.contains(QStringLiteral("Library"))));
    const bool definedAnywhere = originFromDefined || originFromList || originFromAny || chosenFromHandOrLibrary;
    // `Defined$ ValidGraveyard <selector>` moves every matching graveyard card (the server's planCards path).
    // The plain move reads Tapped, GainControl, Attacking and WithCounters; the rest stays manual.
    if (definedSpec.kind == DefinedSpec::ValidGraveyard) {
        if (origin != QLatin1String("Graveyard")) {
            reasons.append(QStringLiteral("zone:ChangeZone.Origin.") + origin);
        }
        // The server applies a StaticEffect$ to the cards this move really moved (planCards).
        for (const char *key : {"AttachedTo", "Transformed", "FaceDown", "Imprint", "Shuffle", "RememberChanged",
                                "ForgetOtherRemembered", "LibraryPosition", "Attacking"}) {
            // A move that ends in a library shuffles (shuffleReasons judged the value and origin).
            if (ability.has(QLatin1String(key)) &&
                !(QLatin1String(key) == QLatin1String("Shuffle") && destination == QLatin1String("Library"))) {
                reasons.append(QStringLiteral("param:ChangeZone.") + QLatin1String(key));
            }
        }
    }
    // Command: a delayed trigger returns a commander it put onto the battlefield (Hellkite Courser); the handler
    // moves a defined battlefield card there.
    static const QSet<QString> fromBattlefield = {"Graveyard", "Exile", "Hand", "Library", "Command"};
    static const QSet<QString> fromGraveyard = {"Exile", "Hand", "Library", "Battlefield"};
    static const QSet<QString> fromExile = {"Graveyard", "Hand", "Library", "Battlefield"};
    // The cards imprinted on the source are usually in exile ("return the exiled card").
    const bool imprinted = ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Imprinted");
    const bool self = ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Self");
    if ((imprinted || self) && origin == QLatin1String("Exile")) {
        // The card's own move out of exile carries none of these.
        for (const char *key : {"Shuffle", "Imprint", "StaticEffect"}) {
            // The self move shuffles when it ends in a library.
            if (self && ability.has(QLatin1String(key)) &&
                !(QLatin1String(key) == QLatin1String("Shuffle") && destination == QLatin1String("Library"))) {
                reasons.append(QStringLiteral("param:ChangeZone.") + QLatin1String(key));
            }
        }
        if (!fromExile.contains(destination)) {
            reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
        }
    } else if (origin == QLatin1String("Exile") && definedSpec.kind == DefinedSpec::ValidZone &&
               definedSpec.zone == QLatin1String("Exile")) {
        // `ValidExile <selector>` names the exiled cards itself.
        if (!fromExile.contains(destination)) {
            reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
        }
    } else if (origin == QLatin1String("Hand")) {
        // `Defined$ Self` leaves the hand (exile/graveyard with counters, or battlefield).
        // A `ValidHand <selector>` names hand cards directly, so it reads the same origins.
        static const QSet<QString> fromHand = {"Exile", "Graveyard", "Battlefield"};
        const bool zoneScopedHand =
            definedSpec.kind == DefinedSpec::ValidZone && definedSpec.zone == QLatin1String("Hand");
        if (!self && !zoneScopedHand && !originFromList) {
            reasons.append(QStringLiteral("zone:ChangeZone.Origin.Hand"));
        } else if (!fromHand.contains(destination) && !(originFromList && destination == QLatin1String("Library"))) {
            reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
        }
    } else if (origin == QLatin1String("Command")) {
        // Commander ninjutsu: `Defined$ Self` leaves the command zone onto the battlefield. Any other
        // move out of it (an Effect's own `Destination$ Exile` line included) is refused by the ChangeZone handler,
        // so it stays manual here too. An Effect's end-of-life exile is read by effectTriggerEndsEffect.
        // `Defined$ Imprinted | Origin$ Command | Destination$ Exile` ends the Effects the host imprinted
        // (`ImprintOnHost$ True`, Furious Rise): it moves nothing else and remembers nothing.
        if (imprinted && destination == QLatin1String("Exile")) {
            for (const char *key : {"Imprint", "RememberChanged", "ForgetOtherRemembered", "ForgetChanged", "Unimprint",
                                    "Tapped", "FaceDown", "Shuffle", "StaticEffect", "WithCountersType",
                                    "WithCountersAmount", "Attacking", "DefinedPlayer", "LibraryPosition"}) {
                if (ability.has(QLatin1String(key))) {
                    reasons.append(QStringLiteral("param:ChangeZone.") + QLatin1String(key));
                }
            }
        } else if (!self || destination != QLatin1String("Battlefield")) {
            reasons.append(QStringLiteral("zone:ChangeZone.Origin.Command"));
        }
    } else if (origin == QLatin1String("Battlefield")) {
        if (!fromBattlefield.contains(destination)) {
            reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
        }
    } else if (origin == QLatin1String("Graveyard")) {
        if (!fromGraveyard.contains(destination)) {
            reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
        }
    } else if (origin == QLatin1String("Library")) {
        // A named card in the library moves out: `Defined$ ChosenCard | Imprinted` (the top card and the
        // remembered cards are each read before this). It goes to the hand, a graveyard, exile or the
        // battlefield. Hidden$ and NoReveal$ only change who is shown the card; the condition gate and the "may"
        // question are read by the resolver.
        const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
        const bool zoneScopedLibrary =
            definedSpec.kind == DefinedSpec::ValidZone && definedSpec.zone == QLatin1String("Library");
        if (defined != QLatin1String("ChosenCard") && defined != QLatin1String("Imprinted") && !zoneScopedLibrary) {
            reasons.append(QStringLiteral("zone:ChangeZone.Origin.Library"));
        }
        static const QSet<QString> fromLibrary = {"Hand", "Graveyard", "Exile", "Battlefield"};
        if (defined == QLatin1String("Imprinted") && isRandomLibraryBottom(ability)) {
            // The rest of the looked cards go to the bottom (see planLibraryRemembered).
        } else if (!fromLibrary.contains(destination)) {
            reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
        }
        const LinkCondition condition = LinkCondition::parse(ability);
        reasons.append(condition.reasons);
        // A parameter the branch reads: refuse it when its value is not one the branch reads.
        auto refuseIfBad = [&](const char *key, bool ok) {
            if (!ok) {
                const QString reason = QStringLiteral("param:ChangeZone.") + QLatin1String(key);
                if (!reasons.contains(reason)) {
                    reasons.append(reason);
                }
            }
        };
        const QString optional = ability.param(QStringLiteral("Optional")).trimmed();
        refuseIfBad("Optional", !ability.has(QStringLiteral("Optional")) || optional == QLatin1String("True") ||
                                    optional == QLatin1String("You"));
        const QString hidden = ability.param(QStringLiteral("Hidden")).trimmed();
        refuseIfBad("Hidden", !ability.has(QStringLiteral("Hidden")) || hidden == QLatin1String("True") ||
                                  hidden == QLatin1String("False"));
        refuseIfBad("NoReveal", !ability.has(QStringLiteral("NoReveal")) ||
                                    (ability.param(QStringLiteral("NoReveal")).trimmed() == QLatin1String("True") &&
                                     ability.param(QStringLiteral("Reveal")).trimmed() != QLatin1String("True")));
        const QString reveal = ability.param(QStringLiteral("Reveal")).trimmed();
        refuseIfBad("Reveal", !ability.has(QStringLiteral("Reveal")) || reveal == QLatin1String("True") ||
                                  reveal == QLatin1String("False"));
        refuseIfBad("ForgetChanged",
                    !ability.has(QStringLiteral("ForgetChanged")) ||
                        ability.param(QStringLiteral("ForgetChanged")).trimmed() == QLatin1String("True"));
        reasons.append(tappedReasons(ability));
        reasons.append(shuffleReasons(ability));
    } else if (definedAnywhere) {
        // The card comes from wherever the trigger left it. Returning it to the battlefield is the plain form;
        // returning it to its owner's library at a fixed position (the God-Eternal cycle, Gandalf) is read too, as
        // long as nothing reorders or shuffles it and the position is one the server can place: the top, the bottom,
        // or the N-th card, which the undo addresses by index.
        bool hasPosition = false;
        bool positionOk = true;
        if (ability.has(QStringLiteral("LibraryPosition"))) {
            hasPosition = true;
            bool numeric = false;
            const int position = ability.param(QStringLiteral("LibraryPosition")).trimmed().toInt(&numeric);
            positionOk = numeric && position >= -1;
        }
        const bool toLibraryAt = destination == QLatin1String("Library") && !ability.has(QStringLiteral("Shuffle")) &&
                                 !ability.has(QStringLiteral("Reorder"));
        // A listed origin moves the named card to any zone the server's planCards reads: the battlefield, a hand,
        // a graveyard, exile, or a library (shuffled in, or at a position).
        static const QSet<QString> namedDestinations = {"Battlefield", "Hand", "Graveyard", "Exile"};
        const bool destinationOk =
            destination == QLatin1String("Battlefield") || toLibraryAt ||
            (originFromList && (namedDestinations.contains(destination) || destination == QLatin1String("Library")));
        if (!destinationOk) {
            reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
        } else if (toLibraryAt && hasPosition && !positionOk) {
            reasons.append(QStringLiteral("param:ChangeZone.LibraryPosition"));
        }
    } else {
        reasons.append(QStringLiteral("zone:ChangeZone.Origin.") + origin);
    }
    // "Return it transformed": the card that set the trigger off (or the card itself, Skin Invasion) from a graveyard
    // to the battlefield. A copy has no second face the server can return (backFaceToEnter refuses it). Returning it
    // attached to a player (Radiant Grace) is read too: the handler attaches it once it has entered.
    const bool transformed = ability.param(QStringLiteral("Transformed")).trimmed() == QLatin1String("True") &&
                             (kind == DefinedSpec::Triggered || kind == DefinedSpec::TriggeredNew ||
                              (self && origin == QLatin1String("Graveyard"))) &&
                             origin == QLatin1String("Graveyard") && destination == QLatin1String("Battlefield") &&
                             !ability.has(QStringLiteral("FaceDown")) && !ability.has(QStringLiteral("StaticEffect"));
    if (ability.has(QStringLiteral("Transformed")) && !transformed) {
        reasons.append(QStringLiteral("param:ChangeZone.Transformed"));
    }
    const bool hasType = ability.has(QStringLiteral("WithCountersType"));
    bool amountOk = false;
    const int amount = ability.param(QStringLiteral("WithCountersAmount")).trimmed().toInt(&amountOk);
    if (kind == DefinedSpec::ChosenCard && destination == QLatin1String("Battlefield") &&
        (chosenFromHandOrLibrary || origin == QLatin1String("Hand"))) {
        // The chosen card enters with counters whose amount is a number or a count worked out when the move is
        // planned ("X +1/+1 counters, X the differently named lands you control").
        reasons.append(counterShapeReasons(
            ability,
            {QStringLiteral("Hand"), QStringLiteral("Hand,Library"), QStringLiteral("Library,Hand"), QString()},
            destination, svars));
    } else if (origin == QLatin1String("Hand")) {
        // Defined$ Self leaving the hand reads any destination that shape allows (Exile for suspend).
        // A suspend whose X is paid in the cost carries `WithCountersAmount$ X` (`SVar:X:Count$xPaid`);
        // counterShapeReasons judges that expression for the move to exile.
        const bool xAmount = hasType && !amountOk && svars && destination == QLatin1String("Exile") &&
                             ability.param(QStringLiteral("WithCountersAmount")).trimmed() == QLatin1String("X") &&
                             svars->value(QStringLiteral("X")).trimmed() == QLatin1String("Count$xPaid");
        if (xAmount) {
            reasons.append(counterShapeReasons(ability, {QStringLiteral("Hand")}, QStringLiteral("Exile"), svars));
        } else if (hasType != ability.has(QStringLiteral("WithCountersAmount")) ||
                   (hasType && (!amountOk || amount < 1)) ||
                   (hasType && ability.param(QStringLiteral("WithCountersType")).trimmed().isEmpty())) {
            reasons.append(QStringLiteral("param:ChangeZone.WithCounters"));
        }
    } else if ((kind == DefinedSpec::Triggered || kind == DefinedSpec::TriggeredNew || self ||
                kind == DefinedSpec::ChosenCard ||
                ((kind == DefinedSpec::Targeted || kind == DefinedSpec::ValidGraveyard) &&
                 destination == QLatin1String("Battlefield"))) &&
               origin == QLatin1String("Graveyard") &&
               (destination == QLatin1String("Battlefield") || destination == QLatin1String("Exile"))) {
        // The card's own return (`Defined$ Self`) may carry counters too, with or without `AttachedTo$`.
        // Triggered return: "when this dies, return it to the battlefield with a counter on it"
        // (Luminous Broodmoth, Kastral's finality counter), with or without Transformed$ (Ojer Axonil).
        // Or it is exiled from a graveyard with counters (a time or hit counter on the exiled card).
        // The target of an earlier link (`Defined$ Targeted`, Vigor Mortis) or every matching graveyard card
        // (`Defined$ ValidGraveyard`, Pyrrhic Revival) enters with them the same way.
        reasons.append(counterShapeReasons(ability, {QStringLiteral("Graveyard")}, destination, svars));
    } else if (self && origin == QLatin1String("Battlefield") && destination == QLatin1String("Exile")) {
        // The permanent exiles itself with counters on it that nothing later reads back (Hex's fetch
        // counter); the remembering form is checkSelfExile's.
        reasons.append(counterShapeReasons(ability, {QStringLiteral("Battlefield")}, destination, svars));
    } else if (hasType || ability.has(QStringLiteral("WithCountersAmount"))) {
        reasons.append(QStringLiteral("param:ChangeZone.WithCounters"));
    }
    const QString attacking = ability.param(QStringLiteral("Attacking"), QStringLiteral("False")).trimmed();
    if (self && origin == QLatin1String("Graveyard")) {
        reasons.append(returnAttackingReasons(ability));
    } else if ((attacking != QLatin1String("True") && attacking != QLatin1String("False")) ||
               (attacking == QLatin1String("True") &&
                // The card itself returning from exile (Senu, Keen-Eyed Protector) enters attacking.
                (((origin != QLatin1String("Hand") && origin != QLatin1String("Command") &&
                   !(origin == QLatin1String("Exile") && destination == QLatin1String("Battlefield")))) ||
                 destination != QLatin1String("Battlefield") || !self))) {
        reasons.append(QStringLiteral("param:ChangeZone.Attacking"));
    }
    const QString tapped = ability.param(QStringLiteral("Tapped"), QStringLiteral("False")).trimmed();
    if ((tapped != QLatin1String("True") && tapped != QLatin1String("False")) ||
        (tapped == QLatin1String("True") && destination != QLatin1String("Battlefield"))) {
        reasons.append(QStringLiteral("param:ChangeZone.Tapped"));
    }
    reasons.append(forgetOtherReasons(ability));
    reasons.append(faceDownReasons(ability, origin, destination)); // FACEDOWN
    // "Return it under your control": from a graveyard (or wherever a TriggeredNew card went) onto the battlefield,
    // as for a targeted move. A graveyard move goes through the server's named-taker path, so it reads every
    // single-player form the defined resolver names; a TriggeredNew card reads the caster forms, and a library search
    // or hand move onto the battlefield only the caster itself.
    if (origin == QLatin1String("Graveyard")) {
        reasons.append(
            gainControlReasons(ability, destination, QStringLiteral("ChangeZone"), GainControlForms::NamedTaker));
    } else if (originFromDefined ||
               // A listed origin (Graveyard,Exile) holding the card a trigger named reads the same taker forms:
               // the server finds the card in whichever of the zones holds it (Athreos, Shroud-Veiled).
               (originFromList && (kind == DefinedSpec::Triggered || kind == DefinedSpec::TriggeredNew))) {
        reasons.append(
            gainControlReasons(ability, destination, QStringLiteral("ChangeZone"), GainControlForms::Triggered));
    } else if (origin == QLatin1String("Library") || origin == QLatin1String("Hand") || chosenFromHandOrLibrary ||
               // A card an earlier ChooseCard link chose out of exile (Free-for-All) enters under the
               // caster's control; the server moves it from wherever it is now.
               (origin == QLatin1String("Exile") && kind == DefinedSpec::ChosenCard)) {
        reasons.append(
            gainControlReasons(ability, destination, QStringLiteral("ChangeZone"), GainControlForms::TrueOnly));
    } else if (ability.has(QStringLiteral("GainControl"))) {
        reasons.append(QStringLiteral("param:ChangeZone.GainControl"));
    }
    // A card named by the trigger returns transformed from a graveyard and enters attached to the parent link's
    // target or the triggering permanent (Vengeful Strangler). planCards finds the host and the Aura back face, as it
    // does for the remembered exile return.
    const QString attachHost = ability.param(QStringLiteral("AttachedTo")).trimmed();
    const bool transformedAttached =
        transformed && (kind == DefinedSpec::Triggered || kind == DefinedSpec::TriggeredNew) &&
        (attachHost == QLatin1String("ParentTarget") || attachHost == QLatin1String("TriggeredCardLKICopy"));
    if (!transformedAttached) {
        reasons.append(attachedToReasons(ability, self, origin, destination));
    }
    return reasons;
}

/// The untargeted self exile whose card a later link reads back: `Origin$ Battlefield |
/// Destination$ Exile` with no target and no Defined$ (explicit `Defined$ Self` is handled by checkChangeZoneDefined).
bool isSelfExile(const ScriptAbility &ability)
{
    return !ability.has(QStringLiteral("ValidTgts")) && !ability.has(QStringLiteral("Defined")) &&
           !ability.has(QStringLiteral("ChangeType")) &&
           ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Battlefield") &&
           ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Exile");
}

/// `Origin$ Stack | Defined$ Parent` with no target: the resolving spell moves itself (SP or DB link).
/// The same with no `Defined$` ("exile CARDNAME with three time counters on it").
bool isOwnSpellMove(const ScriptAbility &ability)
{
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    return (ability.kind == QLatin1String("SP") || ability.kind == QLatin1String("DB")) &&
           !ability.has(QStringLiteral("ValidTgts")) && !ability.has(QStringLiteral("ChangeType")) &&
           ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Stack") &&
           (defined == QLatin1String("Parent") || defined == QLatin1String("Self") || defined.isEmpty());
}

QStringList checkChangeZone(const ScriptAbility &ability,
                            bool playerChosen,
                            const QMap<QString, QString> *svars,
                            const QSet<QString> &extraAllowed);

/// "exile CARDNAME" without Defined$ that remembers the card (a flicker, "then return it transformed").
/// The server exiles the source and remembers it; whatever the later links do with it is checked link by link.
QStringList checkSelfExile(const ScriptAbility &ability, bool playerChosen, const QSet<QString> &extraAllowed)
{
    static const QSet<QString> allowed = {"ForgetOtherRemembered", "Origin",           "Destination",
                                          "RememberChanged",       "WithCountersType", "WithCountersAmount"};
    QStringList reasons = checkZoneLinkParams(ability, allowed, playerChosen, nullptr, extraAllowed);
    // RememberChanged$ is optional: a bare "exile CARDNAME" (Midnight Clock's last link) remembers nothing.
    if (ability.has(QStringLiteral("RememberChanged")) &&
        ability.param(QStringLiteral("RememberChanged")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.RememberChanged"));
    }
    // The permanent is exiled with counters on it (Hex, Kellan's Companion).
    reasons.append(counterShapeReasons(ability, {QStringLiteral("Battlefield")}, QStringLiteral("Exile")));
    reasons.append(forgetOtherReasons(ability));
    return reasons;
}

QStringList
checkChangeZoneWithSvars(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    QSet<QString> extraAllowed;
    // `Secondary$ True` / `LockInText$ True` only say a line's text is printed elsewhere (ability_grant.cpp):
    // whichever shape's allowed set doesn't list them, the marker changes no move. Another value still refuses.
    for (const char *key : {"Secondary", "LockInText"}) {
        const QString name = QLatin1String(key);
        if (ability.param(name).trimmed() == QLatin1String("True")) {
            extraAllowed.insert(name);
        }
    }
    // An activated move's `CheckSVar$` / `SVarCompare$` pair is an activation gate the server
    // measures and enforces (server_abilities.cpp). A link (SP$/DB$) or an unmeasurable SVar stays manual.
    if (ability.kind == QLatin1String("AB") &&
        (ability.has(QStringLiteral("CheckSVar")) || ability.has(QStringLiteral("SVarCompare")))) {
        const StaticCondition gate = StaticCondition::parseParams(ability);
        if (svars && gate.conditional && gate.measurable(*svars)) {
            extraAllowed.insert(QStringLiteral("CheckSVar"));
            extraAllowed.insert(QStringLiteral("SVarCompare"));
        }
    }
    return isSelfExile(ability) ? checkSelfExile(ability, playerChosen, extraAllowed)
                                : checkChangeZone(ability, playerChosen, svars, extraAllowed);
}
/// The `Defined$` forms that name a spell on the stack: an earlier link's target, the spell a SpellCast trigger
/// is about, or the card that set the trigger off.
bool stackDefinedForm(const QString &defined)
{
    return defined == QLatin1String("Targeted") || defined == QLatin1String("TriggeredSpellAbility") ||
           defined == QLatin1String("TriggeredCardLKICopy");
}

/// A spell on the stack named by an earlier effect or target moves off it. Destinations: the hand, a library (top
/// or bottom, optionally shuffled), exile (counters, and remembered for a later return) or the command zone. The server
/// reads the same forms (planStackDefined in game/effects/zone_handler.cpp).
QStringList checkChangeZoneFromStack(const ScriptAbility &ability, bool playerChosen, const QSet<QString> &shared)
{
    static const QSet<QString> allowed = {
        "Origin",          "Destination", "Defined",          "LibraryPosition",    "Shuffle",   "ShuffleNonMandatory",
        "RememberChanged", "Imprint",     "WithCountersType", "WithCountersAmount", "Mandatory", "Hidden"};
    // `Defined$` is verified by stackDefinedForm() before entering here.
    QStringList reasons = checkZoneLinkParams(ability, allowed, playerChosen, nullptr, shared, {"Defined"});
    const QString destination = ability.param(QStringLiteral("Destination")).trimmed();
    if (destination != QLatin1String("Hand") && destination != QLatin1String("Library") &&
        destination != QLatin1String("Exile") && destination != QLatin1String("Command")) {
        reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
    }
    const QString position = ability.param(QStringLiteral("LibraryPosition")).trimmed();
    if (ability.has(QStringLiteral("LibraryPosition")) &&
        (destination != QLatin1String("Library") ||
         (position != QLatin1String("0") && position != QLatin1String("-1")))) {
        reasons.append(QStringLiteral("param:ChangeZone.LibraryPosition"));
    }
    if (ability.has(QStringLiteral("Shuffle")) &&
        (destination != QLatin1String("Library") ||
         ability.param(QStringLiteral("Shuffle")).trimmed() != QLatin1String("True"))) {
        reasons.append(QStringLiteral("param:ChangeZone.Shuffle"));
    }
    // `Imprint$ True` keeps the exiled spell on the source (planStackDefined does it).
    if (ability.has(QStringLiteral("Imprint")) &&
        ability.param(QStringLiteral("Imprint")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.Imprint"));
    }
    // Counters on the exiled spell (a hit counter, a suspend-like exile) ride along.
    reasons.append(counterShapeReasons(ability, {QStringLiteral("Stack")}, QStringLiteral("Exile")));
    return reasons;
}

/// `Haunting$ True` on a targeted ChangeZone exiles the card `Defined$ TriggeredNewCardLKICopy` names (the
/// haunted card's last known object, in a graveyard) and links it to the creatures the link targets: they are the
/// haunt hosts, never the moved cards. Only that graveyard-to-exile move is read.
static QStringList checkChangeZoneHaunting(const ScriptAbility &ability, bool playerChosen, const QSet<QString> &shared)
{
    static const QSet<QString> allowed = {"Haunting",  "Origin",    "Destination", "Defined",
                                          "ValidTgts", "TgtPrompt", "Mandatory",   "Optional"};
    QStringList reasons = checkZoneLinkParams(ability, allowed, playerChosen, nullptr, shared);
    if (ability.param(QStringLiteral("Haunting")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.Haunting"));
    }
    if (ability.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Graveyard") ||
        ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Exile")) {
        reasons.append(QStringLiteral("zone:ChangeZone.Haunting"));
    }
    if (ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("TriggeredNewCardLKICopy")) {
        reasons.append(QStringLiteral("defined:ChangeZone.Haunting"));
    }
    // No ValidTgts$: the untargeted form (Cipher), where the controller picks a creature they control on resolution.
    if (ability.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec aimed = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")), true);
        if (aimed.players != TargetSpec::None || !aimed.hasCards) {
            reasons.append(QStringLiteral("valid:ChangeZone.Haunting"));
        }
    }
    const QString optional = ability.param(QStringLiteral("Optional")).trimmed();
    if (ability.has(QStringLiteral("Optional")) && optional != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.Haunting.Optional"));
    }
    return reasons;
}

static QStringList checkChangeZoneShapes(const ScriptAbility &ability,
                                         bool playerChosen,
                                         const QMap<QString, QString> *svars,
                                         const QSet<QString> &shared)
{
    if (ability.has(QStringLiteral("Haunting"))) {
        return checkChangeZoneHaunting(ability, playerChosen, shared);
    }
    if (ability.isSpellSelfExile()) {
        // "Exile CARDNAME": the resolving spell goes to exile instead of the graveyard. It may
        // carry counters (Arc Blade, suspend-like: one type, a literal amount); any other parameter stays manual.
        // RememberChanged$ True lets a later link of the resolve read the exiled spell back (All
        // Hallow's Eve, Esper Origins); planOwnSpell keeps it in the resolve's memory.
        static const QSet<QString> allowed = {"Origin",  "Destination",    "WithCountersType", "WithCountersAmount",
                                              "Defined", "RememberChanged"};
        QStringList reasons = checkZoneLinkParams(ability, allowed, playerChosen, nullptr, shared);
        if (ability.has(QStringLiteral("RememberChanged")) &&
            ability.param(QStringLiteral("RememberChanged")).trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:ChangeZone.RememberChanged"));
        }
        reasons.append(counterShapeReasons(ability, {QStringLiteral("Stack")}, QStringLiteral("Exile")));
        return reasons;
    }
    if (isOwnSpellMove(ability)) {
        // "return CARDNAME to its owner's hand / shuffle it into its owner's library": the resolving spell moves
        // itself. Hand, exile, or the top or bottom of the library (with Shuffle$ True); the server refuses a copy, an
        // offered ability, Buyback, flashback, a face-down spell and a commander.
        static const QSet<QString> allowed = {
            "Origin",           "Destination",        "Defined",        "LibraryPosition", "Shuffle",
            "WithCountersType", "WithCountersAmount", "RememberChanged"};
        // DefinedSpec refuses `Parent` outside CopySpellAbility; here it names the resolving spell itself.
        const QSet<QString> stripped = ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Parent")
                                           ? QSet<QString>{QStringLiteral("Defined")}
                                           : QSet<QString>{};
        QStringList reasons = checkZoneLinkParams(ability, allowed, playerChosen, nullptr, shared, stripped);
        const QString destination = ability.param(QStringLiteral("Destination")).trimmed();
        const QString shuffle = ability.param(QStringLiteral("Shuffle")).trimmed();
        // A spell exiled with counters on it (Arc Blade).
        reasons.append(counterShapeReasons(ability, {QStringLiteral("Stack")}, QStringLiteral("Exile")));
        if (destination != QLatin1String("Hand") && destination != QLatin1String("Exile") &&
            destination != QLatin1String("Library")) {
            reasons.append(QStringLiteral("zone:ChangeZone.Destination.%1").arg(destination));
        }
        if (destination != QLatin1String("Library") &&
            (ability.has(QStringLiteral("LibraryPosition")) || ability.has(QStringLiteral("Shuffle")))) {
            reasons.append(QStringLiteral("param:ChangeZone.LibraryPosition"));
        }
        if (ability.has(QStringLiteral("Shuffle")) && shuffle != QLatin1String("True") &&
            shuffle != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:ChangeZone.Shuffle"));
        }
        bool numeric = true;
        const int position = ability.param(QStringLiteral("LibraryPosition")).trimmed().toInt(&numeric);
        if (ability.has(QStringLiteral("LibraryPosition")) && (!numeric || position > 0)) {
            reasons.append(QStringLiteral("param:ChangeZone.LibraryPosition"));
        }
        return reasons;
    }
    if (!ability.has(QStringLiteral("ValidTgts")) &&
        ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("TopOfLibrary")) {
        if (ability.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Library")) {
            return {QStringLiteral("defined:ChangeZone.TopOfLibrary")}; // only a library origin reads it
        }
        return checkChangeZoneTopOfLibrary(ability, playerChosen, shared);
    }
    // `Defined$ BottomOfLibrary | Origin$ Library` is the other end of the same named library card (Grenzo,
    // Dungeon Warden): to the hand, graveyard or exile. A move back into the library stays manual.
    if (!ability.has(QStringLiteral("ValidTgts")) &&
        ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("BottomOfLibrary") &&
        ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Library")) {
        const QString destination = ability.param(QStringLiteral("Destination")).trimmed();
        QStringList reasons = checkChangeZoneTopOfLibrary(ability, playerChosen, shared);
        if (destination == QLatin1String("Library")) {
            reasons.append(QStringLiteral("zone:ChangeZone.Origin.Library"));
        }
        // The server does not plan the bottom card into the remembered set (Grenzo's chained DBChangeZone).
        if (ability.has(QStringLiteral("RememberChanged")) || ability.has(QStringLiteral("SubAbility"))) {
            reasons.append(QStringLiteral("param:ChangeZone.RememberChanged"));
        }
        reasons.removeDuplicates();
        return reasons;
    }
    if (!ability.has(QStringLiteral("ValidTgts")) &&
        ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Stack") &&
        stackDefinedForm(ability.param(QStringLiteral("Defined")).trimmed())) {
        return checkChangeZoneFromStack(ability, playerChosen, shared);
    }
    // `Origin$ Graveyard,Exile` with no ValidTgts$, Defined$, ChangeType$ or chooser is the card itself
    // returning from wherever it is (Quagnoth, Mister Immortal): read as `Defined$ Self`.
    if (selfFromGraveyardOrExile(ability)) {
        ScriptAbility self = ability;
        self.params.append({QStringLiteral("Defined"), QStringLiteral("Self")});
        return checkChangeZoneDefined(self, playerChosen, svars, shared);
    }
    if (!ability.has(QStringLiteral("ValidTgts")) && ability.has(QStringLiteral("Defined")) &&
        ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Remembered")) {
        return checkChangeZoneDefined(ability, playerChosen, svars, shared);
    }
    if (!ability.has(QStringLiteral("ValidTgts")) &&
        ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") &&
        ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Library")) {
        return checkChangeZoneRememberedFromLibraryDeferred(ability, playerChosen, shared);
    }
    if (!ability.has(QStringLiteral("ValidTgts")) &&
        ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered")) {
        return checkChangeZoneRemembered(ability, playerChosen, svars, shared);
    }
    const bool picks = !ability.has(QStringLiteral("ValidTgts")) || targetsPlayersOnly(ability);
    if (acrossBattlefieldPick(ability)) {
        return checkChangeZoneAcrossBattlefield(ability, playerChosen, svars, shared);
    }
    if (handOrGravePlayerPick(ability)) {
        // The pick spans two zones, so only a plain move to exile (nothing about how it enters or in what order).
        QStringList reasons = checkChangeZoneFromHand(ability, playerChosen, svars, shared);
        for (const char *key : {"Tapped", "Attacking", "LibraryPosition", "Reorder", "Shuffle", "WithCountersType",
                                "WithCountersAmount", "AtRandom", "AttachedTo", "Imprint", "ForgetOtherRemembered"}) {
            if (ability.has(QLatin1String(key))) {
                reasons.append(QStringLiteral("zone:ChangeZone.Origin.") +
                               ability.param(QStringLiteral("Origin")).trimmed());
            }
        }
        if (ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Exile")) {
            reasons.append(QStringLiteral("zone:ChangeZone.Origin.") +
                           ability.param(QStringLiteral("Origin")).trimmed());
        }
        reasons.removeDuplicates();
        return reasons;
    }
    // `Origin$ Sideboard,Exile` (either order), untargeted, to the hand (Karn, the Great Creator): the caster
    // picks one matching card they own from outside the game or from their face-up exile, or none. Read like the
    // sideboard wish; any extra move option stays manual.
    if (!ability.has(QStringLiteral("ValidTgts")) && !ability.has(QStringLiteral("Defined")) &&
        originIs(ability, {QStringLiteral("Sideboard"), QStringLiteral("Exile")}) &&
        !ability.has(QStringLiteral("DefinedPlayer")) && !ability.has(QStringLiteral("Chooser"))) {
        QStringList reasons = checkChangeZoneFromHand(ability, playerChosen, svars, shared, true);
        // The move options the server does not read for this pick; checkChangeZoneFromHand accepts them for other
        // shapes.
        static const QStringList unread = {
            "Tapped",        "Attacking",         "Blocking",         "LibraryPosition",
            "Reorder",       "Shuffle",           "WithCountersType", "WithCountersAmount",
            "AtRandom",      "AttachedTo",        "ExileFaceDown",    "FaceDown",
            "FaceDownPower", "FaceDownToughness", "FaceDownSetType",  "WithMayLook",
            "NoReveal",      "GainControl",       "ForgetChanged",    "Foretold",
            "ForetoldCost",  "Unimprint",         "Imprint",          "ForgetOtherRemembered",
            "Exactly",       "DifferentNames"};
        bool extra = ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Hand") ||
                     ability.param(QStringLiteral("Hidden")).trimmed() != QLatin1String("True") ||
                     ability.param(QStringLiteral("ChangeType")).trimmed().isEmpty() ||
                     ability.param(QStringLiteral("Reveal"), QStringLiteral("True")).trimmed() != QLatin1String("True");
        for (const QString &key : unread) {
            extra = extra || ability.has(key);
        }
        if (extra) {
            reasons.append(QStringLiteral("zone:ChangeZone.Origin.") +
                           ability.param(QStringLiteral("Origin")).trimmed());
        }
        reasons.removeDuplicates();
        return reasons;
    }
    // A wish: an untargeted pick out of the caster's sideboard ("outside the game"), read like a hand pick.
    if (picks && !ability.has(QStringLiteral("Defined")) && originIs(ability, {QStringLiteral("Sideboard")})) {
        return checkChangeZoneFromHand(ability, playerChosen, svars, shared, true);
    }
    if (picks && !ability.has(QStringLiteral("Defined")) &&
        ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Hand")) {
        return checkChangeZoneFromHand(ability, playerChosen, svars, shared);
    }
    if (picks && !ability.has(QStringLiteral("Defined")) &&
        ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Graveyard")) {
        return checkChangeZoneFromGraveyard(ability, playerChosen, svars, shared);
    }
    if (exilePickForm(ability)) {
        return checkChangeZoneFromExilePick(ability, playerChosen, svars, shared);
    }
    const QString zones = ability.param(QStringLiteral("Origin")).trimmed();
    if (!ability.has(QStringLiteral("ValidTgts")) && !ability.has(QStringLiteral("Defined")) &&
        (zones == QLatin1String("Graveyard,Exile") || zones == QLatin1String("Exile,Graveyard"))) {
        return checkChangeZoneFromGraveyardOrExile(ability, playerChosen, svars, shared);
    }
    // One untargeted pick across two of the caster's own zones (hand, graveyard, library).
    if (ownTwoZonePick(ability)) {
        return checkChangeZoneOwnTwoZonePick(ability, playerChosen, svars, shared);
    }
    // One untargeted pick across the hand and graveyard of the player the parent link targeted
    // (`DefinedPlayer$ Targeted`, `Chooser$ You`): the caster picks the card (Memory Leak).
    if (!ability.has(QStringLiteral("ValidTgts")) && !ability.has(QStringLiteral("Defined")) &&
        originIs(ability, {QStringLiteral("Hand"), QStringLiteral("Graveyard")}) &&
        (ability.param(QStringLiteral("DefinedPlayer")).trimmed() == QLatin1String("Targeted") ||
         ability.param(QStringLiteral("DefinedPlayer")).trimmed() == QLatin1String("TargetedPlayer")) &&
        ability.param(QStringLiteral("Chooser")).trimmed() == QLatin1String("You")) {
        return checkChangeZoneFromHand(ability, playerChosen, svars, shared);
    }
    // "search target player's graveyard, hand, and library": the caster picks named cards across the three zones
    // of the targeted player, to exile (the server reads the same shape in planChosen).
    if (targetsPlayersOnly(ability) && !ability.has(QStringLiteral("Defined")) &&
        originIs(ability, {QStringLiteral("Graveyard"), QStringLiteral("Hand"), QStringLiteral("Library")}) &&
        ability.param(QStringLiteral("DefinedPlayer")).trimmed() == QLatin1String("Targeted") &&
        ability.param(QStringLiteral("Chooser")).trimmed() == QLatin1String("You")) {
        QStringList reasons = checkChangeZoneFromHand(ability, playerChosen, svars, shared);
        if (ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Exile")) {
            reasons.append(QStringLiteral("zone:ChangeZone.Origin.") +
                           ability.param(QStringLiteral("Origin")).trimmed());
        }
        reasons.removeDuplicates();
        return reasons;
    }
    if (picks && !ability.has(QStringLiteral("Defined")) && ability.has(QStringLiteral("ChangeType")) &&
        ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Battlefield")) {
        return checkChangeZoneFromBattlefieldPick(ability, playerChosen, svars, shared);
    }
    // "search target player's library for up to N cards": the caster searches the targeted player's library (the
    // cards are not targets) and the cards go to that player's hand, graveyard or exile; the server reads the same
    // shape (planLibrarySearch). Every other destination or a second player word stays manual.
    const bool searchesTargetedLibrary = targetsPlayersOnly(ability) && !ability.has(QStringLiteral("Defined")) &&
                                         ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Library");
    // "target opponent chooses N of those cards" (Gifts Ungiven, Intuition): the caster's library holds the
    // cards an earlier search remembered (`ChangeType$ Card.IsRemembered`, `NoLooking$ True`), and the targeted player
    // (`Chooser$ Targeted`) picks among them for the caster's hand, graveyard or exile. planSearchBy reads the pair
    // (the chooser sees the remembered cards only).
    const bool opponentPicksRemembered = [&] {
        const QString to = ability.param(QStringLiteral("Destination")).trimmed();
        const QString pickOwner = ability.param(QStringLiteral("DefinedPlayer")).trimmed();
        const QString pickChooser = ability.param(QStringLiteral("Chooser")).trimmed();
        return searchesTargetedLibrary && pickOwner == QLatin1String("You") &&
               (pickChooser == QLatin1String("Targeted") || pickChooser == QLatin1String("TargetedPlayer")) &&
               ability.param(QStringLiteral("ChangeType")).trimmed() == QLatin1String("Card.IsRemembered") &&
               ability.param(QStringLiteral("NoLooking")).trimmed() == QLatin1String("True") &&
               (to == QLatin1String("Hand") || to == QLatin1String("Graveyard") || to == QLatin1String("Exile")) &&
               !ability.has(QStringLiteral("RememberChanged")) && !ability.has(QStringLiteral("Imprint")) &&
               !ability.has(QStringLiteral("OriginAlternative")) && !ability.has(QStringLiteral("Reorder")) &&
               !ability.has(QStringLiteral("Tapped")) && !ability.has(QStringLiteral("GainControl")) &&
               !ability.has(QStringLiteral("AtRandom")) && !ability.has(QStringLiteral("LibraryPosition"));
    }();
    if ((!ability.has(QStringLiteral("ValidTgts")) || searchesTargetedLibrary) &&
        !ability.has(QStringLiteral("Defined")) &&
        ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Library")) {
        const QStringList chooserWhy = chooserReasons(ability, true);
        QSet<QString> searchShared = shared;
        if (chooserWhy.isEmpty() || opponentPicksRemembered) {
            searchShared.insert(QStringLiteral("Chooser"));
        }
        QStringList reasons =
            checkChangeZoneFromLibraryDeferred(ability, playerChosen, svars, searchShared, /*deferShuffle=*/true);
        if (searchesTargetedLibrary) {
            const QString to = ability.param(QStringLiteral("Destination")).trimmed();
            // `Chooser$ Targeted` is the target's own search: the own-library shapes (onto the battlefield,
            // tapped, top or bottom of the library) are read as for the caster's own search.
            const QString who = ability.param(QStringLiteral("Chooser")).trimmed();
            // `DefinedPlayer$ Targeted` ("each target player searches their library") says the same: each targeted
            // player searches their own library (planLibrarySearch walks them in turn order).
            const QString owner = ability.param(QStringLiteral("DefinedPlayer")).trimmed();
            const bool eachTargetSearches =
                (owner == QLatin1String("Targeted") || owner == QLatin1String("TargetedPlayer")) && who.isEmpty();
            // `DefinedPlayer$ TriggeredPlayer | Chooser$ TriggeredPlayer`: the trigger's player searches
            // their own library and the target only gates the search (Oath of Lieges); the server reads the pair in
            // planLibrarySearch.
            const bool triggeredSearch =
                owner == QLatin1String("TriggeredPlayer") && who == QLatin1String("TriggeredPlayer");
            const bool ownSearch = who == QLatin1String("Targeted") || who == QLatin1String("TargetedPlayer") ||
                                   eachTargetSearches || triggeredSearch;
            // The caster searches the target's library and puts the found card onto their own battlefield under
            // their control (Acquire, Bribery: GainControl$ True).
            const QString gain = ability.param(QStringLiteral("GainControl")).trimmed();
            const bool gainControlSearch =
                (gain == QLatin1String("True") || gain == QLatin1String("You")) && who.isEmpty();
            const bool otherZone =
                to != QLatin1String("Hand") && to != QLatin1String("Graveyard") && to != QLatin1String("Exile") &&
                !(ownSearch && (to == QLatin1String("Battlefield") || to == QLatin1String("Library"))) &&
                !(gainControlSearch && to == QLatin1String("Battlefield"));
            // The caster searches the target's library and remembers a card that stays there (no position), for a
            // later link of the resolve to play or copy (Knowledge Exploitation).
            const bool rememberInLibrary =
                to == QLatin1String("Library") && who == QLatin1String("You") &&
                (owner == QLatin1String("Targeted") || owner == QLatin1String("TargetedPlayer") ||
                 owner == QLatin1String("TargetedOwner")) &&
                !ability.has(QStringLiteral("LibraryPosition")) && !ability.has(QStringLiteral("Tapped")) &&
                !ability.has(QStringLiteral("Reorder")) && !ability.has(QStringLiteral("OriginAlternative")) &&
                ability.param(QStringLiteral("RememberChanged")).trimmed() == QLatin1String("True");
            // `DefinedPlayer$ Targeted` beside a `Chooser$` only names the library's owner (the targeted
            // player the link already searches): planForChoosers reads that player and chooserFor the picker. The
            // caster's own pick of those cards may be remembered (Grinning Totem, Praetor's Grasp, Earwig Squad).
            const bool namesTarget = owner == QLatin1String("Targeted") || owner == QLatin1String("TargetedPlayer");
            const bool casterSearches = who == QLatin1String("You") || (who.isEmpty() && owner.isEmpty());
            const bool rememberCasterPick =
                casterSearches && !ability.has(QStringLiteral("Imprint")) &&
                !ability.has(QStringLiteral("ForgetOtherRemembered")) && !ability.has(QStringLiteral("Reorder")) &&
                !ability.has(QStringLiteral("LibraryPosition")) &&
                ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Library");
            if ((otherZone && !rememberInLibrary) ||
                (ability.has(QStringLiteral("DefinedPlayer")) && !eachTargetSearches && !rememberInLibrary &&
                 !opponentPicksRemembered && !(namesTarget && !who.isEmpty()) && !triggeredSearch) ||
                // The targeted player searching their own library and graveyard (`Chooser$ Targeted`): the
                // search reads the searcher's alternative zones (planLibrarySearch) like the caster's own.
                (ability.has(QStringLiteral("OriginAlternative")) &&
                 !(ownSearch && !eachTargetSearches && to == QLatin1String("Hand"))) ||
                (ability.has(QStringLiteral("RememberChanged")) && !rememberInLibrary && !rememberCasterPick) ||
                ability.has(QStringLiteral("AttachedTo")) || ability.has(QStringLiteral("AttachedToPlayer")) ||
                ability.has(QStringLiteral("Reorder")) ||
                (!ownSearch && !gainControlSearch && ability.has(QStringLiteral("Tapped")))) {
                reasons.append(QStringLiteral("param:ChangeZone.DefinedPlayer"));
            }
        }
        if (!chooserWhy.isEmpty() && !opponentPicksRemembered) {
            reasons.append(chooserWhy);
        }
        reasons.removeDuplicates();
        reasons.append(definedPlayerReasons(ability));
        return reasons;
    }
    static const QSet<QString> allowed = {"ForgetOtherRemembered",
                                          "ForgetOtherTargets",
                                          "Unimprint",
                                          "ValidTgts",
                                          "Mandatory",
                                          "Origin",
                                          "Destination",
                                          "LibraryPosition",
                                          "TargetMin",
                                          "TargetMax",
                                          "TargetValidTargeting",
                                          "ChangeNum",
                                          "Defined",
                                          "RememberChanged",
                                          "Imprint",
                                          "ImprintLast",
                                          "TgtZone",
                                          "RememberTargets",
                                          "GainControl",
                                          "RememberLKI",
                                          "TargetType",
                                          "Duration",
                                          "WithCountersType",
                                          "WithCountersAmount",
                                          "AlternativeDecider",
                                          "DestinationAlternative",
                                          "DestAltSVar",
                                          "DestAltSVarCompare",
                                          "LibraryPositionAlternative",
                                          "Tapped",
                                          "Attacking",
                                          "Shuffle",
                                          "TargetsWithDefinedController",
                                          "StaticEffect",
                                          "StaticEffectCheckSVar",
                                          "StaticEffectSVarCompare",
                                          "DefinedPlayer",
                                          "Chooser",
                                          "FaceDown",
                                          "FaceDownPower",
                                          "FaceDownToughness",
                                          "FaceDownSetType",
                                          "ThisDefinedAndTgts",
                                          "MaxTotalTargetCMC",
                                          "MaxTotalTargetPower",
                                          "TargetsWithDifferentCMC",
                                          "TargetsWithSameCreatureType",
                                          "TargetsWithDifferentNames",
                                          "TargetsForEachPlayer",
                                          "SelectPrompt",
                                          "Optional",
                                          "AttachedTo",
                                          "Hidden"};
    QStringList reasons = checkZoneLinkParams(ability, allowed, playerChosen, svars, shared, {"Optional"});
    // Hidden$ True only says the move is not announced; the server never announces a targeted
    // move's cards. False would name them to the table.
    if (ability.has(QStringLiteral("Hidden")) &&
        ability.param(QStringLiteral("Hidden")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.Hidden"));
    }
    // `Optional$ You|True` on a targeted move: the caster may decline after targeting (planCards asks once).
    // Another value names a decider the resolver doesn't ask.
    if (ability.has(QStringLiteral("Optional"))) {
        const QString optional = ability.param(QStringLiteral("Optional")).trimmed();
        if (optional != QLatin1String("True") && optional != QLatin1String("You")) {
            reasons.append(QStringLiteral("param:ChangeZone.Optional"));
        }
    }
    // `ThisDefinedAndTgts$ Self`: the source moves with the targets; the server reads the same verdict from the spec.
    if (ZoneMoveSpec::parse(ability).unsupported.contains(QStringLiteral("zone-param:ThisDefinedAndTgts"))) {
        reasons.append(QStringLiteral("param:ChangeZone.ThisDefinedAndTgts"));
    }
    // On a targeted card move `DefinedPlayer$` only restates who gets the card (GainControl$'s
    // player); the targets already say whose zone it is. Any other use stays manual.
    // `DefinedPlayer$ You` / `Chooser$ You` on a targeted card move restate who picks the targets: the caster does.
    const bool youOnly = !targetsPlayersOnly(ability);
    const QString definedPlayer = ability.param(QStringLiteral("DefinedPlayer")).trimmed();
    // `DefinedPlayer$ TargetedController | Chooser$ TargetedController | Optional$ True` to exile (Brazen
    // Bluff, Livio): the targeted card's controller is asked, at resolve time, whether to exile it. One target only;
    // the server asks that card's controller instead of the caster (planCards).
    const bool controllerMay =
        ability.has(QStringLiteral("ValidTgts")) && !ability.has(QStringLiteral("Defined")) &&
        definedPlayer == QLatin1String("TargetedController") &&
        ability.param(QStringLiteral("Chooser")).trimmed() == QLatin1String("TargetedController") &&
        ability.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True") &&
        ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Exile") &&
        !ability.has(QStringLiteral("TargetMax")) && !ability.has(QStringLiteral("TargetMin")) &&
        !ability.has(QStringLiteral("GainControl"));
    if (ability.has(QStringLiteral("DefinedPlayer")) &&
        (definedPlayer == QLatin1String("True") ||
         definedPlayer != ability.param(QStringLiteral("GainControl")).trimmed()) &&
        !(youOnly && definedPlayer == QLatin1String("You")) && !controllerMay) {
        reasons.append(QStringLiteral("param:ChangeZone.DefinedPlayer"));
    }
    if (ability.has(QStringLiteral("Chooser")) && !controllerMay &&
        !(youOnly && ability.param(QStringLiteral("Chooser")).trimmed() == QLatin1String("You"))) {
        reasons.append(QStringLiteral("param:ChangeZone.Chooser"));
    }
    reasons.append(staticEffectReasons(ability, svars));
    reasons.append(destAltSVarReasons(ability, svars));
    reasons.append(targetsControllerReasons(ability));
    reasons.append(targetLimitReasons(ability, svars, QStringLiteral("MaxTotalTargetCMC")));
    reasons.append(targetLimitReasons(ability, svars, QStringLiteral("MaxTotalTargetPower")));
    reasons.append(targetsComparedReasons(ability, QStringLiteral("TargetsWithDifferentCMC")));
    reasons.append(targetsComparedReasons(ability, QStringLiteral("TargetsWithSameCreatureType")));
    reasons.append(targetsComparedReasons(ability, QStringLiteral("TargetsWithDifferentNames")));
    reasons.append(graveyardCounterReasons(ability, svars));
    reasons.append(targetedAttachedToReasons(ability));
    reasons.append(forgetOtherReasons(ability));
    // `ForgetOtherTargets$ True` (a flicker's own link): the same drop as ForgetOtherRemembered, read only beside
    // `RememberTargets$ True`, which supplies the cards that stay remembered.
    if (ability.has(QStringLiteral("ForgetOtherTargets")) &&
        (ability.param(QStringLiteral("ForgetOtherTargets")).trimmed() != QLatin1String("True") ||
         ability.param(QStringLiteral("RememberTargets")).trimmed() != QLatin1String("True"))) {
        reasons.append(QStringLiteral("param:ChangeZone.ForgetOtherTargets"));
    }
    reasons.append(shuffleReasons(ability));
    reasons.append(tappedReasons(ability));
    reasons.append(returnAttackingReasons(ability, true)); // param:ChangeZone.Attacking
    // The two-destination forms are checked centrally in checkChangeZone (they ride several shapes).
    reasons.append(faceDownReasons(ability, ability.param(QStringLiteral("Origin")).trimmed(),
                                   ability.param(QStringLiteral("Destination")).trimmed())); // FACEDOWN
    // `Duration$ UntilHostLeavesPlay` on a move into exile from the battlefield, or from the
    // hand (`ChangeType$` names the pick) or a comma list of those zones (an O-Ring, a Defined$ card, a pick of the
    // caster's permanents: Cloak and Dagger, Entwined); any other duration, origin or destination stays manual.
    const QString durationValue = ability.param(QStringLiteral("Duration")).trimmed();
    if (!durationValue.isEmpty() &&
        (durationValue != QLatin1String("UntilHostLeavesPlay") || !untilHostShapeRead(ability))) {
        reasons.append(QStringLiteral("param:ChangeZone.Duration"));
    }
    reasons.append(imprintReasons(ability));
    // `RememberLKI$ True` remembers the moved cards like RememberTargets; the later links read the
    // values they had before the move (the plan-time snapshot).
    if (ability.has(QStringLiteral("RememberLKI")) &&
        ability.param(QStringLiteral("RememberLKI")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.RememberLKI"));
    }
    // BLINK: `RememberTargets$ True` remembers the targeted cards for the later links of the resolve (a flicker's
    // return); `GainControl$ True` puts a card from a graveyard onto the battlefield under the caster's control. The
    // targeted card leaves a graveyard, which the server plans through its named-taker path, so it reads every
    // single-player form the defined resolver names.
    if (ability.has(QStringLiteral("RememberTargets")) &&
        ability.param(QStringLiteral("RememberTargets")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.RememberTargets"));
    }
    if (ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Graveyard")) {
        reasons.append(gainControlReasons(ability, ability.param(QStringLiteral("Destination")).trimmed(),
                                          QStringLiteral("ChangeZone"), GainControlForms::NamedTaker));
    } else if (ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Exile")) {
        // A targeted exiled card put onto the battlefield enters under the caster's control
        // (Shelob, Dread Weaver); the server moves it out of exile with the taker.
        reasons.append(gainControlReasons(ability, ability.param(QStringLiteral("Destination")).trimmed(),
                                          QStringLiteral("ChangeZone"), GainControlForms::TrueOnly));
    } else if (ability.has(QStringLiteral("GainControl"))) {
        reasons.append(QStringLiteral("param:ChangeZone.GainControl"));
    }
    // TGTZONE: `TgtZone$` names the zone the target is chosen in. It is the origin zone for the zones the targeting
    // path lists (battlefield, graveyard). `Origin$ Stack` (alone, or with the battlefield: `TgtZone$
    // Stack,Battlefield` / `Origin$ Battlefield,Stack`) takes a spell off the stack; the two lists must name the same
    // set.
    auto zoneSet = [](const QString &text) {
        QStringList parts = splitTrimmed(text, QLatin1Char(','));
        parts.sort();
        return parts;
    };
    const QStringList originSet = zoneSet(ability.param(QStringLiteral("Origin")));
    const bool fromStack = originSet.contains(QStringLiteral("Stack"));
    if (ability.has(QStringLiteral("TgtZone")) && zoneSet(ability.param(QStringLiteral("TgtZone"))) != originSet) {
        reasons.append(QStringLiteral("targets:ChangeZone.TgtZone"));
    }
    if (ability.has(QStringLiteral("TargetType"))) {
        // A spell only: moving an ability off the stack is not resolved. The controller word (`Spell.OppCtrl`,
        // `Spell.YouCtrl`) narrows which spells, and the server filters the offered stack cards by it.
        const QString type = ability.param(QStringLiteral("TargetType")).trimmed();
        const bool spellForm = type == QLatin1String("Spell") || type == QLatin1String("Spell.OppCtrl") ||
                               type == QLatin1String("Spell.YouCtrl");
        if (!fromStack || !spellForm) {
            reasons.append(QStringLiteral("targets:ChangeZone.TargetType"));
        }
    }
    if (ability.has(QStringLiteral("TargetValidTargeting"))) {
        // The targeted spell must itself target what the filter names ("exile target instant or
        // sorcery spell that targets you", Shell of the Last Kappa). Only a stack move has such a spell; the server
        // checks the filter on every offered spell and on the drawn arrow.
        const bool filterRead =
            fromStack && targetValidTargetingReasons(ability.param(QStringLiteral("TargetValidTargeting")),
                                                     QStringLiteral("param:ChangeZone.TargetValidTargeting"))
                             .isEmpty();
        if (!filterRead) {
            reasons.append(QStringLiteral("param:ChangeZone.TargetValidTargeting"));
        }
    }
    if (!ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:none"));
    } else if (TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")), true).players != TargetSpec::None) {
        reasons.append(QStringLiteral("valid:Player"));
    }
    if (ability.has(QStringLiteral("ChangeNum"))) {
        bool ok = false;
        const int n = ability.param(QStringLiteral("ChangeNum")).trimmed().toInt(&ok);
        if (!ok || n != 1) {
            reasons.append(QStringLiteral("zone:ChangeZone.ChangeNum"));
        }
    }
    const QString origin = ability.param(QStringLiteral("Origin"), QStringLiteral("(none)")).trimmed();
    const QString destination = ability.param(QStringLiteral("Destination"), QStringLiteral("(none)")).trimmed();
    static const QSet<QString> fromBattlefield = {"Graveyard", "Exile", "Hand", "Library"};
    static const QSet<QString> fromGraveyard = {"Exile", "Hand", "Library", "Battlefield"};
    static const QSet<QString> fromStackTo = {"Exile", "Hand", "Library", "Command"};
    if (fromStack) {
        // The stack alone or with the battlefield. The card goes to the hand, exile or the top or bottom of the
        // library.
        for (const QString &part : originSet) {
            // A graveyard card among the targets (Endless Detour) goes to its owner's library, the only
            // destination the Graveyard part keeps.
            const bool graveCard =
                part == QLatin1String("Graveyard") && destination == QLatin1String("Library") &&
                ability.param(QStringLiteral("ValidTgts")).contains(QLatin1String("inZoneGraveyard"));
            if (part != QLatin1String("Stack") && part != QLatin1String("Battlefield") && !graveCard) {
                reasons.append(QStringLiteral("zone:ChangeZone.Origin.") + part);
            }
        }
        if (!fromStackTo.contains(destination)) {
            reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
        }
        bool ok = false;
        const int position = ability.param(QStringLiteral("LibraryPosition")).trimmed().toInt(&ok);
        // A spell goes to the hand, exile or the top or bottom of the library. A target that may be a
        // permanent or a spell (Commit: Origin$ Battlefield,Stack) puts whichever it is into the library at a set
        // position: the battlefield path places a permanent there and the stack path places the spell.
        const bool alsoBattlefield = originSet.contains(QStringLiteral("Battlefield"));
        if (ability.has(QStringLiteral("LibraryPosition")) &&
            (!ok || position < -1 || (position > 0 && !alsoBattlefield))) {
            reasons.append(QStringLiteral("zone:ChangeZone.LibraryPosition"));
        }
    } else if (origin == QLatin1String("Battlefield")) {
        if (!fromBattlefield.contains(destination)) {
            reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
        }
    } else if (origin == QLatin1String("Graveyard")) {
        if (!fromGraveyard.contains(destination)) {
            reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
        }
    } else if (origin == QLatin1String("Exile")) {
        // A targeted move of an exiled card ("put target exiled card with warp on the bottom of
        // its owner's library", "target card exiled with CARDNAME"). The server moves it out of exile like a
        // graveyard card. Destinations: hand, graveyard, library (top or bottom) and battlefield.
        static const QSet<QString> fromExileTarget = {"Hand", "Graveyard", "Library", "Battlefield"};
        if (!fromExileTarget.contains(destination)) {
            reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
        }
    } else {
        reasons.append(QStringLiteral("zone:ChangeZone.Origin.") + origin);
        if (!fromBattlefield.contains(destination)) {
            reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
        }
    }
    return reasons;
}

/// ChangeZone parameters judged centrally after shape dispatch; added to each shape's allowed set upfront so
/// checkLinkParams() never raises a refusal that checkChangeZone() would then have to settle.
QSet<QString> sharedChangeZoneParams(const ScriptAbility &ability,
                                     const QMap<QString, QString> *svars,
                                     const QSet<QString> &extraAllowed,
                                     const QStringList &visibility,
                                     const QStringList &alt)
{
    QSet<QString> shared = extraAllowed;
    for (const char *key : {"Reveal", "NoReveal", "AlreadyRevealed", "NoLooking"}) {
        const QString reason = QStringLiteral("param:%1.%2").arg(ability.api, QLatin1String(key));
        if (!visibility.contains(reason)) {
            shared.insert(QLatin1String(key));
        }
    }
    if ((ability.has(QStringLiteral("AlternativeDecider")) || ability.has(QStringLiteral("DestinationAlternative")) ||
         ability.has(QStringLiteral("LibraryPositionAlternative"))) &&
        alt.isEmpty()) {
        for (const char *key : {"AlternativeDecider", "DestinationAlternative", "LibraryPositionAlternative"}) {
            shared.insert(QLatin1String(key));
        }
    }
    if (ability.has(QStringLiteral("ShuffleNonMandatory"))) {
        const QString value = ability.param(QStringLiteral("ShuffleNonMandatory")).trimmed();
        const bool shuffles = ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Library") ||
                              ability.param(QStringLiteral("Shuffle")).trimmed() == QLatin1String("True");
        if ((value == QLatin1String("True") || value == QLatin1String("False")) && shuffles) {
            shared.insert(QStringLiteral("ShuffleNonMandatory"));
        }
    }
    if (ability.has(QStringLiteral("AtEOT")) &&
        ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Battlefield") &&
        TokenEffect::endStepFromName(ability.param(QStringLiteral("AtEOT"))) != TokenEffect::EndStep::None) {
        shared.insert(QStringLiteral("AtEOT"));
    }
    if (ability.has(QStringLiteral("LeaveBattlefield")) &&
        ability.param(QStringLiteral("LeaveBattlefield")).trimmed() == QLatin1String("Exile") &&
        ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Battlefield")) {
        shared.insert(QStringLiteral("LeaveBattlefield"));
    }
    const bool hasReturnAbility = ability.has(QStringLiteral("ReturnAbility"));
    const bool hasReturnValid = ability.has(QStringLiteral("ReturnValid"));
    if (hasReturnAbility || hasReturnValid) {
        const bool linked = returnLinkedShape(ability);
        if (hasReturnAbility && linked && svars &&
            svars->contains(ability.param(QStringLiteral("ReturnAbility")).trimmed())) {
            shared.insert(QStringLiteral("ReturnAbility"));
        }
        if (hasReturnValid && hasReturnAbility && linked &&
            returnValidRead(ability.param(QStringLiteral("ReturnValid")))) {
            shared.insert(QStringLiteral("ReturnValid"));
        }
    }
    if (ability.has(QStringLiteral("Duration")) &&
        ability.param(QStringLiteral("Duration")).trimmed() == QLatin1String("UntilHostLeavesPlay") &&
        untilHostShapeRead(ability)) {
        shared.insert(QStringLiteral("Duration"));
    }
    return shared;
}

QStringList checkChangeZone(const ScriptAbility &ability,
                            bool playerChosen,
                            const QMap<QString, QString> *svars,
                            const QSet<QString> &extraAllowed)
{
    // `ChangeNum$ 1` beside a `Defined$` that names exactly one card (and no `ChangeType$`
    // pick) only restates that one card moves, so the key is dropped before the shapes read it. A Defined$ that can
    // name several cards (Remembered, TriggeredCards, ExiledWith, ...) moves them all, so its ChangeNum$ stays refused.
    static const QSet<QString> singleCardDefined = {"Self", "ParentTarget", "TriggeredCard", "TriggeredCardLKICopy",
                                                    "TriggeredNewCardLKICopy"};
    if (ability.has(QStringLiteral("ChangeNum")) && ability.has(QStringLiteral("Defined")) &&
        !ability.has(QStringLiteral("ChangeType")) &&
        singleCardDefined.contains(ability.param(QStringLiteral("Defined")).trimmed()) &&
        ability.param(QStringLiteral("ChangeNum")).trimmed() == QLatin1String("1")) {
        ScriptAbility stripped = ability;
        stripped.params.removeIf(
            [](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("ChangeNum"); });
        return checkChangeZone(stripped, playerChosen, svars, extraAllowed);
    }
    // A `Defined$` card move whose `ValidTgts$` names only a player that the unless-cost reads
    // (`UnlessPayer$ Targeted`, Athreos, God of Passage; the unless keys are read before this check) moves its Defined$
    // card; the player is no card or zone pick. The shapes judge it as the untargeted Defined$ move (where
    // `DefinedPlayer$ You` restates the caster); the server's planMove reads the same split
    // (definedBesidePlayerTarget).
    if (definedBesidePlayerTarget(ability)) {
        ScriptAbility stripped = ability;
        stripped.params.removeIf([](const QPair<QString, QString> &pair) {
            return pair.first == QLatin1String("ValidTgts") || pair.first == QLatin1String("IsCurse");
        });
        return checkChangeZone(stripped, playerChosen, svars, extraAllowed);
    }
    // The visibility parameters say who is shown the moved cards, never which cards move.
    const QStringList visibility = checkVisibilityParams(ability);
    // The two-destination forms (top or bottom of a library, hand or graveyard) ride a targeted move, a pick or
    // a search.
    const bool hasAlt = ability.has(QStringLiteral("AlternativeDecider")) ||
                        ability.has(QStringLiteral("DestinationAlternative")) ||
                        ability.has(QStringLiteral("LibraryPositionAlternative"));
    const QStringList alt = hasAlt ? alternativeReasons(ability) : QStringList{};
    const QSet<QString> shared = sharedChangeZoneParams(ability, svars, extraAllowed, visibility, alt);
    QStringList reasons = checkChangeZoneShapes(ability, playerChosen, svars, shared);
    for (const QString &reason : visibility) {
        if (!reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
    for (const QString &reason : alt) {
        if (!reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
    // `ShuffleNonMandatory$ True|False` makes the shuffle after a search or a move into a library the
    // owner's choice (asked at resolve). It needs a shuffle to make optional.
    if (ability.has(QStringLiteral("ShuffleNonMandatory")) && !shared.contains(QStringLiteral("ShuffleNonMandatory"))) {
        const QString reason = QStringLiteral("param:ChangeZone.ShuffleNonMandatory");
        if (!reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
    // `AtEOT$` leaves an end-step duty on each moved permanent. Only a move onto the battlefield
    // leaves one, and only for an action the shared duty runner knows (the same names Token/Animate/Pump read).
    if (ability.has(QStringLiteral("AtEOT")) && !shared.contains(QStringLiteral("AtEOT"))) {
        const QString reason = QStringLiteral("param:ChangeZone.AtEOT");
        if (!reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
    // "if it would leave the battlefield, exile it instead" rides the card this move puts there.
    if (ability.has(QStringLiteral("LeaveBattlefield")) && !shared.contains(QStringLiteral("LeaveBattlefield"))) {
        const QString reason = QStringLiteral("param:ChangeZone.LeaveBattlefield");
        if (!reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
    checkReturnParams(ability, svars, reasons);
    if (ability.has(QStringLiteral("Duration")) && !shared.contains(QStringLiteral("Duration"))) {
        // `Duration$ UntilHostLeavesPlay` rides on every shape the server links to the host (a targeted, Defined$ or
        // picked battlefield card, or a card picked from a hand) when it is exiled; any other duration or move stays
        // manual. The same reader as the shape check above decides.
        const QString reason = QStringLiteral("param:ChangeZone.Duration");
        if (!reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
    return reasons;
}

} // namespace

namespace
{
/// The combat forms ChangeZone reads from the trigger's event.
void changeZoneInContext(const CheckContext &context, CheckResult &out)
{
    const ScriptAbility &ability = context.ability;
    const TriggerScope triggerScope = context.trigger();
    const QString attacking = ability.param(QStringLiteral("Attacking")).trimmed();
    // `Attacking$ TriggeredDefender` (Kaalia of the Vast) reads the defending
    // player of the trigger's event, so it stands only in an attack trigger's chain.
    if (attacking == QLatin1String("TriggeredDefender") && !triggerScope.hasTriggeredDefendingPlayer) {
        out.raise(QStringLiteral("param:ChangeZone.Attacking"));
    }
    // The same form as Dig's (Zara, Renegade Recruiter).
    if (attacking == attackingDefenderOrPlaneswalkerForm() && !triggerScope.hasTriggeredDefendingPlayer) {
        out.raise(QStringLiteral("param:ChangeZone.Attacking"));
    }
    // `Blocking$ TriggeredAttacker` (Aetherplasm) reads the attacking creature of
    // the trigger's event, so it stands only in a trigger chain whose event names one.
    if (ability.param(QStringLiteral("Blocking")).trimmed() == QLatin1String("TriggeredAttacker") &&
        !triggerScope.hasTriggeredAttacker) {
        out.raise(QStringLiteral("param:ChangeZone.Blocking"));
    }
}
} // namespace

void registerZoneChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = inContext(listCheck(checkChangeZoneWithSvars), changeZoneInContext);
    check.changesHand = true;
    check.changesBoard = true;
    registry.add(QStringLiteral("ChangeZone"), check);
}

} // namespace rules
