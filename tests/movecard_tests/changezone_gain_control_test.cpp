/** @file changezone_gain_control_test.cpp
 *  @brief W15-GAINCONTROL: `GainControl$` on a pick from a graveyard (any graveyard, or DefinedPlayer$'s) and the
 *  parent link's player on a targeted return ("target opponent ... under their control").
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0; ///< how often something drew a number (a shuffle draws one per card)
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    {"zombie", "Name:Test Zombie\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"},
    {"steal", "Name:Test Steal\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Zombie | "
              "GainControl$ True | Hidden$ True | Mandatory$ True\n"},
    {"give", "Name:Test Give\nManaCost:1 B\nTypes:Sorcery\n"
             "A:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBReturn\n"
             "SVar:DBReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | "
             "DefinedPlayer$ ParentTarget | ValidTgts$ Creature.YouOwn | GainControl$ ParentTarget\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Steal", "Test Give", "Test Zombie"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class ChangeZoneGainControlTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode
    arrowToPlayer(Server_Player *player, const Server_Card *spell, const Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(const Server_Player *player, const char *zone, const QString &name)
    {
        int found = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            found += card->getName() == name ? 1 : 0;
        }
        return found;
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *spell, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }
};

} // namespace

TEST_F(ChangeZoneGainControlTest, SupportCheck)
{
    auto reasons = [](const char *line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    EXPECT_EQ(reasons("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Creature | "
                      "DefinedPlayer$ Opponent | Chooser$ You | GainControl$ True | Hidden$ True"),
              QStringList{});
    EXPECT_TRUE(reasons("DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature | "
                        "GainControl$ True | Hidden$ True")
                    .contains(QStringLiteral("param:ChangeZone.GainControl")));
    // #2403 reads a single named taker (ChosenPlayer, ...) on a targeted card leaving a graveyard; a word that names
    // several players still names no one taker.
    EXPECT_EQ(reasons("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                      "GainControl$ ChosenPlayer"),
              QStringList{});
    EXPECT_TRUE(reasons("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                        "GainControl$ Opponent")
                    .contains(QStringLiteral("param:ChangeZone.GainControl")));
    EXPECT_TRUE(reasons("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                        "DefinedPlayer$ Opponent")
                    .contains(QStringLiteral("param:ChangeZone.DefinedPlayer")));
}

TEST_F(ChangeZoneGainControlTest, PicksFromAnyGraveyardUnderTheCastersControl)
{
    startGame();
    put(players[0], QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    put(players[1], QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Steal"), ZoneNames::STACK);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_EQ(request.prompt().options_size(), 2);
    int theirs = -1;
    for (int i = 0; i < request.prompt().options_size(); ++i) {
        if (request.prompt().options(i).player_id() == players[1]->getPlayerId()) {
            theirs = i;
        }
    }
    ASSERT_GE(theirs, 0);
    Command_PromptResponse reply;
    reply.set_prompt_id(request.prompt().prompt_id());
    reply.add_option(theirs);
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(reply, rc, done), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Zombie"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Zombie"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Zombie"), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Zombie"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Zombie"), 1);
}

TEST_F(ChangeZoneGainControlTest, TheTargetOpponentGetsTheReturnedCreature)
{
    startGame();
    Server_Card *dead = put(players[0], QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Give"), ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[0]->getPlayerId());
    arrow.set_target_zone(ZoneNames::GRAVE);
    arrow.set_target_card_id(dead->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], spell, done), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Zombie"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Zombie"), 0);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Zombie"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Zombie"), 1);
}
