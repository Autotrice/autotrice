/** @file train_t6_remember_other_producers_b_test.cpp
 *  @brief The remaining Remember* producers: Phases' RememberAffected / RememberValids and AlterAttribute's
 *         RememberAltered. Each is read by the next link of the same resolve (Defined$ Remembered, Remembered$Amount).
 *         Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"phaser", "Name:Test Phaser\nManaCost:0\nTypes:Artifact\n"
               "A:AB$ Phases | Cost$ 0 | ValidTgts$ Creature | RememberAffected$ True | SubAbility$ DBDraw\n"
               "A:AB$ Phases | Cost$ 0 | ValidTgts$ Opponent | AllValid$ Creature.TargetedPlayerCtrl | "
               "RememberValids$ True | SubAbility$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | NumCards$ X\n"
               "SVar:X:Remembered$Amount\n"},
    {"suspecter", "Name:Test Suspecter\nManaCost:0\nTypes:Artifact\n"
                  "A:AB$ AlterAttribute | Cost$ 0 | Defined$ Self | Attributes$ Suspected | RememberAltered$ True | "
                  "SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | NumCards$ X\n"
                  "SVar:X:Remembered$Amount\n"},
    {"chooser", "Name:Test Chooser\nManaCost:0\nTypes:Artifact\n"
                "A:AB$ ChooseSource | Cost$ 0 | Choices$ Creature | RememberChosen$ True | SubAbility$ DBPutCounter\n"
                "A:AB$ ChooseNumber | Cost$ 0 | Min$ 1 | Max$ 3 | RememberChosen$ True | SubAbility$ DBDraw\n"
                "SVar:DBPutCounter:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1\n"
                "SVar:DBDraw:DB$ Draw | NumCards$ X\n"
                "SVar:X:Count$RememberedNumber\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Phaser", "Test Suspecter", "Test Chooser", "Test Bear"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The reason of a RESOLVE_REFUSED notice in @p ges, for diagnosing a failed resolve.
QString refusalReason(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
            if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(notice.reason());
            }
        }
    }
    return {};
}

class RememberOtherProducersBT6Test : public ::testing::Test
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library onto the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *table = zone(player, ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(i); // the library addresses cards by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
            return table->getCards().last();
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode activate(Server_Card *card, GameEventStorage &ges, int abilityIndex = 0)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(abilityIndex);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    void drawCardArrow(Server_Card *from, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    void drawPlayerArrow(Server_Card *from, Server_Player *targetPlayer)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    Response::ResponseCode resolve(Server_Card *token, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    /// The prompt asked of the responder in @p ges.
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

    Response::ResponseCode answer(unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse reply;
        reply.set_prompt_id(promptId);
        for (unsigned option : options) {
            reply.add_option(option);
        }
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(reply, rc, ges);
    }

    static int handSize(const Server_Player *player)
    {
        return zone(const_cast<Server_Player *>(player), ZoneNames::HAND)->getCards().size();
    }
};

TEST_F(RememberOtherProducersBT6Test, PhasesRememberAffectedIsReadByTheNextLink)
{
    startGame();
    Server_Card *phaser = put(players[0], QStringLiteral("Test Phaser"));
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_NE(phaser, nullptr);
    ASSERT_NE(bear, nullptr);
    const int hand = handSize(players[0]);

    GameEventStorage activated;
    ASSERT_EQ(activate(phaser, activated, 0), Response::RespOk);
    drawCardArrow(stackTop(), bear);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    EXPECT_TRUE(bear->getPhasedOut());
    EXPECT_EQ(handSize(players[0]), hand + 1); // Remembered$Amount was the one phased permanent
}

TEST_F(RememberOtherProducersBT6Test, PhasesRememberValidsIsReadByTheNextLink)
{
    startGame();
    Server_Card *phaser = put(players[0], QStringLiteral("Test Phaser"));
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_NE(phaser, nullptr);
    ASSERT_NE(bear, nullptr);
    const int hand = handSize(players[0]);

    GameEventStorage activated;
    ASSERT_EQ(activate(phaser, activated, 1), Response::RespOk);
    drawPlayerArrow(stackTop(), players[1]);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    EXPECT_TRUE(bear->getPhasedOut());
    EXPECT_EQ(handSize(players[0]), hand + 1);
}

TEST_F(RememberOtherProducersBT6Test, AlterAttributeRememberAlteredIsReadByTheNextLink)
{
    startGame();
    Server_Card *suspecter = put(players[0], QStringLiteral("Test Suspecter"));
    ASSERT_NE(suspecter, nullptr);
    const int hand = handSize(players[0]);

    GameEventStorage activated;
    ASSERT_EQ(activate(suspecter, activated, 0), Response::RespOk);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    EXPECT_TRUE(suspecter->isSuspected());
    EXPECT_EQ(handSize(players[0]), hand + 1); // Remembered$Amount was the one altered card
}

TEST_F(RememberOtherProducersBT6Test, ChooseSourceRememberChosenIsReadByTheNextLink)
{
    startGame();
    Server_Card *chooser = put(players[0], QStringLiteral("Test Chooser"));
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_NE(chooser, nullptr);
    ASSERT_NE(bear, nullptr);

    GameEventStorage activated;
    ASSERT_EQ(activate(chooser, activated, 0), Response::RespOk);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    // The one creature is the source chosen, and the next link put a counter on it.
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("P1P1"))), 1);
}

TEST_F(RememberOtherProducersBT6Test, ChooseNumberRememberChosenIsReadByTheNextLink)
{
    startGame();
    Server_Card *chooser = put(players[0], QStringLiteral("Test Chooser"));
    ASSERT_NE(chooser, nullptr);
    const int hand = handSize(players[0]);

    GameEventStorage activated;
    ASSERT_EQ(activate(chooser, activated, 1), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(stackTop(), asked), Response::RespOk) << refusalReason(asked).toStdString();
    const Event_PromptRequest prompt = requestOf(asked);
    ASSERT_TRUE(prompt.has_prompt());
    GameEventStorage answered;
    ASSERT_EQ(answer(prompt.prompt().prompt_id(), {1}, answered), Response::RespOk) // the second option: 2
        << refusalReason(answered).toStdString();
    EXPECT_EQ(handSize(players[0]), hand + 2);
}

} // namespace
