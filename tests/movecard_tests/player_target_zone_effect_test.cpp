/** @file player_target_zone_effect_test.cpp
 *  @brief M2-1: player targets on ChangeZone and Effect (27 cards): M2-1: player targets on ChangeZone and Effect (27
 * cards) Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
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
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    // "Target opponent exiles a nonland card from their hand or graveyard" (the caster chooses).
    {"pry", "Name:Test Pry\nManaCost:1 B\nTypes:Sorcery\n"
            "A:SP$ ChangeZone | Origin$ Hand,Graveyard | Destination$ Exile | ValidTgts$ Opponent | "
            "DefinedPlayer$ Targeted | Chooser$ You | ChangeType$ Card.nonLand | ChangeNum$ 1\n"},
    // An effect that remembers whichever it targets, a card or a player; the static reads the remembered card.
    {"mark", "Name:Test Mark\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ Effect | ValidTgts$ Any | RememberObjects$ Targeted | StaticAbilities$ Wings | Duration$ EOT\n"
             "SVar:Wings:Mode$ Continuous | Affected$ Creature.IsRemembered | AddKeyword$ Flying\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Pry", "Test Mark", "Test Elf", "Test Elf"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 26; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayerTargetZoneEffectTest : public ::testing::Test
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

static Event_PromptRequest requestOf(const GameEventStorage &ges)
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

static void aimAtPlayer(Server_Player *caster, Server_Card *spell, Server_Player *target)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(caster->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(target->getPlayerId());
    cmd.set_target_card_id(-1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
}

static void aimAtCard(Server_Player *caster, Server_Card *spell, Server_Card *card)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(caster->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
    cmd.set_target_zone(ZoneNames::TABLE);
    cmd.set_target_card_id(card->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
}

static int size(Server_Player *player, const char *zoneName)
{
    return player->getZones().value(zoneName)->getCards().size();
}

static int named(Server_Player *player, const char *zoneName, const QString &name)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(zoneName)->getCards()) {
        n += card->getName() == name;
    }
    return n;
}

TEST_F(PlayerTargetZoneEffectTest, HandOrGraveyardPickTakesACardFromTheGraveyardAndUndoes)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::HAND);
    put(players[1], "Test Elf", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Pry", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aimAtPlayer(players[0], spell, players[1]);
    const int hand = size(players[1], ZoneNames::HAND);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_EQ(request.prompt().options_size(), hand + 1) << "every card of the hand and the graveyard is offered";
    EXPECT_EQ(size(players[1], ZoneNames::EXILE), 0) << "nothing moves until the caster answers";

    // The graveyard cards follow the hand ones.
    Command_PromptResponse reply;
    reply.set_prompt_id(request.prompt().prompt_id());
    reply.add_option(hand);
    ResponseContainer rc(0);
    GameEventStorage wrong;
    EXPECT_NE(players[1]->cmdPromptResponse(reply, rc, wrong), Response::RespOk) << "the target doesn't choose";
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(reply, rc, done), Response::RespOk);
    EXPECT_EQ(named(players[1], ZoneNames::EXILE, "Test Elf"), 1);
    EXPECT_EQ(named(players[1], ZoneNames::GRAVE, "Test Elf"), 0);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(named(players[1], ZoneNames::GRAVE, "Test Elf"), 1);
    EXPECT_EQ(size(players[1], ZoneNames::EXILE), 0);
}

TEST_F(PlayerTargetZoneEffectTest, HandOrGraveyardPickTakesACardFromTheHandAndUndoes)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::HAND);
    put(players[1], "Test Elf", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Pry", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aimAtPlayer(players[0], spell, players[1]);
    const int hand = size(players[1], ZoneNames::HAND);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_GE(request.prompt().options_size(), 1);
    Command_PromptResponse reply;
    reply.set_prompt_id(request.prompt().prompt_id());
    reply.add_option(0);
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(reply, rc, done), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::EXILE), 1);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand - 1);
    EXPECT_EQ(named(players[1], ZoneNames::GRAVE, "Test Elf"), 1) << "the graveyard card stays";

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand);
}

TEST_F(PlayerTargetZoneEffectTest, HandOrGraveyardPickWithAutomationOffMovesNothing)
{
    startGame(false, false);
    put(players[1], "Test Bear", ZoneNames::HAND);
    put(players[1], "Test Elf", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Pry", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aimAtPlayer(players[0], spell, players[1]);
    const int hand = size(players[1], ZoneNames::HAND);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(size(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand);
    EXPECT_EQ(named(players[1], ZoneNames::GRAVE, "Test Elf"), 1);
}

TEST_F(PlayerTargetZoneEffectTest, EffectRemembersATargetedPlayerAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Mark", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aimAtPlayer(players[0], spell, players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const EffectStatic &entry = game->getEffectStatics().first();
    EXPECT_TRUE(entry.remembersPlayer);
    EXPECT_EQ(entry.rememberedPlayers, QList<int>{players[1]->getPlayerId()});

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(PlayerTargetZoneEffectTest, EffectRemembersATargetedCardAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], "Test Mark", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aimAtCard(players[0], spell, bear);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const EffectStatic &entry = game->getEffectStatics().first();
    EXPECT_FALSE(entry.remembersPlayer);
    EXPECT_TRUE(entry.rememberedPlayers.isEmpty());
    ASSERT_EQ(entry.remembered.size(), 1);
    EXPECT_EQ(entry.remembered.first().card, bear);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(PlayerTargetZoneEffectTest, EffectWithAutomationOffRemembersNothing)
{
    startGame(false, false);
    Server_Card *spell = put(players[0], "Test Mark", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aimAtPlayer(players[0], spell, players[1]);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

} // namespace
