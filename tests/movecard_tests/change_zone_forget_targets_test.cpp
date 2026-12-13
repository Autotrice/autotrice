/** @file change_zone_forget_targets_test.cpp
 *  @brief Targeted ChangeZone ForgetOtherTargets$ beside RememberTargets$: a flicker drops the cards remembered
 *  earlier in the spell. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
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
    {"flick", "Name:Test Flick\nManaCost:U\nTypes:Instant\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | Hidden$ True | ChangeType$ Golem.YouOwn | "
              "ChangeNum$ 1 | Mandatory$ True | RememberChanged$ True | SubAbility$ DBExile\n"
              "SVar:DBExile:DB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
              "RememberTargets$ True | ForgetOtherTargets$ True | SubAbility$ DBReturn\n"
              "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ All | Destination$ Battlefield\n"},
    {"keep", "Name:Test Keep\nManaCost:U\nTypes:Instant\n"
             "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | Hidden$ True | ChangeType$ Golem.YouOwn | "
             "ChangeNum$ 1 | Mandatory$ True | RememberChanged$ True | SubAbility$ DBExile\n"
             "SVar:DBExile:DB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
             "RememberTargets$ True | SubAbility$ DBReturn\n"
             "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ All | Destination$ Battlefield\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Artifact Creature Golem\nPT:3/3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Flick", "Test Keep"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Golem", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneForgetTargetsTest : public ::testing::Test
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
    }

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static QList<int> library(Server_Player *player)
    {
        return ids(player->getZones().value(ZoneNames::DECK));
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *card)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(card->getZone()->getName().toStdString());
        cmd.set_target_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

/// Moves the first card called @p name from the library to @p zoneName.
Server_Card *put(Server_Player *player, const QString &name, const QString &zoneName)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    Server_CardZone *target = player->getZones().value(zoneName);
    const QList<Server_Card *> cards = deck->getCards();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i]->getName() == name) {
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, target, 0, 0), Response::RespOk);
            return target->getCards().last();
        }
    }
    ADD_FAILURE() << "no " << name.toStdString();
    return nullptr;
}

int count(Server_Player *player, const QString &zoneName, const QString &name)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(zoneName)->getCards()) {
        n += card->getName() == name ? 1 : 0;
    }
    return n;
}

QStringList reasonsFor(const char *link)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(link));
}

TEST_F(ChangeZoneForgetTargetsTest, SupportCheck)
{
    const QStringList blocked{QStringLiteral("param:ChangeZone.ForgetOtherTargets")};
    EXPECT_EQ(reasonsFor("DB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
                         "RememberTargets$ True | ForgetOtherTargets$ True"),
              QStringList{});
    EXPECT_EQ(reasonsFor("DB$ ChangeZone | ValidTgts$ Permanent.Other+YouCtrl | Origin$ Battlefield | "
                         "Destination$ Exile | RememberTargets$ True | ForgetOtherTargets$ True | AILogic$ BounceOnce"),
              QStringList{});
    // Alone, or with another value, it stays manual; a False beside the other key does not undo it.
    EXPECT_EQ(reasonsFor("DB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
                         "ForgetOtherTargets$ True"),
              blocked);
    EXPECT_EQ(reasonsFor("DB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
                         "RememberTargets$ True | ForgetOtherTargets$ False"),
              blocked);
    EXPECT_EQ(reasonsFor("DB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
                         "RememberTargets$ True | ForgetOtherTargets$ Yes"),
              blocked);
    // Not read by the untargeted or graveyard forms.
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Hidden$ True | Origin$ Hand | Destination$ Battlefield | ChangeType$ "
                            "Creature | RememberChanged$ True | ForgetOtherTargets$ True")
                     .isEmpty());
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | Destination$ Hand | "
                            "RememberTargets$ True | ForgetOtherTargets$ True")
                     .isEmpty());
}

TEST_F(ChangeZoneForgetTargetsTest, TheFlickerDropsTheEarlierRememberedCardAndUndoes)
{
    startGame();
    put(players[0], "Test Golem", ZoneNames::GRAVE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Flick", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Only the targeted bear came back; the golem remembered before it stayed in hand.
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Golem"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Golem"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Golem"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Golem"), 0);
}

TEST_F(ChangeZoneForgetTargetsTest, WithoutTheKeyTheEarlierCardIsReturnedToo)
{
    startGame();
    put(players[0], "Test Golem", ZoneNames::GRAVE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Keep", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Golem"), 1); // the control: the key is what stops this
}

TEST_F(ChangeZoneForgetTargetsTest, NoTargetChosenIsLeftToTheServerRefusal)
{
    startGame();
    put(players[0], "Test Golem", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Flick", ZoneNames::STACK);
    GameEventStorage ges;
    // No arrow: the spell is not resolved automatically, and nothing is moved by it.
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Golem"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

} // namespace
