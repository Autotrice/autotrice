// GainControl: the resolve side. The support side is libcockatrice/rules/effects/gain_control.cpp.
//
// The caster takes control of one targeted permanent: it moves from the old controller's battlefield to the
// caster's through the ordinary move primitive (so clients see a normal move, and the card leaves combat and
// loses its until-end-of-turn buffs there, as for a manual move). `Untap$ True` untaps it and, for an
// until-end-of-turn effect, `AddKWs$` grants keywords through the same until-end-of-turn buffs Pump uses.
//
// Until end of turn, the card is registered on the game's return list and the turn-ended hook
// (effecthandlers::returnGainedControl, called last by Server_Game::sweepDurations) gives it back. The list
// stores ids only: the (holder, card id) of the card on the taker's battlefield and the player it goes back to.
// A card that has left that battlefield (or moved again by hand, which gives it a new id) simply no longer
// matches, so its entry is dropped when the hook runs. Undo moves the card back and is refused once it has left.
//
// GAINCONTROL-DURATION: `LoseControl$ LeavesPlay / LoseControl / Untap` ("for as long as you control CARDNAME") puts a
// return entry that is not tied to the turn. It records the source (the permanent whose ability resolved) by object
// (its pointer, never dereferenced unless a live battlefield lists it, plus the zone-change count and name that tell
// it is the same object, CR 400.7) and the player who controlled it. effecthandlers::endGainedControlWhileSource runs
// from Server_Game::recomputeStatics, so it sees every command, turn step and undo: the card goes back when the source
// has left the battlefield, when `LoseControl` is listed and its controller changed, or when `Untap` is listed and it
// untapped. `NewController$` names who takes the card: the caster, or the player an earlier link targeted or chose.
//
// GainControlVariant reads and resolves identically (rules::ControlSpec tells the two apis apart only to keep the
// one the script was written with); cards use it for a NewController$ other than You.
//
// GAINCONTROL-MASS-DURATION: a mass take (`AllValid$`) with the same `LeavesPlay / LoseControl / Untap` LoseControl$
// gets the same while-source duration on every effect it makes.
//
// GAINCONTROL-DIRECTION: `AllValid$ | ChangeController$ NextPlayerInChosenDirection` (after a ChooseDirection link)
// hands every matching permanent to the previous player in that direction, for good (planAll).
//
// GAINCONTROL-OWNER: `AllValid$ | ChangeController$ CardOwner` gives every matching permanent back to its owner.
//
// Generic over every card: it reads the script's GainControl link and never a card name. Anything the spec does not
// model (other player-target shapes, other durations, exchanges, control statics) stays manual.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_arrow.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "gain_control_duration.h"
#include "server_response_containers.h"

#include <QSet>
#include <QVariantList>
#include <QVariantMap>
#include <algorithm>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/control_spec.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::findOwner;

namespace serverrules
{
bool changeController(Server_Game *game,
                      Server_Card *card,
                      Server_Player *to,
                      GameEventStorage &ges,
                      bool allowAttached = true);
} // namespace serverrules

namespace
{

const QString kFamily = QStringLiteral("GainControl");

/// Tells the players why an exchange that was legal when planned did nothing (CR 701.12b: the targets no longer
/// share a card type or fail the related-property test). It changes nothing and writes no undo entry.
class ExchangeMismatchNoticeEffect : public PlannedEffect
{
public:
    ExchangeMismatchNoticeEffect(Server_Game *_game, int _playerId, QString _cardName, QString _reason)
        : game(_game), playerId(_playerId), cardName(std::move(_cardName)), reason(std::move(_reason))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &) override
    {
        gaplog::noteResolveGap(game, QStringLiteral("partial:step-skipped"), cardName, {},
                               QStringLiteral("ExchangeControl"), reason, QStringLiteral("resolve"));
        effecthandlers::notice(ges, playerId, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED, cardName,
                               QStringLiteral("nothing was exchanged: %1").arg(reason));
    }

private:
    Server_Game *game;
    int playerId;
    QString cardName;
    QString reason;
};

/// The player who takes the card, or null with @p why set when the script's NewController$ can't be read.
Server_Player *newControllerOf(const QString &who, const EffectPlanContext &ctx, QString &why)
{
    Server_Player *chosen = nullptr;
    if (who == QLatin1String("You")) {
        chosen = ctx.caster;
    } else if (who == QLatin1String("ParentTarget") || who == QLatin1String("TargetedPlayer")) {
        for (const EffectTarget &t : ctx.parentTargets) {
            if (t.player && !t.card) {
                chosen = t.player;
                break;
            }
        }
    } else if (who == QLatin1String("ChosenPlayer") || who == QLatin1String("Player.Chosen")) {
        chosen = ctx.chosenPlayer;
    } else if (who == QLatin1String("TriggeredPlayer") || who == QLatin1String("TriggeredTarget")) {
        // GAINCONTROL-TRIGGERED: the player the offered trigger's record names (the event player, or the player the
        // damage went to). Nobody named (no offer, or a permanent was hit) is a refusal.
        QList<Server_Player *> named;
        definedresolver::resolvePlayers(rules::PlayerSpec::parse(who), ctx, named);
        chosen = named.size() == 1 ? named.first() : nullptr;
    } else if (who == QLatin1String("TriggeredSourceController")) {
        // The controller of the object that dealt the damage; one that moved since is a new object (CR 400.7).
        const Server_Card *source =
            ctx.spell && ctx.spell->isOfferedTrigger() ? ctx.spell->getOfferedEvent().damageSourcePtr() : nullptr;
        const Server_CardZone *zone = source ? source->getZone() : nullptr;
        chosen = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
    }
    if (!chosen && !who.isEmpty()) {
        // Any other single-player form the shared parser reads (SourceController, CardOwner, ActivePlayer,
        // NextPlayerToYourRight, Player.withMostLife ...): the defined resolver names it. A form that names
        // several players (a tie for the most life, a filter like Player.Opponent) is not one controller.
        QList<Server_Player *> named;
        definedresolver::resolvePlayers(rules::PlayerSpec::parse(who), ctx, named);
        chosen = named.size() == 1 ? named.first() : nullptr;
    }
    if (!chosen || chosen->getConceded()) {
        why = QStringLiteral("the player who takes control is not known here; change control by hand");
        return nullptr;
    }
    return chosen;
}

void noteControl(GameEventStorage &ges, const Server_Card *card, int newControllerId, const char *what)
{
    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::CONTROL_CHANGED);
    notice.set_card_id(card->getId());
    notice.set_card_name(nameOf(card).toStdString());
    notice.set_value(newControllerId);
    notice.set_reason(what);
    ges.enqueueGameEvent(notice, newControllerId);
}

Server_CardZone *tableOf(Server_Player *player)
{
    return player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
}

/// The permanent a GainControl step took, found by identity on whichever battlefield it stands on now: its table slot
/// (player and id) changes every time it changes hands, the object does not. Steps without the object fall back to the
/// slot they recorded. Only addresses of cards on a table are ever dereferenced.
Server_Card *stepCard(Server_Game *game, const ResolveUndoStep &step)
{
    const QVariant object = step.data.value(QStringLiteral("object"));
    if (object.isValid()) {
        const quintptr address = static_cast<quintptr>(object.toULongLong());
        for (Server_AbstractParticipant *participant : game->getPlayers()) {
            Server_CardZone *table = tableOf(qobject_cast<Server_Player *>(participant));
            for (Server_Card *c : table ? table->getCards() : QList<Server_Card *>()) {
                if (reinterpret_cast<quintptr>(c) == address) {
                    return c;
                }
            }
        }
        return nullptr;
    }
    return tableOf(findLivePlayer(game, step.playerId))
               ? tableOf(findLivePlayer(game, step.playerId))->getCard(step.cardId)
               : nullptr;
}

Server_AbstractPlayer *holderOf(const Server_Card *card)
{
    return card && card->getZone() ? card->getZone()->getPlayer() : nullptr;
}

bool hasTimedOrWhileSourceResolution(const Server_Game *game,
                                     const Server_Card *card,
                                     bool *whileSource = nullptr,
                                     bool *turnBound = nullptr)
{
    if (!game || !card) {
        return false;
    }
    for (const ControlEffect &e : game->getControlEffects()) {
        if (e.kind == ControlEffect::Kind::Resolution && e.subject == card &&
            e.subjectZoneChanges == card->getZoneChanges() &&
            (e.whileSource || e.duration.kind != serverrules::Duration::Kind::Permanent)) {
            if (turnBound) {
                *turnBound = e.duration.kind == serverrules::Duration::Kind::UntilEndOfPlayerTurn;
            }
            if (whileSource) {
                *whileSource = e.whileSource;
            }
            return true;
        }
    }
    return false;
}

class GainControlEffect : public PlannedEffect
{
public:
    GainControlEffect(Server_Game *_game,
                      Server_Player *_taker,
                      Server_Player *_holder,
                      Server_Card *_card,
                      bool _untap,
                      bool _untilEndOfTurn,
                      QStringList _keywords,
                      QString _sourceName)
        : game(_game), taker(_taker), holder(_holder), card(_card), untap(_untap), untilEndOfTurn(_untilEndOfTurn),
          keywords(std::move(_keywords)), sourceName(std::move(_sourceName))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = tableOf(holder);
        if (!table || table->getCard(card->getId()) != card) {
            return;
        }
        const int holderId = holder->getPlayerId();
        const int takerId = taker->getPlayerId();
        const int oldCardId = card->getId();
        const bool moves = holder != taker;

        ControlEffect ce;
        ce.subject = card;
        ce.subjectZoneChanges = card->getZoneChanges();
        ce.timestamp = game->nextTimestamp();
        ce.controllerId = takerId;
        ce.kind = ControlEffect::Kind::Resolution;
        ce.baselineControllerId = holderId;
        if (untilEndOfCombat) {
            ce.duration = serverrules::Duration::endOfCombat();
        } else if (untilEndOfTurn) {
            ce.duration = endsAtPlayerTurn >= 0
                              ? serverrules::Duration::untilEndOfTurnOf(endsAtPlayerTurn, game->getTurnNumber())
                              : serverrules::Duration();
        } else if (whileSource) {
            ce.duration = serverrules::Duration::permanent();
            ce.duration.sourceKey = reinterpret_cast<quintptr>(whileSource->source);
            ce.duration.sourceZoneChanges = whileSource->source->getZoneChanges();
            ce.duration.sourceController = whileSource->endOnControlChange ? whileSource->controllerId : -1;
            ce.duration.sourceTapped = whileSource->endOnUntap;
            ce.whileSource = true;
            ce.sourceName = whileSource->source->getName();
        } else {
            ce.duration = serverrules::Duration::permanent();
        }

        const int effectId = game->addControlEffect(ce);
        game->evaluateLayer2(ges);
        if (moves && (!card->getZone() || card->getZone()->getPlayer() != taker)) {
            game->removeControlEffect(effectId);
            return;
        }

        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = takerId;
        step.cardId = card->getId();
        step.data.insert(QStringLiteral("effectId"), effectId);
        step.data.insert(QStringLiteral("from"), holderId);
        step.data.insert(QStringLiteral("fromCardId"), oldCardId);
        step.data.insert(QStringLiteral("object"), static_cast<qulonglong>(reinterpret_cast<quintptr>(card)));
        step.data.insert(QStringLiteral("zoneChanges"), card->getZoneChanges()); // undo finds this object, not a slot
        step.data.insert(QStringLiteral("moved"), moves);
        step.data.insert(QStringLiteral("reattached"), reattached);
        step.data.insert(QStringLiteral("reattachedChildren"), reattachedChildren);
        step.data.insert(QStringLiteral("wasTapped"), false);
        if (untap && card->getTapped()) {
            mutators::setCardTapped(taker, ges, card, false, true);
            step.data.insert(QStringLiteral("wasTapped"), true);
        }
        // AddKWs$ is always an until-end-of-turn grant (the oracle text of a permanent control change still says
        // "it gains haste until end of turn"), so it does not depend on the control's own duration.
        if (!keywords.isEmpty()) {
            EndOfTurnBuff buff;
            buff.targetPlayerId = takerId;
            buff.targetCardId = card->getId();
            buff.addKeywords = keywords;
            buff.sourceName = sourceName;
            game->addEotBuffs({buff});
            step.data.insert(QStringLiteral("keywords"), keywords);
            step.data.insert(QStringLiteral("source"), sourceName);
        }
        if (moves) {
            noteControl(ges, card, takerId, "gained");
        }
        undoSteps.append(step);
    }

    /// GAINCONTROL-DURATION: the effect lasts while @p source stays on the battlefield (and, as asked, under its
    /// controller and tapped).
    struct WhileSource
    {
        Server_Card *source = nullptr;
        int controllerId = -1;
        bool endOnControlChange = false;
        bool endOnUntap = false;
    };
    /// The card is detached around the move and attached again after it (ReattachEffect).
    void setReattached()
    {
        reattached = true;
    }
    void addReattachedChild(quintptr childAddress)
    {
        reattachedChildren.append(static_cast<qulonglong>(childAddress));
    }
    /// GAINCONTROL-NEXTTURN: due back at the end of @p playerId's next turn rather than this turn.
    void setEndsAtTurnOf(int playerId)
    {
        endsAtPlayerTurn = playerId;
    }
    void setUntilEndOfCombat()
    {
        untilEndOfCombat = true;
    }
    void setWhileSource(const WhileSource &value)
    {
        whileSource = value;
    }

private:
    bool reattached = false;
    QVariantList reattachedChildren;
    int endsAtPlayerTurn = -1;
    bool untilEndOfCombat = false;
    std::optional<WhileSource> whileSource;
    Server_Game *game;
    Server_Player *taker;
    Server_Player *holder;
    Server_Card *card;
    bool untap;
    bool untilEndOfTurn;
    QStringList keywords;
    QString sourceName;
};

/// The ids of the arrows @p player has from @p spell.
QVariantList arrowIdsFrom(const Server_Player *player, const Server_Card *spell)
{
    QVariantList ids;
    for (const Server_Arrow *arrow : player->getArrows()) {
        if (arrow->getStartCard() == spell) {
            ids.append(arrow->getId());
        }
    }
    return ids;
}

/// Hands the arrows @p ids that still start at @p spell from @p from to @p to. Clients keep arrows per player, so each
/// one is deleted for the old player and created for the new one.
void handOverArrows(const QVariantList &ids,
                    const Server_Card *spell,
                    Server_Player *from,
                    Server_Player *to,
                    GameEventStorage &ges)
{
    for (const QVariant &each : ids) {
        const int id = each.toInt();
        const Server_Arrow *held = from->getArrows().value(id, nullptr);
        if (!held || held->getStartCard() != spell) {
            continue; // deleted since
        }
        Event_DeleteArrow gone;
        gone.set_arrow_id(id);
        ges.enqueueGameEvent(gone, from->getPlayerId());
        Server_Arrow *arrow = from->takeArrow(id);
        to->addArrow(arrow);
        Event_CreateArrow made;
        arrow->getInfo(made.mutable_arrow_info());
        ges.enqueueGameEvent(made, to->getPlayerId());
    }
}

/// CONTROL-SPELL (T8-494): moves a spell from one player's stack to another's, in the same global slot and keeping
/// its cast state (the move between stack zones keeps it). A spell's targets are its controller's arrows, so the old
/// controller's arrows go to the new one; an arrow the new controller had already drawn from it was only a pointer and
/// goes the other way, so it doesn't become a target. `Mode$ Exchange` also swaps the source permanent's
/// controller with the spell's in the same step: the permanent goes to the spell's old controller through a control
/// effect (the layer-2 winner that holds it there), so both halves are undone together.
class ControlSpellEffect : public PlannedEffect
{
public:
    ControlSpellEffect(Server_Game *_game,
                       Server_Card *_spell,
                       Server_Player *_from,
                       Server_Player *_to,
                       Server_Card *_exchangeWith = nullptr)
        : game(_game), spell(_spell), from(_from), to(_to), exchangeWith(_exchangeWith)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *fromStack = from->getZones().value(ZoneNames::STACK);
        Server_CardZone *toStack = to->getZones().value(ZoneNames::STACK);
        if (!fromStack || !toStack || fromStack->getCard(spell->getId()) != spell) {
            return;
        }
        int exchangeEffectId = -1;
        if (exchangeWith) {
            // Both halves or neither: the permanent must still be on the taker's battlefield.
            Server_CardZone *table = to->getZones().value(ZoneNames::TABLE);
            if (!table || table->getCard(exchangeWith->getId()) != exchangeWith) {
                return;
            }
            ControlEffect ce;
            ce.subject = exchangeWith;
            ce.subjectZoneChanges = exchangeWith->getZoneChanges();
            ce.timestamp = game->nextTimestamp();
            ce.controllerId = from->getPlayerId();
            ce.kind = ControlEffect::Kind::Resolution;
            ce.baselineControllerId = to->getPlayerId();
            ce.duration = serverrules::Duration::permanent();
            exchangeEffectId = game->addControlEffect(ce);
            game->evaluateLayer2(ges);
            if (!exchangeWith->getZone() || exchangeWith->getZone()->getPlayer() != from) {
                game->removeControlEffect(exchangeEffectId);
                return;
            }
        }
        const int globalIndex = game->globalStackIndexOf(from->getPlayerId(), spell->getId());
        const int stackIndex = qMax(0, int(fromStack->getCards().indexOf(spell)));
        const int oldId = spell->getId();
        CardToMove move;
        move.set_card_id(oldId);
        {
            const Server_AbstractPlayer::CrossOwnerMoves cross(to);
            if (mutators::moveCard(to, ges, fromStack, {&move}, toStack, stackIndex, 0, false) != Response::RespOk) {
                if (exchangeEffectId > 0) {
                    game->removeControlEffect(exchangeEffectId);
                    game->evaluateLayer2(ges);
                }
                return;
            }
        }
        game->setStackSlot(to->getPlayerId(), spell->getId(), globalIndex);
        const QVariantList targets = arrowIdsFrom(from, spell);
        const QVariantList pointers = arrowIdsFrom(to, spell);
        handOverArrows(targets, spell, from, to, ges);
        handOverArrows(pointers, spell, to, from, ges);
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = to->getPlayerId();
        step.cardId = spell->getId();
        step.data.insert(QStringLiteral("controlSpell"), true);
        step.data.insert(QStringLiteral("from"), from->getPlayerId());
        step.data.insert(QStringLiteral("fromCardId"), oldId);
        step.data.insert(QStringLiteral("stackIndex"), stackIndex);
        step.data.insert(QStringLiteral("globalIndex"), globalIndex);
        step.data.insert(QStringLiteral("exchangeEffect"), exchangeEffectId);
        step.data.insert(QStringLiteral("targetArrows"), targets);
        step.data.insert(QStringLiteral("pointerArrows"), pointers);
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    Server_Card *spell;
    Server_Player *from;
    Server_Player *to;
    Server_Card *exchangeWith;
};

class GainControlHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("GainControl"), QStringLiteral("GainControlVariant"), QStringLiteral("ExchangeControl"),
                QStringLiteral("ControlSpell")};
    }

    /// ExchangeControl names two permanents; GainControl acts on its first target only.
    bool multipleTargets() const override
    {
        return true;
    }

    /// EXCHANGE-CONTROL: two permanents swap controllers (CR 701.12). Each half is an ordinary GainControl move, so
    /// the swap shares its move, undo and event path. Both halves are checked here, before anything moves: if either
    /// permanent has left the battlefield, or the two are not controlled by different players (or lack the shared
    /// card type / different controllers the script demands), nothing happens (CR 701.12b).
    QString planExchange(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        const rules::EffectCheck *check = rules::EffectRegistry::instance().find(QStringLiteral("ExchangeControl"));
        if (!check || !check->check || !check->check(link, false).isEmpty()) {
            return QStringLiteral("this exchange of control is done by hand");
        }
        const rules::ControlSpec spec = rules::ControlSpec::parse(link);
        QList<EffectTarget> subjects;
        if (spec.defined == QLatin1String("Self") &&
            (!ctx.sourcePermanent || !ctx.sourcePermanent->getZone() ||
             ctx.sourcePermanent->getZone()->getName() != QLatin1String(ZoneNames::TABLE) ||
             (ctx.isLeaving && ctx.isLeaving(ctx.sourcePermanent)))) {
            return {}; // the source has left the battlefield: nothing is exchanged (CR 701.12a)
        }
        if (!spec.defined.isEmpty()) {
            if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(spec.defined), ctx,
                                                                     ZoneNames::TABLE, subjects);
                !reason.isEmpty()) {
                return reason;
            }
        }
        // A Remembered pair with no ValidTgts$ of its own ignores what an earlier link of the chain targeted.
        if (ctx.targeted && !spec.validTgts.isEmpty()) {
            subjects.append(ctx.targets);
        }
        if (!ctx.caster) {
            return QStringLiteral("this exchange of control is done by hand");
        }
        if (subjects.size() != 2 || !subjects[0].card || !subjects[1].card) {
            return {}; // a target was lost: the exchange doesn't happen
        }
        Server_Card *cards[2] = {subjects[0].card, subjects[1].card};
        Server_Player *holders[2] = {subjects[0].controller, subjects[1].controller};
        for (int i = 0; i < 2; ++i) {
            if (!holders[i] || cards[i]->isOfferedTrigger()) {
                return {};
            }
            Server_CardZone *table = tableOf(holders[i]);
            if (!table || table->getCard(cards[i]->getId()) != cards[i] || (ctx.isLeaving && ctx.isLeaving(cards[i]))) {
                return {}; // no longer a legal target: nothing is exchanged
            }
        }
        if (cards[0] == cards[1] || holders[0] == holders[1]) {
            return {}; // controlled by the same player: swapping changes nothing
        }
        // The shared-type keys compare the two permanents: TargetsWithSameCardType$ (both targets),
        // TargetsWithSharedCardType$ ParentTarget (narrowed by TargetsWithSharedTypes$) and
        // TargetsWithRelatedProperty$ LEPower|LECMC (the target's power / mana value is at most the parent's).
        const bool anySharedType = spec.sameCardType || !spec.sharedCardType.isEmpty() || !spec.sharedTypes.isEmpty();
        rules::CardFacts first;
        rules::CardFacts second;
        if (anySharedType || !spec.relatedProperty.isEmpty()) {
            first = serverrules::factsOf(*ctx.library, cards[0], holders[0] == ctx.caster);
            second = serverrules::factsOf(*ctx.library, cards[1], holders[1] == ctx.caster);
        }
        const auto noExchange = [&](const QString &why) -> QString {
            // RememberExchanged$ still records a known, empty memory when the exchange does not happen, so a later
            // link reading Card.IsRemembered sees no cards rather than an unknown memory.
            if (spec.rememberExchanged && ctx.remembered) {
                ctx.remembered->produced = true;
            }
            if (ctx.game && ctx.caster && ctx.spell) {
                out.effects.append(std::make_shared<ExchangeMismatchNoticeEffect>(ctx.game, ctx.caster->getPlayerId(),
                                                                                  nameOf(ctx.spell), why));
            }
            return {};
        };
        if (anySharedType) {
            static const QStringList kinds = {QStringLiteral("Artifact"),     QStringLiteral("Creature"),
                                              QStringLiteral("Enchantment"),  QStringLiteral("Land"),
                                              QStringLiteral("Planeswalker"), QStringLiteral("Battle"),
                                              QStringLiteral("Kindred"),      QStringLiteral("Tribal")};
            if (!first.typesKnown || !second.typesKnown || first.typesMutable || second.typesMutable) {
                return QStringLiteral("the card types of the permanents are not known; exchange them by hand");
            }
            const QStringList wanted = spec.sharedTypes.isEmpty() ? kinds : spec.sharedTypes;
            bool shared = false;
            for (const QString &kind : wanted) {
                shared = shared || (first.types.contains(kind) && second.types.contains(kind));
            }
            if (!shared) {
                // CR 701.12b: targets that share no named card type: nothing is exchanged.
                return noExchange(QStringLiteral("the permanents do not share a card type"));
            }
        }
        if (!spec.relatedProperty.isEmpty()) {
            if (spec.relatedProperty == QLatin1String("LEPower")) {
                if (!first.powerKnown || !second.powerKnown) {
                    return QStringLiteral("can't compare the permanents' powers; exchange them by hand");
                }
                if (second.power > first.power) {
                    return noExchange(QStringLiteral("the target's power is greater than the parent target's"));
                }
            } else if (!first.cmcKnown || !second.cmcKnown) {
                return QStringLiteral("can't compare the permanents' mana values; exchange them by hand");
            } else if (second.cmc > first.cmc) {
                return noExchange(QStringLiteral("the target's mana value is greater than the parent target's"));
            }
        }
        const QString sourceName = ctx.sourceLabel();
        // An attached Aura / Equipment changes hands with its permanent unattached (CR 303.4e, 301.5d); undo is refused
        // only once the attachments differ from those recorded here, as in the single-card take.
        for (int i = 0; i < 2; ++i) {
            auto effect = std::make_shared<GainControlEffect>(ctx.game, holders[1 - i], holders[i], cards[i], false,
                                                              false, QStringList(), sourceName);
            if (cards[i]->getParentCard()) {
                effect->setReattached();
            }
            for (Server_Card *child : cards[i]->getAttachedCards()) {
                effect->addReattachedChild(reinterpret_cast<quintptr>(child));
            }
            out.effects.append(effect);
        }
        if (spec.rememberExchanged && ctx.remembered) {
            // RememberExchanged$: both permanents that swapped controllers are the chain's Remembered cards.
            ctx.remembered->produced = true;
            for (Server_Card *each : {cards[0], cards[1]}) {
                if (!ctx.remembered->cards.contains(each)) {
                    ctx.remembered->cards.append(each);
                }
            }
        }
        return {};
    }

    /// GAINCONTROL-DIRECTION: every matching permanent goes to the player whose next player (in the chosen direction)
    /// controls it. GAINCONTROL-OWNER: it goes to its owner. All of them are picked from the board as it is now, so
    /// the changes happen as one. For a direction the seats go left (the unreversed turn order), and a
    /// player who has left the game is skipped.
    QString planAll(const rules::ControlSpec &spec, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        if (!ctx.library || !ctx.caster) {
            return QStringLiteral("this change of control is done by hand");
        }
        // W21-8 GAINCONTROL-MASS: `GainControl | AllValid$` (not the Variant): one player takes every match.
        const bool massTake = spec.api == rules::ControlSpec::Api::GainControl;
        // M2-2: `ValidTgts$ Player|Opponent | AllValid$ ...TargetedPlayerCtrl`: the selector reads the targeted player.
        Server_Player *targetedPlayer = nullptr;
        if (massTake && spec.targetsPlayer) {
            targetedPlayer = ctx.targeted && ctx.targets.size() <= 1 ? ctx.targetPlayer : nullptr;
            if (!targetedPlayer || targetedPlayer->getConceded() ||
                (spec.opponentOnly && targetedPlayer == ctx.caster)) {
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {},
                                       QStringLiteral("GainControl"), QStringLiteral("no usable target player"),
                                       QStringLiteral("resolve"));
                return QStringLiteral("this effect needs a player as its target");
            }
        } else if (massTake && (ctx.targets.size() > 0 || ctx.caster->getConceded())) {
            return QStringLiteral("this change of control is done by hand");
        }
        // #2306: when `NewController$` names the player this effect targeted (`TargetedPlayer`, and the same form
        // written `Targeted` or `ParentTarget`), every match goes to that player, not to the caster. Any other
        // single-player NewController$ (ChosenPlayer, SourceController, a Triggered* player ...) is read like the
        // single-card take reads it; one that names nobody here refuses instead of handing the cards to the caster.
        const bool takesToTarget = targetedPlayer && (spec.newController == QLatin1String("TargetedPlayer") ||
                                                      spec.newController == QLatin1String("Targeted") ||
                                                      spec.newController == QLatin1String("ParentTarget"));
        Server_Player *massTaker = takesToTarget ? targetedPlayer : ctx.caster;
        if (massTake && !takesToTarget && spec.newController != QLatin1String("You")) {
            QString why;
            massTaker = newControllerOf(spec.newController, ctx, why);
            if (!massTaker) {
                return why;
            }
        }
        // GAINCONTROL-MASS-DURATION: `LoseControl$ LeavesPlay / LoseControl / Untap` on a mass take lasts while its
        // source stays on the battlefield, so the single-card path's checks are repeated here: the source must be an
        // offered ability or trigger still on the battlefield, under the caster when `LoseControl` asks, and tapped
        // when `Untap` asks (CR 611.2b: a condition already unmet makes the effect do nothing).
        const bool whileSourceDuration = massTake && spec.duration == rules::ControlSpec::Duration::WhileSource;
        Server_Card *whileSourceCard = ctx.sourcePermanent;
        if (whileSourceDuration) {
            if (!ctx.spell || (!ctx.spell->isOfferedAbility() && !ctx.spell->isOfferedTrigger())) {
                return QStringLiteral("this change of control lasts as long as another permanent does; do it by hand");
            }
            if (!whileSourceCard || !whileSourceCard->getZone() ||
                whileSourceCard->getZone()->getName() != QLatin1String(ZoneNames::TABLE) ||
                (ctx.isLeaving && ctx.isLeaving(whileSourceCard))) {
                return {};
            }
            if (spec.loseControlCondition && (!ctx.caster || !whileSourceCard->getZone()->getPlayer() ||
                                              whileSourceCard->getZone()->getPlayer() != ctx.caster)) {
                return {};
            }
            if (spec.untapCondition && !whileSourceCard->getTapped()) {
                return {};
            }
        }
        // Every effect of a while-source mass take ends like the single-card one: with the source leaving, and, as
        // asked, with its controller changing or its untapping.
        const auto applyWhileSource = [&](const std::shared_ptr<GainControlEffect> &effect) {
            if (whileSourceDuration) {
                GainControlEffect::WhileSource duration;
                duration.source = whileSourceCard;
                duration.controllerId = ctx.caster->getPlayerId();
                duration.endOnControlChange = spec.loseControlCondition;
                duration.endOnUntap = spec.untapCondition;
                effect->setWhileSource(duration);
            }
            return effect;
        };
        if (!massTake && !spec.toOwner && !spec.randomPlayer && (!ctx.remembered || !ctx.remembered->chosenRight)) {
            return QStringLiteral("no direction was chosen here; change control by hand");
        }
        const QList<int> seatIds = ctx.game ? ctx.game->liveSeatOrder() : QList<int>();
        if (seatIds.isEmpty()) {
            return QStringLiteral("can't read the seat order; change control by hand");
        }
        QList<Server_Player *> seats;
        seats.reserve(seatIds.size());
        for (int id : seatIds) {
            for (Server_Player *player : ctx.players) {
                if (player && player->getPlayerId() == id) {
                    seats.append(player);
                    break;
                }
            }
        }
        // The taker sits on the side opposite the chosen direction: Left (step +1) takes from the seat before the
        // holder, Right (step -1) from the seat after it (ControlGainVariantEffect). `size - step` is that seat offset.
        int chosenStep = Server_Game::SEAT_STEP_LEFT;
        if (!massTake && !spec.toOwner && !spec.randomPlayer) {
            chosenStep = *ctx.remembered->chosenRight ? Server_Game::SEAT_STEP_RIGHT : Server_Game::SEAT_STEP_LEFT;
        }
        const int towardTaker = massTake || spec.randomPlayer ? 0
                                : !spec.toOwner               ? int(seats.size()) - chosenStep
                                                              : int(seats.size()) - 1;
        // `ChangeController$ Random`: the draw is among the players still in the game.
        QList<Server_Player *> randomSeats;
        for (Server_Player *seat : seats) {
            if (!seat->getConceded()) {
                randomSeats.append(seat);
            }
        }
        if (spec.randomPlayer && (randomSeats.isEmpty() || !rng)) {
            return QStringLiteral("no player can be drawn at random here; change control by hand");
        }
        const QString sourceName = ctx.sourceLabel();
        QList<std::shared_ptr<GainControlEffect>> changes;
        QList<const Server_Card *> changed;
        QList<std::shared_ptr<PlannedEffect>> own; // the taker's own matches: untap / keywords only
        for (int i = 0; i < seats.size() && (massTake || seats.size() > 1); ++i) {
            Server_Player *holder = seats[i];
            Server_CardZone *table = tableOf(holder);
            for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
                if (card->isOfferedTrigger() || !serverrules::exists(card) || (ctx.isLeaving && ctx.isLeaving(card))) {
                    continue;
                }
                const Server_Card *source = ctx.sourcePermanent;
                const bool attachedTo = source && source->getParentCard() == card;
                rules::CardFacts facts =
                    serverrules::factsOf(*ctx.library, card, holder == ctx.caster, card == source, attachedTo, source);
                effectsupport::applySpellChosenType(facts, ctx.remembered); // the type this spell chose
                if (targetedPlayer) {
                    facts.targetPlayerKnown = true;
                    facts.controlledByTarget = holder == targetedPlayer;
                }
                // OWNED-BY: the permanent's owner (its annotation, else the battlefield holder) and the players this
                // resolve names; an id it does not have stays -1, so the property answers Unknown, never No.
                if (Server_Player *owner = effectsupport::cardOwner(ctx.game, card, holder)) {
                    facts.ownerKnown = true;
                    facts.ownerId = owner->getPlayerId();
                    facts.youOwn = owner == ctx.caster;
                }
                facts.ownedBy.chosen = ctx.chosenPlayer ? ctx.chosenPlayer->getPlayerId() : -1;
                facts.ownedBy.targeted = ctx.targetPlayer ? ctx.targetPlayer->getPlayerId() : -1;
                facts.ownedBy.parentTarget =
                    ctx.parentTargetController ? ctx.parentTargetController->getPlayerId() : -1;
                if (ctx.spell && ctx.spell->isOfferedTrigger()) {
                    const TriggerEventRecord &event = ctx.spell->getOfferedEvent();
                    facts.ownedBy.triggered = event.player;
                    facts.ownedBy.triggeredTarget = event.damagedPlayer;
                    facts.ownedBy.triggeredDefender = event.defendingPlayer;
                }
                // `Artifact.ControlledBy TriggeredTarget`: whose battlefield the card is on, read off the offer.
                effectsupport::applyTriggeredTargetFacts(facts, ctx.spell, holder->getPlayerId());
                // COMBAT-REFS: the mass scan judges every battlefield permanent, so its combat relations are filled
                // like the other group scans do (Card.blockingSource for The Wretched's end-of-combat take).
                serverrules::fillCombatRelations(facts, card, source, nullptr, ctx.game->getCombat(), ctx.caster,
                                                 ctx.remembered ? &ctx.remembered->cards : nullptr);
                const rules::Match match = spec.allSelector.matches(facts);
                if (match == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; change control by hand")
                        .arg(nameOf(card), spec.allValid);
                }
                if (match != rules::Match::Yes) {
                    continue;
                }
                Server_Player *taker = massTake ? massTaker
                                       : spec.randomPlayer
                                           ? randomSeats.at(int(rng->rand(0, int(randomSeats.size()) - 1)))
                                           : seats[(i + towardTaker) % seats.size()];
                if (massTake) {
                    if (taker == holder) {
                        // Already the taker's: no change of control, but "untap them" and "they gain haste until end
                        // of turn" still apply to it.
                        const bool untilEot = spec.duration == rules::ControlSpec::Duration::UntilEndOfTurn;
                        if (spec.untap || (untilEot && !spec.addKeywords.isEmpty())) {
                            own.append(applyWhileSource(std::make_shared<GainControlEffect>(
                                ctx.game, taker, holder, card, spec.untap, untilEot, spec.addKeywords, sourceName)));
                        }
                        continue;
                    }
                    bool whileSource = false;
                    bool turnBound = false;
                    if (hasTimedOrWhileSourceResolution(ctx.game, card, &whileSource, &turnBound)) {
                        return QStringLiteral("%1 is already under another change of control; take it by hand")
                            .arg(nameOf(card));
                    }
                } else if (spec.randomPlayer) {
                    if (taker == holder) {
                        continue; // drawn its own controller: nothing changes
                    }
                } else if (spec.toOwner) {
                    // findOwner also objects to attachments, which are handled natively, so only the player is read.
                    findOwner(ctx.game, card, holder, taker);
                    if (!taker || taker->getConceded()) {
                        return QStringLiteral("the owner of %1 is not in the game; change control by hand")
                            .arg(nameOf(card));
                    }
                    if (taker == holder) {
                        continue;
                    }
                }
                auto effect = applyWhileSource(std::make_shared<GainControlEffect>(
                    ctx.game, taker, holder, card, massTake && spec.untap,
                    massTake && spec.duration == rules::ControlSpec::Duration::UntilEndOfTurn,
                    massTake ? spec.addKeywords : QStringList(), sourceName));
                changes.append(effect);
                changed.append(card);
            }
        }
        for (int i = 0; i < changes.size(); ++i) {
            if (changed[i]->getParentCard()) {
                changes[i]->setReattached();
            }
            for (Server_Card *child : changed[i]->getAttachedCards()) {
                changes[i]->addReattachedChild(reinterpret_cast<quintptr>(child));
            }
            out.effects.append(changes[i]);
            if (spec.rememberControlled && ctx.remembered && !ctx.remembered->cards.contains(changed[i])) {
                // RememberControlled$: every permanent whose controller the mass change moved.
                ctx.remembered->produced = true;
                ctx.remembered->cards.append(const_cast<Server_Card *>(changed[i]));
            }
        }
        for (const auto &effect : own) {
            out.effects.append(effect);
        }
        return {};
    }

    /// The zones a card target of this family's links may be in: the battlefield for a control change of a
    /// permanent, the stack for ControlSpell.
    QStringList targetZonesFor(const rules::ScriptAbility &link) const override
    {
        return link.api == QLatin1String("ControlSpell") ? QStringList{QString::fromLatin1(ZoneNames::STACK)}
                                                         : QStringList{QString::fromLatin1(ZoneNames::TABLE)};
    }

    /// CONTROL-SPELL (T8-494): take control of a spell on the stack. The spell is named by the link's target
    /// (`ValidTgts$ ... | TargetType$ Spell`) or by `Defined$` (what an earlier link targeted, the spell a SpellCast
    /// trigger is about, what the resolve remembered), and `NewController$` says who takes it (the caster by
    /// default). `Mode$ Exchange` swaps it with the source permanent instead.
    QString planControlSpell(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        rules::ControlSpellSpec spec;
        if (!rules::ControlSpellSpec::parse(link, spec) || !spec.isSupported()) {
            return QStringLiteral("this control change is done by hand");
        }
        QList<Server_Card *> spells;
        auto addSpell = [&spells](Server_Card *card) {
            if (card && !spells.contains(card)) {
                spells.append(card);
            }
        };
        if (!spec.validTgts.isEmpty()) {
            if (!ctx.targeted || !ctx.targetCard || ctx.targetZone != QLatin1String(ZoneNames::STACK)) {
                return QStringLiteral("draw an arrow from this to the spell on the stack, then resolve");
            }
            addSpell(ctx.targetCard);
        } else if (spec.defined == QLatin1String("TriggeredSpellAbility")) {
            addSpell(ctx.triggeredSpell);
            if (spells.isEmpty()) {
                return QStringLiteral("the spell is no longer on the stack; take control of it by hand");
            }
        } else if (spec.defined == QLatin1String("Targeted")) {
            for (const EffectTarget &each : ctx.targeted ? ctx.targets : ctx.parentTargets) {
                addSpell(each.card);
            }
        } else if (spec.defined == QLatin1String("Remembered")) {
            if (!ctx.remembered) {
                return QStringLiteral("no memory to take a spell from; take control of it by hand");
            }
            if (!ctx.remembered->produced) {
                return QStringLiteral("this effect reads cards remembered by another resolve, which the server does "
                                      "not keep; take control of it by hand");
            }
            for (Server_Card *each : ctx.remembered->cards) {
                addSpell(each);
            }
        } else {
            return QStringLiteral("this control change is done by hand");
        }
        if (spells.isEmpty()) {
            return {}; // nothing named: nothing to take
        }
        for (Server_Card *spell : spells) {
            Server_CardZone *stack = spell->getZone();
            Server_Player *holder = stack ? qobject_cast<Server_Player *>(stack->getPlayer()) : nullptr;
            if (!stack || stack->getName() != QLatin1String(ZoneNames::STACK) ||
                stack->getCard(spell->getId()) != spell || !holder) {
                return QStringLiteral("%1 is no longer on the stack; take control of it by hand").arg(nameOf(spell));
            }
            if (spell == ctx.spell || spell->isOfferedTrigger() || spell->isOfferedAbility()) {
                return QStringLiteral("%1 is not a spell whose controller can change; do it by hand")
                    .arg(nameOf(spell));
            }
            if (ctx.isLeaving && ctx.isLeaving(spell)) {
                return QStringLiteral("%1 is leaving the stack; take control of it by hand").arg(nameOf(spell));
            }
            if (!ctx.caster) {
                return QStringLiteral("this control change is done by hand");
            }
            Server_Player *taker = nullptr;
            if (spec.mode == QLatin1String("Exchange")) {
                // The exchange always gives the spell to the source permanent's controller; a NewController$
                // other than the default would be a second subject.
                if (!rules::isSinglePlayerRef(spec.newController) || spec.newController != QLatin1String("You")) {
                    return QStringLiteral("this exchange is done by hand");
                }
                taker = ctx.caster;
            } else {
                QString why;
                taker = newControllerOf(spec.newController, ctx, why);
                if (!taker) {
                    gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                           why, QStringLiteral("resolve"));
                    return why;
                }
            }
            if (taker == holder) {
                continue; // already theirs: nothing changes
            }
            Server_Card *exchangeWith = nullptr;
            if (spec.mode == QLatin1String("Exchange")) {
                exchangeWith = ctx.sourcePermanent;
                if (!exchangeWith || !exchangeWith->getZone() ||
                    exchangeWith->getZone()->getName() != QLatin1String(ZoneNames::TABLE) ||
                    exchangeWith->getZone()->getPlayer() != taker || (ctx.isLeaving && ctx.isLeaving(exchangeWith))) {
                    return QStringLiteral("the permanent to exchange is not on the battlefield; do it by hand");
                }
                if (exchangeWith == spell) {
                    continue;
                }
            }
            out.effects.append(std::make_shared<ControlSpellEffect>(ctx.game, spell, holder, taker, exchangeWith));
            if (spec.remember || spec.rememberTargets) {
                if (!ctx.remembered) {
                    return QStringLiteral("this effect remembers the spell, which the server does not keep here; "
                                          "take control of it by hand");
                }
                ctx.remembered->produced = true;
                for (Server_Card *each : {spell, exchangeWith}) {
                    if (each && !ctx.remembered->cards.contains(each)) {
                        ctx.remembered->cards.append(each);
                    }
                }
            }
        }
        return {};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("ControlSpell")) {
            return planControlSpell(link, ctx, out);
        }
        if (link.api == QLatin1String("ExchangeControl")) {
            return planExchange(link, ctx, out);
        }
        const rules::EffectCheck *check = rules::EffectRegistry::instance().find(QStringLiteral("GainControl"));
        if (!check || !check->check ||
            !(check->checkWithSvars ? check->checkWithSvars(link, false, ctx.svars) : check->check(link, false))
                 .isEmpty()) {
            return QStringLiteral("this change of control is done by hand");
        }
        const rules::ControlSpec spec = rules::ControlSpec::parse(link, false, ctx.svars);
        if (!spec.allValid.isEmpty()) {
            return planAll(spec, ctx, out);
        }
        if (spec.controllerIsTarget && ctx.targets.size() > 1) {
            return QStringLiteral("this change of control is done by hand");
        }
        QString why;
        // PLAYER-TARGET-GAIN: the targeted player is the new controller; the card is the Defined$ one.
        if (spec.controllerIsTarget && ctx.targets.isEmpty() && spec.targetMin == 0) {
            return {}; // "up to one" with none chosen
        }
        Server_Player *taker = spec.controllerIsTarget ? (ctx.targeted ? ctx.targetPlayer : nullptr)
                                                       : newControllerOf(spec.newController, ctx, why);
        if (spec.controllerIsTarget && (!taker || taker->getConceded())) {
            return QStringLiteral("this effect needs a player as its target");
        }
        if (!taker) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, why,
                                   QStringLiteral("resolve"));
            return why;
        }
        const bool untilNextTurnEnd = spec.duration == rules::ControlSpec::Duration::UntilYourNextTurnEnd;
        const bool untilEndOfTurn = spec.duration == rules::ControlSpec::Duration::UntilEndOfTurn || untilNextTurnEnd;
        const bool untilEndOfCombat = spec.duration == rules::ControlSpec::Duration::UntilEndOfCombat;
        const bool whileSource = spec.duration == rules::ControlSpec::Duration::WhileSource;
        Server_Card *source = ctx.sourcePermanent;
        if (whileSource) {
            // The effect lasts as long as the permanent whose ability this is stays on the battlefield. A spell has no
            // such permanent; an ability whose source is already gone has already ended, so it does nothing.
            if (!ctx.spell || (!ctx.spell->isOfferedAbility() && !ctx.spell->isOfferedTrigger())) {
                return QStringLiteral("this change of control lasts as long as another permanent does; do it by hand");
            }
            if (!source || !source->getZone() || source->getZone()->getName() != QLatin1String(ZoneNames::TABLE) ||
                (ctx.isLeaving && ctx.isLeaving(source))) {
                return {};
            }
            // CR 611.2b: a duration whose condition is already unmet when the effect would begin makes it do
            // nothing. "For as long as you control" needs the ability's controller to control the source now, and
            // "remains tapped" needs the source tapped now.
            if (spec.loseControlCondition &&
                (!ctx.caster || !source->getZone()->getPlayer() || source->getZone()->getPlayer() != ctx.caster)) {
                return {};
            }
            if (spec.untapCondition && !source->getTapped()) {
                return {};
            }
        }
        QList<EffectTarget> subjects;
        if (spec.validTgts.isEmpty() || spec.controllerIsTarget) {
            // TARGETS-NONE-2: Defined$ Self / Targeted / Enchanted / Equipped / Remembered.
            if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(spec.defined), ctx,
                                                                     ZoneNames::TABLE, subjects);
                !reason.isEmpty()) {
                return reason;
            }
        } else {
            if (!ctx.targeted || !ctx.targetCard || !ctx.targetController || ctx.targetZone != ZoneNames::TABLE) {
                return QStringLiteral("this effect needs a permanent as its target");
            }
            subjects = ctx.targets;
            if (subjects.isEmpty()) {
                subjects.append({nullptr, ctx.targetCard, ctx.targetController});
            }
        }
        for (const EffectTarget &subject : subjects) {
            Server_Card *card = subject.card;
            if (!ctx.caster || (ctx.isLeaving && ctx.isLeaving(card))) {
                return QStringLiteral("%1 is leaving the battlefield; take it by hand").arg(nameOf(card));
            }
            if (card->isOfferedTrigger()) {
                return QStringLiteral("%1 is waiting for a trigger; take it by hand").arg(nameOf(card));
            }
            // Until-source effects layer (CR 613.7, the newest live one decides); mixing one with a timed effect on the
            // same permanent stays manual.
            bool entryIsWhileSource = false;
            bool entryTurnBound = false;
            if (subject.controller != taker && subject.controller &&
                hasTimedOrWhileSourceResolution(ctx.game, card, &entryIsWhileSource, &entryTurnBound) &&
                (entryTurnBound || untilNextTurnEnd || untilEndOfCombat ||
                 (whileSource ? !entryIsWhileSource : (untilEndOfTurn && entryIsWhileSource)))) {
                return QStringLiteral("%1 is already under another change of control; take it by hand")
                    .arg(nameOf(card));
            }
            if (whileSource && card == source) {
                return QStringLiteral("%1 would take control of itself; take it by hand").arg(nameOf(card));
            }
            auto effect = std::make_shared<GainControlEffect>(ctx.game, taker, subject.controller, card, spec.untap,
                                                              untilEndOfTurn, spec.addKeywords, ctx.sourceLabel());
            if (untilEndOfCombat) {
                effect->setUntilEndOfCombat(); // dropped by Server_Game::sweepDurations as the combat phase ends
            }
            if (untilNextTurnEnd) {
                if (!ctx.caster) {
                    return QStringLiteral("the player whose turn ends this is not known here; change control by hand");
                }
                effect->setEndsAtTurnOf(ctx.caster->getPlayerId());
            }
            if (whileSource) {
                GainControlEffect::WhileSource duration;
                duration.source = source;
                // "You" is the ability's controller (CR 611.2b checked above that it controls the source now).
                duration.controllerId =
                    ctx.caster ? ctx.caster->getPlayerId() : source->getZone()->getPlayer()->getPlayerId();
                duration.endOnControlChange = spec.loseControlCondition;
                duration.endOnUntap = spec.untapCondition;
                effect->setWhileSource(duration);
            }
            if (subject.controller != taker) {
                // Record existing attachment state so undo rejects only post-resolve attachment changes.
                if (card->getParentCard()) {
                    effect->setReattached();
                }
                for (Server_Card *child : card->getAttachedCards()) {
                    effect->addReattachedChild(reinterpret_cast<quintptr>(child));
                }
            }
            out.effects.append(effect);
            if (spec.rememberControlled && ctx.remembered && !ctx.remembered->cards.contains(card)) {
                // RememberControlled$: the permanent the control change took is the chain's Remembered card.
                ctx.remembered->produced = true;
                ctx.remembered->cards.append(card);
            }
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        if (step.data.value(QStringLiteral("controlSpell")).toBool()) {
            Server_Player *to = findLivePlayer(game, step.playerId);
            Server_CardZone *toStack = to ? to->getZones().value(ZoneNames::STACK) : nullptr;
            if (!toStack || !toStack->getCard(step.cardId)) {
                return QStringLiteral("the spell taken from the stack has left it");
            }
            Server_Player *from = findLivePlayer(game, step.data.value(QStringLiteral("from")).toInt());
            if (!from || !from->getZones().value(ZoneNames::STACK)) {
                return QStringLiteral("the player the spell was taken from has left the game");
            }
            return {};
        }
        const Server_Card *card = stepCard(game, step);
        if (!card) {
            return QStringLiteral("a permanent that was taken is no longer on the battlefield you took it to");
        }
        if (step.data.contains(QStringLiteral("zoneChanges")) &&
            step.data.value(QStringLiteral("zoneChanges")).toInt() != card->getZoneChanges()) {
            return QStringLiteral("%1 left the battlefield and came back since the resolve").arg(nameOf(card));
        }
        if (step.data.value(QStringLiteral("moved")).toBool()) {
            if (!findLivePlayer(game, step.data.value(QStringLiteral("from")).toInt())) {
                return QStringLiteral("the player %1 was taken from has left the game").arg(nameOf(card));
            }
            if (card->getParentCard() && !step.data.value(QStringLiteral("reattached")).toBool()) {
                return QStringLiteral("%1 has been attached since the resolve").arg(nameOf(card));
            }
            const QVariantList knownChildren = step.data.value(QStringLiteral("reattachedChildren")).toList();
            for (const Server_Card *child : card->getAttachedCards()) {
                const qulonglong childAddr = static_cast<qulonglong>(reinterpret_cast<quintptr>(child));
                if (!knownChildren.contains(childAddr)) {
                    return QStringLiteral("another permanent has been attached to %1 since the resolve")
                        .arg(nameOf(card));
                }
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        if (step.data.value(QStringLiteral("controlSpell")).toBool()) {
            const int exchangeEffectId = step.data.value(QStringLiteral("exchangeEffect")).toInt();
            if (exchangeEffectId > 0) {
                // Undo the permanent's exchange first: the control effect held it on the new battlefield.
                game->removeControlEffect(exchangeEffectId);
                game->evaluateLayer2(ges);
            }
            Server_Player *to = findLivePlayer(game, step.playerId);
            Server_Player *from = findLivePlayer(game, step.data.value(QStringLiteral("from")).toInt());
            if (!to || !from) {
                return;
            }
            Server_CardZone *toStack = to->getZones().value(ZoneNames::STACK);
            Server_CardZone *fromStack = from->getZones().value(ZoneNames::STACK);
            Server_Card *card = toStack ? toStack->getCard(step.cardId) : nullptr;
            if (!card || !fromStack) {
                return;
            }
            CardToMove back;
            back.set_card_id(step.cardId);
            const int stackIndex =
                qMin(step.data.value(QStringLiteral("stackIndex")).toInt(), int(fromStack->getCards().size()));
            {
                const Server_AbstractPlayer::CrossOwnerMoves cross(from);
                mutators::moveCard(from, ges, toStack, {&back}, fromStack, stackIndex, 0, false);
            }
            game->setStackSlot(from->getPlayerId(), card->getId(),
                               step.data.value(QStringLiteral("globalIndex")).toInt());
            handOverArrows(step.data.value(QStringLiteral("targetArrows")).toList(), card, to, from, ges);
            handOverArrows(step.data.value(QStringLiteral("pointerArrows")).toList(), card, from, to, ges);
            return;
        }
        Server_Card *card = stepCard(game, step);
        Server_AbstractPlayer *taker = holderOf(card) ? holderOf(card) : findLivePlayer(game, step.playerId);
        const int cardId = card ? card->getId() : step.cardId;
        const QStringList keywords = step.data.value(QStringLiteral("keywords")).toStringList();
        if (!keywords.isEmpty()) {
            EndOfTurnBuff buff;
            buff.targetPlayerId = taker->getPlayerId();
            buff.targetCardId = cardId;
            buff.addKeywords = keywords;
            buff.sourceName = step.data.value(QStringLiteral("source")).toString();
            game->removeEotBuffs({buff});
        }
        if (step.data.value(QStringLiteral("wasTapped")).toBool()) {
            mutators::setCardTapped(taker, ges, cardId, true, false);
        }
        const int effectId = step.data.value(QStringLiteral("effectId")).toInt();
        if (effectId > 0) {
            game->removeControlEffect(effectId);
        }
        game->evaluateLayer2(ges);
        if (step.data.value(QStringLiteral("moved")).toBool() && card && card->getZone() &&
            card->getZone()->getPlayer() && card->getZone()->getPlayer()->getPlayerId() != step.playerId) {
            noteControl(ges, card, card->getZone()->getPlayer()->getPlayerId(), "undone");
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeGainControlHandler()
{
    return std::make_shared<GainControlHandler>();
}

void effecthandlers::returnGainedControl(Server_Game &game)
{
    const QList<serverrules::DurationMoment> ends = game.turnEndMoments();
    if (!game.expireControlEffects(ends)) {
        return;
    }
    if (!game.getAutomateCardEffects()) {
        return;
    }
    GameEventStorage ges;
    if (game.evaluateLayer2(ges, "returned")) {
        game.recomputeStatics(ges);
        game.applyAdvisorySbas(ges);
        ges.sendToGame(&game);
    }
}

void effecthandlers::endGainedControlWhileSource(Server_Game &game, GameEventStorage &ges)
{
    game.evaluateLayer2(ges);
}
