// RingTemptsYou: the resolve side (CR 701.54). The support side is rules/effects/venture.cpp.
//
// The Ring is a per-player emblem token named "The Ring" in the player's command zone, made the first time it tempts
// them (the same pattern as the Venture dungeon). Its "level" counter is the Ring level, 1 to 4; its annotation names
// the Ring-bearer and lists the abilities the level grants. Each tempt raises the level by one (up to 4) and has the
// player choose a creature they control as Ring-bearer: that permanent's `ringBearer` rules flag is set and the
// previous bearer's is cleared (the flag is cleared by any zone change, so a bearer that left is no longer the bearer).
// Then a RingTemptsPlayer event is noted for the player ("whenever the Ring tempts you", offered even with no creature)
// and, when a bearer was chosen, a RingTempts event with the bearer as subject ("whenever you choose a creature as your
// Ring-bearer"). What the levels do to the bearer is derived from the Ring's level counter, never stored on it:
// level 1 makes it legendary and unblockable by greater power (typeGrantsOf, the combat restrictions), levels 2-4 grant
// it triggered abilities (the Ring's built-in face, read by the continuous AddTrigger walk). The annotation repeats
// the text for the players.

#include "../../server_response_containers.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("RingTempts");
const QString kRingName = QStringLiteral("The Ring");
const QString kLevelCounter = QStringLiteral("level");
constexpr int kMaxLevel = 4;

QString ringAnnotation(int level, const QString &bearerName)
{
    QString text = QStringLiteral("Ring level %1. Ring-bearer: %2.").arg(level).arg(bearerName);
    text += QStringLiteral(" Your Ring-bearer is legendary and can't be blocked by creatures with greater power.");
    if (level >= 2) {
        text += QStringLiteral(" Whenever your Ring-bearer attacks, draw a card, then discard a card.");
    }
    if (level >= 3) {
        text += QStringLiteral(" Whenever your Ring-bearer becomes blocked by a creature, that creature's controller "
                               "sacrifices it at end of combat.");
    }
    if (level >= 4) {
        text +=
            QStringLiteral(" Whenever your Ring-bearer deals combat damage to a player, each opponent loses 3 life.");
    }
    return text;
}

Server_Card *findById(Server_CardZone *zone, int id)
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

Server_Card *findRing(Server_CardZone *command)
{
    for (Server_Card *card : command ? command->getCards() : QList<Server_Card *>()) {
        if (card && card->getName() == kRingName && card->getTokenScript().isEmpty()) {
            return card;
        }
    }
    return nullptr;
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

class RingTemptsEffect : public PlannedEffect
{
public:
    RingTemptsEffect(Server_Player *_caster, int _bearerId) : caster(_caster), bearerId(_bearerId)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *command = caster ? caster->getZones().value(ZoneNames::COMMAND) : nullptr;
        Server_CardZone *table = caster ? caster->getZones().value(ZoneNames::TABLE) : nullptr;
        if (!command || !table) {
            return;
        }
        const int playerId = caster->getPlayerId();
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = playerId;

        Server_Card *bearer = findById(table, bearerId);
        const QString bearerName = bearer ? nameOf(bearer) : QStringLiteral("none");
        Server_Card *ring = findRing(command);
        int level = 0;
        if (ring) {
            const int counterId = ring->counterIdForType(kLevelCounter);
            level = counterId >= 0 ? ring->getCounter(counterId) : 0;
            step.data.insert(QStringLiteral("ring"), ring->getId());
            step.data.insert(QStringLiteral("oldAnnotation"), ring->getAnnotation());
        }
        step.data.insert(QStringLiteral("oldLevel"), level);
        const int newLevel = qMin(level + 1, kMaxLevel);
        const QString annotation = ringAnnotation(newLevel, bearerName);
        if (ring) {
            sendAnnotation(ges, playerId, command, ring, annotation);
        } else {
            ring = caster->createTokenCard(command, {kRingName, QString()}, int(command->getCards().size()), 0,
                                           annotation, true, ges, false);
            step.data.insert(QStringLiteral("created"), ring->getId());
        }
        mutators::setCardCounterByType(ges, playerId, command, ring, kLevelCounter, newLevel);

        // One Ring-bearer at a time: the previous one (if it is still a permanent) is no longer it.
        int oldBearer = -1;
        for (Server_Card *card : table->getCards()) {
            if (card && card->isRingBearer() && card != bearer) {
                oldBearer = card->getId();
                card->setRingBearer(false);
            }
        }
        step.data.insert(QStringLiteral("oldBearer"), oldBearer);
        if (bearer) {
            step.data.insert(QStringLiteral("bearerWasSet"), bearer->isRingBearer());
            step.data.insert(QStringLiteral("bearer"), bearer->getId());
            bearer->setRingBearer(true);
            caster->getGame()->noteCardEvent(rules::TriggerSpec::Event::RingTempts, bearer);
        }
        // The bearer's derived level set (legendary, evasion, granted triggers) is cached per card: a new bearer reads
        // it afresh.
        serverrules::invalidateActiveEvalCache(caster->getGame());
        // CR 701.54: the Ring tempts the player whether or not they chose a Ring-bearer.
        caster->getGame()->notePlayerEvent(rules::TriggerSpec::Event::RingTemptsPlayer, playerId);
        undoSteps.append(step);
    }

private:
    Server_Player *caster;
    int bearerId;
};

class RingTemptsHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("RingTemptsYou")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const QString defined = link.param(QStringLiteral("Defined")).trimmed();
        if (!defined.isEmpty() && defined != QLatin1String("You")) {
            return QStringLiteral("the Ring tempting %1 is not automated; do it by hand").arg(defined);
        }
        if (!ctx.caster || !ctx.library) {
            return QStringLiteral("the caster is unavailable");
        }
        Server_CardZone *command = ctx.caster->getZones().value(ZoneNames::COMMAND);
        Server_CardZone *table = ctx.caster->getZones().value(ZoneNames::TABLE);
        if (!command || !table) {
            return QStringLiteral("this game has no command zone; the Ring tempts by hand");
        }
        QList<Server_Card *> creatures;
        for (Server_Card *card : serverrules::permanentsOf(ctx.caster)) {
            if (!card || card->isOfferedTrigger() || (ctx.isLeaving && ctx.isLeaving(card))) {
                continue;
            }
            if (card->getFaceDown()) {
                creatures.append(card); // CR 708.2: a face-down permanent is a 2/2 creature
                continue;
            }
            const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true);
            if (facts.typesKnown && facts.types.contains(QStringLiteral("Creature"))) {
                creatures.append(card);
            }
        }
        int bearerId = -1;
        if (creatures.size() == 1) {
            bearerId = creatures.first()->getId();
        } else if (creatures.size() > 1) {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickCards;
            prompt.responderId = ctx.caster->getPlayerId();
            prompt.min = 1;
            prompt.max = 1;
            prompt.text = QStringLiteral("The Ring tempts you: choose a creature you control as your Ring-bearer");
            for (Server_Card *card : creatures) {
                PromptOption o;
                o.key = QString::number(card->getId());
                o.label = nameOf(card);
                o.playerId = ctx.caster->getPlayerId();
                o.zoneName = ZoneNames::TABLE;
                o.cardId = card->getId();
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {};
            }
            if (keys.size() != 1) {
                return QStringLiteral("that creature is not one of the choices");
            }
            bearerId = keys.first().toInt();
        }
        out.effects.append(std::make_shared<RingTemptsEffect>(ctx.caster, bearerId));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        if (!p || !p->getZones().value(ZoneNames::COMMAND) || !p->getZones().value(ZoneNames::TABLE)) {
            return QStringLiteral("the player the Ring tempted is no longer in the game");
        }
        if (step.data.contains(QStringLiteral("ring")) &&
            !findById(p->getZones().value(ZoneNames::COMMAND), step.data.value(QStringLiteral("ring")).toInt())) {
            return QStringLiteral("the Ring has left the command zone");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        if (!p) {
            return;
        }
        Server_CardZone *command = p->getZones().value(ZoneNames::COMMAND);
        Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
        Server_CardZone *grave = p->getZones().value(ZoneNames::GRAVE);
        if (!command || !table || !grave) {
            return;
        }
        if (Server_Card *bearer = findById(table, step.data.value(QStringLiteral("bearer"), -1).toInt())) {
            bearer->setRingBearer(step.data.value(QStringLiteral("bearerWasSet")).toBool());
        }
        if (Server_Card *old = findById(table, step.data.value(QStringLiteral("oldBearer"), -1).toInt())) {
            old->setRingBearer(true);
        }
        if (step.data.contains(QStringLiteral("created"))) {
            if (Server_Card *made = findById(command, step.data.value(QStringLiteral("created")).toInt())) {
                effectsupport::moveCards(ges, p, command, {made}, grave, 0);
            }
        } else if (Server_Card *ring = findById(command, step.data.value(QStringLiteral("ring"), -1).toInt())) {
            mutators::setCardCounterByType(ges, step.playerId, command, ring, kLevelCounter,
                                           step.data.value(QStringLiteral("oldLevel")).toInt());
            sendAnnotation(ges, step.playerId, command, ring,
                           step.data.value(QStringLiteral("oldAnnotation")).toString());
        }
    }
};

} // namespace

namespace effecthandlers
{

std::shared_ptr<const EffectHandler> makeRingTemptsHandler()
{
    return std::make_shared<RingTemptsHandler>();
}

} // namespace effecthandlers
