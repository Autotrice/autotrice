/** @file fix_3232_phyresis_outbreak_test.cpp
 *  @brief #3232: Phyresis Outbreak counts the poison counters it has just given, which the server can't read while it
 *         plans the spell. It gives the counters and tells the players to do the rest. The real script, real commands.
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"phyresis_outbreak",
     "Name:Phyresis Outbreak\n"
     "ManaCost:2 B\n"
     "Types:Sorcery\n"
     "A:SP$ Poison | Defined$ Opponent | Num$ 1 | SubAbility$ RepeatPlayers | "
     "SpellDescription$ Each opponent gets a poison counter. Then each creature your opponents control get "
     "-1/-1 for each poison counter its controller has.\n"
     "SVar:RepeatPlayers:DB$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBDebuff\n"
     "SVar:DBDebuff:DB$ PumpAll | ValidCards$ Creature.RememberedPlayerCtrl | NumAtt$ -X | "
     "NumDef$ -X\n"
     "SVar:X:PlayerCountRemembered$Counters.Poison\n"},
    {"giant", "Name:Test Giant\n"
              "ManaCost:4 G\n"
              "Types:Creature Giant\n"
              "PT:5/5\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Phyresis Outbreak", "main");
        deck.addCard("Test Giant", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PhyresisOutbreakTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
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
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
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
        keepAllOpeningHands(game);
        ASSERT_EQ(game->getActivePlayer(), 0);
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(3); // main phase, for the sorceries
        ASSERT_EQ(send(players[0], command), Response::RespOk);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        Server_CardZone *from = card->getZone();
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from->getName().toStdString());
        cmd->mutable_cards_to_move()->add_card()->set_card_id(
            from->getName() == ZoneNames::DECK ? int(from->getCards().indexOf(card)) : card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        ADD_FAILURE() << "the card did not move";
        return nullptr;
    }

    /// Moves the first card called @p name from @p player's library.
    static Server_Card *put(Server_Player *player, const QString &name, const char *toZone)
    {
        for (Server_Card *card : zone(player, ZoneNames::DECK)->getCards()) {
            if (card->getName() == name) {
                return move(player, card, toZone);
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in the library";
        return nullptr;
    }

    static int poison(Server_Player *player)
    {
        const Server_Counter *counter = player->getCounters().value(player->getPoisonCounterId(), nullptr);
        return counter ? counter->getCount() : 0;
    }
};

TEST_F(PhyresisOutbreakTest, ThePoisonIsGivenAndThePlayersAreToldToDoTheRest)
{
    Server_Card *giant = put(players[1], "Test Giant", ZoneNames::TABLE);
    ASSERT_NE(giant, nullptr);
    for (int counters = 1; counters <= 2; ++counters) {
        SCOPED_TRACE(counters);
        Server_Card *outbreak = put(players[0], "Phyresis Outbreak", ZoneNames::STACK);
        ASSERT_NE(outbreak, nullptr);
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(outbreak->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        EXPECT_EQ(poison(players[1]), counters);
        EXPECT_EQ(giant->getPT().toStdString(), "5/5"); // never a size counted from the poison before the spell
        std::string byHand;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                    Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
                byHand += event.GetExtension(Event_GameLogNotice::ext).reason();
            }
        }
        EXPECT_EQ(
            byHand,
            "finish by hand: RepeatEach, the rest of \"Each opponent gets a poison counter. Then each creature your "
            "opponents control get -1/-1 for each poison counter its controller has.\"");
    }
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(poison(players[1]), 1);
}

} // namespace
