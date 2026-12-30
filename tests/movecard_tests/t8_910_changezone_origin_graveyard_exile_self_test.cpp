/** @file t8_910_changezone_origin_graveyard_exile_self_test.cpp
 *  @brief TRAIN-T8-910-CHANGEZONE-ORIGIN-GRAVEYARD-EXILE-SELF: Focused slice tests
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
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
    {"immortal", "Name:Test Immortal\nManaCost:1 G\nTypes:Creature Mutant\nPT:2/1\n"
                 "A:AB$ ChangeZone | Cost$ 0 | Origin$ Graveyard,Exile | Destination$ Battlefield | "
                 "ActivationZone$ Graveyard | AdditionalActivationZone$ Exile | Tapped$ True\n"},
    {"homing", "Name:Test Homing\nManaCost:1 G\nTypes:Creature Beast\nPT:2/2\n"
               "A:AB$ ChangeZone | Cost$ 0 | Origin$ Graveyard,Exile | Destination$ Hand | "
               "ActivationZone$ Graveyard | AdditionalActivationZone$ Exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Immortal", "main");
    deck.addCard("Test Homing", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8910ChangezoneOriginGraveyardExileSelfTest : public ::testing::Test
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

bool supported(const char *text)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(text)).faces[0]);
    for (const auto &a : s.abilities) {
        if (!a.supported) {
            return false;
        }
    }
    return !s.abilities.isEmpty();
}

TEST(T8910Support, ActivatedSelfCardReturnFromGraveyardOrExileIsSupported)
{
    EXPECT_TRUE(supported("Name:Mister Immortal\nManaCost:1 G\nTypes:Creature Mutant\nPT:2/1\n"
                          "A:AB$ ChangeZone | Cost$ 2 G | Origin$ Graveyard,Exile | Destination$ Battlefield | "
                          "ActivationZone$ Graveyard | AdditionalActivationZone$ Exile | Tapped$ True\n"));
}

// A Discarded trigger is not watched as a leaver and has no source permanent to resolve Defined$ Self against, so
// the server cannot run it: it stays refused.
TEST(T8910Support, DiscardedTriggerSelfReturnStaysRefused)
{
    EXPECT_FALSE(supported("Name:Quagnoth\nManaCost:5 G\nTypes:Creature Beast\nPT:4/5\n"
                           "T:Mode$ Discarded | ValidCard$ Card.Self | ValidCause$ SpellAbility.OppCtrl | "
                           "Execute$ TrigReturn | TriggerDescription$ x\n"
                           "SVar:TrigReturn:DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Hand\n"));
}

TEST(T8910Support, PickAcrossBothZonesStaysRefused)
{
    EXPECT_FALSE(supported("Name:T\nManaCost:B\nTypes:Sorcery\n"
                           "A:SP$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Hand | ChangeType$ Creature\n"));
}

class T8910ChangezoneOriginGraveyardExileSelfRun : public T8910ChangezoneOriginGraveyardExileSelfTest
{
protected:
    /// Puts @p name into @p to (graveyard or exile) from hand/library and returns it.
    Server_Card *placeIn(const QString &name, const char *to)
    {
        return put(players[0], name, to);
    }

    Response::ResponseCode activate(Server_Card *card, const char *zoneName, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_zone(zoneName);
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    void returnsTapped(const char *from)
    {
        startGame();
        Server_Card *card = placeIn(QStringLiteral("Test Immortal"), from);
        ASSERT_NE(card, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(activate(card, from, ges), Response::RespOk);
        Server_Card *ability = stackTop();
        ASSERT_NE(ability, nullptr);
        GameEventStorage res;
        ASSERT_EQ(resolve(players[0], ability, res), Response::RespOk);
        Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
        ASSERT_TRUE(table->getCards().contains(card));
        EXPECT_TRUE(card->getTapped());
        EXPECT_FALSE(zone(players[0], from)->getCards().contains(card));
        GameEventStorage undo;
        ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
        EXPECT_TRUE(zone(players[0], from)->getCards().contains(card));
        EXPECT_FALSE(table->getCards().contains(card));
    }
};

TEST_F(T8910ChangezoneOriginGraveyardExileSelfRun, ReturnsTappedFromGraveyardAndUndoes)
{
    returnsTapped(ZoneNames::GRAVE);
}

TEST_F(T8910ChangezoneOriginGraveyardExileSelfRun, ReturnsTappedFromExileAndUndoes)
{
    returnsTapped(ZoneNames::EXILE);
}

TEST_F(T8910ChangezoneOriginGraveyardExileSelfRun, ReturnsToHandFromEitherZoneAndUndoes)
{
    for (const char *from : {ZoneNames::GRAVE, ZoneNames::EXILE}) {
        startGame();
        Server_Card *card = placeIn(QStringLiteral("Test Homing"), from);
        ASSERT_NE(card, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(activate(card, from, ges), Response::RespOk);
        GameEventStorage res;
        ASSERT_EQ(resolve(players[0], stackTop(), res), Response::RespOk);
        EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().contains(card)) << from;
        GameEventStorage undo;
        ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
        EXPECT_TRUE(zone(players[0], from)->getCards().contains(card)) << from;
        EXPECT_FALSE(zone(players[0], ZoneNames::HAND)->getCards().contains(card)) << from;
        delete game;
        game = nullptr;
    }
}

TEST_F(T8910ChangezoneOriginGraveyardExileSelfRun, CardAlreadyLeftBothZonesIsNoOp)
{
    startGame();
    Server_Card *card = placeIn(QStringLiteral("Test Homing"), ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activate(card, ZoneNames::GRAVE, ges), Response::RespOk);
    Server_Card *ability = stackTop();
    ASSERT_NE(ability, nullptr);
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage mv;
    ASSERT_EQ(
        players[0]->moveCard(mv, zone(players[0], ZoneNames::GRAVE), {&move}, zone(players[0], ZoneNames::HAND), 0, 0),
        Response::RespOk);
    GameEventStorage res;
    ASSERT_EQ(resolve(players[0], ability, res), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().count(card), 1);
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().contains(card));
}

} // namespace
