/** @file two_piles_zones_test.cpp
 *  @brief TwoPiles over non-library piles: TwoPiles over non-library piles
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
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
    {"piles",
     "Name:Test Piles\nManaCost:B\nTypes:Sorcery\nA:SP$ Pump | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 3 | "
     "NumAtt$ 1 | SubAbility$ DBPiles\nSVar:DBPiles:DB$ TwoPiles | Defined$ You | Zone$ Battlefield | DefinedCards$ "
     "Targeted | Separator$ Opponent | ChosenPile$ DBHand | UnchosenPile$ DBGrave\nSVar:DBHand:DB$ ChangeZone | "
     "Defined$ Remembered | Origin$ Battlefield | Destination$ Hand\nSVar:DBGrave:DB$ ChangeZone | Defined$ "
     "Remembered | Origin$ Battlefield | Destination$ Graveyard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Piles", "main");
    for (int i = 0; i < 29; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TwoPilesZonesTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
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
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }
};

TEST_F(TwoPilesZonesTest, TargetedBattlefieldPilesGoWhereScriptedAndUndoRestoresThem)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    Server_Card *c = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Piles", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, a), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, b), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, c), Response::RespOk);
    const int hand0 = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int grave0 = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    const int hand1 = zone(players[1], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    // Three seats: the caster first names which opponent separates the piles.
    ASSERT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    GameEventStorage pick;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, pick), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage a1, a2;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk); // pile 1: first card
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1}, a2),
              Response::RespOk); // pile 2: the other two
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size() +
                  zone(players[1], ZoneNames::HAND)->getCards().size(),
              hand0 + hand1 + 2)
        << "the chosen pile (two permanents) went to hands";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave0 + 2) << "the other pile and the spell";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(TwoPilesZonesTest, AutomationOffAsksNothing)
{
    startGame(false, false);
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Piles", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, a), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
}

} // namespace
