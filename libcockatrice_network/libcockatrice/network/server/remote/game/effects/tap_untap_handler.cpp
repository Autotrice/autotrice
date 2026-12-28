// Tap and Untap: the resolve side. The support side is libcockatrice/rules/effects/tap_untap.cpp.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_abilities.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "link_condition_gate.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::untapEffectBlocked;

namespace
{

const QString kFamily = QStringLiteral("TapUntap");

} // namespace

namespace effectsupport
{

/// True when a battlefield `Event$ Untap | Layer$ CantHappen` line without `ValidStepTurnToController$` holds @p card
/// tapped: it can't become untapped from an untap effect (the untap step is handled by untapRestrictedCards).
bool untapEffectBlocked(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        const Server_Card *card,
                        const Server_Player *cardController)
{
    if (!game || !game->getAutomateCardEffects()) {
        return false;
    }
    // CR 122.1d: a permanent with a stun counter removes one instead of untapping. The effect leaves it tapped and the
    // counter alone, so the untap stays a manual step for the player.
    if (card && card->getCounter(Server_Card::canonicalCounterId(QStringLiteral("stun"))) > 0) {
        return true;
    }
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *holderPlayer = qobject_cast<Server_Player *>(each);
        Server_CardZone *table =
            (holderPlayer && !holderPlayer->getConceded()) ? holderPlayer->getZones().value(ZoneNames::TABLE) : nullptr;
        for (const Server_Card *holder : table ? table->getCards() : QList<Server_Card *>()) {
            if (!serverrules::exists(holder)) {
                continue; // PHASING: a phased-out holder's lines do nothing
            }
            const rules::CardFace *face =
                (holder->getFaceDown() || holder->isOfferedTrigger()) ? nullptr : serverrules::faceOf(library, holder);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
                if (spec.kind != rules::ReplacementSpec::UntapPrevention || spec.untapBlock.stepOnly) {
                    continue;
                }
                if (spec.untapBlock.hasPresent) {
                    int present = 0;
                    for (Server_AbstractPlayer *other : game->getPlayers()) {
                        auto *player = qobject_cast<Server_Player *>(other);
                        Server_CardZone *zone =
                            (player && !player->getConceded()) ? player->getZones().value(ZoneNames::TABLE) : nullptr;
                        for (const Server_Card *c : zone ? zone->getCards() : QList<Server_Card *>()) {
                            if (c->getFaceDown() || c->isOfferedTrigger() || !serverrules::exists(c)) {
                                continue;
                            }
                            const rules::CardFacts facts = serverrules::factsOf(
                                library, c, player == holderPlayer, c == holder, holder->getParentCard() == c, holder);
                            present += spec.untapBlock.present.matches(facts) == rules::Match::Yes ? 1 : 0;
                        }
                    }
                    if (!valueInBound(spec.untapBlock.presentOp, present, spec.untapBlock.presentN)) {
                        continue;
                    }
                }
                const rules::CardFacts facts =
                    serverrules::factsOf(library, card, holderPlayer == cardController, card == holder,
                                         holder->getParentCard() == card, holder);
                if (spec.untapBlock.validCard.matches(facts) == rules::Match::Yes) {
                    return true;
                }
            }
        }
    }
    // An Effect's `Event$ Untap | ValidCard$ <selector>.IsRemembered | Layer$ CantHappen` line with no step holds the
    // cards it remembers against untap effects too (Spider-Woman, Secret Agent).
    if (card) {
        for (const serverrules::EffectReplacementSource &effect :
             serverrules::effectReplacementSources(game, library)) {
            for (const rules::ScriptAbility &line : effect.lines) {
                rules::ReplacementSpec::UntapBlock block;
                if (line.api != QLatin1String("Untap") || !rules::ReplacementSpec::parseEffectUntapBlock(line, block) ||
                    block.stepOnly || !block.rememberedCards || !effect.remembered.contains(card)) {
                    continue;
                }
                if (block.condition.conditional &&
                    (!effect.face || !effect.controller ||
                     serverrules::gateConditionHolds(game, library, block.condition, *effect.face, effect.controller,
                                                     effect.card) != rules::Match::Yes)) {
                    continue;
                }
                rules::CardFacts facts =
                    serverrules::factsOf(library, card, effect.controller == cardController, false, false);
                facts.rememberedKnown = true;
                facts.isRemembered = true;
                if (block.validCard.matches(facts) == rules::Match::Yes) {
                    return true;
                }
            }
        }
    }
    return false;
}

/// True when a battlefield `Event$ TurnFaceUp | Layer$ CantHappen` line keeps @p card from being turned face up: the
/// scan walks every table permanent that carries such a line and matches its selector against @p card, as the untap
/// block does for untaps.
bool turnFaceUpBlocked(Server_Game *game,
                       const rules::CardScriptLibrary &library,
                       const Server_Card *card,
                       const Server_AbstractPlayer *cardController)
{
    if (!game || !game->getAutomateCardEffects() || !card) {
        return false;
    }
    serverrules::BoardEvalScope evalScope(game, library);
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *holderPlayer = qobject_cast<Server_Player *>(each);
        Server_CardZone *table =
            (holderPlayer && !holderPlayer->getConceded()) ? holderPlayer->getZones().value(ZoneNames::TABLE) : nullptr;
        for (const Server_Card *holder : table ? table->getCards() : QList<Server_Card *>()) {
            if (holder->getFaceDown() || holder->isOfferedTrigger() || !serverrules::exists(holder)) {
                continue;
            }
            const rules::CardFace *printed = serverrules::printedFaceOf(library, holder);
            if (!printed || printed->replacements.isEmpty()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, holder);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
                if (spec.kind != rules::ReplacementSpec::TurnFaceUpPrevention) {
                    continue;
                }
                if (spec.turnFaceUpBlock.condition.conditional &&
                    serverrules::gateConditionHolds(game, library, spec.turnFaceUpBlock.condition, *face, holderPlayer,
                                                    holder) != rules::Match::Yes) {
                    continue;
                }
                const rules::CardFacts facts =
                    serverrules::factsOf(library, card, holderPlayer == cardController, card == holder,
                                         holder->getParentCard() == card, holder);
                if (spec.turnFaceUpBlock.validCard.matches(facts) == rules::Match::Yes) {
                    return true;
                }
            }
        }
    }
    return false;
}

} // namespace effectsupport

namespace
{

/// Taps or untaps one permanent. Undo records its state before, and is refused once it has changed again.
class TapEffect : public PlannedEffect
{
public:
    TapEffect(Server_Card *_card,
              Server_Player *_controller,
              bool _tap,
              const rules::CardScriptLibrary *_library = nullptr)
        : card(_card), controller(_controller), tap(_tap), library(_library)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (card->getTapped() == tap) {
            return; // already as asked: nothing to change or undo
        }
        if (!tap && library && untapEffectBlocked(controller->getGame(), *library, card, controller)) {
            return; // tapped earlier in this resolve: "can't become untapped" still holds
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = controller->getPlayerId();
        undoStep.cardId = card->getId();
        undoStep.tappedBefore = card->getTapped();
        controller->setCardAttrHelper(ges, undoStep.playerId, ZoneNames::TABLE, undoStep.cardId, AttrTapped,
                                      tap ? QStringLiteral("1") : QStringLiteral("0"));
        if (card->getTapped() == tap && !card->getFaceDown() && !card->isOfferedTrigger()) {
            controller->getGame()->noteCardEvent(
                tap ? rules::TriggerSpec::Event::Taps : rules::TriggerSpec::Event::Untaps, card,
                controller->getPlayerId()); // who tapped it (ValidPlayer$)
        }
        undoSteps.append(undoStep);
    }

private:
    Server_Card *card;
    Server_Player *controller;
    bool tap;
    const rules::CardScriptLibrary *library;
};

/// KW-SADDLE (CR 702.171): the Mount becomes saddled until end of turn (Server_Card::saddledEpoch). Undo puts the
/// epoch it had before back; it is refused once the Mount has left the battlefield.
class SaddleEffect : public PlannedEffect
{
public:
    SaddleEffect(Server_Card *_card, Server_Player *_controller) : card(_card), controller(_controller)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        const int epoch = controller->getGame()->getTurnEpoch();
        if (card->isSaddled(epoch)) {
            return; // already saddled this turn: nothing to change or undo
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = controller->getPlayerId();
        undoStep.cardId = card->getId();
        undoStep.data.insert(QStringLiteral("saddledBefore"), card->getSaddledEpoch());
        undoStep.data.insert(QStringLiteral("saddledNow"), epoch);
        card->setSaddledEpoch(epoch);
        undoSteps.append(undoStep);
        // T5b keyword actions: Mode$ BecomesSaddled sees the Mount that just became saddled. Reaching here is the
        // first saddle of the turn (an already-saddled Mount returned above), which FirstTimeSaddled$ asks for.
        Server_CardZone *zone = card->getZone();
        if (zone && zone->getName() == QLatin1String(ZoneNames::TABLE) && !card->isOfferedTrigger()) {
            TriggerEvent event;
            event.kind = rules::TriggerSpec::Event::BecomesSaddled;
            event.subject = card;
            event.subjectZoneChanges = card->getZoneChanges();
            event.controllerId = controller->getPlayerId();
            event.name = card->getName();
            event.activeFace = card->getActiveFace();
            event.providerId = card->getProviderId();
            event.turnPlayerId = controller->getGame()->getActivePlayer();
            event.firstTimeSaddled = true;
            controller->getGame()->noteTriggerEvent(event);
        }
    }

private:
    Server_Card *card;
    Server_Player *controller;
};

/// T5b keyword actions: a creature stationed a Spacecraft (CR 702.184). Noted when the station ability resolves,
/// after the creature was tapped; Mode$ Stationed judges the Spacecraft (subject) and the creature (ValidCrew$).
class StationedEffect : public PlannedEffect
{
public:
    StationedEffect(Server_Card *_card,
                    Server_Player *_controller,
                    Server_Card *_creature,
                    const rules::CardFacts &_creatureFacts)
        : card(_card), controller(_controller), creature(_creature), creatureFacts(_creatureFacts)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &) override
    {
        Server_CardZone *zone = card->getZone();
        if (!zone || zone->getName() != QLatin1String(ZoneNames::TABLE) || card->isOfferedTrigger()) {
            return;
        }
        TriggerEvent event;
        event.kind = rules::TriggerSpec::Event::Stationed;
        event.subject = card;
        event.subjectZoneChanges = card->getZoneChanges();
        event.controllerId = controller->getPlayerId();
        event.name = card->getName();
        event.activeFace = card->getActiveFace();
        event.providerId = card->getProviderId();
        event.turnPlayerId = controller->getGame()->getActivePlayer();
        event.crewCard = creature;
        event.crewControllerId = controller->getPlayerId();
        event.crewCount = 1;
        event.crewFacts = creatureFacts;
        controller->getGame()->noteTriggerEvent(event);
    }

private:
    Server_Card *card;
    Server_Player *controller;
    Server_Card *creature;
    rules::CardFacts creatureFacts;
};

/// KW-CREW (CR 702.122): the Vehicle was crewed this turn (Server_Card::crewedEpoch). Undo puts back the epoch it had
/// before; it is refused once the Vehicle has left the battlefield.
class CrewedEffect : public PlannedEffect
{
public:
    CrewedEffect(Server_Card *_card, Server_Player *_controller) : card(_card), controller(_controller)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        const int epoch = controller->getGame()->getTurnEpoch();
        const bool alreadyCrewed = card->isCrewed(epoch);
        const int crewCount = card->getPendingCrewCount();
        card->setPendingCrewCount(0);
        if (!alreadyCrewed) {
            ResolveUndoStep undoStep;
            undoStep.kind = ResolveUndoStep::Handler;
            undoStep.handler = kFamily;
            undoStep.playerId = controller->getPlayerId();
            undoStep.cardId = card->getId();
            undoStep.data.insert(QStringLiteral("crewedBefore"), card->getCrewedEpoch());
            undoStep.data.insert(QStringLiteral("crewedNow"), epoch);
            card->setCrewedEpoch(epoch);
            undoSteps.append(undoStep);
        }
        // P5d: the Vehicle became crewed (again): Mode$ BecomesCrewed triggers see it as the subject, with the number
        // of crewers kept from the paid cost and whether this was its first crew of the turn.
        Server_CardZone *zone = card->getZone();
        if (zone && zone->getName() == QLatin1String(ZoneNames::TABLE) && !card->isOfferedTrigger()) {
            TriggerEvent event;
            event.kind = rules::TriggerSpec::Event::BecomesCrewed;
            event.subject = card;
            event.subjectZoneChanges = card->getZoneChanges();
            event.controllerId = controller->getPlayerId();
            event.name = card->getName();
            event.activeFace = card->getActiveFace();
            event.providerId = card->getProviderId();
            event.crewCount = crewCount;
            event.firstTimeCrewed = !alreadyCrewed;
            controller->getGame()->noteTriggerEvent(event);
        }
    }

private:
    Server_Card *card;
    Server_Player *controller;
};

/// RAMP-SEARCH: untaps the cards an earlier link remembered, if the link's condition holds when it runs (the cards the
/// search put onto the battlefield are counted among the lands: "if you control four or more lands, untap that land").
class UntapRememberedEffect : public PlannedEffect
{
public:
    UntapRememberedEffect(Server_Player *_controller,
                          QList<Server_Card *> _cards,
                          rules::LinkCondition _condition,
                          const rules::CardScriptLibrary *_library,
                          const Server_Card *_spell)
        : controller(_controller), cards(std::move(_cards)), condition(std::move(_condition)), library(_library),
          spell(_spell)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (condition.present) {
            int count = 0;
            // ConditionZone$ counts the cards of every player in that zone; with none the battlefield is counted,
            // and ConditionDefined$ Remembered counts the remembered cards wherever they are.
            QList<Server_Card *> counted;
            if (condition.onRemembered) {
                counted = cards;
            } else if (!condition.zone.isEmpty()) {
                const QString zoneName = linkgate::conditionZoneName(condition.zone);
                for (Server_Player *each : serverrules::livePlayers(controller->getGame())) {
                    // PHASING: the battlefield walk skips phased-out permanents (CR 702.26b).
                    if (zoneName == QLatin1String(ZoneNames::TABLE)) {
                        counted.append(serverrules::permanentsOf(each));
                        continue;
                    }
                    Server_CardZone *zone = each->getZones().value(zoneName);
                    for (Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
                        // On the stack, the resolving spell itself and trigger or ability tokens are not counted.
                        if (card != spell && !card->isOfferedTrigger()) {
                            counted.append(card);
                        }
                    }
                }
            } else {
                counted = serverrules::permanentsOf(controller);
            }
            for (const Server_Card *card : counted) {
                Server_CardZone *zone = card->getZone();
                auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
                rules::CardFacts facts = serverrules::factsOf(*library, card, holder == controller, false);
                if (zone && zone->getName() != ZoneNames::TABLE) {
                    facts.ownerKnown = true; // off the battlefield a card is in its owner's zone
                    facts.youOwn = holder == controller;
                }
                facts.rememberedKnown = true;
                facts.isRemembered = cards.contains(const_cast<Server_Card *>(card));
                if (condition.selector.matches(facts) == rules::Match::Yes) {
                    ++count;
                }
            }
            if (!condition.compare.test(count, condition.compare.value)) {
                return;
            }
        }
        for (Server_Card *card : cards) {
            // The remembered card may belong to another player (Magnetic Mountain, Mudslide). Its own controller owns
            // the battlefield zone its id lives in, so both the untap gate and TapEffect must use that player.
            Server_CardZone *cardZone = card ? card->getZone() : nullptr;
            auto *cardController = cardZone ? qobject_cast<Server_Player *>(cardZone->getPlayer()) : nullptr;
            if (!cardController || !serverrules::onBattlefield(card)) {
                continue;
            }
            if (card->getTapped() &&
                untapEffectBlocked(controller->getGame(), *library, card, cardController)) {
                continue;
            }
            TapEffect(card, cardController, false).execute(ges, undoSteps);
        }
    }

private:
    Server_Player *controller;
    QList<Server_Card *> cards;
    rules::LinkCondition condition;
    const rules::CardScriptLibrary *library;
    const Server_Card *spell; ///< the resolving spell or ability, never one of the counted cards
};

class TapUntapHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Tap"),  QStringLiteral("Untap"),   QStringLiteral("TapOrUntap"),
                QStringLiteral("Crew"), QStringLiteral("Station"), QStringLiteral("Saddle")};
    }

    /// KW-CREW (CR 702.122): "Tap any number of untapped creatures you control with total power N or greater: this
    /// Vehicle becomes an artifact creature until end of turn." Tapping the creatures is the COST of activating Crew,
    /// so it was paid when the ability was activated (Server_Player::answerCrewCost, KW-CREW-COST); resolving only runs
    /// the same Animate the card scripts use, even if the crew has since left or untapped. Undo drops the animation;
    /// the payment is undone separately (Command_UndoMana untaps the crew while the ability is still on the stack).
    QString planCrew(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        Server_Card *vehicle = ctx.sourcePermanent;
        Server_CardZone *vehicleZone = vehicle ? vehicle->getZone() : nullptr;
        if (!vehicle || !vehicleZone || vehicleZone->getName() != QLatin1String(ZoneNames::TABLE) ||
            vehicleZone->getPlayer() != ctx.caster || !ctx.library) {
            return QStringLiteral("only a Vehicle on your battlefield can be crewed by the server");
        }
        if (vehicle->getFaceDown()) {
            return QStringLiteral("a face-down permanent is crewed by hand");
        }
        bool numeric = false;
        const int needed = link.param(QStringLiteral("CrewPower")).trimmed().toInt(&numeric);
        if (!numeric || needed < 0) {
            return QStringLiteral("this Crew number is not one the server reads; crew by hand");
        }
        const EffectHandler *animate = EffectHandlerRegistry::instance().find(QStringLiteral("Animate"));
        if (!animate) {
            return QStringLiteral("Animate is not available; crew by hand");
        }
        const QString reason =
            animate->plan(rules::ScriptAbility::parse(QStringLiteral(
                              "DB$ Animate | Defined$ Self | Types$ Creature,Artifact | Duration$ UntilEndOfTurn")),
                          ctx, out);
        if (!reason.isEmpty()) {
            return reason;
        }
        // The Vehicle was crewed this turn (`Card.CrewedThisTurn`); the undo of the resolve puts it back.
        out.effects.append(std::make_shared<CrewedEffect>(vehicle, ctx.caster));
        return {};
    }

    /// KW-STATION (CR 702.184): "Tap another untapped creature you control: put charge counters equal to its power on
    /// this permanent. Station only as a sorcery." The controller picks the creature (summoning-sick ones too, never
    /// the permanent itself); it is tapped and its current power becomes charge counters through the ordinary
    /// PutCounter. The `Station$ N` threshold statics are not read here; they stay manual.
    QString planStation(const EffectPlanContext &ctx, EffectPlan &out) const
    {
        Server_Card *spacecraft = ctx.sourcePermanent;
        Server_CardZone *zone = spacecraft ? spacecraft->getZone() : nullptr;
        if (!spacecraft || !zone || zone->getName() != QLatin1String(ZoneNames::TABLE) ||
            zone->getPlayer() != ctx.caster || !ctx.library) {
            return QStringLiteral("only a permanent on your battlefield can be stationed by the server");
        }
        if (spacecraft->getFaceDown()) {
            return QStringLiteral("a face-down permanent is stationed by hand");
        }
        static const rules::ValidSelector creature =
            rules::ValidSelector::parse(QStringLiteral("Creature.untapped+Other"));
        Server_CardZone *table = ctx.caster->getZones().value(ZoneNames::TABLE);
        // TAP-POWER-VALUE: a creature's own statics can raise (or replace) the power it stations with. The
        // `Activated.Station+Spacecraft` form applies only when the permanent being stationed is a Spacecraft.
        const bool spacecraftType =
            serverrules::factsOf(*ctx.library, spacecraft, true, false).types.contains(QStringLiteral("Spacecraft"));
        const int stationKinds = 4 | (spacecraftType ? 8 : 0);
        QList<Server_Card *> candidates;
        QMap<int, int> powerOf;
        for (Server_Card *c : table ? table->getCards() : QList<Server_Card *>()) {
            if (c == spacecraft || c->getTapped() || c->getFaceDown() || (ctx.isLeaving && ctx.isLeaving(c)) ||
                !serverrules::exists(c)) {
                continue;
            }
            const rules::CardFacts facts = serverrules::factsOf(*ctx.library, c, true, false);
            const rules::Match m = creature.matches(facts);
            if (m == rules::Match::Unknown) {
                return QStringLiteral("can't tell whether %1 is an untapped creature; station by hand").arg(nameOf(c));
            }
            if (m != rules::Match::Yes) {
                continue;
            }
            if (!facts.powerKnown) {
                return QStringLiteral("can't tell %1's power; station by hand").arg(nameOf(c));
            }
            int power = qMax(0, facts.power);
            bool useToughness = false;
            const int bonus = tapPowerValueBonus(*ctx.library, c, stationKinds, useToughness);
            if (useToughness) {
                power = facts.toughness;
            }
            candidates.append(c);
            powerOf.insert(c->getId(), qMax(0, power + bonus));
        }
        if (candidates.isEmpty()) {
            return QStringLiteral("you control no other untapped creature to station with");
        }
        if (candidates.size() > 100) {
            return QStringLiteral("too many creatures to list; station by hand");
        }
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickCards;
        prompt.responderId = ctx.caster->getPlayerId();
        prompt.min = 1;
        prompt.max = 1;
        prompt.text = QStringLiteral("Station: tap another untapped creature you control");
        for (Server_Card *c : candidates) {
            PromptOption o;
            o.key = QStringLiteral("c%1").arg(c->getId());
            o.label = QStringLiteral("%1 (power %2)").arg(nameOf(c)).arg(powerOf.value(c->getId()));
            o.playerId = ctx.caster->getPlayerId();
            o.zoneName = ZoneNames::TABLE;
            o.cardId = c->getId();
            prompt.options.append(o);
        }
        QStringList keys;
        if (!ctx.ask(prompt, keys)) {
            return {}; // the resolver reports the question, or why the stored answer no longer fits
        }
        Server_Card *chosen = nullptr;
        for (const QString &key : keys) {
            for (Server_Card *c : candidates) {
                if (!chosen && c->getId() == key.mid(1).toInt()) {
                    chosen = c;
                }
            }
        }
        if (!chosen) {
            return QStringLiteral("no creature was chosen to station with");
        }
        out.effects.append(std::make_shared<TapEffect>(chosen, ctx.caster, true));
        // T5b keyword actions: Mode$ Stationed sees the Spacecraft and the creature that stationed it, whether or
        // not its power was more than zero.
        out.effects.append(std::make_shared<StationedEffect>(spacecraft, ctx.caster, chosen,
                                                             serverrules::factsOf(*ctx.library, chosen, true, false)));
        const int power = powerOf.value(chosen->getId());
        if (power <= 0) {
            return {}; // tapped for nothing: zero charge counters
        }
        const EffectHandler *counter = EffectHandlerRegistry::instance().find(QStringLiteral("PutCounter"));
        if (!counter) {
            return QStringLiteral("PutCounter is not available; station by hand");
        }
        return counter->plan(
            rules::ScriptAbility::parse(
                QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ CHARGE | CounterNum$ %1").arg(power)),
            ctx, out);
    }

    /// KW-SADDLE (CR 702.171): "Tap any number of other untapped creatures you control with total power N or greater:
    /// this Mount becomes saddled until end of turn. Saddle only as a sorcery." As with Crew, tapping the creatures was
    /// the cost, paid when the ability was activated (Server_Player::answerCrewCost); resolving only marks the Mount.
    QString planSaddle(const EffectPlanContext &ctx, EffectPlan &out) const
    {
        Server_Card *mount = ctx.sourcePermanent;
        Server_CardZone *zone = mount ? mount->getZone() : nullptr;
        if (!mount || !zone || zone->getName() != QLatin1String(ZoneNames::TABLE) || zone->getPlayer() != ctx.caster) {
            return QStringLiteral("only a Mount on your battlefield can be saddled by the server");
        }
        if (mount->getFaceDown()) {
            return QStringLiteral("a face-down permanent is saddled by hand");
        }
        out.effects.append(std::make_shared<SaddleEffect>(mount, ctx.caster));
        return {};
    }

    /// W11-UNTAP-PARAMS: "untap up to N lands" (`UntapType$`, `Amount$`). The `Defined$` player (default You) picks
    /// that many tapped permanents matching the type, on any battlefield, as the link resolves; `UntapExactly$` makes
    /// them take as many as they can up to N.
    QString planUntapChosen(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        int amount = 0;
        if (!ctx.caster || !ctx.library || !ctx.caster->getGame() ||
            !effectsupport::amountOf(link, QStringLiteral("Amount"), ctx, &amount)) {
            return QStringLiteral("this untap's number can't be counted; untap by hand");
        }
        const QString defined = link.param(QStringLiteral("Defined")).trimmed();
        QList<Server_Player *> choosers;
        if (const QString reason = definedresolver::resolvePlayers(
                rules::PlayerSpec::parse(defined.isEmpty() ? QStringLiteral("You") : defined), ctx, choosers);
            !reason.isEmpty()) {
            return reason;
        }
        const QString type = link.param(QStringLiteral("UntapType")).trimmed();
        const rules::ValidSelector selector = rules::ValidSelector::parse(type);
        if (!selector.isSupported()) {
            return QStringLiteral("this untap's permanent type isn't one the server reads; untap by hand");
        }
        const bool exactly = link.param(QStringLiteral("UntapExactly")).trimmed() == QLatin1String("True");
        for (Server_Player *chooser : choosers) {
            QList<EffectTarget> candidates;
            for (Server_AbstractParticipant *participant : ctx.caster->getGame()->getPlayers().values()) {
                Server_Player *owner = qobject_cast<Server_Player *>(participant);
                Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
                if (!table) {
                    continue;
                }
                for (Server_Card *c : table->getCards()) {
                    if (!c->getTapped() || (ctx.isLeaving && ctx.isLeaving(c)) || !serverrules::exists(c) ||
                        untapEffectBlocked(ctx.caster->getGame(), *ctx.library, c, owner)) {
                        continue;
                    }
                    rules::CardFacts facts =
                        serverrules::factsOf(*ctx.library, c, owner == ctx.caster, c == ctx.sourcePermanent);
                    effectsupport::applyTriggeredTargetFacts(facts, ctx.spell, owner->getPlayerId());
                    const rules::Match m = selector.matches(facts);
                    if (m == rules::Match::Unknown) {
                        return QStringLiteral("can't tell whether %1 can be untapped by this; untap by hand")
                            .arg(nameOf(c));
                    }
                    if (m == rules::Match::Yes) {
                        EffectTarget candidate;
                        candidate.card = c;
                        candidate.controller = owner;
                        candidates.append(candidate);
                    }
                }
            }
            const int most = qMin(amount, static_cast<int>(candidates.size()));
            if (most <= 0) {
                continue;
            }
            if (exactly && most == candidates.size()) { // no choice to make
                for (const EffectTarget &each : candidates) {
                    out.effects.append(std::make_shared<TapEffect>(each.card, each.controller, false));
                }
                continue;
            }
            if (candidates.size() > 100) {
                return QStringLiteral("too many permanents to list; untap by hand");
            }
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickCards;
            prompt.responderId = chooser->getPlayerId();
            prompt.min = exactly ? most : 0;
            prompt.max = most;
            prompt.text = exactly ? QStringLiteral("Untap %1 permanent(s)").arg(most)
                                  : QStringLiteral("Untap up to %1 permanent(s)").arg(most);
            for (const EffectTarget &each : candidates) {
                PromptOption o;
                o.key = QStringLiteral("p%1c%2").arg(each.controller->getPlayerId()).arg(each.card->getId());
                o.label = nameOf(each.card);
                o.playerId = each.controller->getPlayerId();
                o.zoneName = ZoneNames::TABLE;
                o.cardId = each.card->getId();
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {}; // the resolver reports the question, or why the stored answer no longer fits
            }
            for (const EffectTarget &each : candidates) {
                if (keys.contains(
                        QStringLiteral("p%1c%2").arg(each.controller->getPlayerId()).arg(each.card->getId()))) {
                    out.effects.append(std::make_shared<TapEffect>(each.card, each.controller, false));
                }
            }
        }
        return {};
    }

    /// W23-TAP-ANYNUMBER: "tap any number of untapped creatures you control" (`CardChoices$`, `AnyNumber$ True`). The
    /// caster picks none up to all of the untapped permanents the selector matches (on any battlefield; the selector
    /// names who controls them); `RememberTapped$` remembers the ones picked.
    QString planTapAnyNumber(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        if (!ctx.caster || !ctx.library || !ctx.caster->getGame()) {
            return QStringLiteral("Tap needs the card scripts; tap by hand");
        }
        // The player who picks and taps is the link's Defined player when it names one (an unless cost's payer),
        // the caster otherwise. `YouCtrl` in the selector is judged against that player.
        Server_Player *picker = ctx.caster;
        // Tapper$ names the same player (a RepeatEach pass's player); the support check keeps it equal to Defined$.
        const QString defined = link.has(QStringLiteral("Defined")) ? link.param(QStringLiteral("Defined")).trimmed()
                                                                    : link.param(QStringLiteral("Tapper")).trimmed();
        if (!defined.isEmpty()) {
            QList<Server_Player *> named;
            if (const QString reason = definedresolver::resolvePlayers(rules::PlayerSpec::parse(defined), ctx, named);
                !reason.isEmpty()) {
                return reason;
            }
            named.removeAll(nullptr);
            if (named.size() != 1) {
                return QStringLiteral("can't tell who taps for %1; tap by hand").arg(defined);
            }
            picker = named.first();
        }
        const bool rememberTapped = link.param(QStringLiteral("RememberTapped")).trimmed() == QLatin1String("True");
        if (link.has(QStringLiteral("RememberTapped")) && (!rememberTapped || !ctx.remembered)) {
            return QStringLiteral("Tap RememberTapped is not resolved by the server yet");
        }
        const rules::ValidSelector selector = rules::ValidSelector::parse(link.param(QStringLiteral("CardChoices")));
        if (!selector.isSupported()) {
            return QStringLiteral("this tap's permanent type isn't one the server reads; tap by hand");
        }
        QList<EffectTarget> candidates;
        for (Server_AbstractParticipant *participant : ctx.caster->getGame()->getPlayers().values()) {
            Server_Player *owner = qobject_cast<Server_Player *>(participant);
            Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            if (!table) {
                continue;
            }
            for (Server_Card *c : table->getCards()) {
                if (c->getTapped() || (ctx.isLeaving && ctx.isLeaving(c)) || !serverrules::exists(c)) {
                    continue;
                }
                rules::CardFacts facts =
                    serverrules::factsOf(*ctx.library, c, owner == picker, c == ctx.sourcePermanent,
                                         ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == c);
                effectsupport::applyTriggeredTargetFacts(facts, ctx.spell, owner->getPlayerId());
                // A RepeatEach pass frames its player as the remembered one: `CardChoices$ ...RememberedPlayerCtrl`
                // is that player's cards.
                effectsupport::applyRememberedPlayers(facts, ctx.remembered, owner);
                const rules::Match m = selector.matches(facts);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 can be tapped by this; tap by hand").arg(nameOf(c));
                }
                if (m == rules::Match::Yes) {
                    EffectTarget candidate;
                    candidate.card = c;
                    candidate.controller = owner;
                    candidates.append(candidate);
                }
            }
        }
        if (rememberTapped) {
            ctx.remembered->produced = true;
        }
        if (candidates.isEmpty()) {
            return {};
        }
        if (candidates.size() > 100) {
            return QStringLiteral("too many permanents to list; tap by hand");
        }
        int most = candidates.size();
        if (link.has(QStringLiteral("ChoiceAmount"))) {
            bool numeric = false;
            const int n = link.param(QStringLiteral("ChoiceAmount")).trimmed().toInt(&numeric);
            if (numeric) {
                most = qMin(most, qMax(0, n));
            }
        }
        const auto keyOf = [](const EffectTarget &each) {
            return QStringLiteral("p%1c%2").arg(each.controller->getPlayerId()).arg(each.card->getId());
        };
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickCards;
        prompt.responderId = picker->getPlayerId();
        // ChoiceExactly$ True: a cost, so the payer must tap exactly the amount picked above.
        prompt.min = link.param(QStringLiteral("ChoiceExactly")).trimmed() == QLatin1String("True") ? most : 0;
        prompt.max = most;
        prompt.text = link.has(QStringLiteral("ChoicePrompt")) ? link.param(QStringLiteral("ChoicePrompt"))
                                                               : QStringLiteral("Tap any number of permanents");
        for (const EffectTarget &each : candidates) {
            PromptOption o;
            o.key = keyOf(each);
            o.label = nameOf(each.card);
            o.playerId = each.controller->getPlayerId();
            o.zoneName = ZoneNames::TABLE;
            o.cardId = each.card->getId();
            prompt.options.append(o);
        }
        QStringList keys;
        if (!ctx.ask(prompt, keys)) {
            return {}; // the resolver reports the question, or why the stored answer no longer fits
        }
        for (const EffectTarget &each : candidates) {
            if (keys.contains(keyOf(each))) {
                if (rememberTapped && !ctx.remembered->cards.contains(each.card)) {
                    ctx.remembered->cards.append(each.card);
                }
                out.effects.append(std::make_shared<TapEffect>(each.card, each.controller, true, ctx.library));
            }
        }
        return {};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("Tap") && !link.has(QStringLiteral("ValidTgts")) &&
            link.has(QStringLiteral("CardChoices"))) {
            return planTapAnyNumber(link, ctx, out);
        }
        if (link.api == QLatin1String("Saddle")) {
            return planSaddle(ctx, out);
        }
        if (link.api == QLatin1String("Station")) {
            return planStation(ctx, out);
        }
        if (link.api == QLatin1String("Crew")) {
            return planCrew(link, ctx, out);
        }
        if (!ctx.targeted && link.api == QLatin1String("Untap") &&
            link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered")) {
            const rules::LinkCondition condition = rules::LinkCondition::parse(link);
            if (!ctx.remembered || !ctx.remembered->produced || !ctx.caster || !ctx.library ||
                !condition.isSupported()) {
                return QStringLiteral("Untap is not resolved by the server yet");
            }
            out.effects.append(std::make_shared<UntapRememberedEffect>(ctx.caster, ctx.remembered->cards, condition,
                                                                       ctx.library, ctx.spell));
            return {};
        }
        if (link.api == QLatin1String("Untap") && !link.has(QStringLiteral("ValidTgts")) &&
            link.has(QStringLiteral("UntapType"))) {
            return planUntapChosen(link, ctx, out);
        }
        const bool tapOrUntap = link.api == QLatin1String("TapOrUntap");
        const bool tap = link.api == QLatin1String("Tap");
        // TAP-REMEMBER-TAPPED: `RememberTapped$ True` remembers the permanents this link taps (untapped when planned).
        const bool rememberTapped =
            tap && link.param(QStringLiteral("RememberTapped")).trimmed() == QLatin1String("True");
        if (link.has(QStringLiteral("RememberTapped")) && (!rememberTapped || !ctx.remembered)) {
            return QStringLiteral("Tap RememberTapped is not resolved by the server yet");
        }
        if (rememberTapped) {
            ctx.remembered->produced = true;
        }
        // TAP-OR-UNTAP: "tap or untap target permanent": the caster picks the direction for each permanent, in plan
        // order.
        const auto addTap = [&](Server_Card *card, Server_Player *controller, QString &refusal) {
            bool tapIt = tap;
            if (tapOrUntap) {
                PromptSpec prompt;
                prompt.kind = PromptSpec::PickMode;
                prompt.responderId = ctx.caster->getPlayerId();
                prompt.min = 1;
                prompt.max = 1;
                prompt.text = QStringLiteral("Tap or untap %1").arg(nameOf(card));
                PromptOption tapOption;
                tapOption.key = QStringLiteral("tap");
                tapOption.label = QStringLiteral("Tap %1").arg(nameOf(card));
                PromptOption untapOption;
                untapOption.key = QStringLiteral("untap");
                untapOption.label = QStringLiteral("Untap %1").arg(nameOf(card));
                prompt.options = {tapOption, untapOption};
                QStringList keys;
                if (!ctx.ask(prompt, keys)) {
                    refusal = QStringLiteral("asked"); // the resolver reports the question
                    return;
                }
                tapIt = keys.value(0) == QLatin1String("tap");
            }
            if (rememberTapped && !card->getTapped() && !ctx.remembered->cards.contains(card)) {
                ctx.remembered->cards.append(card);
            }
            if (!tapIt && card->getTapped() && ctx.library &&
                untapEffectBlocked(ctx.caster ? ctx.caster->getGame() : nullptr, *ctx.library, card, controller)) {
                return; // "can't become untapped": it stays tapped
            }
            out.effects.append(std::make_shared<TapEffect>(card, controller, tapIt, ctx.library));
        };
        QString refusal;
        if (!link.has(QStringLiteral("ValidTgts"))) {
            // TAP-DEFINED: Defined$ names the permanents; a missing Defined$ is Self (Forge's default).
            const QString defined = link.param(QStringLiteral("Defined")).trimmed();
            QList<EffectTarget> subjects;
            if (const QString reason = definedresolver::resolveCards(
                    rules::DefinedSpec::parse(defined.isEmpty() ? QStringLiteral("Self") : defined), ctx,
                    ZoneNames::TABLE, subjects);
                !reason.isEmpty()) {
                return reason;
            }
            for (const EffectTarget &each : subjects) {
                addTap(each.card, each.controller, refusal);
                if (!refusal.isEmpty()) {
                    return {};
                }
            }
            return {};
        }
        if (!ctx.targeted) {
            return QStringLiteral("%1 is not resolved by the server yet").arg(link.api);
        }
        if (!ctx.targetCard) {
            return QStringLiteral("this spell targets a card, not a player");
        }
        if (ctx.targets.isEmpty()) {
            addTap(ctx.targetCard, ctx.targetController, refusal);
            return {};
        }
        for (const EffectTarget &each : ctx.targets) {
            if (!each.card) {
                return QStringLiteral("this spell targets a card, not a player");
            }
            addTap(each.card, each.controller, refusal);
            if (!refusal.isEmpty()) {
                return {};
            }
        }
        return {};
    }

    bool multipleTargets() const override
    {
        return true;
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        const Server_Card *permanent = table ? table->getCard(step.cardId) : nullptr;
        if (step.data.contains(QStringLiteral("saddledNow"))) {
            if (!permanent || permanent->getSaddledEpoch() != step.data.value(QStringLiteral("saddledNow")).toInt()) {
                return QStringLiteral("a saddled Mount is no longer saddled");
            }
            return {};
        }
        if (step.data.contains(QStringLiteral("crewedNow"))) {
            if (!permanent || permanent->getCrewedEpoch() != step.data.value(QStringLiteral("crewedNow")).toInt()) {
                return QStringLiteral("a crewed Vehicle is no longer crewed");
            }
            return {};
        }
        if (!permanent) {
            return QStringLiteral("a tapped or untapped permanent is no longer on the battlefield");
        }
        if (permanent->getTapped() == step.tappedBefore) {
            return QStringLiteral("%1 has been tapped or untapped since the resolve").arg(nameOf(permanent));
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        if (step.data.contains(QStringLiteral("saddledNow"))) {
            Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
            if (Server_Card *mount = table ? table->getCard(step.cardId) : nullptr) {
                mount->setSaddledEpoch(step.data.value(QStringLiteral("saddledBefore")).toInt());
            }
            return;
        }
        if (step.data.contains(QStringLiteral("crewedNow"))) {
            Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
            if (Server_Card *vehicle = table ? table->getCard(step.cardId) : nullptr) {
                vehicle->setCrewedEpoch(step.data.value(QStringLiteral("crewedBefore")).toInt());
            }
            return;
        }
        p->setCardAttrHelper(ges, step.playerId, ZoneNames::TABLE, step.cardId, AttrTapped,
                             step.tappedBefore ? QStringLiteral("1") : QStringLiteral("0"));
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeTapUntapHandler()
{
    return std::make_shared<TapUntapHandler>();
}
