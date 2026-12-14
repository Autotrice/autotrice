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
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "gain_control_duration.h"
#include "server_response_containers.h"

#include <QSet>
#include <QVariantList>
#include <QVariantMap>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/control_spec.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/utility/zone_names.h>
#include <algorithm>
#include <optional>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::findOwner;
using effectsupport::moveCards;

namespace
{

const QString kFamily = QStringLiteral("GainControl");
/// The game's return list, kept as a dynamic property so it lives and dies with the game.
const char *kReturnsProperty = "gainControlReturns";

struct ReturnEntry
{
    int holderId = -1; ///< whose battlefield the card is on now
    int cardId = -1;   ///< its id there
    int returnTo = -1; ///< whom it goes back to
    /// How long the effect lasts (D2 DURATION-EFFECTS). EndOfTurn: due back when the turn ends. UntilEndOfPlayerTurn
    /// (GAINCONTROL-NEXTTURN): due back at the end of that player's next turn, a turn later than the one the effect began
    /// in. Permanent with a source (GAINCONTROL-DURATION): due back when the source ends the effect (below). The source
    /// is compared by address only (never dereferenced unless a live battlefield lists that address) and told apart from
    /// a new object by its zone-change count; sourceController is the controller `LoseControl$ LoseControl` makes it
    /// keep (-1: any) and sourceTapped is `LoseControl$ Untap`.
    serverrules::Duration duration;
    QString sourceName; ///< the source's name, which with the zone-change count tells it is the same object
    /// Whether the effect lasts as long as a source permanent does rather than for a time.
    bool whileSource() const
    {
        return duration.tiedToSource();
    }
    /// CR 613.7: earlier until-source effects on the same card that a later one is layered over, oldest first
    /// (each a ReturnEntry map with no layers of its own). The newest live effect decides the controller.
    QVariantList under;
    int baseline = -1; ///< who held the card before any of the layered effects; -1 means returnTo
};

QVariantMap entryToMap(const ReturnEntry &e)
{
    return QVariantMap{{QStringLiteral("holder"), e.holderId},
                       {QStringLiteral("card"), e.cardId},
                       {QStringLiteral("to"), e.returnTo},
                       {QStringLiteral("dur"), serverrules::toVariant(e.duration)},
                       {QStringLiteral("srcName"), e.sourceName},
                       {QStringLiteral("under"), e.under},
                       {QStringLiteral("base"), e.baseline}};
}

ReturnEntry mapToEntry(const QVariantMap &m)
{
    ReturnEntry e;
    e.holderId = m.value(QStringLiteral("holder")).toInt();
    e.cardId = m.value(QStringLiteral("card")).toInt();
    e.returnTo = m.value(QStringLiteral("to")).toInt();
    if (m.contains(QStringLiteral("dur"))) {
        e.duration = serverrules::durationFrom(m.value(QStringLiteral("dur")));
    } else if (!m.value(QStringLiteral("eot"), true).toBool()) {
        // An entry written before durations were recorded: until its source ends the effect.
        e.duration = serverrules::Duration::permanent();
        e.duration.sourceKey = static_cast<quintptr>(m.value(QStringLiteral("src")).toULongLong());
        e.duration.sourceZoneChanges = m.value(QStringLiteral("srcZc")).toInt();
        e.duration.sourceController =
            m.value(QStringLiteral("onCtl")).toBool() ? m.value(QStringLiteral("srcCtl"), -1).toInt() : -1;
        e.duration.sourceTapped = m.value(QStringLiteral("onUntap")).toBool();
    } else if (m.value(QStringLiteral("etp"), -1).toInt() >= 0) {
        e.duration = serverrules::Duration::untilEndOfTurnOf(m.value(QStringLiteral("etp")).toInt(),
                                                             m.value(QStringLiteral("aft")).toInt());
    }
    e.sourceName = m.value(QStringLiteral("srcName")).toString();
    e.under = m.value(QStringLiteral("under")).toList();
    e.baseline = m.value(QStringLiteral("base"), -1).toInt();
    return e;
}

QList<ReturnEntry> loadReturns(const Server_Game *game)
{
    QList<ReturnEntry> list;
    for (const QVariant &v : game->property(kReturnsProperty).toList()) {
        list.append(mapToEntry(v.toMap()));
    }
    return list;
}

void saveReturns(Server_Game *game, const QList<ReturnEntry> &list)
{
    QVariantList out;
    for (const ReturnEntry &e : list) {
        out.append(entryToMap(e));
    }
    game->setProperty(kReturnsProperty, out);
}

/// Removes and returns the entry for the card, if it has one.
std::optional<ReturnEntry> takeEntry(Server_Game *game, int holderId, int cardId)
{
    QList<ReturnEntry> list = loadReturns(game);
    for (int i = 0; i < list.size(); ++i) {
        if (list[i].holderId == holderId && list[i].cardId == cardId) {
            const ReturnEntry entry = list[i];
            list.removeAt(i);
            saveReturns(game, list);
            return entry;
        }
    }
    return std::nullopt;
}

/// Removes the entry for the card, returning whom it was due back to (or -1 when it had none).
int takeReturn(Server_Game *game, int holderId, int cardId)
{
    const std::optional<ReturnEntry> entry = takeEntry(game, holderId, cardId);
    return entry ? entry->returnTo : -1;
}

/// Whether the card has an entry, and whether that entry is an until-source one.
bool hasEntry(const Server_Game *game,
              int holderId,
              int cardId,
              bool *whileSource = nullptr,
              bool *turnBound = nullptr)
{
    for (const ReturnEntry &e : loadReturns(game)) {
        if (e.holderId == holderId && e.cardId == cardId) {
            if (turnBound) {
                *turnBound = e.duration.kind == serverrules::Duration::Kind::UntilEndOfPlayerTurn;
            }
            if (whileSource) {
                *whileSource = e.whileSource();
            }
            return true;
        }
    }
    return false;
}

/// The player who takes the card, or null with @p why set when the script's NewController$ can't be read.
Server_Player *newControllerOf(const rules::ControlSpec &spec, const EffectPlanContext &ctx, QString &why)
{
    const QString &who = spec.newController;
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
    }
    if (!chosen || chosen->getConceded()) {
        why = QStringLiteral("the player who takes control is not known here; change control by hand");
        return nullptr;
    }
    return chosen;
}

void addReturn(Server_Game *game, const ReturnEntry &entry)
{
    QList<ReturnEntry> list = loadReturns(game);
    list.append(entry);
    saveReturns(game, list);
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

/// The permanent at @p address on a live battlefield, and whose it is (a stored address is never read on its own).
Server_Card *onBattlefield(const Server_Game *game, quintptr address, Server_Player **controller = nullptr)
{
    for (const int playerId : game->getPlayers().keys()) {
        Server_Player *player = findLivePlayer(const_cast<Server_Game *>(game), playerId);
        Server_CardZone *zone = tableOf(player);
        for (Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
            if (reinterpret_cast<quintptr>(card) == address) {
                if (controller) {
                    *controller = player;
                }
                return card;
            }
        }
    }
    return nullptr;
}

/// Attaches @p childAddress to @p hostAddress, or detaches it when @p attach is false.
void setAttached(Server_Game *game, GameEventStorage &ges, quintptr childAddress, quintptr hostAddress, bool attach)
{
    Server_Player *childController = nullptr;
    Server_Player *hostController = nullptr;
    Server_Card *child = onBattlefield(game, childAddress, &childController);
    const Server_Card *host = onBattlefield(game, hostAddress, &hostController);
    if (!child || !host) {
        return;
    }
    if (!attach) {
        if (child->getParentCard() == host) {
            childController->unattachCard(ges, child);
        }
        return;
    }
    Command_AttachCard cmd;
    cmd.set_start_zone(ZoneNames::TABLE);
    cmd.set_card_id(child->getId());
    cmd.set_target_player_id(hostController->getPlayerId());
    cmd.set_target_zone(ZoneNames::TABLE);
    cmd.set_target_card_id(host->getId());
    ResponseContainer rc(0);
    childController->cmdAttachCard(cmd, rc, ges);
}

/// GAINCONTROL-DIRECTION: an attached Aura or Equipment cannot be moved between battlefields while attached, yet it
/// stays attached when its controller changes (CR 303.4, 301.5). One of these detaches it before the control moves and
/// a second puts it back after; each records the opposite as its undo.
class ReattachEffect : public PlannedEffect
{
public:
    ReattachEffect(Server_Game *_game, Server_Card *child, Server_Card *host, bool _attach)
        : game(_game), childAddress(reinterpret_cast<quintptr>(child)),
          hostAddress(reinterpret_cast<quintptr>(host)), attach(_attach)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        setAttached(game, ges, childAddress, hostAddress, attach);
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.data.insert(QStringLiteral("child"), static_cast<qulonglong>(childAddress));
        step.data.insert(QStringLiteral("host"), static_cast<qulonglong>(hostAddress));
        step.data.insert(QStringLiteral("attached"), attach);
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    quintptr childAddress;
    quintptr hostAddress;
    bool attach;
};

/// Moves @p card from @p holder's battlefield to @p to's. Returns whether it arrived (its id changed on the way).
bool giveCard(GameEventStorage &ges, Server_Player *holder, Server_Player *to, Server_Card *card)
{
    Server_CardZone *from = tableOf(holder);
    Server_CardZone *target = tableOf(to);
    if (!from || !target || from->getCard(card->getId()) != card) {
        return false;
    }
    moveCards(ges, holder, from, {card}, target, 0);
    return target->getCards().contains(card);
}

/// Like giveCard, but temporarily detaches @p card from any host/children across the zone move and reattaches them.
bool giveCardPreservingAttachments(Server_Game &game,
                                   GameEventStorage &ges,
                                   Server_Player *holder,
                                   Server_Player *to,
                                   Server_Card *card)
{
    Server_Card *host = card->getParentCard();
    const QList<Server_Card *> children = card->getAttachedCards();
    for (Server_Card *child : children) {
        setAttached(&game, ges, reinterpret_cast<quintptr>(child), reinterpret_cast<quintptr>(card), false);
    }
    if (host) {
        setAttached(&game, ges, reinterpret_cast<quintptr>(card), reinterpret_cast<quintptr>(host), false);
    }
    const bool moved = giveCard(ges, holder, to, card);
    if (host && onBattlefield(&game, reinterpret_cast<quintptr>(host))) {
        setAttached(&game, ges, reinterpret_cast<quintptr>(card), reinterpret_cast<quintptr>(host), true);
    }
    for (Server_Card *child : children) {
        if (onBattlefield(&game, reinterpret_cast<quintptr>(child))) {
            setAttached(&game, ges, reinterpret_cast<quintptr>(child), reinterpret_cast<quintptr>(card), true);
        }
    }
    return moved;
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
        const bool moves = holder != taker;
        // An earlier until-end-of-turn gain of this card still due back: both end together, so the card goes
        // back to whoever it was taken from first.
        const std::optional<ReturnEntry> prior = moves ? takeEntry(game, holderId, card->getId()) : std::nullopt;
        const int dueBack = prior && !prior->whileSource() ? prior->returnTo : -1;

        if (moves && !giveCard(ges, holder, taker, card)) {
            if (prior) {
                addReturn(game, *prior);
            }
            return;
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = takerId;
        step.cardId = card->getId();
        step.data.insert(QStringLiteral("from"), holderId);
        step.data.insert(QStringLiteral("zoneChanges"), card->getZoneChanges()); // undo finds this object, not a slot
        step.data.insert(QStringLiteral("moved"), moves);
        step.data.insert(QStringLiteral("reattached"), reattached);
        step.data.insert(QStringLiteral("reattachedChildren"), reattachedChildren);
        step.data.insert(QStringLiteral("dueBack"), dueBack);
        if (prior && prior->whileSource()) {
            // An until-source effect this one replaced (a later permanent gain wins, CR 613.7): undo puts it back.
            step.data.insert(QStringLiteral("prior"), entryToMap(*prior));
        }
        step.data.insert(QStringLiteral("wasTapped"), false);
        if (untap && card->getTapped()) {
            mutators::setCardTapped(taker, ges, card, false, true);
            step.data.insert(QStringLiteral("wasTapped"), true);
        }
        if (untilEndOfTurn) {
            if (moves) {
                ReturnEntry back{takerId, card->getId(), dueBack >= 0 ? dueBack : holderId};
                if (endsAtPlayerTurn >= 0) {
                    back.duration = serverrules::Duration::untilEndOfTurnOf(endsAtPlayerTurn, game->getTurnNumber());
                }
                addReturn(game, back);
            }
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
        }
        if (moves && whileSource) {
            ReturnEntry entry;
            entry.holderId = takerId;
            entry.cardId = card->getId();
            entry.returnTo = holderId;
            entry.duration = serverrules::Duration::permanent();
            entry.duration.sourceKey = reinterpret_cast<quintptr>(whileSource->source);
            entry.duration.sourceZoneChanges = whileSource->source->getZoneChanges();
            entry.duration.sourceController = whileSource->endOnControlChange ? whileSource->controllerId : -1;
            entry.duration.sourceTapped = whileSource->endOnUntap;
            entry.sourceName = whileSource->source->getName();
            entry.baseline = holderId;
            if (prior && prior->whileSource()) {
                // CR 613.7: the earlier effect keeps running underneath; the card goes back to the original holder
                // only when no layer is left.
                entry.under = prior->under;
                ReturnEntry layer = *prior;
                layer.under.clear();
                entry.under.append(entryToMap(layer));
                entry.baseline = prior->baseline >= 0 ? prior->baseline : prior->returnTo;
            }
            addReturn(game, entry);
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
    void setWhileSource(const WhileSource &value)
    {
        whileSource = value;
    }

private:
    bool reattached = false;
    QVariantList reattachedChildren;
    int endsAtPlayerTurn = -1;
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

class GainControlHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("GainControl"), QStringLiteral("GainControlVariant"), QStringLiteral("ExchangeControl")};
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
        if (!spec.defined.isEmpty()) {
            if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(spec.defined), ctx,
                                                                     ZoneNames::TABLE, subjects);
                !reason.isEmpty()) {
                return reason;
            }
        }
        if (ctx.targeted) {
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
            if (!holders[i] || cards[i]->getParentCard() || cards[i]->isOfferedTrigger()) {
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
        if (spec.sameCardType) {
            static const QStringList kinds = {QStringLiteral("Artifact"),     QStringLiteral("Creature"),
                                              QStringLiteral("Enchantment"),  QStringLiteral("Land"),
                                              QStringLiteral("Planeswalker"), QStringLiteral("Battle"),
                                              QStringLiteral("Kindred"),      QStringLiteral("Tribal")};
            const rules::CardFacts first = serverrules::factsOf(*ctx.library, cards[0], holders[0] == ctx.caster);
            const rules::CardFacts second = serverrules::factsOf(*ctx.library, cards[1], holders[1] == ctx.caster);
            if (!first.typesKnown || !second.typesKnown || first.typesMutable || second.typesMutable) {
                return QStringLiteral("the card types of the permanents are not known; exchange them by hand");
            }
            bool shared = false;
            for (const QString &kind : kinds) {
                shared = shared || (first.types.contains(kind) && second.types.contains(kind));
            }
            if (!shared) {
                return {};
            }
        }
        const QString sourceName = ctx.spell ? ctx.spell->getName() : QString();
        out.effects.append(std::make_shared<GainControlEffect>(ctx.game, holders[1], holders[0], cards[0], false, false,
                                                               QStringList(), sourceName));
        out.effects.append(std::make_shared<GainControlEffect>(ctx.game, holders[0], holders[1], cards[1], false, false,
                                                               QStringList(), sourceName));
        return {};
    }

    /// GAINCONTROL-DIRECTION: every matching permanent goes to the player whose next player (in the chosen direction)
    /// controls it. GAINCONTROL-OWNER: it goes to its owner. All of them are picked from the board as it is now, so
    /// the changes happen as one. Seats go left in player id order (the unreversed turn order).
    QString planAll(const rules::ControlSpec &spec, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        if (!ctx.library || !ctx.caster) {
            return QStringLiteral("this change of control is done by hand");
        }
        // W21-8 GAINCONTROL-MASS: `GainControl | AllValid$` (not the Variant): the caster takes every match.
        const bool massTake = spec.api == rules::ControlSpec::Api::GainControl;
        if (massTake && (ctx.targets.size() > 0 || ctx.caster->getConceded())) {
            return QStringLiteral("this change of control is done by hand");
        }
        if (!massTake && !spec.toOwner && (!ctx.remembered || !ctx.remembered->chosenRight)) {
            return QStringLiteral("no direction was chosen here; change control by hand");
        }
        QList<Server_Player *> seats = ctx.players;
        std::sort(seats.begin(), seats.end(),
                  [](const Server_Player *a, const Server_Player *b) { return a->getPlayerId() < b->getPlayerId(); });
        const int towardTaker = massTake                                        ? 0
                                : !spec.toOwner && *ctx.remembered->chosenRight ? 1
                                                                                : int(seats.size()) - 1;
        const QString sourceName = ctx.spell ? ctx.spell->getName() : QString();
        QList<std::shared_ptr<PlannedEffect>> detach, gain, attach;
        QSet<const Server_Card *> moving;
        QList<std::shared_ptr<GainControlEffect>> changes;
        QList<const Server_Card *> changed;
        QList<std::shared_ptr<PlannedEffect>> own; // the caster's own matches: untap / keywords only
        for (int i = 0; i < seats.size() && (massTake || seats.size() > 1); ++i) {
            Server_Player *holder = seats[i];
            Server_CardZone *table = tableOf(holder);
            for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
                if (card->isOfferedTrigger() || !serverrules::exists(card) || (ctx.isLeaving && ctx.isLeaving(card))) {
                    continue;
                }
                const Server_Card *source = ctx.sourcePermanent;
                const bool attachedTo = source && source->getParentCard() == card;
                const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, holder == ctx.caster,
                                                                    card == source, attachedTo, source);
                const rules::Match match = spec.allSelector.matches(facts);
                if (match == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; change control by hand")
                        .arg(nameOf(card), spec.allValid);
                }
                if (match != rules::Match::Yes) {
                    continue;
                }
                Server_Player *taker = massTake ? ctx.caster : seats[(i + towardTaker) % seats.size()];
                if (massTake) {
                    if (taker == holder) {
                        // Already the caster's: no change of control, but "untap them" and "they gain haste until end
                        // of turn" still apply to it. No detach/attach: it doesn't move.
                        const bool untilEot = spec.duration == rules::ControlSpec::Duration::UntilEndOfTurn;
                        if (spec.untap || (untilEot && !spec.addKeywords.isEmpty())) {
                            own.append(std::make_shared<GainControlEffect>(ctx.game, taker, holder, card, spec.untap,
                                                                           untilEot, spec.addKeywords, sourceName));
                        }
                        continue;
                    }
                    bool whileSource = false;
                    bool turnBound = false;
                    if (hasEntry(ctx.game, holder->getPlayerId(), card->getId(), &whileSource, &turnBound)) {
                        return QStringLiteral("%1 is already under another change of control; take it by hand")
                            .arg(nameOf(card));
                    }
                } else if (spec.toOwner) {
                    // findOwner also objects to attachments, which are handled below, so only the player is read.
                    findOwner(ctx.game, card, holder, taker);
                    if (!taker || taker->getConceded()) {
                        return QStringLiteral("the owner of %1 is not in the game; change control by hand")
                            .arg(nameOf(card));
                    }
                    if (taker == holder) {
                        continue;
                    }
                }
                auto effect = std::make_shared<GainControlEffect>(
                    ctx.game, taker, holder, card, massTake && spec.untap,
                    massTake && spec.duration == rules::ControlSpec::Duration::UntilEndOfTurn,
                    massTake ? spec.addKeywords : QStringList(), sourceName);
                moving.insert(card);
                changes.append(effect);
                changed.append(card);
            }
        }
        // Whatever is attached to or by a moving permanent stays attached (the move itself would unattach it).
        for (Server_Player *seat : seats) {
            Server_CardZone *table = tableOf(seat);
            for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
                Server_Card *host = card->getParentCard();
                if (host && (moving.contains(card) || moving.contains(host))) {
                    detach.append(std::make_shared<ReattachEffect>(ctx.game, card, host, false));
                    attach.append(std::make_shared<ReattachEffect>(ctx.game, card, host, true));
                }
            }
        }
        for (int i = 0; i < changes.size(); ++i) {
            if (changed[i]->getParentCard()) {
                changes[i]->setReattached();
            }
            for (Server_Card *child : changed[i]->getAttachedCards()) {
                changes[i]->addReattachedChild(reinterpret_cast<quintptr>(child));
            }
            gain.append(changes[i]);
        }
        for (const auto &effect : detach + gain + attach + own) {
            out.effects.append(effect);
        }
        return {};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("ExchangeControl")) {
            return planExchange(link, ctx, out);
        }
        const rules::EffectCheck *check = rules::EffectRegistry::instance().find(QStringLiteral("GainControl"));
        if (!check || !check->check ||
            !(check->checkWithSvars ? check->checkWithSvars(link, false, ctx.svars) : check->check(link, false))
                 .isEmpty()) {
            return QStringLiteral("this change of control is done by hand");
        }
        const rules::ControlSpec spec = rules::ControlSpec::parse(link);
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
        Server_Player *taker =
            spec.controllerIsTarget ? (ctx.targeted ? ctx.targetPlayer : nullptr) : newControllerOf(spec, ctx, why);
        if (spec.controllerIsTarget && (!taker || taker->getConceded())) {
            return QStringLiteral("this effect needs a player as its target");
        }
        if (!taker) {
            return why;
        }
        const bool untilNextTurnEnd = spec.duration == rules::ControlSpec::Duration::UntilYourNextTurnEnd;
        const bool untilEndOfTurn = spec.duration == rules::ControlSpec::Duration::UntilEndOfTurn || untilNextTurnEnd;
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
        QList<std::shared_ptr<PlannedEffect>> planned, detach, reattach;
        QSet<QPair<Server_Card *, Server_Card *>> reattachEdges;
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
                hasEntry(ctx.game, subject.controller->getPlayerId(), card->getId(), &entryIsWhileSource,
                         &entryTurnBound) &&
                (entryTurnBound || untilNextTurnEnd ||
                 (whileSource ? !entryIsWhileSource : (untilEndOfTurn && entryIsWhileSource)))) {
                return QStringLiteral("%1 is already under another change of control; take it by hand")
                    .arg(nameOf(card));
            }
            if (whileSource && card == source) {
                return QStringLiteral("%1 would take control of itself; take it by hand").arg(nameOf(card));
            }
            auto effect = std::make_shared<GainControlEffect>(ctx.game, taker, subject.controller, card, spec.untap,
                                                              untilEndOfTurn, spec.addKeywords,
                                                              ctx.spell ? ctx.spell->getName() : QString());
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
                // An attached Aura/Equipment being taken, or whatever is attached to the taken permanent, stays
                // attached across the move (CR 303.4, 301.5): detach first, attach again afterwards.
                if (Server_Card *host = card->getParentCard()) {
                    const QPair<Server_Card *, Server_Card *> edge{card, host};
                    if (!reattachEdges.contains(edge)) {
                        reattachEdges.insert(edge);
                        detach.append(std::make_shared<ReattachEffect>(ctx.game, card, host, false));
                        reattach.append(std::make_shared<ReattachEffect>(ctx.game, card, host, true));
                    }
                    effect->setReattached();
                }
                for (Server_Card *child : card->getAttachedCards()) {
                    const QPair<Server_Card *, Server_Card *> edge{child, card};
                    if (!reattachEdges.contains(edge)) {
                        reattachEdges.insert(edge);
                        detach.append(std::make_shared<ReattachEffect>(ctx.game, child, card, false));
                        reattach.append(std::make_shared<ReattachEffect>(ctx.game, child, card, true));
                    }
                    effect->addReattachedChild(reinterpret_cast<quintptr>(child));
                }
            }
            planned.append(effect);
        }
        for (const auto &effect : detach + planned + reattach) {
            out.effects.append(effect);
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        if (step.data.contains(QStringLiteral("child"))) {
            const Server_Card *child =
                onBattlefield(game, step.data.value(QStringLiteral("child")).toULongLong());
            const Server_Card *host = onBattlefield(game, step.data.value(QStringLiteral("host")).toULongLong());
            if (step.data.value(QStringLiteral("attached")).toBool() &&
                (!child || !host || child->getParentCard() != host)) {
                return QStringLiteral("an attachment has changed since the resolve");
            }
            return {};
        }
        Server_Player *taker = findLivePlayer(game, step.playerId);
        const Server_Card *card = tableOf(taker) ? tableOf(taker)->getCard(step.cardId) : nullptr;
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
                    return QStringLiteral("another permanent has been attached to %1 since the resolve").arg(nameOf(card));
                }
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        if (step.data.contains(QStringLiteral("child"))) {
            setAttached(game, ges, step.data.value(QStringLiteral("child")).toULongLong(),
                        step.data.value(QStringLiteral("host")).toULongLong(),
                        !step.data.value(QStringLiteral("attached")).toBool());
            return;
        }
        Server_Player *taker = findLivePlayer(game, step.playerId);
        Server_Card *card = tableOf(taker)->getCard(step.cardId);
        const QStringList keywords = step.data.value(QStringLiteral("keywords")).toStringList();
        if (!keywords.isEmpty()) {
            EndOfTurnBuff buff;
            buff.targetPlayerId = step.playerId;
            buff.targetCardId = step.cardId;
            buff.addKeywords = keywords;
            buff.sourceName = step.data.value(QStringLiteral("source")).toString();
            game->removeEotBuffs({buff});
        }
        if (step.data.value(QStringLiteral("wasTapped")).toBool()) {
            mutators::setCardTapped(taker, ges, step.cardId, true, false);
        }
        if (!step.data.value(QStringLiteral("moved")).toBool()) {
            return;
        }
        takeReturn(game, step.playerId, step.cardId);
        const int fromId = step.data.value(QStringLiteral("from")).toInt();
        Server_Player *from = findLivePlayer(game, fromId);
        if (giveCard(ges, taker, from, card)) {
            const int dueBack = step.data.value(QStringLiteral("dueBack")).toInt();
            if (dueBack >= 0) {
                addReturn(game, {fromId, card->getId(), dueBack});
            } else if (step.data.contains(QStringLiteral("prior"))) {
                ReturnEntry prior = mapToEntry(step.data.value(QStringLiteral("prior")).toMap());
                prior.holderId = fromId;
                prior.cardId = card->getId();
                addReturn(game, prior);
            }
            noteControl(ges, card, fromId, "undone");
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
    QList<ReturnEntry> due;
    QList<ReturnEntry> kept; // until-source entries wait for their source, not the turn
    const QList<serverrules::DurationMoment> ends = game.turnEndMoments();
    for (const ReturnEntry &entry : loadReturns(&game)) {
        // The turn hooks run after the active player changed: the moments say which turns ended (D2 DURATION-EFFECTS).
        const bool turnDue = std::any_of(ends.begin(), ends.end(), [&entry](const serverrules::DurationMoment &moment) {
            return serverrules::expiredAt(entry.duration, moment);
        });
        (turnDue ? due : kept).append(entry);
    }
    saveReturns(&game, kept);
    if (due.isEmpty()) {
        return;
    }
    if (!game.getAutomateCardEffects()) {
        return;
    }
    GameEventStorage ges;
    bool moved = false;
    for (const ReturnEntry &entry : due) {
        Server_Player *holder = findLivePlayer(&game, entry.holderId);
        Server_Player *to = findLivePlayer(&game, entry.returnTo);
        Server_CardZone *table = tableOf(holder);
        Server_Card *card = table ? table->getCard(entry.cardId) : nullptr;
        if (!card || !to || holder == to) {
            continue; // it left, moved again by hand, or nobody is left to give it to
        }
        if (giveCardPreservingAttachments(game, ges, holder, to, card)) {
            noteControl(ges, card, entry.returnTo, "returned");
            moved = true;
        }
    }
    if (moved) {
        game.recomputeStatics(ges);
        game.applyAdvisorySbas(ges);
        ges.sendToGame(&game);
    }
}

namespace
{
/// Whether an until-source entry's effect is over: its source left, changed hands, or untapped, as asked.
bool whileSourceEnded(Server_Game &game, const ReturnEntry &entry)
{
    // The source: found by address among the live battlefields (a stored address is never read on its own).
    const Server_Card *source = nullptr;
    Server_Player *sourceController = nullptr;
    for (const int playerId : game.getPlayers().keys()) {
        Server_Player *player = findLivePlayer(&game, playerId);
        Server_CardZone *zone = tableOf(player);
        for (Server_Card *candidate : zone ? zone->getCards() : QList<Server_Card *>()) {
            if (reinterpret_cast<quintptr>(candidate) == entry.duration.sourceKey) {
                source = candidate;
                sourceController = player;
            }
        }
    }
    const bool sameObject = source && source->getZoneChanges() == entry.duration.sourceZoneChanges &&
                            source->getName() == entry.sourceName && sourceController &&
                            !sourceController->getConceded();
    return !sameObject ||
           (entry.duration.sourceController >= 0 &&
            sourceController->getPlayerId() != entry.duration.sourceController) ||
           (entry.duration.sourceTapped && !source->getTapped());
}
} // namespace

void effecthandlers::endGainedControlWhileSource(Server_Game &game, GameEventStorage &ges)
{
    // Giving a card back must not re-enter through the statics recompute. The guard is per game: games on other
    // server threads run their own checks.
    static const char *const kRunningProperty = "gainControlWhileSourceRunning";
    const QList<ReturnEntry> all = loadReturns(&game);
    bool any = false;
    for (const ReturnEntry &entry : all) {
        any = any || entry.whileSource();
    }
    if (!any || game.property(kRunningProperty).toBool()) {
        return;
    }
    game.setProperty(kRunningProperty, true);
    QList<ReturnEntry> kept;
    for (const ReturnEntry &entry : all) {
        if (!entry.whileSource()) {
            kept.append(entry);
            continue;
        }
        Server_Player *holder = findLivePlayer(&game, entry.holderId);
        Server_CardZone *table = tableOf(holder);
        Server_Card *card = table ? table->getCard(entry.cardId) : nullptr;
        if (!card) {
            continue; // it left, or was moved by hand: nothing to give back
        }
        ReturnEntry top = entry;
        // Layers whose own effect has ended drop out without moving anything (the card stays with the newer one).
        QVariantList live;
        for (const QVariant &layerValue : top.under) {
            if (!whileSourceEnded(game, mapToEntry(layerValue.toMap()))) {
                live.append(layerValue);
            }
        }
        top.under = live;
        const int base = top.baseline >= 0 ? top.baseline : top.returnTo;
        const int dest = live.isEmpty() ? base : mapToEntry(live.last().toMap()).holderId;
        top.returnTo = dest;
        if (!whileSourceEnded(game, top)) {
            kept.append(top);
            continue;
        }
        Server_Player *to = findLivePlayer(&game, dest);
        if (!to || to == holder) {
            continue;
        }
        if (giveCardPreservingAttachments(game, ges, holder, to, card)) {
            noteControl(ges, card, dest, "returned");
            if (!live.isEmpty()) {
                // The newest layer under it takes over from here.
                ReturnEntry next = mapToEntry(live.last().toMap());
                live.removeLast();
                next.under = live;
                next.baseline = base;
                next.holderId = dest;
                next.cardId = card->getId();
                kept.append(next);
            }
        }
    }
    saveReturns(&game, kept);
    game.setProperty(kRunningProperty, QVariant());
}
