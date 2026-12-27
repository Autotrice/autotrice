// Counter a spell: the resolve side of Step::Counter (the spell leaves the stack for its destination zone) and the
// check and undo of the ResolveUndoStep::CounterSpell it records. The support side is in libcockatrice/rules.

#include "../defined_resolver.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "resolve_arms.h"

#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::findOwner;
using effectsupport::moveCards;
using effectsupport::recreateToken;
using effectsupport::restoreCardState;
using effectsupport::snapshotCard;

namespace resolvearms
{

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
        counteredEvent.name = nameOf(countered);
        counteredEvent.activeFace = countered->getActiveFace();
        counteredEvent.providerId = countered->getProviderId();
        counteredEvent.faceDown = countered->getFaceDown();
        counteredEvent.controllerId = step.controller->getPlayerId();
        counteredEvent.sourceControllerId = caster->getPlayerId();
        counteredEvent.turnPlayerId = game->getActivePlayer();
        counteredEvent.spell = serverrules::spellFactsOf(library, countered, true);
        counteredEvent.facts = counteredEvent.spell.card;
        game->noteTriggerEvent(counteredEvent);
    }
    ResolveUndoStep undoStep;
    undoStep.kind = ResolveUndoStep::CounterSpell;
    undoStep.playerId = holder->getPlayerId();
    undoStep.countered = snapshotCard(countered, holder->getPlayerId(), owner->getPlayerId(), step.destination, step.x);
    undoStep.counteredStackIndex = qMax(0, int(holderStack->getCards().indexOf(countered)));
    undoStep.counteredGlobalIndex = game->globalStackIndexOf(holder->getPlayerId(), countered->getId());
    // The move deletes the arrows at the countered spell's targets; undo draws them again.
    snapshotArrowsOf(game, countered, undoStep.counteredArrows);
    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::SPELL_COUNTERED);
    notice.set_card_id(countered->getId());
    notice.set_card_name(nameOf(countered).toStdString());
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
    }
    if (restored) {
        restoreCardState(holder, ZoneNames::STACK, restored, snap, ges);
        game->setStackSlot(holder->getPlayerId(), restored->getId(), step.counteredGlobalIndex);
    }
    return restored;
}

} // namespace resolvearms
