/** @file undo_waiting_offer_test.cpp
 *  @brief An enters trigger waiting on the stack must not add undo entries that change nothing: one undo takes back
 *         the last thing that happened. Played with the commands a client sends (processGameCommand). Uses made-up
 *         scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &cont) override
    {
        for (const GameEvent &event : cont.event_list()) {
            if (event.HasExtension(Event_SetCardAttr::ext) &&
                event.GetExtension(Event_SetCardAttr::ext).attribute() == AttrAnnotation) {
                notesSent.append(QString::fromStdString(event.GetExtension(Event_SetCardAttr::ext).attr_value()));
            }
        }
    }
    QStringList notesSent; ///< every annotation change this client was told
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Enchantment\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
                "TriggerZones$ Battlefield | Execute$ Trig | TriggerDescription$ Whenever a creature enters, gain 1 "
                "life.\nSVar:Trig:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString text = QString::fromLatin1(script[1]);
        for (int i = 0; i < 4; ++i) {
            deck.addCard(text.section(QLatin1Char('\n'), 0, 0).mid(5), "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class UndoWaitingOfferTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Sends @p command the way a client does, with everything the server does after a command.
    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        if (!card) {
            return Response::RespNameNotFound;
        }
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// Player 0 moves the named cards from hand to the battlefield in one command (face down with @p faceDown).
    void enterTogether(const QStringList &names, bool faceDown = false)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        for (const QString &name : names) {
            const Server_Card *card = put(players[0], name, ZoneNames::HAND);
            ASSERT_NE(card, nullptr);
            auto *move = cmd->mutable_cards_to_move()->add_card();
            move->set_card_id(card->getId());
            move->set_face_down(faceDown);
        }
        ASSERT_EQ(send(players[0], command), Response::RespOk);
    }

    /// Player 0 moves @p card from @p from to the graveyard: on the stack, the way a client declines an offer.
    Response::ResponseCode toGrave(const Server_Card *card, const char *from)
    {
        if (!card) {
            return Response::RespNameNotFound;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(from);
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        return send(players[0], command);
    }

    QList<Server_Card *> offers() const
    {
        QList<Server_Card *> found;
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                found.append(card);
            }
        }
        return found;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }
};

class UndoWaitingOfferPlay : public UndoWaitingOfferTest
{
protected:
    /// What a player can see: whose turn and step it is, each life total, and the cards in the zones in play.
    QStringList seen() const
    {
        QStringList all{QString::number(game->getActivePlayer()), QString::number(game->getActivePhase())};
        for (Server_Player *player : players) {
            all.append(QString::number(life(player)));
            for (const char *name : {ZoneNames::TABLE, ZoneNames::HAND, ZoneNames::STACK, ZoneNames::GRAVE}) {
                for (const Server_Card *card : zone(player, name)->getCards()) {
                    all.append(QStringLiteral("%1 %2 %3 %4 %5 %6")
                                   .arg(name, card->getName(), card->getPT(), card->getAnnotation())
                                   .arg(card->getTapped())
                                   .arg(card->getSummoningSick()));
                }
            }
        }
        return all;
    }

    /// Undoes until the game looks like @p before again; how many of those undos changed nothing to see.
    int emptyUndosBackTo(const QStringList &before)
    {
        int empty = 0;
        for (int i = 0; i < 20 && seen() != before; ++i) {
            const QStringList now = seen();
            EXPECT_EQ(undo(players[0]), Response::RespOk);
            empty += seen() == now ? 1 : 0;
        }
        EXPECT_EQ(seen(), before);
        return empty;
    }

    Response::ResponseCode goTo(int phase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        return send(players[0], command);
    }

    Response::ResponseCode nextTurn()
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(players[0], command);
    }

    /// A Test Watcher's offer for a Test Bear waits on player 0's stack.
    void waitingOffer()
    {
        startGame();
        put(players[0], "Test Watcher");
        enterTogether({"Test Bear"});
        ASSERT_EQ(offers().size(), 1);
    }
};

TEST_F(UndoWaitingOfferPlay, PassingTheTurn)
{
    waitingOffer();
    const QStringList before = seen();
    ASSERT_EQ(nextTurn(), Response::RespOk);
    ASSERT_NE(seen(), before);
    EXPECT_EQ(emptyUndosBackTo(before), 0);
}

TEST_F(UndoWaitingOfferPlay, MovingToAnotherStep)
{
    waitingOffer();
    ASSERT_EQ(goTo(4), Response::RespOk);
    const QStringList before = seen();
    ASSERT_EQ(goTo(9), Response::RespOk);
    ASSERT_NE(seen(), before);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(seen(), before) << "one undo takes the step change back";
}

TEST_F(UndoWaitingOfferPlay, ACreatureThatEntersNext)
{
    waitingOffer();
    const QStringList before = seen();
    enterTogether({"Test Bear"});
    ASSERT_EQ(offers().size(), 2);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(seen(), before) << "one undo takes the creature and its offer back, and leaves the first offer";
}

} // namespace
