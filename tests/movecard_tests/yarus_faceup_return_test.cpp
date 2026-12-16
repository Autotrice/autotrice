/** @file yarus_faceup_return_test.cpp
 *  @brief Yarus dies-return chain end to end: Yarus dies-return chain end to end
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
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
    // The Yarus shape: a creature of yours dies, it returns face down, and is turned face up if it is a permanent.
    {"roar", "Name:Test Roar\nManaCost:3 G\nTypes:Enchantment\n"
             "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.YouCtrl | "
             "TriggerZones$ Battlefield | Execute$ TrigReturn\n"
             "SVar:TrigReturn:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | "
             "Destination$ Battlefield | FaceDown$ True | ConditionDefined$ TriggeredCard | ConditionPresent$ "
             "Card.Permanent | RememberChanged$ True | SubAbility$ DBFlip\n"
             "SVar:DBFlip:DB$ SetState | Defined$ Remembered | Mode$ TurnFaceUp | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // Control: the same return with no turn-up link, so the card stays face down.
    {"roardown", "Name:Test Roar Down\nManaCost:3 G\nTypes:Enchantment\n"
                 "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.YouCtrl | "
                 "TriggerZones$ Battlefield | Execute$ TrigReturn\n"
                 "SVar:TrigReturn:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | "
                 "Destination$ Battlefield | FaceDown$ True | ConditionDefined$ TriggeredCard | "
                 "ConditionPresent$ Card.Permanent | RememberChanged$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i == 0 ? "Test Roar" : i == 1 ? "Test Roar Down" : "Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class YarusFaceupReturnTest : public ::testing::Test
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

    Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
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
                    game->offerTriggers(ges);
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

    static Response::ResponseCode moveToGrave(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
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

/// Puts @p name onto the battlefield, kills the first Test Bear there and returns the offered dies trigger.
#define DIE_AND_OFFER_FROM(var, roarName)                                                                              \
    Server_Card *var = nullptr;                                                                                        \
    {                                                                                                                  \
        ASSERT_NE(put(players[0], roarName), nullptr);                                                                 \
        Server_Card *bear = put(players[0], "Test Bear");                                                              \
        ASSERT_NE(bear, nullptr);                                                                                      \
        GameEventStorage ges;                                                                                          \
        ASSERT_EQ(moveToGrave(players[0], bear, ges), Response::RespOk);                                               \
        for (Server_Card * cand : zone(players[0], ZoneNames::STACK)->getCards()) {                                    \
            if (cand->isOfferedTrigger()) {                                                                            \
                var = cand;                                                                                            \
            }                                                                                                          \
        }                                                                                                              \
        ASSERT_NE(var, nullptr) << "no dies trigger offered";                                                          \
    }

#define DIE_AND_OFFER(var) DIE_AND_OFFER_FROM(var, "Test Roar")

static Server_Card *bearOnTable(Server_Player *p)
{
    for (Server_Card *c : p->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (c->getName() == QStringLiteral("Test Bear")) {
            return c;
        }
    }
    return nullptr;
}

TEST_F(YarusFaceupReturnTest, ReturnsFaceDownThenTurnsFaceUp)
{
    startGame();
    DIE_AND_OFFER(offer);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << noticeText(ges).toStdString();
    Server_Card *back = bearOnTable(players[0]);
    ASSERT_NE(back, nullptr);
    EXPECT_FALSE(back->getFaceDown()) << "the permanent card is turned face up after the face-down return";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(YarusFaceupReturnTest, WithoutTheTurnUpLinkTheCardStaysFaceDown)
{
    startGame();
    DIE_AND_OFFER_FROM(offer, "Test Roar Down");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << noticeText(ges).toStdString();
    Server_Card *back = bearOnTable(players[0]);
    ASSERT_NE(back, nullptr);
    EXPECT_TRUE(back->getFaceDown()) << "it came back face down; only the SetState link turns it up";
}

TEST_F(YarusFaceupReturnTest, UndoPutsTheCardBackInTheGraveyardAsOneUnit)
{
    startGame();
    DIE_AND_OFFER(offer);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(bearOnTable(players[0]), nullptr);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(bearOnTable(players[0]), nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_FALSE(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getFaceDown());
}

TEST_F(YarusFaceupReturnTest, AutomationOffOffersNothing)
{
    startGame(false, false);
    ASSERT_NE(put(players[0], "Test Roar"), nullptr);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(c->isOfferedTrigger());
    }
}

} // namespace
