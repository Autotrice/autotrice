// Counter a spell: the plan of a Counter link, the resolve side of stepkind::Counter (the spell leaves the stack for
// its destination zone) and the check and undo of the ResolveUndoStep::CounterSpell it records. The support side is in
// libcockatrice/rules.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_move_verdict.h"
#include "../effect_support_replacement_gates.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "resolve_arms.h"
#include "resolve_internal.h"

#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/link_specs/counter_spell_link_spec.h>
#include <libcockatrice/rules/link_specs/resolve_segment_link_spec.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::findOwner;
using effectsupport::moveCards;
using effectsupport::recreateToken;
using effectsupport::restoreCardState;
using effectsupport::snapshotCard;
using namespace resolveinternal;

namespace resolvearms
{

QString planCounterSpellArm(PlanArmContext &arm,
                            const rules::ScriptAbility &link,
                            const QString &api,
                            const QString &defined,
                            bool targeted,
                            bool &skipLink)
{
    const rules::CounterSpellLinkSpec linkSpec{link};
    Server_Game *game = arm.handlerContext.game;
    const rules::CardScriptLibrary &library = arm.library;
    Server_Card *card = arm.card;
    Server_Player *caster = arm.caster;
    Server_Card *sourcePermanent = arm.sourcePermanent;
    const QList<Server_Player *> &players = arm.players;
    const EffectPlanContext &handlerContext = arm.handlerContext;
    const QList<Target> &allTargets = arm.allTargets;
    RememberedCards &remembered = arm.remembered;
    QList<Step> &steps = arm.steps;
    int &supportedEffects = arm.supportedEffects;
    // S1b: every arrow of a `TargetMax$` above 1 is countered; one that became illegal was dropped when the
    // targets were read (CR 608.2b).
    // RememberSplicedOntoCounteredSpell$ True (Minamo's Meddling): the cards spliced onto the spell, filled in
    // below. Set before any target is judged: with nothing spliced the set is a known empty one, so a later
    // `sharesNameWith Remembered` matches nothing.
    const bool rememberSpliced = linkSpec.rememberSplicedOntoCounteredSpell().trimmed() == QLatin1String("True");
    if (rememberSpliced) {
        remembered.produced = true;
    }
    // RememberTargets$ / RememberCountered$ / RememberForCounter$ / RememberCounteredSA$: the countered stack
    // objects are the chain's remembered set. Mark it produced even when nothing on the stack is countered:
    // the set is then a known empty one, so a later `Remembered$Amount` reads 0 instead of refusing (Swift
    // Silence with no other spell on the stack).
    const bool remembersCounter = linkSpec.rememberTargets().trimmed() == QLatin1String("True") ||
                                  linkSpec.rememberCountered().trimmed() == QLatin1String("True") ||
                                  linkSpec.rememberForCounter().trimmed() == QLatin1String("True") ||
                                  linkSpec.rememberCounteredSA().trimmed() == QLatin1String("True");
    if (remembersCounter) {
        remembered.produced = true;
    }
    QList<Target> counterSet = allTargets;
    if (!targeted) {
        // STACK-OBJECTS: the subject is a spell or ability on a stack, named by Defined$.
        const rules::DefinedSpec definedSpec = rules::DefinedSpec::parse(defined);
        if (defined == QLatin1String("Targeted")) {
            // The targets an earlier link chose are countered, like this link's own arrows. Only stack
            // objects: a targeted permanent is not a spell (Forge maps target spells to stack instances).
            counterSet.clear();
            for (const Target &each : allTargets) {
                Server_CardZone *eachZone = each.card ? each.card->getZone() : nullptr;
                if (eachZone && eachZone->getName() == QLatin1String(ZoneNames::STACK)) {
                    counterSet.append(each);
                }
            }
            if (counterSet.isEmpty()) {
                ++supportedEffects;
                skipLink = true;
                return {}; // no earlier target is still a spell on the stack: the counter does nothing (608.2b)
            }
        } else if (definedSpec.kind == rules::DefinedSpec::StackObject &&
                   definedSpec.stackRef == rules::DefinedSpec::StackRef::ValidStack) {
            // Every stack object the selector names, on every player's stack.
            counterSet.clear();
            std::optional<QList<Server_Card *>> rememberedForSelector;
            if (definedSpec.form.contains(QLatin1String("IsRemembered"))) {
                if (remembered.produced) {
                    rememberedForSelector = remembered.cards;
                } else if (sourcePermanent && sourcePermanent->isRememberedKnown()) {
                    // An unknown memory (a chain resolved by hand, a missed write) is not an empty one:
                    // leave the set unset so the selector is refused instead of judged against a guess.
                    rememberedForSelector = sourcePermanent->getRememberedCards();
                }
            }
            // MEMORY-REFS `shares...With ExiledWithSource`: the reference set is the cards the source
            // exiled that are still in exile, read once for the whole scan. When the record can't be
            // trusted the whole effect is refused rather than judged against a guessed set.
            rules::CardFacts::CardSetRef exiledWithRef;
            bool readsExiledWithSource = false;
            if (definedSpec.form.contains(QLatin1String("ExiledWithSource"))) {
                QSet<const Server_Card *> exiledWithSource;
                const QString reason = effecthandlers::exiledWithSourceCards(handlerContext, exiledWithSource);
                if (!reason.isEmpty()) {
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, api, reason,
                                           QStringLiteral("resolve"));
                    return reason;
                }
                bool namesKnown = true;
                bool typesKnown = true;
                exiledWithRef.names.manaValues.known = true;
                for (const Server_Card *exiledCard : exiledWithSource) {
                    const rules::CardFacts cf =
                        serverrules::factsOf(library, const_cast<Server_Card *>(exiledCard), false, false, false);
                    rules::CardFacts::NameRef one;
                    serverrules::fillNameRefFromFacts(cf, one);
                    namesKnown = namesKnown && one.known;
                    for (const QString &name : one.names) {
                        if (!exiledWithRef.names.names.contains(name)) {
                            exiledWithRef.names.names.append(name);
                        }
                    }
                    exiledWithRef.names.manaValues.known = exiledWithRef.names.manaValues.known && one.manaValues.known;
                    for (const int value : one.manaValues.values) {
                        if (!exiledWithRef.names.manaValues.values.contains(value)) {
                            exiledWithRef.names.manaValues.values.append(value);
                        }
                    }
                    typesKnown = typesKnown && cf.typesKnown;
                    exiledWithRef.types.typesMutable = exiledWithRef.types.typesMutable || cf.typesMutable;
                    exiledWithRef.types.changeling = exiledWithRef.types.changeling || cf.changeling;
                    for (const QString &t : cf.types) {
                        if (!exiledWithRef.types.types.contains(t)) {
                            exiledWithRef.types.types.append(t);
                        }
                    }
                }
                exiledWithRef.names.known = namesKnown;
                exiledWithRef.types.known = typesKnown;
                readsExiledWithSource = true;
            }
            for (Server_Player *stackOwner : players) {
                Server_CardZone *stackZone = stackOwner->getZones().value(ZoneNames::STACK);
                for (Server_Card *object : stackZone ? stackZone->getCards() : QList<Server_Card *>()) {
                    if (!serverrules::exists(object)) {
                        continue;
                    }
                    rules::CardFacts facts = serverrules::factsOf(
                        library, object, handlerContext.spellControllerAfterPlan(object, stackOwner) == caster,
                        object == card, false);
                    if (definedSpec.form.contains(QLatin1String("IsRemembered"))) {
                        facts.rememberedKnown = rememberedForSelector.has_value();
                        facts.isRemembered = rememberedForSelector && rememberedForSelector->contains(object);
                    }
                    if (readsExiledWithSource) {
                        facts.exiledRef = exiledWithRef;
                    }
                    const rules::Match m = definedSpec.selector.matches(facts);
                    if (m == rules::Match::Unknown) {
                        const QString why = QStringLiteral("can't tell whether %1 matches %2; resolve it by hand")
                                                .arg(nameOf(object), defined);
                        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, api, why,
                                               QStringLiteral("resolve"));
                        return why;
                    }
                    if (m != rules::Match::Yes) {
                        continue;
                    }
                    QString why;
                    Server_Player *objectController = nullptr;
                    // The selector already told spells and ability tokens apart, so the counter may take
                    // any of them (an ability on the stack is counterable, CR 701.6a).
                    const rules::CounterKinds counterKinds =
                        rules::CounterKinds::parse(QStringLiteral("Spell,Activated,Triggered"));
                    const Legality legality = stackTargetLegality(
                        library, caster, rules::TargetSpec::parse(QStringLiteral("Card")), QStringLiteral("Card"),
                        object, card, objectController, why, std::nullopt, &counterKinds);
                    if (legality == Legality::Unknown) {
                        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, api, why,
                                               QStringLiteral("resolve"));
                        return why;
                    }
                    if (legality == Legality::Legal) {
                        Target matched;
                        matched.card = object;
                        // An earlier link's steal has moved the spell by the time this one runs.
                        matched.controller = handlerContext.spellControllerAfterPlan(object, objectController);
                        matched.zone = QString::fromLatin1(ZoneNames::STACK);
                        counterSet.append(matched);
                    }
                }
            }
            if (counterSet.isEmpty()) {
                ++supportedEffects;
                skipLink = true;
                return {}; // nothing on the stack is counterable: the counter resolves and does nothing
            }
        } else {
            // A2: `Defined$ TriggeredSpellAbility` counters the spell the SpellCast trigger is about;
            // `TriggeredSourceSA` the source spell ability of the trigger's event. No arrow.
            Server_Card *named = defined == QLatin1String("TriggeredSourceSA") ? handlerContext.triggeredSourceSa
                                                                               : handlerContext.triggeredSpell;
            const bool stackForm =
                defined == QLatin1String("TriggeredSpellAbility") || defined == QLatin1String("TriggeredSourceSA");
            if (!stackForm || !named || !named->getZone() ||
                named->getZone()->getName() != QLatin1String(ZoneNames::STACK)) {
                if (stackForm) {
                    ++supportedEffects;
                    skipLink = true;
                    return {}; // CR 608.2b: the spell has left the stack: the counter does nothing
                }
                const QString why = QStringLiteral("the spell this counters is no longer on the stack; resolve "
                                                   "it by hand");
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, api, why,
                                       QStringLiteral("resolve"));
                return why;
            }
            QString why;
            Server_Player *namedController = nullptr;
            // TriggeredSpellAbility is always the SpellCast trigger's spell, so keep it spell-only. A
            // TriggeredSourceSA is the event's source spell ability, which may be an ability (BecomesTarget,
            // AbilityActivated): the trigger's own ValidSource$ limits it, so a counter on it may counter
            // either.
            const rules::CounterKinds counterKinds = rules::CounterKinds::parse(
                defined == QLatin1String("TriggeredSpellAbility") ? QStringLiteral("Spell")
                                                                  : QStringLiteral("Spell,Activated,Triggered"));
            const Legality namedLegality = stackTargetLegality(
                library, caster, rules::TargetSpec::parse(QStringLiteral("Card")), QStringLiteral("Card"), named, card,
                namedController, why, std::nullopt, &counterKinds);
            if (namedLegality == Legality::Unknown) {
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, api, why,
                                       QStringLiteral("resolve"));
                return why;
            }
            if (namedLegality == Legality::Illegal) {
                ++supportedEffects;
                skipLink = true;
                return {}; // a spell that can't be countered is left alone; the rest of the ability still
                // happens
            }
            Target namedTarget;
            namedTarget.card = named;
            namedTarget.controller = namedController;
            namedTarget.zone = QString::fromLatin1(ZoneNames::STACK);
            counterSet = {namedTarget};
        }
    }
    for (const Target &ctr : counterSet) {
        if (!ctr.card) {
            return QStringLiteral("this spell targets a spell, not a player");
        }
        if (rememberSpliced && !ctr.card->getSplicedCardIds().isEmpty()) {
            // The spliced cards stay in their owner's hand (CR 702.47a). Read before the shield below: the rest
            // of the effect happens even when the spell can't be countered (CR 101.2). The spell keeps only
            // ids, so the name of a card that has left the hand since is unknown: refuse rather than miss it.
            Server_CardZone *spliceHand =
                ctr.controller ? ctr.controller->getZones().value(ZoneNames::HAND, nullptr) : nullptr;
            for (const int splicedId : ctr.card->getSplicedCardIds()) {
                Server_Card *spliced = spliceHand ? spliceHand->getCard(splicedId) : nullptr;
                if (!spliced) {
                    const QString why = QStringLiteral("a card spliced onto %1 has left the hand; resolve it by hand")
                                            .arg(nameOf(ctr.card));
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, api, why,
                                           QStringLiteral("resolve"));
                    return why;
                }
                if (!remembered.cards.contains(spliced)) {
                    remembered.cards.append(spliced);
                }
            }
        }
        // A spell that can't be countered now is not countered: the counterspell still resolves and does
        // nothing to it. Every shield condition is judged here, as the counter resolves (CR 101.2).
        const rules::Match shield = effectsupport::counterShieldMatch(game, library, players, ctr.card, card);
        if (shield == rules::Match::Yes) {
            ++supportedEffects;
            continue;
        }
        if (shield == rules::Match::Unknown) {
            const QString why =
                QStringLiteral("can't tell whether %1 can be countered; resolve it by hand").arg(nameOf(ctr.card));
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, api, why,
                                   QStringLiteral("resolve"));
            return why;
        }
        if (const effectsupport::EventGateResult gate =
                effectsupport::eventGate(game, library, players, rules::ReplacementSpec::CounterEvent, ctr.card, {}, {},
                                         false, false, nameOf(card), api, QStringLiteral("resolve"), card);
            !gate.allowed()) {
            return gate.reason;
        }
        QString destination =
            linkSpec.hasDestination() ? linkSpec.destination().trimmed() : QStringLiteral("Graveyard");
        int destinationX = linkSpec.libraryPosition().trimmed() == QLatin1String("-1") ? -1 : 0;
        // TopOfLibrary / BottomOfLibrary name the library's top and bottom without a LibraryPosition$.
        if (destination == QLatin1String("TopOfLibrary")) {
            destination = QStringLiteral("Library");
            destinationX = 0;
        } else if (destination == QLatin1String("BottomOfLibrary")) {
            destination = QStringLiteral("Library");
            destinationX = -1;
        }
        Step step{stepkind::Counter, {}, 0};
        if (linkSpec.rememberCounteredCMC().trimmed() == QLatin1String("True")) {
            // The countered spell's mana value, read while it is still on the stack, for
            // `Count$RememberedNumber`. An ability on the stack has none, so the number stays unrecorded and a
            // later read refuses.
            remembered.amount.reset();
            if (!ctr.card->isOfferedTrigger()) {
                const rules::CardFacts countered = serverrules::factsOf(library, ctr.card, ctr.controller == caster);
                if (countered.cmcKnown) {
                    remembered.amount = countered.cmc;
                }
            }
        }
        if (ctr.card->isOfferedTrigger()) {
            // CR 701.6a: a countered ability just ceases to exist. Its token leaves the stack and is destroyed;
            // it never reaches a graveyard, so Destination$ and the graveyard replacers don't apply, and undo
            // brings the token back from its snapshot.
            step.destination = QString::fromLatin1(ZoneNames::GRAVE);
            step.card = ctr.card;
            step.controller = ctr.controller;
            steps.append(step);
            ++supportedEffects;
        } else {
            step.destination = zoneFor(destination);
            if (step.destination.isEmpty()) {
                return QStringLiteral("Counter to %1 is not resolved by the server yet").arg(destination);
            }
            step.x = destinationX;
            // CAST-OTHERS: a spell cast from another player's zone goes to its owner's zone.
            Server_Player *owner = nullptr;
            // ctr.controller is the taker of an earlier steal in this plan; the card still sits on, and is owned
            // through, the stack it is on now (CR 108.3, 400.3).
            Server_CardZone *sitsIn = ctr.card->getZone();
            auto *stackHolder = sitsIn ? qobject_cast<Server_Player *>(sitsIn->getPlayer()) : nullptr;
            Server_Player *holderNow = stackHolder ? stackHolder : ctr.controller;
            const QString reason = findOwner(game, ctr.card, holderNow, owner);
            if (!reason.isEmpty()) {
                return reason;
            }
            // A graveyard redirect (Rest in Peace) sends a countered spell to its owner's exile instead; a
            // replacer the server can't apply, or a redirect into the library (undo can't find the new id), is
            // manual.
            effectsupport::AutomatedMoveOptions moveOptions;
            moveOptions.cause = effectsupport::DiscardCause::Countered;
            const effectsupport::AutomatedMoveResult counterMove =
                effectsupport::automatedMove(library, players, ctr.card, ctr.controller, owner, QStringLiteral("Stack"),
                                             forgeZone(step.destination), moveOptions);
            const effectsupport::MoveVerdict &counterVerdict = counterMove.verdict;
            if (const Server_Card *replacer = counterVerdict.blocker ? counterVerdict.blocker
                                              : counterVerdict.zone == QLatin1String(ZoneNames::DECK)
                                                  ? counterVerdict.redirector
                                                  : nullptr) {
                return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
            }
            if (counterVerdict.redirector) {
                step.destination = counterVerdict.zone;
                step.x = counterVerdict.libraryPosition;
                step.redirector = counterVerdict.redirector;
            }
            step.card = ctr.card;
            step.controller = ctr.controller;
            steps.append(step);
            ++supportedEffects;
        }
        // RememberTargets$ True: the countered spell is the chain's remembered card (a later DelayedTrigger
        // reads its controller or the card itself as `Remembered`).
        // RememberCountered$ / RememberForCounter$ / RememberCounteredSA$ True keep the same stack object
        // for the later links (`Defined$ Remembered`, `Count$RememberedSize`).
        if (remembersCounter && !remembered.cards.contains(ctr.card)) {
            remembered.cards.append(ctr.card);
            remembered.produced = true;
        }
    }
    return {};
}

void executeCounterStep(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        const Step &step,
                        Server_Player *caster,
                        GameEventStorage &ges,
                        QList<ResolveUndoStep> &undoSteps,
                        QList<Event_GameLogNotice> &notices,
                        const RedirectNoticeFn &makeRedirectNotice)
{
    Server_Player *holder = step.controller;
    Server_CardZone *holderStack = holder->getZones().value(ZoneNames::STACK);
    Server_Card *countered = step.card;
    Server_Player *owner = holder;
    if (!findOwner(game, countered, holder, owner).isEmpty()) {
        return;
    }
    Server_CardZone *destZone = owner->getZones().value(step.destination);
    if (!holderStack || !destZone) {
        return;
    }
    // Mode$ Countered: the spell or ability is countered. Noted while it is still on the stack, so its
    // facts and caster are the ones the trigger judges; the countering player is the resolving caster.
    if (game->getAutomateCardEffects()) {
        TriggerEvent counteredEvent;
        counteredEvent.kind = rules::TriggerSpec::Event::Countered;
        counteredEvent.subject = countered;
        counteredEvent.subjectZoneChanges = countered->getZoneChanges();
        serverrules::applyPublicIdentity(counteredEvent, countered);
        counteredEvent.controllerId = step.controller->getPlayerId();
        counteredEvent.sourceControllerId = caster->getPlayerId();
        counteredEvent.turnPlayerId = game->turn().getActivePlayer();
        counteredEvent.spell = serverrules::spellFactsOf(library, countered, true);
        counteredEvent.facts = counteredEvent.spell.card;
        game->noteTriggerEvent(counteredEvent);
    }
    ResolveUndoStep undoStep;
    undoStep.kind = ResolveUndoStep::CounterSpell;
    undoStep.playerId = holder->getPlayerId();
    undoStep.countered = snapshotCard(countered, holder->getPlayerId(), owner->getPlayerId(), step.destination, step.x);
    undoStep.counteredStackIndex = qMax(0, int(holderStack->getCards().indexOf(countered)));
    undoStep.counteredGlobalIndex = game->stack().globalStackIndexOf(holder->getPlayerId(), countered->getId());
    // The move deletes the arrows at the countered spell's targets; undo draws them again.
    snapshotArrowsOf(game, countered, undoStep.counteredArrows);
    Event_GameLogNotice notice = effecthandlers::makeNotice(Event_GameLogNotice::SPELL_COUNTERED, nameOf(countered), {},
                                                            std::nullopt, countered->getId());
    notice.set_zone_name(step.destination.toStdString());
    if (countered->isOfferedAbility()) {
        // A countered ability stays used for ActivationLimit$ (the snapshot above keeps the flag for undo).
        countered->setActivationCounted(false);
    }
    {
        const Server_AbstractPlayer::CrossOwnerMoves cross(holder);
        moveCards(ges, holder, holderStack, {countered}, destZone, step.x);
    }
    // A token or a card put into the library gets a new id; a card in a visible zone keeps its own.
    if (!undoStep.countered.wasToken && step.destination != QLatin1String(ZoneNames::DECK)) {
        undoStep.countered.movedCardId = countered->getId();
    }
    notices.append(notice);
    if (step.redirector) {
        notices.append(makeRedirectNotice(step.redirector, step.destination, {undoStep.countered}));
    }
    undoSteps.append(undoStep);
}

QString checkCounterSpellUndo(Server_Game *game, const QList<ResolveUndoStep> &recordSteps, int stepIndex)
{
    const ResolveUndoStep &step = recordSteps.at(stepIndex);
    const ResolveSnapshotCard &snap = step.countered;
    Server_Player *holder = findLivePlayer(game, snap.playerId);
    if (!holder) {
        return QStringLiteral("the player whose spell was countered is no longer in the game");
    }
    Server_Player *owner = findLivePlayer(game, snap.ownerId);
    Server_CardZone *destZone = owner ? owner->getZones().value(snap.destinationZone) : nullptr;
    if (!destZone || !holder->getZones().value(ZoneNames::STACK)) {
        return QStringLiteral("%1's zones are unavailable").arg(holder->getPlayerName());
    }
    if (!snap.wasToken) {
        if (snap.destinationZone == QLatin1String(ZoneNames::DECK)) {
            const QList<Server_Card *> &deckCards = destZone->getCards();
            const int idx = effectsupport::libraryIndexOf(snap.destinationX, int(deckCards.size()));
            const Server_Card *moved = deckCards.value(idx, nullptr);
            // #2790: a shuffle after the move is undone first and puts the card back where the move left
            // it, so look for the card that was there when the shuffle started, wherever it is now.
            for (int later = stepIndex + 1; later < int(recordSteps.size()); ++later) {
                const ResolveUndoStep &laterStep = recordSteps.at(later);
                const QVariantList order = laterStep.data.value(QStringLiteral("order")).toList();
                if (laterStep.kind != ResolveUndoStep::Handler || laterStep.handler != QLatin1String("Shuffle") ||
                    laterStep.playerId != snap.ownerId || order.isEmpty()) {
                    continue;
                }
                const int movedId =
                    order.value(effectsupport::libraryIndexOf(snap.destinationX, int(order.size()))).toInt();
                const auto at = std::find_if(deckCards.cbegin(), deckCards.cend(),
                                             [&](const Server_Card *c) { return c->getId() == movedId; });
                moved = at == deckCards.cend() ? nullptr : *at;
                break;
            }
            if (!moved || moved->getName() != snap.name) {
                return QStringLiteral("%1 is no longer at its expected position in %2's library")
                    .arg(snap.name, holder->getPlayerName());
            }
        } else if (!destZone->getCard(snap.movedCardId)) {
            return QStringLiteral("%1 is no longer in %2's %3")
                .arg(snap.name, holder->getPlayerName(), snap.destinationZone);
        }
    }
    return {};
}

Server_Card *undoCounterSpellStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges)
{
    const ResolveSnapshotCard &snap = step.countered;
    Server_Player *holder = findLivePlayer(game, snap.playerId);
    Server_CardZone *destZone = findLivePlayer(game, snap.ownerId)->getZones().value(snap.destinationZone);
    Server_CardZone *holderStack = holder->getZones().value(ZoneNames::STACK);
    Server_Card *restored = nullptr;
    if (snap.wasToken) {
        restored = recreateToken(holder, ZoneNames::STACK, snap, ges);
    } else {
        QSet<int> beforeIds;
        for (const Server_Card *c : holderStack->getCards()) {
            beforeIds.insert(c->getId());
        }
        CardToMove ret;
        if (snap.destinationZone == QLatin1String(ZoneNames::DECK)) {
            ret.set_card_id(effectsupport::libraryIndexOf(snap.destinationX, int(destZone->getCards().size())));
        } else {
            ret.set_card_id(snap.movedCardId);
        }
        ret.set_face_down(snap.faceDown);
        const Server_AbstractPlayer::CrossOwnerMoves cross(holder);
        mutators::moveCard(holder, ges, destZone, {&ret}, holderStack,
                           qMin(step.counteredStackIndex, int(holderStack->getCards().size())), 0, false);
        for (Server_Card *c : holderStack->getCards()) {
            if (!beforeIds.contains(c->getId())) {
                restored = c;
                break;
            }
        }
        if (restored) {
            effectsupport::restoreMovedCardId(game, restored, holderStack, snap.cardId);
        }
    }
    if (restored) {
        restoreCardState(holder, ZoneNames::STACK, restored, snap, ges);
        game->stack().setStackSlot(holder->getPlayerId(), restored->getId(), step.counteredGlobalIndex);
    }
    return restored;
}

} // namespace resolvearms

namespace resolvearms
{
namespace
{

class CounterSpellArmHandler : public ArmHandler
{
public:
    [[nodiscard]] QString family() const override
    {
        return QStringLiteral("CounterSpellArm");
    }
    [[nodiscard]] QStringList apis() const override
    {
        return {QStringLiteral("Counter")};
    }
    [[nodiscard]] bool claims(const rules::ScriptAbility &link, const ArmLink &at) const override
    {
        return at.targeted || rules::ResolveSegmentLinkSpec(link).hasDefined();
    }
    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &) const override
    {
        ArmLink &at = *ctx.arm;
        const QString reason = planCounterSpellArm(at.context, link, at.api, at.defined, at.targeted, at.skipLink);
        at.returns = !reason.isEmpty();
        return reason;
    }
};

} // namespace

std::shared_ptr<const ArmHandler> makeCounterSpellArmHandler()
{
    return std::make_shared<CounterSpellArmHandler>();
}

} // namespace resolvearms
