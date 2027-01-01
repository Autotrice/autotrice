// Card facts for the board, boardFor, and amount evaluation (evalAmount, amountOf), split out of effect_support.cpp
// (#4657).

#include "effect_support_board_eval.h"

#include "../server.h"
#include "../server_room.h"
#include "defined_resolver.h"
#include "effect_handler.h"
#include "effect_support_card_snapshot.h"
#include "effect_support_identity.h"
#include "effect_support_internal.h"
#include "effect_support_offer_lifecycle.h"
#include "effect_support_replacement_gates.h"
#include "effect_support_token_planner.h"
#include "effects/exiled_with.h"
#include "remembered_object.h"
#include "server_arrow.h"
#include "server_cant_actions.h"
#include "server_cant_target.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_counter.h"
#include "server_effect_statics.h"
#include "server_etb_counters.h"
#include "server_eval_cache.h"
#include "server_exiled_with.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_lost_abilities.h"
#include "server_mana.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_response_containers.h"
#include "server_rules_support.h"

#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <algorithm>
#include <functional>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/link_specs/effect_support_board_eval_link_spec.h>
#include <libcockatrice/rules/mana_provenance.h>
#include <libcockatrice/rules/optional_attack_cost.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/triggers/chapter.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>
#include <limits>
#include <memory>
#include <optional>
#include <utility>

using effecthandlers::nameOf;
using serverrules::faceOf;

namespace effectsupport
{
QList<ReplacementHolder> liveReplacementLines(const QList<Server_Player *> &players,
                                              const rules::CardScriptLibrary &library,
                                              int events,
                                              ReplacementScanGuards guards)
{
    QList<ReplacementHolder> out;
    for (Server_Player *holder : players) {
        if (guards.skipConceded && holder->getConceded()) {
            continue;
        }
        for (const Server_Card *permanent : serverrules::permanentsOf(holder)) {
            if (permanent->getFaceDown() || (guards.skipOffered && permanent->isOfferedTrigger())) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, permanent);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &r : face->replacements) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (spec.events & events) {
                    out.append({face, &r, spec, holder, permanent});
                }
            }
        }
    }
    return out;
}

void applyRememberedRef(rules::CardFacts &facts,
                        const rules::CardScriptLibrary &library,
                        const RememberedCards *remembered)
{
    if (!remembered || !remembered->produced) {
        return; // no memory: sharesNameWith Remembered stays Unknown, never "every card"
    }
    facts.rememberedRef.names.known = true;
    for (const Server_Card *card : remembered->cards) {
        if (!card || serverrules::publicIdentityOf(card).nameless) {
            continue; // CR 708.2: a face-down card has no name
        }
        const QString name = currentNameOf(library, card); // a remembered copy has the copied card's name (CR 707.2)
        if (!name.isEmpty()) {
            rules::CardFacts named;
            named.nameKnown = true;
            named.name = name;
            serverrules::fillNameRefFromFacts(named, facts.rememberedRef.names);
        }
    }
}

QString currentNameOf(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (!card) {
        return {};
    }
    const serverrules::CardPublicIdentity identity = serverrules::publicIdentityOf(card);
    if (identity.faceDown) {
        return {};
    }
    const QString effectName = serverrules::nameInEffect(library, card);
    if (!effectName.isEmpty()) {
        return effectName;
    }
    if (!card->getCopyOf().isEmpty()) {
        return library.realName(card->getCopyOf()); // the copied printing may carry an alternate title
    }
    if (!identity.activeFace.isEmpty() && serverrules::onBattlefield(card)) {
        // The face name is client-supplied: only a face of this very script counts. A split card (a Room) keeps its
        // whole name.
        const std::shared_ptr<const rules::CardScript> script = card->getTokenScript().isEmpty()
                                                                    ? library.find(identity.name).script
                                                                    : library.findToken(card->getTokenScript());
        const int face = script && !script->isSplit() ? script->faceIndex(identity.activeFace) : -1;
        if (face > 0) {
            return script->faces[face].name;
        }
    }
    return library.realName(identity.name);
}

void applyCurrentName(rules::CardFacts &facts, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (!serverrules::onBattlefield(card)) {
        return;
    }
    const QString name = currentNameOf(library, card);
    if (!name.isEmpty()) {
        facts.nameKnown = true;
        facts.name = name;
    }
}

QString sweepUnknownReason(const Server_Card *card, const QString &valid)
{
    const QString name = nameOf(card).isEmpty() ? QStringLiteral("a card with no known name") : nameOf(card);
    if (valid.contains(QLatin1String("sharesNameWith Targeted")) ||
        valid.contains(QLatin1String("Targeted.sameName")) || valid.contains(QLatin1String("TargetedCard.sameName"))) {
        return QStringLiteral("can't tell whether %1 has the same name as the target and is affected too; resolve it "
                              "by hand")
            .arg(name);
    }
    return QStringLiteral("can't tell whether %1 is %2; resolve it by hand").arg(name, valid);
}

rules::CardFacts::NameRef
nameRefOf(const rules::CardScriptLibrary &library, const QList<Server_Card *> &cards, bool known)
{
    rules::CardFacts::NameRef ref;
    ref.known = known;
    for (const Server_Card *card : cards) {
        if (!card) {
            continue;
        }
        rules::CardFacts facts = serverrules::factsOf(library, card, false);
        applyCurrentName(facts, library, card);
        rules::CardFacts::NameRef one;
        serverrules::fillNameRefFromFacts(facts, one);
        ref.known = ref.known && one.known;
        if (one.manaValues.known && ref.manaValues.known) {
            for (const int value : one.manaValues.values) {
                if (!ref.manaValues.values.contains(value)) {
                    ref.manaValues.values.append(value);
                }
            }
        } else {
            // A card with an unreadable mana value still names the set; SharesCMCWith just cannot answer No.
            ref.manaValues.known = false;
        }
        for (const QString &name : one.names) {
            if (!ref.names.contains(name)) {
                ref.names.append(name);
            }
        }
    }
    return ref;
}

void applyRememberedPlayers(rules::CardFacts &facts, const RememberedCards *remembered, const Server_Player *controller)
{
    // `ControlledBy RememberedController`: the one player controlling the remembered cards. A card that left the
    // battlefield has no controller to read, and cards under two controllers name no single player: both stay unknown.
    if (remembered && remembered->produced && !remembered->cards.isEmpty()) {
        const Server_Player *holder = nullptr;
        bool readable = true;
        for (const Server_Card *card : remembered->cards) {
            const Server_CardZone *zone = card ? card->getZone() : nullptr;
            const auto *who = zone && zone->getName() == QLatin1String(ZoneNames::TABLE)
                                  ? qobject_cast<const Server_Player *>(zone->getPlayer())
                                  : nullptr;
            if (!who || (holder && holder != who)) {
                readable = false;
                break;
            }
            holder = who;
        }
        if (readable && holder && controller) {
            facts.rememberedControllerKnown = true;
            facts.controlledByRememberedController = holder == controller;
        }
    }
    if (!remembered || !remembered->playersProduced) {
        return;
    }
    facts.rememberedPlayerKnown = true;
    for (const Server_Player *player : remembered->players) {
        if (player) {
            facts.controlledByRememberedPlayer = facts.controlledByRememberedPlayer || player == controller;
            facts.rememberedPlayerIds.append(player->getPlayerId());
        }
    }
}

namespace
{
/// T8-439: the chain's memory (a RepeatEach pass frame among others) as card facts. Every zone's facts go through
/// it, so a count that names the iteration's subject (`Remembered` / `IsRemembered`, `RememberedPlayerCtrl`) is
/// judged wherever its cards are, not only on the battlefield.
void applyRememberedFacts(rules::CardFacts &facts,
                          const RememberedCards *remembered,
                          const Server_Card *card,
                          const Server_Player *controller)
{
    if (!remembered) {
        return;
    }
    if (remembered->produced) {
        facts.rememberedKnown = true;
        facts.isRemembered = remembered->cards.contains(const_cast<Server_Card *>(card));
        // #2548: `Aura.AttachedTo Creature.IsRemembered` (Baki's Curse) asks it of the card's host.
        if (facts.attachedToFacts && card && card->getParentCard()) {
            auto host = std::make_shared<rules::CardFacts>(*facts.attachedToFacts);
            host->rememberedKnown = true;
            host->isRemembered = remembered->cards.contains(card->getParentCard());
            facts.attachedToFacts = host;
        }
    }
    applyRememberedPlayers(facts, remembered, controller);
}

/// `DefenderCtrlForRemembered`: controlled by the player a remembered attacker attacks. The attack's defender is
/// read from the combat state for each remembered card still on a battlefield; a remembered card the combat can't
/// place leaves the answer Unknown, never a guess.
void applyRememberedDefenderFacts(rules::CardFacts &facts,
                                  const RememberedCards *remembered,
                                  const CombatState &combat,
                                  int controllerId)
{
    if (!remembered || !remembered->produced || remembered->cards.isEmpty()) {
        return; // no memory: the property stays unanswerable, never "every card"
    }
    bool allReadable = true;
    bool defenderCtrl = false;
    for (const Server_Card *card : remembered->cards) {
        if (!card || !card->getZone() || !card->getZone()->getPlayer() ||
            card->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
            allReadable = false;
            continue;
        }
        const CombatAttack *attack = combat.findAttack(card->getZone()->getPlayer()->getPlayerId(), card->getId());
        defenderCtrl = defenderCtrl || (attack && attack->defenderPlayerId == controllerId);
    }
    facts.combat.rememberedDefenderCtrlKnown = defenderCtrl || allReadable;
    facts.combat.rememberedDefenderCtrl = defenderCtrl;
}

int nextOpponentLeftId(const EffectPlanContext &ctx)
{
    return nextOpponentLeftOf(ctx.game, ctx.players, ctx.caster);
}

/// The player references a selector reads by id beyond the controller booleans: `OwnedBy TargetedController`,
/// `ControlledBy NextOpponentToYourLeft`. `ControlledBy ChoosingPlayer` is left unanswerable (-1): the chooser can be
/// an opponent (Chooser$ Opponent) and the server doesn't record who chose, so assuming the caster would be wrong.
void applyPlayerRefFacts(rules::CardFacts &facts, const EffectPlanContext &ctx, const Server_Player *targetedController)
{
    facts.ownedBy.targetedController = targetedController ? targetedController->getPlayerId() : -1;
    facts.nextOpponentLeftId = nextOpponentLeftId(ctx);
    facts.choosingPlayerId = -1;
}

/// The caster of @p spell answered that they pay its optional cost @p keyword (Bargain, Teamwork). Its number of modes
/// and targets follows that answer before the payment is made; once the spell resolves, the recorded state is known.
bool optionalCostPlanned(const rules::CardScriptLibrary &library, const Server_Card *spell, QLatin1String keyword)
{
    if (!spell || spell->getExtraCostChoice() != 0) {
        return false;
    }
    const rules::CardFace *face = serverrules::faceOf(library, spell);
    return face && std::any_of(face->keywords.cbegin(), face->keywords.cend(),
                               [keyword](const QString &line) { return line.startsWith(keyword); });
}
} // namespace

int nextOpponentLeftOf(const Server_Game *game, const QList<Server_Player *> &, const Server_Player *caster)
{
    return game && caster ? game->nextSeatFrom(caster->getPlayerId(), Server_Game::SEAT_STEP_LEFT) : -1;
}

void applyEffectTargetFacts(rules::CardFacts &facts, const EffectPlanContext &ctx, const Server_Card *card)
{
    bool targeted = card && (card == ctx.targetCard || card == ctx.parentTargetCard);
    QList<Server_Card *> targetCards;
    const auto marks = [&](const QList<EffectTarget> &list) {
        for (const EffectTarget &each : list) {
            if (!each.card) {
                continue;
            }
            targeted = targeted || each.card == card;
            if (!targetCards.contains(each.card)) {
                targetCards.append(each.card);
            }
        }
    };
    marks(ctx.chainTargets);
    marks(ctx.targets);
    marks(ctx.parentTargets);
    if (ctx.targetCard && !targetCards.contains(const_cast<Server_Card *>(ctx.targetCard))) {
        targetCards.append(const_cast<Server_Card *>(ctx.targetCard));
    }
    if (ctx.parentTargetCard && !targetCards.contains(const_cast<Server_Card *>(ctx.parentTargetCard))) {
        targetCards.append(const_cast<Server_Card *>(ctx.parentTargetCard));
    }
    // `blockedByValidThisTurn ParentTarget|Targeted` compares the card's block partners with these objects.
    const auto objectsOf = [](const QList<Server_Card *> &cards) {
        QList<rules::CardFacts::ObjectRef> out;
        for (const Server_Card *each : cards) {
            out.append({each->getSerial(), each->getZoneChanges()});
        }
        return out;
    };
    QList<Server_Card *> parents;
    if (ctx.parentTargetCard) {
        parents.append(const_cast<Server_Card *>(ctx.parentTargetCard));
    }
    for (const EffectTarget &each : ctx.parentTargets) {
        if (each.card && !parents.contains(each.card)) {
            parents.append(each.card);
        }
    }
    if (!parents.isEmpty()) {
        facts.parentTargetObjects = objectsOf(parents);
    }
    if (!targetCards.isEmpty()) {
        facts.targetedObjects = objectsOf(targetCards);
    }
    if (targeted) {
        facts.targetedCardKnown = true;
        facts.isTargetedCard = true;
    } else if (ctx.targetsKnown) {
        facts.targetedCardKnown = true;
        facts.isTargetedCard = false;
    }
    if (ctx.library && !targetCards.isEmpty()) {
        facts.targetedNames = nameRefOf(*ctx.library, targetCards, true);
    }
    // E1: `ControlledBy TargetedController` reads the targeted card's controller (a lone targeted player counts
    // too); `ControlledBy TargetedOrController` reads the targeted player when there is one, else that controller.
    const Server_Player *targetedPlayer = ctx.targetPlayer;
    if (!targetedPlayer && ctx.targets.isEmpty() && ctx.parentTargets.size() == 1 && !ctx.parentTargets.first().card) {
        targetedPlayer = ctx.parentTargets.first().player;
    }
    const Server_Player *targetedController = ctx.targetedController;
    if (!targetedController) {
        targetedController = ctx.parentTargetController;
    }
    if (!targetedController && ctx.targetCard) {
        targetedController = ctx.targetController;
    }
    if (!targetedController && targetedPlayer && !ctx.targetCard && ctx.targets.size() <= 1) {
        targetedController = targetedPlayer;
    }
    if (targetedController) {
        facts.targetedControllerKnown = true;
        facts.controlledByTargetedController =
            facts.controllerId >= 0 && facts.controllerId == targetedController->getPlayerId();
    }
    const Server_Player *targetedOrController = targetedPlayer;
    if (!targetedOrController) {
        if (ctx.targetCard) {
            targetedOrController = ctx.targetController ? ctx.targetController : targetedController;
        } else if (ctx.parentTargets.size() == 1) {
            const EffectTarget &only = ctx.parentTargets.first();
            targetedOrController =
                only.card ? (only.controller ? only.controller : ctx.parentTargetController) : only.player;
        }
        if (!targetedOrController) {
            targetedOrController = targetedController;
        }
    }
    if (targetedOrController) {
        facts.targetedOrControllerKnown = true;
        facts.controlledByTargetedOrController =
            facts.controllerId >= 0 && facts.controllerId == targetedOrController->getPlayerId();
    }
}

void applyRememberTargets(const rules::ScriptAbility &link, const EffectPlanContext &ctx)
{
    const rules::EffectSupportBoardEvalLinkSpec linkSpec{link};
    if (!ctx.remembered) {
        return;
    }
    const bool forget = linkSpec.forgetOtherTargets().trimmed() == QLatin1String("True");
    const bool remember = linkSpec.rememberTargets().trimmed() == QLatin1String("True");
    if (!forget && !remember) {
        return;
    }
    if (forget) {
        ctx.remembered->cards.clear();
        ctx.remembered->players.clear();
        ctx.remembered->playersProduced = false;
    }
    if (!remember) {
        return;
    }
    const auto add = [&](const EffectTarget &each) {
        if (each.card && !ctx.remembered->cards.contains(each.card)) {
            ctx.remembered->cards.append(each.card);
        }
        if (each.player) {
            if (!ctx.remembered->players.contains(each.player)) {
                ctx.remembered->players.append(each.player);
            }
            ctx.remembered->playersProduced = true;
        }
    };
    for (const EffectTarget &each : ctx.targets) {
        add(each);
    }
    if (ctx.targetCard) {
        add({nullptr, ctx.targetCard, ctx.targetController});
    }
    if (ctx.targetPlayer) {
        add({ctx.targetPlayer, nullptr, nullptr});
    }
    ctx.remembered->produced = true;
    ctx.remembered->producedExplicitly = true;
}

void applyTargetPlayerRefFacts(rules::CardFacts &facts,
                               const Server_Game *game,
                               const QList<Server_Player *> &players,
                               const Server_Player *caster,
                               const Server_Card *offer,
                               const Server_Player *controller)
{
    if (facts.controllerId < 0 && controller) {
        facts.controllerId = controller->getPlayerId();
    }
    facts.nextOpponentLeftId = nextOpponentLeftOf(game, players, caster);
    facts.choosingPlayerId = -1;
    if (offer && offer->isRememberedKnown() && controller) {
        facts.rememberedPlayerKnown = true;
        facts.controlledByRememberedPlayer = offer->getRememberedPlayers().contains(controller->getPlayerId());
        // CR 601.2c / 608.2b: a spell whose cast line remembered its corrupted opponents judges `IsCorrupted` as of the
        // cast, so an opponent who gained poison since is not corrupted for it and one who lost it still is.
        if (!offer->isOfferedTrigger() && !offer->isOfferedAbility()) {
            facts.controllerIsCorruptedKnown = true;
            facts.controllerIsCorrupted = facts.controlledByRememberedPlayer;
        }
    }
}

void showHand(Server_AbstractPlayer *owner,
              Server_CardZone *hand,
              const QList<int> &cardIds,
              bool toAll,
              int lookerId,
              GameEventStorage &ges)
{
    QList<Server_Card *> cards;
    QList<int> shown;
    for (Server_Card *c : hand->getCards()) {
        if (cardIds.isEmpty() || cardIds.contains(c->getId())) {
            cards.append(c);
            if (!cardIds.isEmpty()) {
                shown.append(c->getId());
            }
        }
    }
    if (!cards.isEmpty()) {
        owner->revealCards(hand, cards, shown, !toAll, lookerId, false, ges);
    }
}

/// True when @p trigger is an index into the permanent's own `T:` lines (the only trigger offers counted for
/// `Count$ResolvedThisTurn`), rather than a Saga/TypeCycling/Ward/immediate/granted/attack-cost/effect sentinel.
bool isPrintedTriggerOffer(int trigger)
{
    return trigger >= 0 && !rules::isSagaOffer(trigger) && !rules::isTypeCyclingOffer(trigger) &&
           !rules::isWardOffer(trigger) && trigger != rules::kImmediateTriggerOffer &&
           trigger != rules::kGrantedTriggerOffer && trigger != rules::kAttackCostOffer &&
           !rules::isEffectTriggerOffer(trigger);
}

// Only the permanent's own activated abilities and `T:` triggers are counted (resolveSpell);
// granted/effect/Saga/Ward/etc. offers stay unset so `Count$ResolvedThisTurn` stays manual instead of reading a wrong
// or colliding count.
std::optional<int> resolutionNumberOf(const EffectPlanContext &ctx)
{
    const Server_Card *source = ctx.spell && ctx.game ? ctx.spell->getOfferedTriggerSource() : nullptr;
    if (!source) {
        return std::nullopt;
    }
    const int ability = ctx.spell->getOfferedAbility();
    const int trigger = ctx.spell->getOfferedTrigger();
    int key = -1;
    if (ability >= 0) {
        if (ability != rules::kGrantedAbilityOffer) {
            key = rules::TriggerSpec::resolvedAbilityKey(ability);
        }
    } else if (isPrintedTriggerOffer(trigger)) {
        const rules::CardFace *sourceFace = ctx.library ? serverrules::faceOf(*ctx.library, source) : nullptr;
        key = rules::TriggerSpec::resolvedKey(
            sourceFace ? rules::TriggerSpec::resolvedCountIndex(sourceFace->triggers, trigger) : trigger);
    }
    if (key < 0) {
        return std::nullopt;
    }
    return source->getActivationCount(key, ctx.game->getTurnEpoch()) + 1;
}

/// The cards recorded as exiled with @p host (EXILED-WITH EffectStatic entries), as facts, for `ExiledWith$...`
/// counts. Unset when nothing is recorded: "none" and "not recorded" can't be told apart, so the count stays manual.
static std::optional<QList<rules::CardFacts>> exiledWithFacts(const EffectPlanContext &ctx, const Server_Card *host)
{
    if (!ctx.game || !host || !ctx.library) {
        return std::nullopt;
    }
    // The host's id and zone-change count: while it is on a battlefield those of the object the resolving ability came
    // from, else those of the last object it was that exiled a card.
    serverrules::ExiledWithReader reader = serverrules::exiledWithReaderOfText(ctx.game, *ctx.library, host, nullptr);
    if (host->getZone() && host->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
        reader.hostChanges = effectsupport::zoneChangesAsSource(ctx.spell, host);
    }
    reader.card = serverrules::linkedCardOfAbility(*ctx.library, ctx.spell, host);
    QList<rules::CardFacts> out;
    for (const Server_Card *card : serverrules::exiledWithCards(ctx.game, reader)) {
        out.append(
            serverrules::factsOf(*ctx.library, card, card->getZone() && card->getZone()->getPlayer() == ctx.caster));
    }
    if (out.isEmpty()) {
        return std::nullopt;
    }
    return out;
}

std::optional<QList<rules::CardFacts>>
spellTargetFacts(const rules::CardScriptLibrary &library, const Server_Card *spell, const Server_Player *caster)
{
    if (!spell || !spell->getZone() || spell->getZone()->getName() != QLatin1String(ZoneNames::STACK)) {
        return std::nullopt;
    }
    auto *spellCaster = qobject_cast<Server_Player *>(spell->getZone()->getPlayer());
    if (!spellCaster) {
        return std::nullopt;
    }
    QList<rules::CardFacts> targets;
    for (const Server_Arrow *arrow : spellCaster->getArrows()) {
        if (arrow->getStartCard() != spell) {
            continue;
        }
        if (const auto *card = qobject_cast<const Server_Card *>(arrow->getTargetItem())) {
            const bool mine = caster && card->getZone() && card->getZone()->getPlayer() == caster;
            rules::CardFacts facts = serverrules::factsOf(library, card, mine);
            // A target in a graveyard, exile or hand is not on the battlefield (`inZoneBattlefield`).
            facts.offBattlefield = !card->getZone() || card->getZone()->getName() != QLatin1String(ZoneNames::TABLE);
            targets.append(facts);
        }
    }
    return targets;
}

/// What a count can see from the caster's side, when the effect resolves. Face-down permanents carry no types.
/// @p unsure (when given) is set when an earlier link of the resolve sends a card off the battlefield that the
/// board can't place faithfully in its new zone (a copy, a merged or face-down permanent, a back face, or any card
/// while a type-changing static applies): 1, or 2 when the board can't even say where it goes. Such a card is left
/// out of every zone unless @p placeUnsure, which counts it in its new zone with everything about it unknown; an
/// amount that differs between the two boards, or can't be read off the second, stays manual.
rules::BoardView boardFor(const EffectPlanContext &ctx,
                          bool listLibrary,
                          bool listExiledWith,
                          int *unsure,
                          bool placeUnsure,
                          const Server_Player *readableHand)
{
    const rules::CardScriptLibrary &library = *ctx.library;
    const bool typesMutable = serverrules::anyTypeChangingStatic(ctx.players, library);
    const Server_Card *offeredSource =
        ctx.spell && ctx.spell->isOfferedTrigger() ? ctx.spell->getOfferedTriggerSource() : nullptr;
    const Server_Card *source = ctx.sourcePermanent ? ctx.sourcePermanent : (offeredSource ? offeredSource : ctx.spell);
    const bool sourceIsLive = ctx.sourcePermanent && ctx.sourcePermanent == source && source->getZone() &&
                              source->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
    const CardRulesState::DepartedStats *departedSource = nullptr;
    if (!sourceIsLive && offeredSource && ctx.spell && ctx.spell->isOfferedTrigger() &&
        ctx.spell->getOfferedSourceZoneChanges() >= 0 &&
        effectsupport::offeredSourceState(ctx.spell) == ObjectState::Gone) {
        // CR 608.2h: the offered ability's source is gone or a new object; its last known information answers.
        departedSource = offeredSource->departedStatsAt(ctx.spell->getOfferedSourceZoneChanges());
    }

    const Server_Card *triggerSource = effectsupport::triggerSourceFor(ctx.spell);
    // #1909: a card an earlier link of this resolve sends off the battlefield is gone by the time a later link's
    // amount is read (Roiling Terrain counts the land it just destroyed), so it is counted in the zone it goes to,
    // under its owner. A token ceases to exist off the battlefield and arrives nowhere; a card that comes straight
    // back (a destination of the battlefield) stays where it is.
    QHash<const Server_Player *, QHash<QString, QList<const Server_Card *>>> arriving;
    QSet<const Server_Card *> departed;
    QSet<const Server_Card *> blank; // placed, but nothing about it is trusted
    if (ctx.isLeaving) {
        for (Server_Player *player : ctx.players) {
            for (const Server_Card *card : serverrules::permanentsOf(player)) {
                if (!ctx.leaving(card)) {
                    continue;
                }
                const QString to = ctx.leavingDestination ? ctx.leavingDestination(card) : QString();
                if (to == QLatin1String(ZoneNames::TABLE)) {
                    continue;
                }
                departed.insert(card);
                if (card->getDestroyOnZoneChange()) {
                    continue; // a token
                }
                Server_Player *owner = cardOwner(ctx.game, card, player);
                if (!owner || to.isEmpty()) {
                    if (unsure) {
                        *unsure = 2; // it goes somewhere the board can't say
                    }
                    continue;
                }
                if (typesMutable || !card->getCopyOf().isEmpty() || card->isMerged() || card->getFaceDown() ||
                    (!card->getActiveFace().isEmpty() && card->getActiveFace() != card->getName())) {
                    // Its facts are read off the battlefield object, which is not what lands in the new zone.
                    if (unsure) {
                        *unsure = std::max(*unsure, 1);
                    }
                    if (!placeUnsure) {
                        continue;
                    }
                    blank.insert(card);
                }
                arriving[owner][to].append(card);
            }
        }
    }
    // #3109: the cards earlier Draw links of this resolve take off @p player's library, which this link finds in the
    // hand. One that is no longer in the library has been drawn for real and is found where it is.
    const auto drawnBy = [&](const Server_Player *player) {
        QList<const Server_Card *> drawn;
        for (const Server_Card *card : ctx.plannedDrawn ? ctx.plannedDrawn->value(player) : QList<Server_Card *>()) {
            if (card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::DECK)) {
                drawn.append(card);
            }
        }
        return drawn;
    };
    // The cards in @p player's zone @p zoneName once the planned moves above are made.
    const auto cardsIn = [&](const Server_Player *player, const QString &zoneName) {
        const bool hand = zoneName == QLatin1String(ZoneNames::HAND);
        const QList<const Server_Card *> drawn =
            hand || zoneName == QLatin1String(ZoneNames::DECK) ? drawnBy(player) : QList<const Server_Card *>();
        QList<const Server_Card *> cards;
        if (const Server_CardZone *zone = player->getZones().value(zoneName)) {
            for (const Server_Card *card : zone->getCards()) {
                if (!departed.contains(card) && !drawn.contains(card)) {
                    cards.append(card);
                }
            }
        }
        if (hand) {
            cards += drawn;
            if (ctx.plannedDiscarded) {
                cards.removeIf([&](const Server_Card *card) { return ctx.plannedDiscarded->contains(card); });
            }
        }
        cards += arriving.value(player).value(zoneName);
        return cards;
    };
    const auto sizeIn = [&](const Server_Player *player, const QString &zoneName) {
        return static_cast<int>(cardsIn(player, zoneName).size());
    };
    // The facts of a card listed in @p player's zone @p zoneName: an arriving card was read on the battlefield, so it
    // gets the new zone, and its battlefield-only power is not trusted. Where a card arrives the zone's order is not
    // modelled, so which card is on top or bottom is unknown.
    const auto placeFacts = [&](rules::CardFacts &facts, const Server_Card *card, const Server_Player *player,
                                const QString &zoneName) {
        applyEffectTargetFacts(facts, ctx, card);
        const QList<const Server_Card *> incoming = arriving.value(player).value(zoneName);
        if (incoming.isEmpty()) {
            return;
        }
        facts.topOfZoneKnown = false;
        facts.isTopOfZone = false;
        facts.topCreatureKnown = false;
        facts.isTopCreatureOfZone = false;
        facts.bottomOfZoneKnown = false;
        facts.isBottomOfZone = false;
        if (incoming.contains(card)) {
            facts.zoneName = zoneName;
            facts.powerKnown = false;
            facts.counters.clear(); // counters don't follow a card off the battlefield (CR 122.2)
            facts.countersKnown = true;
            if (blank.contains(card)) {
                // A copy, a back face, ...: what it is in its new zone is not what the battlefield shows, so any
                // selector that looks at it can't tell.
                facts.typesKnown = false;
                facts.cmcKnown = false;
                facts.basePowerKnown = false;
                facts.keywordsKnown = false;
                facts.colorsKnown = false;
                facts.nameKnown = false;
                facts.nameless = false; // a face-down card has its name again off the battlefield
                facts.nameBothHalves = false;
                facts.manaCostKnown = false;
            }
        }
    };
    rules::BoardView board;
    if (ctx.game && ctx.caster) {
        board.yourTurn = ctx.game->turn().getActivePlayer() == ctx.caster->getPlayerId();
        board.commanderCasts = serverrules::commanderCastCount(ctx.caster);
        if (ctx.spell && ctx.spell->isOfferedTrigger()) {
            // CR 903.8: the cast commander's own tax counter, not the sum over a partner pair.
            const Server_Card *cast = ctx.spell->getOfferedEvent().spellPtr();
            if (cast && ctx.caster->ownsCommander(cast)) {
                if (const Server_Counter *tax =
                        ctx.caster->getCounters().value(ctx.caster->getCommanderTaxCounterId(cast), nullptr)) {
                    board.triggeredCommanderCasts = tax->getCount() / Server_Player::COMMANDER_TAX_PER_CAST;
                }
            }
        }
        if (ctx.game->getAutomateCardEffects()) {
            board.turnHistory = serverrules::turnHistoryFor(ctx.game);
            board.viewerId = ctx.caster->getPlayerId();
            for (const Server_Player *player : ctx.players) {
                if (player != ctx.caster) {
                    board.opponentIds.append(player->getPlayerId());
                }
            }
        }
    }
    // C1-5: the highest life total among players still in the game, and how many share it.
    {
        int highest = 0;
        int tied = 0;
        for (const Server_Player *player : ctx.players) {
            if (!player || player->getConceded()) {
                continue;
            }
            if (tied == 0 || player->getLifeTotal() > highest) {
                highest = player->getLifeTotal();
                tied = 1;
            } else if (player->getLifeTotal() == highest) {
                ++tied;
            }
        }
        if (tied > 0) {
            board.highestLife = highest;
            board.tiedForHighestLife = tied;
        }
    }
    // Tokens earlier links of this resolve will make count as permanents for a later amount (Token, then a pump
    // counted from the board).
    if (ctx.plannedTokenFacts) {
        for (rules::CardFacts facts : *ctx.plannedTokenFacts) {
            facts.typesMutable = typesMutable;
            board.battlefield.append(facts);
            board.battlefieldControllers.append(facts.controllerId);
        }
    }
    // E1 (#1694): `ControlledBy TargetedController` with one targeted player counts that player's permanents. Only
    // this selector reads the player; Defined$ TargetedController names a targeted card's controller alone (#2449).
    const Server_Player *controlledByTargeted = ctx.targetedController;
    // `Count$ValidExile Card.ExiledWithSource`: looked up once, when there is an exiled card to judge.
    std::optional<bool> exiledWithSourceKnown;
    QSet<const Server_Card *> exiledWithSource;
    if (!controlledByTargeted && ctx.targetPlayer && !ctx.targetCard && ctx.targets.size() == 1) {
        controlledByTargeted = ctx.targetPlayer;
    }
    for (const Server_Player *player : ctx.players) {
        const bool mine = player == ctx.caster;
        if (!mine) {
            board.allOpponentIds.append(player->getPlayerId()); // "the most one opponent controls"
        }
        for (const Server_Card *card : cardsIn(player, ZoneNames::TABLE)) {
            if (ctx.excludeFromBoard.contains(card)) {
                continue;
            }
            rules::CardFacts facts =
                serverrules::factsOf(library, card, mine, card == source, source && source->getParentCard() == card);
            if (ctx.resolveCardOwners && ctx.caster) {
                // The owner is recorded on the card (a control change moves it, the owner stays).
                if (const int ownerId = card->getOwnerPlayerId(); ownerId >= 0) {
                    facts.ownerKnown = true;
                    facts.ownerId = ownerId;
                    facts.youOwn = ownerId == ctx.caster->getPlayerId();
                }
            }
            facts.typesMutable = typesMutable;
            applySpellChosenType(facts, ctx.remembered);
            // #1909: `Creature.ChosenCard` (Spry and Mighty): a ChooseCard link of this resolve keeps its picks
            // on the plan until the resolve runs, so they are read from there, not from the source.
            if (ctx.remembered && ctx.remembered->chosenProduced) {
                facts.chosenCardKnown = true;
                facts.isChosenCard = ctx.remembered->chosen.contains(const_cast<Server_Card *>(card));
            }
            facts.targetPlayerKnown = ctx.targetPlayer != nullptr;
            facts.controlledByTarget = ctx.targetPlayer == player;
            if (ctx.targetedPlayersUnion) {
                facts.controlledByTarget =
                    std::any_of(ctx.targets.begin(), ctx.targets.end(),
                                [player](const EffectTarget &each) { return each.player == player; });
            }
            // #2452: the targeted player's id, for the relations that name a player (`attacking TargetedPlayer`, the
            // rewrite of a RepeatEach count's `attacking RememberedPlayer`), as the zone and play handlers fill it.
            facts.ownedBy.targeted = ctx.targetPlayer ? ctx.targetPlayer->getPlayerId() : -1;
            facts.targetedControllerKnown = controlledByTargeted != nullptr;
            facts.controlledByTargetedController = controlledByTargeted == player;
            facts.chosenPlayerKnown = ctx.chosenPlayer != nullptr;
            facts.controlledByChosenPlayer = ctx.chosenPlayer == player;
            facts.parentTargetKnown = ctx.parentTargetController != nullptr;
            facts.controlledByParentTarget = ctx.parentTargetController == player;
            // J5a: selectors relative to the effect's target. A target player wins for `TargetedOrController`;
            // otherwise the targeted card's controller. Card ownership is not tracked on the battlefield, so
            // `TargetedPlayerOwn` stays unknown there.
            applyEffectTargetFacts(facts, ctx, card);
            facts.targetedOrControllerKnown = ctx.targetPlayer != nullptr || ctx.targetController != nullptr;
            facts.controlledByTargetedOrController =
                (ctx.targetPlayer ? ctx.targetPlayer : ctx.targetController) == player;
            // A RepeatEach pass frames its player as the remembered one, so a selector's RememberedPlayerCtrl /
            // RememberedPlayerOwn reads that player's cards.
            applyRememberedFacts(facts, ctx.remembered, card, player);
            applyTriggeredTargetFacts(facts, ctx.spell, player->getPlayerId());
            applyPlayerRefFacts(facts, ctx, controlledByTargeted);
            if (ctx.game) {
                serverrules::fillCombatRelations(
                    facts, card, source,
                    ctx.spell && ctx.spell->isOfferedTrigger() ? ctx.spell->getOfferedEvent().attackerPtr() : nullptr,
                    ctx.game->getCombat(), nullptr,
                    ctx.remembered && ctx.remembered->produced ? &ctx.remembered->cards : nullptr);
                applyRememberedDefenderFacts(facts, ctx.remembered, ctx.game->getCombat(), player->getPlayerId());
            }
            board.battlefield.append(facts);
            board.battlefieldControllers.append(player->getPlayerId());
        }
        if (player->getZones().value(ZoneNames::GRAVE)) {
            const QList<const Server_Card *> grave = cardsIn(player, ZoneNames::GRAVE);
            for (const Server_Card *card : grave) {
                // The card whose trigger this is, when it just died, is the source of its own graveyard count (CR
                // 400.7).
                // t8-933: the source rides along so `CanEnchantEquippedBy` reads the source's host.
                rules::CardFacts facts =
                    serverrules::factsOf(library, card, mine, card == triggerSource, false, source);
                placeFacts(facts, card, player, ZoneNames::GRAVE);
                facts.ownerKnown = true; // a graveyard belongs to its owner
                facts.youOwn = mine;
                applyRememberedFacts(facts, ctx.remembered, card, player);
                applyTriggeredTargetFacts(facts, ctx.spell, player->getPlayerId()); // `OwnedBy Spawner>...`
                applyPlayerRefFacts(facts, ctx, controlledByTargeted);
                (mine ? board.yourGraveyard : board.oppGraveyards).append(facts);
            }
            board.highestGraveyard = std::max(board.highestGraveyard.value_or(0), static_cast<int>(grave.size()));
        }
        if (player->getZones().value(ZoneNames::EXILE)) {
            for (const Server_Card *card : cardsIn(player, ZoneNames::EXILE)) {
                if (!exiledWithSourceKnown) {
                    exiledWithSourceKnown = ctx.library && ctx.game &&
                                            effecthandlers::exiledWithSourceCards(ctx, exiledWithSource).isEmpty();
                }
                rules::CardFacts facts = serverrules::factsOf(library, card, mine);
                placeFacts(facts, card, player, ZoneNames::EXILE);
                facts.exiledWithSourceKnown = *exiledWithSourceKnown;
                facts.exiledWithSource = exiledWithSource.contains(card);
                facts.ownerKnown = true; // an exiled card is listed under its owner
                facts.youOwn = mine;
                applyRememberedFacts(facts, ctx.remembered, card, player);
                applyTriggeredTargetFacts(facts, ctx.spell, player->getPlayerId());
                applyPlayerRefFacts(facts, ctx, controlledByTargeted);
                (mine ? board.yourExile : board.oppExiles).append(facts);
            }
            board.exileKnown = true;
        }
        // `Count$ValidCommand`: the command zone is public, so every player's commanders are listed as facts.
        for (const Server_Card *card : cardsIn(player, ZoneNames::COMMAND)) {
            rules::CardFacts facts = serverrules::factsOf(library, card, mine);
            placeFacts(facts, card, player, ZoneNames::COMMAND);
            facts.ownerKnown = true;
            facts.youOwn = mine;
            board.commandZone.append(facts);
        }
        board.commandKnown = true; // every command zone was listed above, so an empty count is a real 0
        // `Count$ValidStack`: every stack object, the resolving spell included. Cast-from facts come from the card's
        // cast record, so a selector that needs them stays Unknown when the server never saw it cast.
        if (const Server_CardZone *stackZone = player->getZones().value(ZoneNames::STACK)) {
            for (const Server_Card *card : stackZone->getCards()) {
                rules::CardFacts facts = serverrules::factsOf(library, card, mine, card == source, false, source);
                board.stackCards.append(facts);
            }
        }
        // Only the size of a hand is public, never its cards.
        const QList<const Server_Card *> handCards = cardsIn(player, ZoneNames::HAND);
        const int handSize = handCards.size();
        if (mine) {
            board.yourHandSize = handSize;
            QList<rules::CardFacts>
                handFacts; // CHANGEZONE-NUM: the caster sees their own hand, so amounts may look inside it
            // `IsRemembered` over your own hand is exact only when the whole remembered set is here: otherwise a
            // remembered card elsewhere could make a No a guess.
            bool rememberedHere = true;
            if (ctx.remembered) {
                for (const Server_Card *card : ctx.remembered->cards) {
                    rememberedHere = rememberedHere && handCards.contains(card);
                }
            }
            for (const Server_Card *card : handCards) {
                rules::CardFacts facts = serverrules::factsOf(library, card, true);
                placeFacts(facts, card, player, ZoneNames::HAND);
                facts.ownerKnown = true;
                facts.youOwn = true;
                if (rememberedHere) {
                    applyRememberedFacts(facts, ctx.remembered, card, player);
                }
                applyTriggeredTargetFacts(facts, ctx.spell, player->getPlayerId());
                applyPlayerRefFacts(facts, ctx, controlledByTargeted);
                handFacts.append(facts);
            }
            board.yourHand = handFacts;
            // `Count$ValidSideboard`: the caster's own cards outside the game. Only the count leaves the server.
            QList<rules::CardFacts> sideboardFacts;
            for (const Server_Card *card : cardsIn(player, ZoneNames::SIDEBOARD)) {
                rules::CardFacts facts = serverrules::factsOf(library, card, true);
                facts.ownerKnown = true;
                facts.youOwn = true;
                sideboardFacts.append(facts);
            }
            board.yourSideboard = sideboardFacts;
            if (listLibrary) {
                // CHANGEZONE-NUM: only the caster's own library, and only for an amount that looks inside it.
                QList<rules::CardFacts> libraryFacts;
                for (const Server_Card *card : cardsIn(player, ZoneNames::DECK)) {
                    rules::CardFacts facts = serverrules::factsOf(library, card, true);
                    placeFacts(facts, card, player, ZoneNames::DECK);
                    facts.ownerKnown = true;
                    facts.youOwn = true;
                    libraryFacts.append(facts);
                }
                board.yourLibrary = libraryFacts;
            }
        } else {
            board.oppHandSizes.append(handSize);
        }
        // A hand an earlier link of this resolve revealed may be counted card by card, but only for the player a
        // `TargetedPlayer` selector names and only while it still holds exactly the cards that were shown. A hand
        // the link itself reads (@p readableHand: a Discard picks from it) is listed as it is.
        bool listTargetHand = false;
        if (ctx.remembered) {
            const auto revealed = ctx.remembered->revealedHands.constFind(player);
            const Server_Player *countedTarget = ctx.targetPlayer;
            for (const EffectTarget &target : ctx.parentTargets) {
                if (!countedTarget && target.player) {
                    countedTarget = target.player;
                }
            }
            if (revealed != ctx.remembered->revealedHands.cend() && countedTarget == player) {
                // The hand as it is now: the cards an earlier Draw link adds to it are listed too.
                const Server_CardZone *handZone = player->getZones().value(ZoneNames::HAND);
                const QList<Server_Card *> shown = handZone ? handZone->getCards() : QList<Server_Card *>();
                bool same = revealed->size() == shown.size();
                for (const Server_Card *card : shown) {
                    same = same && revealed->contains(card);
                }
                listTargetHand = same;
            }
        }
        if (readableHand == player) {
            listTargetHand = true;
        }
        if (listTargetHand) {
            QList<rules::CardFacts> targetFacts;
            // PARENT-TARGET: the player the parent link's target belongs to (a card's controller, or the
            // targeted player itself).
            const Server_Player *parentTargetPlayer = ctx.parentTargetController;
            for (const EffectTarget &each : ctx.parentTargets) {
                if (parentTargetPlayer) {
                    break;
                }
                parentTargetPlayer = each.card ? each.controller : each.player;
            }
            for (const Server_Card *card : handCards) { // PROMPT-AFTER: with the cards an earlier Draw link adds
                rules::CardFacts facts = serverrules::factsOf(library, card, mine);
                placeFacts(facts, card, player, ZoneNames::HAND);
                facts.ownerKnown = true;
                facts.ownerId = card->getOwnerPlayerId() >= 0 ? card->getOwnerPlayerId() : player->getPlayerId();
                facts.youOwn = mine;
                facts.ownedBy.targeted = ctx.targetPlayer ? ctx.targetPlayer->getPlayerId() : -1;
                facts.targetPlayerKnown = ctx.targetPlayer != nullptr;
                facts.controlledByTarget = ctx.targetPlayer == player;
                facts.targetedControllerKnown = ctx.targetedController != nullptr;
                facts.controlledByTargetedController = ctx.targetedController == player;
                // PARENT-TARGET: `Card.ControlledBy ParentTargetedController` names the parent link's target.
                facts.parentTargetKnown = parentTargetPlayer != nullptr;
                facts.controlledByParentTarget = parentTargetPlayer == player;
                targetFacts.append(facts);
            }
            board.targetHand = targetFacts;
        }
    }
    serverrules::fillPlayerNumbers(board, ctx.players, ctx.caster);
    if (ctx.plannedPlayerCounters) {
        // t8-796b: counters an earlier link of this resolve plans to give a player read as already held.
        for (rules::PlayerStats &stats : board.playerStats) {
            for (const Server_Player *player : ctx.players) {
                if (player->getPlayerId() != stats.id) {
                    continue;
                }
                for (const char *kind : {"poison", "energy", "experience", "ticket", "radiation"}) {
                    if (const int planned = ctx.plannedPlayerCounters(player, QLatin1String(kind))) {
                        stats.counters[QLatin1String(kind)] =
                            qMax(0, stats.counters.value(QLatin1String(kind)) + planned);
                    }
                }
            }
        }
    }
    for (rules::PlayerStats &stats : board.playerStats) {
        for (const Server_Player *player : ctx.players) {
            if (player->getPlayerId() == stats.id) {
                stats.hand = sizeIn(player, ZoneNames::HAND);
                stats.graveyard = sizeIn(player, ZoneNames::GRAVE);
                stats.library = sizeIn(player, ZoneNames::DECK);
            }
        }
    }
    if (ctx.chosenPlayer) {
        board.chosenPlayerId = ctx.chosenPlayer->getPlayerId();
    }
    if (ctx.plannedAscend) {
        board.youHaveCitysBlessing = true;
    }
    if (source && source->getZone() && source->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
        board.sourceKey = qMakePair(source->getSerial(), source->getZoneChanges());
    }
    if (source) {
        board.sourceIdentity = source->getSerial(); // Q1b: `CastSaSource` in cast-history counts
    }
    if (source) {
        const rules::CardFacts own = serverrules::factsOf(library, source, true, true);
        board.sourceCard = own; // `Count$CardNumColors`, `Count$CardManaCost`, `Count$ChromaSource.*`
        if (own.powerKnown) {
            board.sourcePower = own.power;
            board.sourceToughness = own.toughness;
        }
        if (own.countersKnown) {
            board.sourceCounters = own.counters;
            if (ctx.plannedSourceCounters && ctx.sourcePermanent == source) {
                const QMap<QString, int> planned = ctx.plannedSourceCounters();
                for (auto it = planned.cbegin(); it != planned.cend(); ++it) {
                    (*board.sourceCounters)[it.key().toUpper()] += it.value();
                }
            }
        }
        // +1/+1 and -1/-1 counters an earlier link of the chain plans for the source move its power and toughness,
        // whether or not every counter on the source is named.
        if (ctx.plannedPowerDelta && ctx.sourcePermanent == source) {
            const int delta = ctx.plannedPowerDelta(source);
            if (board.sourcePower) {
                *board.sourcePower += delta;
            }
            if (board.sourceToughness) {
                *board.sourceToughness += delta;
            }
        }
    }
    if (departedSource) {
        // CR 608.2h: a source that left the battlefield is read as it last was there, not as the card in its new
        // zone (cards leave their counters and printed P/T behind).
        if (departedSource->powerKnown) {
            board.sourcePower = departedSource->power;
            board.sourceToughness = departedSource->toughness;
        }
        if (departedSource->countersKnown) {
            board.sourceCounters = departedSource->counters;
        }
    }
    if (source && ctx.spell && ctx.sourcePermanent == source && ctx.spell->getPaidSacrificed() &&
        !(source->getZone() && source->getZone()->getName() == QLatin1String(ZoneNames::TABLE))) {
        // CR 113.7a / 608.2h: a source its own cost sacrificed (`Sac<1/CARDNAME>`) has left the battlefield and lost
        // its counters, so its last known information (recorded when the cost was paid) answers `Count$CardCounters`.
        const QList<RememberedObject> &objects = ctx.spell->getPaidSacrificedObjects();
        const QList<rules::CardFacts> &facts = *ctx.spell->getPaidSacrificed();
        for (int i = 0; i < objects.size() && i < facts.size(); ++i) {
            if (serverrules::isRememberedCard(objects.at(i), source) && facts.at(i).countersKnown) {
                board.sourceCounters = facts.at(i).counters;
                break;
            }
        }
    }
    if (!departedSource && ctx.spell && ctx.spell->isOfferedTrigger() && ctx.spell->getOfferedEvent().cardIsSource) {
        // CR 603.10a / 608.2h: a source that left the battlefield is read as it was there (`Count$CardPower` in a
        // dies trigger), not as the card now in the graveyard or exile.
        if (const auto &lki = ctx.spell->getOfferedEvent().cardLki) {
            if (lki->powerKnown) {
                board.sourcePower = lki->power;
                board.sourceToughness = lki->toughness;
            }
            if (lki->countersKnown) {
                board.sourceCounters = lki->counters;
            }
        }
    }
    // What was paid to cast the spell an offered trigger belongs to: the permanent it became, or the cast spell still
    // on the stack when this is the spell's own cast trigger (offered with no source permanent). Another trigger that
    // waits for a cast (a delayed trigger) has no source permanent once its source left and came back; the event's
    // spell is not its source, so it stays unknown. A manual cast records nothing.
    const Server_Card *castRecord = nullptr;
    if (ctx.spell && ctx.spell->isOfferedTrigger() && !ctx.spell->isOfferedAbility()) {
        if (ctx.sourcePermanent) {
            castRecord = ctx.sourcePermanent;
        } else if (ctx.library) {
            const serverrules::FaceChoice choice = serverrules::chooseFace(*ctx.library, ctx.spell);
            const rules::CardFace *face = choice ? &choice.script->faces[choice.face] : nullptr;
            const int offered = ctx.spell->getOfferedTrigger();
            if (face && offered >= 0 && offered < face->triggers.size() &&
                rules::cachedTriggerSpec(*face, face->triggers[offered]).event ==
                    rules::TriggerSpec::Event::SpellCast &&
                rules::EffectSupportBoardEvalLinkSpec(face->triggers[offered]).validCard().trimmed() ==
                    QLatin1String("Card.Self")) {
                castRecord = ctx.spell->getOfferedEventSpell();
            }
        }
    }
    if (ctx.spell && ctx.spell->getXPaid() >= 0) {
        board.xPaid = ctx.spell->getXPaid(); // the server charged it; a manual cast leaves X unknown
    } else if (castRecord && castRecord->getXPaid() >= 0) {
        board.xPaid = castRecord->getXPaid();
    }
    if (ctx.spell && ctx.spell->getConvoked() >= 0) {
        board.convoked = ctx.spell->getConvoked(); // recorded by CostPayer; a manual cast leaves it unknown
    } else if (castRecord && castRecord->getConvoked() >= 0) {
        board.convoked = castRecord->getConvoked();
    }
    if (ctx.spell && ctx.spell->getCostCountersRemoved() >= 0) {
        board.costCountersRemoved = ctx.spell->getCostCountersRemoved(); // the server paid `SubCounter<All/TYPE>`
    }
    if (ctx.spell && ctx.spell->getAltCostPaid() >= 0) {
        board.altCostPaid = ctx.spell->getAltCostPaid() > 0; // CS3: recorded by CostPayer; manual leaves it unknown
    }
    if (ctx.spell && !ctx.spell->getManaSpent().isEmpty()) {
        board.manaSpent = ctx.spell->getManaSpent(); // recorded by CostPayer; a manual cast leaves it unknown
    } else if (castRecord && !castRecord->getManaSpent().isEmpty()) {
        board.manaSpent = castRecord->getManaSpent();
    } else if (ctx.spell && !ctx.spell->isOfferedTrigger() && !ctx.spell->isOfferedAbility() && ctx.spell->getZone() &&
               ctx.spell->getZone()->getName() == QLatin1String(ZoneNames::TABLE) &&
               ctx.spell->getEnteredCastFrom().isEmpty()) {
        board.manaSpent = QList<int>(rules::ManaPool::TypeCount, 0); // a permanent that was not cast: no mana was spent
    }
    if (ctx.spell && ctx.library && board.manaSpent && board.xPaid && !ctx.spell->getManaSpent().isEmpty() &&
        ctx.spell->getSpendMatchesPrintedCost() && ctx.spell->getAltCostPaid() == 0 &&
        ctx.spell->getTimesKicked() <= 0 && !ctx.spell->isOfferedAbility() && !ctx.spell->isOfferedTrigger()) {
        // Count$xColorPaid: the part of X each type of mana paid. Only settled when the server saw the spend match the
        // printed cost exactly (no conversion, tax, modifier, convoke, kicker or alternative cost) and the generic part
        // cannot absorb it.
        const rules::CardFace *face = serverrules::printedFaceOf(*ctx.library, ctx.spell);
        if (face) {
            const QList<int> split = rules::ManaCost::parse(face->manaCost).xColorSplit(*board.manaSpent, *board.xPaid);
            if (!split.isEmpty()) {
                board.xColorPaid = split;
            }
        }
    }
    if (ctx.spell && ctx.spell->getSpentFrom().known) {
        board.spentFrom = ctx.spell->getSpentFrom(); // CS8 ledger: read at resolve and on enter
    } else if (castRecord && castRecord->getSpentFrom().known) {
        board.spentFrom = castRecord->getSpentFrom();
    } else if (board.manaSpent && ctx.spell && !ctx.spell->isOfferedTrigger() && !ctx.spell->isOfferedAbility() &&
               ctx.spell->getManaSpent().isEmpty()) {
        rules::SpentProvenance none; // a permanent that was not cast: nothing was spent from any source
        none.known = true;
        board.spentFrom = none;
    }
    if (ctx.spell && ctx.spell->getTimesKicked() >= 0) {
        board.timesKicked = ctx.spell->getTimesKicked(); // recorded by CostPayer; a manual cast leaves it unknown
    } else if (castRecord && castRecord->getTimesKicked() >= 0) {
        board.timesKicked = castRecord->getTimesKicked();
    }
    if (ctx.spell && ctx.spell->getTimesCostRepeated() >= 0) {
        board.timesCostRepeated = ctx.spell->getTimesCostRepeated();
    } else if (castRecord && castRecord->getTimesCostRepeated() >= 0) {
        board.timesCostRepeated = castRecord->getTimesCostRepeated(); // Squad: kept on the permanent
    }
    if (ctx.sourcePermanent) {
        // U-MECH-MUTATE: Count$TimesMutated is the cards merged into the source permanent (CR 702.140).
        board.timesMutated = int(ctx.sourcePermanent->getMergedCards().size());
    }
    if (ctx.spell && ctx.spell->getOptionalCostPaid() >= 0) {
        board.optionalCostPaid = ctx.spell->getOptionalCostPaid() > 0; // the caster's answer as it resolves
    }
    if (ctx.spell && ctx.spell->getBargained() >= 0) {
        board.bargained = ctx.spell->getBargained() > 0; // paid, or the caster's answer as it resolves
    } else if (optionalCostPlanned(library, ctx.spell, QLatin1String("Bargain"))) {
        board.bargained = true;
    }
    if (ctx.spell && ctx.spell->getZone() && ctx.spell->getZone()->getName() == QLatin1String(ZoneNames::STACK) &&
        !ctx.spell->isOfferedTrigger() && !ctx.spell->isOfferedAbility()) {
        // KW-FORETELL: kept on the spell while it is cast, so on the stack it says whether it was cast after being
        // foretold (CR 702.143a); a card that was never foretold has -1.
        board.foretold = ctx.spell->getForetoldEpoch() >= 0;
    }
    if (ctx.spell && ctx.spell->getZone()) {
        // KW-ETBCOUNTER: where the spell was cast from (on the stack) or the permanent it became was (on the
        // battlefield).
        const QString &zoneName = ctx.spell->getZone()->getName();
        if (zoneName == QLatin1String(ZoneNames::STACK) && !ctx.spell->getCastFromZone().isEmpty()) {
            board.castFromHand = ctx.spell->getCastFromZone() == QLatin1String(ZoneNames::HAND);
            board.castFromGraveyard = ctx.spell->getCastFromZone() == QLatin1String(ZoneNames::GRAVE);
            board.castFromExile = ctx.spell->getCastFromZone() == QLatin1String(ZoneNames::EXILE);
            board.castFromLibrary = ctx.spell->getCastFromZone() == QLatin1String(ZoneNames::DECK);
            if (ctx.spell->getCastInOwnMainPhase() >= 0) {
                board.castInOwnMainPhase = ctx.spell->getCastInOwnMainPhase() > 0;
            }
        } else if (zoneName == QLatin1String(ZoneNames::TABLE)) {
            board.castFromHand = ctx.spell->getEnteredCastFrom() == QLatin1String(ZoneNames::HAND);
            board.castFromGraveyard = ctx.spell->getEnteredCastFrom() == QLatin1String(ZoneNames::GRAVE);
            board.castFromExile = ctx.spell->getEnteredCastFrom() == QLatin1String(ZoneNames::EXILE);
            board.castFromLibrary = ctx.spell->getEnteredCastFrom() == QLatin1String(ZoneNames::DECK);
        }
    }
    if (ctx.spell && ctx.spell->getGiftPromisedTo() != -2) {
        board.giftPromised =
            ctx.spell->getGiftPromisedTo() >= 0; // recorded by CostPayer; a manual cast leaves it unknown
    }
    if (ctx.spell && ctx.spell->getZone() && ctx.spell->getZone()->getName() == QLatin1String(ZoneNames::STACK)) {
        // Count$Madness: the state lasts while the card is on the stack, so an off-stack permanent stays unknown
        // instead of reading a wrong "no".
        board.madnessCast = ctx.spell->getMadness() == Server_Card::MadnessCast;
    }
    if (ctx.spell) {
        // COST-PAID-LKI: what the ability's cost sacrificed, discarded or exiled from a graveyard, recorded by
        // CostPayer; unset for a manual payment.
        board.paidSacrificed = ctx.spell->getPaidSacrificed();
        board.paidDiscarded = ctx.spell->getPaidDiscarded();
        board.paidExiled = ctx.spell->getPaidExiled();
        board.paidTapped = ctx.spell->getPaidTapped();
        if (!board.paidSacrificed && ctx.remembered && !ctx.remembered->paymentSacrificed.isEmpty()) {
            // A trigger's own `Cost$ Sac<...>` is paid by an unless payment link of this resolve, whose sacrificed
            // cards are recorded on the resolve memory rather than on the CostPayer's token.
            board.paidSacrificed = ctx.remembered->paymentSacrificed;
        }
        if (board.paidTapped && ctx.library) {
            // CR 608.2h: a creature the cost tapped is still the same object on the battlefield, so its power now
            // counts; one that has left is read as it was when tapped.
            const QList<RememberedObject> &objects = ctx.spell->getPaidTappedObjects();
            for (int i = 0; i < objects.size() && i < board.paidTapped->size(); ++i) {
                const Server_Card *live = serverrules::sameObject(ctx.game, objects.at(i));
                if (live && live->getZone() && live->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
                    const auto *owner = live->getZone()->getPlayer();
                    (*board.paidTapped)[i] = serverrules::factsOf(*ctx.library, live, owner == ctx.caster);
                }
            }
        }
    }
    // The cards imprinted on the source (`Count$ImprintedSize`, `Imprinted$CardManaCost`), read as facts. An ability
    // token carries no imprint of its own: read its source permanent. While this resolve has imprinted (a look's
    // `Imprint` or the tokens its `ImprintTokens$` link made) those cards alone; a later resolve reads the source
    // permanent's full set.
    const Server_Card *imprintSource = ctx.sourcePermanent                             ? ctx.sourcePermanent
                                       : (ctx.spell && !ctx.spell->isOfferedTrigger()) ? ctx.spell
                                                                                       : nullptr;
    const std::optional<QList<Server_Card *>> imprintedCards =
        definedresolver::imprintedSet(ctx, const_cast<Server_Card *>(imprintSource));
    if (imprintSource || (imprintedCards && !imprintedCards->isEmpty())) {
        QList<rules::CardFacts> factsList;
        for (const Server_Card *card : imprintedCards.value_or(QList<Server_Card *>())) {
            rules::CardFacts facts =
                imprintSource ? serverrules::factsOf(library, card, false, false, false, imprintSource)
                              : serverrules::factsOf(library, card,
                                                     card->getZone() && card->getZone()->getPlayer() == ctx.caster);
            facts.ownerKnown = true;
            facts.youOwn = ctx.caster && card->getZone() && card->getZone()->getPlayer() == ctx.caster;
            // A card read while it sits on the stack (a cast `ImprintPlayed$`) has no owner zone: read the owner the
            // card carries, so `OwnedBy` over it is known.
            if (facts.ownerId < 0) {
                if (const Server_Player *owner = cardOwner(
                        ctx.game, card,
                        qobject_cast<Server_Player *>(card->getZone() ? card->getZone()->getPlayer() : nullptr))) {
                    facts.ownerId = owner->getPlayerId();
                }
            }
            if (ctx.remembered) {
                applyRememberedRef(facts, library, ctx.remembered);
            }
            factsList.append(facts);
        }
        board.imprinted = factsList;
    }
    if (source && imprintSource) {
        // Count$Devoured: what the permanent devoured as it entered; unset (a refused or manual devour) stays
        // manual.
        board.devoured = imprintSource->getDevoured();
    }
    if (source) {
        // ExiledWith$: the cards the source's ability exiled with it, from the EXILED-WITH records. Only gathered for
        // an expression that reads them, since it scans every effect static.
        if (listExiledWith) {
            const Server_Card *exileSource =
                ctx.sourcePermanent                                                               ? ctx.sourcePermanent
                : (ctx.spell && !ctx.spell->isOfferedTrigger() && !ctx.spell->isOfferedAbility()) ? ctx.spell
                                                                                                  : nullptr;
            if (exileSource) {
                board.exiledWith = exiledWithFacts(ctx, exileSource);
            }
        }
    }
    if (ctx.caster) {
        // Count$DistinctUnlockedDoors: the different names among the unlocked doors of the Rooms you control.
        if (ctx.caster && ctx.caster->getZones().value(ZoneNames::TABLE)) {
            QSet<QString> doorNames;
            // Any type-changing effect (Song of the Dryads, Oko, Blood Moon) may have made a permanent a Room or
            // stripped it, so the types are not trusted then: leave the count unset and the player resolves it.
            bool doorsKnown = !typesMutable;
            for (const Server_Card *room : serverrules::permanentsOf(ctx.caster)) {
                if (!doorsKnown) {
                    break;
                }
                // Phased-out (CR 702.26b) and face-down (CR 708.2) permanents are not Rooms you control with doors.
                if (room->getPhasedOut() || room->getFaceDown()) {
                    continue;
                }
                const rules::CardFacts roomFacts =
                    serverrules::factsOf(library, room, true, false, false, nullptr, false);
                if (!roomFacts.typesKnown) {
                    doorsKnown = false;
                    break;
                }
                if (!roomFacts.types.contains(QStringLiteral("Room"))) {
                    continue;
                }
                // A Room copy or token never has its unlocked doors recorded (noteDoorUnlocked skips them), so its
                // door names are unknown rather than none.
                if (!room->getCopyOf().isEmpty() || !room->getTokenScript().isEmpty()) {
                    doorsKnown = false;
                    break;
                }
                for (const QString &door : room->getUnlockedDoors()) {
                    doorNames.insert(door);
                }
            }
            if (doorsKnown) {
                board.distinctUnlockedDoors = static_cast<int>(doorNames.size());
            }
        }
        // ManaPool: the caster's pool now, one count per type in WUBRGC order.
        const rules::ManaPool pool = CostPayer::poolOf(ctx.caster);
        board.manaPool = QList<int>{pool.w, pool.u, pool.b, pool.r, pool.g, pool.c};
    }
    if (ctx.spell && ctx.spell->getZone() && ctx.spell->getZone()->getName() == QLatin1String(ZoneNames::STACK) &&
        !ctx.spell->getCastFromZone().isEmpty()) {
        // Teamwork: the answer recorded as the spell was cast; a spell without the keyword was not cast that way. A
        // manual cast of one with it leaves no record and stays unknown.
        const rules::CardFace *teamworkFace = serverrules::faceOf(library, ctx.spell);
        board.teamwork =
            ctx.spell->getTeamwork() < 0 && optionalCostPlanned(library, ctx.spell, QLatin1String("Teamwork"))
                ? std::optional<bool>(true)
                : rules::teamworkPaid(teamworkFace ? teamworkFace->keywords : QStringList(), ctx.spell->getTeamwork());
    }
    if (ctx.spell && ctx.spell->getOfferedEventCmc() >= 0) {
        board.triggerRememberedCmc = ctx.spell->getOfferedEventCmc();
    }
    if (ctx.spell && ctx.spell->isOfferedTrigger() && ctx.spell->getOfferedTrigger() == rules::kImmediateTriggerOffer &&
        ctx.spell->isRememberedKnown()) {
        // TriggerRemembered$CardPower / CardToughness / Amount: the cards the reflexive trigger carried (fixed when it
        // was put on the stack), apart from whatever its own chain remembers later.
        QList<rules::CardFacts> carried;
        // A carried card that has since left its zone is a new object and no last-known facts are kept for it: leave
        // the list unset so the count stays manual instead of reading the lost card as zero.
        const QList<Server_Card *> carriedCards = ctx.spell->getRememberedCards();
        const bool carriedLost = carriedCards.size() != ctx.spell->getRememberedRecordCount();
        for (const Server_Card *card : carriedCards) {
            if (!card) {
                continue;
            }
            const bool mine = card->getZone() && card->getZone()->getPlayer() == ctx.caster;
            rules::CardFacts facts = serverrules::factsOf(library, card, mine);
            carried.append(facts);
        }
        if (!carriedLost && !carried.isEmpty()) {
            board.triggerRememberedCards = carried;
        }
    }
    if (ctx.spell && ctx.spell->getOfferedEventAmount() >= 0) {
        board.triggerLifeAmount = ctx.spell->getOfferedEventAmount();
        board.triggerDamageAmount = ctx.spell->getOfferedEventAmount(); // gated by the trigger's TriggerScope
        board.triggerAmount = ctx.spell->getOfferedEventAmount();
        board.triggerStormCount = ctx.spell->getOfferedEventAmount();    // SpellCast: spells cast before it (KW-STORM)
        board.triggerAttackerCount = ctx.spell->getOfferedEventAmount(); // AttackersDeclared: matched attackers
    }
    if (ctx.spell && ctx.spell->isOfferedTrigger()) {
        // TriggerObjectsAttackers$Valid reads the declaration's attackers; $CardPower and $GreatestCardPower read
        // only the attackers the trigger matched.
        board.triggeredAttackers = ctx.spell->getOfferedEvent().attackers;
        if (ctx.spell->getOfferedEventScryBottom() >= 0) {
            board.triggerScryBottom = ctx.spell->getOfferedEventScryBottom();
        }
        board.triggeredMatchedAttackers = ctx.spell->getOfferedEvent().matchedAttackers;
        if (ctx.spell->getOfferedEvent().rollHighest >= 0) {
            board.triggerRollHighest = ctx.spell->getOfferedEvent().rollHighest;
        }
    }
    if (ctx.spell && ctx.spell->isOfferedTrigger() && !ctx.spell->getOfferedEvent().eventTargetPlayers.isEmpty()) {
        board.triggerTargetPlayersCount = ctx.spell->getOfferedEvent().eventTargetPlayers.size();
    }
    if (ctx.spell && ctx.spell->isOfferedTrigger()) {
        // TriggeredPlayersOpponentVotedDiff$Amount: only a Vote trigger's chain may read it (the support check).
        board.triggerVotedDiffCount = int(ctx.spell->getOfferedEvent().votedDiff.size());
    }
    if (ctx.spell && ctx.spell->getOfferedEventOpponentsAttacked() >= 0) {
        board.triggerOpponentsAttackedCount = ctx.spell->getOfferedEventOpponentsAttacked();
    }
    board.resolvedThisTurn = ctx.resolutionNumber ? ctx.resolutionNumber : resolutionNumberOf(ctx);
    // TRIG-CTX-b: the permanent that set an Entered trigger off, read live while it is still face-up on a battlefield.
    if (ctx.spell) {
        const Server_Card *entered = ctx.spell->getOfferedEvent().cardPtr();
        if (entered) {
            board.triggeredCardIdentity = entered->getSerial();
        }
        if (entered && entered->getZone() && entered->getZone()->getName() == ZoneNames::TABLE) {
            const bool mine = entered->getZone()->getPlayer() == ctx.caster;
            board.triggeredCard = serverrules::factsOf(library, entered, mine);
        } else if (const auto &lki = ctx.spell->getOfferedEvent().cardLki) {
            // EVENT-CARD-AMOUNTS: the card is gone or hidden, or the event never had a live card to read; use what it
            // was when the event happened.
            rules::CardFacts facts = *lki;
            facts.youControl =
                ctx.caster && ctx.spell->getOfferedEvent().cardLkiController == ctx.caster->getPlayerId();
            facts.isSource = false;
            // The cast-time snapshot was taken before X was paid: a spell still on the stack counts it now (CR 202.3e).
            serverrules::addPaidXToManaValue(library, entered ? entered : ctx.spell->getOfferedEventSpell(), facts);
            board.triggeredCard = facts;
        }
    }
    // TriggeredCard$CastTotalManaSpent: read live from the spell that set a SpellCast trigger off. CostPayer recorded
    // the mana on it, and Server_Card drops it once the spell leaves the stack for anywhere but a battlefield, so a
    // manual cast or a spell that is already gone leaves it unknown and the effect stays manual.
    if (ctx.spell && ctx.spell->isOfferedTrigger()) {
        const Server_Card *cast = ctx.spell->getOfferedEventSpell();
        if (cast && !cast->getManaSpent().isEmpty()) {
            int total = 0;
            int colors = 0;
            const QList<int> spent = cast->getManaSpent();
            for (int i = 0; i < spent.size(); ++i) {
                total += spent.at(i);
                // Converge counts the colours (W U B R G, the first five), as ManaSpentColors does.
                if (i < 5 && spent.at(i) > 0) {
                    ++colors;
                }
            }
            board.triggeredSpellManaSpent = total;
            board.triggeredSpellManaColors = colors;
            // CostPayer ran for this cast (it recorded the mana), so the kick count is an answer too.
            if (cast->getTimesKicked() >= 0) {
                board.triggeredSpellKicked = cast->getTimesKicked();
            }
        }
        // REPLICATE: the times the cast spell's replicate cost was paid (CostPayer recorded it); unknown for a manual
        // cast.
        if (cast && cast->getTimesReplicated() >= 0) {
            board.triggeredSpellReplicated = cast->getTimesReplicated();
        }
        // CASUALTY: the caster's answer to the optional sacrifice, asked as the spell was cast.
        if (cast && cast->getBargained() >= 0) {
            board.triggeredSpellBargained = cast->getBargained() > 0 ? 1 : 0;
        }
    }
    // TRIG-CTX-c: the attacking creature, and the permanent an Aura or Equipment source is attached to, read live.
    const auto liveFacts = [&](const Server_Card *card) -> std::optional<rules::CardFacts> {
        if (!card || card->getFaceDown() || !card->getZone() || card->getZone()->getName() != ZoneNames::TABLE) {
            return std::nullopt;
        }
        return serverrules::factsOf(library, card, card->getZone()->getPlayer() == ctx.caster);
    };
    if (ctx.spell) {
        board.triggeredAttacker = liveFacts(ctx.spell->getOfferedEvent().attackerPtr());
        if (!board.triggeredAttacker && ctx.spell->isOfferedTrigger()) {
            // CR 608.2h: the attacking creature has left the battlefield (or is a new object). Read its last known
            // power, toughness and counters from the permanent it was when the trigger fired.
            const TriggerEventRecord &event = ctx.spell->getOfferedEvent();
            const auto *attacker = static_cast<const Server_Card *>(event.attacker.data());
            if (const auto *stats = attacker ? attacker->departedStatsAt(event.attackerZoneChanges) : nullptr) {
                rules::CardFacts facts;
                facts.powerKnown = stats->powerKnown;
                facts.power = stats->power;
                facts.toughness = stats->toughness;
                facts.countersKnown = stats->countersKnown;
                facts.counters = stats->counters;
                board.triggeredAttacker = facts;
            }
        }
    }
    if (source) {
        board.attachedHostCard = liveFacts(source->getParentCard());
    }
    // R6a: `Count$OriginalHost$...` reads the card that granted the resolving ability; a printed ability's host is
    // its own source (or the spell itself), as definedresolver reads `Defined$ OriginalHost`.
    if (ctx.spell) {
        Server_Card *host = ctx.spell->getOriginalHost();
        if (!host) {
            host = ctx.sourcePermanent;
        }
        if (!host && !ctx.spell->isOfferedTrigger()) {
            host = ctx.spell;
        }
        board.originalHostCard = liveFacts(host);
    }
    // TriggeredPlayer$: the player the trigger's event is about; script support gates the modes that name one.
    if (ctx.spell && ctx.spell->isOfferedTrigger()) {
        const int triggered = ctx.spell->getOfferedEvent().player;
        if (triggered >= 0) {
            board.triggeredPlayerId = triggered; // also a player who has left the game (Mode$ LosesGame)
        }
        for (const Server_Player *p : ctx.players) {
            if (p->getPlayerId() != triggered) {
                continue;
            }
            if (p->getZones().value(ZoneNames::HAND)) {
                board.triggeredPlayerHand = sizeIn(p, ZoneNames::HAND);
            }
            if (const Server_Counter *life = p->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
                board.triggeredPlayerLife = life->getCount();
            }
        }
    }
    // TriggeredTarget$LifeTotal / $CardsInHand: the player a DamageDone trigger's damage went to.
    if (ctx.spell && ctx.spell->isOfferedTrigger() && ctx.spell->getOfferedEvent().damagedPlayer >= 0) {
        for (const Server_Player *p : ctx.players) {
            if (p->getPlayerId() != ctx.spell->getOfferedEvent().damagedPlayer) {
                continue;
            }
            if (p->getZones().value(ZoneNames::HAND)) {
                board.triggeredTargetHand = sizeIn(p, ZoneNames::HAND);
            }
            if (const Server_Counter *life = p->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
                board.triggeredTargetLife = life->getCount();
            }
        }
    }
    // The player sets a `PlayerCountDefinedTriggered...$` operand names: the attacked player, the triggering card's
    // owner, the controller of the damage source, and every player but the trigger's target.
    if (ctx.spell && ctx.spell->isOfferedTrigger()) {
        const TriggerEventRecord &event = ctx.spell->getOfferedEvent();
        if (event.defendingPlayer >= 0) {
            board.triggeredAttackedTargetId = event.defendingPlayer;
        }
        if (event.owner >= 0) {
            board.triggeredCardOwnerId = event.owner;
        }
        if (event.damageSourceController >= 0) {
            board.triggeredSourceControllerId = event.damageSourceController;
        }
        if (event.damagedPlayer >= 0) {
            QList<int> others;
            for (const Server_Player *p : ctx.players) {
                if (p->getPlayerId() != event.damagedPlayer) {
                    others.append(p->getPlayerId());
                }
            }
            board.nonTriggeredTargetIds = others;
        }
    }
    if (ctx.caster) {
        if (const Server_Counter *life = ctx.caster->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
            board.yourLife = life->getCount();
        }
    }
    board.playerCount = static_cast<int>(ctx.players.size());
    board.opponentCount = static_cast<int>(ctx.players.size()) - (ctx.players.contains(ctx.caster) ? 1 : 0);
    if (ctx.targetPlayer) {
        board.targetPlayerId = ctx.targetPlayer->getPlayerId();
        if (const Server_Counter *life =
                ctx.targetPlayer->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
            board.targetPlayerLife = life->getCount();
        }
        if (ctx.targetPlayer->getZones().value(ZoneNames::HAND)) {
            board.targetPlayerHand = sizeIn(ctx.targetPlayer, ZoneNames::HAND);
        }
        if (ctx.targetPlayer->getZones().value(ZoneNames::DECK)) {
            board.targetPlayerLibrary = sizeIn(ctx.targetPlayer, ZoneNames::DECK);
        }
        if (ctx.targetPlayer->getZones().value(ZoneNames::GRAVE)) {
            const QList<const Server_Card *> grave = cardsIn(ctx.targetPlayer, ZoneNames::GRAVE);
            board.targetPlayerGraveyard = static_cast<int>(grave.size());
            QList<rules::CardFacts> cards;
            for (const Server_Card *card : grave) {
                rules::CardFacts facts = serverrules::factsOf(library, card, ctx.targetPlayer == ctx.caster);
                placeFacts(facts, card, ctx.targetPlayer, ZoneNames::GRAVE);
                facts.ownerKnown = true; // a graveyard belongs to its owner
                facts.youOwn = true;     // read with the targeted player as "you"
                facts.youControl = true;
                cards.append(facts);
            }
            board.targetPlayerGraveyardCards = cards;
        }
        for (const Server_Counter *counter : ctx.targetPlayer->getCounters()) {
            board.targetPlayerCounters[rules::playerCounterKey(counter->getName())] += counter->getCount();
        }
        board.targetPlayerCommanderCasts = serverrules::commanderCastCount(ctx.targetPlayer);
        if (board.turnHistory) {
            board.targetPlayerDiscarded = board.turnHistory->discarded.value(ctx.targetPlayer->getPlayerId(), 0);
        }
    }
    if (ctx.targetedController) {
        const auto sizeOf = [&](const QString &zone) -> std::optional<int> {
            return ctx.targetedController->getZones().value(zone)
                       ? std::optional<int>(sizeIn(ctx.targetedController, zone))
                       : std::nullopt;
        };
        board.targetedControllerHand = sizeOf(ZoneNames::HAND);
        board.targetedControllerLibrary = sizeOf(ZoneNames::DECK);
        board.targetedControllerGraveyard = sizeOf(ZoneNames::GRAVE);
        for (const Server_Counter *counter : ctx.targetedController->getCounters()) {
            board.targetedControllerCounters[rules::playerCounterKey(counter->getName())] += counter->getCount();
        }
        if (ctx.targetedController->getZones().value(ZoneNames::GRAVE)) {
            QList<rules::CardFacts> cards;
            for (const Server_Card *card : cardsIn(ctx.targetedController, ZoneNames::GRAVE)) {
                rules::CardFacts facts = serverrules::factsOf(library, card, ctx.targetedController == ctx.caster);
                placeFacts(facts, card, ctx.targetedController, ZoneNames::GRAVE);
                facts.ownerKnown = true; // a graveyard belongs to its owner
                facts.youOwn = ctx.targetedController == ctx.caster;
                cards.append(facts);
            }
            board.targetedControllerGraveyardCards = cards;
        }
        if (ctx.targetedController->getGame() && ctx.targetedController->getGame()->getAutomateCardEffects()) {
            board.targetedControllerSpeed = ctx.targetedController->getSpeed();
            int best = 0;
            for (const Server_Player *p : ctx.players) {
                if (p != ctx.targetedController && !p->getConceded()) {
                    best = qMax(best, p->getSpeed());
                }
            }
            board.nonTargetedControllerHighestSpeed = best;
        }
    }
    if (ctx.spell && ctx.spell->isOfferedTrigger()) {
        const TriggerEventRecord &event = ctx.spell->getOfferedEvent();
        const int defender = event.defendingPlayer;
        for (const Server_Player *p : ctx.players) {
            if (p->getPlayerId() == defender && p->getZones().value(ZoneNames::HAND)) {
                board.defendingPlayerHand = sizeIn(p, ZoneNames::HAND);
            }
        }
        // The other Triggered* objects the event record names, for `Count$Triggered<Object>$<prop>`.
        board.triggeredBlocker = liveFacts(event.blockerPtr());
        board.triggeredSource = liveFacts(event.damageSourcePtr());
        const QList<Server_Card *> batch = event.batchPtrs();
        if (!event.batch.isEmpty() && batch.size() == event.batch.size()) {
            // Every batch card is still the object it was when the event fired.
            QList<rules::CardFacts> cards;
            for (const Server_Card *card : batch) {
                const bool mine = card->getZone() && card->getZone()->getPlayer() == ctx.caster;
                cards.append(serverrules::factsOf(library, card, mine));
            }
            board.triggeredObjectsCards = cards;
        }
        // TriggerObjectsSpellAbilityTargets$Valid: the triggering spell's targets, read from the arrows it still has
        // on the stack (the trigger resolves above it). A spell that has left the stack leaves the count unset.
        Server_Card *spellCard = event.spellPtr();
        Server_CardZone *stackZone = spellCard ? spellCard->getZone() : nullptr;
        auto *spellCaster = stackZone ? qobject_cast<Server_Player *>(stackZone->getPlayer()) : nullptr;
        if (spellCard && spellCaster && stackZone->getName() == ZoneNames::STACK) {
            QList<rules::CardFacts> targets;
            for (const Server_Arrow *arrow : spellCaster->getArrows()) {
                if (arrow->getStartCard() != spellCard) {
                    continue;
                }
                if (auto *card = qobject_cast<Server_Card *>(arrow->getTargetItem())) {
                    targets.append(serverrules::factsOf(
                        library, card, ctx.caster && card->getZone() && card->getZone()->getPlayer() == ctx.caster));
                }
            }
            board.triggeredSpellAbilityTargets = targets;
        }
        const auto fillPlayer = [&](std::optional<rules::BoardView::TriggeredPlayerView> &view, int id) {
            if (id < 0) {
                return;
            }
            for (const Server_Player *p : ctx.players) {
                if (p->getPlayerId() != id) {
                    continue;
                }
                rules::BoardView::TriggeredPlayerView numbers;
                numbers.id = id;
                if (const Server_Counter *life = p->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
                    numbers.life = life->getCount();
                }
                if (p->getZones().value(ZoneNames::HAND)) {
                    numbers.hand = sizeIn(p, ZoneNames::HAND);
                }
                if (p->getZones().value(ZoneNames::DECK)) {
                    numbers.library = sizeIn(p, ZoneNames::DECK);
                }
                if (p->getZones().value(ZoneNames::GRAVE)) {
                    numbers.graveyard = sizeIn(p, ZoneNames::GRAVE);
                }
                for (const Server_Counter *counter : p->getCounters()) {
                    numbers.counters[rules::playerCounterKey(counter->getName())] += counter->getCount();
                }
                view = numbers;
                return;
            }
        };
        fillPlayer(board.triggeredDefender, event.defendingPlayer);
        fillPlayer(board.triggeredTargetPlayer, event.damagedPlayer);
        fillPlayer(board.triggeredActivator, event.activator);
        fillPlayer(board.triggeredCardController, event.cardController >= 0 ? event.cardController : event.activator);
    }
    if (ctx.remembered && ctx.remembered->chosenNumber) {
        board.chosenNumber = ctx.remembered->chosenNumber;
    } else if (ctx.spell && ctx.spell->isOfferedTrigger()) {
        // t8-742: the number its source named as it entered, as it was when the ability went on the stack (CR 608.2h
        // last-known information, CR 400.7: a flickered source is a new object). Unset: no faithful value, so unknown.
        board.chosenNumber = ctx.spell->getOfferedChosenNumber();
    } else if (ctx.sourcePermanent && ctx.sourcePermanent->getChosenNumber()) {
        board.chosenNumber = ctx.sourcePermanent->getChosenNumber(); // t8-742: named as it entered (static/replacement)
    } else if (ctx.spell && !ctx.spell->isOfferedAbility() && !ctx.spell->isOfferedTrigger() &&
               ctx.spell->getAnnouncedNumber() >= 0) {
        board.chosenNumber = ctx.spell->getAnnouncedNumber(); // ANNOUNCED-NUMBER: chosen as it was cast
    }
    if (ctx.spell && !ctx.spell->isOfferedAbility() && !ctx.spell->isOfferedTrigger()) {
        board.announcedCounts = ctx.spell->getAnnouncedCounts(); // ANNOUNCED-COST: empty when never asked
    }
    // The players "Remembered" names, for `PlayerCountRemembered$<prop>`: the ones an earlier Discard of this
    // resolve remembered, else the ones the source permanent stored.
    if (ctx.remembered && ctx.remembered->playersProduced) {
        QList<int> ids;
        for (const Server_Player *player : ctx.remembered->players) {
            if (player) {
                ids.append(player->getPlayerId());
            }
        }
        board.rememberedPlayerIds = ids;
    } else if (source && source->isRememberedKnown()) {
        board.rememberedPlayerIds = source->getRememberedPlayers();
    }
    // `PlayerCountRememberedController$`: the controllers of the cards an earlier link of this resolve remembered,
    // read while they are still on the battlefield (the plan pass). A card that is no longer there has no controller
    // to read, so the set stays unknown and the count is resolved by hand.
    if (ctx.remembered && ctx.remembered->produced) {
        QList<int> controllers;
        bool readable = true;
        for (const Server_Card *card : ctx.remembered->cards) {
            const Server_CardZone *zone = card ? card->getZone() : nullptr;
            const auto *holder = zone && zone->getName() == QLatin1String(ZoneNames::TABLE)
                                     ? qobject_cast<const Server_Player *>(zone->getPlayer())
                                     : nullptr;
            if (!holder) {
                readable = false;
                break;
            }
            if (!controllers.contains(holder->getPlayerId())) {
                controllers.append(holder->getPlayerId());
            }
        }
        if (readable) {
            board.rememberedControllerIds = controllers;
        }
    }
    if (ctx.remembered && ctx.remembered->produced) {
        QList<int> ownerIds;
        bool readable = true;
        for (Server_Card *card : ctx.remembered->cards) {
            Server_CardZone *zone = card ? card->getZone() : nullptr;
            auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
            const Server_Player *owner = holder ? cardOwner(ctx.game, card, holder) : nullptr;
            if (!owner) {
                readable = false;
                break;
            }
            if (!ownerIds.contains(owner->getPlayerId())) {
                ownerIds.append(owner->getPlayerId());
            }
        }
        if (readable) {
            board.rememberedOwnerIds = ownerIds;
        }
    }
    if (ctx.remembered && ctx.remembered->highestDiscarded >= 0) {
        board.highestDiscarded = ctx.remembered->highestDiscarded;
    }
    if (ctx.remembered && (ctx.remembered->produced || ctx.remembered->cleared)) {
        // An explicit ClearRemembered leaves the set known-empty: amounts over it read 0 (not "unknown"), and the
        // source permanent's stored cards do not stand in for it.
        QList<rules::CardFacts> list;
        for (const Server_Card *card : ctx.remembered->cards) {
            const bool mine = card->getZone() && card->getZone()->getPlayer() == ctx.caster;
            rules::CardFacts facts = serverrules::factsOf(library, card, mine);
            // `Permanent` must not match an instant or sorcery that is not on the battlefield.
            facts.offBattlefield = !card->getZone() || card->getZone()->getName() != QLatin1String(ZoneNames::TABLE);
            applySpellChosenType(facts, ctx.remembered); // `Remembered$Valid Card.ChosenColor`
            applyRememberedFacts(facts, ctx.remembered, card,
                                 card->getZone() ? qobject_cast<Server_Player *>(card->getZone()->getPlayer())
                                                 : nullptr);
            list.append(facts);
        }
        board.remembered = list;
        QList<int> handOwners; // T8-610
        for (const Server_Card *card : ctx.remembered->cards) {
            const Server_CardZone *zone = card ? card->getZone() : nullptr;
            if (zone && zone->getName() == QLatin1String(ZoneNames::HAND) && zone->getPlayer()) {
                handOwners.append(zone->getPlayer()->getPlayerId());
            }
        }
        board.rememberedHandOwnerIds = handOwners;
        board.rememberedAmount = ctx.remembered->amount;
        // Forge's remembered set holds the iteration player too (RepeatEach over players, a Discard's
        // RememberDiscardingPlayers): `Count$RememberedSize` counts it. A cleared set has neither.
        board.rememberedPlayerCount =
            ctx.remembered->playersProduced ? static_cast<int>(ctx.remembered->players.size()) : 0;
    } else if (ctx.sourcePermanent && source == ctx.sourcePermanent && source->isRememberedKnown() &&
               source->getZone() && source->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
        // F3-5: no earlier link of this resolve remembered: the source permanent's stored cards stand for them,
        // the same fallback the ConditionPresent gate reads (link_condition_gate.cpp, Kind::Remembered). Without
        // known stored memory the list stays unset, so a count over it is manual, never zero.
        QList<rules::CardFacts> list;
        for (const Server_Card *card : source->getRememberedCards()) {
            const bool mine = card->getZone() && card->getZone()->getPlayer() == ctx.caster;
            rules::CardFacts facts = serverrules::factsOf(library, card, mine);
            list.append(facts);
        }
        board.remembered = list;
        // The stored memory keeps its players with its cards; they are part of the set's size too.
        board.rememberedPlayerCount = static_cast<int>(source->getRememberedPlayers().size());
    } else if (ctx.remembered && !(ctx.sourcePermanent && source == ctx.sourcePermanent && source->getZone() &&
                                   source->getZone()->getName() == ZoneNames::TABLE && !source->isRememberedKnown())) {
        // No battlefield source can hold stored memory for this resolve: its remembered set starts empty, so a
        // count over it is a real zero (The Stone Brain's `4 - Remembered$Amount` cap before its first exile). Only a
        // source permanent on the battlefield with unknown stored memory leaves the list unset (refused).
        board.remembered = QList<rules::CardFacts>();
        board.rememberedPlayerCount = 0;
    }
    // ChosenCard$...: the cards Defined$ ChosenCard names, resolved by the same reader (a ChooseCard link's picks,
    // else the ones the source permanent keeps). An empty list is a real zero; a refusal leaves it unknown.
    {
        QList<EffectTarget> chosen;
        if (definedresolver::resolveCardsAnywhere(rules::DefinedSpec::parse(QStringLiteral("ChosenCard")), ctx, chosen)
                .isEmpty()) {
            QList<rules::CardFacts> list;
            for (const EffectTarget &target : chosen) {
                if (!target.card) {
                    continue;
                }
                const bool mine = target.card->getZone() && target.card->getZone()->getPlayer() == ctx.caster;
                rules::CardFacts facts = serverrules::factsOf(library, target.card, mine);
                list.append(facts);
            }
            board.chosenCards = list;
        }
    }
    // Revealed$...: the cards an earlier link revealed and remembered (RememberRevealed$).
    if (ctx.remembered && ctx.remembered->produced && ctx.remembered->revealed) {
        QList<rules::CardFacts> list;
        for (const Server_Card *card : ctx.remembered->cards) {
            const bool mine = card->getZone() && card->getZone()->getPlayer() == ctx.caster;
            list.append(serverrules::factsOf(library, card, mine));
        }
        board.revealedCards = list;
    } else if (ctx.spell && ctx.spell->getPaidRevealed()) {
        // `Reveal<N/...>` paid as the spell's or ability's own cost (Titan's Presence): `Revealed$CardPower` reads the
        // cards shown for that cost, as they were when paid.
        board.revealedCards = *ctx.spell->getPaidRevealed();
    }
    if (ctx.targetCard) {
        rules::CardFacts target = serverrules::factsOf(library, ctx.targetCard, ctx.targetController == ctx.caster);
        // A guarded step that runs after an earlier link moved the target reads what it last was on the battlefield.
        if (ctx.targetLastKnown &&
            (!ctx.targetCard->getZone() || ctx.targetCard->getZone()->getName() != QLatin1String(ZoneNames::TABLE))) {
            target = *ctx.targetLastKnown;
        }
        board.targetedCard = target;
        if (target.powerKnown) {
            board.targetPower = target.power + (ctx.plannedPowerDelta ? ctx.plannedPowerDelta(ctx.targetCard) : 0);
        }
        // Targeted$TotalDamageReceivedThisTurn: the turn history's per-object damage record, keyed like the attack
        // record. A truncated history may have lost entries, so it answers nothing then.
        if (board.turnHistory && !board.turnHistory->damageTruncated) {
            board.targetedDamageReceivedThisTurn = board.turnHistory->damageReceived.value(
                qMakePair(ctx.targetCard->getSerial(), ctx.targetCard->getZoneChanges()));
        }
    }
    if (const Server_Card *chainCard =
            ctx.targeted ? nullptr : (ctx.targetCard ? ctx.targetCard : ctx.parentTargetCard);
        chainCard && chainCard->getZone()) {
        // A later link (Press the Enemy's Play) reads the earlier link's one card target: a spell on the stack feeds
        // `SpellTargeted$`, a permanent feeds `Targeted$`, so a sum of the two counts the object once.
        rules::CardFacts chain = serverrules::factsOf(
            library, chainCard,
            (chainCard == ctx.targetCard ? ctx.targetController : ctx.parentTargetController) == ctx.caster);
        const QString zoneName = chainCard->getZone()->getName();
        if (zoneName == QLatin1String(ZoneNames::STACK)) {
            // CR 202.3e: an X spell on the stack counts X at the value chosen. ManaCost::manaValue() counts X as 0,
            // so add it back from xPaid, or leave the mana value unknown (manual) when the server never charged X.
            if (chain.cmcKnown) {
                const rules::CardFace *face = serverrules::printedFaceOf(library, chainCard);
                const rules::ManaCost printed = face ? rules::ManaCost::parse(face->manaCost) : rules::ManaCost();
                if (printed.valid && printed.xCount() > 0) {
                    if (chainCard->getXPaid() >= 0) {
                        chain.cmc += printed.xCount() * chainCard->getXPaid();
                    } else {
                        chain.cmcKnown = false;
                    }
                }
            }
            board.spellTargetedCard = chain;
            // TargetedByTarget$: what that spell targets, from the arrows it has on the stack.
            if (auto targets = spellTargetFacts(library, chainCard, ctx.caster)) {
                board.targetedByTargetCards = std::move(*targets);
            }
            board.targetedCard.reset();
            board.chainTargetsKnown = true;
        } else if (zoneName == QLatin1String(ZoneNames::TABLE)) {
            board.targetedCard = chain;
            board.chainTargetsKnown = true;
        }
    }
    // The spell has left the stack (an earlier Counter moved it, or it was a copy that ceased to exist and has no
    // zone): a guarded step reads what it targeted as planned.
    if (!board.spellTargetedCard && ctx.targetedByTargetLastKnown) {
        board.targetedByTargetCards = ctx.targetedByTargetLastKnown;
    }
    if (ctx.parentTargetCard) {
        rules::CardFacts parent =
            serverrules::factsOf(library, ctx.parentTargetCard, ctx.parentTargetController == ctx.caster);
        board.parentTargetedCard = parent;
        if (parent.powerKnown) {
            board.parentTargetPower =
                parent.power + (ctx.plannedPowerDelta ? ctx.plannedPowerDelta(ctx.parentTargetCard) : 0);
        }
    }
    if (ctx.game) {
        // The facts only a running game knows: who took the first turn (`Count$StartingPlayer`), the turns the
        // caster has taken (`Count$YourTurns`) and day/night (`Count$Night`).
        const int starting = ctx.game->getStartingPlayer();
        if (ctx.caster && starting >= 0) {
            board.startingPlayer = starting == ctx.caster->getPlayerId();
        }
        if (ctx.caster) {
            board.yourTurns = ctx.game->turn().getTurnsTaken(ctx.caster->getPlayerId());
            // The two main phases are 3 and 9 (see Server_Game's turn flow).
            const int phase = ctx.game->turn().getActivePhase();
            board.inOwnMainPhase =
                ctx.game->turn().getActivePlayer() == ctx.caster->getPlayerId() && (phase == 3 || phase == 9);
        }
        board.isNight = ctx.game->getDayTime() == Server_Game::DayTime::Night;
        if (ctx.caster) {
            board.enduringStoryLatched = ctx.game->hasEnduringStory(ctx.caster->getPlayerId());
        }
    }
    if (rng) {
        // Count$Random.A.B: the game's RNG rolls the range when the amount is read. Tests and tools without one
        // leave the callback unset, so the amount stays manual instead of guessing.
        board.randomBetween = [](int min, int max) { return static_cast<int>(rng->rand(min, max)); };
    }
    return board;
}

const QMap<QString, QString> *svarsOf(const EffectPlanContext &ctx)
{
    const QMap<QString, QString> *svars = ctx.svars;
    if (!svars && ctx.library && ctx.spell) {
        if (const rules::CardFace *face = serverrules::printedFaceOf(*ctx.library, ctx.spell)) {
            svars = &face->svars;
        }
    }
    return svars;
}

bool evalAmount(const QString &rawText, const EffectPlanContext &ctx, int *out, const Server_Player *readableHand)
{
    if (out) {
        *out = 0;
    }
    const QString text = rawText.trimmed();
    bool ok = false;
    const int value = text.toInt(&ok);
    if (ok) {
        if (out) {
            *out = value;
        }
        return true;
    }
    // X and SVar amounts, `Count$...` and `Targeted$CardPower`: worked out from the board as it is now, and
    // never again (undo restores the number the step stored). Anything unknown stays manual.
    const QMap<QString, QString> *svars = svarsOf(ctx);
    if (!svars || !ctx.library) {
        if (!gaplog::QuietProbe::active()) {
            rules::reportGap(QStringLiteral("amount:no-script"), text); // GAP-LOG-2
        }
        return false;
    }
    // COST-ROLL-X: the die the ability's `RollDice<1/SIDES/NAME>` cost rolled is the SVar NAME while it resolves.
    QMap<QString, QString> withCostRoll;
    if (ctx.spell && ctx.spell->getCostRollResult() >= 0 &&
        svars->contains(rules::rollResultKey(ctx.spell->getCostRollName()))) {
        withCostRoll = *svars;
        withCostRoll.insert(ctx.spell->getCostRollName(),
                            QStringLiteral("Number$%1").arg(ctx.spell->getCostRollResult()));
        svars = &withCostRoll;
    }
    const rules::CountExpr expr = rules::CountExpr::parseAmount(text, *svars);
    if (!expr.isSupported()) {
        if (!gaplog::QuietProbe::active()) {
            rules::reportGap(QStringLiteral("amount:unsupported"),
                             text); // GAP-LOG-2: the amount is left to the players
        }
        return false;
    }
    if (ctx.rememberedMoved && expr.countsRememberedInZone()) {
        if (!gaplog::QuietProbe::active()) {
            rules::reportGap(QStringLiteral("amount:uncomputable"), text);
        }
        return false;
    }
    const bool listLibrary = expr.usesLibraryCards();
    // #3109: a hand counted card by card may hold cards an earlier Draw link of this plan takes: still library cards.
    const bool countsDrawn =
        expr.usesOwnHandCards() && ctx.plannedDrawn && !ctx.plannedDrawn->value(ctx.caster).isEmpty();
    if ((listLibrary || countsDrawn) && ctx.readLibraryCards) {
        *ctx.readLibraryCards = true;
    }
    int unsure = 0;
    std::optional<int> computed =
        expr.evaluate(boardFor(ctx, listLibrary, expr.usesExiledWith(), &unsure, false, readableHand));
    if (unsure > 1) {
        computed.reset();
    } else if (computed && unsure) {
        // #1909: a card an earlier link moves can't be placed faithfully; the number holds only when it doesn't
        // depend on that card (counted or not, the same).
        int ignored = 0;
        if (expr.evaluate(boardFor(ctx, listLibrary, expr.usesExiledWith(), &ignored, true, readableHand)) !=
            computed) {
            computed.reset();
        }
    }
    if (!computed) {
        if (!gaplog::QuietProbe::active()) {
            rules::reportGap(QStringLiteral("amount:uncomputable"), text); // GAP-LOG-2
        }
        return false;
    }
    if (out) {
        *out = *computed;
    }
    return true;
}

QString bindSelectorX(rules::ValidSelector &selector,
                      const QString &valid,
                      const EffectPlanContext &ctx,
                      const Server_Player *readableHand)
{
    if (!selector.usesX()) {
        return {};
    }
    int value = 0;
    // D4: the SVar the selector names (`cmcLEFoo` reads Foo); a selector parsed without allowNamedVar only names X.
    const QString var = selector.xVar.isEmpty() ? QStringLiteral("X") : selector.xVar;
    if (!evalAmount(var, ctx, &value, readableHand)) {
        return QStringLiteral("can't work out %1 for %2; resolve it by hand").arg(var, valid);
    }
    selector.bindX(value);
    return {};
}

std::function<std::optional<int>(const QString &)> chosenColorAmount(const QString &text, const EffectPlanContext &ctx)
{
    const QMap<QString, QString> *svars = svarsOf(ctx);
    if (!svars || !ctx.library) {
        return {};
    }
    const rules::CountExpr expr = rules::CountExpr::parseAmount(text.trimmed(), *svars);
    if (!expr.isSupported() || !expr.usesChosenColor() || expr.usesLibraryCards() ||
        (ctx.rememberedMoved && expr.countsRememberedInZone())) {
        return {};
    }
    int unsure = 0;
    rules::BoardView board = boardFor(ctx, false, false, &unsure);
    if (unsure) {
        return {}; // a card an earlier link moves can't be placed faithfully (#1909)
    }
    return [expr, board = std::move(board)](const QString &letter) mutable {
        board.chosenColor = letter;
        return expr.evaluate(board);
    };
}

bool amountOf(const rules::ScriptAbility &link,
              const QString &key,
              const EffectPlanContext &ctx,
              int *out,
              const QString &fallback)
{
    const rules::EffectSupportBoardEvalLinkSpec linkSpec{link};
    // T8-599 SELF-COUNT-CAP: `ChangeZone | ChangeNum$ All` takes every card the pick offers. The zone handlers cap
    // the pick at this number, so a count larger than any pool means "no cap".
    if (link.api == QLatin1String("ChangeZone") && key == QLatin1String("ChangeNum") &&
        linkSpec.named(key).trimmed() == QLatin1String("All")) {
        if (out) {
            *out = std::numeric_limits<int>::max();
        }
        return true;
    }
    return evalAmount(linkSpec.named(key, fallback), ctx, out);
}
} // namespace effectsupport
