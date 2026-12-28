/** @file animate_remembered_test.cpp
 *  @brief `Animate | Defined$ Remembered`: the cards an earlier link remembered are animated as the effect runs, after
 *         that link has moved them. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/animate_spec.h>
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
    {"raise", "Name:Test Raise\nManaCost:2 B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ "
              "Battlefield | ValidTgts$ Creature.YouOwn | RememberChanged$ True | SubAbility$ DBAnimate\n"
              "SVar:DBAnimate:DB$ Animate | Defined$ Remembered | Power$ 4 | Toughness$ 3 | Types$ Insect | Keywords$ "
              "Haste | SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"growth", "Name:Test Growth\nManaCost:3 G\nTypes:Instant\nA:SP$ ChangeZone | Origin$ Library | Destination$ "
               "Battlefield | ChangeType$ Land | RememberChanged$ True | ChangeNum$ 1 | SubAbility$ DBAnimate\n"
               "SVar:DBAnimate:DB$ Animate | Defined$ Remembered | Power$ 4 | Toughness$ 3 | Types$ Creature,Insect | "
               "Keywords$ Haste\n"},
    {"stomp", "Name:Test Stomp\nManaCost:2 G\nTypes:Instant\nA:SP$ TargetOnly | ValidTgts$ Creature | RememberTargets$ "
              "True | SubAbility$ DBAnimate\nSVar:DBAnimate:DB$ AnimateAll | ValidCards$ "
              "Creature.ControlledBy RememberedController+!IsRemembered | Power$ 1 | Toughness$ 1 | SubAbility$ "
              "DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Raise", "Test Growth", "Test Stomp"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard(i % 2 ? "Test Bear" : "Test Meadow", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AnimateRememberedTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }
};

TEST_F(AnimateRememberedTest, SupportNeedsAnEarlierLinkThatRemembers)
{
    const auto parsed = rules::AnimateSpec::parse(
        rules::ScriptAbility::parse("DB$ Animate | Defined$ Remembered | Keywords$ Haste"), {});
    EXPECT_TRUE(parsed.isSupported());
    EXPECT_TRUE(parsed.defineRemembered);
    EXPECT_FALSE(parsed.defineSelf);
    const rules::CardScript lonely = rules::CardScript::parse(
        "Name:Test Lonely\nTypes:Sorcery\nA:SP$ Animate | Defined$ Remembered | Keywords$ Haste\n");
    EXPECT_TRUE(rules::checkAbilityChain(lonely.faces.first(), lonely.faces.first().abilities.first())
                    .contains(QStringLiteral("defined:Animate.Remembered-without-producer")));
}

TEST_F(AnimateRememberedTest, AnimatesTheCardTheEarlierLinkReturnsAndUndoTakesBoth)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Raise", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE)) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, bear->getId());
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("4/3"));
    EXPECT_NE(other->getPT(), QString("4/3"));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(AnimateRememberedTest, AnimatesTheLandTheSearchPutsOntoTheBattlefield)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Growth", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << refusalOf(ges).toStdString();
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, 0, done), Response::RespOk);
    const auto table = players[0]->getZones().value(ZoneNames::TABLE)->getCards();
    ASSERT_EQ(table.size(), 1) << refusalOf(done).toStdString();
    const rules::CardFacts facts = serverrules::factsOf(server.library, table.first(), true);
    EXPECT_TRUE(facts.types.contains("Creature"));
    EXPECT_TRUE(facts.types.contains("Land"));
    game->recomputeStatics(done);
    EXPECT_EQ(table.first()->getPT(), QString("4/3"));
}

TEST_F(AnimateRememberedTest, AnimateAllReadsTheRememberedCardsController)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Stomp", ZoneNames::STACK);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *target = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(arrow(players[0], spell, target), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty()) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(other->getPT(), QString("1/1"));
    EXPECT_NE(target->getPT(), QString("1/1"));
    EXPECT_NE(mine->getPT(), QString("1/1"));
}

} // namespace
