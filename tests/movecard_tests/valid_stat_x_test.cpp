/** @file valid_stat_x_test.cpp
 *  @brief Q1a: stat comparisons with X from paid X or source power, base P/T and colour count (37 cards): Q1a: stat
 * comparisons with X from paid X or source power, base P/T and colour count (37 cards) Uses made-up scripts only.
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
    {"imp", "Name:Test Imp\nManaCost:B\nTypes:Creature Imp\nPT:1/1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"gold", "Name:Test Gold\nManaCost:B R\nTypes:Creature Goldfish\nPT:3/1\n"},
    {"digx", "Name:Test DigX\nManaCost:X\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Creature.cmcEQX | "
             "FoundDestination$ Hand | RevealedDestination$ Graveyard\nSVar:X:Count$xPaid\n"},
    {"digbad", "Name:Test DigBad\nManaCost:X\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Creature.cmcEQX | "
               "FoundDestination$ Hand | RevealedDestination$ Graveyard\nSVar:X:Nonsense$Unreadable\n"},
    {"digbase", "Name:Test DigBase\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Creature.basePowerEQ3 | "
                "FoundDestination$ Hand | RevealedDestination$ Graveyard\n"},
    {"digcolors", "Name:Test DigColors\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Card.numColorsEQ2 | "
                  "FoundDestination$ Hand | RevealedDestination$ Graveyard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test DigX", "Test DigBad", "Test DigBase", "Test DigColors"}) {
        deck.addCard(name, "main");
    }
    for (const char *name : {"Test Imp", "Test Bear", "Test Gold"}) {
        for (int i = 0; i < 8; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ValidStatXTest : public ::testing::Test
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

TEST_F(ValidStatXTest, DigUntilReadsXFromPaidXAndUndoRestoresTheHand)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test DigX", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setXPaid(1);
    const int handBefore = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const QList<Server_Card *> hand = zone(p, ZoneNames::HAND)->getCards();
    ASSERT_EQ(hand.size(), handBefore + 1) << noticeText(ges).toStdString();
    EXPECT_EQ(hand.last()->getName(), QString("Test Imp")); // the only creature of mana value 1
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(p, undoGes), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(ValidStatXTest, DigUntilXOfTwoFindsAManaValueTwoCreature)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test DigX", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setXPaid(2);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const QString found = zone(p, ZoneNames::HAND)->getCards().last()->getName();
    EXPECT_TRUE(found == "Test Bear" || found == "Test Gold") << found.toStdString();
}

TEST_F(ValidStatXTest, UnreadableXRefusesAndChangesNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test DigBad", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setXPaid(1);
    const int deckBefore = zone(p, ZoneNames::DECK)->getCards().size();
    const int handBefore = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    (void)resolve(p, spell, ges);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), deckBefore);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(ValidStatXTest, AutomationOffLeavesTheDigToThePlayers)
{
    startGame(false, false);
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test DigX", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setXPaid(1);
    const int deckBefore = zone(p, ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    (void)resolve(p, spell, ges);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), deckBefore);
}

TEST_F(ValidStatXTest, DigUntilBasePowerFindsTheCreatureWithPrintedPowerThree)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test DigBase", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().last()->getName(), QString("Test Gold"))
        << noticeText(ges).toStdString();
}

TEST_F(ValidStatXTest, DigUntilNumColorsFindsTheTwoColourCard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test DigColors", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().last()->getName(), QString("Test Gold"))
        << noticeText(ges).toStdString();
}

} // namespace
