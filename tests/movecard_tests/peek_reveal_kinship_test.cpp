/** @file peek_reveal_kinship_test.cpp
 *  @brief PeekAndReveal RevealValid sharing a creature type, and ImprintRevealed: PeekAndReveal RevealValid sharing a
 * creature type, and ImprintRevealed Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf Druid\nPT:1/1\n"},
    {"kin", "Name:Test Kin\nManaCost:2\nTypes:Creature Elf Warrior\nPT:2/2\n"
            "A:AB$ PeekAndReveal | Cost$ T | PeekAmount$ 1 | NoPeek$ True | RevealValid$ Card.sharesCreatureTypeWith | "
            "ImprintRevealed$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Kin", "main");
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Elf", "main");
    }
    for (int i = 0; i < 29; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PeekRevealKinshipTest : public ::testing::Test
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

// Moves the first card named @p name in the library to the top.
static void toTop(Server_Player *player, const QString &name)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    const QList<Server_Card *> cards = deck->getCards();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i]->getName() == name) {
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, 0, 0), Response::RespOk);
            return;
        }
    }
    ADD_FAILURE() << "no " << name.toStdString();
}

// Activates Test Kin's ability and resolves it; returns the kin (the imprinted cards are on it).
#define ACTIVATE_KIN(topName, kinVar)                                                                                  \
    startGame();                                                                                                       \
    Server_Card *kinVar = put(players[0], "Test Kin");                                                                 \
    ASSERT_NE(kinVar, nullptr);                                                                                        \
    toTop(players[0], topName);                                                                                        \
    ASSERT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first()->getName(), topName);                              \
    Command_ActivateAbility activate;                                                                                  \
    activate.set_card_id(kinVar->getId());                                                                             \
    activate.set_ability_index(0);                                                                                     \
    ResponseContainer rc(0);                                                                                           \
    GameEventStorage activated;                                                                                        \
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, activated), Response::RespOk);                              \
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();                                        \
    GameEventStorage ges;                                                                                              \
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk)

TEST_F(PeekRevealKinshipTest, SharedTypeTopCardIsImprintedAndUndoClearsIt)
{
    ACTIVATE_KIN(QStringLiteral("Test Elf"), kin);
    ASSERT_EQ(kin->getImprintedCards().size(), 1);
    EXPECT_EQ(kin->getImprintedCards().first()->getName(), QStringLiteral("Test Elf"));
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first()->getName(), QStringLiteral("Test Elf"));
    EXPECT_TRUE(noticeText(ges).contains(QStringLiteral("Test Elf")));

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(kin->getImprintedCards().isEmpty());
}

TEST_F(PeekRevealKinshipTest, UnsharedTypeTopCardRevealsNothingAndImprintsNothing)
{
    ACTIVATE_KIN(QStringLiteral("Test Bear"), kin);
    EXPECT_TRUE(kin->getImprintedCards().isEmpty());
    EXPECT_TRUE(noticeText(ges).contains(QStringLiteral("revealed nothing")));
}

TEST_F(PeekRevealKinshipTest, AutomationOffLeavesAbilityManual)
{
    startGame(false, false);
    Server_Card *kin = put(players[0], "Test Kin");
    ASSERT_NE(kin, nullptr);
    Command_ActivateAbility activate;
    activate.set_card_id(kin->getId());
    activate.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    players[0]->cmdActivateAbility(activate, rc, ges);
    EXPECT_TRUE(kin->getImprintedCards().isEmpty());
}

} // namespace
