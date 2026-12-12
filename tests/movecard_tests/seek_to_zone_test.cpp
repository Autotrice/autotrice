/** @file seek_to_zone_test.cpp
 *  @brief Seek, then `ChangeZone | Origin$ Hand | Defined$ Remembered`: the found card goes on to the battlefield,
 *         graveyard or exile; support checks, the move and undo.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

#include <QFile>
#include <QProcessEnvironment>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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
    {"field", "Name:Test Seek Field\nManaCost:G\nTypes:Sorcery\nA:SP$ Seek | Type$ Land | RememberFound$ True | "
              "SubAbility$ DBPut\nSVar:DBPut:DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | Defined$ "
              "Remembered | Tapped$ True | SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"grave", "Name:Test Seek Grave\nManaCost:G\nTypes:Sorcery\nA:SP$ Seek | Type$ Land | RememberFound$ True | "
              "SubAbility$ DBPut\nSVar:DBPut:DB$ ChangeZone | Origin$ Hand | Destination$ Graveyard | Defined$ "
              "Remembered | SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"exile", "Name:Test Seek Exile\nManaCost:G\nTypes:Sorcery\nA:SP$ Seek | Type$ Land | RememberFound$ True | "
              "SubAbility$ DBPut\nSVar:DBPut:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | Defined$ "
              "Remembered | SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"library", "Name:Test Seek Library\nManaCost:G\nTypes:Sorcery\nA:SP$ Seek | Type$ Land | RememberFound$ True | "
                "SubAbility$ DBPut\nSVar:DBPut:DB$ ChangeZone | Origin$ Hand | Destination$ Library | "
                "LibraryPosition$ -1 | Defined$ Remembered | SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | "
                "ClearRemembered$ True\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"big", "Name:Test Big\nManaCost:4 G G\nTypes:Creature Wurm\nPT:6/6\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Seek Field", "Test Seek Grave", "Test Seek Exile", "Test Seek Library"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Forest", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Big", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Big", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SeekToZoneTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    bool automate = true;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts a card called names[i] at library index i, for each i in turn (the cards above stay untouched).
    static void arrange(Server_Player *player, const QStringList &names)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        for (int i = 0; i < names.size(); ++i) {
            const QList<Server_Card *> cards = deck->getCards();
            int from = -1;
            for (int j = i; j < cards.size(); ++j) {
                if (cards[j]->getName() == names[i]) {
                    from = j;
                    break;
                }
            }
            ASSERT_GE(from, 0) << names[i].toStdString();
            if (from == i) {
                continue;
            }
            CardToMove move;
            move.set_card_id(from);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, i, 0), Response::RespOk);
        }
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static QList<int> library(Server_Player *player)
    {
        return ids(player->getZones().value(ZoneNames::DECK));
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

} // namespace

namespace
{
const char *kPut = "DB$ ChangeZone | Origin$ Hand | Destination$ %1 | Defined$ Remembered";
}

TEST_F(SeekToZoneTest, SupportChecks)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    for (const char *dest : {"Battlefield", "Graveyard", "Exile", "Library"}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(QString(kPut).arg(dest)), true), QStringList{}) << dest;
    }
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(QString(kPut).arg("Hand")), true).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(
                                      "DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | Defined$ Remembered "
                                      "| GainControl$ True"),
                                  true)
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | "
                                                       "Defined$ Remembered | WithCountersType$ P1P1 | "
                                                       "WithCountersAmount$ 1"),
                                  true)
                     .isEmpty());
}

TEST_F(SeekToZoneTest, FoundLandEntersTappedAndUndoReturnsItToTheLibrary)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Seek Field");
    arrange(p, {"Test Big", "Test Forest"});
    const QList<int> before = library(p);
    const int handBefore = int(p->getZones().value(ZoneNames::HAND)->getCards().size());
    const int tableBefore = int(p->getZones().value(ZoneNames::TABLE)->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
    ASSERT_EQ(int(table->getCards().size()), tableBefore + 1);
    EXPECT_EQ(table->getCards().last()->getName(), QString("Test Forest"));
    EXPECT_TRUE(table->getCards().last()->getTapped());
    EXPECT_EQ(int(hand->getCards().size()), handBefore);
    EXPECT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(int(table->getCards().size()), tableBefore);
    EXPECT_EQ(int(hand->getCards().size()), handBefore);
    EXPECT_EQ(library(p), before);
}

TEST_F(SeekToZoneTest, FoundLandGoesToGraveyardOrExileOrLibraryBottom)
{
    for (const auto &[spellName, zoneName] : {std::pair<const char *, const char *>{"Test Seek Grave", ZoneNames::GRAVE},
                                              {"Test Seek Exile", ZoneNames::EXILE},
                                              {"Test Seek Library", ZoneNames::DECK}}) {
        delete game;
        game = nullptr;
        startGame();
        Server_Player *p = players[0];
        Server_Card *spell = cast(p, spellName);
        arrange(p, {"Test Big", "Test Forest"});
        const int handBefore = int(p->getZones().value(ZoneNames::HAND)->getCards().size());
        const int libBefore = int(library(p).size());
        Server_CardZone *dest = p->getZones().value(zoneName);
        const int destBefore = int(dest->getCards().size());
        GameEventStorage ges;
        ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << spellName;
        EXPECT_EQ(int(p->getZones().value(ZoneNames::HAND)->getCards().size()), handBefore) << spellName;
        if (QString(zoneName) == ZoneNames::DECK) {
            EXPECT_EQ(int(library(p).size()), libBefore) << spellName; // taken out, put back at the bottom
            EXPECT_EQ(p->getZones().value(ZoneNames::DECK)->getCards().last()->getName(), QString("Test Forest"));
        } else {
            ASSERT_EQ(int(dest->getCards().size()), destBefore + (QString(zoneName) == ZoneNames::GRAVE ? 2 : 1))
                << spellName; // the resolved spell lands in the graveyard too
        }
        EXPECT_EQ(undoResolve(p), Response::RespOk) << spellName;
        EXPECT_EQ(int(p->getZones().value(ZoneNames::HAND)->getCards().size()), handBefore) << spellName;
        EXPECT_EQ(int(library(p).size()), libBefore) << spellName;
    }
}
