/** @file filter_mana_test.cpp
 *  @brief FILTER-MANA (issue #658): a hybrid-cost `Produced$ Combo` ability beside a free one is offered by the "any
 *         ability" tap when the pool can pay it. Made-up cards.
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"filter", "Name:Test Filter\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C\n"
               "A:AB$ Mana | Cost$ UB T | Produced$ Combo U B | Amount$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Filter", "Island", "Swamp"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class ManaTest : public ::testing::Test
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
                          .automateCardEffects = automate};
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

class FilterManaTest : public ManaTest
{
protected:
    /// Taps a fresh @p name for its mana, to float it.
    void tapForPool(const QString &name)
    {
        GameEventStorage ges;
        ASSERT_EQ(tap(players[0], put(players[0], name), ges, -1).code, Response::RespOk);
    }

    static QStringList offered(const Tapped &t)
    {
        QStringList result;
        for (const auto &opt : t.response.detailed_options()) {
            result << QStringLiteral("%1:%2x%3")
                          .arg(opt.ability_index())
                          .arg(QString::fromStdString(opt.mana()))
                          .arg(opt.amount());
        }
        return result;
    }
};

TEST_F(FilterManaTest, AnEmptyPoolTapsForTheFreeAbilityAtOnce)
{
    startGame();
    Server_Card *land = put(players[0], "Test Filter");
    GameEventStorage ges;
    const Tapped t = tap(players[0], land, ges, -1);
    EXPECT_FALSE(t.response.needs_choice());
    EXPECT_TRUE(land->getTapped());
    EXPECT_EQ(pool(players[0], "x"), 1);
}

TEST_F(FilterManaTest, APayablePoolOffersTheFilterAbilityAndUndoRestoresThePool)
{
    startGame();
    tapForPool("Island");
    Server_Card *land = put(players[0], "Test Filter");
    GameEventStorage ask;
    const Tapped choice = tap(players[0], land, ask, -1);
    ASSERT_TRUE(choice.response.needs_choice());
    EXPECT_EQ(offered(choice), (QStringList{"0:Cx1", "1:Ux2", "1:Bx2"}));
    EXPECT_FALSE(land->getTapped());

    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], land, ges, 1, {"B"}).code, Response::RespOk);
    EXPECT_TRUE(land->getTapped());
    EXPECT_EQ(pool(players[0], "u"), 0);
    EXPECT_EQ(pool(players[0], "b"), 2);

    GameEventStorage undone;
    EXPECT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_FALSE(land->getTapped());
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(pool(players[0], "b"), 0);
}

TEST_F(FilterManaTest, WithBothHalvesFloatingItSpendsTheColourItGivesBack)
{
    startGame();
    tapForPool("Island");
    tapForPool("Swamp");
    Server_Card *land = put(players[0], "Test Filter");
    GameEventStorage ask;
    const Tapped choice = tap(players[0], land, ask, -1);
    ASSERT_TRUE(choice.response.needs_choice());
    EXPECT_EQ(offered(choice), (QStringList{"0:Cx1", "1:Ux2", "1:Bx2"}));

    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], land, ges, 1, {"U"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "u"), 2);
    EXPECT_EQ(pool(players[0], "b"), 1);
}

// cockatrice-commander#1164: with both halves floating the player is asked which pays, and nothing changes yet.
TEST_F(FilterManaTest, OneOfEachWithBothHalvesFloatingAsksWhichPays)
{
    startGame();
    tapForPool("Island");
    tapForPool("Swamp");
    Server_Card *land = put(players[0], "Test Filter");
    GameEventStorage ges;
    const Tapped asked = tap(players[0], land, ges, 1, {"U", "B"});
    ASSERT_EQ(asked.code, Response::RespOk);
    EXPECT_TRUE(asked.response.needs_choice());
    EXPECT_EQ(asked.response.spend_options_size(), 2);
    EXPECT_FALSE(land->getTapped());
    EXPECT_EQ(totalPool(players[0]), 2);
}

} // namespace
