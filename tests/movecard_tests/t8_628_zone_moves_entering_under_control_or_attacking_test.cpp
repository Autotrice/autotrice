/** @file t8_628_zone_moves_entering_under_control_or_attacking_test.cpp
 *  @brief T8-628: a library search puts the found card onto the battlefield under a named player's control
 *  (`GainControl$ Targeted`, Yavimaya Dryad).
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
    {"ramp", "Name:Test Ramp\nManaCost:1 G\nTypes:Sorcery\n"
             "A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBSearch\n"
             "SVar:DBSearch:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Creature | "
             "ChangeNum$ 1 | GainControl$ Targeted | Tapped$ True\n"},
    {"betray", "Name:Test Betray\nManaCost:1 B\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
               "RememberChanged$ True | SubAbility$ DBChoose\n"
               "SVar:DBChoose:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ DBMove\n"
               "SVar:DBMove:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Battlefield | "
               "Defined$ Remembered | GainControl$ ChosenPlayer | SubAbility$ DBClean\n"
               "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Ramp", "Test Betray"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 32; ++i) {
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

class T8628Test : public ::testing::Test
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

    static Response::ResponseCode
    arrowToCard(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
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

TEST_F(T8628Test, SearchGainControlNamedPlayerIsSupported)
{
    auto reasons = [](const char *line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    EXPECT_EQ(reasons("DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Creature | "
                      "ChangeNum$ 1 | GainControl$ Targeted | Tapped$ True"),
              QStringList{});
    EXPECT_TRUE(reasons("DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | "
                        "ChangeNum$ 1 | GainControl$ Targeted")
                    .contains(QStringLiteral("param:ChangeZone.GainControl")));
    EXPECT_TRUE(reasons("DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Creature | "
                        "ChangeNum$ 1 | GainControl$ Opponent")
                    .contains(QStringLiteral("param:ChangeZone.GainControl")));
}

TEST_F(T8628Test, RememberedCardReturnsUnderChosenPlayerIsSupported)
{
    const auto face = rules::CardScript::parse(QString::fromLatin1(kScripts[2][1])).faces[0];
    for (const auto &a : rules::checkSupport(face).abilities) {
        EXPECT_TRUE(a.supported) << a.source.toStdString();
    }
    auto reasons = [](const char *line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    EXPECT_FALSE(reasons("DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Hand | Defined$ Remembered | "
                         "GainControl$ ChosenPlayer")
                     .isEmpty());
}

TEST_F(T8628Test, SearchedCardEntersUnderTheTargetedPlayersControl)
{
    {
        const auto face = rules::CardScript::parse(QString::fromLatin1(kScripts[1][1])).faces[0];
        for (const auto &a : rules::checkSupport(face).abilities) {
            EXPECT_TRUE(a.supported) << a.source.toStdString();
        }
    }
    startGame();
    Server_Card *spell = put(players[0], QStringLiteral("Test Ramp"), ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    const int before = count(players[1], ZoneNames::TABLE, "Test Bear");
    GameEventStorage asked;
    const Response::ResponseCode code = resolve(players[0], spell, asked);
    ASSERT_EQ(code, Response::RespOk) << "code " << int(code);
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_GT(request.prompt().options_size(), 0);
    {
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(0);
        ResponseContainer rc(0);
        GameEventStorage done;
        ASSERT_EQ(players[0]->cmdPromptResponse(reply, rc, done), Response::RespOk);
    }
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), before + 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    for (const Server_Card *card : players[1]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Test Bear")) {
            EXPECT_TRUE(card->getTapped()); // Tapped$ True survives the cross-player move's new card id
        }
    }

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), before);
}

TEST_F(T8628Test, ExiledCardReturnsUnderTheChosenOpponentsControl)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Betray"), ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(arrowToCard(players[0], spell, bear), Response::RespOk);
    const int before = count(players[0], ZoneNames::TABLE, "Test Bear");
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_GT(request.prompt().options_size(), 0);
    Command_PromptResponse reply;
    reply.set_prompt_id(request.prompt().prompt_id());
    reply.add_option(0);
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(reply, rc, done), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), before - 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear") + count(players[2], ZoneNames::TABLE, "Test Bear"), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), before);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear") + count(players[2], ZoneNames::TABLE, "Test Bear"), 0);
}
