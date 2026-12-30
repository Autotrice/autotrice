#include "effect_support.h"

#include "../server.h"
#include "../server_room.h"
#include "defined_resolver.h"
#include "effects/exiled_with.h"
#include "effects/link_condition_gate.h"
#include "effects/replacement_order.h"
#include "left_effects.h"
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
#include <array>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/cant_prevent_static.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/optional_attack_cost.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/triggers/chapter.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <limits>
#include <optional>
#include <set>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using serverrules::faceOf;

effectsupport::ObjectState effectsupport::objectState(const Server_Card *card, int recordedZoneChanges)
{
    if (!card || recordedZoneChanges < 0) {
        return ObjectState::Unknown;
    }
    if (!card->getZone()) {
        return ObjectState::Gone; // a retired token, or a card no longer in any zone
    }
    return card->getZoneChanges() == recordedZoneChanges ? ObjectState::Same : ObjectState::Gone;
}

effectsupport::ObjectState effectsupport::offeredSourceState(const Server_Card *spell)
{
    if (!spell || !spell->isOfferedTrigger()) {
        return ObjectState::Unknown;
    }
    const int recorded = spell->getOfferedSourceZoneChanges();
    if (recorded < 0) {
        return ObjectState::Unknown;
    }
    const Server_Card *source = spell->getOfferedTriggerSource();
    if (!source || !source->getZone()) {
        return ObjectState::Gone; // it was recorded and has ceased to exist (a token, deleted or about to be)
    }
    return objectState(source, recorded);
}

int effectsupport::zoneChangesAsSource(const Server_Card *spell, const Server_Card *host)
{
    if (spell && (spell->isOfferedTrigger() || spell->isOfferedAbility()) && spell->getOfferedTriggerSource() == host &&
        spell->getOfferedSourceZoneChanges() >= 0) {
        return spell->getOfferedSourceZoneChanges();
    }
    return host->getZoneChanges();
}

bool effectsupport::sourceStaysOnBattlefield(const EffectPlanContext &ctx)
{
    const Server_Card *host = ctx.sourcePermanent;
    return host && host->getZone() && host->getZone()->getName() == QLatin1String(ZoneNames::TABLE) &&
           host->getZoneChanges() == zoneChangesAsSource(ctx.spell, host);
}

Server_Card *effectsupport::triggerSourceFor(const Server_Card *spell)
{
    if (!spell || !spell->isOfferedTrigger()) {
        return nullptr;
    }
    Server_Card *source = spell->getOfferedTriggerSource();
    const int recorded = spell->getOfferedSourceZoneChanges();
    if (!source || recorded < 0 || !source->getZone()) {
        return nullptr;
    }
    if (source->getZoneChanges() == recorded) {
        return source; // still the same object
    }
    // A source that was a battlefield permanent when the trigger was offered is found in its new zone only as the
    // object it became on leaving (one zone change). Any further move is a different object (CR 400.7).
    const QString &zone = source->getZone()->getName();
    if (spell->isOfferedSourceOnBattlefield() && source->getZoneChanges() == recorded + 1 &&
        zone != QLatin1String(ZoneNames::TABLE) && zone != QLatin1String(ZoneNames::STACK)) {
        return source;
    }
    return nullptr;
}

Server_Card *effectsupport::departedOfferedSource(const Server_Card *spell)
{
    if (offeredSourceState(spell) != ObjectState::Gone) {
        return nullptr;
    }
    return triggerSourceFor(spell);
}

Server_Card *effectsupport::scriptSourceOf(const EffectPlanContext &ctx)
{
    if (!ctx.spell || !ctx.spell->isOfferedTrigger()) {
        return ctx.spell ? ctx.spell : ctx.sourcePermanent;
    }
    if (ctx.sourcePermanent) {
        return ctx.sourcePermanent;
    }
    if (rules::isEffectTriggerOffer(ctx.spell->getOfferedTrigger())) {
        return nullptr;
    }
    if (Server_Card *departed = departedOfferedSource(ctx.spell)) {
        return departed;
    }
    // DELAYED-REFS: a "when this dies" offer names no source permanent: its source is the event's own card.
    const TriggerEventRecord &event = ctx.spell->getOfferedEvent();
    if (!event.cardIsSource && offeredSourceState(ctx.spell) == ObjectState::Gone) {
        return nullptr; // the event is about another card, which may only share the source's name
    }
    Server_Card *left = event.newCardPtr();
    return left && left->getName() == ctx.spell->getName() ? left : nullptr;
}

bool effectsupport::bindDelayedTriggerSource(const EffectPlanContext &ctx,
                                             const QMap<QString, QString> &svars,
                                             const QString &svar,
                                             EffectStatic &entry)
{
    if (!ctx.caster || !ctx.library || !ctx.spell || svar.isEmpty() || !svars.contains(svar)) {
        return false;
    }
    const auto holdsLine = [&](const rules::CardFace *face) {
        return face && face->svars.value(svar) == svars.value(svar);
    };
    const auto describe = [&entry](const Server_Card *card) {
        entry.detachedSource = true; // the entry outlives the card
        entry.sourceName = !card->getCopyOf().isEmpty() ? card->getCopyOf() : card->getName();
        entry.sourceProviderId = card->getProviderId();
        entry.sourceActiveFace = card->getActiveFace();
        entry.sourceCopyOf = card->getCopyOf();
        entry.sourceTokenScript = card->getTokenScript();
    };
    Server_Card *source = scriptSourceOf(ctx);
    const Server_CardZone *zone = source ? source->getZone() : nullptr;
    const bool present = zone && zone->getPlayer();
    if (present) {
        entry.sourcePlayerId = zone->getPlayer()->getPlayerId();
        entry.sourceCardId = source->getId();
        entry.sourceCard = source;
        entry.sourceObject = source;
        entry.sourceRecorded = true;
        if (zone->getName() == QLatin1String(ZoneNames::TABLE)) {
            entry.sourceZoneChanges = source->getZoneChanges(); // tells a source that left and came back
        }
        const bool departed = source != ctx.spell && source != ctx.sourcePermanent;
        if (!departed || source->getName() != ctx.spell->getName()) {
            describe(source);
            return holdsLine(serverrules::printedFaceOf(*ctx.library, source));
        }
    } else {
        entry.sourcePlayerId = ctx.caster->getPlayerId();
        entry.sourceCardId = -1;
    }
    // The ability on the stack names its source and the face that was up. A card that left no longer shows that face,
    // and may come back as a copy of something else, so the entry keeps the face.
    describe(ctx.spell);
    const rules::CardFace *face = serverrules::detachedFaceOf(*ctx.library, entry);
    if (!holdsLine(face)) {
        return false;
    }
    if (present) {
        entry.faceScript = entry.sourceName;
        entry.faceName = face->name;
    }
    return true;
}

Event_GameLogNotice effecthandlers::makeNotice(Event_GameLogNotice::NoticeType type,
                                               const QString &cardName,
                                               const QString &reason,
                                               std::optional<int> value,
                                               int cardId,
                                               const char *zone)
{
    Event_GameLogNotice notice;
    notice.set_notice_type(type);
    if (cardId != effecthandlers::kNoticeCardIdUnset) {
        notice.set_card_id(cardId);
    }
    notice.set_card_name(cardName.toStdString());
    if (zone && *zone) {
        notice.set_zone_name(zone);
    }
    if (value) {
        notice.set_value(*value);
    }
    notice.set_reason(reason.toStdString());
    return notice;
}

void effecthandlers::notice(GameEventStorage &ges,
                            int playerId,
                            Event_GameLogNotice::NoticeType type,
                            const QString &cardName,
                            const QString &reason,
                            std::optional<int> value,
                            int cardId,
                            const char *zone)
{
    ges.enqueueGameEvent(makeNotice(type, cardName, reason, value, cardId, zone), playerId);
}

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
    if (!ctx.remembered) {
        return;
    }
    const bool forget = link.param(QStringLiteral("ForgetOtherTargets")).trimmed() == QLatin1String("True");
    const bool remember = link.param(QStringLiteral("RememberTargets")).trimmed() == QLatin1String("True");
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

static const QMap<QString, QString> *svarsOf(const EffectPlanContext &ctx);

rules::CardFacts plannedTokenFacts(const rules::CardScriptLibrary &library,
                                   const QString &script,
                                   bool youControl,
                                   bool tapped,
                                   const QString &pt,
                                   const QString &chosenType,
                                   const QString &chosenColor)
{
    rules::CardFacts facts;
    facts.tapped = tapped;
    facts.youControl = youControl;
    facts.commanderKnown = true;
    facts.countersKnown = true;
    facts.tokenKnown = true;
    facts.isToken = true;
    facts.cmcKnown = true; // a token has no mana cost
    const std::shared_ptr<const rules::CardScript> token = library.findToken(script);
    if (!token || token->faces.isEmpty()) {
        return facts;
    }
    const rules::CardFace &face = token->faces.first();
    facts.typesKnown = true;
    facts.types = face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    facts.colorsKnown = rules::faceColors(face.colors, face.manaCost, facts.colors);
    // The chosen creature type joins the script's type line ("Creature" -> "Creature Elf"), as createTokenCard gets it.
    serverrules::applyTokenChosenFacts(chosenType.isEmpty()
                                           ? QString()
                                           : (face.types.isEmpty() ? QStringLiteral("Creature") : face.types) +
                                                 QLatin1Char(' ') + chosenType,
                                       chosenColor, facts);
    facts.keywordsKnown = true;
    facts.keywords = face.keywords;
    if (int p = 0, t = 0; face.basePowerToughness(p, t)) {
        facts.powerKnown = true;
        facts.power = p;
        facts.toughness = t;
    }
    if (bool okP = false, okT = false; !pt.isEmpty()) {
        const int p = pt.section(QLatin1Char('/'), 0, 0).toInt(&okP);
        const int t = pt.section(QLatin1Char('/'), 1, 1).toInt(&okT);
        if (okP && okT) {
            facts.powerKnown = true;
            facts.power = p;
            facts.toughness = t;
        }
    }
    for (const QString &keyword : face.keywords) {
        facts.changeling = facts.changeling || (keyword.trimmed() == QLatin1String("Changeling") &&
                                                facts.types.contains(QStringLiteral("Creature")));
    }
    return facts;
}

QString planTokens(const rules::CardScriptLibrary &library,
                   const rules::ScriptAbility &link,
                   TokenPlan &plan,
                   const EffectPlanContext *ctx,
                   bool countersHandled)
{
    rules::TokenEffect effect = rules::TokenEffect::parse(link, ctx ? svarsOf(*ctx) : nullptr);
    if (!effect.unsupported.isEmpty()) {
        return QStringLiteral("Token is not resolved by the server yet (%1)")
            .arg(effect.unsupported.join(QStringLiteral(", ")));
    }
    plan.tapped = effect.tapped;
    plan.attacking = effect.attacking;
    plan.attackPlayerId = effect.attackPlayerId;
    plan.blockingTriggeredAttacker = effect.blockingTriggeredAttacker;
    plan.attackPlaneswalkers = effect.attackPlaneswalkers;
    plan.owner = effect.owner;
    plan.atEot = effect.atEot;
    plan.atEotCondition = effect.endStepCondition;
    plan.rememberTokens = effect.rememberTokens;
    plan.rememberSource = effect.rememberSource;
    if ((effect.chosenType || effect.chosenColor) && !countersHandled) {
        return QStringLiteral("Token of the chosen type or colour is not resolved by this action yet");
    }
    plan.chosenType = effect.chosenType;
    plan.chosenColor = effect.chosenColor;
    if (effect.addTriggersFromExiled && !countersHandled) {
        return QStringLiteral("Token with another card's triggers is not resolved by this action yet");
    }
    if (effect.rememberExiled && !countersHandled) {
        return QStringLiteral("Token that remembers the cards its cost exiled is not resolved by this action yet");
    }
    plan.addTriggersFromExiled = effect.addTriggersFromExiled;
    plan.rememberExiled = effect.rememberExiled;
    plan.pumpKeywords = effect.pumpKeywords;
    plan.pumpUntilEndOfTurn = effect.pumpUntilEndOfTurn;
    // TOKEN-COUNTERS: only the resolver's own Token step puts counters on the tokens it makes; every other maker
    // refuses rather than dropping them.
    if (!effect.counterType.isEmpty()) {
        if (!countersHandled) {
            return QStringLiteral("Token with counters is not resolved by this action yet");
        }
        if (!effect.counterAmountExpr.isEmpty()) {
            int computed = 0;
            if (!ctx || !amountOf(link, QStringLiteral("WithCountersAmount"), *ctx, &computed)) {
                return QStringLiteral("Token with a computed counter amount is not resolved by the server yet");
            }
            effect.counterAmount = qMax(0, computed);
        }
        plan.counterType = effect.counterType;
        plan.counterAmount = effect.counterAmount;
    }
    if (!effect.amountExpr.isEmpty()) {
        int computed = 0;
        if (!ctx || !amountOf(link, QStringLiteral("TokenAmount"), *ctx, &computed)) {
            const bool missingXPaid = ctx && ctx->svars &&
                                      ctx->svars->value(effect.amountExpr).contains(QLatin1String("Count$xPaid")) &&
                                      (!ctx->spell || ctx->spell->getXPaid() < 0);
            if (missingXPaid) {
                return QStringLiteral(
                    "X was not paid through Pay Cost; use Pay Cost on the stack to set X or resolve this manually");
            }
            return QStringLiteral("Token with a computed amount is not resolved by the server yet");
        }
        effect.amount = qMax(0, computed); // a count below one makes no tokens
    }
    if (!effect.powerExpr.isEmpty() || !effect.toughnessExpr.isEmpty()) {
        // EXPR-COUNT-2: an X/X token. Worked out once, now, for every token this link makes (undo removes them).
        auto amount = [&](const QString &key, const QString &text, int *out) {
            bool ok = false;
            *out = text.trimmed().toInt(&ok);
            return ok || (ctx && amountOf(link, key, *ctx, out));
        };
        // A side the ability does not set stays the token script's printed number (`TokenPower$ X` alone: an X/1).
        // The script prints `*/1` for such a token, so each side is read on its own.
        int scriptPower = 0;
        int scriptToughness = 0;
        bool scriptHasPower = false;
        bool scriptHasToughness = false;
        if (effect.scripts.size() == 1) {
            const auto tokenScript = library.findToken(effect.scripts.first());
            if (tokenScript && !tokenScript->faces.isEmpty()) {
                const QString printed = tokenScript->faces.first().pt;
                scriptPower = printed.section(QLatin1Char('/'), 0, 0).trimmed().toInt(&scriptHasPower);
                scriptToughness = printed.section(QLatin1Char('/'), 1, 1).trimmed().toInt(&scriptHasToughness);
            }
        }
        int power = scriptPower;
        int toughness = scriptToughness;
        const bool powerOk = effect.powerExpr.isEmpty()
                                 ? scriptHasPower
                                 : amount(QStringLiteral("TokenPower"), effect.powerExpr, &power);
        // `TokenPower$ X | TokenToughness$ X` names one X: it is read once, so a random one is rolled once.
        const bool sameX = !effect.powerExpr.isEmpty() && effect.toughnessExpr == effect.powerExpr;
        if (sameX) {
            toughness = power;
        }
        const bool toughnessOk = sameX ? powerOk
                                 : effect.toughnessExpr.isEmpty()
                                     ? scriptHasToughness
                                     : amount(QStringLiteral("TokenToughness"), effect.toughnessExpr, &toughness);
        if (!powerOk || !toughnessOk) {
            return QStringLiteral("the token's power or toughness can't be worked out; create the tokens by hand");
        }
        plan.pt = QStringLiteral("%1/%2").arg(qMax(0, power)).arg(qMax(0, toughness));
    }
    for (const QString &name : effect.scripts) {
        if (effect.amount == 0) {
            break;
        }
        if (!library.findToken(name)) {
            return QStringLiteral("no token script '%1' on this server; create the tokens by hand").arg(name);
        }
        plan.tokens.append({name, effect.amount});
        plan.total += effect.amount;
        if (plan.total > MAX_TOKENS_PER_RESOLVE) {
            return QStringLiteral(
                       "this action would create %1 tokens, which exceeds the %2-token cap and must be resolved "
                       "manually")
                .arg(plan.total)
                .arg(MAX_TOKENS_PER_RESOLVE);
        }
    }
    return {};
}

/// True when @p trigger is an index into the permanent's own `T:` lines (the only trigger offers counted for
/// `Count$ResolvedThisTurn`), rather than a Saga/TypeCycling/Ward/immediate/granted/attack-cost/effect sentinel.
static bool isPrintedTriggerOffer(int trigger)
{
    return trigger >= 0 && !rules::isSagaOffer(trigger) && !rules::isTypeCyclingOffer(trigger) &&
           !rules::isWardOffer(trigger) && trigger != rules::kImmediateTriggerOffer &&
           trigger != rules::kGrantedTriggerOffer && trigger != rules::kAttackCostOffer &&
           !rules::isEffectTriggerOffer(trigger);
}

/// The cards recorded as exiled with @p host (EXILED-WITH EffectStatic entries), as facts, for `ExiledWith$...`
/// counts. Unset when nothing is recorded: "none" and "not recorded" can't be told apart, so the count stays manual.
static std::optional<QList<rules::CardFacts>> exiledWithFacts(const EffectPlanContext &ctx, const Server_Card *host)
{
    if (!ctx.game || !host || !ctx.library) {
        return std::nullopt;
    }
    const QList<EffectStatic> entries = ctx.game->getEffectStatics();
    // The host's id and zone-change count: while it is on a battlefield those of the object the resolving ability came
    // from, else those of the last object it was that exiled a card.
    int hostId = host->getZone() && host->getZone()->getName() == QLatin1String(ZoneNames::TABLE) ? host->getId() : -1;
    int hostChanges = hostId >= 0 ? effectsupport::zoneChangesAsSource(ctx.spell, host) : -1;
    if (hostId < 0) {
        serverrules::lastExilingObject(entries, host, hostId, hostChanges);
    }
    QList<rules::CardFacts> out;
    for (const EffectStatic &entry : entries) {
        if (!entry.exiledWith || entry.remembered.isEmpty() || entry.sourceCard != host) {
            continue;
        }
        const bool sameObject = hostChanges >= 0 && entry.sourceZoneChanges >= 0
                                    ? entry.sourceZoneChanges == hostChanges
                                    : entry.sourceCardId == hostId;
        if (!sameObject || !serverrules::rememberedObjectPresent(ctx.game, entry.remembered.first())) {
            continue;
        }
        Server_Card *card = serverrules::rememberedCard(ctx.game, entry.remembered.first());
        if (!card) {
            continue;
        }
        rules::CardFacts facts =
            serverrules::factsOf(*ctx.library, card, card->getZone() && card->getZone()->getPlayer() == ctx.caster);
        out.append(facts);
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
static rules::BoardView boardFor(const EffectPlanContext &ctx,
                                 bool listLibrary,
                                 bool listExiledWith = false,
                                 int *unsure = nullptr,
                                 bool placeUnsure = false,
                                 const Server_Player *readableHand = nullptr)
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
                if (!ctx.isLeaving(card)) {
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
        board.yourTurn = ctx.game->getActivePlayer() == ctx.caster->getPlayerId();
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
            if (objects.at(i).card == source && facts.at(i).countersKnown) {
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
                face->triggers[offered].param(QStringLiteral("ValidCard")).trimmed() == QLatin1String("Card.Self")) {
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
    // Count$ResolvedThisTurn: the resolutions already counted on the source (resolveSpell), plus this one. Only the
    // permanent's own activated abilities and `T:` triggers are counted; granted/effect/Saga/Ward/etc. offers stay
    // unset so `Count$ResolvedThisTurn` stays manual instead of reading a wrong or colliding count.
    if (ctx.spell && ctx.game && ctx.spell->getOfferedTriggerSource()) {
        const int ability = ctx.spell->getOfferedAbility();
        const int trigger = ctx.spell->getOfferedTrigger();
        int key = -1;
        if (ability >= 0) {
            if (ability != rules::kGrantedAbilityOffer) {
                key = rules::TriggerSpec::resolvedAbilityKey(ability);
            }
        } else if (isPrintedTriggerOffer(trigger)) {
            const rules::CardFace *sourceFace =
                ctx.library ? serverrules::faceOf(*ctx.library, ctx.spell->getOfferedTriggerSource()) : nullptr;
            key = rules::TriggerSpec::resolvedKey(
                sourceFace ? rules::TriggerSpec::resolvedCountIndex(sourceFace->triggers, trigger) : trigger);
        }
        if (key >= 0) {
            board.resolvedThisTurn =
                ctx.spell->getOfferedTriggerSource()->getActivationCount(key, ctx.game->getTurnEpoch()) + 1;
        }
    }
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
            board.yourTurns = ctx.game->getTurnsTaken(ctx.caster->getPlayerId());
            // The two main phases are 3 and 9 (see Server_Game's turn flow).
            const int phase = ctx.game->getActivePhase();
            board.inOwnMainPhase =
                ctx.game->getActivePlayer() == ctx.caster->getPlayerId() && (phase == 3 || phase == 9);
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

static const QMap<QString, QString> *svarsOf(const EffectPlanContext &ctx)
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
    // T8-599 SELF-COUNT-CAP: `ChangeZone | ChangeNum$ All` takes every card the pick offers. The zone handlers cap
    // the pick at this number, so a count larger than any pool means "no cap".
    if (link.api == QLatin1String("ChangeZone") && key == QLatin1String("ChangeNum") &&
        link.param(key).trimmed() == QLatin1String("All")) {
        if (out) {
            *out = std::numeric_limits<int>::max();
        }
        return true;
    }
    return evalAmount(link.param(key, fallback), ctx, out);
}

/// The card's owner. A card that moved to another player's zone carries an "Owner: name" line in its
/// annotation (see Server_AbstractPlayer::onCardBeingMoved); otherwise the battlefield's player owns it.
/// Returns nullptr when the annotation names nobody in the game.
static Server_Player *ownerOf(Server_Game *game, const Server_Card *card, Server_Player *battlefield)
{
    static const QRegularExpression ownerRegex{QStringLiteral("Owner: ?([^\n]+)")};
    const QRegularExpressionMatch match = ownerRegex.match(card->getAnnotation());
    if (!match.hasMatch()) {
        return battlefield;
    }
    const QString name = match.captured(1).trimmed();
    for (Server_AbstractPlayer *p : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(p);
        if (player && player->getUserInfo() &&
            QString::compare(QString::fromStdString(player->getUserInfo()->name()), name, Qt::CaseInsensitive) == 0) {
            return player;
        }
    }
    return nullptr;
}

Server_Player *cardOwner(Server_Game *game, const Server_Card *card, Server_Player *battlefield)
{
    return card && game ? ownerOf(game, card, battlefield) : battlefield;
}

/// Finds the owner of @p permanent on @p battlefield and checks that it can go to one of the owner's
/// zones. Returns the reason it can't, or an empty string.
QString findOwner(Server_Game *game, const Server_Card *permanent, Server_Player *battlefield, Server_Player *&owner)
{
    owner = ownerOf(game, permanent, battlefield);
    if (!owner) {
        return QStringLiteral("can't find the owner of %1 named in its annotation").arg(nameOf(permanent));
    }
    if (owner->getConceded()) {
        return QStringLiteral("the owner of %1 has left the game; remove it by hand").arg(nameOf(permanent));
    }
    // A stolen permanent that is attached or has attachments is left to the players.
    if (owner != battlefield && (permanent->getParentCard() || !permanent->getAttachedCards().isEmpty())) {
        return QStringLiteral("%1 is attached or has attachments; resolve it by hand").arg(nameOf(permanent));
    }
    return {};
}

Server_Card *cardInZone(const Server_CardZone *zone, int id)
{
    if (!zone || id < 0) {
        return nullptr;
    }
    for (Server_Card *card : zone->getCards()) {
        if (card && card->getId() == id) {
            return card;
        }
    }
    return nullptr;
}

QString cardOptionKey(const Server_Card *card)
{
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    return QStringLiteral("p%1c%2")
        .arg(zone && zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1)
        .arg(card ? card->getId() : -1);
}

Server_Card *cardOfOptionKey(Server_Game *game, const QString &key, const QString &zoneName)
{
    const int split = key.indexOf(QLatin1Char('c'));
    if (!key.startsWith(QLatin1Char('p')) || split < 0) {
        return nullptr;
    }
    bool playerOk = false;
    bool cardOk = false;
    const int playerId = key.mid(1, split - 1).toInt(&playerOk);
    const int cardId = key.mid(split + 1).toInt(&cardOk);
    Server_Player *holder = playerOk && cardOk ? findLivePlayer(game, playerId) : nullptr;
    Server_CardZone *zone = holder ? holder->getZones().value(zoneName) : nullptr;
    return zone ? zone->getCard(cardId) : nullptr;
}

Response::ResponseCode moveCards(GameEventStorage &ges,
                                 Server_Player *mover,
                                 Server_CardZone *from,
                                 const QList<Server_Card *> &cards,
                                 Server_CardZone *to,
                                 int x,
                                 const QString &activeFace)
{
    QList<CardToMove *> moves;
    for (const Server_Card *card : cards) {
        auto *move = new CardToMove;
        move->set_card_id(card->getId());
        if (!activeFace.isEmpty()) {
            move->set_active_face(activeFace.toStdString());
        }
        moves.append(move);
    }
    // onto the battlefield the server picks each card's row from its types
    const bool toTable = to->getName() == QLatin1String(ZoneNames::TABLE);
    const Response::ResponseCode result = mutators::moveCard(
        mover, ges, from, QList<const CardToMove *>(moves.cbegin(), moves.cend()), to, x, toTable ? kAutoTableRow : 0);
    qDeleteAll(moves);
    return result;
}

Response::ResponseCode leaveBattlefield(GameEventStorage &ges,
                                        Server_Player *holder,
                                        Server_Player *owner,
                                        const QList<Server_Card *> &cards,
                                        const QString &destination,
                                        int x)
{
    const Server_AbstractPlayer::CrossOwnerMoves cross(owner);
    return moveCards(ges, owner, holder->getZones().value(ZoneNames::TABLE), cards,
                     owner->getZones().value(destination), x);
}

ResolveSnapshotCard
snapshotCard(const Server_Card *card, int controllerId, int ownerId, const QString &destinationZone, int destinationX)
{
    ResolveSnapshotCard snap;
    snap.playerId = controllerId;
    snap.ownerId = ownerId;
    snap.cardId = card->getId();
    snap.movedCardId = card->getId();
    snap.destinationZone = destinationZone;
    snap.destinationX = destinationX;
    snap.wasToken = card->getDestroyOnZoneChange();
    snap.tokenObject = snap.wasToken ? card : nullptr;
    snap.tokenSerial = snap.wasToken ? card->getSerial() : 0;
    if (card->isOfferedTrigger()) {
        snap.offeredTrigger = card->getOfferedTrigger();
        snap.offeredTriggerSvar = card->getOfferedTriggerSvar();
        snap.offeredEvent = card->getOfferedEvent();
        snap.spawnerEvent = card->getSpawnerEvent();
        snap.spawnerEventSet = card->hasSpawnerEvent();
        snap.offeredAbility = card->getOfferedAbility();
        snap.offeredCantCopy = card->getOfferedCantCopy();
        if (const Server_Card *source = card->getOfferedTriggerSource()) {
            snap.offeredTriggerSourceId = source->getId();
            if (source->getZone() && source->getZone()->getPlayer()) {
                snap.offeredTriggerSourcePlayerId = source->getZone()->getPlayer()->getPlayerId();
                if (source->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
                    snap.offeredTriggerSourceZone = source->getZone()->getName();
                }
            }
        }
    }
    snap.rules = card->snapshotRules();
    // Internal undo snapshot: it restores the hidden face-down card itself, never shown as a public identity.
    const QString snapshotName = card->getName();
    snap.name = snapshotName;
    snap.activeFace = card->getActiveFace();
    snap.providerId = card->getProviderId();
    snap.x = card->getX();
    snap.y = card->getY();
    snap.faceDown = card->getFaceDown();
    snap.tapped = card->getTapped();
    snap.attacking = card->getAttacking();
    snap.doesntUntap = card->getDoesntUntap();
    snap.damage = card->getDamage();
    snap.summoningSick = card->getSummoningSick();
    snap.color = card->getColor();
    snap.pt = card->getPT();
    snap.basePT = card->getBasePT();
    snap.ptOverride = card->getPtOverride();
    snap.manualPowerDelta = card->getManualPowerDelta();
    snap.manualToughnessDelta = card->getManualToughnessDelta();
    snap.annotation = card->getAnnotation();
    snap.counters = card->getCounters();
    snap.counterTypes = card->getCounterTypes();
    snap.tokenScript = card->getTokenScript();
    snap.tokenTypes = card->getTokenTypes();
    if (Server_Card *parent = card->getParentCard()) {
        if (parent->getZone() && parent->getZone()->getPlayer()) {
            snap.attachPlayerId = parent->getZone()->getPlayer()->getPlayerId();
            snap.attachZone = parent->getZone()->getName();
            snap.attachCardId = parent->getId();
        }
    }
    const Server_CardZone *zone = card->getZone();
    if (zone && zone->getName() == QLatin1String(ZoneNames::TABLE) && zone->getPlayer()) {
        QList<ControlEffect> kept;
        for (const ControlEffect &entry : zone->getPlayer()->getGame()->getControlEffects()) {
            // An Aura's own control static is worked out again from the board.
            if (entry.kind != ControlEffect::Kind::StaticAura && entry.subject == card &&
                entry.subjectZoneChanges == card->getZoneChanges()) {
                kept.append(entry);
            }
        }
        if (!kept.isEmpty()) {
            snap.controlEffects = std::make_shared<const QList<ControlEffect>>(kept);
            snap.controlNextMoment = zone->getPlayer()->getGame()->controlNextMoment();
        }
        snap.combatPlace = combat::placeOf(zone->getPlayer()->getGame(), controllerId, card);
        snap.leftEffects = zone->getPlayer()->getGame()->effectsLeavingWith(card, controllerId);
    }
    return snap;
}

void restoreCardState(Server_Player *owner,
                      const QString &zoneName,
                      Server_Card *card,
                      const ResolveSnapshotCard &snap,
                      GameEventStorage &ges)
{
    if (!card) {
        return;
    }
    const int ownerId = owner->getPlayerId();
    const int cardId = card->getId();
    // KW-MUTATE: the leave this undo takes back split a merged permanent; the components still in that zone merge back.
    if (zoneName == ZoneNames::TABLE && card->departedMerge.hostChanges >= 0) {
        const Server_Card::DepartedMerge record = card->departedMerge;
        card->departedMerge = {};
        Server_AbstractPlayer *taker = owner->getGame() ? owner->getGame()->getPlayer(record.ownerId) : nullptr;
        Server_CardZone *zone = taker ? taker->getZones().value(record.zone) : nullptr;
        QList<Server_Card *> components;
        for (int id : record.newIds) {
            // A hidden zone (the library) reads getCard's argument as a position, so find the card by its id.
            Server_Card *component = nullptr;
            if (zone) {
                for (Server_Card *candidate : zone->getCards()) {
                    if (candidate->getId() == id) {
                        component = candidate;
                        break;
                    }
                }
            }
            if (!component) {
                components.clear();
                break;
            }
            components.append(component);
        }
        if (card->getZoneChanges() == record.hostChanges + 1 && !components.isEmpty() &&
            components.size() == record.newIds.size()) {
            for (int i = 0; i < components.size(); ++i) {
                Server_Card *component = components.at(i);
                zone->removeCard(component);
                Event_DestroyCard destroyed;
                destroyed.set_zone_name(zone->getName().toStdString());
                destroyed.set_card_id(static_cast<google::protobuf::uint32>(component->getId()));
                ges.enqueueGameEvent(destroyed, taker->getPlayerId());
                component->setId(record.oldIds.at(i));
                card->appendMergedCard(component);
            }
            card->setMergedTop(record.oldTop);
        }
    }
    // The whole rules state (monstrous, chosen type/colour/cards, imprinted cards, ETB flags...) except the fields
    // re-sent below as attribute events. Clients see the chosen/copy summary through the annotation re-sent below.
    card->restoreRules(snap.rules);
    if (zoneName == ZoneNames::TABLE) {
        // Entering the battlefield made the P/T the card was sent with its base; put the real base back.
        card->setBasePT(snap.basePT);
        card->setPtOverride(snap.ptOverride);
        card->setManualPtDelta(snap.manualPowerDelta, snap.manualToughnessDelta);
    }
    if (!snap.activeFace.isEmpty() && card->getActiveFace() != snap.activeFace) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrActiveFace, snap.activeFace);
        // setActiveFace restamps when the face changes on TABLE; restore the pre-leave timestamp.
        card->setTimestamp(snap.rules.timestamp);
    }
    if (snap.tapped && !card->getTapped()) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrTapped, QStringLiteral("1"));
    }
    if (snap.attacking && !card->getAttacking()) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrAttacking, QStringLiteral("1"));
    }
    if (snap.doesntUntap && !card->getDoesntUntap()) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrDoesntUntap, QStringLiteral("1"));
    }
    if (zoneName == ZoneNames::TABLE && card->getSummoningSick() != snap.summoningSick) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrSummoningSick,
                                 snap.summoningSick ? QStringLiteral("1") : QStringLiteral("0"));
    }
    if (snap.damage > 0 && card->getDamage() != snap.damage) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrDamage, QString::number(snap.damage));
    }
    if (!snap.annotation.isEmpty() && card->getAnnotation() != snap.annotation) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrAnnotation, snap.annotation);
    }
    if (!snap.pt.isEmpty() && card->getPT() != snap.pt) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrPT, snap.pt);
    }
    if (!snap.color.isEmpty() && card->getColor() != snap.color) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrColor, snap.color);
    }
    ResponseContainer rc(0);
    for (auto it = snap.counters.cbegin(); it != snap.counters.cend(); ++it) {
        if (it.value() == 0) {
            continue;
        }
        if (const QString type = snap.counterTypes.value(it.key()); !type.isEmpty()) {
            // Restore under the original id as well as the type, so ids stay stable across undo.
            Event_SetCardCounter event;
            event.set_zone_name(zoneName.toStdString());
            event.set_card_id(cardId);
            if (card->setCounterWithType(it.key(), type, it.value(), &event)) {
                ges.enqueueGameEvent(event, ownerId);
            }
            continue;
        }
        Command_SetCardCounter cmd;
        cmd.set_zone(zoneName.toStdString());
        cmd.set_card_id(cardId);
        cmd.set_counter_id(it.key());
        cmd.set_counter_value(it.value());
        owner->cmdSetCardCounter(cmd, rc, ges);
    }
}

void restoreMovedCardId(Server_Game *game, Server_Card *card, const Server_CardZone *origin, int fromId)
{
    if (!card || !origin || fromId < 0 || card->getZone() != origin || card->getId() == fromId) {
        return;
    }
    const int movedId = card->getId();
    card->setId(fromId);
    if (game) {
        if (origin->getName() == QLatin1String(ZoneNames::STACK) && origin->getPlayer()) {
            game->renameStackCard(origin->getPlayer()->getPlayerId(), movedId, fromId);
        }
        game->markRewindResync();
    }
}

Server_Card *
recreateToken(Server_Player *owner, const QString &zoneName, const ResolveSnapshotCard &snap, GameEventStorage &ges)
{
    Server_CardZone *zone = owner->getZones().value(zoneName);
    if (!zone) {
        return nullptr;
    }
    QSet<int> beforeIds;
    for (const Server_Card *c : zone->getCards()) {
        beforeIds.insert(c->getId());
    }
    Command_CreateToken cmd;
    cmd.set_zone(zoneName.toStdString());
    cmd.set_card_name(snap.name.toStdString());
    cmd.set_card_provider_id(snap.providerId.toStdString());
    cmd.set_color(snap.color.toStdString());
    cmd.set_pt((snap.basePT.isEmpty() ? snap.pt : snap.basePT).toStdString());
    cmd.set_annotation(snap.annotation.toStdString());
    cmd.set_destroy_on_zone_change(true);
    cmd.set_face_down(snap.faceDown);
    cmd.set_x(snap.x);
    cmd.set_y(snap.y);
    // An ability token on the stack comes back marked before its create event goes out.
    Server_Card *markSource = nullptr;
    if (snap.offeredTrigger >= 0 || snap.offeredAbility >= 0) {
        if (Server_Player *sourceController = findLivePlayer(owner->getGame(), snap.offeredTriggerSourcePlayerId)) {
            const QString sourceZone = snap.offeredTriggerSourceZone.isEmpty() ? QString::fromLatin1(ZoneNames::TABLE)
                                                                               : snap.offeredTriggerSourceZone;
            if (Server_CardZone *table = sourceController->getZones().value(sourceZone)) {
                markSource = table->getCard(snap.offeredTriggerSourceId);
            }
        }
        // With the source as it was then, so the create event doesn't take a later face-down card for the same one.
        owner->setNextTokenMark(AbilityTokenMark{markSource, snap.offeredAbility >= 0 ? snap.offeredAbility : -1,
                                                 snap.offeredAbility >= 0 ? -1 : snap.offeredTrigger, nullptr,
                                                 snap.rules.offeredSourceZoneChanges, snap.rules.offeredSourceSerial});
    }
    ResponseContainer rc(0);
    // Back under the id and on the slot it had.
    owner->setNextTokenId(snap.cardId);
    Server_CardZone::ExactPlacementScope exact(zone);
    const Response::ResponseCode created = owner->cmdCreateToken(cmd, rc, ges);
    owner->setNextTokenId(-1);
    owner->setNextTokenMark(AbilityTokenMark());
    if (created != Response::RespOk) {
        return nullptr;
    }
    for (Server_Card *c : zone->getCards()) {
        if (!beforeIds.contains(c->getId())) {
            // Undo brings the same game object back: the new Server_Card takes over the old object's serial.
            c->adoptSerial(snap.tokenSerial);
            c->setTokenScript(snap.tokenScript);
            c->setTokenTypes(snap.tokenTypes);
            c->restoreRules(snap.rules);
            if (snap.offeredTrigger >= 0 || snap.offeredAbility >= 0) {
                c->setOfferedCantCopy(snap.offeredCantCopy);
                Server_Card *source = markSource;
                if (snap.offeredAbility >= 0) {
                    c->setOfferedAbility(snap.offeredAbility, source, true);
                    // A granted ability keeps the line it runs (grantedAbilityLineOf) in the svar slot.
                    c->setOfferedTriggerSvar(snap.offeredTriggerSvar);
                } else {
                    c->setOfferedTrigger(snap.offeredTrigger, source, true);
                    c->setOfferedTriggerSvar(snap.offeredTriggerSvar);
                    c->setOfferedEvent(snap.offeredEvent);
                    if (snap.spawnerEventSet) {
                        c->setSpawnerEvent(snap.spawnerEvent);
                    }
                }
            }
            return c;
        }
    }
    return nullptr;
}

/// Forge's name for one of our zones, for matching `Origin$` / `Destination$`.
void imprintMadeTokens(Server_Card *source, const QList<Server_Card *> &tokens, ResolveUndoStep &undoStep)
{
    if (!source || tokens.isEmpty() || !source->getZone() ||
        source->getZone()->getName() != QLatin1String(ZoneNames::TABLE) || !source->getZone()->getPlayer()) {
        return;
    }
    const QList<Server_Card *> earlier = source->getImprintedCards();
    QList<Server_Card *> imprinted = earlier;
    QVariantList imprintedIds;
    for (Server_Card *token : tokens) {
        if (token && !imprinted.contains(token)) {
            imprinted.append(token);
            imprintedIds.append(token->getId());
        }
    }
    if (imprintedIds.isEmpty()) {
        return;
    }
    QVariantList earlierPlayerIds;
    QVariantList earlierCardIds;
    for (Server_Card *each : earlier) {
        if (each->getZone() && each->getZone()->getPlayer()) {
            earlierPlayerIds.append(each->getZone()->getPlayer()->getPlayerId());
            earlierCardIds.append(each->getId());
        }
    }
    source->setImprintedCards(imprinted);
    undoStep.data.insert(QStringLiteral("imprintEarlierPlayerIds"), earlierPlayerIds);
    undoStep.data.insert(QStringLiteral("imprintEarlierCardIds"), earlierCardIds);
    undoStep.data.insert(QStringLiteral("imprintSourcePlayerId"), source->getZone()->getPlayer()->getPlayerId());
    undoStep.data.insert(QStringLiteral("imprintSourceId"), source->getId());
    undoStep.data.insert(QStringLiteral("imprintTokenIds"), imprintedIds);
}

QString forgeZone(const QString &zone)
{
    return rules::forgeWordOf(zone);
}

namespace
{
/// S5a: whether the `CheckSVar$` / `SVarCompare$` gate of a CantPreventDamage static holds now, measured from
/// @p holder's side of the table (the spell itself for an `EffectZone$ Stack` line). An undecidable gate does not
/// apply the static: prevention stays on.
bool cantPreventConditionHolds(Server_Game *game,
                               const rules::CardScriptLibrary &library,
                               const rules::CantPreventStatic &spec,
                               const rules::CardFace *face,
                               const Server_Card *holder,
                               Server_Player *controller)
{
    if (!spec.condition.conditional) {
        return true;
    }
    if (!face || !controller) {
        return false;
    }
    const QList<Server_Player *> live = serverrules::livePlayers(game);
    rules::BoardView board =
        serverrules::buildBoard(live, library, controller, holder, serverrules::anyTypeChangingStatic(live, library));
    board.yourTurn = game->getActivePlayer() == controller->getPlayerId();
    if (const Server_Counter *life = controller->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
        board.yourLife = life->getCount(); // buildBoard leaves it to the caller
    }
    if (holder && holder->getZone() && holder->getZone()->getName() == QLatin1String(ZoneNames::STACK)) {
        board.xPaid = holder->getXPaid(); // a spell's X, read by `Count$xPaid`
    }
    return spec.condition.evaluate(spec.condition.measure(board, face->svars)) == rules::Match::Yes;
}

/// CANT-PREVENT: whether a CantPreventDamage static on the battlefield or in a resolved Effect passes @p covers, which
/// gets the static, the permanent carrying it (null for an Effect's), its controller and the Effect (null for a
/// permanent's or a spell's own line).
template <typename Covers>
bool anyCantPrevent(Server_Game *game, const rules::CardScriptLibrary &library, const Covers &covers)
{
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(each);
        if (!player || player->getConceded()) {
            continue;
        }
        for (const Server_Card *holder : serverrules::permanentsOf(player)) {
            const rules::CardFace *face = holder->getFaceDown() ? nullptr : faceOf(library, holder);
            for (const rules::ScriptAbility &line : face ? face->statics : QList<rules::ScriptAbility>()) {
                const rules::CantPreventStatic spec = rules::CantPreventStatic::parse(line, &face->svars);
                if (!spec.supported() || spec.stackOnly || spec.affectedRemembered ||
                    !cantPreventConditionHolds(game, library, spec, face, holder, player)) {
                    continue;
                }
                if (covers(spec, holder, player, nullptr)) {
                    return true;
                }
            }
        }
    }
    for (const serverrules::EffectStaticSource &effect : serverrules::effectStaticSources(game, library)) {
        const rules::CantPreventStatic spec =
            rules::CantPreventStatic::parse(effect.ability, effect.face ? &effect.face->svars : nullptr);
        if (!spec.supported() || spec.stackOnly ||
            !cantPreventConditionHolds(game, library, spec, effect.face, nullptr, effect.controller)) {
            continue;
        }
        if (covers(spec, nullptr, effect.controller, &effect)) {
            return true;
        }
    }
    // S5a: a spell's own line on the stack (`ValidSource$ Spell.Self | EffectZone$ Stack`): its damage can't be
    // prevented while it resolves.
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(each);
        const Server_CardZone *stack =
            (player && !player->getConceded()) ? player->getZones().value(ZoneNames::STACK) : nullptr;
        for (const Server_Card *spell : stack ? stack->getCards() : QList<Server_Card *>()) {
            if (spell->getFaceDown() || spell->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, spell);
            for (const rules::ScriptAbility &line : face ? face->statics : QList<rules::ScriptAbility>()) {
                const rules::CantPreventStatic spec = rules::CantPreventStatic::parse(line, &face->svars);
                if (!spec.supported() || !spec.stackOnly ||
                    !cantPreventConditionHolds(game, library, spec, face, spell, player)) {
                    continue;
                }
                if (covers(spec, spell, player, nullptr)) {
                    return true;
                }
            }
        }
    }
    return false;
}

/// CANT-PREVENT: the Effect of the spell @p card on the stack that stops prevention before the spell deals its own
/// damage, whatever its condition; null when there is none.
const rules::ScriptAbility *ownPreventionStopper(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!zone || zone->getName() != QLatin1String(ZoneNames::STACK) || card->isOfferedTrigger()) {
        return nullptr;
    }
    const rules::CardFace *face = serverrules::printedFaceOf(library, card);
    return face ? rules::preventionStopper(*face) : nullptr;
}

/// CANT-PREVENT: whether the Charm spell @p card on the stack has a mode (the chosen ones, once picked) whose Effect
/// stops all prevention before the damage of a mode that follows it.
bool charmModeStopsOnStack(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!zone || zone->getName() != QLatin1String(ZoneNames::STACK) || card->isOfferedTrigger()) {
        return false;
    }
    const rules::CardFace *face = serverrules::printedFaceOf(library, card);
    return face && rules::charmModeStopsPrevention(*face, card->getCastModesChosen() ? &card->getCastModes() : nullptr);
}

/// Whether ownPreventionStopper() applies as the spell resolves now: its condition is measured as the resolver does.
bool stopsPreventionItself(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const rules::ScriptAbility *link = ownPreventionStopper(library, card);
    if (!link) {
        return false;
    }
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.library = &library;
    ctx.spell = const_cast<Server_Card *>(card);
    ctx.caster = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
    for (auto *participant : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(participant);
        if (player && !player->getConceded()) {
            ctx.players.append(player);
        }
    }
    return linkgate::check({*link}, 0, ctx).isEmpty();
}

/// A "prevent that damage and put that many counters on it" line, as opposed to "put that many counters instead".
bool preventsIntoCounters(const rules::ReplacementSpec &spec, const rules::ScriptAbility &line)
{
    return spec.kind == rules::ReplacementSpec::DamageAmountLine &&
           spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::ToCounters &&
           (line.param(QStringLiteral("PreventionEffect")).trimmed() == QLatin1String("True") ||
            line.param(QStringLiteral("Prevent")).trimmed() == QLatin1String("True"));
}

/// UNPREVENTABLE-EFFECTS: a "prevent that damage and put that many counters" line (`AlwaysReplace$ True`) puts them
/// even when the damage can't be prevented (CR 615.12: the additional effects still happen); the "for each 1 damage
/// prevented this way" form lacks it, and 0 damage was prevented then.
bool countersEvenIfUnpreventable(const rules::ScriptAbility &line)
{
    return line.param(QStringLiteral("AlwaysReplace")).trimmed() == QLatin1String("True");
}

/// The spell selectors of a "can't be countered" line against @p spell: `ValidCard$` ANDed with any `ValidSA$`
/// alternative, judged from @p controller's side ("You"). @p remembered is the Effect's remembered cards for a
/// `Card.IsRemembered` subject (null when the holder keeps none). Yes/No/Unknown, like any selector.
rules::Match counterSelectorsHold(const rules::CardScriptLibrary &library,
                                  const rules::ReplacementSpec::CounterGrant &grant,
                                  const Server_Player *controller,
                                  const Server_Card *spell,
                                  const QList<const Server_Card *> *remembered)
{
    if (!spell || spell->getFaceDown()) {
        return rules::Match::No;
    }
    const bool mine = spell->getZone() && spell->getZone()->getPlayer() == controller;
    rules::CardFacts facts = serverrules::factsOf(library, spell, mine);
    if (remembered) {
        facts.rememberedKnown = true;
        facts.isRemembered = remembered->contains(spell);
    }
    bool anySpell = false;
    bool unknownSpell = false;
    for (const rules::ValidSelector &selector : grant.spells) {
        const rules::Match m = selector.matches(facts);
        anySpell = anySpell || m == rules::Match::Yes;
        unknownSpell = unknownSpell || m == rules::Match::Unknown;
    }
    if (!anySpell) {
        return unknownSpell ? rules::Match::Unknown : rules::Match::No;
    }
    if (!grant.hasValidCard) {
        return rules::Match::Yes;
    }
    return grant.validCard.matches(facts);
}

/// A "can't be countered" line's condition, judged when the counter resolves (CR 101.2) from @p controller's side
/// of the table. Yes when it holds, No when it certainly does not, Unknown when a count can't be read.
rules::Match counterConditionHolds(Server_Game *game,
                                   const rules::CardScriptLibrary &library,
                                   const rules::StaticCondition &condition,
                                   Server_Player *controller,
                                   const rules::CardFace *face,
                                   const Server_Card *holder,
                                   const Server_Card *spell)
{
    if (!condition.conditional) {
        return rules::Match::Yes;
    }
    if (!game || !controller || !face) {
        return rules::Match::Unknown;
    }
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.library = &library;
    ctx.caster = controller;
    ctx.spell = const_cast<Server_Card *>(spell);
    ctx.sourcePermanent = const_cast<Server_Card *>(holder);
    for (Server_AbstractPlayer *participant : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(participant);
        if (player && !player->getConceded()) {
            ctx.players.append(player);
        }
    }
    const rules::BoardView board = boardFor(ctx, false);
    return condition.evaluate(condition.measure(board, face->svars));
}

/// `ValidCause$`: whether the countering spell @p cause is covered, judged from @p controller's side. Unknown when
/// the cause is unknown or not readable as a spell.
rules::Match counterCauseHolds(const rules::CardScriptLibrary &library,
                               const rules::ReplacementSpec::CounterGrant &grant,
                               const Server_Player *controller,
                               const Server_Card *cause)
{
    if (!grant.hasValidCause) {
        return rules::Match::Yes;
    }
    if (!cause || cause->isOfferedTrigger()) {
        return rules::Match::Unknown;
    }
    auto *causeController = cause->getZone() ? qobject_cast<Server_Player *>(cause->getZone()->getPlayer()) : nullptr;
    const rules::CardFacts facts = serverrules::factsOf(library, cause, causeController == controller);
    return grant.cause.matches(facts);
}

/// Judges one "can't be countered" line: its selectors (unless it is the spell's own line), its condition, then the
/// cause. @p holder is the permanent (or Effect source card) carrying the line, null for the spell's own line. Yes when
/// it covers @p spell, No when it certainly does not, Unknown when a part can't be read.
rules::Match counterShieldHolds(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const rules::ReplacementSpec &spec,
                                Server_Player *controller,
                                const rules::CardFace *face,
                                const Server_Card *holder,
                                const QList<const Server_Card *> *remembered,
                                const Server_Card *spell,
                                const Server_Card *cause)
{
    if (spec.kind != rules::ReplacementSpec::SelfCantBeCountered) {
        const rules::Match selectors = counterSelectorsHold(library, spec.counterGrant, controller, spell, remembered);
        if (selectors != rules::Match::Yes) {
            return selectors;
        }
    }
    const rules::Match condition =
        counterConditionHolds(game, library, spec.counterGrant.condition, controller, face, holder, spell);
    if (condition != rules::Match::Yes) {
        return condition;
    }
    return counterCauseHolds(library, spec.counterGrant, controller, cause);
}

rules::Match yesOrNo(bool value)
{
    return value ? rules::Match::Yes : rules::Match::No;
}

/// Whether the filters of @p spec, on @p holder and controlled by @p p, certainly leave the event alone. A damage line
/// is asked about each hit; when the caller names none it is only ruled out when it is about its own card and that
/// isn't @p affected.
bool filtersRuleOut(const rules::CardScriptLibrary &library,
                    const rules::ReplacementSpec &spec,
                    const Server_Player *p,
                    const Server_Card *holder,
                    const QString &holderZone,
                    const Server_Card *affected,
                    bool moves,
                    const EventSubject &subject)
{
    if (spec.events & rules::ReplacementSpec::DamageEvent) {
        if (subject.damage.isEmpty()) {
            return spec.selfOnly && (holderZone.isEmpty() || affected != holder);
        }
        return std::all_of(subject.damage.cbegin(), subject.damage.cend(), [&](const DamageParties &hit) {
            return damageLineRuledOut(library, spec, p, holder, holderZone, hit);
        });
    }
    rules::LineEvent event;
    event.phases = subject.phases;
    event.moves = moves || (spec.events & rules::ReplacementSpec::CounterEvent); // a spell or ability on the stack
    if (subject.player) {
        event.subject = rules::LineEvent::Subject::Player;
        event.subjectIsYours = yesOrNo(subject.player == p);
        return spec.filters.matches(holderZone, event) == rules::Match::No;
    }
    if (!affected) {
        event.subject = rules::LineEvent::Subject::Unnamed;
        return spec.filters.matches(holderZone, event) == rules::Match::No;
    }
    // An Effect's card is not on the battlefield, so it is no card the words can be about.
    const bool isHolder = affected == holder && !holderZone.isEmpty();
    const Server_Card *source = holderZone.isEmpty() ? nullptr : holder;
    event.subjectIsHolder = yesOrNo(isHolder);
    if (affected->getFaceDown()) {
        return spec.filters.matches(holderZone, event) == rules::Match::No; // what it is isn't known
    }
    const auto ruledOut = [&](bool yours) {
        return spec.filters.matches(holderZone, event, [&]() {
            return serverrules::factsOf(library, affected, yours, isHolder,
                                        source && source->getParentCard() == affected, source);
        }) == rules::Match::No;
    };
    const Server_CardZone *zone = affected->getZone();
    if (zone && zone->getName() == QLatin1String(ZoneNames::TABLE)) {
        return ruledOut(zone->getPlayer() == p);
    }
    // Who will control a card that enters, or whose card it is, isn't said here: both answers must be No.
    return ruledOut(true) && ruledOut(false);
}

/// The first face-up permanent whose replacement line blocks an automated move: one the server can't apply
/// and, when @p redirectsBlock, also a supported graveyard redirect (callers that can't apply a redirect refuse).
const Server_Card *firstBlocker(const rules::CardScriptLibrary &library,
                                const QList<Server_Player *> &players,
                                int events,
                                const Server_Card *affected,
                                const QString &origin,
                                const QString &destination,
                                bool redirectsBlock,
                                bool appliesPrevention = false,
                                bool appliesDamageAmount = false,
                                const Server_Card *cause = nullptr,
                                const EventSubject &subject = {})
{
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (!players.isEmpty() && players.first()->getGame()) {
        evalScope.emplace(players.first()->getGame(), library);
    }
    // UNPREVENTABLE-EFFECTS: a "prevent that damage and put that many counters" line puts them on damage that can't be
    // prevented, but the spell path's lethal-damage pass reads the displayed toughness without those counters, so a
    // creature that should live would die: that form stays manual here while some noncombat damage can't be
    // prevented. Which damage is meant isn't known here, so any such static counts. (The "for each 1 damage prevented"
    // form deals the damage and puts none, so it is applied.)
    std::optional<bool> preventionOff;
    const auto someDamageUnpreventable = [&]() {
        if (!preventionOff) {
            Server_Game *game = players.isEmpty() ? nullptr : players.first()->getGame();
            preventionOff = game && anyCantPrevent(game, library,
                                                   [](const rules::CantPreventStatic &spec, const Server_Card *,
                                                      const Server_Player *, const serverrules::EffectStaticSource *) {
                                                       return !spec.combatOnly;
                                                   });
            for (Server_Player *p : players) {
                const Server_CardZone *stack = p->getZones().value(ZoneNames::STACK);
                for (const Server_Card *spell : stack ? stack->getCards() : QList<Server_Card *>()) {
                    preventionOff =
                        *preventionOff || ownPreventionStopper(library, spell) || charmModeStopsOnStack(library, spell);
                }
            }
        }
        return *preventionOff;
    };
    // "This spell can't be countered": an automated Counter aimed at the spell itself refuses. Its condition is
    // judged now, as the counter resolves (CR 101.2): a line that certainly does not hold does not block.
    Server_Game *game = players.isEmpty() ? nullptr : players.first()->getGame();
    if ((events & rules::ReplacementSpec::CounterEvent) && affected && !affected->getFaceDown()) {
        if (const rules::CardFace *own = faceOf(library, affected)) {
            auto *spellController =
                qobject_cast<Server_Player *>(affected->getZone() ? affected->getZone()->getPlayer() : nullptr);
            for (const rules::ScriptAbility &r : own->replacements) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*own, r);
                if (spec.kind != rules::ReplacementSpec::SelfCantBeCountered) {
                    continue;
                }
                if (counterShieldHolds(game, library, spec, spellController, own, nullptr, nullptr, affected, cause) !=
                    rules::Match::No) {
                    return affected;
                }
            }
        }
    }
    const QString battlefield = QStringLiteral("Battlefield");
    const bool moves = (events & rules::ReplacementSpec::MoveEvent) && affected;
    const auto ruledOut = [&](const rules::ReplacementSpec &spec, const Server_Player *p, const Server_Card *holder,
                              const QString &holderZone) {
        return filtersRuleOut(library, spec, p, holder, holderZone, affected, moves, subject);
    };
    // C1-1: with a scope active, no replacement line anywhere in these events means neither scan below can block.
    // The check on `affected` above reads a card that may be off the battlefield, so it stays in front; the finality
    // check at the end stays behind.
    bool noReplacementForEvents = false;
    if (!players.isEmpty() && players.first()->getGame()) {
        if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(players.first()->getGame(), library)) {
            serverrules::ensureReplacementIndex(*cache);
            noReplacementForEvents = (events & cache->replacementEventsMask) == 0;
        }
    }
    for (Server_Player *p : noReplacementForEvents ? QList<Server_Player *>() : players) {
        for (const Server_Card *permanent : serverrules::permanentsOf(p)) {
            if (permanent->getFaceDown()) {
                continue;
            }
            const rules::CardFace *printed = serverrules::printedFaceOf(library, permanent);
            if (!printed || printed->replacements.isEmpty()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, permanent);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (appliesDamageAmount && (spec.events & events) && preventsIntoCounters(spec, r) &&
                    countersEvenIfUnpreventable(r) &&
                    (subject.damage.isEmpty() || !ruledOut(spec, p, permanent, battlefield)) &&
                    someDamageUnpreventable()) {
                    return permanent;
                }
                if ((events & rules::ReplacementSpec::CounterEvent) &&
                    spec.kind == rules::ReplacementSpec::GrantedCantBeCountered && affected &&
                    !affected->getFaceDown() && !affected->isOfferedTrigger() && affected->getZone() &&
                    affected->getZone()->getName() == QLatin1String(ZoneNames::STACK) &&
                    counterShieldHolds(game, library, spec, p, face, permanent, nullptr, affected, cause) !=
                        rules::Match::No) {
                    return permanent;
                }
                // T5B: a `Layer$ CantHappen` move restriction (cards can't enter from a graveyard, lands can't
                // enter, ...) refuses the automated move unless its selector certainly rejects the card.
                if (spec.kind == rules::ReplacementSpec::MovePreventionLine && affected && (spec.events & events) &&
                    spec.matchesMove(origin, destination) && !ruledOut(spec, p, permanent, battlefield)) {
                    return permanent;
                }
                const bool blocks =
                    spec.kind == rules::ReplacementSpec::Unsupported ||
                    // REPL-STUN: only the untap step enforces it; an automated removal of a stun counter refuses.
                    spec.kind == rules::ReplacementSpec::StunRemovalPrevention ||
                    (!appliesPrevention && spec.kind == rules::ReplacementSpec::DamagePrevention) ||
                    (!appliesDamageAmount && (spec.kind == rules::ReplacementSpec::DamageAmountLine ||
                                              spec.kind == rules::ReplacementSpec::DamageRedirectLine ||
                                              (spec.kind == rules::ReplacementSpec::DamageCounterRemovalLine &&
                                               !subject.appliesCounterRemoval))) ||
                    // C3b: only combat damage runs the body (damageBody); every other damage path refuses.
                    spec.kind == rules::ReplacementSpec::DamageBodyLine ||
                    (redirectsBlock &&
                     (spec.kind == rules::ReplacementSpec::GraveyardRedirect ||
                      (spec.kind == rules::ReplacementSpec::MoveBodyLine && !spec.moveBody.foundSearching)));
                if (blocks && (spec.events & events) && spec.matchesMove(origin, destination) &&
                    !ruledOut(spec, p, permanent, battlefield)) {
                    return permanent;
                }
            }
        }
    }
    if (!noReplacementForEvents && !players.isEmpty() && players.first()->getGame()) {
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(players.first()->getGame(), library)) {
            for (const rules::ScriptAbility &r : source.lines) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
                if ((events & rules::ReplacementSpec::CounterEvent) &&
                    (spec.kind == rules::ReplacementSpec::SelfCantBeCountered ||
                     spec.kind == rules::ReplacementSpec::GrantedCantBeCountered)) {
                    if (spec.selfOnly && affected != source.card) {
                        continue;
                    }
                    // A "can't be countered" line an Effect holds ("spells you control can't be countered this
                    // turn", or one that remembers the spell) is applied here: judged as the counter resolves, a
                    // certain No does not block, while a Yes (or a part that can't be read) refuses the counter.
                    if (counterShieldHolds(game, library, spec, source.controller, source.face, nullptr,
                                           &source.remembered, affected, cause) != rules::Match::No) {
                        return source.card;
                    }
                    continue;
                }
                if (spec.kind == rules::ReplacementSpec::MovePreventionLine && affected && (spec.events & events) &&
                    spec.matchesMove(origin, destination) && !ruledOut(spec, source.controller, source.card, {})) {
                    return source.card;
                }
                // FX-PREVENT: only DamagePrevention (when supported and appliesPrevention), GraveyardRedirect (for
                // moveVerdict), RememberedEntersWithCounters, EffectEnterCopyLine (applied by the pre-move enter
                // planning), CounterAmountLine (applied by forEachCounterLine) and Inert lines can avoid blocking from
                // an Effect; every other kind (amounts, tokens, draws, counters, ETB tap/untap, unsupported) is never
                // applied from an Effect and must refuse rather than being silently ignored.
                // RX3: a once-only line that sends the damage to a player is applied by damageRedirect, which the
                // callers that apply amount lines also run.
                // #2292: a DamageDone amount line an Effect holds (ActiveZones$ Command) is applied by
                // replacedDamageAmount, which the callers that set appliesDamageAmount run; a "put counters instead"
                // line is skipped there, so it still blocks.
                // A life-gain prevention over the Effect's remembered players is applied by replacedLifeGain.
                const int lineIndex = int(&r - source.lines.constData());
                const bool rememberedGainPrevention = spec.kind == rules::ReplacementSpec::LifeGainAmountLine &&
                                                      spec.lifeGain.prevent && lineIndex >= 0 &&
                                                      lineIndex < source.needsRememberedPlayer.size() &&
                                                      source.needsRememberedPlayer[lineIndex];
                const bool effectApplied =
                    rememberedGainPrevention ||
                    (appliesDamageAmount && spec.kind == rules::ReplacementSpec::DamageAmountLine &&
                     spec.damageAmount.mode != rules::ReplacementSpec::DamageAmount::ToCounters) ||
                    ((spec.prevention.redirectTo.isEmpty() ? appliesPrevention : appliesDamageAmount) &&
                     (spec.kind == rules::ReplacementSpec::Unsupported ||
                      spec.kind == rules::ReplacementSpec::DamagePrevention) &&
                     spec.prevention.supported()) ||
                    (!redirectsBlock && (spec.kind == rules::ReplacementSpec::GraveyardRedirect ||
                                         spec.kind == rules::ReplacementSpec::MoveBodyLine)) ||
                    spec.kind == rules::ReplacementSpec::CounterAmountLine ||
                    spec.kind == rules::ReplacementSpec::RememberedEntersWithCounters ||
                    spec.kind == rules::ReplacementSpec::EffectEnterCopyLine || spec.isInert();
                const bool blocks = !effectApplied;
                if (blocks && (spec.events & events) && spec.matchesMove(origin, destination) &&
                    !ruledOut(spec, source.controller, source.card, {})) {
                    return source.card;
                }
            }
        }
    }
    if (redirectsBlock && affected && origin == QLatin1String("Battlefield") &&
        destination == QLatin1String("Graveyard")) {
        const int finalityId = affected->counterIdForType(QStringLiteral("finality"));
        if (finalityId >= 0 && affected->getCounter(finalityId) > 0) {
            return affected;
        }
    }
    return nullptr;
}
} // namespace

rules::Match counterShieldMatch(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const QList<Server_Player *> &players,
                                const Server_Card *spell,
                                const Server_Card *cause)
{
    if (spell && spell->isOfferedTrigger()) {
        // An ability on the stack is not a spell: only a face-up permanent's line naming `Activated` / `Triggered`
        // in ValidSA$ shields it (Spider-Punk); its own condition is judged now, as the counter resolves.
        const bool activated = spell->isOfferedAbility();
        rules::Match result = rules::Match::No;
        for (Server_Player *p : players) {
            for (const Server_Card *permanent : serverrules::permanentsOf(p)) {
                const rules::CardFace *face = permanent->getFaceDown() ? nullptr : faceOf(library, permanent);
                for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                    const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                    if (spec.kind != rules::ReplacementSpec::GrantedCantBeCountered ||
                        !(activated ? spec.counterGrant.activated : spec.counterGrant.triggered)) {
                        continue;
                    }
                    const rules::Match condition =
                        counterConditionHolds(game, library, spec.counterGrant.condition, p, face, permanent, spell);
                    if (condition == rules::Match::Yes) {
                        return rules::Match::Yes;
                    }
                    if (condition == rules::Match::Unknown) {
                        result = rules::Match::Unknown;
                    }
                }
            }
        }
        return result;
    }
    if (!spell || spell->getFaceDown()) {
        return rules::Match::No;
    }
    bool unknown = false;
    const auto combine = [&unknown](rules::Match m) {
        if (m == rules::Match::Unknown) {
            unknown = true;
        }
        return m == rules::Match::Yes;
    };
    auto *spellController = qobject_cast<Server_Player *>(spell->getZone() ? spell->getZone()->getPlayer() : nullptr);
    // The spell's own "can't be countered" line.
    if (const rules::CardFace *own = faceOf(library, spell)) {
        for (const rules::ScriptAbility &r : own->replacements) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*own, r);
            if (spec.kind == rules::ReplacementSpec::SelfCantBeCountered &&
                combine(
                    counterShieldHolds(game, library, spec, spellController, own, nullptr, nullptr, spell, cause))) {
                return rules::Match::Yes;
            }
        }
    }
    if (spell->getZone() && spell->getZone()->getName() == QLatin1String(ZoneNames::STACK)) {
        // A face-up permanent granting it.
        for (Server_Player *p : players) {
            for (const Server_Card *permanent : serverrules::permanentsOf(p)) {
                const rules::CardFace *face = permanent->getFaceDown() ? nullptr : faceOf(library, permanent);
                for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                    const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                    if (spec.kind == rules::ReplacementSpec::GrantedCantBeCountered &&
                        combine(counterShieldHolds(game, library, spec, p, face, permanent, nullptr, spell, cause))) {
                        return rules::Match::Yes;
                    }
                }
            }
        }
        // An Effect holding it ("spells you control can't be countered this turn", or one remembering the spell).
        if (game) {
            for (const serverrules::EffectReplacementSource &source :
                 serverrules::effectReplacementSources(game, library)) {
                for (const rules::ScriptAbility &r : source.lines) {
                    const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
                    if (spec.selfOnly && spell != source.card) {
                        continue;
                    }
                    if ((spec.kind == rules::ReplacementSpec::GrantedCantBeCountered ||
                         spec.kind == rules::ReplacementSpec::SelfCantBeCountered) &&
                        combine(counterShieldHolds(game, library, spec, source.controller, source.face, nullptr,
                                                   &source.remembered, spell, cause))) {
                        return rules::Match::Yes;
                    }
                }
            }
        }
    }
    return unknown ? rules::Match::Unknown : rules::Match::No;
}

/// A face-up permanent with a replacement effect the server can't apply, for any of the event kinds
/// in @p events (rules::ReplacementSpec::EventKind bits). A line counts unless its filters certainly rule out
/// @p affected or @p subject (rules::LineFilters). Moved lines count only when @p origin and
/// @p destination (Forge zone names, empty = any) match their Origin$ / Destination$. Inert lines never block.
/// A supported graveyard redirect blocks here too: callers that can apply one use moveVerdict() instead.
const Server_Card *blockingReplacer(const rules::CardScriptLibrary &library,
                                    const QList<Server_Player *> &players,
                                    int events,
                                    const Server_Card *affected,
                                    const QString &origin,
                                    const QString &destination,
                                    bool appliesPrevention,
                                    bool appliesDamageAmount,
                                    const Server_Card *cause,
                                    const EventSubject &subject)
{
    return firstBlocker(library, players, events, affected, origin, destination, true, appliesPrevention,
                        appliesDamageAmount, cause, subject);
}

namespace
{
/// What a gate answers when @p replacer (null: nothing) keeps the event by hand; records the gap when @p game is given.
EventGateResult gateResult(Server_Game *game,
                           const Server_Card *replacer,
                           const QString &gapSource,
                           const QString &gapApi,
                           const QString &gapSite)
{
    EventGateResult out;
    if (!replacer) {
        return out;
    }
    out.blockedBy = replacer;
    out.reason = QStringLiteral("%1 changes how this happens; resolve it by hand").arg(nameOf(replacer));
    if (game && !gaplog::QuietProbe::active()) {
        const QString cardName = gapSource.isEmpty() ? nameOf(replacer) : gapSource;
        gaplog::noteResolveGap(game, QStringLiteral("refused:replacement"), cardName, {}, gapApi, out.reason, gapSite);
    }
    return out;
}
} // namespace

bool damageLineRuledOut(const rules::CardScriptLibrary &library,
                        const rules::ReplacementSpec &spec,
                        const Server_Player *controller,
                        const Server_Card *holder,
                        const QString &holderZone,
                        const DamageParties &hit)
{
    const auto on = [](const Server_Card *card, const char *zoneName) {
        const Server_CardZone *zone = card ? card->getZone() : nullptr;
        return zone && zone->getName() == QLatin1String(zoneName);
    };
    // An Effect's card is not on the battlefield, so it is no card the words can be about.
    const Server_Card *self = holderZone.isEmpty() ? nullptr : holder;
    const auto facts = [&](const Server_Card *card, bool yours) {
        return serverrules::factsOf(library, card, yours, card == self, self && self->getParentCard() == card, self);
    };
    rules::LineEvent event;
    event.combat = hit.combat;
    std::function<rules::CardFacts()> victim;
    if (!hit.victim) {
        event.subject = rules::LineEvent::Subject::Unnamed;
    } else if (!hit.victimCard) {
        event.subject = rules::LineEvent::Subject::Player;
        event.subjectIsYours = yesOrNo(hit.victim == controller);
    } else {
        event.subjectIsHolder = yesOrNo(hit.victimCard == self);
        if (on(hit.victimCard, ZoneNames::TABLE) && !hit.victimCard->getFaceDown()) {
            victim = [&]() { return facts(hit.victimCard, hit.victim == controller); };
        }
    }
    // A source that left deals its damage as it last was, which isn't read here, so no line is ruled out by it.
    std::function<rules::CardFacts()> source;
    if ((on(hit.source, ZoneNames::TABLE) || on(hit.source, ZoneNames::STACK)) && !hit.source->getFaceDown() &&
        !hit.source->isOfferedTrigger()) {
        source = [&]() { return facts(hit.source, controller && hit.sourceControllerId == controller->getPlayerId()); };
    }
    return spec.filters.matches(holderZone, event, victim, source) == rules::Match::No;
}

EventGateResult eventGate(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const QList<Server_Player *> &players,
                          int events,
                          const Server_Card *affected,
                          const QString &origin,
                          const QString &destination,
                          bool appliesPrevention,
                          bool appliesDamageAmount,
                          const QString &gapSource,
                          const QString &gapApi,
                          const QString &gapSite,
                          const Server_Card *cause,
                          const EventSubject &subject)
{
    return gateResult(game,
                      blockingReplacer(library, players, events, affected, origin, destination, appliesPrevention,
                                       appliesDamageAmount, cause, subject),
                      gapSource, gapApi, gapSite);
}

QString stunRemovalRefusal(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           const QList<Server_Player *> &players,
                           const rules::ScriptAbility &link,
                           const QString &gapSource)
{
    // REPL-STUN: a link whose counter kind is certainly not stun can't remove one.
    const QString type = link.param(QStringLiteral("CounterType")).trimmed();
    const bool anyKind = type.isEmpty() || type.contains(QLatin1Char(',')) || type.startsWith(QLatin1String("Any")) ||
                         type.startsWith(QLatin1String("All")) || type.startsWith(QLatin1String("EACH")) ||
                         link.param(QStringLiteral("AllCounterTypes")).trimmed() == QLatin1String("True") ||
                         link.has(QStringLiteral("Choices"));
    if (!anyKind && Server_Card::normalizeCounterType(type) != QLatin1String("stun")) {
        return {};
    }
    const EventGateResult gate = eventGate(game, library, players, rules::ReplacementSpec::RemoveCounterEvent, nullptr,
                                           {}, {}, false, false, gapSource, link.api, QStringLiteral("resolve"));
    return gate.allowed() ? QString() : gate.reason;
}

namespace
{
/// Which result the player who owns the counters wants (CR 616.1: the affected player orders the lines).
enum class CounterWish
{
    Most,   ///< a counter that helps (+1/+1, loyalty, energy, experience)
    Fewest, ///< a counter that hurts (-1/-1, stun, poison)
    Unknown ///< no clear wish: the fixed order (plus one, doubling, minus one) stays
};

CounterWish counterWish(const QString &normalizedType)
{
    static const QSet<QString> helps = {QStringLiteral("+1/+1"), QStringLiteral("loyalty"), QStringLiteral("energy"),
                                        QStringLiteral("experience")};
    static const QSet<QString> hurts = {QStringLiteral("-1/-1"), QStringLiteral("stun"), QStringLiteral("poison")};
    if (helps.contains(normalizedType)) {
        return CounterWish::Most;
    }
    return hurts.contains(normalizedType) ? CounterWish::Fewest : CounterWish::Unknown;
}

/// Tries every order of @p lines (lines of one mode are interchangeable, so the search is over how many of each
/// are left) and returns the count the owner of the counters likes best. With no clear wish, or more lines than the
/// search covers, the fixed order is used: plus one, doubling, halving, minus one.
int applyCounterLines(const QList<rules::ReplacementSpec::CounterAmount> &lines, int count, const QString &type)
{
    using Mode = rules::ReplacementSpec::CounterAmount::Mode;
    constexpr int kModes = 5;
    constexpr int kMostLines = 12;
    QList<rules::ReplacementSpec::CounterAmount> byMode[kModes];
    for (const auto &line : lines) {
        byMode[line.mode].append(line);
    }
    const CounterWish wish = counterWish(Server_Card::normalizeCounterType(type));
    if (wish != CounterWish::Unknown && lines.size() <= kMostLines) {
        std::set<std::array<int, kModes + 1>> seen; // lines left of each mode, and the count so far
        int best = -1;
        QList<std::array<int, kModes + 1>> todo;
        std::array<int, kModes + 1> start{};
        for (int m = 0; m < kModes; ++m) {
            start[m] = int(byMode[m].size());
        }
        start[kModes] = count;
        todo.append(start);
        while (!todo.isEmpty()) {
            const std::array<int, kModes + 1> state = todo.takeLast();
            if (!seen.insert(state).second) {
                continue;
            }
            // Nothing is put on once the count is 0: the lines left no longer apply.
            bool last = true;
            for (int m = 0; m < kModes; ++m) {
                if (state[m] > 0 && state[kModes] > 0) {
                    last = false;
                    std::array<int, kModes + 1> next = state;
                    --next[m];
                    next[kModes] = byMode[m].first().apply(state[kModes]);
                    todo.append(next);
                }
            }
            if (last && (best < 0 || (wish == CounterWish::Most ? state[kModes] > best : state[kModes] < best))) {
                best = state[kModes];
            }
        }
        return best;
    }
    for (const Mode mode :
         {rules::ReplacementSpec::CounterAmount::PlusOne, rules::ReplacementSpec::CounterAmount::Twice,
          rules::ReplacementSpec::CounterAmount::HalfDown, rules::ReplacementSpec::CounterAmount::HalfUp,
          rules::ReplacementSpec::CounterAmount::MinusOne}) {
        for (const auto &line : byMode[mode]) {
            if (count <= 0) {
                return 0;
            }
            count = line.apply(count);
        }
    }
    return count;
}

/// Every `Event$ AddCounter` line that isn't inert, on a face-up permanent or held by an Effect, until @p fn returns
/// true. @p fn gets the player who controls the line, the card holding it (the Effect's source card stands in), the
/// zone it works from (empty for an Effect: its lines work wherever it is) and the line.
template <typename Fn>
void forEachCounterLine(const rules::CardScriptLibrary &library, const QList<Server_Player *> &players, Fn &&fn)
{
    Server_Game *game = players.isEmpty() ? nullptr : players.first()->getGame();
    if (serverrules::BoardEvalCache *cache = game ? serverrules::activeEvalCache(game, library) : nullptr) {
        serverrules::ensureReplacementIndex(*cache);
        if (!(cache->replacementEventsMask & rules::ReplacementSpec::AddCounterEvent)) {
            return;
        }
    }
    const auto isCounterLine = [](const rules::ReplacementSpec &spec) {
        return (spec.events & rules::ReplacementSpec::AddCounterEvent) && !spec.isInert();
    };
    for (Server_Player *p : players) {
        for (const Server_Card *holder : serverrules::permanentsOf(p)) {
            if (holder->getFaceDown()) {
                continue;
            }
            const rules::CardFace *printed = serverrules::printedFaceOf(library, holder);
            if (!printed || printed->replacements.isEmpty()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, holder);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (isCounterLine(spec) && fn(p, holder, QStringLiteral("Battlefield"), spec)) {
                    return;
                }
            }
        }
    }
    if (!game) {
        return;
    }
    for (const serverrules::EffectReplacementSource &source : serverrules::effectReplacementSources(game, library)) {
        if (!source.controller || !source.face) {
            continue;
        }
        for (const rules::ScriptAbility &r : source.lines) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
            if (isCounterLine(spec) && fn(source.controller, source.card, QString(), spec)) {
                return;
            }
        }
    }
}

/// Fills what makes @p event happen: @p ability is the spell or ability on the stack, null when none does it.
void fillCause(const rules::CardScriptLibrary &library, const Server_Card *ability, rules::LineEvent &event)
{
    if (!ability || !ability->isOfferedTrigger() || ability->isOfferedAbility()) {
        event.cause = rules::LineEvent::Cause::NoTrigger;
        return;
    }
    // Read from the ability on the stack, as its resolve is: its source may be gone, or show another face by now.
    const int index = ability->getOfferedTrigger();
    rules::ScriptAbility line;
    if (index == rules::kGrantedTriggerOffer || isPrintedTriggerOffer(index)) {
        const serverrules::FaceChoice choice = serverrules::chooseFace(library, ability);
        if (!choice) {
            return;
        }
        const rules::CardFace &face = choice.script->faces[choice.face];
        line = index == rules::kGrantedTriggerOffer
                   ? grantedTriggerLineOf(face, ability->getOfferedTriggerSvar().trimmed())
                   : face.triggers.value(index);
        if (!line.isValid()) {
            return;
        }
    } // any other is made by an effect or a rule, so it comes from no keyword a line names
    event.cause = rules::LineEvent::Cause::Trigger;
    event.triggerKeyword = rules::LineFilters::keywordOfTrigger(line);
}

/// Asks @p spec's filters, held by @p holder and controlled by @p p, about @p placement.
rules::Match placementMatch(const rules::CardScriptLibrary &library,
                            const CounterPlacement &placement,
                            const Server_Player *p,
                            const Server_Card *holder,
                            const QString &holderZone,
                            const rules::ReplacementSpec &spec)
{
    if (holder != placement.card && placement.entering.contains(holder)) {
        return rules::Match::No; // CR 614.12: it is not on the battlefield yet
    }
    if (placement.byGameRule && spec.counterAmount.effectOnly) {
        return rules::Match::No;
    }
    rules::LineEvent event;
    if (!placement.counterType.contains(QLatin1Char(','))) { // a list of kinds: any of them, so not known
        event.counterType = placement.counterType;
    }
    event.unnamedCounter = placement.unnamedCounter;
    if (placement.source) {
        event.sourceIsYou = yesOrNo(placement.source == p);
    }
    fillCause(library, placement.ability, event);
    if (placement.player) {
        event.subject = rules::LineEvent::Subject::Player;
        event.subjectIsYours = yesOrNo(placement.player == p);
        return spec.filters.matches(holderZone, event);
    }
    if (!placement.card) {
        event.subject = rules::LineEvent::Subject::NewPermanent;
        if (placement.controller) {
            event.subjectIsYours = yesOrNo(placement.controller == p);
        }
        return spec.filters.matches(holderZone, event);
    }
    const Server_CardZone *zone = placement.card->getZone();
    event.onBattlefield = !zone || zone->getName() == QLatin1String(ZoneNames::TABLE);
    return spec.filters.matches(holderZone, event, [&]() {
        return serverrules::factsOf(library, placement.card, placement.controller == p, placement.card == holder);
    });
}

/// The lines the server applies to @p placement.
QList<rules::ReplacementSpec::CounterAmount> linesApplied(const rules::CardScriptLibrary &library,
                                                          const QList<Server_Player *> &players,
                                                          const CounterPlacement &placement)
{
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (!players.isEmpty() && players.first()->getGame()) {
        evalScope.emplace(players.first()->getGame(), library);
    }
    QList<rules::ReplacementSpec::CounterAmount> lines;
    forEachCounterLine(library, players,
                       [&](const Server_Player *p, const Server_Card *holder, const QString &zone,
                           const rules::ReplacementSpec &spec) {
                           if (spec.kind == rules::ReplacementSpec::CounterAmountLine &&
                               placementMatch(library, placement, p, holder, zone, spec) == rules::Match::Yes) {
                               lines.append(spec.counterAmount);
                           }
                           return false;
                       });
    return lines;
}
} // namespace

QString counterKindOf(const Server_Card *card, int id)
{
    const QString kind = card->getCounterType(id);
    return kind.isEmpty() ? Server_Card::canonicalCounterType(id) : kind;
}

CounterPlacement CounterPlacement::onCard(const Server_Card *card,
                                          const Server_Player *controller,
                                          const QString &counterType,
                                          const Server_Player *source,
                                          const Server_Card *ability)
{
    CounterPlacement out;
    out.card = card;
    out.controller = controller;
    out.counterType = counterType;
    out.source = source;
    out.ability = ability;
    return out;
}

CounterPlacement CounterPlacement::moreOf(const Server_Card *card,
                                          const Server_Player *controller,
                                          int counterId,
                                          const Server_Player *source,
                                          const Server_Card *ability)
{
    CounterPlacement out = onCard(card, controller, counterKindOf(card, counterId), source, ability);
    out.unnamedCounter = out.counterType.isEmpty();
    return out;
}

CounterPlacement CounterPlacement::onNewPermanent(const Server_Player *controller,
                                                  const QString &counterType,
                                                  const Server_Player *source,
                                                  const Server_Card *ability)
{
    return onCard(nullptr, controller, counterType, source, ability);
}

CounterPlacement CounterPlacement::onPlayer(const Server_Player *player,
                                            const QString &counterType,
                                            const Server_Player *source,
                                            const Server_Card *ability)
{
    CounterPlacement out = onCard(nullptr, nullptr, counterType, source, ability);
    out.player = player;
    return out;
}

const Server_Card *counterBlocker(const rules::CardScriptLibrary &library,
                                  const QList<Server_Player *> &players,
                                  const CounterPlacement &placement)
{
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (!players.isEmpty() && players.first()->getGame()) {
        evalScope.emplace(players.first()->getGame(), library);
    }
    const Server_Card *blocker = nullptr;
    forEachCounterLine(library, players,
                       [&](const Server_Player *p, const Server_Card *holder, const QString &zone,
                           const rules::ReplacementSpec &spec) {
                           const bool applied =
                               spec.kind == rules::ReplacementSpec::CounterAmountLine && !placement.amountFixed;
                           if (applied && !placement.card && !placement.player) {
                               return false; // judged when the permanent is there and the counters are put
                           }
                           const rules::Match m = placementMatch(library, placement, p, holder, zone, spec);
                           if (m == rules::Match::Unknown || (m == rules::Match::Yes && !applied)) {
                               blocker = holder;
                           }
                           return blocker != nullptr;
                       });
    return blocker;
}

EventGateResult counterGate(Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            const QList<Server_Player *> &players,
                            const CounterPlacement &placement,
                            const QString &gapSource,
                            const QString &gapApi,
                            const QString &gapSite)
{
    return gateResult(game, counterBlocker(library, players, placement), gapSource, gapApi, gapSite);
}

int replacedCounterCount(const rules::CardScriptLibrary &library,
                         const QList<Server_Player *> &players,
                         const Server_Card *target,
                         const Server_Player *targetController,
                         const QString &counterType,
                         int count,
                         const Server_Player *sourceController,
                         const QSet<const Server_Card *> &entering)
{
    CounterPlacement placement = CounterPlacement::onCard(target, targetController, counterType, sourceController);
    placement.entering = entering;
    return replacedCounterCount(library, players, placement, count);
}

int replacedCounterCount(const rules::CardScriptLibrary &library,
                         const QList<Server_Player *> &players,
                         const CounterPlacement &placement,
                         int count)
{
    if (count <= 0 || !placement.card) {
        return count;
    }
    if (!serverrules::canPutCounter(placement.card, placement.counterType)) {
        return 0; // CANT-ACTION: a CantPutCounter static stops these counters entirely
    }
    return applyCounterLines(linesApplied(library, players, placement), count,
                             Server_Card::normalizeCounterType(placement.counterType));
}

int replacedPlayerCounterCount(const rules::CardScriptLibrary &library,
                               const QList<Server_Player *> &players,
                               const Server_Player *target,
                               const QString &counterName,
                               int count,
                               const Server_Player *sourceController)
{
    if (count <= 0 || !target) {
        return count;
    }
    if (!serverrules::canPutPlayerCounter(target, counterName)) {
        return 0; // CANT-ACTION: a CantPutCounter static (ValidPlayer$) stops these counters entirely
    }
    return applyCounterLines(
        linesApplied(library, players, CounterPlacement::onPlayer(target, counterName, sourceController)), count,
        counterName);
}

KeywordDamage keywordDamageOf(const QStringList &sourceKeywords)
{
    KeywordDamage kind;
    for (const QString &keyword : sourceKeywords) {
        const QString name = keyword.section(QLatin1Char(':'), 0, 0).trimmed();
        if (name == QLatin1String("Infect")) {
            kind.minusCounters = true;
            kind.poison = true;
        } else if (name == QLatin1String("Wither")) {
            kind.minusCounters = true;
        } else if (name == QLatin1String("Lifelink")) {
            kind.lifelink = true;
        } else if (name == QLatin1String("Deathtouch")) {
            kind.deathtouch = true;
        } else if (name.section(QLatin1Char(' '), 0, 0) == QLatin1String("Protection")) {
            kind.protection = true;
        }
    }
    return kind;
}

int putMinusOneCounters(GameEventStorage &ges,
                        Server_Player *controller,
                        Server_Card *card,
                        int amount,
                        QList<ResolveUndoStep> &undoSteps)
{
    if (!controller || !card || amount <= 0) {
        return 0;
    }
    Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
    if (!table || !serverrules::onBattlefield(card) || card->getZone() != table) {
        return 0;
    }
    const QString type = QStringLiteral("M1M1");
    const int counterId = card->counterIdForType(type);
    const int before = card->getCounter(counterId);
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::CardCounter;
    step.playerId = controller->getPlayerId();
    if (!mutators::setCardCounter(ges, controller->getPlayerId(), table, card, counterId, type, before + amount,
                                  &step)) {
        return 0;
    }
    undoSteps.append(step);
    return card->getCounter(counterId) - before;
}

int putPoisonCounters(GameEventStorage &ges, Server_Player *player, int amount, QList<ResolveUndoStep> &undoSteps)
{
    if (!player || amount <= 0 || player->getPoisonCounterId() < 0) {
        return 0;
    }
    const int counterId = player->getPoisonCounterId();
    const Server_Counter *counter = player->getCounters().value(counterId, nullptr);
    if (!counter) {
        return 0;
    }
    const int before = counter->getCount();
    player->changeCounter(counterId, amount, ges);
    const int change = counter->getCount() - before;
    if (change == 0) {
        return 0;
    }
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Counter;
    step.playerId = player->getPlayerId();
    step.counterId = counterId;
    step.delta = change;
    undoSteps.append(step);
    if (Server_Game *game = player->getGame()) {
        game->notePlayerCounterEvent(player->getPlayerId(), QStringLiteral("poison"), change);
    }
    return change;
}

int replacedMillCount(const rules::CardScriptLibrary &library,
                      const QList<Server_Player *> &players,
                      const Server_Player *miller,
                      int count,
                      const Server_Card **unknownReplacer)
{
    if (count <= 0 || !miller) {
        return count;
    }
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (!players.isEmpty() && players.first()->getGame()) {
        evalScope.emplace(players.first()->getGame(), library);
    }
    int add = 0;
    int multiplier = 1;
    const Server_Card *unknown = nullptr;
    for (Server_Player *holder : players) {
        for (const Server_Card *permanent : serverrules::permanentsOf(holder)) {
            if (permanent->getFaceDown()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, permanent);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (!(spec.events & rules::ReplacementSpec::MillEvent) || spec.isInert()) {
                    continue;
                }
                if (spec.kind == rules::ReplacementSpec::MillAmountLine) {
                    // A `You` line is about its holder's mill, an `Opponent` line about anyone else's, and a line
                    // with no player filter about every mill.
                    if ((spec.millAmount.you && holder != miller) || (spec.millAmount.opponent && holder == miller)) {
                        continue;
                    }
                    multiplier *= spec.millAmount.multiplier;
                    add += spec.millAmount.add;
                } else {
                    unknown = unknown ? unknown : permanent;
                }
            }
        }
    }
    if (!players.isEmpty() && players.first()->getGame()) {
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(players.first()->getGame(), library)) {
            for (const rules::ScriptAbility &r : source.lines) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
                if ((spec.events & rules::ReplacementSpec::MillEvent) && spec.kind != rules::ReplacementSpec::Inert) {
                    unknown = unknown ? unknown : source.card; // an Effect's line is never applied
                }
            }
        }
    }
    if (unknown) {
        if (unknownReplacer) {
            *unknownReplacer = unknown;
        }
        return count;
    }
    // The milling player orders the lines; multiplying first then adding mills the fewest cards.
    return int(qMin<qint64>(qint64(count) * multiplier + add, 1000000));
}

int replacedEventBonus(const rules::CardScriptLibrary &library,
                       const QList<Server_Player *> &players,
                       const Server_Player *player,
                       int eventBit,
                       rules::ReplacementSpec::Kind kind,
                       const Server_Card **unknownReplacer)
{
    *unknownReplacer = nullptr;
    if (!player || players.isEmpty() || !players.first()->getGame()) {
        return 0;
    }
    serverrules::BoardEvalScope evalScope(players.first()->getGame(), library);
    int add = 0;
    const Server_Card *unknown = nullptr;
    for (Server_Player *holder : players) {
        for (const Server_Card *permanent : serverrules::permanentsOf(holder)) {
            if (permanent->getFaceDown()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, permanent);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (!(spec.events & eventBit) || spec.isInert()) {
                    continue;
                }
                if (spec.kind == kind) {
                    add += holder == player ? spec.eventBonus : 0; // every such line is about its holder
                } else if (holder == player ||
                           r.param(QStringLiteral("ValidPlayer")).trimmed() != QLatin1String("You")) {
                    unknown = unknown ? unknown : permanent;
                }
            }
        }
    }
    for (const serverrules::EffectReplacementSource &source :
         serverrules::effectReplacementSources(players.first()->getGame(), library)) {
        for (const rules::ScriptAbility &r : source.lines) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
            if ((spec.events & eventBit) && !spec.isInert()) {
                unknown = unknown ? unknown : source.card; // an Effect's line is never applied
            }
        }
    }
    if (unknown) {
        *unknownReplacer = unknown;
        return 0;
    }
    return qMin(add, 1000);
}

int replacedEventTimes(const rules::CardScriptLibrary &library,
                       const QList<Server_Player *> &players,
                       const Server_Player *player,
                       int eventBit,
                       const Server_Card **unknownReplacer)
{
    *unknownReplacer = nullptr;
    if (!player || players.isEmpty() || !players.first()->getGame()) {
        return 1;
    }
    serverrules::BoardEvalScope evalScope(players.first()->getGame(), library);
    int times = 1;
    const Server_Card *unknown = nullptr;
    for (Server_Player *holder : players) {
        for (const Server_Card *permanent : serverrules::permanentsOf(holder)) {
            if (permanent->getFaceDown()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, permanent);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (!(spec.events & eventBit) || spec.isInert()) {
                    continue;
                }
                if (spec.kind == rules::ReplacementSpec::RepeatEventLine) {
                    if (holder == player) { // every such line is about its holder
                        times = qMin(times * spec.repeatTimes, 64);
                    }
                } else {
                    unknown = unknown ? unknown : permanent;
                }
            }
        }
    }
    for (const serverrules::EffectReplacementSource &source :
         serverrules::effectReplacementSources(players.first()->getGame(), library)) {
        for (const rules::ScriptAbility &r : source.lines) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
            if ((spec.events & eventBit) && !spec.isInert()) {
                unknown = unknown ? unknown : source.card; // an Effect's line is never applied
            }
        }
    }
    if (unknown) {
        *unknownReplacer = unknown;
        return 1;
    }
    return times;
}

bool exiledIfLeaves(const Server_Card *card, const Server_Player *controller)
{
    if (!card || !controller || !controller->getGame()) {
        return false;
    }
    for (const EndOfTurnBuff &buff : controller->getGame()->getEotBuffs()) {
        if (buff.exileIfLeaves && buff.targetPlayerId == controller->getPlayerId() &&
            buff.targetCardId == card->getId()) {
            return true;
        }
    }
    return false;
}

QString planMoveFollowUp(MoveVerdict &verdict, const MoveFollowUpPlanner &planFollowUp)
{
    if (verdict.followUp.svar.isEmpty() && verdict.followUp.counterType.isEmpty()) {
        return {};
    }
    if (!planFollowUp) {
        verdict.blocker = verdict.redirector; // the caller has no way to run the second link
        return QStringLiteral("this replacement has a follow-up the caller cannot run");
    }
    const QString reason = planFollowUp(verdict.followUp);
    if (!reason.isEmpty()) {
        verdict.blocker = verdict.redirector;
    }
    return reason;
}

bool exileRedirect(const MoveVerdict &verdict)
{
    return !verdict.blocker && verdict.redirector && verdict.zone == QLatin1String(ZoneNames::EXILE);
}

bool selfExileRedirect(const MoveVerdict &verdict, const Server_Card *card, const Server_Player *controller)
{
    return card && exileRedirect(verdict) && verdict.redirector == card &&
           (card->isUnearthed() || exiledIfLeaves(card, controller)) && verdict.followUp.svar.isEmpty() &&
           verdict.followUp.counterType.isEmpty() && !verdict.shuffle && !verdict.madness;
}

bool madnessExile(const MoveVerdict &verdict, const Server_Card *card, bool requireMadnessFlag)
{
    return exileRedirect(verdict) && verdict.redirector == card && (!requireMadnessFlag || verdict.madness);
}

QString moveProhibitedRefusal(const Server_Card *card,
                              bool sacrifice,
                              const QString &destination,
                              Server_Player *causePlayer,
                              bool causeTriggered,
                              bool forCost)
{
    if (!card) {
        return {};
    }
    if (sacrifice) {
        if (!serverrules::canSacrifice(card, forCost, causePlayer, causeTriggered)) {
            return QStringLiteral("%1 can't be sacrificed%2; resolve it by hand")
                .arg(nameOf(card), causeTriggered && !forCost ? QStringLiteral(" by a triggered ability") : QString());
        }
        return {};
    }
    if (forCost || (destination != QLatin1String("Exile") && destination != QLatin1String(ZoneNames::EXILE))) {
        return {};
    }
    if (!serverrules::canExile(card, causePlayer, causeTriggered)) {
        return QStringLiteral("%1 can't be exiled%2; resolve it by hand")
            .arg(nameOf(card), causeTriggered ? QStringLiteral(" by a triggered ability") : QString());
    }
    return {};
}

CostMoveJudgement costMoveRefusal(Server_Game *game,
                                  const rules::CardScriptLibrary &library,
                                  const Server_Card *card,
                                  Server_Player *payer,
                                  const QString &origin,
                                  const QString &destination,
                                  bool allowExile,
                                  bool lookUpOwner)
{
    CostMoveJudgement out;
    Server_Player *owner = payer;
    if (lookUpOwner) {
        owner = nullptr;
        out.ownerProblem = findOwner(game, card, payer, owner);
        if (!out.ownerProblem.isEmpty()) {
            return out;
        }
    }
    AutomatedMoveOptions options;
    options.forCost = true;
    out.verdict =
        automatedMove(library, serverrules::livePlayers(game), card, payer, owner, origin, destination, options)
            .verdict;
    if (out.verdict.blocker) {
        out.culprit = out.verdict.blocker;
    } else if (out.verdict.redirector && !(allowExile && out.verdict.zone == QLatin1String(ZoneNames::EXILE))) {
        out.culprit = out.verdict.redirector;
    }
    return out;
}

MoveVerdict moveVerdict(const rules::CardScriptLibrary &library,
                        const QList<Server_Player *> &players,
                        const Server_Card *affected,
                        const Server_Player *affectedController,
                        const Server_Player *affectedOwner,
                        const QString &origin,
                        const QString &destination,
                        DiscardCause cause,
                        bool cycled,
                        const MoveFollowUpPlanner &planFollowUp,
                        int causeControllerId,
                        bool foundSearching)
{
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (!players.isEmpty() && players.first()->getGame()) {
        evalScope.emplace(players.first()->getGame(), library);
    }
    MoveVerdict verdict;
    verdict.blocker =
        firstBlocker(library, players, rules::ReplacementSpec::MoveEvent, affected, origin, destination, false);
    const bool leaving = origin == QLatin1String("Battlefield") && destination != QLatin1String("Exile") && affected &&
                         (affected->isUnearthed() || exiledIfLeaves(affected, affectedController));
    if (!verdict.blocker && leaving && destination != QLatin1String("Graveyard")) {
        verdict.redirector = affected;
        verdict.zone = QString::fromLatin1(ZoneNames::EXILE);
        return verdict;
    }
    if (verdict.blocker) {
        return verdict;
    }
    const bool toGraveyard = destination == QLatin1String("Graveyard");
    // C1-1: with a scope active, no replacement line anywhere in these events means neither scan below can find one.
    bool noReplacementForEvents = false;
    if (!players.isEmpty() && players.first()->getGame()) {
        if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(players.first()->getGame(), library)) {
            serverrules::ensureReplacementIndex(*cache);
            noReplacementForEvents = (rules::ReplacementSpec::MoveEvent & cache->replacementEventsMask) == 0;
        }
    }
    // F2-5: every line that would send the card somewhere (CR 616.1: all in class 5, each applies to the move and
    // replaces it, so each gives one result); equal results count once. A Moved body (S2a1) applies to any move its
    // line matches, a graveyard redirect only to a move to a graveyard.
    QList<MoveChoice> results;
    auto addResult = [&results, &verdict](const Server_Card *redirector, const QString &zone, int position,
                                          bool madness, bool replaceSame, bool shuffle = false,
                                          const MoveFollowUp &followUp = {}, int effectId = -1,
                                          bool retiresEffect = false, bool exiledWithEffect = false,
                                          int controllerId = -1) {
        for (MoveChoice &have : results) {
            // An Effect's link (ExiledWith), its retirement and which Effect it is change what the move does beyond
            // where the card lands, so such lines are separate results the affected player orders (CR 616.1).
            // A follow-up runs for its line's controller ("You"), so the same follow-up held by two different
            // players' permanents (two Opposition Agents) is two results too.
            const auto controllerOf = [](const Server_Card *holder) {
                return holder && holder->getZone() ? holder->getZone()->getPlayer() : nullptr;
            };
            const bool sameFollowUpController =
                have.followUp.svar.isEmpty() || followUp.svar.isEmpty() ||
                (have.controllerId >= 0 && controllerId >= 0
                     ? have.controllerId == controllerId
                     : controllerOf(have.followUp.source) == controllerOf(followUp.source));
            if (have.zone == zone && have.libraryPosition == position && have.madness == madness &&
                have.shuffle == shuffle && have.effectId == effectId && have.retiresEffect == retiresEffect &&
                have.exiledWithEffect == exiledWithEffect && sameFollowUpController) {
                if (have.followUp.svar != followUp.svar || have.followUp.counterType != followUp.counterType) {
                    verdict.blocker = redirector; // two lines with different follow-ups: not decided here
                }
                if (replaceSame) {
                    have.redirector = redirector;
                }
                return;
            }
        }
        MoveChoice result;
        result.redirector = redirector;
        result.zone = zone;
        result.libraryPosition = position;
        result.shuffle = shuffle;
        result.madness = madness;
        result.followUp = followUp;
        result.effectId = effectId;
        result.retiresEffect = retiresEffect;
        result.exiledWithEffect = exiledWithEffect;
        result.controllerId = controllerId;
        results.append(result);
    };
    // DISCARD-LIBRARY: the holder of an optional line that applies; the owner may decline it (the card then goes to the
    // graveyard).
    const Server_Card *optionalHolder = nullptr;
    // One replacement line held by @p holder (a permanent, or for an effect the card whose script made it) that
    // @p p controls. Returns true when the verdict is settled (a blocker was set).
    auto consider = [&](Server_Player *p, const Server_Card *holder, const rules::CardFace &face,
                        const rules::ScriptAbility &r, bool fromEffect,
                        const QList<const Server_Card *> *remembered = nullptr, int rememberedCount = 0,
                        int effectId = -1) {
        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(face, r);
        const bool graveyard = spec.kind == rules::ReplacementSpec::GraveyardRedirect;
        const bool body = spec.kind == rules::ReplacementSpec::MoveBodyLine;
        if ((!graveyard && !body) || !spec.matchesMove(origin, destination)) {
            return false;
        }
        if (graveyard && spec.redirect.activeInHand) {
            return false; // the card's own hand line: read from the hand below, never from the battlefield
        }
        // The two redirect shapes read the same fields; a Moved body also says where it sends the card and how.
        const bool selfOnly = graveyard ? spec.redirect.selfOnly : spec.moveBody.selfOnly;
        const bool excludeHolder = graveyard ? spec.redirect.excludeHolder : spec.moveBody.excludeHolder;
        const rules::ValidSelector &validCard = graveyard ? spec.redirect.validCard : spec.moveBody.validCard;
        const QString &dest = graveyard ? spec.redirect.newDestination : spec.moveBody.newDestination;
        const int position = graveyard ? spec.redirect.libraryPosition : spec.moveBody.libraryPosition;
        const bool shuffle = body && spec.moveBody.shuffle;
        if (body && spec.moveBody.notCycled && cycled) {
            return false;
        }
        if (body && spec.moveBody.foundSearching && !foundSearching) {
            return false; // `FoundSearchingLibrary$ True`: only the card a library search found
        }
        if (body && spec.moveBody.exiledWithEffectSource && !fromEffect) {
            verdict.blocker = holder; // the link is the Effect's: a permanent's own line has none to write
            return true;
        }
        if (body && spec.moveBody.notFizzled && cause == DiscardCause::Countered) {
            return false; // `Fizzle$ False`: a countered or fizzled spell is not redirected
        }
        if (graveyard && spec.redirect.opponentCauseOnly && causeControllerId == p->getPlayerId()) {
            return false; // its controller's own spell or ability made the discard
        }
        if (graveyard && spec.redirect.effectDiscardOnly) {
            // Only a card leaving a hand can be discarded; whether an effect makes it is the caller's to say.
            if (origin != QLatin1String("Hand")) {
                return false;
            }
            if (cause != DiscardCause::Effect || (spec.redirect.opponentCauseOnly && causeControllerId < 0)) {
                verdict.blocker = holder; // a cost, or a caller that can't tell: by hand
                return true;
            }
        }
        if (body && spec.moveBody.castMayPlay) {
            // CAST-VIA-MAYPLAY: the line applies to the spell only when this holder's own play permission let it be
            // cast ("a spell cast this way"): the cast's noted sources name the granting permanents and Effects.
            Server_Game *castGame = p ? p->getGame() : nullptr;
            const QList<const Server_Card *> sources =
                castGame && affected ? castGame->getPlayBook().castSourcesOf(affected) : QList<const Server_Card *>();
            if (!sources.contains(holder)) {
                return false;
            }
            if (sources.size() > 1) {
                // Several permissions would have allowed this cast and the notes don't say which one was used.
                verdict.blocker = holder;
                return true;
            }
        }
        if (selfOnly) {
            if (fromEffect || holder != affected) {
                return false;
            }
        } else {
            if (excludeHolder) {
                if (fromEffect) {
                    verdict.blocker = holder; // "another" has no holder to be other than: by hand
                    return true;
                }
                if (holder == affected) {
                    return false; // "another creature": never the line's own permanent
                }
            }
            // A global line: the card is judged as the line's controller sees it, with the line's holder as the
            // source its source-relative words name (`OwnedBy Player.EnchantedBy`: the player the holder enchants).
            rules::CardFacts facts = serverrules::factsOf(library, affected, affectedController == p, false, false,
                                                          fromEffect ? nullptr : holder);
            facts.ownerKnown = affectedOwner != nullptr;
            facts.youOwn = affectedOwner == p;
            if (affectedOwner) {
                facts.ownerId = affectedOwner->getPlayerId();
            }
            if (validCard.readsDamagedBy()) {
                // DAMAGED-BY: this turn's damage history, with the line's holder as `Self` and the remembered
                // cards (an Effect-held line) read by `Remembered`.
                serverrules::fillDamagedByFacts(facts, library, p->getGame(), affected, -1, holder, -1, remembered);
            }
            if (fromEffect) {
                // EFFECT-REMEMBERED: `ValidCard$ <Type>.IsRemembered` is judged against the effect's own set.
                facts.rememberedKnown = true;
                facts.isRemembered = remembered && remembered->contains(affected);
            }
            const rules::Match match = validCard.matches(facts);
            if (match == rules::Match::Unknown) {
                verdict.blocker = holder; // can't tell whether it applies
                return true;
            }
            if (match == rules::Match::No) {
                return false;
            }
        }
        // A once-only line ends its Effect after one card. With one stored card that card is then a new object and the
        // line no longer matches it; with more, the server has nothing that ends the Effect.
        if (body && r.has(QStringLiteral("RetiresEffect")) && rememberedCount > 1) {
            verdict.blocker = holder;
            return true;
        }
        const QString zone = dest == QLatin1String("Exile")     ? QString::fromLatin1(ZoneNames::EXILE)
                             : dest == QLatin1String("Hand")    ? QString::fromLatin1(ZoneNames::HAND)
                             : dest == QLatin1String("Library") ? QString::fromLatin1(ZoneNames::DECK)
                                                                : QString();
        if (zone.isEmpty()) {
            verdict.blocker = holder; // a destination the server can't send the card to
            return true;
        }
        // A redirect to the zone the card is already going to changes nothing (the position is only known for a
        // library move, where it can still matter, so a library redirect is kept). A `FoundSearchingLibrary$` line
        // still runs its follow-up (Opposition Agent's play permission) when the search already exiles the card.
        if (dest == destination && dest != QLatin1String("Library") &&
            !(foundSearching && body && spec.moveBody.foundSearching)) {
            return false;
        }
        MoveFollowUp followUp;
        if (body && spec.moveBody.hasFollowUp()) {
            followUp.face = &face;
            followUp.svar = spec.moveBody.followUpSvar;
            followUp.source = holder;
            followUp.moved = affected;
            followUp.counterType = spec.moveBody.counterType;
            followUp.counterAmount = spec.moveBody.counterAmount;
        }
        addResult(holder, zone, dest == QLatin1String("Library") ? position : 0, false, false, shuffle, followUp,
                  fromEffect && body ? effectId : -1, body && r.has(QStringLiteral("RetiresEffect")),
                  body && spec.moveBody.exiledWithEffectSource, p ? p->getPlayerId() : -1);
        if (verdict.blocker) {
            return true;
        }
        if (graveyard && spec.redirect.reveal) {
            for (MoveChoice &have : results) {
                have.reveal = have.reveal || have.redirector == holder;
            }
        }
        if (graveyard && spec.redirect.optional) {
            if (optionalHolder) {
                verdict.blocker = holder; // two optional lines: not decided here
                return true;
            }
            optionalHolder = holder;
        }
        return false;
    };
    for (Server_Player *p : noReplacementForEvents ? QList<Server_Player *>() : players) {
        for (const Server_Card *permanent : serverrules::permanentsOf(p)) {
            if (permanent->getFaceDown()) {
                continue;
            }
            const rules::CardFace *printed = serverrules::printedFaceOf(library, permanent);
            if (!printed || printed->replacements.isEmpty()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, permanent);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                if (consider(p, permanent, *face, r, false)) {
                    return verdict;
                }
            }
        }
    }
    // A spell leaving the stack (countered, fizzled) is not on the table, so its own self-replacement ("If CARDNAME
    // would be put into a graveyard from anywhere, exile it instead": Disturb's back face) is read from its face here.
    // (The replacement index covers only the table and command zone, so its "none" answer does not apply to the stack.)
    if (affected && origin == QLatin1String("Stack") && !affected->getFaceDown() && affected->getZone()) {
        auto *holderPlayer = qobject_cast<Server_Player *>(affected->getZone()->getPlayer());
        const rules::CardFace *ownFace = holderPlayer ? faceOf(library, affected) : nullptr;
        for (const rules::ScriptAbility &r : ownFace ? ownFace->replacements : QList<rules::ScriptAbility>()) {
            if (consider(holderPlayer, affected, *ownFace, r, false)) {
                return verdict;
            }
        }
    }
    // FX-REPL: the replacement lines of resolved Effects count beside the permanents' own.
    if (!noReplacementForEvents && !players.isEmpty() && players.first()->getGame()) {
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(players.first()->getGame(), library)) {
            for (const rules::ScriptAbility &r : source.lines) {
                if (consider(source.controller, source.card, *source.face, r, true, &source.remembered,
                             source.rememberedCount, source.effectId)) {
                    return verdict;
                }
            }
        }
    }
    // CAST-VIA-MAYPLAY: the resolving spell's own Moved lines read the stack move (Eelectrocute: "if you cast it
    // this way and it would be put into your graveyard, exile it instead"). The spell is not a battlefield permanent
    // and holds no Effect, so the scans above never reach its face.
    if (affected && affectedController && origin == QLatin1String("Stack") && affected->getZone() &&
        affected->getZone()->getName() == QLatin1String(ZoneNames::STACK) && !affected->getFaceDown()) {
        const rules::CardFace *face = faceOf(library, affected);
        for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
            if (!spec.moveBody.castMayPlay) {
                continue; // only the may-play cast shape is judged here; the other self lines stay where they are
            }
            if (consider(const_cast<Server_Player *>(affectedController), affected, *face, r, false)) {
                return verdict;
            }
        }
    }
    // DISCARD-BATTLEFIELD (Dodecapod): "if a spell or ability an opponent controls causes you to discard CARDNAME, put
    // it onto the battlefield instead". Only an effect discard by the card's opponent replaces; a cost, a cleanup or
    // cycling discard, or the owner's own effect, does not. The server can't enter the card from a discard step yet,
    // so a discard that does match is refused (by hand) rather than sent to the graveyard.
    if (toGraveyard && affected && origin == QLatin1String("Hand") && !affected->getFaceDown() &&
        cause == DiscardCause::Effect) {
        const rules::CardFace *ownFace = faceOf(library, affected);
        for (const rules::ScriptAbility &r : ownFace ? ownFace->replacements : QList<rules::ScriptAbility>()) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*ownFace, r);
            if (spec.kind != rules::ReplacementSpec::GraveyardRedirect || !spec.redirect.activeInHand ||
                !spec.redirect.enterBattlefield) {
                continue;
            }
            if (causeControllerId >= 0 && affectedOwner && causeControllerId == affectedOwner->getPlayerId()) {
                continue; // the owner's own spell or ability
            }
            verdict.blocker = affected;
            return verdict;
        }
    }
    if (toGraveyard) {
        // KW-MADNESS (CR 702.35a): a card with madness that would be discarded is exiled instead, the card's own
        // replacement from the hand. It differs from another exile in what its owner may do next (cast it).
        if (affected && origin == QLatin1String("Hand") && !affected->getFaceDown()) {
            const rules::CardFace *madnessFace = faceOf(library, affected);
            if (madnessFace && rules::AltCastSpec::firstSupported(*madnessFace, rules::AltCastSpec::Madness).kind !=
                                   rules::AltCastSpec::None) {
                addResult(affected, QString::fromLatin1(ZoneNames::EXILE), 0, true, false);
            }
        }
        // ALT-S2: an unearthed permanent that would go to the graveyard is exiled instead (the card's own replacement).
        if (affected && affected->isUnearthed() && origin == QLatin1String("Battlefield")) {
            addResult(affected, QString::fromLatin1(ZoneNames::EXILE), 0, false, true);
        }
        // DAMAGE-PARAMS: a permanent marked by `ReplaceDyingDefined$` (EndOfTurnBuff::exileIfDies, until end of turn),
        // one with a finality counter, or one granted "exile it instead" that would die is exiled instead. These are
        // not self-replacement effects (CR 616.1a): they rank with every other line.
        if (affected && affectedController && affectedController->getGame() && origin == QLatin1String("Battlefield")) {
            bool dying = false;
            for (const EndOfTurnBuff &buff : affectedController->getGame()->getEotBuffs()) {
                dying = dying || (buff.exileIfDies && buff.targetPlayerId == affectedController->getPlayerId() &&
                                  buff.targetCardId == affected->getId());
            }
            const int finalityId = affected->counterIdForType(QStringLiteral("finality"));
            const bool finality = finalityId >= 0 && affected->getCounter(finalityId) > 0;
            dying = dying || leaving || finality;
            if (dying) {
                addResult(affected, QString::fromLatin1(ZoneNames::EXILE), 0, false, false);
            }
        }
    }
    if (optionalHolder) {
        // The owner may decline: then the card goes to the graveyard. Beside any other result the order of the
        // replacements would matter, so that stays manual.
        if (results.size() != 1) {
            verdict.blocker = optionalHolder;
            return verdict;
        }
        addResult(optionalHolder, QString::fromLatin1(ZoneNames::GRAVE), 0, false, false);
    }
    if (results.size() == 1) {
        verdict.redirector = results.first().redirector;
        verdict.zone = results.first().zone;
        verdict.libraryPosition = results.first().libraryPosition;
        verdict.shuffle = results.first().shuffle;
        verdict.madness = results.first().madness;
        verdict.reveal = results.first().reveal;
        verdict.followUp = results.first().followUp;
        verdict.effectId = results.first().effectId;
        verdict.retiresEffect = results.first().retiresEffect;
        verdict.exiledWithEffect = results.first().exiledWithEffect;
        planMoveFollowUp(verdict, planFollowUp);
    } else if (results.size() > 1) {
        // CR 616.1: no line comes first by rule (all rank equally) and the results differ: the affected player picks.
        for (MoveChoice &each : results) {
            each.label = each.madness ? QStringLiteral("Exile it, and its owner may cast it for its madness cost")
                         : each.zone == QLatin1String(ZoneNames::EXILE) ? QStringLiteral("Exile it")
                         : each.zone == QLatin1String(ZoneNames::GRAVE)
                             ? QStringLiteral("Put it into its owner's graveyard")
                         : each.zone == QLatin1String(ZoneNames::HAND) ? QStringLiteral("Return it to its owner's hand")
                         : each.shuffle             ? QStringLiteral("Shuffle it into its owner's library")
                         : each.libraryPosition < 0 ? QStringLiteral("Put it on the bottom of its owner's library")
                                                    : QStringLiteral("Put it on top of its owner's library");
            if (!each.followUp.svar.isEmpty()) {
                each.label += QStringLiteral(" and run its extra effect");
            }
            if (each.exiledWithEffect && each.redirector) {
                each.label += QStringLiteral(" (exiled with %1)").arg(each.redirector->getName());
            } else if (!each.followUp.svar.isEmpty() && each.followUp.source) {
                // Results that differ only in whose line runs the follow-up name the line's holder and controller.
                const Server_AbstractPlayer *holderController =
                    each.followUp.source->getZone() ? each.followUp.source->getZone()->getPlayer() : nullptr;
                each.label += holderController && holderController->getUserInfo()
                                  ? QStringLiteral(" (%1's %2)")
                                        .arg(QString::fromStdString(holderController->getUserInfo()->name()),
                                             each.followUp.source->getName())
                                  : QStringLiteral(" (%1)").arg(each.followUp.source->getName());
            }
        }
        verdict.choices = results;
        verdict.blocker = results.first().redirector; // a caller that can't ask refuses
    }
    return verdict;
}

AutomatedMoveResult automatedMove(const rules::CardScriptLibrary &library,
                                  const QList<Server_Player *> &players,
                                  const Server_Card *affected,
                                  const Server_Player *affectedController,
                                  const Server_Player *affectedOwner,
                                  const QString &origin,
                                  const QString &destination,
                                  const AutomatedMoveOptions &options)
{
    AutomatedMoveResult out;
    out.verdict =
        moveVerdict(library, players, affected, affectedController, affectedOwner, origin, destination, options.cause,
                    options.cycled, options.planFollowUp, options.causeControllerId, options.foundSearching);
    out.hadChoices = out.verdict.choices.size() >= 2;

    // #4353: CantExile / CantSacrifice for a move of a permanent (a cost checks only the cost forms).
    auto refuseIfProhibited = [&](bool checkSacrifice, bool checkExile) {
        if (!affected || origin != QLatin1String("Battlefield")) {
            return false;
        }
        Server_Game *game = affected->getZone() && affected->getZone()->getPlayer()
                                ? affected->getZone()->getPlayer()->getGame()
                                : nullptr;
        if (!game && !players.isEmpty() && players.first()) {
            game = players.first()->getGame();
        }
        const bool causeTriggered =
            options.causeTriggeredKnown ? options.causeTriggered : (game && game->isResolvingTriggered());
        Server_Player *causePlayer = options.causePlayer;
        if (!causePlayer) {
            int causeId = options.causeControllerId >= 0 ? options.causeControllerId
                                                         : (game ? game->getResolvingControllerId() : -1);
            if (causeId >= 0) {
                for (Server_Player *p : players) {
                    if (p && p->getPlayerId() == causeId) {
                        causePlayer = p;
                        break;
                    }
                }
                if (!causePlayer && game) {
                    causePlayer = qobject_cast<Server_Player *>(game->getPlayers().value(causeId, nullptr));
                }
            }
        }
        QString refusal;
        if (checkSacrifice && options.sacrifice) {
            refusal = moveProhibitedRefusal(affected, true, QStringLiteral("Graveyard"), causePlayer, causeTriggered,
                                            options.forCost);
        }
        if (refusal.isEmpty() && checkExile && !options.forCost) {
            refusal = moveProhibitedRefusal(affected, false, QStringLiteral("Exile"), causePlayer, causeTriggered,
                                            options.forCost);
        }
        if (!refusal.isEmpty()) {
            out.prohibited = true;
            out.refusal = refusal;
            out.verdict.blocker = affected;
            out.verdict.redirector = nullptr;
            out.verdict.zone.clear();
            out.verdict.followUp = MoveFollowUp();
            out.verdict.choices.clear();
            return true;
        }
        return false;
    };

    bool allChoicesExile = !out.verdict.choices.isEmpty();
    for (const MoveChoice &choice : out.verdict.choices) {
        if (choice.zone != QLatin1String(ZoneNames::EXILE)) {
            allChoicesExile = false;
            break;
        }
    }
    const bool wouldExileBeforeChoice = destination == QLatin1String("Exile") ||
                                        out.verdict.zone == QLatin1String(ZoneNames::EXILE) || allChoicesExile;
    if (refuseIfProhibited(true, wouldExileBeforeChoice)) {
        return out;
    }

    if (out.verdict.choices.size() >= 2) {
        const MoveChoice &first = out.verdict.choices.first();
        const auto sameDestination = [](const MoveChoice &a, const MoveChoice &b) {
            return a.zone == b.zone && a.libraryPosition == b.libraryPosition && a.shuffle == b.shuffle &&
                   a.madness == b.madness && a.reveal == b.reveal;
        };
        bool same = true;
        int consequenceCount = 0;
        int consequenceController = -2;
        int picked = -1;
        for (int i = 0; i < out.verdict.choices.size(); ++i) {
            const MoveChoice &choice = out.verdict.choices.at(i);
            same = same && sameDestination(first, choice);
            const bool consequence = choice.effectId >= 0 || choice.retiresEffect || choice.exiledWithEffect ||
                                     !choice.followUp.svar.isEmpty() || !choice.followUp.counterType.isEmpty() ||
                                     choice.followUp.source;
            if (!consequence) {
                continue;
            }
            ++consequenceCount;
            if (picked < 0) {
                picked = i;
                consequenceController = choice.controllerId;
            }
        }
        const bool extraBelongsToChooser =
            consequenceCount == 0 ||
            (consequenceCount == 1 && options.chooserId >= 0 && consequenceController == options.chooserId);
        if (same && extraBelongsToChooser) {
            // Every result sends the card to the same kind of place and at most one extra consequence belongs to the
            // chooser (or there is none): use that result without asking (keeping the richest one when there is one).
            const MoveChoice chosen = out.verdict.choices.at(picked < 0 ? 0 : picked);
            out.verdict.redirector = chosen.redirector;
            out.verdict.zone = chosen.zone;
            out.verdict.libraryPosition = chosen.libraryPosition;
            out.verdict.shuffle = chosen.shuffle;
            out.verdict.madness = chosen.madness;
            out.verdict.reveal = chosen.reveal;
            out.verdict.followUp = chosen.followUp;
            out.verdict.effectId = chosen.effectId;
            out.verdict.retiresEffect = chosen.retiresEffect;
            out.verdict.exiledWithEffect = chosen.exiledWithEffect;
            out.verdict.blocker = nullptr;
            out.verdict.choices.clear();
            if (out.verdict.zone == QLatin1String(ZoneNames::EXILE) && refuseIfProhibited(false, true)) {
                return out;
            }
            planMoveFollowUp(out.verdict, options.planFollowUp);
        } else if (options.ask && options.chooserId >= 0 &&
                   (!options.mayAskChoice || options.mayAskChoice(out.verdict))) {
            if (!askMoveChoice(out.verdict, affected, options.chooserId, options.hidden, options.ask,
                               options.searchSearcherId)) {
                out.pending = true;
                return out; // the question is waiting; the blocker and choices stay
            }
            if (out.verdict.zone == QLatin1String(ZoneNames::EXILE) && refuseIfProhibited(false, true)) {
                return out;
            }
            planMoveFollowUp(out.verdict, options.planFollowUp);
        }
    }
    if (out.verdict.blocker && out.refusal.isEmpty()) {
        out.refusal = QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(out.verdict.blocker));
    }
    return out;
}

bool isPublicCard(const Server_Card *card)
{
    Server_CardZone *zone = card->getZone();
    if (!zone || card->getFaceDown()) {
        return !card->getFaceDown();
    }
    const QString name = zone->getName();
    if (name == QLatin1String(ZoneNames::DECK)) {
        return zone->getAlwaysRevealTopCard() && !zone->getCards().isEmpty() && zone->getCards().first() == card;
    }
    if (name == QLatin1String(ZoneNames::HAND)) {
        return zone->staticRevealedCardIds().contains(card->getId());
    }
    return name != QLatin1String(ZoneNames::SIDEBOARD);
}

bool askMoveChoice(MoveVerdict &verdict,
                   const Server_Card *card,
                   int chooserId,
                   bool hidden,
                   const std::function<bool(const PromptSpec &, QStringList &)> &ask,
                   int searchSearcherId)
{
    if (verdict.choices.size() < 2) {
        return true;
    }
    PromptSpec spec;
    spec.kind = PromptSpec::PickMode;
    spec.responderId = chooserId;
    spec.searchSearcherId = searchSearcherId;
    spec.min = 1;
    spec.max = 1;
    spec.hidesAmounts = hidden; // everyone but the chooser sees only a generic line, never the card's name
    spec.text = hidden || !card ? QStringLiteral("Choose which replacement effect applies")
                                : QStringLiteral("Choose which replacement effect applies to %1").arg(card->getName());
    for (int i = 0; i < verdict.choices.size(); ++i) {
        PromptOption option;
        option.key = QStringLiteral("m%1").arg(i);
        option.label = verdict.choices.at(i).label;
        option.playerId = chooserId;
        spec.options.append(option);
    }
    QStringList keys;
    if (!ask(spec, keys)) {
        return false;
    }
    const int index = keys.size() == 1 ? keys.first().mid(1).toInt() : -1;
    if (index < 0 || index >= verdict.choices.size()) {
        return false;
    }
    const MoveChoice picked = verdict.choices.at(index);
    verdict.redirector = picked.redirector;
    verdict.zone = picked.zone;
    verdict.libraryPosition = picked.libraryPosition;
    verdict.shuffle = picked.shuffle;
    verdict.madness = picked.madness;
    verdict.reveal = picked.reveal;
    verdict.followUp = picked.followUp;
    verdict.effectId = picked.effectId;
    verdict.retiresEffect = picked.retiresEffect;
    verdict.exiledWithEffect = picked.exiledWithEffect;
    verdict.blocker = nullptr;
    verdict.choices.clear();
    return true;
}

void retireSpentPreventShields(Server_Game *game, ResolveRecord &record)
{
    const QList<EndOfTurnBuff> buffs = game->getEotBuffs(); // a copy: the loop removes from the live list
    for (const EndOfTurnBuff &buff : buffs) {
        if (!buff.preventSpent) {
            continue;
        }
        game->removeEotBuffs({buff});
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = QStringLiteral("PreventDamage");
        undoStep.playerId = buff.targetPlayerId;
        undoStep.cardId = buff.targetCardId;
        undoStep.delta = 0; // nothing was left over to take back: undo only puts the spent shield back
        undoStep.addedBuffs = {buff};
        record.steps.append(undoStep);
    }
}

int usePreventShields(Server_Game *game,
                      Server_Player *controller,
                      const Server_Card *card,
                      int amount,
                      ResolveRecord &record,
                      GameEventStorage &ges,
                      int noticePlayerId,
                      const Server_Card *damageSource,
                      const rules::CardScriptLibrary *library,
                      bool combat,
                      bool forceUnpreventable)
{
    const int playerId = controller->getPlayerId();
    // CANT-PREVENT (CR 615.12): damage that can't be prevented is not stopped by a prevention shield, but a redirection
    // shield (Reflect Damage, CR 614.9) still sends it back.
    const Server_AbstractPlayer *sourceController =
        damageSource && damageSource->getZone() ? damageSource->getZone()->getPlayer() : nullptr;
    const bool unpreventable =
        forceUnpreventable ||
        (library && damageCantBePrevented(game, *library, damageSource,
                                          sourceController ? sourceController->getPlayerId() : -1, combat, card));
    const int cardId = card ? card->getId() : -1; // no card: a shield on the player
    int remaining = amount;
    QStringList sources;
    // A shield already spent by this damage event covers the event's other victims first (CR 615.7): taking it out and
    // re-adding it moves it to the back of the list, so walk the spent ones ahead of the rest.
    QList<EndOfTurnBuff> buffs = game->getEotBuffs();
    std::stable_partition(buffs.begin(), buffs.end(), [](const EndOfTurnBuff &b) { return b.preventSpent; });
    for (const EndOfTurnBuff &buff : buffs) {
        if (remaining <= 0) {
            break;
        }
        // CHOOSESOURCE-PREVENT: a shield with no victim filter is on any victim; the others sit on their subject.
        if (buff.preventAmount <= 0 || (buff.preventCombatOnly && !game->inCombatDamageStep()) ||
            (!buff.preventAnyVictim && (buff.targetPlayerId != playerId || buff.targetCardId != cardId))) {
            continue;
        }
        if (unpreventable && !buff.preventReflect) {
            continue;
        }
        // CHOOSESOURCE-PREVENT: a shield tied to a chosen source stops only that source's damage.
        if (buff.preventsOnlyFromSource() && (!damageSource || !Server_Game::preventShieldFrom(buff, damageSource))) {
            continue;
        }
        const int taken = qMin(remaining, buff.preventAmount);
        remaining -= taken;
        // A once-only shield is gone after one damage event, whatever it had left.
        // A once-only shield with no victim filter covers every victim of this one event (CR 615.7): it is kept as
        // spent until the event ends, and the caller retires it then.
        const bool spends = buff.preventOnce && buff.preventAnyVictim;
        const int left = spends ? buff.preventAmount : (buff.preventOnce ? 0 : buff.preventAmount - taken);
        game->removeEotBuffs({buff});
        if (left > 0) {
            EndOfTurnBuff rest = buff;
            rest.preventSpent = spends;
            rest.preventAmount = left >= EndOfTurnBuff::kPreventAll ? EndOfTurnBuff::kPreventAll : left;
            game->addEotBuffs({rest});
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = QStringLiteral("PreventDamage");
        undoStep.playerId = playerId;
        undoStep.cardId = cardId;
        undoStep.delta = left; // what the shield had left; the step's buff is the shield as it was
        undoStep.addedBuffs = {buff};
        record.steps.append(undoStep);
        // RX2: "you gain life equal to the damage prevented this way".
        if (buff.preventGainLifePlayerId >= 0 && taken > 0) {
            if (auto *gainer = qobject_cast<Server_Player *>(game->getPlayers().value(buff.preventGainLifePlayerId))) {
                mutators::changeLife(gainer, ges, taken, &record.steps);
            }
        }
        // Deflecting Palm: "CARDNAME deals that much damage to that source's controller". It is damage: the player's
        // prevention and amount lines (doubling, "prevent N") and effect prevention see it, and a `LifeReduced` line
        // that names damage (Worship) limits it. A shield on that player is not drawn from here, so one in play is
        // reported instead of applied silently.
        if (buff.preventReflect && taken > 0 && damageSource && damageSource->getZone()) {
            auto *reflected = qobject_cast<Server_Player *>(damageSource->getZone()->getPlayer());
            if (reflected && !reflected->getConceded() && reflected->hasLifeCounter()) {
                int dealt = taken;
                bool unreadShield = false;
                bool sourceKeywordsUnread = false;
                if (library) {
                    // The chosen source still deals this damage (CR 614.9 redirects it), so its controller and whether
                    // it was combat damage carry over to the prevention and amount lines the reflected damage meets.
                    const int controllerId = reflected->getPlayerId();
                    if (effectPreventsDamage(game, *library, damageSource, controllerId, reflected, nullptr, dealt,
                                             combat, nullptr)) {
                        dealt = 0;
                    } else {
                        dealt = replacedDamageAmount(game, *library, damageSource, controllerId, reflected, nullptr,
                                                     dealt, combat);
                    }
                    // Lifelink, infect, wither, toxic and "whenever it deals damage" triggers of the source change what
                    // its damage does; the server only takes the life, so say so.
                    const rules::CardFacts facts = serverrules::factsOf(*library, damageSource, false, false);
                    const KeywordDamage kind = keywordDamageOf(facts.keywords);
                    sourceKeywordsUnread = !facts.keywordsKnown || kind.lifelink || kind.minusCounters;
                    for (const QString &keyword : facts.keywords) {
                        const QString name = keyword.section(QLatin1Char(':'), 0, 0).trimmed();
                        sourceKeywordsUnread = sourceKeywordsUnread || name == QLatin1String("Toxic");
                    }
                }
                for (const EndOfTurnBuff &other : game->getEotBuffs()) {
                    if (other.preventSpent) {
                        continue; // already used by this damage event (it may be the shield being used now)
                    }
                    unreadShield = unreadShield ||
                                   (other.preventAmount > 0 && other.targetPlayerId == reflected->getPlayerId() &&
                                    other.targetCardId < 0) ||
                                   (other.preventAmount > 0 && other.preventAnyVictim);
                }
                if (unreadShield || sourceKeywordsUnread) {
                    const QString reason =
                        unreadShield ? QStringLiteral("a prevention shield may change the reflected damage")
                                     : QStringLiteral("the source's damage keywords change the reflected damage");
                    gaplog::noteResolveGap(game, QStringLiteral("partial:reflected-damage"), buff.sourceName, {},
                                           QStringLiteral("PreventDamage"), reason,
                                           QStringLiteral("usePreventShields"));
                    Event_GameLogNotice notice;
                    notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
                    notice.set_card_name(buff.sourceName.toStdString());
                    notice.set_reason((unreadShield ? QStringLiteral("a shield may prevent the damage dealt to %1; "
                                                                     "adjust life by hand")
                                                    : QStringLiteral("the source's keywords (lifelink, infect, wither, "
                                                                     "toxic) may change the damage dealt to %1; "
                                                                     "adjust by hand"))
                                          .arg(reflected->getPlayerName())
                                          .toStdString());
                    ges.enqueueGameEvent(notice, noticePlayerId);
                }
                if (dealt > 0) {
                    mutators::changeLife(reflected, ges, -dealt, &record.steps, true);
                }
            }
        }
        // S5a: the shield's own follow-up (`PreventionSubAbility$`), with the damage it prevented as its amount. The
        // steps are recorded after the shield's, so undo takes them back before restoring the shield.
        if (taken > 0 && buff.preventFollowUpPlayerId >= 0) {
            if (buff.preventFollowUpGainLife) {
                if (auto *gainer =
                        qobject_cast<Server_Player *>(game->getPlayers().value(buff.preventFollowUpPlayerId))) {
                    mutators::changeLife(gainer, ges, taken, &record.steps);
                }
            } else if (!buff.preventFollowUpCounterType.isEmpty() && card) {
                auto *target = const_cast<Server_Card *>(card);
                Server_CardZone *table = target->getZone();
                auto *battlefield = table ? qobject_cast<Server_Player *>(table->getPlayer()) : nullptr;
                if (battlefield && table->getName() == QLatin1String(ZoneNames::TABLE)) {
                    // COUNTER-REPLACE (CR 614.5): "that many plus one" and kin apply to these counters too.
                    const int landing =
                        library ? replacedCounterCount(*library, serverrules::livePlayers(game), target, battlefield,
                                                       buff.preventFollowUpCounterType, taken, controller)
                                : taken;
                    effecthandlers::addCounters(ges, battlefield, table, target, buff.preventFollowUpCounterType,
                                                landing, &record.steps, controller, false);
                }
            }
        }
        if (!buff.sourceName.isEmpty() && !sources.contains(buff.sourceName)) {
            sources.append(buff.sourceName);
        }
    }
    // CR 122.1c: what the prevention shields left is prevented by a shield counter, which comes off.
    if (remaining > 0 && !unpreventable && card && card->getZone() &&
        card->getZone()->getName() == QLatin1String(ZoneNames::TABLE) &&
        card->getCounter(card->counterIdForType(QStringLiteral("shield"))) > 0) {
        auto *target = const_cast<Server_Card *>(card);
        Server_CardZone *table = target->getZone();
        const QString type = QStringLiteral("shield");
        ResolveUndoStep counterStep;
        counterStep.kind = ResolveUndoStep::CardCounter;
        counterStep.playerId = playerId;
        if (mutators::setCardCounterByType(ges, playerId, table, target, type,
                                           target->getCounter(target->counterIdForType(type)) - 1, &counterStep)) {
            record.steps.append(counterStep);
            remaining = 0;
            sources.append(QStringLiteral("shield counter"));
        }
    }
    const int prevented = amount - remaining;
    if (prevented > 0) {
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::DAMAGE_PREVENTED);
        notice.set_card_id(cardId);
        notice.set_card_name(card ? nameOf(card).toStdString() : controller->getPlayerName().toStdString());
        notice.set_value(prevented);
        notice.set_reason(sources.join(QStringLiteral(", ")).toStdString());
        ges.enqueueGameEvent(notice, noticePlayerId);
    }
    return prevented;
}

void addRevealedCards(Event_GameLogNotice &notice, Server_CardZone *library, const QList<int> &ids)
{
    for (int id : ids) {
        // The library is a hidden zone, where getCard() takes a position, not an id.
        const Server_Card *card = nullptr;
        if (library) {
            for (const Server_Card *candidate : library->getCards()) {
                if (candidate->getId() == id) {
                    card = candidate;
                    break;
                }
            }
        }
        if (!card) {
            continue;
        }
        ServerInfo_Card *info = notice.add_revealed_cards();
        info->set_id(id);
        info->set_name(card->getName().toStdString());
        const QString providerId = card->getProviderId();
        if (!providerId.isEmpty()) {
            info->set_provider_id(providerId.toStdString());
        }
    }
}

void noteRevealedDraw(GameEventStorage &ges, Server_Player *drawer, const QList<int> &drawnCardIds)
{
    // Nothing moves, so this is a notice only (the same shape as a Reveal of hand cards): the names become public,
    // the cards stay in the hand. Sent to everyone by default.
    Server_CardZone *hand = drawer ? drawer->getZones().value(ZoneNames::HAND) : nullptr;
    if (!hand || drawnCardIds.isEmpty()) {
        return;
    }
    QStringList names;
    for (const Server_Card *card : hand->getCards()) {
        if (drawnCardIds.contains(card->getId())) {
            names.append(card->getName());
        }
    }
    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::LIBRARY_LOOKED);
    notice.set_zone_name(ZoneNames::HAND);
    notice.set_value(names.size());
    notice.set_reason(QStringLiteral("%1 drew and revealed: %2")
                          .arg(drawer->getPlayerName(), names.join(QStringLiteral(", ")))
                          .toStdString());
    ges.enqueueGameEvent(notice, drawer->getPlayerId());
}

void noticeEffectPrevented(GameEventStorage &ges,
                           int noticePlayerId,
                           const Server_Card *victimCard,
                           int amount,
                           const QString &effectName)
{
    effecthandlers::notice(ges, noticePlayerId, Event_GameLogNotice::DAMAGE_PREVENTED,
                           victimCard ? victimCard->getName() : QString(), effectName, amount,
                           victimCard ? victimCard->getId() : -1);
}

namespace
{
/// One damage line (a Prevention's filters) against this damage. @p holder is the permanent carrying the line (null for
/// an Effect's line, which is not on the battlefield and so is nobody's `Self`); @p holderId its controller.
bool damageLineHits(const rules::CardScriptLibrary &library,
                    const rules::ReplacementSpec::Prevention &p,
                    const Server_Card *holder,
                    int holderId,
                    const Server_Card *source,
                    int sourceControllerId,
                    const Server_Player *victim,
                    const Server_Card *victimCard,
                    bool combat,
                    int amount,
                    int activePlayerId,
                    const CombatState &combatState,
                    const QString &holderChosenColor = {},
                    const QString &holderChosenName = {})
{
    if (combat ? p.nonCombatOnly : p.combatOnly) {
        return false;
    }
    // DAMAGE-PARAMS-2: `PlayerTurn$ True` is the holder's controller's turn; `DamageAmount$ <op><n>` bounds the damage.
    if (p.playerTurn && (!holder || activePlayerId != holderId)) {
        return false;
    }
    if (p.hellbent) {
        const auto *owner = holder && holder->getZone() ? holder->getZone()->getPlayer() : nullptr;
        const Server_CardZone *hand = owner ? owner->getZones().value(ZoneNames::HAND) : nullptr;
        if (!hand || !hand->getCards().isEmpty()) {
            return false;
        }
    }
    if (!p.amountOp.isEmpty() && !valueInBound(p.amountOp, amount, p.amountN)) {
        return false;
    }
    if (p.blockedByHolder || p.blockingHolder) {
        if (!source || !holder) {
            return false;
        }
        // The attacker's entry lists its blockers: the source for `blockedBySource`, the holder for `blockingSource`.
        const auto sourceKey = qMakePair(sourceControllerId, source->getId());
        const auto holderKey = qMakePair(holderId, holder->getId());
        const auto &attacker = p.blockedByHolder ? sourceKey : holderKey;
        const CombatAttack *attack = combatState.findAttack(attacker.first, attacker.second);
        if (!attack || !attack->blockers.contains(p.blockedByHolder ? holderKey : sourceKey)) {
            return false;
        }
    }
    if (p.spellTargetsHolder) {
        // t8-831: the source is a spell on the stack with an arrow from it to the holder.
        const auto *caster = source && source->getZone() && source->getZone()->getName() == ZoneNames::STACK
                                 ? qobject_cast<Server_Player *>(source->getZone()->getPlayer())
                                 : nullptr;
        if (!caster || !holder) {
            return false;
        }
        bool targeted = false;
        for (const Server_Arrow *arrow : caster->getArrows()) {
            targeted = targeted || (arrow && arrow->getStartCard() == source && arrow->getTargetItem() == holder);
        }
        if (!targeted) {
            return false;
        }
    }
    if (!p.anySource) {
        if (!source) {
            return false;
        }
        rules::CardFacts facts =
            serverrules::factsOf(library, source, sourceControllerId == holderId, holder && source == holder,
                                 holder && holder->getParentCard() == source, holder);
        if (!holderChosenColor.isEmpty() || !holderChosenName.isEmpty()) {
            // 504: an Effect's line reads the choice its spell made (`ChosenColor` / `NamedCard`); the source card
            // that holds the line never had it.
            facts.sourceChosenKnown = true;
            if (!holderChosenColor.isEmpty()) {
                facts.sourceChosenColor = holderChosenColor;
            }
            if (!holderChosenName.isEmpty()) {
                facts.sourceChosenName = holderChosenName;
            }
        }
        if (combat) {
            facts.attacking = source->getAttacking();
        }
        if (p.source.matches(facts) != rules::Match::Yes) {
            return false;
        }
    }
    if (p.sharesColorWithSource) {
        // "by another creature": a creature never shares colors with itself for this purpose.
        if (!source || !victimCard || source == victimCard) {
            return false;
        }
        const rules::CardFacts sf = serverrules::factsOf(library, source, sourceControllerId == holderId, false, false);
        const rules::CardFacts vf =
            serverrules::factsOf(library, victimCard, victim->getPlayerId() == holderId, false, false);
        if (!sf.colorsKnown || !vf.colorsKnown) {
            return false;
        }
        bool shared = false;
        for (const QString &c : sf.colors) {
            shared = shared || vf.colors.contains(c);
        }
        if (!shared) {
            return false;
        }
    }
    if (!p.anyTarget) {
        bool hit = false;
        const bool mine = victim->getPlayerId() == holderId;
        if (victimCard) {
            if (p.hasTargetCard) {
                hit = p.targetCard.matches(serverrules::factsOf(
                          library, victimCard, mine, holder && victimCard == holder,
                          holder && holder->getParentCard() == victimCard, holder)) == rules::Match::Yes;
            }
            hit = hit || (p.targetChosenCtrl && holder && holder->getChosenPlayerId() >= 0 &&
                          holder->getChosenPlayerId() == victim->getPlayerId());
        } else {
            hit = p.targetPlayer || (p.targetYou && mine) || (p.targetOpponent && !mine) ||
                  (p.targetEnchantedPlayer && holder && holder->getEnchantedPlayerId() == victim->getPlayerId()) ||
                  (p.targetChosenPlayer && holder && holder->getChosenPlayerId() >= 0 &&
                   holder->getChosenPlayerId() == victim->getPlayerId());
        }
        if (!hit) {
            return false;
        }
    }
    return true;
}

/// S5b: whether the held-set filters of Effect line @p i hold for this damage: the source / damaged card is one the
/// Effect remembers or imprints, or the damaged player is one it remembers. A card victim reads the remembered cards,
/// a player victim the remembered players.
bool heldSetsHold(const serverrules::EffectReplacementSource &entry,
                  int i,
                  const Server_Card *source,
                  int sourceControllerId,
                  const Server_Card *victimCard,
                  const Server_Player *victim)
{
    const auto &[notRemembered, controllerRemembered] = entry.needsSourceForm[i];
    if ((notRemembered && entry.remembered.contains(source)) ||
        (controllerRemembered && !entry.rememberedPlayers.contains(sourceControllerId))) {
        return false;
    }
    if (i < entry.needsTargetController.size() && entry.needsTargetController[i]) {
        const Server_Player *damaged = victim;
        if (!damaged && victimCard && victimCard->getZone()) {
            damaged = qobject_cast<const Server_Player *>(victimCard->getZone()->getPlayer());
        }
        if (!damaged || !entry.rememberedPlayers.contains(damaged->getPlayerId())) {
            return false;
        }
    }
    const auto &[bySource, byTarget] = entry.needsRemembered[i];
    const auto &[impSource, impTarget] = entry.needsImprinted[i];
    if (bySource && !entry.remembered.contains(source)) {
        return false;
    }
    if (byTarget && !(victimCard ? entry.remembered.contains(victimCard)
                                 : victim && entry.rememberedPlayers.contains(victim->getPlayerId()))) {
        return false;
    }
    return (!impSource || entry.imprinted.contains(source)) && (!impTarget || entry.imprinted.contains(victimCard));
}
} // namespace

bool damageCantBePrevented(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           const Server_Card *source,
                           int sourceControllerId,
                           bool combat,
                           const Server_Card *victimCard)
{
    if (!game->getAutomateCardEffects()) {
        return false;
    }
    if (!combat && stopsPreventionItself(game, library, source)) {
        return true;
    }
    return anyCantPrevent(
        game, library,
        [&](const rules::CantPreventStatic &spec, const Server_Card *holder, const Server_Player *controller,
            const serverrules::EffectStaticSource *effect) {
            if (spec.combatOnly && !combat) {
                return false;
            }
            // `Affected$ Creature.IsRemembered`: only damage to a card the Effect remembers.
            if (spec.affectedRemembered && !(effect && victimCard && effect->remembered.contains(victimCard))) {
                return false;
            }
            switch (spec.source) {
                case rules::CantPreventStatic::Any:
                    return true;
                case rules::CantPreventStatic::Self:
                    return holder && holder == source;
                case rules::CantPreventStatic::YourCreatures: // combat damage only, so the source is a creature
                    return source && controller->getPlayerId() == sourceControllerId;
            }
            return false;
        });
}

bool shieldCounterPrevents(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           const Server_Card *source,
                           int sourceControllerId,
                           const Server_Card *victimCard)
{
    return game->getAutomateCardEffects() && victimCard &&
           victimCard->getCounter(victimCard->counterIdForType(QStringLiteral("shield"))) > 0 &&
           !damageCantBePrevented(game, library, source, sourceControllerId, false, victimCard);
}

bool effectPreventsDamage(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Card *source,
                          int sourceControllerId,
                          const Server_Player *victim,
                          const Server_Card *victimCard,
                          int amount,
                          bool combat,
                          QString *effectName,
                          PreventingEffect *by)
{
    if (amount <= 0 || !victim || !game->getAutomateCardEffects()) {
        return false;
    }
    if (damageCantBePrevented(game, library, source, sourceControllerId, combat, victimCard)) {
        return false;
    }
    // KW-PROTECTION: damage from a source the victim permanent has protection from is prevented.
    if (victimCard && source && protectedFrom(library, victimCard, source) == rules::Match::Yes) {
        if (effectName) {
            *effectName = QStringLiteral("protection");
        }
        return true;
    }
    // PUMP-PREVENT: a Pump's `KW$ Prevent all [combat] damage that would be dealt to / by CARDNAME.` is an
    // until-end-of-turn grant on the permanent: damage to it, or from it, is prevented while the buff holds.
    if (victimCard || source) {
        const auto holds = [&](const Server_Card *card, const char *suffix) {
            const Server_CardZone *zone = card ? card->getZone() : nullptr;
            const Server_AbstractPlayer *owner = zone ? zone->getPlayer() : nullptr;
            if (!owner) {
                return false;
            }
            const QString any = QStringLiteral("Prevent all damage that would be dealt ") + QLatin1String(suffix);
            const QString combatOnly =
                QStringLiteral("Prevent all combat damage that would be dealt ") + QLatin1String(suffix);
            bool granted = false;
            for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
                if (buff.targetPlayerId != owner->getPlayerId() || buff.targetCardId != card->getId() ||
                    (buff.duration.tiedToSource() && !game->buffSourceHolds(buff))) {
                    continue;
                }
                // A Debuff's loss wins over every grant, as it does in combatKeywordsOf.
                if (buff.removeKeywords.contains(any) || (combat && buff.removeKeywords.contains(combatOnly))) {
                    return false;
                }
                if (buff.addKeywords.contains(any) || (combat && buff.addKeywords.contains(combatOnly))) {
                    granted = true;
                }
            }
            if (granted) {
                return true;
            }
            // PRINTED-PREVENT: the same sentences printed on the card (K:) or granted by a continuous static are read
            // from the board like any other combat keyword. An unevaluated static (unknown) leaves the list
            // incomplete: only a keyword that is certainly there counts, a missing one is not taken as "prevented"
            // (the caller's refusal paths flag it).
            bool unknown = false;
            QStringList keywords = combatKeywordsOf(library, card, &unknown);
            // #3058: a spell gets the sentence from an `AffectedZone$ Stack` grant (Hidden Retreat).
            keywords.append(grantedStackKeywordsOf(game, library, card).keywords);
            return keywords.contains(any) || (combat && keywords.contains(combatOnly));
        };
        if (holds(victimCard, "to CARDNAME.") || holds(victimCard, "to and dealt by CARDNAME.") ||
            holds(source, "by CARDNAME.") || holds(source, "to and dealt by CARDNAME.")) {
            if (effectName) {
                *effectName = QStringLiteral("damage prevention");
            }
            return true;
        }
    }
    // PLAYER-PROTECTION: a player who gained protection from everything (Pump `Defined$ You`) takes no damage, and one
    // who gained protection from a colour (ProtectionAll `ValidPlayers$ You`) takes none from a source of that colour.
    if (!victimCard) {
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff.targetPlayerId == victim->getPlayerId() && buff.targetCardId == -1 &&
                buff.addKeywords.contains(QString::fromLatin1(rules::kPlayerProtectionKeyword))) {
                if (effectName) {
                    *effectName = QStringLiteral("protection");
                }
                return true;
            }
        }
        const rules::Match colored =
            serverrules::playerProtectedFrom(game, library, victim, source, sourceControllerId);
        if (colored == rules::Match::Yes) {
            if (effectName) {
                *effectName = QStringLiteral("protection");
            }
            return true;
        }
        if (colored == rules::Match::Unknown) {
            gaplog::noteResolveGap(game, QStringLiteral("keyword:Protection.unknown-source"),
                                   source ? source->getName() : QString());
        }
    }
    const auto lineHits = [&](const rules::ReplacementSpec::Prevention &p, const Server_Card *holder, int holderId,
                              const QString &holderColor = {}, const QString &holderName = {}) {
        return damageLineHits(library, p, holder, holderId, source, sourceControllerId, victim, victimCard, combat,
                              amount, game->getActivePlayer(), game->getCombat(), holderColor, holderName);
    };
    // RX1: a once-only line is only the answer when nothing else prevents the damage; it is used up by the caller.
    int retiringId = -1;
    int retiringHits = 0;
    QString retiringName;
    int retiringGainer = -1;
    for (const serverrules::EffectReplacementSource &entry : serverrules::effectReplacementSources(game, library)) {
        for (int i = 0; i < entry.lines.size(); ++i) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*entry.face, entry.lines[i]);
            if (!heldSetsHold(entry, i, source, sourceControllerId, victimCard, victim) ||
                !spec.prevention.supported() ||
                !spec.prevention.redirectTo.isEmpty() || // RX3: sends the damage on (damageRedirect), prevents none
                // S5a: an Effect's line reads `Self` / `EffectSource` against its source card.
                !lineHits(spec.prevention, entry.card, entry.controller->getPlayerId(), entry.chosenColor,
                          entry.chosenName)) {
                continue;
            }
            const bool retires = i < entry.retiresEffect.size() && entry.retiresEffect[i];
            if (!retires || !by) {
                if (effectName) {
                    *effectName = entry.card->getName();
                }
                // t8-487: a turn-long shield that gains life (Chant of Vitu-Ghazi) reports its controller for every
                // prevented amount; the caller adds the life.
                if (!retires && by && i < entry.gainsLife.size() && entry.gainsLife[i]) {
                    by->gainLifePlayerId = entry.controller->getPlayerId();
                }
                return true;
            }
            if (by->spent.contains(entry.effectId)) {
                continue; // used up earlier in this resolve
            }
            if (++retiringHits == 1) {
                retiringId = entry.effectId;
                retiringName = entry.card->getName();
                retiringGainer =
                    i < entry.gainsLife.size() && entry.gainsLife[i] ? entry.controller->getPlayerId() : -1;
            }
        }
    }
    // A face-up permanent's own supported `Prevent$ True` line.
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *holderPlayer = qobject_cast<Server_Player *>(each);
        if (!holderPlayer || holderPlayer->getConceded()) {
            continue;
        }
        for (const Server_Card *holder : serverrules::permanentsOf(holderPlayer)) {
            const rules::CardFace *face =
                (holder->getFaceDown() || holder->isOfferedTrigger()) ? nullptr : faceOf(library, holder);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
                if (spec.kind != rules::ReplacementSpec::DamagePrevention ||
                    !lineHits(spec.prevention, holder, holderPlayer->getPlayerId())) {
                    continue;
                }
                // IsPresent$ / CheckSVar$ gate ("as long as you control another creature"): read from the holder's
                // side, after the cheap filters. An undecidable gate does not prevent (the damage is dealt).
                if (spec.prevention.condition.conditional) {
                    const QList<Server_Player *> live = serverrules::livePlayers(game);
                    rules::BoardView board = serverrules::buildBoard(live, library, holderPlayer, holder,
                                                                     serverrules::anyTypeChangingStatic(live, library));
                    board.yourTurn = game->getActivePlayer() == holderPlayer->getPlayerId();
                    if (spec.prevention.condition.evaluate(spec.prevention.condition.measure(board, face->svars)) !=
                        rules::Match::Yes) {
                        continue;
                    }
                }
                if (effectName) {
                    *effectName = holder->getName();
                }
                return true;
            }
        }
    }
    if (retiringHits > 0) {
        by->effectId = retiringId;
        by->gainLifePlayerId = retiringGainer;
        by->contested = retiringHits > 1 ||
                        game->preventShieldOf(victim->getPlayerId(), victimCard ? victimCard->getId() : -1, source) > 0;
        if (effectName) {
            *effectName = retiringName;
        }
        return true;
    }
    return false;
}

bool retireEffectStatic(Server_Game *game, int effectId, ResolveUndoStep &step)
{
    const QList<EffectStatic> &entries = game->getEffectStatics();
    for (int i = 0; i < entries.size(); ++i) {
        if (entries[i].id != effectId) {
            continue;
        }
        const EffectStatic entry = entries[i];
        game->removeEffectStaticById(effectId);
        serverrules::invalidateActiveEvalCache(game);
        step = ResolveUndoStep();
        step.kind = ResolveUndoStep::Handler;
        step.handler = QStringLiteral("EffectStatic");
        step.playerId = entry.controllerId;
        step.cardId = entry.sourceCardId;
        step.data.insert(QStringLiteral("ended"), true);
        step.data.insert(QStringLiteral("endedIndex"), i);
        step.data.insert(QStringLiteral("endedMoment"), game->effectsNextMoment());
        step.data.insert(QStringLiteral("endedEntry"), QVariant::fromValue(entry));
        return true;
    }
    return false;
}

namespace
{
/// The "prevent that damage and create tokens" line for this combat damage, whether or not it can be prevented. @p line
/// gets the card it comes from.
DamageTokenPrevention tokenPreventionLine(Server_Game *game,
                                          const rules::CardScriptLibrary &library,
                                          const Server_Card *source,
                                          int sourceControllerId,
                                          const Server_Player *victim,
                                          const Server_Card *victimCard,
                                          int amount,
                                          const Server_Card **line = nullptr)
{
    if (amount <= 0 || !victim || !game->getAutomateCardEffects()) {
        return {};
    }
    for (const serverrules::EffectReplacementSource &entry : serverrules::effectReplacementSources(game, library)) {
        for (int i = 0; i < entry.lines.size(); ++i) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*entry.face, entry.lines[i]);
            if (spec.prevention.tokenScript.isEmpty() || !spec.prevention.supported() ||
                !heldSetsHold(entry, i, source, sourceControllerId, victimCard, victim) ||
                // S5a: an Effect's line reads `Self` / `EffectSource` against its source card.
                !damageLineHits(library, spec.prevention, entry.card, entry.controller->getPlayerId(), source,
                                sourceControllerId, victim, victimCard, true, amount, game->getActivePlayer(),
                                game->getCombat(), entry.chosenColor, entry.chosenName)) {
                continue;
            }
            if (line) {
                *line = entry.card;
            }
            return {entry.controller, spec.prevention.tokenScript, entry.card->getName(),
                    spec.prevention.retiresEffect ? entry.effectId : -1};
        }
    }
    return {};
}
} // namespace

DamageTokenPrevention effectTokenPrevention(Server_Game *game,
                                            const rules::CardScriptLibrary &library,
                                            const Server_Card *source,
                                            int sourceControllerId,
                                            const Server_Player *victim,
                                            const Server_Card *victimCard,
                                            int amount)
{
    const DamageTokenPrevention tokens =
        tokenPreventionLine(game, library, source, sourceControllerId, victim, victimCard, amount);
    return tokens.controller && damageCantBePrevented(game, library, source, sourceControllerId, true, victimCard)
               ? DamageTokenPrevention()
               : tokens;
}

const Server_Card *unreadPreventionExtra(Server_Game *game,
                                         const rules::CardScriptLibrary &library,
                                         const Server_Card *source,
                                         int sourceControllerId,
                                         const Server_Player *victim,
                                         const Server_Card *victimCard,
                                         int amount)
{
    if (amount <= 0 || !victim || !damageCantBePrevented(game, library, source, sourceControllerId, true, victimCard)) {
        return nullptr;
    }
    const Server_Card *tokenLine = nullptr;
    tokenPreventionLine(game, library, source, sourceControllerId, victim, victimCard, amount, &tokenLine);
    if (tokenLine) {
        return tokenLine;
    }
    // UNPREVENTABLE-EFFECTS: "that many +1/+1 counters" come on top of the damage, but the lethal-damage check reads
    // the displayed toughness without them, so a creature the counters would save is left to the players. Damage
    // that stays short of the toughness is dealt and the counters put as usual.
    const rules::CardFace *face = (victimCard && !victimCard->getFaceDown()) ? faceOf(library, victimCard) : nullptr;
    for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
        if (!preventsIntoCounters(spec, line) || !countersEvenIfUnpreventable(line) ||
            spec.damageAmount.counterType != QLatin1String("+1/+1") ||
            !damageLineHits(library, spec.damageAmount.filter, victimCard, victim->getPlayerId(), source,
                            sourceControllerId, victim, victimCard, true, amount, game->getActivePlayer(),
                            game->getCombat())) {
            continue;
        }
        const QString pt = victimCard->getPT();
        bool known = false;
        const int toughness =
            pt.contains(QLatin1Char('/')) ? pt.section(QLatin1Char('/'), 1).trimmed().toInt(&known) : 0;
        // CR 120.6: lethal when the marked damage with this damage reaches the toughness.
        const creaturedamage::LethalVerdict verdict =
            known ? creaturedamage::lethalVerdict(library, victimCard, victimCard->getDamage() + amount, toughness,
                                                  amount, false, victimCard->getDamage())
                  : creaturedamage::LethalVerdict::Lethal;
        if (verdict == creaturedamage::LethalVerdict::Lethal || verdict == creaturedamage::LethalVerdict::SourceUnknown) {
            return victimCard;
        }
    }
    return nullptr;
}

int replacedDamageAmount(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         const Server_Card *source,
                         int sourceControllerId,
                         const Server_Player *victim,
                         const Server_Card *victimCard,
                         int amount,
                         bool combat,
                         int *prevented,
                         QString *preventedBy,
                         int *counters,
                         QString *counterType,
                         int shield,
                         int *shieldUsed,
                         bool forceUnpreventable,
                         QString *refusal,
                         QList<int> *retire)
{
    if (prevented) {
        *prevented = 0;
    }
    if (refusal) {
        refusal->clear();
    }
    if (counters) {
        *counters = 0;
    }
    serverrules::BoardEvalScope evalScope(game, library);
    if (shieldUsed) {
        *shieldUsed = 0;
    }
    if (amount <= 0 || !victim) {
        return amount;
    }
    if (!game->getAutomateCardEffects()) {
        const int used = qMax(0, qMin(amount, shield));
        if (shieldUsed) {
            *shieldUsed = used;
        }
        return amount - used;
    }
    // CANT-PREVENT (CR 615.12): the "prevent N" / "prevent half" / "prevent all but N" lines and the shield do nothing
    // to this damage, and the shield keeps all it has. Doubling, tripling, additions, "minus N" and "put that many
    // counters on it instead" are not prevention and still apply.
    const bool unpreventable =
        forceUnpreventable || damageCantBePrevented(game, library, source, sourceControllerId, combat, victimCard);
    if (unpreventable) {
        // A redirecting shield (Reflect Damage, CR 614.9) is not prevention: it still applies (CR 615.12).
        shield = qMin(
            shield, game->preventShieldOf(victim->getPlayerId(), victimCard ? victimCard->getId() : -1, source, true));
    }
    // CR 122.1c: a shield counter prevents the damage and comes off (usePreventShields). It is prevention, so
    // damage that can't be prevented goes through it.
    if (!unpreventable && victimCard &&
        victimCard->getCounter(victimCard->counterIdForType(QStringLiteral("shield"))) > 0) {
        shield = EndOfTurnBuff::kPreventAll;
    }
    // DAMAGE-AMOUNTS: every line is one step of a chain; the order is chosen below, with the counter lines and the
    // prevention shield (CR 616.1).
    enum StepKind
    {
        PreventStep,
        ShieldStep,
        HalfStep,
        HalfStepUp, // `HalfDown`: the other half is prevented, so the damage left is rounded up
        HalveStep,  // `HalfDown` without prevention: the damage itself becomes half, rounded down
        AllButStep,
        MinusStep,
        DoubleStep,
        TripleStep,
        PlusStep,
        RaiseStep, // the powers of the "less than its power becomes its power" lines
        SetStep,   // `VarValue$ <n>`: the damage becomes n
        CountersStep,
    };
    // One DamageDone line that turns this damage into counters.
    struct CounterLine
    {
        const Server_Card *holder = nullptr;
        QString type;
        int fixed = 0;            // a `CounterNum$ <n>` line (Ironscale Hydra); 0 is "that many"
        bool keepsDamage = false; // the line prevents nothing here, but its counters still come (CR 615.12)
    };
    QList<CounterLine> counterLines;
    struct OrderStep
    {
        int kind = 0;
        int n = 0; // the step's number, or the CounterLine index for CountersStep
        QString name;
    };
    QList<OrderStep> chain; // every replacement that applies to this damage event
    int preventN = 0;
    QString preventBy;
    // One DamageAmount line's steps, read against its holder's side of the table. An undecidable gate or count leaves
    // the line out (the damage is dealt).
    const auto applyLine = [&](const rules::CardFace &lineFace, const Server_Card *holder, Server_Player *holderPlayer,
                               const rules::ScriptAbility &line, const rules::ReplacementSpec &spec,
                               std::optional<int> chosenNumber = std::nullopt) {
        int lineAmount = spec.damageAmount.amount;
        if (spec.damageAmount.filter.condition.conditional || !spec.damageAmount.amountVar.isEmpty()) {
            const QList<Server_Player *> live = serverrules::livePlayers(game);
            rules::BoardView board = serverrules::buildBoard(live, library, holderPlayer, holder,
                                                             serverrules::anyTypeChangingStatic(live, library));
            board.yourTurn = game->getActivePlayer() == holderPlayer->getPlayerId();
            board.chosenNumber =
                chosenNumber; // an Effect's `SetChosenNumber$`, read by `Plus.Y` with Y:Count$ChosenNumber
            const rules::StaticCondition &gate = spec.damageAmount.filter.condition;
            if (gate.conditional && gate.evaluate(gate.measure(board, lineFace.svars)) != rules::Match::Yes) {
                return;
            }
            if (!spec.damageAmount.amountVar.isEmpty()) {
                const std::optional<int> counted =
                    rules::CountExpr::parseAmount(spec.damageAmount.amountVar, lineFace.svars).evaluate(board);
                if (!counted) {
                    return;
                }
                lineAmount = qMax(0, *counted);
            }
        }
        switch (spec.damageAmount.mode) {
            case rules::ReplacementSpec::DamageAmount::PreventN:
                preventN += lineAmount;
                preventBy = holder->getName();
                break;
            case rules::ReplacementSpec::DamageAmount::Double:
                chain.append({DoubleStep, 0, {}});
                break;
            case rules::ReplacementSpec::DamageAmount::Triple:
                chain.append({TripleStep, 0, {}});
                break;
            case rules::ReplacementSpec::DamageAmount::Plus:
                chain.append({PlusStep, lineAmount, {}});
                break;
            case rules::ReplacementSpec::DamageAmount::Minus:
                chain.append({MinusStep, spec.damageAmount.amount, {}});
                break;
            case rules::ReplacementSpec::DamageAmount::HalfUp:
                chain.append({HalfStep, 0, holder->getName()});
                break;
            case rules::ReplacementSpec::DamageAmount::HalfDown:
                if (line.param(QStringLiteral("PreventionEffect")).trimmed() == QLatin1String("True")) {
                    chain.append({HalfStepUp, 0, holder->getName()});
                } else {
                    chain.append({HalveStep, 0, {}}); // Ghosts of the Innocent: "deals half that damage, rounded down"
                }
                break;
            case rules::ReplacementSpec::DamageAmount::SetTo:
                chain.append({SetStep, lineAmount, {}});
                break;
            case rules::ReplacementSpec::DamageAmount::PreventAllButN:
                chain.append({AllButStep, spec.damageAmount.amount, holder->getName()});
                break;
            case rules::ReplacementSpec::DamageAmount::ToCounters: {
                const bool keepsDamage = unpreventable && preventsIntoCounters(spec, line);
                // A card's duplicate line is the same replacement effect (Test Twin Venom), so it applies once.
                const bool duplicate =
                    std::any_of(counterLines.cbegin(), counterLines.cend(), [&](const CounterLine &line0) {
                        return line0.holder == holder && line0.type == spec.damageAmount.counterType &&
                               line0.fixed == spec.damageAmount.counterAmount && line0.keepsDamage == keepsDamage;
                    });
                if (!duplicate) {
                    counterLines.append(
                        {holder, spec.damageAmount.counterType, spec.damageAmount.counterAmount, keepsDamage});
                }
                break;
            }
            case rules::ReplacementSpec::DamageAmount::RaiseToPower: {
                const rules::CardFacts facts = serverrules::factsOf(library, holder, true, true, false, holder);
                if (facts.powerKnown) {
                    chain.append({RaiseStep, facts.power, {}});
                }
                break;
            }
        }
    };
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *holderPlayer = qobject_cast<Server_Player *>(each);
        if (!holderPlayer || holderPlayer->getConceded()) {
            continue;
        }
        // A card's own line works on the battlefield and, when it says `ActiveZones$ Command`, from the command zone
        // too (a Vanguard / Plane card, #2292). A card is in one zone, so its line is read once.
        const auto activeInHolderZone = [](const Server_Card *holder, const rules::ScriptAbility &line) {
            const Server_CardZone *zone = holder ? holder->getZone() : nullptr;
            if (!zone || zone->getName() != QLatin1String(ZoneNames::COMMAND)) {
                return true; // the battlefield path is unchanged
            }
            for (const QString &raw :
                 line.param(QStringLiteral("ActiveZones")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                if (raw.trimmed() == QLatin1String("Command")) {
                    return true;
                }
            }
            return false;
        };
        for (const char *zoneName : {ZoneNames::TABLE, ZoneNames::COMMAND}) {
            Server_CardZone *zone = holderPlayer->getZones().value(zoneName);
            for (const Server_Card *holder : zone ? zone->getCards() : QList<Server_Card *>()) {
                if (holder->getFaceDown() || holder->isOfferedTrigger() || !serverrules::exists(holder)) {
                    continue;
                }
                const rules::CardFace *face = faceOf(library, holder);
                for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                    if (!activeInHolderZone(holder, line)) {
                        continue;
                    }
                    const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
                    if (spec.kind == rules::ReplacementSpec::DamageAmountLine &&
                        spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::ToCounters &&
                        (!counters || !victimCard || (spec.damageAmount.countersOnHolder && holder != victimCard) ||
                         (spec.damageAmount.filter.anyTarget && holder != victimCard))) {
                        // The counters go on the damaged card (or on the holder when it is the damaged one); only a
                        // caller that puts them takes these lines.
                        continue;
                    }
                    if (unpreventable &&
                        ((preventsIntoCounters(spec, line) && !countersEvenIfUnpreventable(line)) ||
                         (spec.kind == rules::ReplacementSpec::DamageAmountLine &&
                          (spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::PreventN ||
                           spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::HalfUp ||
                           spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::HalfDown ||
                           spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::PreventAllButN)))) {
                        continue;
                    }
                    // t8-588: a once-only line belongs to an Effect (it retires it); a permanent's copy never applies.
                    if (spec.kind != rules::ReplacementSpec::DamageAmountLine ||
                        spec.damageAmount.filter.retiresEffect ||
                        !damageLineHits(library, spec.damageAmount.filter, holder, holderPlayer->getPlayerId(), source,
                                        sourceControllerId, victim, victimCard, combat, amount, game->getActivePlayer(),
                                        game->getCombat())) {
                        continue;
                    }
                    applyLine(*face, holder, holderPlayer, line, spec);
                }
            }
        }
    }
    // An Effect's DamageDone amount line (a resolving Effect held in the command zone) applies the same steps; its
    // held sets decide whether the source / victim is one the Effect knows.
    for (const serverrules::EffectReplacementSource &entry : serverrules::effectReplacementSources(game, library)) {
        for (int i = 0; i < entry.lines.size(); ++i) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*entry.face, entry.lines[i]);
            if (spec.kind != rules::ReplacementSpec::DamageAmountLine ||
                (spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::ToCounters &&
                 (!counters || !victimCard || (spec.damageAmount.countersOnHolder && entry.card != victimCard) ||
                  (spec.damageAmount.filter.anyTarget && entry.card != victimCard))) ||
                (unpreventable &&
                 (preventsIntoCounters(spec, entry.lines[i]) && !countersEvenIfUnpreventable(entry.lines[i]))) ||
                (unpreventable && (spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::PreventN ||
                                   spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::HalfUp ||
                                   spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::HalfDown ||
                                   spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::PreventAllButN)) ||
                !heldSetsHold(entry, i, source, sourceControllerId, victimCard, victim) ||
                !damageLineHits(library, spec.damageAmount.filter, entry.card, entry.controller->getPlayerId(), source,
                                sourceControllerId, victim, victimCard, combat, amount, game->getActivePlayer(),
                                game->getCombat(), entry.chosenColor, entry.chosenName)) {
                continue;
            }
            // t8-588: a once-only amount line (Desperate Gambit) changes one damage event; the caller that passes
            // @p retire uses the Effect up, and an Effect already listed there is spent.
            if (retire && spec.damageAmount.filter.retiresEffect) {
                if (retire->contains(entry.effectId)) {
                    continue;
                }
                retire->append(entry.effectId);
            }
            applyLine(*entry.face, entry.card, entry.controller, entry.lines[i], spec, entry.chosenNumber);
        }
    }
    if (preventN > 0) {
        chain.append({PreventStep, preventN, preventBy});
    }
    if (shield > 0) {
        chain.append({ShieldStep, shield, {}});
    }
    for (int i = 0; i < counterLines.size(); ++i) {
        chain.append({CountersStep, i, {}});
    }
    // CR 616.1: the affected player orders every replacement effect on this damage event, so the server tries every
    // order and takes the outcome that player wants: more +1/+1 counters (and other helpful counters), fewer -1/-1
    // counters (and other harmful ones), less damage; when those are equal, the one that uses the least shield.
    // Past eight lines the fixed order is used instead of trying them all.
    const auto stepLess = [&](const OrderStep &a, const OrderStep &b) {
        if (a.kind != b.kind) {
            return a.kind < b.kind;
        }
        if (a.kind == CountersStep) {
            const CounterLine &ca = counterLines.at(a.n);
            const CounterLine &cb = counterLines.at(b.n);
            if (ca.type != cb.type) {
                return ca.type < cb.type;
            }
            if (ca.fixed != cb.fixed) {
                return ca.fixed < cb.fixed;
            }
            if (ca.keepsDamage != cb.keepsDamage) {
                return ca.keepsDamage < cb.keepsDamage;
            }
            const QString na = ca.holder ? ca.holder->getName() : QString();
            const QString nb = cb.holder ? cb.holder->getName() : QString();
            return na < nb;
        }
        if (a.n != b.n) {
            return a.n < b.n;
        }
        return a.name < b.name;
    };
    struct Outcome
    {
        int dealt = 0;
        int stopped = 0;
        int shieldUsed = 0;
        QString preventedBy;
        QMap<QString, int> counters;
    };
    const auto apply = [&](const QList<OrderStep> &order) {
        Outcome out;
        out.dealt = amount;
        for (const OrderStep &step : order) {
            const int before = out.dealt;
            switch (step.kind) {
                case PreventStep:
                    out.dealt -= qMin(out.dealt, step.n);
                    out.stopped += before - out.dealt;
                    if (out.dealt != before) {
                        out.preventedBy = step.name;
                    }
                    break;
                case ShieldStep:
                    out.dealt -= qMin(out.dealt, step.n);
                    out.shieldUsed += before - out.dealt;
                    break;
                case HalfStep:
                    out.dealt /= 2;
                    out.stopped += before - out.dealt;
                    if (out.dealt != before) {
                        out.preventedBy = step.name;
                    }
                    break;
                case HalfStepUp:
                    out.dealt -= out.dealt / 2;
                    out.stopped += before - out.dealt;
                    if (out.dealt != before) {
                        out.preventedBy = step.name;
                    }
                    break;
                case HalveStep:
                    out.dealt /= 2;
                    break;
                case AllButStep:
                    out.dealt = qMin(out.dealt, step.n);
                    out.stopped += before - out.dealt;
                    if (out.dealt != before) {
                        out.preventedBy = step.name;
                    }
                    break;
                case MinusStep:
                    out.dealt = qMax(0, out.dealt - step.n);
                    break;
                case DoubleStep:
                    out.dealt *= 2;
                    break;
                case TripleStep:
                    out.dealt *= 3;
                    break;
                case PlusStep:
                    out.dealt += out.dealt > 0 ? step.n : 0;
                    break;
                case RaiseStep:
                    out.dealt = (out.dealt > 0 && out.dealt < step.n) ? step.n : out.dealt;
                    break;
                case SetStep:
                    out.dealt = out.dealt > 0 ? step.n : 0;
                    break;
                case CountersStep: {
                    if (out.dealt <= 0) {
                        break; // the damage was already replaced (or prevented)
                    }
                    const CounterLine &line = counterLines.at(step.n);
                    const int put = line.fixed > 0 ? line.fixed : out.dealt;
                    if (put > 0) {
                        out.counters[line.type] += put;
                    }
                    if (!line.keepsDamage) {
                        out.stopped += out.dealt;
                        out.dealt = 0;
                        if (out.preventedBy.isEmpty() && line.holder) {
                            out.preventedBy = line.holder->getName();
                        }
                    }
                    break;
                }
            }
        }
        return out;
    };
    QStringList counterTypes;
    for (const CounterLine &line : counterLines) {
        if (!counterTypes.contains(line.type)) {
            counterTypes.append(line.type);
        }
    }
    QMap<QString, CounterWish> wishes;
    for (const QString &type : counterTypes) {
        wishes.insert(type, counterWish(type));
    }
    const auto sameWishMetrics = [&](const Outcome &a, const Outcome &b) {
        if (a.dealt != b.dealt) {
            return false;
        }
        for (const QString &type : counterTypes) {
            if (a.counters.value(type, 0) != b.counters.value(type, 0)) {
                return false;
            }
        }
        return true;
    };
    // 1: @p a is better on every wish and strictly better on one; -1: @p b; 2: the wishes conflict.
    const auto compareWishes = [&](const Outcome &a, const Outcome &b) {
        bool better = false;
        bool worse = false;
        if (a.dealt != b.dealt) {
            if (a.dealt < b.dealt) {
                better = true;
            } else {
                worse = true;
            }
        }
        for (const QString &type : counterTypes) {
            const int ca = a.counters.value(type, 0);
            const int cb = b.counters.value(type, 0);
            if (ca == cb) {
                continue;
            }
            const CounterWish wish = wishes.value(type);
            if (wish == CounterWish::Most) {
                if (ca > cb) {
                    better = true;
                } else {
                    worse = true;
                }
            } else if (wish == CounterWish::Fewest) {
                if (ca < cb) {
                    better = true;
                } else {
                    worse = true;
                }
            } else {
                return 2; // an unknown counter kind has no clear wish: leave it to the players
            }
        }
        if (better && worse) {
            return 2;
        }
        if (better) {
            return 1;
        }
        if (worse) {
            return -1;
        }
        return 0;
    };
    QList<Outcome> frontier;
    const auto consider = [&](const Outcome &outcome) {
        for (Outcome &known : frontier) {
            if (sameWishMetrics(known, outcome)) {
                if (outcome.shieldUsed < known.shieldUsed) {
                    known = outcome;
                }
                return;
            }
        }
        for (int i = int(frontier.size()) - 1; i >= 0; --i) {
            if (compareWishes(outcome, frontier.at(i)) == 1) {
                frontier.removeAt(i);
            }
        }
        for (const Outcome &known : frontier) {
            if (compareWishes(known, outcome) == 1) {
                return; // a better order already found
            }
        }
        frontier.append(outcome);
    };
    std::sort(chain.begin(), chain.end(), stepLess);
    consider(apply(chain));
    if (chain.size() > 1 && chain.size() <= 8) {
        QList<OrderStep> order = chain;
        while (std::next_permutation(order.begin(), order.end(), stepLess)) {
            consider(apply(order));
        }
    }
    const auto refuseCounters = [&](const QString &reason) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:damage-counters"), nameOf(victimCard), {},
                               QStringLiteral("DamageDone"), reason, QStringLiteral("resolve"));
        if (refusal) {
            *refusal = reason;
        }
        return amount;
    };
    if (frontier.size() > 1) {
        QStringList holders;
        for (const CounterLine &line : counterLines) {
            const QString name = nameOf(line.holder);
            if (!name.isEmpty() && !holders.contains(name)) {
                holders.append(name);
            }
        }
        const QString listed = holders.isEmpty() ? nameOf(victimCard) : holders.join(QStringLiteral(" and "));
        return refuseCounters(
            QStringLiteral("%1: the replacement effects on this damage pull different ways and no order is clearly "
                           "best; resolve it by hand")
                .arg(listed));
    }
    const Outcome chosen = frontier.first();
    if (chosen.counters.size() > 1) {
        const QStringList kinds = chosen.counters.keys();
        return refuseCounters(
            QStringLiteral("%1 would get both %2 counters from this damage and the server puts one kind at a time; "
                           "resolve it by hand")
                .arg(nameOf(victimCard), kinds.join(QStringLiteral(" and "))));
    }
    if (counters && !chosen.counters.isEmpty()) {
        *counters = chosen.counters.constBegin().value();
        if (counterType) {
            *counterType = chosen.counters.constBegin().key();
        }
    }
    if (shieldUsed) {
        *shieldUsed = chosen.shieldUsed;
    }
    if (prevented) {
        *prevented = chosen.stopped;
    }
    if (preventedBy && chosen.stopped > 0) {
        *preventedBy = chosen.preventedBy;
    }
    return chosen.dealt;
}

DamageRedirect damageRedirect(Server_Game *game,
                              const rules::CardScriptLibrary &library,
                              const Server_Card *source,
                              int sourceControllerId,
                              const Server_Player *victim,
                              const Server_Card *victimCard,
                              int amount,
                              bool combat,
                              const QList<int> &spent)
{
    DamageRedirect out;
    if (amount <= 0 || !victim || !game->getAutomateCardEffects()) {
        return out;
    }
    serverrules::BoardEvalScope evalScope(game, library);
    bool scanPermanents = true;
    if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library)) {
        serverrules::ensureReplacementIndex(*cache);
        scanPermanents = (cache->replacementEventsMask & rules::ReplacementSpec::DamageEvent) != 0;
    }
    const auto refuse = [&](const Server_Card *holder, const QString &reason) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:damage-redirect"), holder ? holder->getName() : QString(),
                               {}, QStringLiteral("DamageDone"), reason, QStringLiteral("resolve"));
        out.refusal = reason;
    };
    int hits = 0;
    // RX3: a resolved Effect's once-only line that sends the damage to a player ("the next time ... that damage is
    // dealt to you / to that source's controller instead"). Used up by the caller, once it deals the damage there.
    QString effectName;
    for (const serverrules::EffectReplacementSource &entry : serverrules::effectReplacementSources(game, library)) {
        for (int i = 0; i < entry.lines.size(); ++i) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*entry.face, entry.lines[i]);
            // t8-831: a chosen-source line is a shield (ChosenSourceShieldEffect), applied by usePreventShields.
            if (spec.prevention.redirectTo.isEmpty() || spec.prevention.chosenSource || !spec.prevention.supported() ||
                spent.contains(entry.effectId)) {
                continue;
            }
            if (!heldSetsHold(entry, i, source, sourceControllerId, victimCard, victim) ||
                // S5a: an Effect's line reads `Self` / `EffectSource` against its source card.
                !damageLineHits(library, spec.prevention, entry.card, entry.controller->getPlayerId(), source,
                                sourceControllerId, victim, victimCard, combat, amount, game->getActivePlayer(),
                                game->getCombat(), entry.chosenColor, entry.chosenName)) {
                continue;
            }
            ++hits;
            effectName = entry.card->getName();
            out.effectId = entry.effectId;
            out.name = effectName;
            out.holder = nullptr;
            out.holderController = nullptr;
            out.player = spec.prevention.redirectTo == QLatin1String("You") ? entry.controller
                                                                            : findLivePlayer(game, sourceControllerId);
            if (!out.player) {
                out = {};
                refuse(nullptr, QStringLiteral("%1 redirects this damage and the server can't tell to whom; "
                                               "deal it by hand")
                                    .arg(effectName));
                return out;
            }
        }
    }
    const QMap<int, Server_AbstractPlayer *> noPlayers;
    for (Server_AbstractPlayer *each : scanPermanents ? game->getPlayers() : noPlayers) {
        auto *holderPlayer = qobject_cast<Server_Player *>(each);
        if (!holderPlayer || holderPlayer->getConceded()) {
            continue;
        }
        for (Server_Card *holder : serverrules::permanentsOf(holderPlayer)) {
            const rules::CardFace *printed = serverrules::printedFaceOf(library, holder);
            if (!printed || printed->replacements.isEmpty() || holder->getFaceDown() || holder->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, holder);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
                // t6-repl-dmg-redirect: "as long as CARDNAME is untapped": the gate is measured from the holder.
                const rules::StaticCondition &gate = spec.damageRedirect.filter.condition;
                if (gate.conditional && serverrules::gateConditionHolds(game, library, gate, *face, holderPlayer,
                                                                        holder) != rules::Match::Yes) {
                    continue;
                }
                if (spec.kind != rules::ReplacementSpec::DamageRedirectLine ||
                    !damageLineHits(library, spec.damageRedirect.filter, holder, holderPlayer->getPlayerId(), source,
                                    sourceControllerId, victim, victimCard, combat, amount, game->getActivePlayer(),
                                    game->getCombat())) {
                    continue;
                }
                ++hits;
                if (hits == 1 || !out.holder) {
                    out.effectId = -1;
                    out.player = nullptr;
                }
                out.holder = holder;
                out.holderController = holderPlayer;
                effectName = holder->getName();
            }
        }
    }
    if (hits == 0) {
        return out;
    }
    if (hits > 1) {
        const QString holderName = effectName;
        out = {};
        refuse(nullptr, QStringLiteral("several effects would redirect this damage (%1 and another); "
                                       "the damaged player picks the order, so deal it by hand")
                            .arg(holderName));
        return out;
    }
    const rules::CardFacts facts =
        out.holder ? serverrules::factsOf(library, out.holder, true, true) : rules::CardFacts();
    if (out.holder && (!facts.typesKnown || !facts.types.contains(QStringLiteral("Creature")))) {
        const Server_Card *holder = out.holder;
        out = {};
        refuse(
            holder,
            QStringLiteral("%1 is not a creature, so the redirected damage is dealt by hand").arg(holder->getName()));
        return out;
    }
    // Prevention, protection, shields and amount lines on the original victim are ordered with the redirect by the
    // damaged player (CR 616.1), so the server only redirects damage nothing else would change.
    int stopped = 0;
    int shieldUsed = 0;
    const int shield = game->preventShieldOf(victim->getPlayerId(), victimCard ? victimCard->getId() : -1, source);
    if (effectPreventsDamage(game, library, source, sourceControllerId, victim, victimCard, amount, combat, nullptr) ||
        replacedDamageAmount(game, library, source, sourceControllerId, victim, victimCard, amount, combat, &stopped,
                             nullptr, nullptr, nullptr, shield, &shieldUsed) != amount ||
        stopped > 0 || shieldUsed > 0) {
        const QString name = effectName;
        const Server_Card *holder = out.holder;
        out = {};
        refuse(holder, QStringLiteral("%1 redirects this damage and another effect also changes it; "
                                      "the damaged player picks the order, so deal it by hand")
                           .arg(name));
        return out;
    }
    // RX3: the damage is dealt to the other player as a fresh event: what would change it there is the player's to
    // order, so anything on that player stops the redirect.
    if (out.player) {
        int destStopped = 0;
        int destShieldUsed = 0;
        const int destShield = game->preventShieldOf(out.player->getPlayerId(), -1, source);
        if (effectPreventsDamage(game, library, source, sourceControllerId, out.player, nullptr, amount, combat,
                                 nullptr) ||
            replacedDamageAmount(game, library, source, sourceControllerId, out.player, nullptr, amount, combat,
                                 &destStopped, nullptr, nullptr, nullptr, destShield, &destShieldUsed) != amount ||
            destStopped > 0 || destShieldUsed > 0) {
            const QString name = effectName;
            out = {};
            refuse(nullptr, QStringLiteral("%1 redirects this damage and another effect also changes it where it is "
                                           "sent; the damaged player picks the order, so deal it by hand")
                                .arg(name));
        }
    }
    return out;
}

DamageBodyHit damageBody(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         const Server_Card *source,
                         int sourceControllerId,
                         const Server_Player *victim,
                         const Server_Card *victimCard,
                         int amount,
                         bool combat,
                         const QList<int> &spent)
{
    DamageBodyHit out;
    if (amount <= 0 || !victim || !game->getAutomateCardEffects()) {
        return out;
    }
    serverrules::BoardEvalScope evalScope(game, library);
    if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library)) {
        serverrules::ensureReplacementIndex(*cache);
        // t8-960: a line an Animate granted lives on the buff, not on any printed face the index reads.
        if (!hasAnyGrantedLines(game, GrantedLineKind::DamageLines) &&
            (cache->replacementEventsMask & rules::ReplacementSpec::DamageEvent) == 0) {
            return out;
        }
    }
    const auto refuse = [&](const Server_Card *holder, const QString &reason) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:damage-body"), holder ? holder->getName() : QString(), {},
                               QStringLiteral("DamageDone"), reason, QStringLiteral("resolve"));
        out = {};
        out.refusal = reason;
    };
    int hits = 0;
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *holderPlayer = qobject_cast<Server_Player *>(each);
        if (!holderPlayer || holderPlayer->getConceded()) {
            continue;
        }
        for (Server_Card *holder : serverrules::permanentsOf(holderPlayer)) {
            const rules::CardFace *printed = serverrules::printedFaceOf(library, holder);
            if (!printed || printed->replacements.isEmpty() || holder->getFaceDown() || holder->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, holder);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
                // t6-repl-dmg-redirect: a permanent's own line may be gated ("while equipped"): measure it here.
                const rules::StaticCondition &gate = spec.damageBody.filter.condition;
                if (gate.conditional && serverrules::gateConditionHolds(game, library, gate, *face, holderPlayer,
                                                                        holder) != rules::Match::Yes) {
                    continue;
                }
                if (spec.kind != rules::ReplacementSpec::DamageBodyLine ||
                    !damageLineHits(library, spec.damageBody.filter, holder, holderPlayer->getPlayerId(), source,
                                    sourceControllerId, victim, victimCard, combat, amount, game->getActivePlayer(),
                                    game->getCombat())) {
                    continue;
                }
                ++hits;
                out.holder = holder;
                out.holderController = holderPlayer;
                out.body = spec.damageBody;
                out.spec = spec;
                out.effectId = -1;
            }
        }
    }
    // t8-960: a DamageBodyLine an Animate granted until end of turn (Sokrates): judged like the permanent's own line,
    // read from the animating card's face where its SVars live. The shared accessor drops a line a later ability loss
    // took away; if the loss order can't be told, the damage is left to the players.
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.sourceName.isEmpty()) {
            continue;
        }
        auto *holderPlayer = qobject_cast<Server_Player *>(game->getPlayers().value(buff.targetPlayerId, nullptr));
        Server_Card *holder = serverrules::tableCard(game, buff.targetPlayerId, buff.targetCardId);
        if (!holder || holder->getFaceDown()) {
            continue;
        }
        const QList<LiveGrantedLine> grantedLines = liveGrantedLines(game, buff, holder, GrantedLineKind::DamageLines);
        if (grantedLines.isEmpty()) {
            continue;
        }
        const auto lookup = library.find(buff.sourceName);
        if (!lookup) {
            continue;
        }
        const int index = lookup.script->faceIndex(buff.sourceName);
        const rules::CardFace &grantor = lookup.script->faces[index >= 0 ? index : lookup.face];
        for (const LiveGrantedLine &granted : grantedLines) {
            for (const QString &name : granted.lines) {
                if (!grantor.svars.contains(name)) {
                    continue;
                }
                const rules::ReplacementSpec spec =
                    rules::cachedReplacementSpec(grantor, rules::ScriptAbility::parse(grantor.svars.value(name)));
                if (spec.kind != rules::ReplacementSpec::DamageBodyLine ||
                    !damageLineHits(library, spec.damageBody.filter, holder, holderPlayer->getPlayerId(), source,
                                    sourceControllerId, victim, victimCard, combat, amount, game->getActivePlayer(),
                                    game->getCombat())) {
                    continue;
                }
                if (!granted.certain) {
                    refuse(holder, QStringLiteral("%1's granted replacement may be lost to an ability-removing effect; "
                                                  "resolve it by hand")
                                       .arg(holder->getName()));
                    return out;
                }
                ++hits;
                out.holder = holder;
                out.holderController = holderPlayer;
                out.body = spec.damageBody;
                out.spec = spec;
                out.effectId = -1;
            }
        }
    }
    // S5b: a resolved Effect's DamageBodyLine, judged with the Effect's card as the line's holder and the held sets
    // it remembers read by its source / target selectors. Only the lines this slice reads: a remembered selector, or
    // a body that sends the damage to what the Effect remembers.
    for (const serverrules::EffectReplacementSource &entry : serverrules::effectReplacementSources(game, library)) {
        if (spent.contains(entry.effectId)) {
            continue; // a once-only Effect used up earlier in this resolve
        }
        for (int i = 0; i < entry.lines.size(); ++i) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*entry.face, entry.lines[i]);
            const auto &[bySource, byTarget] = entry.needsRemembered[i];
            const bool inSlice =
                (spec.damageBody.api == rules::ReplacementSpec::DamageBody::Redirect &&
                 (bySource || byTarget ||
                  spec.damageBody.redirectTo == rules::ReplacementSpec::DamageBody::Remembered ||
                  // t8-627: a redirect to the Effect's card or its controller
                  spec.damageBody.redirectTo == rules::ReplacementSpec::DamageBody::Holder ||
                  spec.damageBody.redirectTo == rules::ReplacementSpec::DamageBody::Controller)) ||
                // t8-483: an Effect-held run chain the damage chain planner can run (Soul Echo's "remove an echo
                // counter instead") is planned like a permanent's, with the Effect's card as its source.
                (spec.damageBody.api == rules::ReplacementSpec::DamageBody::Chain && spec.bodySupported(*entry.face));
            // CR 614.9: a redirect to the Effect's own card has nowhere to send the damage once that permanent has
            // left the battlefield (Kjeldoran Royal Guard dies): the line is skipped and the damage is dealt normally.
            const bool holderGone = spec.damageBody.api == rules::ReplacementSpec::DamageBody::Redirect &&
                                    spec.damageBody.redirectTo == rules::ReplacementSpec::DamageBody::Holder &&
                                    (!entry.card || !entry.card->getZone() ||
                                     entry.card->getZone()->getName() != QLatin1String(ZoneNames::TABLE));
            if (spec.kind != rules::ReplacementSpec::DamageBodyLine || !inSlice || holderGone ||
                !heldSetsHold(entry, i, source, sourceControllerId, victimCard, victim) ||
                !damageLineHits(library, spec.damageBody.filter, entry.card, entry.controller->getPlayerId(), source,
                                sourceControllerId, victim, victimCard, combat, amount, game->getActivePlayer(),
                                game->getCombat(), entry.chosenColor, entry.chosenName)) {
                continue;
            }
            ++hits;
            out.holder = const_cast<Server_Card *>(entry.card);
            out.holderController = entry.controller;
            out.body = spec.damageBody;
            out.spec = spec;
            for (const Server_Card *card : entry.remembered) {
                out.rememberedCards.append(const_cast<Server_Card *>(card));
            }
            out.rememberedPlayers = entry.rememberedPlayers;
            out.effectId = entry.effectId;
            out.retiresEffect = i < entry.retiresEffect.size() && entry.retiresEffect[i];
        }
    }
    if (hits == 0) {
        return out;
    }
    const Server_Card *holder = out.holder;
    if (hits > 1) {
        refuse(nullptr, QStringLiteral("several permanents would replace this damage (%1 and another); "
                                       "the damaged player picks the order, so deal it by hand")
                            .arg(holder->getName()));
        return out;
    }
    if (out.body.prevention && damageCantBePrevented(game, library, source, sourceControllerId, combat, victimCard)) {
        if (victimCard) {
            // CR 615.12: damage that can't be prevented is dealt whatever a preventing line says. The rest of an
            // `AlwaysReplace$` run chain still happens (Weeping Angel's shuffle); another body has nothing to do.
            if (!(out.body.alwaysReplace && out.body.api == rules::ReplacementSpec::DamageBody::Chain && combat)) {
                out = {};
                return out;
            }
            // CR 616.1: another effect that changes this damage still needs the player's order, so the checks below
            // run for the chain too.
            out.dealsToo = true;
        } else {
            refuse(holder, QStringLiteral("%1 replaces this damage but it can't be prevented; deal it by hand")
                               .arg(holder->getName()));
            return out;
        }
    }
    // Other effects on the same damage are ordered by the damaged player (CR 616.1): only damage nothing else
    // would change gets the body, and then the body takes all of it.
    int stopped = 0;
    int shieldUsed = 0;
    const int shield = game->preventShieldOf(victim->getPlayerId(), victimCard ? victimCard->getId() : -1, source);
    if (effectPreventsDamage(game, library, source, sourceControllerId, victim, victimCard, amount, combat, nullptr) ||
        replacedDamageAmount(game, library, source, sourceControllerId, victim, victimCard, amount, combat, &stopped,
                             nullptr, nullptr, nullptr, shield, &shieldUsed) != amount ||
        stopped > 0 || shieldUsed > 0) {
        refuse(holder, QStringLiteral("%1 replaces this damage and another effect also changes it; "
                                      "the damaged player picks the order, so deal it by hand")
                           .arg(holder->getName()));
    }
    return out;
}

QList<std::pair<int, int>>
untapRestrictedCards(Server_Game *game, const rules::CardScriptLibrary &library, int activePlayerId)
{
    QList<std::pair<int, int>> out;
    if (!game->getAutomateCardEffects()) {
        return out;
    }
    auto *active = qobject_cast<Server_Player *>(game->getPlayers().value(activePlayerId, nullptr));
    if (!active || active->getConceded()) {
        return out;
    }
    serverrules::BoardEvalScope evalScope(game, library);
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *holderPlayer = qobject_cast<Server_Player *>(each);
        if (!holderPlayer || holderPlayer->getConceded()) {
            continue;
        }
        for (const Server_Card *holder : serverrules::permanentsOf(holderPlayer)) {
            if (holder->getFaceDown() || holder->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *printed = serverrules::printedFaceOf(library, holder);
            if (!printed || printed->replacements.isEmpty()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, holder);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
                if (spec.kind != rules::ReplacementSpec::UntapPrevention) {
                    continue;
                }
                if (spec.untapBlock.condition.conditional &&
                    serverrules::gateConditionHolds(game, library, spec.untapBlock.condition, *face, holderPlayer,
                                                    holder) != rules::Match::Yes) {
                    continue;
                }
                for (const Server_Card *card : serverrules::permanentsOf(active)) {
                    if (!card->getTapped() || card->getFaceDown() || card->isOfferedTrigger()) {
                        continue;
                    }
                    const rules::CardFacts facts = serverrules::factsOf(
                        library, card, holderPlayer == active, card == holder, holder->getParentCard() == card, holder);
                    const std::pair<int, int> entry{activePlayerId, card->getId()};
                    if (spec.untapBlock.validCard.matches(facts) == rules::Match::Yes && !out.contains(entry)) {
                        out.append(entry);
                    }
                }
            }
        }
    }
    // An Animate-granted "doesn't untap during your untap step while it has a <type> counter" line.
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.untapHeldCounter.isEmpty() || buff.targetPlayerId != activePlayerId) {
            continue;
        }
        for (const Server_Card *card : serverrules::permanentsOf(active)) {
            const int counterId = card->counterIdForType(buff.untapHeldCounter);
            const std::pair<int, int> entry{activePlayerId, card->getId()};
            if (card->getId() == buff.targetCardId && card->getTapped() && counterId >= 0 &&
                card->getCounter(counterId) > 0 && !out.contains(entry)) {
                out.append(entry);
            }
        }
    }
    // C4: an Effect's `Event$ Untap | ValidCard$ <selector>.IsRemembered` line holds the cards it remembers.
    for (const serverrules::EffectReplacementSource &effect : serverrules::effectReplacementSources(game, library)) {
        for (int i = 0; i < effect.lines.size(); ++i) {
            rules::ReplacementSpec::UntapBlock block;
            if (effect.lines[i].api != QLatin1String("Untap") ||
                !rules::ReplacementSpec::parseEffectUntapBlock(effect.lines[i], block)) {
                continue;
            }
            // `Player.Activator`: the step of the effect's controller; `Player.IsRemembered`: the step of the player
            // the effect remembers; `You`: the one of the card's controller, which is whoever's table is scanned.
            if (block.activator && (!effect.controller || effect.controller->getPlayerId() != activePlayerId)) {
                continue;
            }
            if (block.rememberedPlayer && !effect.rememberedPlayers.contains(activePlayerId)) {
                continue;
            }
            if (block.condition.conditional && effect.face && effect.controller &&
                serverrules::gateConditionHolds(game, library, block.condition, *effect.face, effect.controller,
                                                effect.card) != rules::Match::Yes) {
                continue;
            }
            for (const Server_Card *card : serverrules::permanentsOf(active)) {
                if (!card->getTapped() || card->getFaceDown() || card->isOfferedTrigger() ||
                    (block.rememberedCards && !effect.remembered.contains(card))) {
                    continue;
                }
                rules::CardFacts facts = serverrules::factsOf(library, card, effect.controller == active, false, false);
                if (block.rememberedCards) {
                    facts.rememberedKnown = true;
                    facts.isRemembered = true;
                }
                const std::pair<int, int> entry{activePlayerId, card->getId()};
                if (block.validCard.matches(facts) == rules::Match::Yes && !out.contains(entry)) {
                    out.append(entry);
                }
            }
        }
    }
    return out;
}

QList<UntapCounterTake>
untapCounterTakes(Server_Game *game, const rules::CardScriptLibrary &library, int activePlayerId)
{
    QList<UntapCounterTake> out;
    if (!game->getAutomateCardEffects()) {
        return out;
    }
    auto *active = qobject_cast<Server_Player *>(game->getPlayers().value(activePlayerId, nullptr));
    Server_CardZone *activeTable =
        (active && !active->getConceded()) ? active->getZones().value(ZoneNames::TABLE) : nullptr;
    if (!activeTable) {
        return out;
    }
    serverrules::BoardEvalScope evalScope(game, library);
    const auto take = [&](const rules::CardFace &face, const rules::ScriptAbility &line, Server_Player *holderPlayer,
                          const Server_Card *holder) {
        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(face, line);
        if (spec.kind != rules::ReplacementSpec::UntapCounterRemoval) {
            return;
        }
        if (spec.untapCounter.condition.conditional &&
            serverrules::gateConditionHolds(game, library, spec.untapCounter.condition, face, holderPlayer, holder) !=
                rules::Match::Yes) {
            return;
        }
        for (const Server_Card *card : activeTable->getCards()) {
            if (!card->getTapped() || card->getFaceDown() || card->getPhasedOut() || card->isOfferedTrigger() ||
                std::any_of(out.cbegin(), out.cend(),
                            [card](const UntapCounterTake &t) { return t.cardId == card->getId(); })) {
                continue;
            }
            const rules::CardFacts facts = serverrules::factsOf(library, card, holderPlayer == active, card == holder,
                                                                holder->getParentCard() == card, holder);
            if (spec.untapCounter.validCard.matches(facts) == rules::Match::Yes) {
                out.append({card->getId(), spec.untapCounter.counterType, spec.untapCounter.amount,
                            spec.untapCounter.untapIfRemoved});
            }
        }
    };
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *holderPlayer = qobject_cast<Server_Player *>(each);
        if (!holderPlayer || holderPlayer->getConceded()) {
            continue;
        }
        for (const Server_Card *holder : serverrules::permanentsOf(holderPlayer)) {
            if (holder->getFaceDown() || holder->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *printed = serverrules::printedFaceOf(library, holder);
            if (!printed || printed->replacements.isEmpty()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, holder);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                take(*face, line, holderPlayer, holder);
            }
        }
    }
    // A line a Continuous static granted (`AddReplacementEffect$`): the receiver is the card the source names, the
    // grantor's face holds the SVars.
    for (const serverrules::EffectReplacementSource &source : serverrules::effectReplacementSources(game, library)) {
        if (source.effectId >= 0 || !source.face || !source.card || !source.controller || source.card->getPhasedOut()) {
            continue;
        }
        for (const rules::ScriptAbility &line : source.lines) {
            take(*source.face, line, source.controller, source.card);
        }
    }
    return out;
}

QString turnFaceUpRefusal(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Card *card,
                          Server_Player *controller)
{
    if (turnFaceUpBlocked(game, library, card, controller)) {
        return QStringLiteral("a replacement effect keeps this permanent from being turned face up");
    }
    if (!turnFaceUpCounters(game, library, const_cast<Server_Card *>(card), controller)) {
        return QStringLiteral("the counters it gets as it turns face up can't be read");
    }
    return {};
}

std::optional<QList<std::pair<QString, int>>> turnFaceUpCounters(Server_Game *game,
                                                                 const rules::CardScriptLibrary &library,
                                                                 Server_Card *card,
                                                                 Server_Player *controller)
{
    QList<std::pair<QString, int>> out;
    if (!game || !card || !controller) {
        return out;
    }
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face) {
        return out;
    }
    const QList<Server_Player *> live = serverrules::livePlayers(game);
    for (const rules::ScriptAbility &line : face->replacements) {
        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
        if (spec.kind != rules::ReplacementSpec::TurnFaceUpCounterLine) {
            continue;
        }
        int base = spec.turnFaceUpCounters.counterNum;
        if (!spec.turnFaceUpCounters.counterExpr.isEmpty()) {
            // The permanent is face up by now, so its own board entry and SVars answer the amount (X and the like).
            EffectPlanContext ctx;
            ctx.game = game;
            ctx.caster = controller;
            ctx.library = &library;
            ctx.spell = card;
            ctx.sourcePermanent = card;
            ctx.svars = &face->svars;
            ctx.players = live;
            if (!evalAmount(spec.turnFaceUpCounters.counterExpr, ctx, &base)) {
                return std::nullopt; // unreadable: the turn-up is refused, never run with the counters dropped
            }
            if (base <= 0) {
                continue; // a readable zero puts no counters; the permanent still turns face up
            }
        }
        for (const QString &type : spec.turnFaceUpCounters.counterTypes) {
            const int amount = replacedCounterCount(library, live, card, controller, type, base, controller);
            if (amount > 0) {
                out.append({type, amount});
            }
        }
    }
    return out;
}

QList<std::pair<QString, int>> applyTurnFaceUpCounters(GameEventStorage &ges,
                                                       Server_Player *controller,
                                                       Server_CardZone *table,
                                                       Server_Card *card,
                                                       const QList<std::pair<QString, int>> &counters)
{
    QList<std::pair<QString, int>> put;
    for (const auto &[type, amount] : counters) {
        const int before = card->getCounter(card->counterIdForType(type));
        effecthandlers::addCounters(ges, controller, table, card, type, amount, nullptr, controller, false);
        if (card->getCounter(card->counterIdForType(type)) != before) {
            put.append({type, amount});
        }
    }
    return put;
}

void undoTurnFaceUpCounters(GameEventStorage &ges,
                            int playerId,
                            Server_CardZone *table,
                            Server_Card *card,
                            const QList<std::pair<QString, int>> &counters)
{
    for (const auto &[type, amount] : counters) {
        const int left = card->getCounter(card->counterIdForType(type)) - amount;
        mutators::setCardCounterByType(ges, playerId, table, card, type, qMax(0, left));
    }
}

TriggerEvent damageEvent(const rules::CardScriptLibrary &library,
                         Server_Card *source,
                         int sourceController,
                         Server_Player *victim,
                         Server_Card *victimCard,
                         bool combat,
                         bool sourceAttacking,
                         int amount)
{
    Server_Game *game = victim ? victim->getGame() : nullptr;
    if (!game && source && source->getZone() && source->getZone()->getPlayer()) {
        game = source->getZone()->getPlayer()->getGame();
    }
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (game) {
        evalScope.emplace(game, library);
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::DamageDone;
    event.eventAmount = amount;
    event.subject = source;
    event.damageSourceZoneChanges = source->getZoneChanges();
    serverrules::applyPublicIdentity(event, source);
    event.controllerId = sourceController;
    event.ownerId = source->getOwnerPlayerId();
    event.facts = serverrules::factsOf(library, source, true, true);
    event.facts.attacking = sourceAttacking;
    event.damagedPlayerId = victim->getPlayerId();
    // The damaged player, or the controller of the damaged permanent: `Defined$ TriggeredDefendingPlayer`
    // reads it from the offer's record (the attack events fill the same field).
    event.defenderPlayerId = victim->getPlayerId();
    event.combatDamage = combat;
    if (combat && game) {
        event.turnPlayerId = game->getActivePlayer(); // the attacking player (Defined$ AttackingPlayer)
    }
    if (victimCard) {
        event.damagedCard = victimCard;
        event.damagedZoneChanges = victimCard->getZoneChanges();
        event.damagedMarkedAtEvent = victimCard->getDamage();
        event.damagedFacts = serverrules::factsOf(library, victimCard, false);
    } else {
        event.damageToPlayer = true;
    }
    return event;
}

void applyTriggeredTargetFacts(rules::CardFacts &facts, const Server_Card *offer, int controllerId)
{
    if (offer && offer->isOfferedTrigger()) {
        const TriggerEventRecord &event = offer->getOfferedEvent();
        // CONTROLLER-REFS: the controllers `ControlledBy TriggeredCardController` / `TriggeredTargetController` /
        // `TriggeredSourceSAController` name. -1 stays unknown, never a guessed player.
        facts.triggeredCardControllerId = event.cardController;
        facts.triggeredSourceControllerId = event.damageSourceController;
        if (event.damagedPlayer >= 0) {
            facts.triggeredTargetControllerId = event.damagedPlayer;
        } else if (Server_Card *damaged = event.damagedCardPtr();
                   damaged && damaged->getZone() && damaged->getZone()->getPlayer() &&
                   // Only a permanent still on the table has a controller to read: a card that died to the damage
                   // sits in its owner's graveyard, which would name the owner (Kusari-Gama on a stolen blocker).
                   damaged->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
            facts.triggeredTargetControllerId = damaged->getZone()->getPlayer()->getPlayerId();
        }
    }
    if (offer && offer->isOfferedTrigger() && offer->getOfferedEvent().damagedPlayer >= 0) {
        facts.triggeredTargetKnown = true;
        facts.controlledByTriggeredTarget = offer->getOfferedEvent().damagedPlayer == controllerId;
    }
    if (offer && offer->isOfferedTrigger() && offer->getOfferedEvent().defendingPlayer >= 0) {
        facts.triggeredDefenderKnown = true;
        facts.controlledByTriggeredDefender = offer->getOfferedEvent().defendingPlayer == controllerId;
        // COMBAT-REFS: `TriggeredAttackedTarget` names the attacked player, which `attacking <spec>` reads.
        facts.ownedBy.triggeredDefender = offer->getOfferedEvent().defendingPlayer;
    }
    if (offer && offer->isOfferedTrigger() && offer->getOfferedEvent().player >= 0) {
        facts.triggeredPlayerKnown = true;
        facts.controlledByTriggeredPlayer = offer->getOfferedEvent().player == controllerId;
    }
    // `ControlledBy TriggeredAttackingPlayer`: the controller of the attacker the trigger carries.
    if (offer && offer->isOfferedTrigger() && offer->getOfferedEvent().attackerController >= 0) {
        facts.triggeredAttackerKnown = true;
        facts.controlledByTriggeredAttacker = offer->getOfferedEvent().attackerController == controllerId;
    }
    // A reflexive trigger (`ImmediateTrigger`) carries the players of the trigger that spawned it: `Spawner>...`.
    if (offer && offer->isOfferedTrigger() && offer->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
        const TriggerEventRecord &event = offer->getOfferedEvent();
        facts.ownedBy.spawnerTarget = event.damagedPlayer;
        facts.ownedBy.spawnerDefender = event.defendingPlayer;
        facts.ownedBy.spawnerPlayer = event.player;
        if (event.damagedPlayer >= 0) {
            facts.spawnerTargetKnown = true;
            facts.controlledBySpawnerTarget = event.damagedPlayer == controllerId;
        }
        if (event.defendingPlayer >= 0) {
            facts.spawnerDefenderKnown = true;
            facts.controlledBySpawnerDefender = event.defendingPlayer == controllerId;
        }
        if (event.player >= 0) {
            facts.spawnerPlayerKnown = true;
            facts.controlledBySpawnerPlayer = event.player == controllerId;
        }
    }
}

QList<QPair<int, int>> offerDamage(Server_Game *game, QList<TriggerEvent> events, GameEventStorage &ges)
{
    QList<QPair<int, int>> created;
    if (events.isEmpty() || !game->getAutomateCardEffects()) {
        return created;
    }
    // CR 120.4a: damage beyond what a creature's toughness takes is excess. The marked damage is on the creature by
    // now, so what this deal added past its toughness is the excess; a second hit on the same creature in the batch
    // only counts what the first left over. The excess is its own event (`excessDamage`), seen only by ExcessDamage
    // watchers and never tallied as damage again.
    QList<TriggerEvent> excessEvents;
    const auto hasWatcher = [game]() {
        Server_Room *room = game->getRoom();
        const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
        if (!library) {
            return false;
        }
        for (Server_Player *owner : serverrules::livePlayers(game)) {
            for (const Server_Card *card : serverrules::permanentsOf(owner)) {
                const rules::CardFace *face = serverrules::faceOf(*library, card);
                if (face &&
                    std::any_of(face->triggers.cbegin(), face->triggers.cend(),
                                [](const rules::ScriptAbility &t) { return t.api == QLatin1String("ExcessDamage"); })) {
                    return true;
                }
            }
        }
        return false;
    };
    QHash<const QObject *, int> batchDamage; // per damaged creature: this deal's damage, then what is left to place
    for (const TriggerEvent &event : events) {
        if (!event.damageToPlayer && event.damagedCard && event.eventAmount > 0 && event.damagedFacts.powerKnown) {
            batchDamage[event.damagedCard.data()] += event.eventAmount;
        }
    }
    // The marked damage once this deal is in: the card's own count, unless it died meanwhile (a death clears it),
    // then the largest count an event saw.
    QHash<const QObject *, int> marked;
    for (const TriggerEvent &event : events) {
        const auto *victim = qobject_cast<const Server_Card *>(event.damagedCard.data());
        if (event.damageToPlayer || !victim) {
            continue;
        }
        int &best = marked[victim];
        best = qMax(best, event.damagedMarkedAtEvent);
        if (victim->getZoneChanges() == event.damagedZoneChanges) {
            best = qMax(best, victim->getDamage());
        }
    }
    Server_Room *room = game->getRoom();
    const rules::CardScriptLibrary *library = room && room->getServer() ? room->getServer()->getCardScriptLibrary()
                                                                        : nullptr;
    QHash<const QObject *, int> placed; // per damaged creature: damage placed so far, beyond what it had before
    QHash<const QObject *, bool> lethalTaken; // whether an earlier event of this deal already dealt lethal damage
    for (const TriggerEvent &event : events) {
        const auto *victim = qobject_cast<const Server_Card *>(event.damagedCard.data());
        if (event.damageToPlayer || !victim || event.eventAmount <= 0 || event.excessDamage || !library) {
            continue;
        }
        if (!event.damagedFacts.powerKnown) {
            // The excess can't be judged without the toughness, so an ExcessDamage watcher would silently miss it:
            // report it, but only when such a watcher is actually in play and the victim is a creature.
            if (!hasWatcher() || !event.damagedFacts.types.contains(QStringLiteral("Creature"))) {
                continue;
            }
            gaplog::noteResolveGap(
                game, QStringLiteral("refused:excess-damage-toughness-unknown"), victim->getName(), {},
                QStringLiteral("ExcessDamage"),
                QStringLiteral("the toughness of %1 is not known; resolve it by hand").arg(victim->getName()),
                QStringLiteral("offerDamage"));
            continue;
        }
        const bool deathtouchSource =
            event.facts.keywordsKnown && effectsupport::keywordDamageOf(event.facts.keywords).deathtouch;
        if (!event.facts.keywordsKnown && hasWatcher() &&
            event.damagedFacts.types.contains(QStringLiteral("Creature"))) {
            gaplog::noteResolveGap(
                game, QStringLiteral("refused:excess-damage-keywords-unknown"), victim->getName(), {},
                QStringLiteral("ExcessDamage"),
                QStringLiteral("the keywords of %1 are not known; resolve it by hand").arg(event.name),
                QStringLiteral("offerDamage"));
            continue;
        }
        const int before = qMax(0, marked.value(victim) - batchDamage.value(victim)) + placed.value(victim);
        const creaturedamage::LethalLeft lethal =
            creaturedamage::lethalLeft(*library, victim, deathtouchSource, before, 0, lethalTaken.value(victim),
                                       &event.damagedFacts);
        if (lethal.status == creaturedamage::LethalLeftStatus::Unknown) {
            if (hasWatcher() && event.damagedFacts.types.contains(QStringLiteral("Creature"))) {
                gaplog::noteResolveGap(game, QStringLiteral("refused:excess-damage-toughness-unknown"),
                                       victim->getName(), {}, QStringLiteral("ExcessDamage"), lethal.reason,
                                       QStringLiteral("offerDamage"));
            }
            continue;
        }
        placed[victim] += event.eventAmount;
        const int excess = lethal.status == creaturedamage::LethalLeftStatus::Known
                               ? qMax(0, event.eventAmount - lethal.left)
                               : 0;
        if (lethal.status == creaturedamage::LethalLeftStatus::Known &&
            (lethal.left == 0 || event.eventAmount >= lethal.left)) {
            lethalTaken[victim] = true;
        }
        if (excess > 0) {
            TriggerEvent extra = event;
            extra.excessDamage = true;
            extra.eventAmount = excess;
            excessEvents.append(extra);
        }
    }
    for (TriggerEvent &event : events) {
        event.damageBatch = 1; // one simultaneous deal
    }
    for (TriggerEvent &event : excessEvents) {
        event.damageBatch = 1;
        events.append(event);
    }
    ::offerTriggers(game, events, ges, &created);
    return created;
}

void refreshOfferGroupText(Server_AbstractPlayer *owner, Server_Card *offer, GameEventStorage &ges)
{
    static const QRegularExpression countSuffix(QStringLiteral(" x\\d+$"));
    QString text = offer->getAnnotation();
    text.remove(countSuffix);
    if (offer->getOfferCount() > 1) {
        const QString suffix = QStringLiteral(" x%1").arg(offer->getOfferCount());
        text = text.left(MAX_TEXT_LENGTH - suffix.size()) + suffix;
    }
    if (text != offer->getAnnotation()) {
        owner->setCardAttrHelper(ges, owner->getPlayerId(), ZoneNames::STACK, offer->getId(), AttrAnnotation, text);
    }
}

namespace
{
/// Gives back the ActivationLimit$ use that one member of @p card's counted offer took (see withdrawOffers).
void giveBackUse(const Server_Card *card, Server_Card *source)
{
    const int key = card->getOfferedTrigger() == rules::kGrantedTriggerOffer
                        ? grantedActivationKey(card->getName(), card->getOfferedTriggerSvar())
                        : rules::TriggerSpec::activationKey(card->getOfferedTrigger());
    if (source && source->getActivationCount(key, card->getActivationCountedEpoch()) > 0) {
        source->addActivation(key, card->getActivationCountedEpoch(), -1);
    }
}

/// @p releaseId: the id waits for a redo of the undone command; a merge does not release it, because members that came
/// from this token still name it. Returns the released id, or -1 when it was not released.
int removeOfferToken(Server_Player *owner, Server_Card *card, GameEventStorage &ges, bool releaseId = true)
{
    Server_CardZone *stack = owner->getZones().value(ZoneNames::STACK);
    const int offerId = card->getId();
    CardToMove move;
    move.set_card_id(offerId);
    mutators::moveCard(owner, ges, stack, {&move}, owner->getZones().value(ZoneNames::GRAVE), 0, 0);
    return releaseId ? offerId : -1;
}
} // namespace

void withdrawOffers(Server_Game *game, const QList<QPair<int, int>> &offers, GameEventStorage &ges, bool keepUse)
{
    // An undo runs records last first, and the redo runs them first first: the ids this record's offers had go in
    // front of ids an earlier undo released, as one group in the order the offers were made.
    QHash<Server_Player *, QList<QPair<int, int>>> releasedByOwner; // owner -> (position in offers, token id)
    const auto noteReleased = [&](Server_Player *owner, int offerIndex, int releasedId) {
        if (!owner || releasedId < 0) {
            return;
        }
        int position = offerIndex;
        for (int k = 0; k < offers.size(); ++k) {
            if (offers.at(k).first == owner->getPlayerId() && offers.at(k).second == releasedId) {
                position = k;
                break;
            }
        }
        releasedByOwner[owner].append({position, releasedId});
    };
    for (int offerIndex = 0; offerIndex < offers.size(); ++offerIndex) {
        const auto &offer = offers.at(offerIndex);
        auto *owner = qobject_cast<Server_Player *>(game->getPlayers().value(offer.first));
        Server_CardZone *stack = owner ? owner->getZones().value(ZoneNames::STACK) : nullptr;
        Server_Card *card = stack ? stack->getCard(offer.second) : nullptr;
        if (stack && !keepUse && (!card || card->hasMergedOfferMembers())) {
            // A merge moved members of this offer onto another token (or this token took in others): take back only
            // the members this offer made, wherever they are now.
            for (Server_Card *token : stack->getCards()) {
                if (!token->isOfferedTrigger() || token->isOfferedAbility()) {
                    continue;
                }
                QList<OfferedMember> removed;
                const bool someLeft = token->dropOfferedMembersOf(offer.second, removed);
                if (removed.isEmpty()) {
                    continue;
                }
                if (!keepUse && token->isActivationCounted()) {
                    for (const OfferedMember &member : removed) {
                        giveBackUse(token, qobject_cast<Server_Card *>(member.source.data()));
                    }
                }
                if (someLeft) {
                    refreshOfferGroupText(owner, token, ges);
                } else {
                    noteReleased(owner, offerIndex, removeOfferToken(owner, token, ges));
                }
            }
            continue;
        }
        if (!card || !card->isOfferedTrigger()) {
            continue; // resolved or declined already
        }
        if (!keepUse && card->isActivationCounted()) {
            // ACTIVATION-LIMIT: an offer that never resolved or was undone did not happen, so its use goes back.
            giveBackUse(card, card->getOfferedTriggerSource());
            // G1a: every other member of a grouped offer counted a use on its own watcher too.
            for (const OfferedMember &member : card->getOfferedQueue()) {
                giveBackUse(card, qobject_cast<Server_Card *>(member.source.data()));
            }
            if (!card->getOfferedTriggerSource() && !card->getActivationCountedEffectKey().isEmpty()) {
                game->removeEffectOffer(card->getActivationCountedEffectKey(), card->getActivationCountedEpoch());
            }
        }
        noteReleased(owner, offerIndex, removeOfferToken(owner, card, ges));
    }
    for (auto it = releasedByOwner.begin(); it != releasedByOwner.end(); ++it) {
        QList<QPair<int, int>> released = it.value();
        std::sort(released.begin(), released.end(),
                  [](const QPair<int, int> &a, const QPair<int, int> &b) { return a.first < b.first; });
        QList<int> ids;
        ids.reserve(released.size());
        for (const QPair<int, int> &entry : released) {
            ids.append(entry.second);
        }
        it.key()->releaseTokenIdsInCreationOrder(ids);
    }
}

namespace
{
/// Merge: the shape a trigger offer must have to join or take in others, and whether @p a and @p b are the same
/// trigger of the same script.
bool mergeableOffer(const Server_Card *card)
{
    if (!card->isOfferedTrigger() || card->isOfferedAbility()) {
        return false;
    }
    const int index = card->getOfferedTrigger();
    return index < rules::kWardOfferBase || index == rules::kGrantedTriggerOffer;
}

/// An offer whose trigger counts per watcher permanent (ActivationLimit$ / ResolvedLimit$), or that is not an ordinary
/// event trigger (a state trigger, a static run), stays out of merges unless it is from the same watcher.
/// The script face an offer token's trigger line is on (an offer is not a permanent, so faceOf has none for it).
const rules::CardFace *offerFaceOf(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const serverrules::FaceChoice choice = serverrules::chooseFace(library, card);
    return choice ? &choice.script->faces[choice.face] : nullptr;
}

bool offerNeedsSameWatcher(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (card->isActivationCounted()) {
        return true;
    }
    if (card->getOfferedTrigger() == rules::kGrantedTriggerOffer) {
        return false;
    }
    const rules::CardFace *face = offerFaceOf(library, card);
    if (!face || card->getOfferedTrigger() >= face->triggers.size()) {
        return true; // unknown line: keep it apart
    }
    const rules::ScriptAbility &line = face->triggers[card->getOfferedTrigger()];
    return line.has(QStringLiteral("ActivationLimit")) || line.has(QStringLiteral("GameActivationLimit")) ||
           line.has(QStringLiteral("ResolvedLimit"));
}

bool offerNeverMerges(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (card->getOfferedTrigger() == rules::kGrantedTriggerOffer) {
        return false;
    }
    const rules::CardFace *face = offerFaceOf(library, card);
    if (!face || card->getOfferedTrigger() >= face->triggers.size()) {
        return true;
    }
    const rules::ScriptAbility &line = face->triggers[card->getOfferedTrigger()];
    return line.api == QStringLiteral("Always") || line.has(QStringLiteral("Static"));
}

/// The text of what the trigger @p line does: its Execute$ SVar and every SVar that one leads to.
QString triggerEffectText(const rules::ScriptAbility &line, const rules::CardFace &face)
{
    static const QRegularExpression word(QStringLiteral("\\w+"));
    QStringList names{line.param(QStringLiteral("Execute")).trimmed()};
    QStringList texts;
    for (int i = 0; i < names.size(); ++i) {
        const QString text = face.svars.value(names[i]);
        texts.append(text);
        for (auto it = word.globalMatch(text); it.hasNext();) {
            const QString name = it.next().captured();
            if (face.svars.contains(name) && !names.contains(name)) {
                names.append(name);
            }
        }
    }
    return texts.join(QLatin1Char('\n'));
}

/// What entered, for refreshOfferNames(): its name and the numbers @p effect reads from it. Read from the permanent
/// while it is face up on a battlefield, else as it was when it entered, as the resolver does. A card that entered
/// face down has no such record, so its name stays hidden.
QString enteredLabel(const rules::CardScriptLibrary &library, const TriggerEventRecord &event, const QString &effect)
{
    const Server_Card *card = event.cardPtr();
    QString name;
    rules::CardFacts facts;
    if (card && !card->getFaceDown() && card->getZone() && card->getZone()->getName() == ZoneNames::TABLE) {
        facts = serverrules::factsOf(library, card, true);
        name = serverrules::nameInEffect(library, card);
        if (name.isEmpty()) {
            name = card->getActiveFace().isEmpty() ? card->getName() : card->getActiveFace();
        }
    } else if (event.cardLki) {
        facts = *event.cardLki;
        name = facts.name;
    }
    QStringList parts{name.isEmpty() ? QStringLiteral("a face-down card") : name.remove(QLatin1Char(']'))};
    if (facts.powerKnown && effect.contains(QLatin1String("Card$CardPower"))) {
        parts.append(QStringLiteral("power %1").arg(facts.power));
    }
    if (facts.powerKnown && effect.contains(QLatin1String("Card$CardToughness"))) {
        parts.append(QStringLiteral("toughness %1").arg(facts.toughness));
    }
    if (facts.cmcKnown && effect.contains(QLatin1String("Card$CardManaCost"))) {
        parts.append(QStringLiteral("mana value %1").arg(facts.cmc));
    }
    return parts.join(QStringLiteral(", "));
}
} // namespace

bool triggerNamesEntered(const rules::ScriptAbility &line, const rules::CardFace &face)
{
    return line.api == QLatin1String("ChangesZone") &&
           line.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Battlefield") &&
           line.has(QStringLiteral("OptionalDecider")) &&
           triggerEffectText(line, face).contains(QRegularExpression(QStringLiteral("\\bTriggered(New)?Card")));
}

void refreshOfferNames(Server_Game *game, GameEventStorage &ges)
{
    Server_Room *room = game->getRoom();
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (!library || !game->getAutomateCardEffects() || !game->getGameStarted()) {
        return;
    }
    static const QRegularExpression oldLabel(QStringLiteral("^Trigger: (\\[[^\\]]*\\] )?"));
    for (Server_Player *owner : serverrules::livePlayers(game)) {
        const Server_CardZone *stack = owner->getZones().value(ZoneNames::STACK);
        for (Server_Card *offer : stack ? stack->getCards() : QList<Server_Card *>()) {
            if (!mergeableOffer(offer) || offer->getOfferedTrigger() == rules::kGrantedTriggerOffer) {
                continue;
            }
            const rules::CardFace *face = offerFaceOf(*library, offer);
            if (!face || offer->getOfferedTrigger() >= face->triggers.size() ||
                !triggerNamesEntered(face->triggers[offer->getOfferedTrigger()], *face)) {
                continue;
            }
            const QRegularExpressionMatch match = oldLabel.match(offer->getAnnotation());
            if (!match.hasMatch()) {
                continue; // the player wrote their own note
            }
            QString label;
            if (offer->getOfferCount() == 1) {
                label = QStringLiteral("[%1] ").arg(
                    enteredLabel(*library, offer->getOfferedEvent(),
                                 triggerEffectText(face->triggers[offer->getOfferedTrigger()], *face)));
            }
            const QString text = (QStringLiteral("Trigger: ") + label + offer->getAnnotation().mid(match.capturedEnd()))
                                     .left(MAX_TEXT_LENGTH);
            if (text != offer->getAnnotation()) {
                owner->setCardAttrHelper(ges, owner->getPlayerId(), ZoneNames::STACK, offer->getId(), AttrAnnotation,
                                         text);
            }
        }
    }
}

int mergeOffers(Server_Player *owner,
                Server_Card *survivor,
                const rules::CardScriptLibrary &library,
                int memberLimit,
                GameEventStorage &ges,
                const std::function<bool(const Server_Card *)> &keepApart)
{
    Server_CardZone *stack = owner->getZones().value(ZoneNames::STACK);
    if (!stack || !mergeableOffer(survivor) || offerNeverMerges(library, survivor)) {
        return 0;
    }
    const bool pinned = offerNeedsSameWatcher(library, survivor);
    const auto sameTrigger = [&](const Server_Card *other) {
        if (!mergeableOffer(other) || other->getName() != survivor->getName() ||
            other->getProviderId() != survivor->getProviderId() ||
            other->getActiveFace() != survivor->getActiveFace() ||
            other->getOfferedTrigger() != survivor->getOfferedTrigger() ||
            other->getOfferedTriggerSvar() != survivor->getOfferedTriggerSvar()) {
            return false;
        }
        if ((pinned || offerNeedsSameWatcher(library, other)) &&
            other->getOfferedTriggerSource() != survivor->getOfferedTriggerSource()) {
            return false;
        }
        return !(keepApart && keepApart(other)); // asked last, so it only hears about offers of this group
    };
    // #2018: a merge never moves an offer past another stack object (CR 405.5). It walks the game-wide stack order
    // (every player's stack) out from the survivor and takes in only the unbroken run of offers of its own group on
    // either side: any other object (an opponent's spell, an activated ability, another trigger, an offer held apart or
    // one that would take the group past its limit) ends the run on that side.
    Server_Game *game = owner->getGame();
    if (!game) {
        return 0;
    }
    const QList<StackRef> &order = game->getStackOrder();
    const int at = int(order.indexOf(StackRef{owner->getPlayerId(), survivor->getId()}));
    if (at < 0) {
        return 0;
    }
    int total = survivor->getOfferCount();
    const auto joins = [&](const StackRef &ref) -> Server_Card * {
        if (ref.playerId != owner->getPlayerId()) {
            return nullptr;
        }
        Server_Card *other = stack->getCard(ref.cardId);
        if (!other || !sameTrigger(other) || total + other->getOfferCount() > memberLimit) {
            return nullptr;
        }
        total += other->getOfferCount();
        return other;
    };
    QList<Server_Card *> absorbed; // bottom to top
    for (int i = at - 1; i >= 0; --i) {
        Server_Card *other = joins(order[i]);
        if (!other) {
            break;
        }
        absorbed.prepend(other);
    }
    for (int i = at + 1; i < order.size(); ++i) {
        Server_Card *other = joins(order[i]);
        if (!other) {
            break;
        }
        absorbed.append(other);
    }
    for (Server_Card *other : absorbed) {
        survivor->absorbOfferedMembers(*other);
        removeOfferToken(owner, other, ges, false);
    }
    if (!absorbed.isEmpty()) {
        refreshOfferGroupText(owner, survivor, ges);
    }
    return int(absorbed.size());
}

bool tooManyUnchecked(int unchecked, int considered)
{
    return unchecked > 0 && unchecked * 4 > considered;
}

QString uncheckedLabel(const QString &name)
{
    return QStringLiteral("%1 (not checked)").arg(name);
}

QString uncheckedNote(int unchecked)
{
    if (unchecked <= 0) {
        return {};
    }
    return unchecked == 1
               ? QStringLiteral(
                     " (1 card the server can't check is listed as \"not checked\"; choose it only if it fits)")
               : QStringLiteral(
                     " (%1 cards the server can't check are listed as \"not checked\"; choose them only if they fit)")
                     .arg(unchecked);
}

namespace
{

struct DrawLine
{
    int index = 0;
    int numCards = 2;
    int loseLife = 0;
    bool notFirstInDrawStep = false;
    bool hellbent = false;
    int rankClass = 0;
    QString kind;
    const Server_Card *holder = nullptr;
    bool prevent = false;  ///< t5b: `Prevent$ True`: the draw is skipped
    bool optional = false; ///< t8-339: `Prevent$ True | Optional$ True`: the controller is asked first
    const Server_Player *controller = nullptr; ///< who answers an optional line
    /// `FirstExtraCardDrawnThisTurn$ True`: 0 not such a line (or it does not apply), 1 applies to the first card of
    /// the draw, 2 would apply but the plan cannot tell which card of a multi-card draw is the extra one.
    int firstExtra = 0;
};

enum class DrawOrderFailure
{
    None,
    Choice,
    Unknown,
    TooMany
};

struct SingleStepState
{
    bool settled = false;
    int draws = 0;
    int loseLife = 0;
    int handSize = 0;
    int librarySize = 0;
    int drawnInDrawStep = 0;
    DrawOrderFailure failure = DrawOrderFailure::None;
    const Server_Card *failedCard = nullptr;
};

bool drawPhaseMatches(const QString &activePhases, int activePhase)
{
    static const QHash<QString, int> phaseIds = {
        {QStringLiteral("untap"), 0},
        {QStringLiteral("upkeep"), 1},
        {QStringLiteral("draw"), 2},
        {QStringLiteral("main1"), 3},
        {QStringLiteral("begincombat"), 4},
        {QStringLiteral("declareattackers"), 5},
        {QStringLiteral("declareblockers"), 6},
        {QStringLiteral("combatdamage"), 7},
        {QStringLiteral("endcombat"), 8},
        {QStringLiteral("main2"), 9},
        {QStringLiteral("end"), 10},
    };
    for (const QString &raw : activePhases.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString token = raw.trimmed().toLower();
        if (!phaseIds.contains(token) || phaseIds.value(token) == activePhase) {
            return true;
        }
    }
    return false;
}

bool drawLineIsLibraryEmptyCheck(const rules::ScriptAbility &line)
{
    return line.param(QStringLiteral("PresentZone")).trimmed() == QLatin1String("Library") &&
           line.param(QStringLiteral("PresentCompare")).trimmed() == QLatin1String("EQ0") &&
           line.param(QStringLiteral("IsPresent")).trimmed() == QLatin1String("Card.YouOwn");
}

bool drawLineMayApply(const Server_Game *game,
                      const rules::ScriptAbility &line,
                      const Server_Player *holder,
                      const Server_Player *drawer,
                      int count,
                      bool hasDrawReplacers,
                      const DrawCheckContext &ctx,
                      int drawerHandSize,
                      int drawerLibrarySize,
                      const QList<int> &rememberedPlayers,
                      bool &deferredDrawerEmptyLib)
{
    deferredDrawerEmptyLib = false;
    if (line.api != QLatin1String("Draw") && line.api != QLatin1String("DrawCards")) {
        return false;
    }
    if (line.has(QStringLiteral("ActiveZones"))) {
        const QString zones = line.param(QStringLiteral("ActiveZones")).trimmed();
        if (!zones.contains(QLatin1String("Battlefield")) && !zones.contains(QLatin1String("Command"))) {
            return false;
        }
    }
    if (line.param(QStringLiteral("Number")).trimmed() == QLatin1String("GE2") && count < 2 && !hasDrawReplacers) {
        return false;
    }
    if (line.has(QStringLiteral("ValidCause"))) {
        const QString cause = line.param(QStringLiteral("ValidCause")).trimmed();
        if (cause.contains(QLatin1String("Cycling"), Qt::CaseInsensitive) && !ctx.isCycling) {
            return false;
        }
    }
    if (line.has(QStringLiteral("ActivePhases")) &&
        !drawPhaseMatches(line.param(QStringLiteral("ActivePhases")), game->getActivePhase())) {
        return false;
    }
    if (line.param(QStringLiteral("PlayerTurn")).trimmed() == QLatin1String("True") && holder &&
        game->getActivePlayer() != holder->getPlayerId()) {
        return false;
    }
    const QString validPlayer = line.param(QStringLiteral("ValidPlayer")).trimmed();
    const bool holderIsDrawer = holder == drawer;
    if (validPlayer == QLatin1String("Player.IsRemembered") || validPlayer == QLatin1String("RememberedPlayer")) {
        // t8-341: the line replaces the draws of the player the holder remembered (Plagiarize). A printed line has no
        // remembered set, so it never applies; an Effect's line is checked against what it remembered.
        return rememberedPlayers.contains(drawer->getPlayerId());
    }
    if (validPlayer == QLatin1String("You") && !holderIsDrawer) {
        return false;
    }
    if ((validPlayer == QLatin1String("Opponent") || validPlayer == QLatin1String("Player.Opponent")) &&
        holderIsDrawer) {
        return false;
    }
    if (line.param(QStringLiteral("Hellbent")).trimmed() == QLatin1String("True") && holder) {
        const Server_CardZone *hand = holder->getZones().value(ZoneNames::HAND);
        const int handSize = holderIsDrawer ? drawerHandSize : (hand ? int(hand->getCards().size()) : 0);
        if (handSize > 0) {
            return false;
        }
    }
    if (drawLineIsLibraryEmptyCheck(line) && holder) {
        if (holderIsDrawer) {
            if (drawerLibrarySize > 0) {
                deferredDrawerEmptyLib = true;
                return false;
            }
        } else {
            const Server_CardZone *library = holder->getZones().value(ZoneNames::DECK);
            if (library && !library->getCards().isEmpty()) {
                return false;
            }
        }
    }
    return true;
}

SingleStepState solveSingleDraw(const QList<DrawLine> &lines,
                                quint64 allowedMask,
                                int handSize,
                                int librarySize,
                                int drawnInDrawStep,
                                bool inDrawStep,
                                bool drawStepHistoryUncertain,
                                int &budget)
{
    SingleStepState out;
    out.handSize = handSize;
    out.librarySize = librarySize;
    out.drawnInDrawStep = drawnInDrawStep;
    if (budget <= 0) {
        out.failure = DrawOrderFailure::TooMany;
        return out;
    }
    --budget;

    SingleStepState start;
    start.handSize = handSize;
    start.librarySize = librarySize;
    start.drawnInDrawStep = drawnInDrawStep;

    DrawOrderFailure subFailure = DrawOrderFailure::None;
    const Server_Card *subFailedCard = nullptr;

    const auto applies = [&](const SingleStepState &state, const DrawLine &line) {
        if (state.settled || !(allowedMask & (quint64(1) << line.index))) {
            return Applicability::No;
        }
        if (line.notFirstInDrawStep) {
            if (drawStepHistoryUncertain) {
                return Applicability::Unknown;
            }
            if (inDrawStep && state.drawnInDrawStep == 0) {
                return Applicability::No;
            }
        }
        if (line.firstExtra == 2) {
            return Applicability::Unknown;
        }
        // The draw step's own card is still to come: only a later sub-draw of that same draw (another line split it) is
        // the first extra draw of the turn.
        if (line.firstExtra == 3 && state.drawnInDrawStep < 1) {
            return Applicability::No;
        }
        if (line.hellbent && state.handSize > 0) {
            return Applicability::No;
        }
        return Applicability::Yes;
    };

    const auto apply = [&](const SingleStepState &state, const DrawLine &line) {
        SingleStepState next = state;
        next.loseLife = int(std::min<qint64>(100000, qint64(next.loseLife) + line.loseLife));
        quint64 subMask = allowedMask & ~(quint64(1) << line.index);
        for (int j = 0; j < line.numCards; ++j) {
            const SingleStepState sub =
                solveSingleDraw(lines, subMask, next.handSize, next.librarySize, next.drawnInDrawStep, inDrawStep,
                                drawStepHistoryUncertain, budget);
            if (sub.failure != DrawOrderFailure::None) {
                subFailure = sub.failure;
                subFailedCard = sub.failedCard ? sub.failedCard : line.holder;
                next.failure = sub.failure;
                next.failedCard = subFailedCard;
                break;
            }
            next.draws = int(std::min<qint64>(100000, qint64(next.draws) + sub.draws));
            next.loseLife = int(std::min<qint64>(100000, qint64(next.loseLife) + sub.loseLife));
            next.handSize = sub.handSize;
            next.librarySize = sub.librarySize;
            next.drawnInDrawStep = sub.drawnInDrawStep;
            if (sub.draws > 0) {
                // A card is drawn now, so a later sub-draw is no longer the first extra draw of the turn.
                for (const DrawLine &other : lines) {
                    // A pending-own-card line (3) is spent only once a draw beyond the step's own card was made.
                    if (other.firstExtra && (other.firstExtra != 3 || next.drawnInDrawStep >= 2)) {
                        subMask &= ~(quint64(1) << other.index);
                    }
                }
            }
        }
        next.settled = true;
        return next;
    };

    const auto better = [](const SingleStepState &a, const SingleStepState &b) {
        if (a.failure != DrawOrderFailure::None || b.failure != DrawOrderFailure::None) {
            return false;
        }
        return a.draws >= b.draws && a.loseLife <= b.loseLife;
    };

    const auto stateKey = [](const SingleStepState &s) {
        return QStringLiteral("%1:%2:%3:%4:%5:%6:%7")
            .arg(s.settled ? 1 : 0)
            .arg(s.draws)
            .arg(s.loseLife)
            .arg(s.handSize)
            .arg(s.librarySize)
            .arg(s.drawnInDrawStep)
            .arg(int(s.failure));
    };

    const auto lineKind = [](const DrawLine &line) { return line.kind; };

    const OrderResult<SingleStepState> result =
        orderReplacements(start, lines, applies, apply, better, stateKey, lineKind);
    if (subFailure != DrawOrderFailure::None) {
        out.failure = subFailure;
        out.failedCard = subFailedCard;
        return out;
    }
    if (result.kind != OrderResult<SingleStepState>::Kind::Unique) {
        out.failure = result.kind == OrderResult<SingleStepState>::Kind::Choice
                          ? DrawOrderFailure::Choice
                          : (result.kind == OrderResult<SingleStepState>::Kind::TooMany ? DrawOrderFailure::TooMany
                                                                                        : DrawOrderFailure::Unknown);
        out.failedCard = result.unknownLine >= 0 ? lines.value(result.unknownLine).holder
                                                 : (lines.isEmpty() ? nullptr : lines.first().holder);
        return out;
    }
    if (!result.state.settled) {
        out.draws = 1;
        out.loseLife = 0;
        if (out.librarySize > 0) {
            --out.librarySize;
            ++out.handSize;
            ++out.drawnInDrawStep;
        }
        return out;
    }
    return result.state;
}

bool g_drawBodiesTrusted = false;

} // namespace

void setDrawBodiesTrustedForTest(bool trusted)
{
    g_drawBodiesTrusted = trusted;
}

DrawReplacementPlan planDrawReplacement(Server_Game *game,
                                        const rules::CardScriptLibrary &library,
                                        const Server_Player *drawer,
                                        int count,
                                        const DrawCheckContext &ctx,
                                        DrawBodies bodies)
{
    DrawReplacementPlan out;
    if (count <= 0 || !drawer) {
        return out;
    }
    if (!game || !game->getAutomateCardEffects()) {
        out.draws = count;
        return out;
    }
    const serverrules::BoardEvalScope evalScope(game, library); // read-only: a plan is made, nothing is drawn yet

    const Server_CardZone *deck = drawer->getZones().value(ZoneNames::DECK);
    const Server_CardZone *hand = drawer->getZones().value(ZoneNames::HAND);
    const int initialLibrarySize = qMax(0, (deck ? int(deck->getCards().size()) : 0) + ctx.librarySizeDelta);
    const int initialHandSize = qMax(0, (hand ? int(hand->getCards().size()) : 0) + ctx.handSizeDelta);

    // 1. Usable Dredge N in the drawer's public graveyard refuses the draw (CR 702.52a, 702.52b).
    const Server_CardZone *graveyard = drawer->getZones().value(ZoneNames::GRAVE);
    for (const Server_Card *card : graveyard ? graveyard->getCards() : QList<Server_Card *>()) {
        if (card->getFaceDown()) {
            continue;
        }
        // faceOf also looks for ability loss, which walks the whole board: only a card with Dredge asks for it.
        const rules::CardFace *printed = serverrules::textBoxFaceOf(library, card);
        if (!printed || std::none_of(printed->keywords.cbegin(), printed->keywords.cend(), [](const QString &keyword) {
                return keyword.startsWith(QLatin1String("Dredge:"));
            })) {
            continue;
        }
        const rules::CardFace *face = faceOf(library, card);
        for (const QString &keyword : face ? face->keywords : QStringList()) {
            if (!keyword.startsWith(QLatin1String("Dredge:"))) {
                continue;
            }
            bool ok = false;
            const int n = keyword.mid(7).split(QLatin1Char(' ')).first().toInt(&ok);
            if (!ok || initialLibrarySize >= n) {
                out.refusedBy = card;
                out.gapApi = QStringLiteral("Dredge");
                out.refusalReason = QStringLiteral("%1 may change this draw; draw by hand").arg(card->getName());
                return out;
            }
        }
    }

    // 2. Collect supported DrawAmountLines for the drawer and any unsupported DrawEvent candidates.
    struct Candidate
    {
        const Server_Card *card = nullptr;
        const Server_Player *controller = nullptr;
        rules::ScriptAbility line;
        int lineIndex = -1;
        bool bodyOk = false;   ///< C1-4: a permanent's own supported `ReplaceWith$ <DB$>` body (never an Effect's)
        bool optional = false; ///< C1-7: the line says `Optional$ True`
        std::optional<rules::ReplacementSpec::DrawBody> drawBody; ///< C1-9: the body is itself a draw
        std::optional<rules::ReplacementSpec::RunChain> chain;    ///< C1-9: the body line's own conditions
        bool wholeCount = false; ///< C1-9: `Event$ DrawCards`: the body replaces the whole instruction
        /// T6: the line's board gate (Archmage Ascension): 1 holds, 0 does not, -1 cannot be measured here.
        int conditionHolds = 1;
        /// D3: the EffectStatic that holds the line (-1: a permanent's own line); it is retired after the body.
        int effectId = -1;
        QList<const Server_Card *> remembered; ///< D3: what that Effect remembers (the body may read it)
        QList<int> rememberedPlayers;          ///< t8-341: the players it remembered (ValidPlayer$ Player.IsRemembered)
        const rules::CardFace *face = nullptr; ///< the face the line was read from
        bool lineHeld = false; ///< t8-341: the line is granted by a static, not one of @ref face replacements
    };
    QList<DrawLine> lines;
    QList<Candidate> unsupported;
    // C1-1: with a scope active, no DrawEvent line anywhere means neither scan below finds a candidate.
    bool noDrawReplacement = false;
    if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library)) {
        serverrules::ensureReplacementIndex(*cache);
        noDrawReplacement = (cache->replacementEventsMask & rules::ReplacementSpec::DrawEvent) == 0;
    }
    const QList<Server_Player *> players =
        noDrawReplacement ? QList<Server_Player *>() : serverrules::livePlayers(game);
    // t5b: a prevent line that only applies once the library is empty, while it is not empty yet: if this draw runs
    // past the library, the plan is left to the player rather than guessed.
    const Server_Card *deferredPrevent = nullptr;
    for (Server_Player *holder : players) {
        for (const Server_Card *permanent : serverrules::permanentsOf(holder)) {
            if (permanent->getFaceDown() || permanent->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, permanent);
            const QList<rules::ScriptAbility> faceLines = face ? face->replacements : QList<rules::ScriptAbility>();
            for (int lineIndex = 0; lineIndex < faceLines.size(); ++lineIndex) {
                const rules::ScriptAbility &r = faceLines.at(lineIndex);
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (!(spec.events & rules::ReplacementSpec::DrawEvent) || spec.kind == rules::ReplacementSpec::Inert) {
                    continue;
                }
                // CR 614.5: a line already applied to this event gets no second opportunity.
                if (ctx.usedReplacements.contains({permanent, permanent->getZoneChanges(), lineIndex})) {
                    continue;
                }
                if (spec.kind == rules::ReplacementSpec::DrawAmountLine) {
                    const auto &da = spec.drawAmount;
                    // t5b: a prevent line may apply to a draw by another player (`ValidPlayer$ Player`), which the
                    // line filter judges; the amount lines only ever replace the drawer's own draw.
                    bool applies = holder == drawer;
                    if (da.prevent) {
                        bool deferred = false;
                        applies = drawLineMayApply(game, r, holder, drawer, count, !lines.isEmpty(), ctx,
                                                   initialHandSize, initialLibrarySize, {}, deferred);
                        if (deferred) {
                            deferredPrevent = permanent;
                        }
                    }
                    // The first draw of the turn beyond the draw step's own card. A draw already planned this turn
                    // counts (ctx delta). Before or outside the drawer's draw step nothing is spared; in it the first
                    // card is.
                    int firstExtra = 0;
                    if (applies && da.firstExtra) {
                        const auto history = game->getTurnHistory();
                        const int drawn =
                            (history ? history->drawn.value(drawer->getPlayerId(), 0) : 0) + ctx.drawnThisTurnDelta;
                        const bool ownTurn = game->getActivePlayer() == drawer->getPlayerId();
                        const int phase = game->getActivePhase();
                        const int spared = ownTurn && phase >= 2 ? 1 : 0; // the draw step's own card, once made
                        const bool inOwnDrawStep = ownTurn && phase == 2;
                        const bool ownCardPending = inOwnDrawStep && drawn == 0; // the step's own card is next
                        // In the draw step the history may not tell which card is the step's own (a nested draw).
                        // After the draw step, one earlier draw may be the step's card or an earlier cantrip (the step
                        // may have drawn nothing: first turn on the play, a skipped draw); the history cannot say.
                        // In the draw step itself one earlier draw may equally be an upkeep draw (the history does not
                        // record the phase), so the step's own card cannot be told apart either.
                        const bool afterStepAmbiguous = ownTurn && phase >= 2 && drawn == 1;
                        const bool uncertain = (inOwnDrawStep && ctx.assumeUnknownDrawStep) || afterStepAmbiguous;
                        const bool extraNow = drawn <= spared && !ownCardPending && !afterStepAmbiguous;
                        // Cards after the first of a multi-card draw (or after the draw step's own card) are extra
                        // draws too: the plan cannot tell which one is replaced, so it is left to the player.
                        const bool laterCardsExtra = count > 1 && (extraNow || ownCardPending);
                        // A single card that is the step's own can still be split by another line into sub-draws, the
                        // later of which is the first extra draw (CR 121.6, 614.5, 616.1): keep the line, judged per
                        // sub-draw (3).
                        const bool splitExtra = ownCardPending && count == 1 && !uncertain;
                        applies = extraNow || uncertain || laterCardsExtra || splitExtra;
                        firstExtra = !applies ? 0 : (uncertain || laterCardsExtra ? 2 : (splitExtra ? 3 : 1));
                    }
                    if (applies) {
                        lines.append({int(lines.size()), da.numCards, da.loseLife, da.notFirstInDrawStep, da.hellbent,
                                      0,
                                      QStringLiteral("%1:%2:%3:%4:%5")
                                          .arg(da.numCards)
                                          .arg(da.loseLife)
                                          .arg(da.notFirstInDrawStep ? 1 : 0)
                                          .arg(da.hellbent ? 1 : 0)
                                          .arg(da.firstExtra ? 1 : 0),
                                      permanent, da.prevent, da.optional, holder, firstExtra});
                    }
                } else {
                    int conditionHolds = 1;
                    if (spec.runChain && spec.runChain->condition.conditional) {
                        // T6: the line's board gate ("as long as CARDNAME has six or more quest counters") is measured
                        // against the holder's board before the line applies. An unmeasurable gate refuses the draw.
                        const QList<Server_Player *> live = serverrules::livePlayers(game);
                        rules::BoardView board = serverrules::buildBoard(
                            live, library, holder, permanent, serverrules::anyTypeChangingStatic(live, library));
                        board.yourTurn = game->getActivePlayer() == holder->getPlayerId();
                        const rules::Match m =
                            spec.runChain->condition.evaluate(spec.runChain->condition.measure(board, face->svars));
                        conditionHolds = m == rules::Match::Yes ? 1 : (m == rules::Match::No ? 0 : -1);
                    }
                    const bool bodyOk = bodies == DrawBodies::Allow && spec.runChain &&
                                        (g_drawBodiesTrusted || spec.bodySupported(*face));
                    Candidate cand{permanent, holder, r, lineIndex, bodyOk, bodyOk && spec.runChain->optional};
                    cand.face = face;
                    cand.conditionHolds = conditionHolds;
                    if (bodyOk) {
                        cand.chain = spec.runChain;
                        cand.wholeCount = r.api == QLatin1String("DrawCards");
                        if (spec.runChain->body.api == QLatin1String("Draw")) {
                            cand.drawBody = rules::ReplacementSpec::parseDrawBody(*face, spec.runChain->body);
                            // t5b: a Draw link with more to it (a SubAbility, another Defined) runs link by link.
                            cand.bodyOk = cand.drawBody.has_value() || bodyOk;
                        }
                    }
                    unsupported.append(cand);
                }
            }
        }
    }
    for (const serverrules::EffectReplacementSource &source :
         noDrawReplacement ? QList<serverrules::EffectReplacementSource>()
                           : serverrules::effectReplacementSources(game, library)) {
        for (const rules::ScriptAbility &r : source.lines) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
            if (!(spec.events & rules::ReplacementSpec::DrawEvent) || spec.kind == rules::ReplacementSpec::Inert) {
                continue;
            }
            // CR 614.5: the same Effect line gets no second opportunity inside a draw its own body makes.
            if (ctx.usedReplacements.contains({source.card, source.card->getZoneChanges(), -1})) {
                continue;
            }
            Candidate cand{source.card, source.controller, r};
            cand.effectId = source.effectId;
            cand.remembered = source.remembered;
            cand.rememberedPlayers = source.rememberedPlayers;
            cand.face = source.face;
            cand.lineHeld = source.effectId < 0;
            if (spec.runChain) {
                cand.chain = spec.runChain;
                cand.bodyOk = bodies == DrawBodies::Allow && (g_drawBodiesTrusted || spec.bodySupported(*source.face));
                cand.optional = cand.bodyOk && spec.runChain->optional;
                if (spec.runChain->condition.conditional) {
                    // T6: an Effect line's board gate is not measured here; refuse rather than ignore it.
                    cand.conditionHolds = -1;
                }
            }
            unsupported.append(cand);
        }
    }

    QList<Candidate> deferredEmptyLibrary;
    QList<Candidate> bodyLines; // C1-4: body lines that apply to every draw
    for (const Candidate &c : unsupported) {
        if (c.chain && c.chain->condition.conditional) {
            if (c.conditionHolds == 0) {
                continue; // T6: the line's board gate does not hold, so it does not apply to this draw
            }
            if (c.conditionHolds < 0) {
                out.refusedBy = c.card;
                out.gapApi = c.line.api;
                out.refusalReason = QStringLiteral("%1 may change this draw; draw by hand").arg(c.card->getName());
                return out;
            }
        }
        bool deferred = false;
        if (drawLineMayApply(game, c.line, c.controller, drawer, count, !lines.isEmpty(), ctx, initialHandSize,
                             initialLibrarySize, c.rememberedPlayers, deferred)) {
            if (c.bodyOk) {
                // C1-9: `Number$ GE2` is a minimum on the whole instruction's original count.
                if (c.chain && c.chain->number == QLatin1String("GE2") && count < 2) {
                    continue;
                }
                // C1-9: "one or fewer cards in hand" is read for the line's controller as the draw happens.
                if (c.chain && c.chain->handMax >= 0) {
                    const Server_CardZone *holderHand = c.controller->getZones().value(ZoneNames::HAND);
                    const bool holderIsDrawer = c.controller == drawer;
                    if (holderIsDrawer && ctx.assumeUnknownHand) {
                        out.refusedBy = c.card;
                        out.gapApi = c.line.api;
                        out.refusalReason =
                            QStringLiteral("%1 may change this draw; draw by hand").arg(c.card->getName());
                        return out;
                    }
                    const int heldCards =
                        holderIsDrawer ? initialHandSize : (holderHand ? int(holderHand->getCards().size()) : 0);
                    if (heldCards > c.chain->handMax) {
                        continue; // the condition fails: the line does not apply to this draw
                    }
                }
                bodyLines.append(c);
                continue;
            }
            out.refusedBy = c.card;
            out.gapApi = c.line.api;
            out.refusalReason = QStringLiteral("%1 may change this draw; draw by hand").arg(c.card->getName());
            return out;
        }
        if (deferred) {
            deferredEmptyLibrary.append(c);
        }
    }

    // C1-4: a second body line, or a body beside a DrawAmountLine, leaves the order to the drawing player.
    const auto refuseBody = [&](const Candidate &c) {
        out.refusedBy = c.card;
        out.gapApi = c.line.api;
        out.refusalReason = QStringLiteral("%1 may change this draw; draw by hand").arg(c.card->getName());
    };
    // D3: one body outcome. An Effect-held line carries its Effect (retired after the body) and what it remembers.
    const auto bodyOutcome = [](const Candidate &c, int replaced) {
        DrawOutcome outcome;
        outcome.body = c.card;
        outcome.bodyController = c.controller;
        const bool held = c.effectId >= 0 || c.lineHeld;
        outcome.lineIndex = held ? -1 : c.lineIndex;
        outcome.optional = c.optional;
        outcome.replacedDraws = replaced;
        outcome.effectId = c.effectId;
        if (held) {
            outcome.line = c.line;
            outcome.lineFace = c.face;
            outcome.remembered = c.remembered;
            outcome.rememberedPlayers = c.rememberedPlayers;
        }
        return outcome;
    };
    if (bodyLines.size() > 1 || (!bodyLines.isEmpty() && (!lines.isEmpty() || !deferredEmptyLibrary.isEmpty()))) {
        refuseBody(bodyLines.first());
        return out;
    }
    if (!bodyLines.isEmpty()) {
        const Candidate &c = bodyLines.first();
        // C1-9: the first card a player draws in their own draw step is not replaced. When earlier draws may already
        // have been the first one, which card that is cannot be told: refuse (the same history DrawAmountLine reads).
        bool skipFirst = false;
        if (c.chain && c.chain->notFirstInDrawStep && game->getActivePlayer() == drawer->getPlayerId() &&
            game->getActivePhase() == 2) {
            const auto history = game->getTurnHistory();
            const int drawnBefore =
                (history ? history->drawn.value(drawer->getPlayerId(), 0) : 0) + ctx.drawnThisTurnDelta;
            if (drawnBefore > 0 || ctx.assumeUnknownDrawStep || c.wholeCount) {
                refuseBody(c);
                return out;
            }
            skipFirst = true;
        }
        if (!c.drawBody) {
            // `Event$ DrawCards` replaces the whole instruction: one body run that stands for all @c count cards.
            const int step = c.wholeCount ? std::max(1, count) : 1;
            // D3: a once-only Effect body applies to the next draw only. It is used up by the first card, so the rest
            // of a multi-card draw is drawn normally (CR 121.6: each card is a separate draw).
            const bool onceOnly = c.chain && c.chain->retiresEffect;
            // CR 121.2: each draw from an empty library is replaced on its own, so a body that changes the board
            // (returns a creature, may lose the game) cannot be planned once per card against the same graveyard.
            if (drawLineIsLibraryEmptyCheck(c.line) && !c.wholeCount && count > 1 &&
                !(c.chain && c.chain->body.api == QLatin1String("WinsGame"))) {
                refuseBody(c);
                return out;
            }
            int drawnNormally = 0;
            for (int i = 0; i < count; i += step) {
                if (skipFirst && i == 0) {
                    out.outcomes.append({1, nullptr, nullptr, -1});
                    drawnNormally += 1;
                    continue;
                }
                if (onceOnly && i > 0) {
                    out.outcomes.append({step, nullptr, nullptr, -1});
                    drawnNormally += step;
                    continue;
                }
                out.outcomes.append(bodyOutcome(c, step));
            }
            out.draws = drawnNormally;
            return out;
        }
        // C1-9: a body that draws is planned again for each new drawer with this line used up (CR 614.5), so the
        // permanents that replace each other's draws finish; a draw that another body changes stays manual.
        constexpr int kMaxBodyDepth = 4;
        if (ctx.bodyDepth >= kMaxBodyDepth) {
            refuseBody(c);
            return out;
        }
        QHash<const Server_Player *, int> extraDrawn;
        int totalDrawn = 0;
        const auto drawFor = [&](const Server_Player *who, int amount) {
            DrawCheckContext nested;
            nested.isCycling = ctx.isCycling;
            nested.bodyDepth = ctx.bodyDepth + 1;
            nested.usedReplacements = ctx.usedReplacements;
            nested.usedReplacements.insert({c.card, c.card->getZoneChanges(), c.lineIndex});
            const bool same = who == drawer;
            const auto plannedFor = [&](const Server_Player *player) {
                PlannedDraws planned =
                    player == drawer ? PlannedDraws{ctx.handSizeDelta, ctx.librarySizeDelta, ctx.drawnThisTurnDelta}
                                     : ctx.others.value(player);
                const int extra = extraDrawn.value(player);
                planned.hand += extra;
                planned.library -= extra;
                planned.drawnThisTurn += extra;
                return planned;
            };
            const PlannedDraws own = plannedFor(who);
            nested.handSizeDelta = own.hand;
            nested.librarySizeDelta = own.library;
            nested.drawnThisTurnDelta = own.drawnThisTurn;
            for (const Server_Player *player : players) {
                if (player != who) {
                    nested.others.insert(player, plannedFor(player));
                }
            }
            nested.assumeUnknownDrawStep = ctx.assumeUnknownDrawStep || !same;
            nested.assumeUnknownHand = ctx.assumeUnknownHand || !same;
            const DrawReplacementPlan sub = planDrawReplacement(game, library, who, amount, nested, bodies);
            const auto fail = [&](const Server_Card *by, const QString &why) {
                out = DrawReplacementPlan();
                out.refusedBy = by ? by : c.card;
                out.gapApi = c.line.api;
                out.refusalReason = why;
                return false;
            };
            if (sub.refusedBy) {
                return fail(sub.refusedBy, sub.refusalReason);
            }
            if (sub.loseLife > 0) {
                return fail(c.card, QStringLiteral("%1 may change this draw; draw by hand").arg(c.card->getName()));
            }
            const auto add = [&](int draws, const Server_Player *owner) {
                out.outcomes.append({draws, nullptr, nullptr, -1, false, owner == drawer ? nullptr : owner});
                totalDrawn += draws;
                extraDrawn[owner] += draws;
            };
            if (sub.outcomes.isEmpty()) {
                add(sub.draws, who);
                return true;
            }
            for (const DrawOutcome &o : sub.outcomes) {
                if (o.body) {
                    return fail(o.body, QStringLiteral("%1 may change this draw; draw by hand").arg(o.body->getName()));
                }
                add(o.draws, o.drawer ? o.drawer : who); // a nested body may have handed the draw on again
            }
            return true;
        };
        const int replaced = c.wholeCount ? count : 1;
        for (int i = 0; i < count; i += replaced) {
            if (skipFirst && i == 0) {
                out.outcomes.append({1, nullptr, nullptr, -1});
                ++totalDrawn;
                extraDrawn[drawer] += 1;
                continue;
            }
            const int amount = c.drawBody->plusReplaced ? replaced + c.drawBody->numCards : c.drawBody->numCards;
            for (const bool replacedPlayer : c.drawBody->order) {
                if (!drawFor(replacedPlayer ? drawer : c.controller, amount)) {
                    return out;
                }
            }
        }
        out.draws = totalDrawn;
        return out;
    }

    int totalDraws = count;
    int totalLoseLife = 0;
    if (!lines.isEmpty()) {
        if (lines.size() > 60) {
            out.refusedBy = lines.first().holder;
            out.gapApi = QStringLiteral("Draw");
            out.refusalReason = QStringLiteral("%1 and too many other draw replacements apply; draw by hand")
                                    .arg(lines.first().holder->getName());
            return out;
        }
        // t5b: a `Prevent$ True` line skips the draw. Alone, it simply draws nothing; beside another replacement
        // the order would be the player's to choose, so that stays manual.
        const bool anyPrevent =
            std::any_of(lines.cbegin(), lines.cend(), [](const DrawLine &line) { return line.prevent; });
        if (anyPrevent) {
            if (lines.size() != 1) {
                out.refusedBy = lines.first().holder;
                out.gapApi = QStringLiteral("Draw");
                out.refusalReason = QStringLiteral("%1 and another draw replacement apply; choose their order and "
                                                   "draw by hand")
                                        .arg(lines.first().holder->getName());
                return out;
            }
            const DrawLine &preventor = lines.first();
            if (preventor.optional) {
                // t8-339: "you may skip that draw" (Obstinate Familiar): one question per card, asked by the
                // resolver; "no" draws the card normally.
                for (int i = 0; i < count; ++i) {
                    DrawOutcome outcome;
                    outcome.body = preventor.holder;
                    outcome.bodyController = preventor.controller;
                    outcome.optional = true;
                    outcome.skipInstead = true;
                    outcome.replacedDraws = 1;
                    out.outcomes.append(outcome);
                }
            }
            out.draws = 0;
            return out;
        }
        const bool inDrawStep = game->getActivePlayer() == drawer->getPlayerId() && game->getActivePhase() == 2;
        const auto history = game->getTurnHistory();
        const int initialTurnDrawn =
            (history ? history->drawn.value(drawer->getPlayerId(), 0) : 0) + ctx.drawnThisTurnDelta;
        const bool drawStepHistoryUncertain = inDrawStep && (initialTurnDrawn > 0 || ctx.assumeUnknownDrawStep);
        bool hasHellbent = false;
        bool hasNotFirst = false;
        for (const DrawLine &line : lines) {
            hasHellbent = hasHellbent || line.hellbent;
            hasNotFirst = hasNotFirst || line.notFirstInDrawStep;
        }

        const quint64 allMask = (quint64(1) << lines.size()) - 1;
        int handSize = initialHandSize;
        int librarySize = initialLibrarySize;
        int drawnInDrawStep = drawStepHistoryUncertain ? 1 : 0;
        int budget = 4096;
        totalDraws = 0;

        for (int i = 0; i < count; ++i) {
            const bool handSettled = handSize > 0 || !hasHellbent || librarySize == 0;
            const bool drawStepSettled =
                !inDrawStep || !hasNotFirst || (!drawStepHistoryUncertain && drawnInDrawStep >= 1) || librarySize == 0;
            const SingleStepState step = solveSingleDraw(lines, allMask, handSize, librarySize, drawnInDrawStep,
                                                         inDrawStep, drawStepHistoryUncertain, budget);
            if (step.failure != DrawOrderFailure::None) {
                const Server_Card *card = step.failedCard ? step.failedCard : lines.first().holder;
                out.refusedBy = card;
                out.gapApi = QStringLiteral("Draw");
                out.refusalReason =
                    step.failure == DrawOrderFailure::Choice
                        ? QStringLiteral("%1 and another draw replacement apply; choose their order and draw by hand")
                              .arg(card->getName())
                        : QStringLiteral("%1 may change this draw; draw by hand").arg(card->getName());
                return out;
            }
            if (handSettled && drawStepSettled) {
                const int remaining = count - i;
                totalDraws = int(std::min<qint64>(100000, qint64(totalDraws) + qint64(remaining) * step.draws));
                totalLoseLife =
                    int(std::min<qint64>(100000, qint64(totalLoseLife) + qint64(remaining) * step.loseLife));
                break;
            }
            totalDraws = int(std::min<qint64>(100000, qint64(totalDraws) + step.draws));
            totalLoseLife = int(std::min<qint64>(100000, qint64(totalLoseLife) + step.loseLife));
            handSize = step.handSize;
            librarySize = step.librarySize;
            drawnInDrawStep = step.drawnInDrawStep;
        }
    }

    // 3. Empty-library draw replacements (Laboratory Maniac) apply if the library runs out before the last draw.
    if (deferredPrevent && totalDraws > initialLibrarySize) {
        // #2054, CR 616.1: beside another empty-library line or an amount line, the order is the drawing player's
        // choice (and an amount line's life loss would be lost here), so that stays manual.
        if (!deferredEmptyLibrary.isEmpty() || !lines.isEmpty()) {
            out.refusedBy = deferredPrevent;
            out.gapApi = QStringLiteral("Draw");
            out.refusalReason = QStringLiteral("%1 and another draw replacement apply; choose their order and draw by "
                                               "hand")
                                    .arg(deferredPrevent->getName());
            return out;
        }
        // t5b: the skip applies once the library runs out, so the draw takes what is left and the rest is skipped.
        out.draws = initialLibrarySize;
        return out;
    }
    if (!deferredEmptyLibrary.isEmpty() && totalDraws > initialLibrarySize) {
        const Candidate &c = deferredEmptyLibrary.first();
        // C1-4: one body line draws what the library holds, then runs once. Life lost may belong to a replaced draw.
        // CR 121.2: every draw past the end of the library is replaced on its own. Only a body that ends the game
        // (WinsGame) is right to run once; any other body re-plans per draw against a changed board, so with more
        // than one replaced draw it stays manual.
        const bool runsOnce =
            totalDraws - initialLibrarySize <= 1 || (c.chain && c.chain->body.api == QLatin1String("WinsGame"));
        if (deferredEmptyLibrary.size() == 1 && c.bodyOk && !c.drawBody && totalLoseLife == 0 && runsOnce) {
            if (initialLibrarySize > 0) {
                out.outcomes.append({initialLibrarySize, nullptr, nullptr, -1});
            }
            out.outcomes.append(bodyOutcome(c, 1));
            out.draws = initialLibrarySize;
            return out;
        }
        out.refusedBy = c.card;
        out.gapApi = c.line.api;
        out.refusalReason = QStringLiteral("%1 may change this draw; draw by hand").arg(c.card->getName());
        return out;
    }

    // 4. Blood Scrivener life loss cannot automate if an unsupported life-loss replacement is present.
    if (totalLoseLife > 0) {
        if (const Server_Card *lifeReplacer = blockingReplacer(library, players, rules::ReplacementSpec::LifeLossEvent,
                                                               nullptr, {}, {}, false, false, nullptr, {drawer, {}})) {
            out.refusedBy = lifeReplacer;
            out.gapApi = QStringLiteral("LoseLife");
            out.refusalReason =
                QStringLiteral("%1 changes how life is lost from this draw; draw by hand").arg(lifeReplacer->getName());
            return out;
        }
    }

    out.draws = totalDraws;
    out.loseLife = totalLoseLife;
    return out;
}

} // namespace effectsupport

namespace effectsupport
{

QString stackKindOf(const Server_Card *card)
{
    if (card->isOfferedAbility()) { // first: isOfferedTrigger() is true for an activated ability too
        return QStringLiteral("Activated");
    }
    if (card->isOfferedTrigger()) {
        return QStringLiteral("Triggered");
    }
    return QStringLiteral("Spell");
}

void sendAnnotation(GameEventStorage &ges, int playerId, Server_CardZone *zone, Server_Card *card, const QString &text)
{
    // setCardAttrHelper refuses annotations outside the table and the stack, so the event is sent by hand.
    card->setAnnotation(text);
    Event_SetCardAttr event;
    event.set_zone_name(zone->getName().toStdString());
    event.set_card_id(card->getId());
    event.set_attribute(AttrAnnotation);
    event.set_attr_value(text.toStdString());
    ges.enqueueGameEvent(event, playerId);
}

bool valueInBound(const QString &op, int value, int n)
{
    return op == QLatin1String("LE")   ? value <= n
           : op == QLatin1String("LT") ? value < n
           : op == QLatin1String("GE") ? value >= n
           : op == QLatin1String("GT") ? value > n
                                       : value == n;
}

QStringList cardRefs(const QList<Server_Card *> &cards)
{
    QStringList refs;
    for (const Server_Card *card : cards) {
        Server_CardZone *zone = card->getZone();
        auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
        if (holder) {
            refs.append(QStringLiteral("%1/%2/%3").arg(holder->getPlayerId()).arg(zone->getName()).arg(card->getId()));
        }
    }
    return refs;
}

QList<Server_Card *> cardsFromRefs(Server_Game *game, const QStringList &refs)
{
    QList<Server_Card *> cards;
    for (const QString &ref : refs) {
        const QStringList parts = ref.split(QLatin1Char('/'));
        Server_Player *p = findLivePlayer(game, parts.value(0).toInt());
        Server_CardZone *zone = p ? p->getZones().value(parts.value(1)) : nullptr;
        Server_Card *card = nullptr;
        if (zone && zone->getType() == ServerInfo_Zone::HiddenZone) {
            // Q3b1: a library is a hidden zone, where getCard() takes a position, not an id.
            for (Server_Card *candidate : zone->getCards()) {
                if (candidate->getId() == parts.value(2).toInt()) {
                    card = candidate;
                    break;
                }
            }
        } else if (zone) {
            card = zone->getCard(parts.value(2).toInt());
        }
        if (card) {
            cards.append(card);
        }
    }
    return cards;
}

QString liveSubjects(const EffectPlanContext &ctx,
                     const QList<EffectTarget> &in,
                     LeavingPolicy policy,
                     const QString &verb,
                     QList<EffectTarget> &kept)
{
    QList<EffectTarget> result;
    for (const EffectTarget &each : in) {
        if (each.card && ctx.leaving(each.card)) {
            if (policy == LeavingPolicy::Refuse) {
                return QStringLiteral("%1 is leaving the battlefield; %2 by hand").arg(nameOf(each.card), verb);
            }
            continue;
        }
        result.append(each);
    }
    kept = result;
    return {};
}

QList<Server_Card *> liveCards(const EffectPlanContext &ctx, const QList<Server_Card *> &in)
{
    QList<Server_Card *> result;
    for (Server_Card *card : in) {
        if (!ctx.leaving(card)) {
            result.append(card);
        }
    }
    return result;
}

QList<Server_Card *> livePermanentsOf(const EffectPlanContext &ctx, const Server_Player *player)
{
    return liveCards(ctx, serverrules::permanentsOf(player));
}

bool pickManaValue(const EffectPlanContext &ctx, const Server_Card *card, int &value)
{
    if (!ctx.library) {
        return false;
    }
    if (card->getTokenScript().isEmpty() && card->getCopyOf().isEmpty() && !card->getFaceDown()) {
        const auto lookup = ctx.library->find(card->getName());
        const Server_CardZone *zone = card->getZone();
        const bool onTable = zone && zone->getName() == QLatin1String(ZoneNames::TABLE);
        if (lookup && lookup.script->faces.size() == 2 &&
            (lookup.script->alternateMode == QLatin1String("DoubleFaced") ||
             (lookup.script->alternateMode == QLatin1String("Modal") && !onTable))) {
            value = rules::ManaCost::parse(lookup.script->faces[0].manaCost).manaValue();
            return true;
        }
    }
    const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true);
    value = facts.cmc;
    return facts.cmcKnown;
}

bool budgetPromptByManaValue(PromptSpec &prompt,
                             int limit,
                             const EffectPlanContext &ctx,
                             const QList<Server_Card *> &cards)
{
    QList<int> weights;
    for (int i = 0; i < prompt.options.size() && i < cards.size(); ++i) {
        int w = 0;
        if (!pickManaValue(ctx, cards[i], w)) {
            return false;
        }
        weights.append(w);
    }
    prompt.budget = limit;
    prompt.budgeted = true;
    for (int i = 0; i < weights.size(); ++i) {
        prompt.options[i].weight = weights[i];
    }
    return true;
}

} // namespace effectsupport

namespace effecthandlers
{

void addCounters(GameEventStorage &ges,
                 Server_Player *controller,
                 Server_CardZone *table,
                 Server_Card *card,
                 const QString &counterType,
                 int delta,
                 QList<ResolveUndoStep> *undoSteps,
                 const Server_Player *source,
                 bool asItEnters,
                 bool byGameRule)
{
    if (delta <= 0) {
        return;
    }
    // A counter line about these counters that the server can't apply leaves them to the players, with a notice. The
    // lines it can apply were applied by the caller.
    if (Server_Game *game = controller->getGame()) {
        Server_Room *room = game->getRoom();
        if (const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr) {
            effectsupport::CounterPlacement placement =
                effectsupport::CounterPlacement::onCard(card, controller, counterType, source ? source : controller);
            if (asItEnters) {
                placement.entering = enteringWith(game, card);
            }
            placement.byGameRule = byGameRule;
            const effectsupport::EventGateResult gate =
                effectsupport::counterGate(game, *library, serverrules::livePlayers(game), placement, card->getName(),
                                           {}, QStringLiteral("enter"));
            if (!gate.allowed()) {
                notice(ges, controller->getPlayerId(), Event_GameLogNotice::CARD_PARTIALLY_RESOLVED, nameOf(card),
                       QStringLiteral("%1 changes how counters are put; put the %2 %3 counter(s) on %4 by hand")
                           .arg(nameOf(gate.blockedBy))
                           .arg(delta)
                           .arg(Server_Card::normalizeCounterType(counterType), nameOf(card)),
                       0, card->getId(), ZoneNames::TABLE);
                return;
            }
        }
    }
    const int before = card->getCounter(card->counterIdForType(counterType));
    bool changed = false;
    if (undoSteps) {
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::CardCounter;
        step.playerId = controller->getPlayerId();
        changed = mutators::setCardCounterByType(ges, controller->getPlayerId(), table, card, counterType,
                                                 before + delta, &step);
        if (changed) {
            undoSteps->append(step);
        }
    } else {
        changed =
            mutators::setCardCounterByType(ges, controller->getPlayerId(), table, card, counterType, before + delta);
    }
    if (changed && controller->getGame()) {
        serverrules::invalidateActiveEvalCache(controller->getGame());
    }
}

} // namespace effecthandlers

namespace effectsupport
{
Server_Card *createAbilityOffer(Server_AbstractPlayer *player,
                                Server_CardZone *stack,
                                const TokenCardRef &ref,
                                const QString &annotation,
                                const AbilityTokenMark &mark,
                                GameEventStorage &ges)
{
    return player->createTokenCard(stack, ref, stack->getCards().size(), 0, annotation, true, ges, false, QString(),
                                   QString(), mark);
}
} // namespace effectsupport
