/** @file t8_1058_isgoaded_valid_selector_test.cpp
 *  @brief t8-1058: valid:IsGoaded selector property (Baeloth Barrityl, Entertainer): t8-1058: valid:IsGoaded selector
 * property (Baeloth Barrityl, Entertainer) Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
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
    {"watcher", "Name:Test Watcher\nManaCost:2 R\nTypes:Creature Entertainer\nPT:1/1\n"
                "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                "ValidCard$ Creature.attacking+IsGoaded,Creature.blocking+IsGoaded | TriggerZones$ Battlefield | "
                "Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Watcher", "main");
    for (int i = 0; i < 29; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81058IsgoadedValidSelectorTest : public ::testing::Test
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
        keepAllOpeningHands(game);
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
};

TEST(T81058IsgoadedSelector, DiesTriggerReadsIsGoaded)
{
    const rules::TriggerSpec spec = rules::TriggerSpec::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                       "ValidCard$ Creature.attacking+IsGoaded,Creature.blocking+IsGoaded | Execute$ X")));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    // Origin Any has no goad fill for a card that was elsewhere: still refused.
    const rules::TriggerSpec any = rules::TriggerSpec::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ ChangesZone | Destination$ Graveyard | ValidCard$ Creature.IsGoaded | Execute$ X")));
    EXPECT_FALSE(any.unsupported.isEmpty());
}

class T81058Server : public T81058IsgoadedValidSelectorTest
{
protected:
    int offerCount()
    {
        int n = 0;
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }
    Server_Card *attackingBear(bool goaded)
    {
        Server_Card *bear = put(players[1], "Test Bear");
        bear->setAttacking(true);
        if (goaded) {
            EndOfTurnBuff buff;
            buff.targetPlayerId = players[1]->getPlayerId();
            buff.targetCardId = bear->getId();
            buff.goadedBy = players[0]->getPlayerId();
            buff.sourceName = "Test";
            game->addEotBuffs({buff});
        }
        return bear;
    }
    void kill(Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[1]->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(players[1]->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
};

TEST_F(T81058Server, GoadedAttackerDyingTriggers)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Watcher"), nullptr);
    Server_Card *bear = attackingBear(true);
    ASSERT_NE(bear, nullptr);
    kill(bear);
    EXPECT_EQ(offerCount(), 1);
}

TEST_F(T81058Server, NonGoadedAttackerDyingDoesNot)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Watcher"), nullptr);
    Server_Card *bear = attackingBear(false);
    ASSERT_NE(bear, nullptr);
    kill(bear);
    EXPECT_EQ(offerCount(), 0);
}

TEST_F(T81058Server, GoadedButNotInCombatDoesNot)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Watcher"), nullptr);
    Server_Card *bear = attackingBear(true);
    bear->setAttacking(false);
    kill(bear);
    EXPECT_EQ(offerCount(), 0);
}

} // namespace
