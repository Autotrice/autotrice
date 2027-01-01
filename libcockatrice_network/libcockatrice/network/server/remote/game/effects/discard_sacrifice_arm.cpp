#include "../../server.h"
#include "../../server_response_containers.h"
#include "../../server_room.h"
#include "../defined_resolver.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_move_verdict.h"
#include "../effect_support_repeat.h"
#include "../server_cant_actions.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "../server_trigger_offers.h"
#include "resolve_arms.h"
#include "resolve_internal.h"

#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/link_specs/discard_sacrifice_link_spec.h>
#include <libcockatrice/rules/paused_pick.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::moveCards;
using serverrules::factsOf;

namespace
{

/// Shows a hand at execute time, for a discard nobody had to be asked about. Nothing moves, so nothing to undo.
class ShowHandEffect : public PlannedEffect
{
public:
    ShowHandEffect(Server_Player *_owner, QList<int> _cardIds, bool _toAll, int _lookerId)
        : owner(_owner), cardIds(std::move(_cardIds)), toAll(_toAll), lookerId(_lookerId)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &) override
    {
        if (Server_CardZone *hand = owner->getZones().value(ZoneNames::HAND)) {
            effectsupport::showHand(owner, hand, cardIds, toAll, lookerId, ges);
        }
    }

private:
    Server_Player *owner;
    QList<int> cardIds;
    bool toAll;
    int lookerId;
};

PromptOption handOption(const Server_Player *owner, const Server_Card *c)
{
    PromptOption o;
    o.key = QStringLiteral("c%1").arg(c->getId());
    o.label = c->getName();
    o.playerId = owner->getPlayerId();
    o.zoneName = ZoneNames::HAND;
    o.cardId = c->getId();
    return o;
}

} // namespace

namespace resolvearms
{

// Discard and Sacrifice: each affected player, in seat order, picks from their own hand or battlefield.
QString planDiscardSacrificeArm(PlanArmContext &arm,
                                const rules::ScriptAbility &link,
                                const QString &api,
                                const QString &defined,
                                bool targeted,
                                ArmOutcome &outcome)
{
    const rules::DiscardSacrificeLinkSpec linkSpec{link};
    const rules::CardScriptLibrary &library = arm.library;
    Server_Player *caster = arm.caster;
    Server_Card *sourcePermanent = arm.sourcePermanent;
    const EffectPlanContext &handlerContext = arm.handlerContext;
    const Target &target = arm.target;
    const auto &definedPlayers = arm.definedPlayers;
    const auto &plannedDrawn = arm.plannedDrawn;
    PromptCursor &prompts = arm.prompts;
    const auto &ask = arm.ask;
    const auto &leave = arm.leave;
    QList<Step> &steps = arm.steps;
    RememberedCards &remembered = arm.remembered;
    int &supportedEffects = arm.supportedEffects;
    QStringList &skippedWarnings = arm.skippedWarnings;
    outcome = ArmOutcome::Return;
    // Each affected player, in seat order, picks from their own hand or battlefield. With no more
    // candidates than the amount there is nothing to choose and nothing is asked.
    const bool discard = api == QLatin1String("Discard");
    const QString validKey = discard ? QStringLiteral("DiscardValid") : QStringLiteral("SacValid");
    // Sacrifice with no SacValid$ is Forge's default Self: the controller sacrifices the source. A written bare
    // `Self` names the same card (the selector understands `Card.Self`). T6u: ValidCard$ is Forge's other name for
    // the sacrificed set, read when SacValid$ is absent.
    const bool sacSelf = !discard && !linkSpec.hasNamed(validKey) && !linkSpec.hasValidCard();
    QString valid = sacSelf ? QStringLiteral("Card.Self") : linkSpec.named(validKey).trimmed();
    if (!discard && valid.isEmpty()) {
        valid = linkSpec.validCard().trimmed();
    }
    if (!discard && valid == QLatin1String("Self")) {
        valid = QStringLiteral("Card.Self");
    }
    // CR 118.3: an unless-cost payment link (PayerIsYou$, UnlessSpec::paymentLinks) judges "you" in its filter against
    // the affected player paying it, so `Sac<1/Creature.YouCtrl>` paid by an opponent names that opponent's creature.
    const bool payerIsYou = linkSpec.payerIsYou().trimmed() == QLatin1String("True");
    // The shared Discard Mode$ table decides who chooses and what the hand shows; a missing or unknown mode has no
    // row (the safe default: the affected player is asked).
    const rules::DiscardModeRule *discardRule = discard ? rules::discardModeRule(link) : nullptr;
    // DISCARD-DEFINED: Mode$ Defined discards exactly the cards Defined / DefinedCards names; nobody is asked.
    const bool definedMode = discardRule && discardRule->defined;
    const QString definedCards = definedMode ? linkSpec.definedCards().trimmed() : QString();
    const bool definedHand = definedMode && definedCards.startsWith(QLatin1String("ValidHand "));
    // Random: the server picks (never the client). RevealYouChoose/LookYouChoose/YouChoose: the effect's
    // controller picks from the affected player's hand instead of that player.
    // RevealTgtChoose: the link's target picks from the affected player's revealed hand (Rakdos Augermage).
    // Discard's Mode$ Random, or a Sacrifice's `Random$ True`: the cards are drawn from the candidates on the server.
    const bool randomPick =
        (discardRule && discardRule->random) || (!discard && linkSpec.random().trimmed() == QLatin1String("True"));
    const bool casterChooses = discardRule && discardRule->casterChooses;
    const bool targetChooses = discardRule && discardRule->targetChooses;
    // CR 701.20a / 701.20e: a reveal is shown to everyone, a look only to the player looking.
    const bool revealsHand = discardRule && discardRule->revealsHand;
    const bool showsHand = discardRule && discardRule->showsHand;
    // RevealNumber$: the affected player picks which cards to reveal; the controller chooses among those.
    int revealNumber = -1;
    if (revealsHand && linkSpec.hasRevealNumber() &&
        (!effectsupport::amountOf(link, QStringLiteral("RevealNumber"), handlerContext, &revealNumber,
                                  QStringLiteral("1")) ||
         revealNumber < 0)) {
        return QStringLiteral("this spell has no number of cards to reveal that the server can read");
    }
    // Mode$ Hand: the whole hand goes, nobody chooses; NumCards$ is not read.
    // LKI-PAID: an Optional$ Sacrifice with its own SacValid$ is a pick of up to Amount cards (min 0), asked here
    // rather than as the resolver's yes/no, so declining still lets RememberSacrificed$ remember "nothing".
    // An Optional$ TgtChoose Discard (rules::optionalDiscardPick) is the same "up to NumCards" pick, asked of each
    // discarding player; a player with an empty hand is asked nothing.
    const bool optionalPick =
        (!discard && linkSpec.hasNamed(validKey) && linkSpec.optional().trimmed() == QLatin1String("True")) ||
        rules::optionalDiscardPick(link);
    // StrictAmount$ True: exactly Amount$ permanents or none (Giant Opportunity's "you may sacrifice two Foods"). With
    // fewer matching permanents than that the sacrifice does nothing; an Optional$ one is first asked as a yes/no.
    const bool strictAmount = !discard && linkSpec.strictAmount().trimmed() == QLatin1String("True");
    const bool rememberSacrificed = !discard && linkSpec.rememberSacrificed().trimmed() == QLatin1String("True");
    const bool exploit = !discard && linkSpec.exploit().trimmed() == QLatin1String("True");
    // DESTROY-SAC: `Destroy$ True` (Imperial Edict) destroys the picked permanents instead of sacrificing them: the
    // leave step notes them as destroyed (Mode$ Destroyed triggers), and an indestructible pick survives.
    const bool destroy = !discard && linkSpec.destroy().trimmed() == QLatin1String("True");
    // Hand / RevealDiscardAll: the whole hand (or every card matching DiscardValid$) goes, nothing to choose.
    const bool wholeHand = discardRule && discardRule->wholeHand;
    // S4c2: `DiscardValid$ Card.IsRemembered` offers only the remembered cards; it needs a remembering earlier in
    // this resolve, otherwise the pick is refused.
    const bool rememberedOnly = discard && valid == QLatin1String("Card.IsRemembered");
    if (rememberedOnly && !remembered.produced) {
        const QString why = QStringLiteral("this discard picks among cards an earlier effect remembered, which the "
                                           "server doesn't have; resolve it by hand");
        gaplog::noteResolveGap(handlerContext.game, QStringLiteral("refused:resolve"), nameOf(handlerContext.spell), {},
                               api, why, QStringLiteral("resolve"));
        return why;
    }
    // SAC-EACH-VALID: with SacEachValid$ the sacrificed set is several `&` parts (an artifact AND a land) and the
    // player sacrifices one card of each. Each part is its own pick, in order, and a card picked for one part is
    // not offered for another.
    QStringList validParts;
    if (!discard && linkSpec.sacEachValid().trimmed() == QLatin1String("True")) {
        for (const QString &part : rules::splitTrimmed(valid, QLatin1Char('&'), Qt::KeepEmptyParts)) {
            if (!part.isEmpty()) {
                validParts.append(part);
            }
        }
    }
    if (validParts.isEmpty()) {
        validParts.append(valid);
    }
    // AnyNumber$ True (Mode$ TgtChoose): the player picks none up to all of the matching cards; NumCards$ is not read.
    const bool anyNumber = discard && linkSpec.anyNumber().trimmed() == QLatin1String("True");
    // T6u: ChangeNum$ is Forge's generic amount modifier; for a Sacrifice it is the amount when Amount$ is absent.
    const QString amountKey = discard                   ? QStringLiteral("NumCards")
                              : linkSpec.hasAmount()    ? QStringLiteral("Amount")
                              : linkSpec.hasChangeNum() ? QStringLiteral("ChangeNum")
                                                        : QStringLiteral("Amount");
    int amount = 0;
    if (!wholeHand && !anyNumber && !definedMode &&
        (!effectsupport::amountOf(link, amountKey, handlerContext, &amount, QStringLiteral("1")) || amount < 0)) {
        return QStringLiteral("this spell has no amount the server can read");
    }
    // DISCARD-TARGETED-2: Defined$ Targeted / TargetedPlayer / TargetedOrController read this link's own target
    // (set even when this link has no ValidTgts of its own: it keeps the parent link's target), unlike the shared
    // definedPlayers() which is built without it.
    const rules::PlayerSpec definedSpec = rules::PlayerSpec::parse(defined);
    const bool readsOwnTarget = definedSpec.kind == rules::PlayerSpec::Kind::TargetedPlayer ||
                                definedSpec.kind == rules::PlayerSpec::Kind::TargetedOrController ||
                                // PARENT-TARGET: the controller of the parent link's one target, which the
                                // handler context carries (the shared definedPlayers() is built without it).
                                definedSpec.kind == rules::PlayerSpec::Kind::ParentTargetedController;
    QList<Server_Player *> definedTargeted;
    if (readsOwnTarget) {
        definedresolver::resolvePlayers(definedSpec, handlerContext, definedTargeted);
    }
    // L6b: "any number of target players each discard": one affected player per arrow, in arrow order.
    QList<Server_Player *> targetedAffected;
    for (const Target &each : arm.allTargets) {
        if (targeted && each.player && !targetedAffected.contains(each.player)) {
            targetedAffected.append(each.player);
        }
    }
    if (targeted && targetedAffected.isEmpty()) {
        targetedAffected.append(target.player);
    }
    // A card-valued Defined$ (TriggeredBlocker, or the trigger's own source): the exact permanents to sacrifice, not
    // a player to pick one. Their controllers are the affected players and only those cards are candidates, so
    // nothing is asked.
    QSet<const Server_Card *> namedCards;
    QList<Server_Player *> namedControllers;
    // t8-763: a plural `TriggeredSources` with an Amount$ (a trigger cost's payment link) picks that many of the
    // named cards among the payer's own.
    const bool picksSources = !discard && linkSpec.hasAmount() &&
                              rules::DefinedSpec::parse(defined).kind == rules::DefinedSpec::Kind::TriggeredSource &&
                              rules::DefinedSpec::parse(defined).plural;
    if (picksSources) {
        const Server_Card *offer = handlerContext.spell;
        if (offer && offer->isOfferedTrigger()) {
            for (Server_Card *source : offer->getOfferedEvent().remainingEventSources()) {
                if (source->getZone() && source->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
                    namedCards.insert(source);
                }
            }
        }
    } else if (!discard && !sacSelf) {
        const rules::DefinedSpec::Kind definedKind = rules::DefinedSpec::parse(defined).kind;
        if (definedKind == rules::DefinedSpec::Kind::TriggeredBlocker ||
            definedKind == rules::DefinedSpec::Kind::TriggeredSource) {
            QList<EffectTarget> resolved;
            const QString why = definedresolver::resolveCards(rules::DefinedSpec::parse(defined), handlerContext,
                                                              ZoneNames::TABLE, resolved);
            if (!why.isEmpty()) {
                return why;
            }
            for (const EffectTarget &each : resolved) {
                if (!each.card) {
                    continue;
                }
                namedCards.insert(each.card);
                if (each.controller && !namedControllers.contains(each.controller)) {
                    namedControllers.append(each.controller);
                }
            }
        }
    }
    // CR 101.4: players asked in turn order starting with the active player (APNAP), not seat order.
    const auto apnapDefined = [&](const QString &spec) {
        const QList<Server_Player *> group = definedPlayers(spec);
        Server_Player *active = nullptr;
        for (Server_Player *candidate : serverrules::livePlayers(handlerContext.game)) {
            if (candidate->getPlayerId() == handlerContext.game->turn().getActivePlayer()) {
                active = candidate;
            }
        }
        return (active && group.size() > 1) ? effectsupport::inTurnOrderFrom(handlerContext.game, group, active, false)
                                            : group;
    };
    QList<Server_Player *> affected = picksSources                  ? QList<Server_Player *>{caster}
                                      : !namedControllers.isEmpty() ? namedControllers
                                      : sacSelf                     ? QList<Server_Player *>{caster}
                                      : targeted                    ? targetedAffected
                                      : readsOwnTarget              ? definedTargeted
                                                                    : apnapDefined(defined);
    if (targetChooses) {
        // RevealTgtChoose: the Defined player discards (Forge: getDefinedPlayersOrTargeted) and the link's target
        // chooses from that player's revealed hand, so the target is not the discarder.
        const QList<Server_Player *> definedOnes = apnapDefined(defined);
        if (!definedOnes.isEmpty()) {
            affected = definedOnes;
        }
    }
    // DISCARD-DEFINED: a plain card set is resolved anywhere; only the cards in a hand are discarded, grouped by
    // that hand. `ValidHand <filter>` filters the hand of each affected player inside the loop instead.
    QHash<Server_Player *, QList<Server_Card *>> definedPool;
    QList<Server_Player *> definedOrder;
    if (definedMode && !definedHand) {
        QString form = definedCards.isEmpty() ? defined : definedCards;
        if (form == QLatin1String("DelayTriggerRemembered") || form == QLatin1String("DelayTriggerRememberedLKI")) {
            form = QStringLiteral("Remembered"); // the delayed trigger's carried cards (DELAY-S1)
        }
        QList<EffectTarget> resolved;
        const QString why =
            definedresolver::resolveCardsAnywhere(rules::DefinedSpec::parse(form), handlerContext, resolved);
        if (!why.isEmpty()) {
            gaplog::noteResolveGap(handlerContext.game, QStringLiteral("refused:resolve"), nameOf(handlerContext.spell),
                                   {}, api, why, QStringLiteral("resolve"));
            return why;
        }
        for (const EffectTarget &each : resolved) {
            Server_Card *c = each.card;
            Server_CardZone *cardZone = c ? c->getZone() : nullptr;
            auto *holder = cardZone ? qobject_cast<Server_Player *>(cardZone->getPlayer()) : nullptr;
            if (!holder) {
                continue;
            }
            // A card an earlier Draw link will put in this hand counts as there: the discard step runs after the draw.
            const bool inHand = cardZone->getName() == QLatin1String(ZoneNames::HAND);
            const bool drawn =
                cardZone->getName() == QLatin1String(ZoneNames::DECK) && plannedDrawn.value(holder).contains(c);
            if (!inHand && !drawn) {
                continue; // not in a discardable zone
            }
            if (!definedPool.contains(holder)) {
                definedOrder.append(holder);
            }
            if (!definedPool[holder].contains(c)) {
                definedPool[holder].append(c);
            }
        }
        affected = definedOrder;
    }
    for (Server_Player *p : affected) {
        // CANT-ACTION: a `Mode$ CantDiscard` static names this player against the caster's effect, so nothing is
        // discarded from them.
        if (discard && !serverrules::canDiscard(p, caster)) {
            continue;
        }
        const bool yours = payerIsYou || p == caster; // whom "you" in the filter names
        Server_CardZone *zone = p->getZones().value(discard ? ZoneNames::HAND : ZoneNames::TABLE);
        QList<Server_Card *> pool = zone ? zone->getCards() : QList<Server_Card *>();
        pool.removeIf([](const Server_Card *c) { return !serverrules::exists(c); }); // CR 702.26b
        if (picksSources || !namedCards.isEmpty()) {
            pool.removeIf([&namedCards](const Server_Card *c) { return !namedCards.contains(c); });
        }
        if (discard) {
            pool.append(plannedDrawn.value(p)); // PROMPT-AFTER: cards an earlier Draw link will have put here
        }
        QList<int> shownIds;         // empty: the whole hand
        QList<Server_Card *> chosen; // every part's pick; a sacrifice leaves in one step
        bool optedIn = false;        // an Optional$ hand discard the player said yes to (even with an empty hand)
        bool asked = false;
        bool nothingToShow = false;
        for (const QString &part : validParts) {
            rules::ValidSelector selector =
                rules::ValidSelector::parse(part.isEmpty() || rememberedOnly ? QStringLiteral("Card") : part,
                                            {.allowX = true, .allowY = true, .allowNamedVar = true});
            // VALID-X: a `cmcEQX` style filter reads X from the ability's SVars; bind it now or every card answers
            // Unknown. The hand being picked from is listed for the count, since this link reads it itself.
            if (const QString why = effectsupport::bindSelectorX(selector, part, handlerContext, p); !why.isEmpty()) {
                gaplog::noteResolveGap(handlerContext.game, QStringLiteral("refused:resolve"),
                                       nameOf(handlerContext.spell), {}, api, why, QStringLiteral("resolve"));
                return why;
            }
            QList<Server_Card *> candidates;
            if (definedMode) {
                // DISCARD-DEFINED: the named set goes exactly, nobody is asked.
                if (definedHand) {
                    const rules::ValidSelector filter =
                        rules::ValidSelector::parse(definedCards.mid(QStringLiteral("ValidHand ").size()).trimmed());
                    for (Server_Card *c : pool) {
                        rules::CardFacts facts = factsOf(library, c, yours, sourcePermanent && c == sourcePermanent);
                        facts.offBattlefield = true;
                        facts.ownerKnown = true;
                        facts.ownerId = p->getPlayerId();
                        facts.youOwn = yours;
                        // OWNED-BY: the ids an `OwnedBy <spec>` word can name in this resolve; an id it does not have
                        // stays -1, which answers Unknown rather than No.
                        facts.ownedBy.chosen =
                            handlerContext.chosenPlayer ? handlerContext.chosenPlayer->getPlayerId() : -1;
                        facts.ownedBy.targeted = target.player ? target.player->getPlayerId() : -1;
                        facts.ownedBy.parentTarget = handlerContext.parentTargetController
                                                         ? handlerContext.parentTargetController->getPlayerId()
                                                         : -1;
                        if (handlerContext.spell && handlerContext.spell->isOfferedTrigger()) {
                            const TriggerEventRecord &event = handlerContext.spell->getOfferedEvent();
                            facts.ownedBy.triggered = event.player;
                            facts.ownedBy.triggeredTarget = event.damagedPlayer;
                            facts.ownedBy.triggeredDefender = event.defendingPlayer;
                        }
                        facts.targetPlayerKnown = target.player != nullptr;
                        facts.controlledByTarget = target.player != nullptr && p == target.player;
                        facts.rememberedKnown = remembered.produced;
                        facts.isRemembered = remembered.produced && remembered.cards.contains(c);
                        if (remembered.chosenProduced) {
                            facts.chosenCardKnown = true;
                            facts.isChosenCard = remembered.chosen.contains(c);
                        }
                        if (remembered.playersProduced) {
                            facts.rememberedPlayerKnown = true;
                            for (const Server_Player *rememberedPlayer : remembered.players) {
                                if (rememberedPlayer) {
                                    facts.rememberedPlayerIds.append(rememberedPlayer->getPlayerId());
                                }
                            }
                            facts.controlledByRememberedPlayer = remembered.players.contains(p);
                        }
                        effectsupport::applySpellChosenType(facts, &remembered);
                        const rules::Match m = filter.matches(facts);
                        if (m == rules::Match::Unknown) {
                            const QString why =
                                QStringLiteral("can't tell whether a card in %1's hand is %2; resolve it by hand")
                                    .arg(p->getPlayerName(),
                                         definedCards.mid(QStringLiteral("ValidHand ").size()).trimmed());
                            gaplog::noteResolveGap(handlerContext.game, QStringLiteral("refused:resolve"),
                                                   nameOf(handlerContext.spell), {}, api, why,
                                                   QStringLiteral("resolve"));
                            return why;
                        }
                        if (m == rules::Match::Yes) {
                            candidates.append(c);
                        }
                    }
                } else {
                    candidates = definedPool.value(p);
                }
            } else {
                if (rememberedOnly) {
                    // S4c2: "discard one of them": only the cards an earlier link remembered (the drawn cards) are on
                    // offer.
                    QList<Server_Card *> kept;
                    for (Server_Card *c : pool) {
                        if (remembered.cards.contains(c)) {
                            kept.append(c);
                        }
                    }
                    pool = kept;
                }
                if (revealNumber >= 0 && pool.size() > revealNumber) {
                    QList<Server_Card *> revealed;
                    if (revealNumber > 0) {
                        PromptSpec spec;
                        spec.kind = PromptSpec::PickCards;
                        spec.responderId = p->getPlayerId();
                        spec.min = spec.max = revealNumber;
                        spec.text = QStringLiteral("Reveal %1 card(s) from your hand").arg(revealNumber);
                        for (const Server_Card *c : pool) {
                            spec.options.append(handOption(p, c));
                        }
                        QStringList keys;
                        if (!ask(spec, keys)) {
                            return prompts.refusal;
                        }
                        for (Server_Card *c : pool) {
                            if (keys.contains(QStringLiteral("c%1").arg(c->getId()))) {
                                revealed.append(c);
                                shownIds.append(c->getId());
                            }
                        }
                    }
                    pool = revealed;
                }
                // t8-194: a Sacrifice's pool is on the battlefield, so its cards get the combat relations there. The
                // attacker of an offered attack/block trigger is the one `blockingTriggeredAttacker` names.
                const Server_Card *triggerAttacker = nullptr;
                if (!discard && handlerContext.spell && handlerContext.spell->isOfferedTrigger()) {
                    triggerAttacker = handlerContext.spell->getOfferedEvent().attackerPtr();
                }
                for (Server_Card *c : pool) {
                    // A card an earlier part already took is not offered again: an artifact land fills one part only.
                    if (chosen.contains(c)) {
                        continue;
                    }
                    // T8-964: a random draw leaves out a permanent an earlier link of this plan already sacrifices
                    // (the next pass of Tyrant of Discord's repeat), or it could be drawn twice.
                    if (!discard && randomPick && handlerContext.leaving(c)) {
                        continue;
                    }
                    rules::CardFacts pickFacts = factsOf(library, c, yours, sourcePermanent && c == sourcePermanent);
                    if (!discard) {
                        serverrules::fillCombatRelations(pickFacts, c, sourcePermanent, triggerAttacker,
                                                         handlerContext.game->getCombat(), yours ? p : caster,
                                                         &remembered.cards);
                    }
                    // `SacValid$ ...ControlledByTargeted`: the affected player is the link's player target.
                    pickFacts.targetPlayerKnown = targeted && target.player != nullptr;
                    pickFacts.controlledByTarget = target.player != nullptr && p == target.player;
                    // `SacValid$ Card.ChosenCard` (a DefinedCost_ChosenCard chain): the card an earlier link chose.
                    if (remembered.chosenProduced) {
                        pickFacts.chosenCardKnown = true;
                        pickFacts.isChosenCard = remembered.chosen.contains(c);
                    }
                    effectsupport::applySpellChosenType(pickFacts,
                                                        &remembered); // Q3a: a spell's chosen type/colour/name
                    const rules::Match m = valid.isEmpty() ? rules::Match::Yes : selector.matches(pickFacts);
                    if (m == rules::Match::Unknown) {
                        return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                            .arg(discard ? QStringLiteral("a card in %1's hand").arg(p->getPlayerName()) : nameOf(c),
                                 valid);
                    }
                    if (m == rules::Match::Yes) {
                        // CANT-ACTION: a `Mode$ CantSacrifice` static covers it, so the effect can't sacrifice it. A
                        // Destroy$ sacrifice destroys the card instead, which that static does not stop.
                        if (!discard && !destroy &&
                            !effectsupport::moveProhibitedRefusal(
                                 c, /*sacrifice=*/true, QStringLiteral("Graveyard"), caster,
                                 handlerContext.game && handlerContext.game->isResolvingTriggered(), picksSources)
                                 .isEmpty()) {
                            continue;
                        }
                        candidates.append(c);
                    }
                }
            }
            nothingToShow = nothingToShow || pool.isEmpty();
            QList<Server_Card *> picked = candidates;
            // UnlessType$: one card of that type may be discarded instead of the full amount. Asked first, as "pick up
            // to one"; picking none leaves the ordinary discard. With one card or an amount of one there is nothing to
            // save.
            bool unlessTaken = false;
            const QString unlessType = discard ? linkSpec.unlessType().trimmed() : QString();
            if (!unlessType.isEmpty() && amount > 1 && candidates.size() > 1) {
                const rules::ValidSelector unlessSelector = rules::ValidSelector::parse(unlessType);
                PromptSpec spec;
                spec.kind = PromptSpec::PickCards;
                spec.responderId = p->getPlayerId();
                spec.min = 0;
                spec.max = 1;
                spec.text = QStringLiteral("Discard one %1 card instead of %2 cards? Pick none to discard %2")
                                .arg(unlessType)
                                .arg(amount);
                bool revealsDrawn = false;
                for (Server_Card *c : candidates) {
                    rules::CardFacts unlessFacts = factsOf(library, c, yours, sourcePermanent && c == sourcePermanent);
                    effectsupport::applySpellChosenType(unlessFacts, &remembered);
                    const rules::Match m = unlessSelector.matches(unlessFacts);
                    if (m == rules::Match::Unknown) {
                        return QStringLiteral("can't tell whether a card in %1's hand is %2; resolve it by hand")
                            .arg(p->getPlayerName(), unlessType);
                    }
                    if (m == rules::Match::Yes) {
                        spec.options.append(handOption(p, c));
                    }
                    revealsDrawn = revealsDrawn || plannedDrawn.value(p).contains(c);
                }
                if (!spec.options.isEmpty()) {
                    if (revealsDrawn && prompts.truncateAtReveal && prompts.wouldAsk()) {
                        prompts.truncated = true;
                        break;
                    }
                    QStringList keys;
                    if (!ask(spec, keys)) {
                        prompts.revealsDraw = revealsDrawn && prompts.needed.valid;
                        return prompts.refusal;
                    }
                    for (Server_Card *c : candidates) {
                        if (keys.contains(QStringLiteral("c%1").arg(c->getId()))) {
                            picked = {c};
                            unlessTaken = true;
                        }
                    }
                }
            }
            bool strictNone = false;
            if (strictAmount && !definedMode && amount > 0) {
                if (int(candidates.size()) < amount) {
                    strictNone = true;
                } else if (optionalPick) {
                    const PromptSpec confirm =
                        twoOptionPrompt(PromptSpec::Confirm, p->getPlayerId(),
                                        QStringLiteral("Sacrifice %1 permanent(s)?").arg(amount), QStringLiteral("yes"),
                                        QStringLiteral("no"), QStringLiteral("Sacrifice"), QStringLiteral("Don't"));
                    QStringList answer;
                    if (!ask(confirm, answer)) {
                        return prompts.refusal; // empty when cursor->needed holds the question to ask
                    }
                    strictNone = answer.value(0) != QLatin1String("yes");
                }
            }
            if (definedMode) {
                // every named card is discarded: no amount, no pick
            } else if (wholeHand && rules::optionalHandDiscardEach(link)) {
                // Each player in the group (turn order from the active player) is asked whether to discard their
                // hand; a no keeps it. A player with nothing to discard is asked too, so the prompts do not
                // show who holds cards.
                const PromptSpec confirm = twoOptionPrompt(
                    PromptSpec::Confirm, p->getPlayerId(), QStringLiteral("Discard your hand?"), QStringLiteral("yes"),
                    QStringLiteral("no"), QStringLiteral("Discard"), QStringLiteral("Don't"));
                QStringList answer;
                if (!ask(confirm, answer)) {
                    return prompts.refusal; // empty when cursor->needed holds the question to ask
                }
                if (answer.value(0) != QLatin1String("yes")) {
                    picked.clear();
                } else {
                    optedIn = true;
                }
            } else if (wholeHand || unlessTaken) {
                // nothing more to pick
            } else if (amount == 0 && !anyNumber) {
                picked.clear();
            } else if (strictNone) {
                picked.clear();
            } else if (anyNumber && candidates.isEmpty()) {
                picked.clear();
            } else if (candidates.size() > amount && randomPick) {
                // Partial Fisher-Yates on the server's RNG: the first `amount` of the shuffled candidates.
                picked = candidates;
                randompick::partialShuffle(picked, amount);
                picked = picked.mid(0, amount);
            } else if (anyNumber || candidates.size() > amount ||
                       (optionalPick && !strictAmount && !candidates.isEmpty())) {
                PromptSpec spec;
                spec.kind = PromptSpec::PickCards;
                spec.responderId = targetChooses   ? (target.player ? target.player->getPlayerId() : p->getPlayerId())
                                   : casterChooses ? caster->getPlayerId()
                                                   : p->getPlayerId();
                // Forge: an Optional$ Sacrifice is "up to Amount" (min 0), not a yes/no before an exact pick.
                spec.min = ((optionalPick && !strictAmount) || anyNumber) ? 0 : amount;
                spec.max = anyNumber ? int(candidates.size()) : qMin(amount, int(candidates.size()));
                spec.text = anyNumber ? QStringLiteral("Discard any number of cards")
                            : discard ? (optionalPick ? QStringLiteral("You may discard up to %1 card(s)").arg(amount)
                                                      : QStringLiteral("Discard %1 card(s)").arg(amount))
                            : exploit ? QStringLiteral("Exploit: you may sacrifice a creature")
                            : destroy ? QStringLiteral("Destroy %1 permanent(s)").arg(amount)
                                      : QStringLiteral("Sacrifice %1 permanent(s)").arg(amount);
                for (Server_Card *c : candidates) {
                    PromptOption o;
                    o.key = QStringLiteral("c%1").arg(c->getId());
                    o.label = c->getName();
                    o.playerId = p->getPlayerId();
                    o.zoneName = discard ? ZoneNames::HAND : ZoneNames::TABLE;
                    o.cardId = c->getId();
                    spec.options.append(o);
                }
                if (showsHand) {
                    spec.shownHandOf = p->getPlayerId();
                    spec.shownCardIds = shownIds;
                    spec.shownToAll = revealsHand;
                }
                asked = true;
                bool revealsDrawn = false;
                for (const Server_Card *c : candidates) {
                    revealsDrawn = revealsDrawn || plannedDrawn.value(p).contains(const_cast<Server_Card *>(c));
                }
                if (revealsDrawn && prompts.truncateAtReveal && prompts.wouldAsk()) {
                    // The caster never answered: keep the draw, leave this pick and the rest for the players.
                    prompts.truncated = true;
                    break;
                }
                QStringList keys;
                if (!ask(spec, keys)) {
                    prompts.revealsDraw = revealsDrawn && prompts.needed.valid;
                    return prompts.refusal; // empty when cursor->needed holds the question to ask
                }
                picked.clear();
                for (const QString &key : keys) {
                    for (Server_Card *c : candidates) {
                        if (c->getId() == key.mid(1).toInt()) {
                            picked.append(c);
                        }
                    }
                }
            }
            for (Server_Card *c : picked) {
                if (!chosen.contains(c)) {
                    chosen.append(c);
                }
            }
        } // each part of the sacrificed set
        if (prompts.truncated) {
            break; // the rest of the picks is left for the players (a discard that depends on a draw)
        }
        if (picksSources || (!discard && linkSpec.payerIsYou().trimmed() == QLatin1String("True"))) {
            // t8-763 / COST-PAID-LKI: CR 603.10, read before it leaves. A trigger cost's own `Sac<...>` is paid by an
            // unless payment link (`PayerIsYou$`), and a later `Sacrificed$CardPower` amount reads these facts.
            for (Server_Card *c : chosen) {
                remembered.paymentSacrificed.append(
                    factsOf(library, c, yours, sourcePermanent && c == sourcePermanent));
            }
        }
        if (showsHand && !asked && !nothingToShow && (revealsHand || p != caster)) {
            Step show{stepkind::Handler};
            show.effect = std::make_shared<ShowHandEffect>(p, shownIds, revealsHand, caster->getPlayerId());
            steps.append(show);
        }
        if (discard && linkSpec.rememberDiscarded().trimmed() == QLatin1String("True")) {
            // Windfall: the count of the largest discard this link makes, for a later Draw's amount.
            remembered.highestDiscarded = qMax(remembered.highestDiscarded, int(chosen.size()));
        }
        // LKI-PAID: RememberDiscarded$ remembers the discarded cards for the later links of this resolve. The cards
        // are held by pointer and read at plan time, before the discard step runs, so the facts they give a later
        // count are the ones they had in the hand.
        // W23-6: RememberDiscardingPlayers$ remembers each player who really discards at least one card (a player
        // with an empty hand is not remembered unless they chose to discard: Optional$ yes, CR 701.9), for a later
        // `Draw | Defined$ Remembered`. Planning-time only, so there is nothing to undo beyond the discard steps
        // themselves.
        if (discard && linkSpec.rememberDiscardingPlayers().trimmed() == QLatin1String("True")) {
            remembered.playersProduced = true;
            if ((!chosen.isEmpty() || optedIn) && !remembered.players.contains(p)) {
                remembered.players.append(p);
            }
        }
        if (discard && linkSpec.rememberDiscarded().trimmed() == QLatin1String("True")) {
            remembered.produced = true;
            for (Server_Card *c : chosen) {
                if (!remembered.cards.contains(c)) {
                    remembered.cards.append(c);
                }
            }
        }
        if (discard) {
            if (!chosen.isEmpty()) {
                Step step{stepkind::Discard, {p}, 0};
                step.discarded = chosen;
                step.causeControllerId = caster->getPlayerId(); // ValidCause$: this link's spell or ability
                // F2-5: a card two replacement lines move differently (madness against exile, exile against hand):
                // its owner picks the result now, before anything changes (the card is hidden: only the owner asks).
                for (Server_Card *c : chosen) {
                    effectsupport::AutomatedMoveOptions moveOptions;
                    moveOptions.cause = effectsupport::DiscardCause::Effect;
                    moveOptions.causeControllerId = step.causeControllerId;
                    moveOptions.ask = ask;
                    moveOptions.chooserId = p->getPlayerId();
                    moveOptions.hidden = true;
                    moveOptions.mayAskChoice = [&](const effectsupport::MoveVerdict &verdict) {
                        // Stays manual: an earlier step changed the board, or a result puts the card back in the hand
                        // or somewhere in the library but the top (the discard would still count, which the undo
                        // can't take back yet). DISCARD-LIBRARY: the top of the library, and the graveyard it is
                        // declined to, are fine.
                        bool refuse = false;
                        for (const Step &earlier : steps) {
                            refuse = refuse || (earlier.op != stepkind::Draw && earlier.op != stepkind::Life &&
                                                earlier.op != stepkind::Discard);
                        }
                        for (const effectsupport::MoveChoice &option : verdict.choices) {
                            const bool exile = option.zone == QLatin1String(ZoneNames::EXILE);
                            const bool grave = option.zone == QLatin1String(ZoneNames::GRAVE);
                            const bool top =
                                option.zone == QLatin1String(ZoneNames::DECK) && option.libraryPosition == 0;
                            refuse = refuse || !(exile || grave || top);
                        }
                        if (refuse) {
                            gaplog::noteResolveGap(caster->getGame(), QStringLiteral("refused:replacement-choice"),
                                                   c->getName(), {}, QStringLiteral("Discard"),
                                                   QStringLiteral("discard replacement choice"),
                                                   QStringLiteral("resolve"));
                        }
                        return !refuse;
                    };
                    const effectsupport::AutomatedMoveResult move =
                        effectsupport::automatedMove(library, arm.players, c, p, p, QStringLiteral("Hand"),
                                                     QStringLiteral("Graveyard"), moveOptions);
                    if (move.pending) {
                        return prompts.refusal; // empty when cursor->needed holds the question to ask
                    }
                    if (!move.hadChoices) {
                        if (!move.refusal.isEmpty() || move.verdict.blocker) {
                            return QStringLiteral("%1 changes where discarded cards go; resolve it by hand")
                                .arg(nameOf(move.verdict.blocker ? move.verdict.blocker : c));
                        }
                        continue;
                    }
                    if (!move.refusal.isEmpty() || move.verdict.blocker) {
                        return move.refusal.isEmpty()
                                   ? QStringLiteral("%1 changes where discarded cards go; resolve it by hand")
                                         .arg(nameOf(move.verdict.blocker))
                                   : move.refusal;
                    }
                    DiscardRedirect redirect;
                    redirect.zone = move.verdict.zone;
                    redirect.madness = move.verdict.madness;
                    redirect.reveal = move.verdict.reveal;
                    step.discardRedirects.insert(c->getId(), redirect);
                }
                steps.append(step);
            }
        } else {
            Step step{stepkind::LeaveBattlefield, {}, 0};
            step.sacrificed = !destroy;
            step.destroyed = destroy;
            step.causerId = caster ? caster->getPlayerId() : -1;
            // CR 702.110b: an exploiter that has already left the battlefield exploits nothing.
            if (exploit && sourcePermanent && sourcePermanent->getZone() &&
                sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
                step.exploiter = sourcePermanent;
            }
            if (rememberSacrificed) {
                remembered.produced = true; // even a pick of nothing: Remembered$Amount is then 0
            }
            for (Server_Card *c : chosen) {
                if (destroy) {
                    // DESTROY-SAC: the Destroy arm's own answer (destroyOutcome): an indestructible permanent
                    // survives (the link still resolves). What would replace the destruction (regeneration, a
                    // shield counter, Umbra armor) needs the Destroy arm's steps, so it stays manual.
                    const resolveinternal::DestructionSave outcome = resolveinternal::destroyOutcome(
                        handlerContext.game, library, p, c, !serverrules::cantRegenerate(link));
                    if (outcome.kind == resolveinternal::DestructionSave::Survives) {
                        continue;
                    }
                    if (outcome.kind == resolveinternal::DestructionSave::Unknown ||
                        outcome.kind == resolveinternal::DestructionSave::Ambiguous) {
                        return outcome.reason;
                    }
                    if (outcome.kind != resolveinternal::DestructionSave::None) {
                        const QString why =
                            (outcome.kind == resolveinternal::DestructionSave::Regenerate
                                 ? QStringLiteral("%1 would regenerate; resolve its destroy by hand")
                                 : QStringLiteral("%1 would be saved from destruction; resolve its destroy by hand"))
                                .arg(nameOf(c));
                        gaplog::noteResolveGap(handlerContext.game, QStringLiteral("refused:resolve"),
                                               nameOf(handlerContext.spell), {}, api, why, QStringLiteral("resolve"));
                        return why;
                    }
                }
                const QString reason = leave(c, p, step);
                if (!reason.isEmpty()) {
                    return reason;
                }
                if (rememberSacrificed && !remembered.cards.contains(c)) {
                    remembered.cards.append(c);
                }
            }
            if (!step.cards.isEmpty()) {
                steps.append(step);
            }
        }
    }
    ++supportedEffects;
    if (prompts.truncated) {
        skippedWarnings.append(QStringLiteral("the discard that depends on the cards just drawn, and everything "
                                              "after it"));
        outcome = ArmOutcome::Break;
        return {};
    }
    outcome = ArmOutcome::Continue;
    return {};
}

void noteExploited(Server_Game *game,
                   const rules::CardScriptLibrary &library,
                   Server_Card *sacrificed,
                   int controllerId,
                   Server_Card *exploiter)
{
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::Exploited;
    event.subject = sacrificed;
    serverrules::applyPublicIdentity(event, sacrificed);
    event.token = sacrificed->getDestroyOnZoneChange();
    event.controllerId = controllerId;
    event.turnPlayerId = game->turn().getActivePlayer();
    event.facts = factsOf(library, sacrificed, true, false);
    event.blockerCard = exploiter; // TriggerEventRule::subjectHasBlocker: the second party, judged by ValidSource$
    event.blockerControllerId = exploiter->getZone()->getPlayer()->getPlayerId();
    event.blockerFacts = factsOf(library, exploiter, true, false);
    game->noteTriggerEvent(event);
}

void executeDiscardStep(Server_Game *game, const Step &step, GameEventStorage &ges, QList<ResolveUndoStep> &recordSteps)
{
    Server_Player *p = step.players.first();
    Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
    Server_CardZone *grave = p->getZones().value(ZoneNames::GRAVE);
    ResolveUndoStep undoStep;
    undoStep.kind = ResolveUndoStep::Discard;
    undoStep.playerId = p->getPlayerId();
    QList<int> ids;
    for (const Server_Card *c : step.discarded) {
        ids.append(c->getId());
    }
    // KW-MADNESS / MADNESS-MORE: every discarded card with madness is exiled instead and marked pending; its owner
    // is asked one at a time, in discard order. The question waits for the current resolve to finish (the deferred
    // hook in Server_Game::openDeferredEnterPrompt), so a discard answered through a pick prompt still exiles.
    QList<Server_Card *> madnessCards;
    QList<Server_Card *> toGrave;
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    Server_CardZone *exileZone = p->getZones().value(ZoneNames::EXILE);
    QList<Server_Card *> exiledInstead; // exiled by another line (F2-5: or one the owner picked), not by madness
    QList<Server_Card *> onTop;         // DISCARD-LIBRARY: the owner chose the top of the library, in discard order
    Server_CardZone *deckZone = p->getZones().value(ZoneNames::DECK);
    for (Server_Card *c : step.discarded) {
        const auto picked = step.discardRedirects.constFind(c->getId());
        if (picked != step.discardRedirects.constEnd() && picked->zone == QLatin1String(ZoneNames::GRAVE)) {
            toGrave.append(c); // an optional replacement the owner declined
            continue;
        }
        if (picked != step.discardRedirects.constEnd() && picked->zone == QLatin1String(ZoneNames::DECK)) {
            if (deckZone) {
                onTop.append(c);
            } else {
                toGrave.append(c);
            }
            continue;
        }
        if (picked != step.discardRedirects.constEnd()) {
            // The owner's pick (exile only; other results stay manual at planning).
            if (exileZone) {
                (picked->madness ? madnessCards : exiledInstead).append(c);
            } else {
                toGrave.append(c);
            }
            continue;
        }
        if (library && exileZone) {
            effectsupport::AutomatedMoveOptions moveOptions;
            moveOptions.cause = effectsupport::DiscardCause::Effect;
            moveOptions.causeControllerId = step.causeControllerId;
            const effectsupport::AutomatedMoveResult move =
                effectsupport::automatedMove(*library, serverrules::livePlayers(game), c, p, p, QStringLiteral("Hand"),
                                             QStringLiteral("Graveyard"), moveOptions);
            const effectsupport::MoveVerdict &verdict = move.verdict;
            if (!move.refusal.isEmpty() || verdict.blocker) {
                continue; // a new blocker: leave the card in hand for manual play, never drop it silently
            }
            if (verdict.redirector == c && verdict.zone == QLatin1String(ZoneNames::EXILE)) {
                madnessCards.append(c);
                continue;
            }
            // Another permanent's redirect (Rest in Peace, Leyline of the Void): exiled, and still discarded.
            if (verdict.redirector && verdict.zone == QLatin1String(ZoneNames::EXILE)) {
                exiledInstead.append(c);
                continue;
            }
        }
        toGrave.append(c);
    }
    for (Server_Card *c : madnessCards) {
        moveCards(ges, p, hand, {c}, exileZone, 0);
    }
    if (!exiledInstead.isEmpty()) {
        moveCards(ges, p, hand, exiledInstead, exileZone, 0);
    }
    moveCards(ges, p, hand, toGrave, grave, 0);
    QStringList topNames; // the discarded cards now on top of the library, in discard order (for undo)
    for (Server_Card *c : onTop) {
        const bool revealed = step.discardRedirects.value(c->getId()).reveal; // before the move renumbers it
        moveCards(ges, p, hand, {c}, deckZone, 0);
        if (!deckZone->getCards().isEmpty()) {
            // Still discarded (CR 701.9c): the discard triggers see it.
            topNames.append(deckZone->getCards().first()->getName());
            game->noteDiscard(deckZone->getCards().first(), p->getPlayerId(), step.causeControllerId);
            if (revealed) {
                Event_RevealCards reveal;
                reveal.set_zone_name(ZoneNames::DECK);
                reveal.set_number_of_cards(1);
                reveal.add_card_id(0);
                deckZone->getCards().first()->getInfo(reveal.add_cards());
                ges.enqueueGameEvent(reveal, p->getPlayerId());
            }
        }
    }
    if (!topNames.isEmpty()) {
        undoStep.data.insert(QStringLiteral("libraryNames"), topNames);
    }
    for (int k = 0; k < ids.size(); ++k) {
        const int id = ids.at(k);
        if (exiledInstead.contains(step.discarded.at(k)) && exileZone->getCard(id)) {
            // Exiled instead, but still discarded (CR 701.9c): the discard triggers see it, as for madness.
            undoStep.discardedCardIds.append(id);
            game->noteDiscard(exileZone->getCard(id), p->getPlayerId(), step.causeControllerId);
            continue;
        }
        Server_Card *gone = grave->getCard(id);
        if (!gone && madnessCards.contains(step.discarded.at(k)) && exileZone->getCard(id)) {
            gone = exileZone->getCard(id);
            gone->setMadness(Server_Card::MadnessPending);
            p->queueMadness(id);
        }
        if (gone) {
            undoStep.discardedCardIds.append(id);
            game->noteDiscard(gone, p->getPlayerId(), step.causeControllerId);
        }
    }
    if (!madnessCards.isEmpty() && !step.holdMadness) {
        p->askNextMadness(ges);
    }
    if (!undoStep.discardedCardIds.isEmpty() || !topNames.isEmpty()) {
        recordSteps.append(undoStep);
    }
}

QString checkDiscardUndo(Server_Game *game, const ResolveUndoStep &step)
{
    Server_Player *p = findLivePlayer(game, step.playerId);
    if (!p) {
        return QStringLiteral("an affected player is no longer in the game");
    }
    Server_CardZone *grave = p->getZones().value(ZoneNames::GRAVE);
    if (!grave || !p->getZones().value(ZoneNames::HAND)) {
        return QStringLiteral("%1's zones are unavailable").arg(p->getPlayerName());
    }
    Server_CardZone *exile = p->getZones().value(ZoneNames::EXILE);
    // DISCARD-LIBRARY: the cards put on top of the library must still be the top cards, in the order they went on.
    const QStringList topNames = step.data.value(QStringLiteral("libraryNames")).toStringList();
    Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
    if (!topNames.isEmpty()) {
        const QList<Server_Card *> cards = deck ? deck->getCards() : QList<Server_Card *>();
        bool intact = cards.size() >= topNames.size();
        for (int i = 0; intact && i < topNames.size(); ++i) {
            intact = cards.at(i)->getName() == topNames.at(topNames.size() - 1 - i);
        }
        if (!intact) {
            return QStringLiteral("a card discarded by %1 is no longer on top of their library")
                .arg(p->getPlayerName());
        }
    }
    for (int cardId : step.discardedCardIds) {
        // KW-MADNESS: a madness card still waiting in exile for its owner's answer is undone with the discard.
        const Server_Card *waiting = exile ? exile->getCard(cardId) : nullptr;
        if (waiting && waiting->getMadness() == Server_Card::MadnessPending) {
            continue;
        }
        if (!grave->getCard(cardId) && !(exile && exile->getCard(cardId))) { // F2-5: exiled instead
            return QStringLiteral("a card discarded by %1 is no longer in their graveyard").arg(p->getPlayerName());
        }
    }
    return {};
}

void undoDiscardStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges)
{
    Server_Player *p = findLivePlayer(game, step.playerId);
    Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
    Server_CardZone *grave = p->getZones().value(ZoneNames::GRAVE);
    Server_CardZone *exile = p->getZones().value(ZoneNames::EXILE);
    // DISCARD-LIBRARY: the last card put on top is the top card; each goes back to the hand in turn.
    Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
    for (int n = step.data.value(QStringLiteral("libraryNames")).toStringList().size(); n > 0; --n) {
        CardToMove ret;
        ret.set_card_id(0);
        mutators::moveCard(p, ges, deck, {&ret}, hand, -1, 0, false);
    }
    for (int k = step.discardedCardIds.size() - 1; k >= 0; --k) {
        const Server_Card *waiting = exile ? exile->getCard(step.discardedCardIds.at(k)) : nullptr;
        if (waiting && waiting->getMadness() == Server_Card::MadnessPending) {
            // KW-MADNESS: withdraw the question (and every other waiting card of this discard without asking the
            // next); the card goes to the graveyard, which is then undone.
            p->withdrawMadness(step.discardedCardIds.at(k), ges);
        }
        CardToMove ret;
        ret.set_card_id(step.discardedCardIds.at(k));
        Server_CardZone *from = grave->getCard(step.discardedCardIds.at(k)) ? grave : exile; // F2-5: exiled instead
        mutators::moveCard(p, ges, from, {&ret}, hand, -1, 0, false);
    }
}

} // namespace resolvearms

namespace resolvearms
{
namespace
{

class DiscardSacrificeArmHandler : public ArmHandler
{
public:
    [[nodiscard]] QString family() const override
    {
        return QStringLiteral("DiscardSacrificeArm");
    }
    [[nodiscard]] QStringList apis() const override
    {
        return {QStringLiteral("Discard"), QStringLiteral("Sacrifice")};
    }
    [[nodiscard]] bool claims(const rules::ScriptAbility &, const ArmLink &at) const override
    {
        return !at.targeted || at.context.target.player;
    }
    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        ArmLink &at = *ctx.arm;
        ArmOutcome outcome;
        const QString reason = planDiscardSacrificeArm(at.context, link, at.api, at.defined, at.targeted, outcome);
        if (outcome == ArmOutcome::Return) {
            at.returns = true;
            return reason;
        }
        for (int i = at.stepsBeforeLink; i < int(at.context.steps.size()); ++i) {
            for (const Server_Card *each : at.context.steps.at(i).discarded) {
                at.plannedDiscarded.insert(each);
            }
        }
        out.endsChain = outcome == ArmOutcome::Break;
        return reason;
    }
};

} // namespace

std::shared_ptr<const ArmHandler> makeDiscardSacrificeArmHandler()
{
    return std::make_shared<DiscardSacrificeArmHandler>();
}

} // namespace resolvearms
