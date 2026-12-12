/** @file animate_chosen_color_test.cpp
 *  @brief Tests for `Colors$ ChosenColor` on Animate: the colour is read when the link runs, frozen in the buff, and
 *         undone with the resolve. Made-up cards.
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

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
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
    {"chameleon",
     "Name:Test Chameleon\nManaCost:1 G\nTypes:Creature Lizard\nPT:2/2\n"
     "A:AB$ ChooseColor | Cost$ 0 | Defined$ You | Exclude$ white,blue,black,red | SubAbility$ "
     "DBAgreen\nSVar:DBAgreen:DB$ Animate | ValidTgts$ Creature | Colors$ ChosenColor | OverwriteColors$ True\nA:AB$ "
     "ChooseColor | Cost$ 0 | Defined$ You | Exclude$ white,blue,black,green | SubAbility$ DBAred\nSVar:DBAred:DB$ "
     "Animate | ValidTgts$ Creature | Colors$ ChosenColor | OverwriteColors$ True\nA:AB$ ChooseColor | Cost$ 0 | "
     "Defined$ You | Exclude$ white,black,red,green | SubAbility$ DBAblue\nSVar:DBAblue:DB$ Animate | ValidTgts$ "
     "Creature | Colors$ ChosenColor | OverwriteColors$ True | Duration$ Permanent\nA:AB$ Animate | Cost$ 0 | "
     "ValidTgts$ Creature | Colors$ ChosenColor | OverwriteColors$ True\n"},
    {"golem", "Name:Test Golem\nTypes:Artifact Creature Golem\nPT:2/2\n"},
    {"dye", "Name:Test Dye\nManaCost:1 U\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | Colors$ ChosenColor | "
            "OverwriteColors$ True\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Chameleon", "Test Golem", "Test Golem", "Test Dye"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Meadow", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AnimateChosenColorTest : public ::testing::Test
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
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

    /// Activates ability @p index of @p card and resolves the token it puts on the stack.
    Response::ResponseCode
    activateAndResolve(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        return resolve(player, player->getZones().value(ZoneNames::STACK)->getCards().last(), ges);
    }

    /// Activates ability @p index of @p card, aims the ability at @p target, and resolves it.
    Response::ResponseCode
    activateAndTarget(Server_Player *player, Server_Card *card, int index, Server_Card *target, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        Server_Card *ability = player->getZones().value(ZoneNames::STACK)->getCards().last();
        const Response::ResponseCode aimed = arrow(player, ability, target);
        return aimed != Response::RespOk ? aimed : resolve(player, ability, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(AnimateChosenColorTest, SupportCheck)
{
    using rules::ScriptAbility;
    EXPECT_TRUE(rules::checkAbilityLink(ScriptAbility::parse("DB$ Animate | ValidTgts$ Creature | Colors$ ChosenColor"),
                                        false, nullptr)
                    .isEmpty());
}

TEST_F(AnimateChosenColorTest, ChoiceIsReadWhenTheLinkRunsAndASecondChoiceLeavesTheFirstTargetAlone)
{
    startGame();
    Server_Card *source = put(players[0], "Test Chameleon", ZoneNames::TABLE);
    Server_Card *first = put(players[0], "Test Golem", ZoneNames::TABLE);
    Server_Card *second = put(players[0], "Test Golem", ZoneNames::TABLE);
    ASSERT_NE(second, nullptr);
    EXPECT_TRUE(serverrules::factsOf(server.library, first, true).colors.isEmpty());
    GameEventStorage ges;
    ASSERT_EQ(activateAndTarget(players[0], source, 0, first, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(source->getChosenColor(), QString("Green"));
    game->recomputeStatics(ges);
    EXPECT_EQ(serverrules::factsOf(server.library, first, true).colors, QStringList{"Green"});
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().colors, QStringList{"Green"});

    GameEventStorage ges2;
    ASSERT_EQ(activateAndTarget(players[0], source, 1, second, ges2), Response::RespOk)
        << refusalOf(ges2).toStdString();
    EXPECT_EQ(source->getChosenColor(), QString("Red"));
    EXPECT_EQ(serverrules::factsOf(server.library, first, true).colors, QStringList{"Green"});
    EXPECT_EQ(serverrules::factsOf(server.library, second, true).colors, QStringList{"Red"});

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(source->getChosenColor(), QString("Green"));
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_TRUE(serverrules::factsOf(server.library, second, true).colors.isEmpty());
    EXPECT_EQ(serverrules::factsOf(server.library, first, true).colors, QStringList{"Green"});
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(source->getChosenColor().isEmpty());
    EXPECT_TRUE(serverrules::factsOf(server.library, first, true).colors.isEmpty());
}

TEST_F(AnimateChosenColorTest, EndOfTurnColourLapsesAndPermanentOneStays)
{
    startGame();
    Server_Card *source = put(players[0], "Test Chameleon", ZoneNames::TABLE);
    Server_Card *temp = put(players[0], "Test Golem", ZoneNames::TABLE);
    Server_Card *perm = put(players[0], "Test Golem", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAndTarget(players[0], source, 0, temp, ges), Response::RespOk) << refusalOf(ges).toStdString();
    GameEventStorage ges2;
    ASSERT_EQ(activateAndTarget(players[0], source, 2, perm, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(serverrules::factsOf(server.library, temp, true).colors, QStringList{"Green"});
    EXPECT_EQ(serverrules::factsOf(server.library, perm, true).colors, QStringList{"Blue"});
    game->setActivePlayer(1);
    EXPECT_TRUE(serverrules::factsOf(server.library, temp, true).colors.isEmpty());
    EXPECT_EQ(serverrules::factsOf(server.library, perm, true).colors, QStringList{"Blue"});
}

TEST_F(AnimateChosenColorTest, NoStoredColourChangesNothing)
{
    startGame();
    Server_Card *source = put(players[0], "Test Chameleon", ZoneNames::TABLE);
    Server_Card *target = put(players[0], "Test Golem", ZoneNames::TABLE);
    GameEventStorage ges;
    activateAndTarget(players[0], source, 3, target, ges); // an Animate with no Choose link before it
    EXPECT_TRUE(source->getChosenColor().isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(serverrules::factsOf(server.library, target, true).colors.isEmpty());
}

TEST_F(AnimateChosenColorTest, NoSourcePermanentIsRefused)
{
    startGame();
    Server_Card *target = put(players[0], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Dye", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, target), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(serverrules::factsOf(server.library, target, true).colors.isEmpty());
}

} // namespace
