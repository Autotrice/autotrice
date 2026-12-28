/** @file t6_tgt_validtgts_on_untargeted_apis_b_test.cpp
 *  @brief TGT-VALIDTGTS-ON-UNTARGETED second pass: `ValidTgts$ Player` on Shuffle and Scry. The targeted player is who
 *         shuffles or scries, so the arrow is read and the prompt goes to them. Card targets, a mixed selector and
 *         an optional arrow stay manual. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_shuffle.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp for grouped tests; this one is standalone.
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
    {"scry_target", "Name:Test Scry Target\nManaCost:U\nTypes:Sorcery\nA:SP$ Scry | ScryNum$ 2 | ValidTgts$ Player\n"},
    {"shuffle_target", "Name:Test Shuffle Target\nManaCost:R\nTypes:Instant\nA:SP$ Shuffle | ValidTgts$ Player\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Scry Target", "Test Shuffle Target"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ValidTgtsOnUntargetedApisSecondPassTest : public ::testing::Test
{
public:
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QList<int> library(Server_Player *player)
    {
        QList<int> result;
        for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

TEST_F(ValidTgtsOnUntargetedApisSecondPassTest, SupportChecks)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // A player-only arrow names who shuffles or scries: the handlers act for that player.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Shuffle | ValidTgts$ Player")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Shuffle | ValidTgts$ Opponent")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Scry | ScryNum$ 2 | ValidTgts$ Player")), QStringList{});
    // A card target, a mixed selector, several targets and an optional arrow stay manual.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Shuffle | ValidTgts$ Creature")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Scry | ScryNum$ 2 | ValidTgts$ Creature")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ Scry | ScryNum$ 2 | ValidTgts$ Player,Creature")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Shuffle | ValidTgts$ Player | TargetMax$ 2")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ Scry | ScryNum$ 2 | ValidTgts$ Player | TargetMin$ 0")).isEmpty());
}

TEST_F(ValidTgtsOnUntargetedApisSecondPassTest, ScryTargetedPlayerScriesAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Scry Target", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    const QList<int> casterBefore = library(players[0]);
    const QList<int> targetBefore = library(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const unsigned pid = game->getPendingResolve()->promptId;
    EXPECT_EQ(game->getPendingResolve()->spec.responderId, players[1]->getPlayerId())
        << "the targeted player answers the scry";
    // The caster cannot answer a prompt owned by the targeted player.
    GameEventStorage wrongPlayer;
    EXPECT_NE(answer(players[0], pid, {0}, wrongPlayer), Response::RespOk);

    GameEventStorage done;
    ASSERT_EQ(answer(players[1], pid, {0}, done), Response::RespOk);
    EXPECT_EQ(library(players[0]), casterBefore) << "the caster's library is untouched";
    EXPECT_EQ(library(players[1]).size(), targetBefore.size());
    EXPECT_NE(library(players[1]), targetBefore) << "the targeted player's top card went to the bottom";

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[1]), targetBefore);
}

TEST_F(ValidTgtsOnUntargetedApisSecondPassTest, ShuffleTargetedPlayerShufflesAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Shuffle Target", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    const QList<int> casterBefore = library(players[0]);
    const QList<int> targetBefore = library(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    bool shuffledTarget = false;
    bool shuffledCaster = false;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (!event.HasExtension(Event_Shuffle::ext)) {
            continue;
        }
        const int who = event.player_id();
        shuffledTarget = shuffledTarget || who == players[1]->getPlayerId();
        shuffledCaster = shuffledCaster || who == players[0]->getPlayerId();
    }
    EXPECT_TRUE(shuffledTarget) << "the targeted player shuffles their library";
    EXPECT_FALSE(shuffledCaster) << "not the caster";
    EXPECT_EQ(library(players[0]), casterBefore);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[1]), targetBefore) << "undo restores the order the shuffle replaced";
}

} // namespace
