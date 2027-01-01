// Explore (CR 701.44): the resolve side. The support side is libcockatrice/rules/effects/explore.cpp.
//
// The exploring creature's controller reveals the top card of their library. A land goes to their hand. Anything else
// puts a +1/+1 counter on the creature, then the controller chooses (one PICK_MODE prompt) to leave the card on top or
// put it into their graveyard. With no card to reveal the creature still gets the counter (701.44a). A creature that
// has left the battlefield by then still explores: the card is revealed and a land goes to the hand, with no counter.
// Planning reads the library and asks the question; execute() re-checks that the same card is still on top and skips
// with a notice when it isn't. Generic over every card: it never reads a card name.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_counter_mill.h"
#include "../effect_support_replacement_gates.h"
#include "../effect_support_utils.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"
#include "../server_trigger_offers.h"
#include "server_response_containers.h"

#include <QHash>
#include <QVariant>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/link_specs/explore_link_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Explore");
const QString kPlusCounter = QStringLiteral("P1P1");

class ExploreEffect : public PlannedEffect
{
public:
    enum Destination
    {
        None,  ///< no card was revealed
        Hand,  ///< a land
        Top,   ///< a nonland card left on top
        Grave, ///< a nonland card put into the graveyard
    };

    ExploreEffect(Server_Player *_controller,
                  Server_Card *_subject,
                  int _topCardId,
                  Destination _destination,
                  int _counters,
                  const rules::CardScriptLibrary *_library)
        : controller(_controller), subject(_subject), topCardId(_topCardId), destination(_destination),
          counters(_counters), library(_library)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *deck = controller->getZones().value(ZoneNames::DECK);
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
        Server_CardZone *grave = controller->getZones().value(ZoneNames::GRAVE);
        // CR 701.44: the revealed card is public, so unlike a private library look (Scry/Dig), card_id/card_name
        // name the actual card revealed (not the exploring creature) once we know it; every recipient gets the
        // same notice (enqueueGameEvent's default sends to both the private player and everyone else).
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::LIBRARY_LOOKED);
        notice.set_card_name(kFamily.toStdString());
        notice.set_card_id(-1);
        notice.set_zone_name(ZoneNames::DECK);
        if (!deck || !hand || !grave) {
            return;
        }
        Server_Card *top = deck->getCards().isEmpty() ? nullptr : deck->getCards().first();
        // P5d: the revealed card's facts for Mode$ Explores (ValidExplored$), taken before it leaves the library.
        rules::CardFacts exploredFacts;
        bool exploredKnown = false;
        if (top && topCardId >= 0 && top->getId() == topCardId) {
            exploredKnown = true;
            if (library) {
                exploredFacts = serverrules::factsOf(*library, top, true, false);
            }
        }
        if ((topCardId < 0) != (top == nullptr) || (top && top->getId() != topCardId)) {
            rules::reportGap(QStringLiteral("manual:library-changed"), QStringLiteral("Explore")); // GAP-LOG-2
            notice.set_value(0);
            notice.set_reason(
                QStringLiteral("explore was skipped because the top of %1's library changed; do it by hand")
                    .arg(controller->getPlayerName())
                    .toStdString());
            ges.enqueueGameEvent(notice, controller->getPlayerId());
            return;
        }
        if (top) {
            notice.set_card_id(top->getId());
            notice.set_card_name(nameOf(top).toStdString());
            // CR 701.44a: the revealed card is public, so send the actual reveal too (the notice alone is not
            // enough for a client to show the card). card_id 0 addresses the top of the library by position, the
            // same shape a "reveal the top card" uses elsewhere; the default recipients reach everyone.
            Event_RevealCards reveal;
            reveal.set_zone_name(ZoneNames::DECK);
            reveal.set_number_of_cards(1);
            reveal.add_card_id(0);
            top->getInfo(reveal.add_cards());
            ges.enqueueGameEvent(reveal, controller->getPlayerId());
        }
        QString what = QStringLiteral("explore");
        int movedCardId = -1;
        QString movedTo;
        if (top) {
            what += QStringLiteral(": revealed %1").arg(top->getName());
        } else {
            what += QStringLiteral(": no card to reveal");
        }
        if (destination == Hand && top) {
            CardToMove move;
            move.set_card_id(0);
            if (mutators::moveCard(controller, ges, deck, {&move}, hand, 0, 0) == Response::RespOk) {
                movedCardId = topCardId;
                movedTo = QStringLiteral("hand");
                what += QStringLiteral(", a land: to the hand");
            }
        }
        const bool onTable = subject && table && table->getCard(subject->getId()) == subject;
        if (destination != Hand && counters > 0 && onTable) {
            const int counterId = subject->counterIdForType(kPlusCounter);
            const int before = subject->getCounter(counterId);
            Command_SetCardCounter cmd;
            cmd.set_zone(ZoneNames::TABLE);
            cmd.set_card_id(subject->getId());
            cmd.set_counter_type(kPlusCounter.toStdString());
            cmd.set_counter_value(before + counters);
            ResponseContainer rc(0);
            controller->cmdSetCardCounter(cmd, rc, ges);
            const int delta = subject->getCounter(counterId) - before;
            if (delta != 0) {
                ResolveUndoStep counterStep;
                counterStep.kind = ResolveUndoStep::CardCounter;
                counterStep.playerId = controller->getPlayerId();
                counterStep.cardId = subject->getId();
                counterStep.counterId = counterId;
                counterStep.counterType = Server_Card::normalizeCounterType(kPlusCounter);
                counterStep.delta = delta;
                undoSteps.append(counterStep);
                what += QStringLiteral(", +1/+1 counter");
            }
        }
        if (destination == Grave && top) {
            CardToMove move;
            move.set_card_id(0);
            if (mutators::moveCard(controller, ges, deck, {&move}, grave, 0, 0) == Response::RespOk) {
                movedCardId = topCardId;
                movedTo = QStringLiteral("graveyard");
                what += QStringLiteral(", put into the graveyard");
            }
        } else if (destination == Top && top) {
            what += QStringLiteral(", left on top");
        }
        if (movedCardId >= 0) {
            ResolveUndoStep step = effecthandlers::handlerStep(kFamily, controller->getPlayerId(), -1);
            step.data.insert(QStringLiteral("card"), movedCardId);
            step.data.insert(QStringLiteral("to"), movedTo);
            undoSteps.append(step);
        }
        notice.set_value(top ? 1 : 0);
        notice.set_reason(what.toStdString());
        ges.enqueueGameEvent(notice, controller->getPlayerId());
        // P5d: Mode$ Explores triggers see the exploring creature (the subject) and the revealed card
        // (ValidExplored$), noted once the explore is done.
        if (subject) {
            TriggerEvent event;
            event.kind = rules::TriggerSpec::Event::Explores;
            event.subject = subject;
            event.subjectZoneChanges = subject->getZoneChanges();
            serverrules::applyPublicIdentity(event, subject);
            event.controllerId = controller->getPlayerId();
            event.exploredCard = top;
            event.exploredFacts = exploredFacts;
            event.exploredKnown = exploredKnown;
            controller->getGame()->noteTriggerEvent(event);
        }
    }

private:
    Server_Player *controller;
    Server_Card *subject; ///< null when no creature is left to get the counter
    int topCardId;
    Destination destination;
    int counters;
    const rules::CardScriptLibrary *library; ///< to read the revealed card's facts
};

class ExploreHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Explore")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (!ctx.library) {
            return QStringLiteral("Explore needs the card scripts; resolve it by hand");
        }
        const QString defined =
            rules::ExploreLinkSpec(link).hasDefined() ? rules::ExploreLinkSpec(link).defined() : QStringLiteral("Self");
        QList<EffectTarget> named;
        if (rules::ExploreLinkSpec(link).hasValidTgts()) {
            // W23: "target creature you control explores". A target that has gone leaves nothing to explore.
            if (!ctx.targeted) {
                return {};
            }
            if (ctx.targets.isEmpty()) {
                if (!ctx.targetCard || ctx.targetZone != ZoneNames::TABLE) {
                    return QStringLiteral("Explore needs a creature as its target");
                }
                EffectTarget one;
                one.card = ctx.targetCard;
                one.controller = ctx.targetController;
                named.append(one);
            } else {
                for (const EffectTarget &each : ctx.targets) {
                    if (!each.card) {
                        return QStringLiteral("Explore needs a creature as its target");
                    }
                    named.append(each);
                }
            }
        } else if (ctx.targeted) {
            return QStringLiteral("%1 with a target is not resolved by the server yet").arg(link.api);
        } else if (const QString reason =
                       definedresolver::resolveCards(rules::DefinedSpec::parse(defined), ctx, ZoneNames::TABLE, named);
                   !reason.isEmpty()) {
            return reason;
        }
        if (named.isEmpty()) {
            return QStringLiteral("no creature is left to explore; resolve it by hand");
        }
        // Num$ N: every explorer explores N times in a row (CR 701.44: "explores twice" is two separate explores).
        int times = 1;
        if (rules::ExploreLinkSpec(link).hasNum() &&
            (!effectsupport::amountOf(link, QStringLiteral("Num"), ctx, &times) || times < 0 || times > 50)) {
            return QStringLiteral("Explore needs a number of times it can read; resolve it by hand");
        }
        // "If a creature you control would explore, instead it explores, then it explores again" (Topography
        // Tracker): each explorer's count is multiplied by its controller's lines.
        QList<int> perEntry;
        bool repeated = false;
        for (const EffectTarget &entry : named) {
            const Server_Card *unknown = nullptr;
            const int repeat = ctx.library && entry.controller
                                   ? effectsupport::replacedEventTimes(*ctx.library, ctx.players, entry.controller,
                                                                       rules::ReplacementSpec::ExploreEvent, &unknown)
                                   : 1;
            if (unknown) {
                const QString reason =
                    QStringLiteral("%1 changes how a creature explores; resolve it by hand").arg(nameOf(unknown));
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            perEntry.append(times * repeat);
            repeated = repeated || repeat != 1;
        }
        if (times != 1 || repeated) {
            const QList<EffectTarget> once = named;
            named.clear();
            for (int e = 0; e < once.size(); ++e) {
                const EffectTarget &entry = once.at(e);
                for (int i = 0; i < perEntry.at(e); ++i) {
                    named.append(entry);
                }
            }
            if (named.isEmpty()) {
                return {};
            }
        }
        // Each creature explores in turn. A land leaves the library and so does a card put into the graveyard; a card
        // left on top is revealed again by the next explorer. `used[controller]` is how many cards of that library the
        // earlier explorers have already taken, so the planner reads the library as it will be when each one resolves.
        QHash<Server_Player *, int> used;
        QList<EffectTarget> live;
        if (const QString reason = effectsupport::liveSubjects(ctx, named, effectsupport::LeavingPolicy::Refuse,
                                                               QStringLiteral("explore"), live);
            !reason.isEmpty()) {
            return reason;
        }
        for (const EffectTarget &entry : live) {
            Server_Card *subject = entry.card;
            Server_Player *controller = entry.controller;
            if (!subject || !controller) {
                return QStringLiteral("the exploring creature is not on the battlefield; resolve it by hand");
            }
            Server_CardZone *deck = controller->getZones().value(ZoneNames::DECK);
            if (!deck) {
                return QStringLiteral("%1's library is unavailable").arg(controller->getPlayerName());
            }
            // The card: a land goes to the hand; anything else is a counter and a choice.
            const int skipped = used.value(controller, 0);
            Server_Card *top = deck->getCards().size() > skipped ? deck->getCards().at(skipped) : nullptr;
            bool isLand = false;
            if (top) {
                const rules::CardFacts facts = serverrules::factsOf(*ctx.library, top, true, false);
                if (!facts.typesKnown) {
                    return QStringLiteral("can't tell whether the top card of %1's library is a land; explore by hand")
                        .arg(controller->getPlayerName());
                }
                isLand = facts.types.contains(QStringLiteral("Land"));
            }
            int counters = 0;
            if (!isLand) {
                if (const Server_Card *replacer =
                        effectsupport::counterBlocker(*ctx.library, ctx.players,
                                                      effectsupport::CounterPlacement::onCard(
                                                          subject, controller, kPlusCounter, controller, ctx.spell))) {
                    return QStringLiteral("%1 changes how this happens; resolve it by hand").arg(nameOf(replacer));
                }
                counters = effectsupport::replacedCounterCount(*ctx.library, ctx.players, subject, controller,
                                                               kPlusCounter, 1, controller);
            }
            ExploreEffect::Destination destination = ExploreEffect::None;
            if (isLand) {
                destination = ExploreEffect::Hand;
            } else if (top) {
                PromptSpec prompt;
                prompt.kind = PromptSpec::PickMode;
                prompt.responderId = controller->getPlayerId();
                prompt.min = 1;
                prompt.max = 1;
                prompt.text = QStringLiteral("%1 explores and reveals %2").arg(nameOf(subject), top->getName());
                PromptOption keep;
                keep.key = QStringLiteral("top");
                keep.label = QStringLiteral("Leave %1 on top of the library").arg(top->getName());
                PromptOption grave;
                grave.key = QStringLiteral("grave");
                grave.label = QStringLiteral("Put %1 into the graveyard").arg(top->getName());
                prompt.options = {keep, grave};
                QStringList keys;
                if (!ctx.ask(prompt, keys)) {
                    return {}; // the resolver reports the question
                }
                destination = keys.value(0) == QLatin1String("grave") ? ExploreEffect::Grave : ExploreEffect::Top;
            }
            if (top && destination != ExploreEffect::Top) {
                // The revealed card moves out of the library: a replacement that changes that move stays manual.
                const QString to =
                    destination == ExploreEffect::Hand ? QString(ZoneNames::HAND) : QString(ZoneNames::GRAVE);
                if (const Server_Card *replacer =
                        effectsupport::blockingReplacer(*ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent,
                                                        top, QStringLiteral("Library"), effectsupport::forgeZone(to))) {
                    return QStringLiteral("%1 changes where the revealed card goes; resolve it by hand")
                        .arg(nameOf(replacer));
                }
                // Gone from the library: the next explorer of this library reads the card after it. A kept card is
                // revealed again, so it does not move the index.
                // (The card stays at index `skipped` in the real library until the effects run, hence the offset.)
                used[controller] = skipped + 1;
            }
            out.effects.append(std::make_shared<ExploreEffect>(controller, subject, top ? top->getId() : -1,
                                                               destination, counters, ctx.library));
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *zone =
            p ? p->getZones().value(step.data.value(QStringLiteral("to")).toString() == QLatin1String("hand")
                                        ? ZoneNames::HAND
                                        : ZoneNames::GRAVE)
              : nullptr;
        if (!zone || !zone->getCard(step.data.value(QStringLiteral("card")).toInt())) {
            return QStringLiteral("the explored card has left the %1")
                .arg(step.data.value(QStringLiteral("to")).toString());
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *from = p->getZones().value(
            step.data.value(QStringLiteral("to")).toString() == QLatin1String("hand") ? ZoneNames::HAND
                                                                                      : ZoneNames::GRAVE);
        Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
        CardToMove move;
        move.set_card_id(step.data.value(QStringLiteral("card")).toInt());
        mutators::moveCard(p, ges, from, {&move}, deck, 0, 0, false);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeExploreHandler()
{
    return std::make_shared<ExploreHandler>();
}
