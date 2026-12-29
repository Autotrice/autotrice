/** @file t8_525_provoke_test.cpp
 *  @brief t8-525 Provoke keyword slice: K:Provoke expands into the attack trigger that untaps one creature
 *         defending player controls and makes it block. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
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

// Made-up cards in Forge syntax: the keyword line is exactly what the slice expands.
const char *kScripts[][2] = {
    {"provoker", "Name:Test Provoker\nManaCost:1 R\nTypes:Creature Human Warrior\nPT:2/2\nK:Provoke\n"},
    {"bogus", "Name:Test Bogus Provoker\nManaCost:1 R\nTypes:Creature Human Warrior\nPT:2/2\nK:Provoke:1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Provoker", "Test Bear"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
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

class ProvokeTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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

    void startGame(bool automate = true)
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

    /// Moves the first card called @p name from the library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, to)->getCards();
            CardToMove move;
            move.set_card_id(index); // hidden zones address a card by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, to), 0, 0),
                      Response::RespOk);
            for (Server_Card *moved : zone(player, to)->getCards()) {
                if (!before.contains(moved)) {
                    return moved;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    /// Declares @p card against @p defender and confirms the attackers.
    void declareAttack(Server_Card *card, int defender)
    {
        game->setActivePhase(kDeclareAttackers);
        Command_DeclareAttacker declareCmd;
        declareCmd.set_card_id(card->getId());
        declareCmd.set_defender_player_id(defender);
        declareCmd.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(declareCmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        Command_ConfirmCombat confirmCmd;
        confirmCmd.set_step(Command_ConfirmCombat::ATTACKERS);
        confirmCmd.set_unconfirm(false);
        GameEventStorage confirmed;
        EXPECT_EQ(players[0]->cmdConfirmCombat(confirmCmd, rc, confirmed), Response::RespOk);
        confirmed.sendToGame(game);
    }

    /// Declares @p card against @p defender and returns the offered trigger on player 0's stack.
    Server_Card *attack(Server_Card *card, int defender)
    {
        declareAttack(card, defender);
        for (Server_Card *each : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (each->isOfferedTrigger()) {
                return each;
            }
        }
        ADD_FAILURE() << "no trigger was offered";
        return nullptr;
    }

    /// Resolves the offered trigger as player 0; returns the prompt it asked.
    Event_PromptRequest resolve(Server_Card *offer, Response::ResponseCode expected = Response::RespOk)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(offer->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), expected);
        return requestOf(ges);
    }

    Response::ResponseCode answer(Server_Player *who, const Event_PromptRequest &request, int option)
    {
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(option);
        GameEventStorage ges;
        return who->cmdPromptResponse(reply, rc, ges);
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    int mustBlockBuffs() const
    {
        int count = 0;
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            count += buff.mustBlockAttackerCardId >= 0 ? 1 : 0;
        }
        return count;
    }

    EndOfTurnBuff mustBlockBuff() const
    {
        for (const EndOfTurnBuff &each : game->getEotBuffs()) {
            if (each.mustBlockAttackerCardId >= 0) {
                return each;
            }
        }
        return EndOfTurnBuff();
    }
};

} // namespace

TEST_F(ProvokeTest, KeywordLineIsRecognised)
{
    for (const char *name : {"Test Provoker", "Test Bogus Provoker"}) {
        const auto lookup = server.library.find(name);
        ASSERT_TRUE(lookup) << name;
        const QList<rules::KeywordSupport> lines = rules::checkSupport(lookup.script->faces[lookup.face]).keywordLines;
        ASSERT_EQ(lines.size(), 1) << name;
        EXPECT_TRUE(lines[0].recognised) << name;
        if (QString::fromLatin1(name) == QLatin1String("Test Provoker")) {
            EXPECT_TRUE(lines[0].parsed) << lines[0].reasons.join(",").toStdString();
            // The trigger the keyword expands into is checked like a printed one.
            const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[lookup.face]);
            ASSERT_FALSE(support.abilities.isEmpty());
            for (const rules::AbilitySupport &ability : support.abilities) {
                EXPECT_TRUE(ability.supported)
                    << ability.source.toStdString() << ": " << ability.reasons.join(",").toStdString();
            }
        } else {
            EXPECT_FALSE(lines[0].parsed) << "a parameter is another shape, not expanded";
            EXPECT_TRUE(lines[0].reasons.contains("keyword:Provoke.shape")) << lines[0].reasons.join(",").toStdString();
        }
    }
}

TEST_F(ProvokeTest, TheDefenderPicksACreatureThatUntapsAndMustBlock)
{
    startGame();
    Server_Card *provoker = put(players[0], "Test Provoker");
    Server_Card *tapped = put(players[1], "Test Bear");
    ASSERT_TRUE(provoker && tapped);
    tapped->setTapped(true);
    Server_Card *bystander = put(players[2], "Test Bear");
    ASSERT_TRUE(bystander);

    Server_Card *offer = attack(provoker, players[1]->getPlayerId());
    ASSERT_NE(offer, nullptr);
    const Event_PromptRequest request = resolve(offer);
    ASSERT_EQ(request.prompt().options_size(), 1) << "only the defending player's creatures";
    EXPECT_EQ(request.prompt().options(0).card_id(), tapped->getId());
    EXPECT_EQ(mustBlockBuffs(), 0) << "nothing happens until the target is answered";
    ASSERT_EQ(answer(players[0], request, 0), Response::RespOk);

    EXPECT_FALSE(tapped->getTapped()) << "Provoke untaps the chosen creature";
    ASSERT_EQ(mustBlockBuffs(), 1);
    const EndOfTurnBuff buff = mustBlockBuff();
    EXPECT_EQ(buff.targetCardId, tapped->getId());
    EXPECT_EQ(buff.targetPlayerId, players[1]->getPlayerId());
    EXPECT_EQ(buff.mustBlockAttackerCardId, provoker->getId());
    EXPECT_EQ(buff.mustBlockAttackerPlayerId, players[0]->getPlayerId());

    // The untap and the block requirement are one undo unit.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(tapped->getTapped());
    EXPECT_EQ(mustBlockBuffs(), 0);
}

TEST_F(ProvokeTest, AMissingTargetLeavesTheBoardAlone)
{
    startGame();
    Server_Card *provoker = put(players[0], "Test Provoker");
    ASSERT_NE(provoker, nullptr);
    // Every creature of the defending player is gone before the trigger resolves.
    Server_Card *offer = attack(provoker, players[1]->getPlayerId());
    ASSERT_NE(offer, nullptr);
    EXPECT_EQ(resolve(offer).prompt().options_size(), 0);
    EXPECT_EQ(mustBlockBuffs(), 0);
}

TEST_F(ProvokeTest, TheDefenderIsWarnedWhenTheChosenCreatureDoesNotBlock)
{
    startGame();
    Server_Card *provoker = put(players[0], "Test Provoker");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_TRUE(provoker && bear);

    Server_Card *offer = attack(provoker, players[1]->getPlayerId());
    ASSERT_NE(offer, nullptr);
    const Event_PromptRequest request = resolve(offer);
    ASSERT_EQ(request.prompt().options_size(), 1);
    ASSERT_EQ(answer(players[0], request, 0), Response::RespOk);
    ASSERT_EQ(mustBlockBuffs(), 1);

    game->setActivePhase(kDeclareBlockers);
    bool warned = false;
    for (const CombatIssue &issue :
         combatRestrictionIssues(game, server.library, game->getCombat().getAttacks(), false)) {
        warned = warned || issue.reason.contains("must block");
    }
    EXPECT_TRUE(warned) << "an able creature that doesn't block is reported";
}
