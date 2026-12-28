/** @file spellcast_filter_rest_test.cpp
 *  @brief H2: SpellCast ValidSA and Static triggers (75 and 56 cards): H2: SpellCast ValidSA and Static triggers (75
 * and 56 cards) Uses made-up scripts only.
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
    {"exile_watch",
     "Name:Test Exile Watcher\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ SpellCast | ValidCard$ Card.wasCastFromExile | ValidActivatingPlayer$ You | "
     "TriggerZones$ Battlefield | Execute$ TrigDraw\nSVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"single_watch", "Name:Test Single Watcher\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ SpellCast | ValidCard$ Card | ValidSA$ Instant.singleTarget,Sorcery.singleTarget | "
                     "ValidActivatingPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                     "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"one_tgt", "Name:Test One Target\nManaCost:R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1\n"},
    {"two_tgt", "Name:Test Two Targets\nManaCost:R\nTypes:Instant\n"
                "A:SP$ Pump | ValidTgts$ Creature | TargetMin$ 1 | TargetMax$ 2 | NumAtt$ 1\n"},
    {"sorc_tgt", "Name:Test Sorcery Target\nManaCost:R\nTypes:Sorcery\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
    {"bear_tgt", "Name:Test Bear Target\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        for (const char *name : {"Test Exile Watcher", "Test Single Watcher", "Test One Target", "Test Two Targets",
                                 "Test Sorcery Target", "Test Bolt"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class SpellcastFilterRestTest : public ::testing::Test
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

    /// A client's Command_MoveCard of @p card from @p from to the stack: the cast.
    void castFrom(Server_Player *player, Server_Card *card, const char *from)
    {
        ASSERT_NE(card, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer container(0);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, container, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }
};

TEST_F(SpellcastFilterRestTest, CastFromExileOffersAndHandCastDoesNot)
{
    startGame();
    put(players[0], "Test Exile Watcher");
    Server_Card *fromHand = put(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_NE(fromHand, nullptr);
    castFrom(players[0], fromHand, ZoneNames::HAND);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a spell cast from hand is not cast from exile";

    Server_Card *fromExile = put(players[0], "Test Bolt", ZoneNames::EXILE);
    ASSERT_NE(fromExile, nullptr);
    castFrom(players[0], fromExile, ZoneNames::EXILE);
    ASSERT_EQ(offers(players[0]).size(), 1) << "whenever you cast a spell from exile";
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Exile Watcher");
}

TEST_F(SpellcastFilterRestTest, ValidSaSingleTargetOffersOnlyForOneTargetSpells)
{
    startGame();
    put(players[0], "Test Single Watcher");
    castFrom(players[0], put(players[0], "Test Two Targets", ZoneNames::HAND), ZoneNames::HAND);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "two targets";
    castFrom(players[0], put(players[0], "Test Bolt", ZoneNames::HAND), ZoneNames::HAND);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "no target";
    castFrom(players[0], put(players[0], "Test One Target", ZoneNames::HAND), ZoneNames::HAND);
    EXPECT_EQ(offers(players[0]).size(), 1) << "an instant with one target";
    castFrom(players[0], put(players[0], "Test Sorcery Target", ZoneNames::HAND), ZoneNames::HAND);
    EXPECT_EQ(offers(players[0]).size(), 2) << "a sorcery with one target";
}

TEST_F(SpellcastFilterRestTest, OfferResolvesAndUndoResolveTakesItBack)
{
    startGame();
    put(players[0], "Test Single Watcher");
    castFrom(players[0], put(players[0], "Test One Target", ZoneNames::HAND), ZoneNames::HAND);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0])[0], ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(SpellcastFilterRestTest, NothingOfferedWithAutomationOff)
{
    startGame(false, false);
    put(players[0], "Test Single Watcher");
    castFrom(players[0], put(players[0], "Test One Target", ZoneNames::HAND), ZoneNames::HAND);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

} // namespace
