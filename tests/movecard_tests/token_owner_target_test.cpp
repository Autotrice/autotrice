/** @file token_owner_target_test.cpp
 *  @brief S4b2: targeted token creation and token-owner forms (a targeted player, the targeted player and you, a chosen
 *         player and you, the parent link's target)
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
    {"aim", "Name:Test Aim\nManaCost:1 R\nTypes:Sorcery\n"
            "A:SP$ Token | ValidTgts$ Player | TargetUnique$ True | TokenOwner$ ThisTargetedPlayer | TokenAmount$ 2 | "
            "TokenScript$ c_a_gem\n"},
    {"both", "Name:Test Both\nManaCost:1 R\nTypes:Sorcery\n"
             "A:SP$ Token | ValidTgts$ Opponent | TokenOwner$ TargetedAndYou | TokenScript$ c_a_gem\n"},
    {"parent", "Name:Test Parent\nManaCost:1 R\nTypes:Sorcery\n"
               "A:SP$ DealDamage | ValidTgts$ Player | NumDmg$ 1 | SubAbility$ DBToken\n"
               "SVar:DBToken:DB$ Token | TokenScript$ c_a_gem | TokenAmount$ 2 | TokenOwner$ ParentTarget\n"},
    {"chosen", "Name:Test Chosen\nManaCost:1 R\nTypes:Sorcery\n"
               "A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ DBToken\n"
               "SVar:DBToken:DB$ Token | TokenAmount$ 3 | TokenScript$ c_a_gem | TokenOwner$ .Chosen,You\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Aim", "Test Both", "Test Parent", "Test Chosen"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 26; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TokenOwnerTargetTest : public ::testing::Test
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
        server.library.addTokenScript("c_a_gem", "Name:Gem Token\nManaCost:no cost\nTypes:Artifact Gem\n");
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

static int gems(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += card->getTokenScript() == QLatin1String("c_a_gem") ? 1 : 0;
    }
    return n;
}

static Response::ResponseCode
arrowToPlayer(Server_Game *game, Server_Player *from, Server_Card *spell, Server_Player *to)
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
    cmd->set_start_player_id(from->getPlayerId());
    cmd->set_start_zone(ZoneNames::STACK);
    cmd->set_start_card_id(spell->getId());
    cmd->set_target_player_id(to->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    const Response::ResponseCode code = from->processGameCommand(command, rc, ges);
    ges.sendToGame(game);
    return code;
}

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

// ThisTargetedPlayer (with TargetUnique$): the targeted player makes the tokens, not the caster; undo removes them.
TEST_F(TokenOwnerTargetTest, TheTargetedPlayerMakesTheTokensAndUndoRemovesThem)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Aim", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(game, players[0], spell, players[2]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(gems(players[2]), 2);
    EXPECT_EQ(gems(players[0]), 0);
    EXPECT_EQ(gems(players[1]), 0);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(gems(players[2]), 0);
}

// Without a target nothing is made (the spell resolves manually, no tokens appear for the caster instead).
TEST_F(TokenOwnerTargetTest, NoTargetMakesNoTokens)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Aim", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(gems(players[0]) + gems(players[1]) + gems(players[2]), 0);
}

// TargetedAndYou: the targeted opponent and the caster each make one.
TEST_F(TokenOwnerTargetTest, TheTargetAndTheCasterEachMakeOne)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Both", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(game, players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(gems(players[0]), 1);
    EXPECT_EQ(gems(players[1]), 1);
    EXPECT_EQ(gems(players[2]), 0);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(gems(players[0]) + gems(players[1]), 0);
}

// ParentTarget: the player the damage link targeted makes the tokens in the next link.
TEST_F(TokenOwnerTargetTest, TheParentLinksTargetMakesTheTokens)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Parent", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(game, players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(gems(players[1]), 2);
    EXPECT_EQ(gems(players[0]), 0);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(gems(players[1]), 0);
}

// `.Chosen,You`: the chosen opponent and the caster each make three.
TEST_F(TokenOwnerTargetTest, TheChosenPlayerAndTheCasterEachMakeTokens)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Chosen", ZoneNames::STACK);
    ResponseContainer rc(0);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    const Event_PromptRequest who = requestOf(asked);
    ASSERT_EQ(who.prompt().options_size(), 2);
    Command_PromptResponse pick;
    pick.set_prompt_id(who.prompt().prompt_id());
    pick.add_option(1);
    GameEventStorage chosen;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, chosen), Response::RespOk);
    EXPECT_EQ(gems(players[0]), 3);
    EXPECT_EQ(gems(players[1]), 0);
    EXPECT_EQ(gems(players[2]), 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(gems(players[0]) + gems(players[2]), 0);
}

} // namespace
