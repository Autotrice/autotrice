// Designations: Venture, TakeInitiative and BecomeMonarch, the resolve side. Initiative and Monarch are both player
// designations, and taking the Initiative ventures into Undercity, so the three live together. The support side of
// Venture is libcockatrice/rules/effects/venture.cpp.
//
// Venture into the dungeon (309.5, 701.49): with no dungeon in the caster's command zone the caster picks one of the
// dungeon token scripts and enters its first room; otherwise the dungeon's marker moves to the next room (a pick when
// the room branches). A dungeon whose bottom room was already reached is removed and a new one is entered. Entering a
// room puts that room's ability on the stack as a trigger token (rules::kImmediateTriggerOffer) that runs the room's
// SVar. The dungeon is a token in the command zone; its room is the "room" counter (1-based, in K:Dungeon order) and
// its annotation names the room.

#include "../../server.h"
#include "../../server_response_containers.h"
#include "../../server_room.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_cant_actions.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_granted_abilities.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <QMap>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_player_properties_changed.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/panharmonicon_static.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/utility/zone_names.h>
#include <utility>

using effecthandlers::findLivePlayer;

namespace
{

const QString kFamily = QStringLiteral("Designation");
const QString kRoomCounter = QStringLiteral("room");

/// A dungeon token script: its rooms (SVar names, in K:Dungeon order), their names and where each leads.
struct DungeonSpec
{
    QString key;
    QString name;
    bool isUndercity = false;
    bool restricted = false;
    QStringList rooms;
    QMap<QString, QString> roomNames;
    QMap<QString, QString> roomDescriptions;
    QMap<QString, QStringList> nextRooms;
};

/// Parses the dungeon token script @p key. False when it is not a dungeon, or when @p allowRestricted is false and
/// the dungeon carries a "can't enter this dungeon" restriction (Undercity is entered only via Undercity / Initiative).
bool parseDungeon(const rules::CardScriptLibrary &library,
                  const QString &key,
                  DungeonSpec &out,
                  bool allowRestricted = false)
{
    const auto script = library.findToken(key);
    if (!script || script->faces.isEmpty()) {
        return false;
    }
    const rules::CardFace &face = script->faces.first();
    const QStringList types = face.types.split(' ', Qt::SkipEmptyParts);
    if (!types.contains(QStringLiteral("Dungeon"))) {
        return false;
    }
    QString list;
    bool restricted = false;
    for (QString keyword : face.keywords) {
        if (keyword.startsWith(QLatin1String("K:"))) {
            keyword = keyword.mid(2);
        }
        if (keyword.startsWith(QLatin1String("Dungeon:"))) {
            list = keyword.mid(8);
        } else if (keyword.contains(QLatin1String("can't enter this dungeon"))) {
            restricted = true;
            if (!allowRestricted) {
                return false;
            }
        }
    }
    DungeonSpec spec;
    spec.key = key;
    spec.name = face.name;
    spec.isUndercity = types.contains(QStringLiteral("Undercity"));
    spec.restricted = restricted;
    for (const QString &raw : list.split(',', Qt::SkipEmptyParts)) {
        const QString room = raw.trimmed();
        if (!face.svars.contains(room)) {
            return false;
        }
        const rules::ScriptAbility ability = rules::ScriptAbility::parse(face.svars.value(room));
        spec.rooms.append(room);
        const QString roomName = ability.param(QStringLiteral("RoomName")).trimmed();
        spec.roomNames.insert(room, roomName.isEmpty() ? room : roomName);
        spec.roomDescriptions.insert(room, ability.param(QStringLiteral("SpellDescription")).trimmed());
        QStringList next;
        for (const QString &n : ability.param(QStringLiteral("NextRoom")).split(',', Qt::SkipEmptyParts)) {
            next.append(n.trimmed());
        }
        spec.nextRooms.insert(room, next);
    }
    if (spec.rooms.isEmpty()) {
        return false;
    }
    for (const QStringList &next : std::as_const(spec.nextRooms)) {
        for (const QString &n : next) {
            if (!spec.rooms.contains(n)) {
                return false;
            }
        }
    }
    out = spec;
    return true;
}

QString roomAnnotation(const DungeonSpec &spec, const QString &room)
{
    return QStringLiteral("Room: %1").arg(spec.roomNames.value(room));
}

Server_Card *findCard(Server_CardZone *zone, int id)
{
    if (!zone) {
        return nullptr;
    }
    for (Server_Card *card : zone->getCards()) {
        if (card && card->getId() == id) {
            return card;
        }
    }
    return nullptr;
}

void emitCompletedDungeons(Server_Player *player, GameEventStorage &ges)
{
    if (!player) {
        return;
    }
    Event_PlayerPropertiesChanged event;
    auto *properties = event.mutable_player_properties();
    const QStringList &done = player->getCompletedDungeons();
    properties->set_dungeons_completed_count(static_cast<unsigned int>(done.size()));
    for (const QString &name : done) {
        properties->add_completed_dungeons(name.toStdString());
    }
    ges.enqueueGameEvent(event, player->getPlayerId());
}

/// A dungeon completion is a player event: the DungeonCompleted triggers watching for it are offered with the
/// command's other events, once per completion. Noted after the dungeon left and the completed list got the name,
/// so they see the new state.
void noteDungeonCompleted(Server_Game *game, Server_Player *player)
{
    if (game && player) {
        game->notePlayerEvent(rules::TriggerSpec::Event::DungeonCompleted, player->getPlayerId());
    }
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

/// Panharmonicon-style `ValidMode$ RoomEntered` statics (Hama Pashar, Ruin Seeker): how many of them cover the room
/// ability of @p dungeon, each making the ability trigger one more time. ValidCard$ is judged against the dungeon, as
/// seen by the static's controller.
int roomEnteredDoublers(Server_Game *game, const Server_Player *caster, const Server_Card *dungeon)
{
    Server_Room *room = game ? game->getRoom() : nullptr;
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (!library || !dungeon || !game->getAutomateCardEffects()) {
        return 0;
    }
    const StaticGrants grants(game, *library, false, false, false, true);
    int count = 0;
    auto read = [&](const rules::ScriptAbility &line, const Server_Player *controller) {
        const rules::PanharmoniconStatic st = rules::PanharmoniconStatic::parse(line);
        if (!st.isSupported() || st.disable || st.cause != rules::PanharmoniconStatic::Cause::Room ||
            st.condition.conditional || st.watcherRemembered || !st.modes.contains(QStringLiteral("RoomEntered"))) {
            return;
        }
        const rules::CardFacts facts =
            serverrules::factsOf(*library, dungeon, controller->getPlayerId() == caster->getPlayerId());
        if (st.validCard.matches(facts) == rules::Match::Yes) {
            ++count;
        }
    };
    for (Server_Player *controller : serverrules::livePlayers(game)) {
        for (const Server_Card *host : serverrules::permanentsOf(controller)) {
            if (host->getFaceDown()) {
                continue;
            }
            if (const rules::CardFace *face = serverrules::faceOf(*library, host)) {
                for (const rules::ScriptAbility &line : face->statics) {
                    read(line, controller);
                }
            }
            if (!grants.empty()) {
                for (const GrantedStatic &granted : grants.of(host)) {
                    if (!granted.uncertain) {
                        read(granted.ability, controller);
                    }
                }
            }
        }
    }
    return count;
}

class VentureEffect : public PlannedEffect
{
public:
    VentureEffect(Server_Player *_caster, DungeonSpec _spec, int _existingId, int _completedId, QString _room)
        : caster(_caster), spec(std::move(_spec)), existingId(_existingId), completedId(_completedId),
          room(std::move(_room))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *command = caster ? caster->getZones().value(ZoneNames::COMMAND) : nullptr;
        Server_CardZone *stack = caster ? caster->getZones().value(ZoneNames::STACK) : nullptr;
        Server_CardZone *grave = caster ? caster->getZones().value(ZoneNames::GRAVE) : nullptr;
        if (!command || !stack || !grave) {
            return;
        }
        const int playerId = caster->getPlayerId();
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = playerId;

        // A completed dungeon leaves the command zone as the next one is entered (309.7 is applied late here).
        if (Server_Card *done = findCard(command, completedId)) {
            const int doneCounter = done->counterIdForType(kRoomCounter);
            step.data.insert(QStringLiteral("doneRoom"), doneCounter >= 0 ? done->getCounter(doneCounter) : 0);
            step.data.insert(QStringLiteral("completedDungeon"), done->getName());
            step.leftBattlefield.append(effectsupport::snapshotCard(done, playerId, playerId));
            effectsupport::moveCards(ges, caster, command, {done}, grave, 0);
            caster->addCompletedDungeon(done->getName());
            emitCompletedDungeons(caster, ges);
            noteDungeonCompleted(caster->getGame(), caster);
        }

        const int roomIndex = int(spec.rooms.indexOf(room)) + 1;
        const QString annotation = roomAnnotation(spec, room);
        Server_Card *dungeon = findCard(command, existingId);
        if (dungeon) {
            step.data.insert(QStringLiteral("dungeon"), dungeon->getId());
            const int counterId = dungeon->counterIdForType(kRoomCounter);
            step.data.insert(QStringLiteral("oldRoom"), counterId >= 0 ? dungeon->getCounter(counterId) : 0);
            step.data.insert(QStringLiteral("oldAnnotation"), dungeon->getAnnotation());
            sendAnnotation(ges, playerId, command, dungeon, annotation);
        } else {
            dungeon = caster->createTokenCard(command, {spec.name, QString()}, int(command->getCards().size()), 0,
                                              annotation, true, ges, false);
            dungeon->setTokenScript(spec.key);
            step.data.insert(QStringLiteral("created"), dungeon->getId());
        }
        mutators::setCardCounterByType(ges, playerId, command, dungeon, kRoomCounter, roomIndex);

        // The room's ability triggers (309.4c): a trigger token whose effect is the room's SVar, once more for each
        // `Mode$ Panharmonicon | ValidMode$ RoomEntered` static covering the dungeon.
        const int offers = 1 + roomEnteredDoublers(caster->getGame(), caster, dungeon);
        QVariantList extraOffers;
        Server_Card *offer = nullptr;
        for (int i = 0; i < offers; ++i) {
            Server_Card *made = caster->createTokenCard(
                stack, {spec.name, QString()}, int(stack->getCards().size()), 0,
                QStringLiteral("Room: %1. Resolve it, or move it away to decline.").arg(spec.roomNames.value(room)),
                true, ges, false, QString(), QString(), AbilityTokenMark{nullptr, -1, rules::kImmediateTriggerOffer});
            made->setTokenScript(spec.key);
            made->setOfferedTriggerSvar(room);

            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::TRIGGER_OFFERED);
            notice.set_card_id(made->getId());
            notice.set_card_name(spec.name.toStdString());
            ges.enqueueGameEvent(notice, playerId);
            if (i == 0) {
                offer = made;
            } else {
                extraOffers.append(made->getId());
            }
        }
        if (!extraOffers.isEmpty()) {
            step.data.insert(QStringLiteral("extraOffers"), extraOffers);
        }

        step.cardId = offer->getId();
        undoSteps.append(step);
    }

private:
    Server_Player *caster;
    DungeonSpec spec;
    int existingId;
    int completedId;
    QString room;
};

bool findUndercityDungeon(const rules::CardScriptLibrary &library, DungeonSpec &out)
{
    QStringList keys = library.tokenKeysWithType(QStringLiteral("Undercity"));
    keys.sort();
    for (const QString &key : keys) {
        DungeonSpec d;
        if (parseDungeon(library, key, d, /*allowRestricted=*/true) && d.isUndercity) {
            out = d;
            return true;
        }
    }
    return false;
}

/// BecomeMonarch: @p holder becomes the monarch unless a CantBecomeMonarch static names them (the designation then
/// stays where it is). Mode$ BecomeMonarch triggers see the new monarch (P5d).
class BecomeMonarchEffect : public PlannedEffect
{
public:
    BecomeMonarchEffect(Server_Game *_game, Server_Player *_holder) : game(_game), holder(_holder)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (!game || !holder || !serverrules::canBecomeMonarch(holder)) {
            return;
        }
        const int previous = game->getDesignationHolder(Command_SetDesignation::MONARCH);
        if (previous == holder->getPlayerId()) {
            return;
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Designation;
        undoStep.playerId = holder->getPlayerId();
        undoStep.designation = int(Command_SetDesignation::MONARCH);
        undoStep.previousHolder = previous;
        game->setDesignationHolder(Command_SetDesignation::MONARCH, holder->getPlayerId(), ges);
        game->notePlayerEvent(rules::TriggerSpec::Event::BecomeMonarch, holder->getPlayerId());
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    Server_Player *holder;
};

class TakeInitiativeEffect : public PlannedEffect
{
public:
    TakeInitiativeEffect(Server_Game *_game, Server_Player *_holder) : game(_game), holder(_holder)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (!game || !holder) {
            return;
        }
        const int previous = game->getDesignationHolder(Command_SetDesignation::INITIATIVE);
        if (previous == holder->getPlayerId()) {
            return;
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Designation;
        undoStep.playerId = holder->getPlayerId();
        undoStep.designation = int(Command_SetDesignation::INITIATIVE);
        undoStep.previousHolder = previous;
        game->setDesignationHolder(Command_SetDesignation::INITIATIVE, holder->getPlayerId(), ges);
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    Server_Player *holder;
};

QString planVentureFor(Server_Player *venturer, const EffectPlanContext &ctx, bool undercity, EffectPlan &out)
{
    if (!venturer || !ctx.library) {
        return QStringLiteral("the caster is unavailable");
    }
    Server_CardZone *command = venturer->getZones().value(ZoneNames::COMMAND);
    if (!command || !venturer->getZones().value(ZoneNames::STACK)) {
        return QStringLiteral("this game has no command zone; venture by hand");
    }

    Server_Card *current = nullptr;
    DungeonSpec spec;
    for (Server_Card *card : command->getCards()) {
        if (card && !card->getTokenScript().isEmpty() &&
            parseDungeon(*ctx.library, card->getTokenScript(), spec, /*allowRestricted=*/true)) {
            current = card;
            break;
        }
    }

    int completedId = -1;
    if (current) {
        const int counterId = current->counterIdForType(kRoomCounter);
        const int roomIndex = counterId >= 0 ? current->getCounter(counterId) : 0;
        if (roomIndex < 1 || roomIndex > spec.rooms.size()) {
            return QStringLiteral("%1 has no room marker the server can read; venture by hand").arg(spec.name);
        }
        const QStringList next = spec.nextRooms.value(spec.rooms.at(roomIndex - 1));
        if (next.size() == 1) {
            out.effects.append(std::make_shared<VentureEffect>(venturer, spec, current->getId(), -1, next.first()));
            return {};
        }
        if (next.size() > 1) {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickMode;
            prompt.responderId = venturer->getPlayerId();
            prompt.min = 1;
            prompt.max = 1;
            prompt.text = QStringLiteral("Venture: choose the next room of %1").arg(spec.name);
            for (const QString &room : next) {
                PromptOption o;
                o.key = room;
                const QString name = spec.roomNames.value(room);
                const QString desc = spec.roomDescriptions.value(room);
                o.label = desc.isEmpty() ? name : QStringLiteral("%1 \u2014 %2").arg(name, desc);
                o.group = QStringLiteral("dungeon:%1").arg(spec.key);
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {};
            }
            if (keys.size() != 1 || !next.contains(keys.first())) {
                return QStringLiteral("that room is not one of the choices");
            }
            out.effects.append(std::make_shared<VentureEffect>(venturer, spec, current->getId(), -1, keys.first()));
            return {};
        }
        // The bottom room was reached: the dungeon is completed and a new one is entered.
        completedId = current->getId();
    }

    if (undercity) {
        DungeonSpec entered;
        if (!findUndercityDungeon(*ctx.library, entered)) {
            return QStringLiteral("no Undercity script is available; venture by hand");
        }
        out.effects.append(std::make_shared<VentureEffect>(venturer, entered, -1, completedId, entered.rooms.first()));
        return {};
    }

    QList<DungeonSpec> dungeons;
    QStringList keysList = ctx.library->tokenKeysWithType(QStringLiteral("Dungeon"));
    keysList.sort();
    for (const QString &key : keysList) {
        DungeonSpec d;
        if (parseDungeon(*ctx.library, key, d, /*allowRestricted=*/false)) {
            dungeons.append(d);
        }
    }
    if (dungeons.isEmpty()) {
        return QStringLiteral("no dungeon scripts are available; venture by hand");
    }
    int chosen = 0;
    if (dungeons.size() > 1) {
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickMode;
        prompt.responderId = venturer->getPlayerId();
        prompt.min = 1;
        prompt.max = 1;
        prompt.text = QStringLiteral("Venture into the dungeon: choose a dungeon");
        for (const DungeonSpec &d : dungeons) {
            PromptOption o;
            o.key = d.key;
            o.label = d.name;
            prompt.options.append(o);
        }
        QStringList keys;
        if (!ctx.ask(prompt, keys)) {
            return {};
        }
        chosen = -1;
        for (int i = 0; i < dungeons.size(); ++i) {
            if (keys.size() == 1 && dungeons.at(i).key == keys.first()) {
                chosen = i;
            }
        }
        if (chosen < 0) {
            return QStringLiteral("that dungeon is not one of the choices");
        }
    }
    const DungeonSpec &entered = dungeons.at(chosen);
    out.effects.append(std::make_shared<VentureEffect>(venturer, entered, -1, completedId, entered.rooms.first()));
    return {};
}

class DesignationHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Venture"), QStringLiteral("TakeInitiative"), QStringLiteral("BecomeMonarch")};
    }

    bool handles(const rules::ScriptAbility &) const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const QString defined = link.param(QStringLiteral("Defined")).trimmed();
        if (!ctx.caster) {
            return QStringLiteral("the caster is unavailable");
        }
        if (link.api == QLatin1String("BecomeMonarch")) {
            // S1b: `ValidTgts$ Player|Opponent`: the targeted player, not the caster, becomes the monarch.
            QList<Server_Player *> holders;
            if (const QString why = definedresolver::affectedPlayers(link, ctx, holders); !why.isEmpty()) {
                return why;
            }
            if (holders.size() != 1 || !holders.first()) {
                return QStringLiteral("BecomeMonarch must name exactly one player; resolve it by hand");
            }
            out.effects.append(std::make_shared<BecomeMonarchEffect>(ctx.game, holders.first()));
            return {};
        }
        if (link.api == QLatin1String("TakeInitiative")) {
            QList<Server_Player *> holders;
            if (defined == QLatin1String("Targeted") || (link.has(QStringLiteral("ValidTgts")) && defined.isEmpty())) {
                if (!ctx.targetPlayer) {
                    return QStringLiteral("TakeInitiative must target a player; resolve it by hand");
                }
                holders.append(ctx.targetPlayer);
            } else {
                holders = defined.isEmpty()
                              ? QList<Server_Player *>{ctx.caster}
                              : (ctx.definedPlayers ? ctx.definedPlayers(defined) : QList<Server_Player *>{});
            }
            if (holders.size() != 1 || !holders.first()) {
                return QStringLiteral("TakeInitiative must name exactly one player; resolve it by hand");
            }
            Server_Player *holder = holders.first();
            out.effects.append(std::make_shared<TakeInitiativeEffect>(ctx.game, holder));

            DungeonSpec undercity;
            const bool hasUndercity = ctx.library && findUndercityDungeon(*ctx.library, undercity);
            bool hasActiveDungeon = false;
            if (ctx.library) {
                if (Server_CardZone *command = holder->getZones().value(ZoneNames::COMMAND)) {
                    for (Server_Card *c : command->getCards()) {
                        DungeonSpec active;
                        if (c && !c->getTokenScript().isEmpty() &&
                            parseDungeon(*ctx.library, c->getTokenScript(), active, /*allowRestricted=*/true)) {
                            hasActiveDungeon = true;
                            break;
                        }
                    }
                }
            }
            if (hasUndercity || hasActiveDungeon) {
                // Dungeons are tokens in the command zone (CR 309.7), which only Commander games have. Without
                // one the designation is still taken; the dungeon itself stays for the player.
                if (!holder->getZones().value(ZoneNames::COMMAND)) {
                    return {};
                }
                return planVentureFor(holder, ctx, /*undercity=*/true, out);
            }
            return {};
        }

        Server_Player *venturer = ctx.caster;
        if (!defined.isEmpty() && defined != QLatin1String("You")) {
            const QList<Server_Player *> named =
                ctx.definedPlayers ? ctx.definedPlayers(defined) : QList<Server_Player *>{};
            if (named.size() != 1 || !named.first()) {
                const QString reason =
                    QStringLiteral("venturing for %1 is not automated; venture by hand").arg(defined);
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"),
                                  ctx.spell ? ctx.spell->getName() : QString(), {}, link.api, reason,
                                  QStringLiteral("resolve"));
                return reason;
            }
            venturer = named.first();
        }
        const bool undercity = link.param(QStringLiteral("Undercity")).trimmed() == QLatin1String("True");
        return planVentureFor(venturer, ctx, undercity, out);
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        if (!p || !p->getZones().value(ZoneNames::STACK) || !p->getZones().value(ZoneNames::COMMAND)) {
            return QStringLiteral("the player who ventured is no longer in the game");
        }
        if (step.data.contains(QStringLiteral("dungeon")) &&
            !findCard(p->getZones().value(ZoneNames::COMMAND), step.data.value(QStringLiteral("dungeon")).toInt())) {
            return QStringLiteral("the dungeon has left the command zone");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        if (step.cardId >= 0) {
            effectsupport::withdrawOffers(game, {{step.playerId, step.cardId}}, ges);
        }
        for (const QVariant &extra : step.data.value(QStringLiteral("extraOffers")).toList()) {
            effectsupport::withdrawOffers(game, {{step.playerId, extra.toInt()}}, ges);
        }
        Server_Player *p = findLivePlayer(game, step.playerId);
        if (!p) {
            return;
        }
        if (step.data.contains(QStringLiteral("completedDungeon"))) {
            p->popCompletedDungeon(step.data.value(QStringLiteral("completedDungeon")).toString());
            emitCompletedDungeons(p, ges);
        }
        Server_CardZone *command = p->getZones().value(ZoneNames::COMMAND);
        Server_CardZone *grave = p->getZones().value(ZoneNames::GRAVE);
        if (!command || !grave) {
            return;
        }
        if (step.data.contains(QStringLiteral("created"))) {
            if (Server_Card *made = findCard(command, step.data.value(QStringLiteral("created")).toInt())) {
                effectsupport::moveCards(ges, p, command, {made}, grave, 0);
            }
        }
        if (step.data.contains(QStringLiteral("dungeon"))) {
            if (Server_Card *dungeon = findCard(command, step.data.value(QStringLiteral("dungeon")).toInt())) {
                mutators::setCardCounterByType(ges, step.playerId, command, dungeon, kRoomCounter,
                                               step.data.value(QStringLiteral("oldRoom")).toInt());
                sendAnnotation(ges, step.playerId, command, dungeon,
                               step.data.value(QStringLiteral("oldAnnotation")).toString());
            }
        }
        for (const ResolveSnapshotCard &snap : step.leftBattlefield) {
            Server_Card *back = effectsupport::recreateToken(p, QString::fromLatin1(ZoneNames::COMMAND), snap, ges);
            if (back && step.data.contains(QStringLiteral("doneRoom"))) {
                mutators::setCardCounterByType(ges, step.playerId, command, back, kRoomCounter,
                                               step.data.value(QStringLiteral("doneRoom")).toInt());
            }
        }
    }
};

} // namespace

namespace effecthandlers
{

std::shared_ptr<const EffectHandler> makeDesignationHandler()
{
    return std::make_shared<DesignationHandler>();
}

namespace
{
Server_Card *offerInitiativeTrigger(Server_Game *game,
                                    Server_Player *player,
                                    GameEventStorage &ges,
                                    const QString &svar,
                                    const QString &annotation,
                                    bool requireUndercity)
{
    if (!game || !game->getAutomateCardEffects() || !player || player->getConceded()) {
        return nullptr;
    }
    Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
    if (!stack) {
        return nullptr;
    }
    QString undercityKey;
    const rules::CardScriptLibrary *library = (game->getRoom() && game->getRoom()->getServer())
                                                  ? game->getRoom()->getServer()->getCardScriptLibrary()
                                                  : nullptr;
    if (library) {
        DungeonSpec undercity;
        if (findUndercityDungeon(*library, undercity)) {
            undercityKey = undercity.key;
        }
    }
    if (requireUndercity && undercityKey.isEmpty()) {
        return nullptr;
    }
    Server_Card *offer = player->createTokenCard(
        stack, {QStringLiteral("The Initiative"), QString()}, int(stack->getCards().size()), 0, annotation, true, ges,
        false, QString(), QString(), AbilityTokenMark{nullptr, -1, rules::kImmediateTriggerOffer});
    if (!undercityKey.isEmpty()) {
        offer->setTokenScript(undercityKey);
    }
    offer->setOfferedTriggerSvar(svar);

    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::TRIGGER_OFFERED);
    notice.set_card_id(offer->getId());
    notice.set_card_name("The Initiative");
    ges.enqueueGameEvent(notice, player->getPlayerId());
    return offer;
}
} // namespace

Server_Card *offerInitiativeUpkeepVenture(Server_Game *game, Server_Player *player, GameEventStorage &ges)
{
    return offerInitiativeTrigger(
        game, player, ges, kInitiativeUpkeepSvar,
        QStringLiteral(
            "At the beginning of your upkeep, venture into Undercity. Resolve it, or move it away to decline."),
        /*requireUndercity=*/true);
}

Server_Card *offerInitiativeCombatSteal(Server_Game *game, Server_Player *attacker, GameEventStorage &ges)
{
    return offerInitiativeTrigger(
        game, attacker, ges, kInitiativeStealSvar,
        QStringLiteral("Whenever a creature deals combat damage to the player with the initiative, you take the "
                       "initiative. Resolve it, or move it away to decline."),
        /*requireUndercity=*/false);
}

Server_Card *offerMonarchCombatSteal(Server_Game *game, Server_Player *attacker, GameEventStorage &ges)
{
    if (!game || !game->getAutomateCardEffects() || !attacker || attacker->getConceded()) {
        return nullptr;
    }
    Server_CardZone *stack = attacker->getZones().value(ZoneNames::STACK);
    if (!stack) {
        return nullptr;
    }
    const QString annotation = QStringLiteral(
        "Whenever a creature deals combat damage to the monarch, you become the monarch. Resolve it, or move it away "
        "to decline.");
    Server_Card *offer = attacker->createTokenCard(
        stack, {QStringLiteral("The Monarch"), QString()}, int(stack->getCards().size()), 0, annotation, true, ges,
        false, QString(), QString(), AbilityTokenMark{nullptr, -1, rules::kImmediateTriggerOffer});
    offer->setOfferedTriggerSvar(kMonarchStealSvar);

    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::TRIGGER_OFFERED);
    notice.set_card_id(offer->getId());
    notice.set_card_name("The Monarch");
    ges.enqueueGameEvent(notice, attacker->getPlayerId());
    return offer;
}

Server_Card *offerMonarchEndStepDraw(Server_Game *game, Server_Player *monarch, GameEventStorage &ges)
{
    if (!game || !game->getAutomateCardEffects() || !game->getCommanderRules() || !monarch || monarch->getConceded()) {
        return nullptr;
    }
    Server_CardZone *stack = monarch->getZones().value(ZoneNames::STACK);
    if (!stack) {
        return nullptr;
    }
    const QString annotation = QStringLiteral("At the beginning of the monarch's end step, that player draws a card. "
                                              "Resolve it, or move it away to decline.");
    Server_Card *offer = monarch->createTokenCard(
        stack, {QStringLiteral("The Monarch"), QString()}, int(stack->getCards().size()), 0, annotation, true, ges,
        false, QString(), QString(), AbilityTokenMark{nullptr, -1, rules::kImmediateTriggerOffer});
    offer->setOfferedTriggerSvar(kMonarchDrawSvar);

    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::TRIGGER_OFFERED);
    notice.set_card_id(offer->getId());
    notice.set_card_name("The Monarch");
    ges.enqueueGameEvent(notice, monarch->getPlayerId());
    return offer;
}

void completeDungeonIfDone(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           Server_Player *caster,
                           const QString &tokenScript,
                           GameEventStorage &ges,
                           QList<ResolveUndoStep> &undoSteps)
{
    if (!game || !caster || tokenScript.isEmpty()) {
        return;
    }
    DungeonSpec spec;
    if (!parseDungeon(library, tokenScript, spec, /*allowRestricted=*/true)) {
        return;
    }
    Server_CardZone *command = caster->getZones().value(ZoneNames::COMMAND);
    Server_CardZone *stack = caster->getZones().value(ZoneNames::STACK);
    Server_CardZone *grave = caster->getZones().value(ZoneNames::GRAVE);
    if (!command || !stack || !grave) {
        return;
    }
    for (const Server_Card *card : stack->getCards()) {
        if (card && card->isOfferedTrigger() && card->getOfferedTrigger() == rules::kImmediateTriggerOffer &&
            card->getTokenScript() == tokenScript) {
            return; // CR 704.5t: wait until its bottom room ability has left the stack
        }
    }
    Server_Card *dungeon = nullptr;
    for (Server_Card *card : command->getCards()) {
        if (card && card->getTokenScript() == tokenScript) {
            dungeon = card;
            break;
        }
    }
    if (!dungeon) {
        return;
    }
    const int counterId = dungeon->counterIdForType(kRoomCounter);
    const int roomIndex = counterId >= 0 ? dungeon->getCounter(counterId) : 0;
    if (roomIndex < 1 || roomIndex > spec.rooms.size() ||
        !spec.nextRooms.value(spec.rooms.at(roomIndex - 1)).isEmpty()) {
        return;
    }
    const int playerId = caster->getPlayerId();
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Handler;
    step.handler = kFamily;
    step.playerId = playerId;
    step.cardId = -1;
    step.data.insert(QStringLiteral("doneRoom"), roomIndex);
    step.data.insert(QStringLiteral("completedDungeon"), spec.name);
    step.leftBattlefield.append(effectsupport::snapshotCard(dungeon, playerId, playerId));
    effectsupport::moveCards(ges, caster, command, {dungeon}, grave, 0);
    caster->addCompletedDungeon(spec.name);
    emitCompletedDungeons(caster, ges);
    noteDungeonCompleted(game, caster);
    undoSteps.append(step);
}

} // namespace effecthandlers
