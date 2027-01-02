/** @file notice_state_test_fixture.h
 *  @brief web#856 C1: the fixture the typed state tests share: two seats, a spectator and a judge, driven through the
 *         commands clients send, reading back what each of them gets live and on reconnect.
 *  @ingroup Tests
 */
#ifndef NOTICE_STATE_TEST_FIXTURE_H
#define NOTICE_STATE_TEST_FIXTURE_H

#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

namespace notice_state_test
{

inline const char *const kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";

/// A goad of every opposing creature, for runs with no FORGE_CARDSFOLDER (CI).
inline const char *const kRiot =
    "Name:Test Riot\nManaCost:2 R\nTypes:Sorcery\nA:SP$ Goad | Defined$ Valid Creature.YouDontCtrl\n";

/// The text of a real Forge script under FORGE_CARDSFOLDER; empty when it is not there.
inline QString forgeScript(const char *path)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    QFile file(folder + QLatin1Char('/') + QLatin1String(path));
    return !folder.isEmpty() && file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll())
                                                                                 : QString();
}

inline QList<Event_GameStateChanged> statesIn(const QList<GameEvent> &events)
{
    QList<Event_GameStateChanged> states;
    for (const GameEvent &event : events) {
        if (event.HasExtension(Event_GameStateChanged::ext)) {
            states.append(event.GetExtension(Event_GameStateChanged::ext));
        }
    }
    return states;
}

/// The typed notice and effect fields of @p state alone, for comparing two snapshots.
inline std::string noticeFieldsOf(Event_GameStateChanged state)
{
    Event_GameStateChanged only;
    only.mutable_lethal_alerts()->Swap(state.mutable_lethal_alerts());
    only.mutable_game_end_effects()->Swap(state.mutable_game_end_effects());
    only.mutable_resolve_refusals()->Swap(state.mutable_resolve_refusals());
    only.mutable_commander_returns()->Swap(state.mutable_commander_returns());
    only.mutable_saga_sacrifices()->Swap(state.mutable_saga_sacrifices());
    only.mutable_effect_statics()->Swap(state.mutable_effect_statics());
    only.mutable_effect_static_details()->Swap(state.mutable_effect_static_details());
    if (state.has_partial_reminder()) {
        only.mutable_partial_reminder()->CopyFrom(state.partial_reminder());
    }
    return only.SerializeAsString();
}

/// The effect lines and their typed parts, as one text to search for a name that must not be there.
inline std::string effectTextOf(const Event_GameStateChanged &state)
{
    std::string text;
    for (const auto &line : state.effect_statics()) {
        text += line + '\n';
    }
    for (const EffectStaticInfo &detail : state.effect_static_details()) {
        text += detail.DebugString();
    }
    return text;
}

class NoticeStateTestBase : public movecard_test::MoveCardTestBase<2,
                                                                   movecard_test::LowestRng,
                                                                   movecard_test::SeenEventsUserInterface,
                                                                   movecard_test::ScriptedServer>
{
protected:
    ServerInfo_User watcherInfo, judgeInfo;
    std::unique_ptr<movecard_test::SeenEventsUserInterface> watcher, judge;
    int watcherId = -1;
    int judgeId = -1;
    QStringList deckNames{QStringLiteral("Test Bear")};

    void SetUp() override
    {
        addScript(kBear);
        MoveCardTestBase::SetUp();
    }

    /// Adds a script to the library and four copies of its card to the deck.
    void addScript(const QString &text)
    {
        const QString name = text.section(QLatin1Char('\n'), 0, 0).section(QLatin1Char(':'), 1).trimmed();
        server.library.addScript(name, text);
        if (!deckNames.contains(name)) {
            deckNames.append(name);
        }
    }

    /// addScript() for a real Forge script; false when FORGE_CARDSFOLDER has none (the test then skips).
    bool addForge(const char *path)
    {
        const QString text = forgeScript(path);
        if (text.isEmpty()) {
            return false;
        }
        addScript(text);
        return true;
    }

    void startGame(bool commander = false)
    {
        DeckList deck;
        for (const QString &name : deckNames) {
            const int copies = name == QLatin1String("Test Bear") ? 20 : 4;
            for (int i = 0; i < copies; ++i) {
                deck.addCard(name, "main");
            }
        }
        ResponseContainer rc(0);
        startSeatedGame({.deck = deck.writeToString_Native().toStdString(), .commander = commander}, rc);

        watcherInfo.set_name("W");
        watcherInfo.set_user_level(ServerInfo_User::IsRegistered);
        watcher = std::make_unique<movecard_test::SeenEventsUserInterface>(&server, watcherInfo);
        game->addPlayer(watcher.get(), rc, GameRoleInfo{.isJudge = false, .isSpectator = true}, false);
        watcherId = game->getParticipants().lastKey();
        judgeInfo.set_name("J");
        judgeInfo.set_user_level(ServerInfo_User::IsRegistered | ServerInfo_User::IsJudge);
        judge = std::make_unique<movecard_test::SeenEventsUserInterface>(&server, judgeInfo);
        game->addPlayer(judge.get(), rc, GameRoleInfo{.isJudge = true, .isSpectator = true}, false);
        judgeId = game->getParticipants().lastKey();
    }

    int pid(int seat) const
    {
        return players[seat]->getPlayerId();
    }

    QList<int> everyone() const
    {
        return {pid(0), pid(1), watcherId, judgeId};
    }

    /// What a client gets that joins or reconnects as @p participantId.
    Event_GameStateChanged joined(int participantId)
    {
        ResponseContainer rc(0);
        game->createGameJoinedEvent(game->getParticipants().value(participantId), rc, true);
        for (const auto &[type, item] : rc.getPostResponseQueue()) {
            if (type != ServerMessage::GAME_EVENT_CONTAINER) {
                continue;
            }
            const auto &container = static_cast<const GameEventContainer &>(*item);
            for (const GameEvent &event : container.event_list()) {
                if (event.HasExtension(Event_GameStateChanged::ext)) {
                    return event.GetExtension(Event_GameStateChanged::ext);
                }
            }
        }
        ADD_FAILURE() << "no game state";
        return {};
    }

    Event_GameStateChanged joinedAs(int seat)
    {
        return joined(pid(seat));
    }

    /// The state the broadcast sends to @p participantId now.
    Event_GameStateChanged live(int participantId)
    {
        auto *ui = participantId == pid(0)      ? uis[0]
                   : participantId == pid(1)    ? uis[1]
                   : participantId == watcherId ? watcher.get()
                                                : judge.get();
        ui->seen.clear();
        game->sendGameStateToPlayers();
        const auto states = statesIn(ui->seen);
        EXPECT_FALSE(states.isEmpty());
        return states.isEmpty() ? Event_GameStateChanged() : states.last();
    }

    /// Moves the first card called @p name from the library to @p zone, with no command around it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                Server_Card *card = cards[i];
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return card;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode command(Server_Player *player, const GameCommand &cmd)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto code = player->processGameCommand(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Command_MoveCard, as a client sends it (the library addresses cards by position).
    void move(Server_Player *player, const Server_Card *card, const char *from, const char *to, bool faceDown = false)
    {
        GameCommand cmd;
        auto *move = cmd.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(from);
        CardToMove *one = move->mutable_cards_to_move()->add_card();
        one->set_card_id(card->getId());
        one->set_face_down(faceDown);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(to);
        move->set_x(0);
        move->set_y(0);
        EXPECT_EQ(command(player, cmd), Response::RespOk);
    }

    /// Command_FlipCard turning a permanent face down, as a client sends it.
    void turnFaceDown(Server_Player *player, const Server_Card *card)
    {
        GameCommand cmd;
        auto *flip = cmd.MutableExtension(Command_FlipCard::ext);
        flip->set_zone(ZoneNames::TABLE);
        flip->set_card_id(card->getId());
        flip->set_face_down(true);
        EXPECT_EQ(command(player, cmd), Response::RespOk);
        EXPECT_TRUE(card->getFaceDown());
    }

    static void arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return command(player, cmd);
    }

    /// Puts the card on the stack and resolves it.
    Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::STACK);
        EXPECT_EQ(resolve(player, card), Response::RespOk) << name.toStdString();
        return card;
    }

    void undoResolve(Server_Player *player)
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_UndoResolve::ext);
        EXPECT_EQ(command(player, cmd), Response::RespOk);
    }

    void setCounter(Server_Player *player, int counterId, int value)
    {
        GameCommand cmd;
        auto *set = cmd.MutableExtension(Command_SetCounter::ext);
        set->set_counter_id(counterId);
        set->set_value(value);
        EXPECT_EQ(command(player, cmd), Response::RespOk);
    }

    static int counterId(const Server_Player *player, const QString &name)
    {
        for (auto it = player->getCounters().begin(); it != player->getCounters().end(); ++it) {
            if (it.value()->getName() == name) {
                return it.key();
            }
        }
        return -1;
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    void concede(Server_Player *player)
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_Concede::ext);
        EXPECT_EQ(command(player, cmd), Response::RespOk);
    }
};

} // namespace notice_state_test

#endif
