/** @file valid_player_you_test.cpp
 *  @brief E1: valid:You player-keyword statics (valid:Player and the other ControlledBy forms are in the PR's Next
 * section). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_cant_target.h"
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
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
    // `Affected$ You` hexproof used to report `valid:You` and veto the card's own ability.
    {"warden", "Name:Test Warden\nManaCost:1 U\nTypes:Creature Human Wizard\nPT:1/1\n"
               "S:Mode$ Continuous | Affected$ You | AddKeyword$ Hexproof | Description$ You have hexproof.\n"
               "A:AB$ Draw | Cost$ 1 T | NumCards$ 1 | SpellDescription$ Draw a card.\n"},
    // E1: RemoveCounter of a player counter from the targeted player.
    {"venom", "Name:Test Venom\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ RemoveCounter | ValidTgts$ Player | CounterType$ Energy | CounterNum$ 1 | SpellDescription$ "
              "Remove an energy counter from target player.\n"},
    // A plain creature with no statics, for counting tests.
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // E1: `ControlledBy TargetedController` counts the targeted player's creatures.
    {"reader", "Name:Test Reader\nManaCost:U\nTypes:Sorcery\n"
               "A:SP$ Draw | ValidTgts$ Player | NumCards$ Count$Valid Creature.ControlledBy TargetedController | "
               "SpellDescription$ Target player draws a card for each creature they control.\n"},
    // E1: `ControlledBy ChosenPlayer` counts the chosen player's creatures.
    {"chooser", "Name:Test Chooser\nManaCost:U\nTypes:Sorcery\n"
                "A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | ChoiceTitle$ Choose an opponent | "
                "SubAbility$ DBDraw | SpellDescription$ Choose an opponent, then draw a card for each creature they "
                "control.\n"
                "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ Count$Valid Creature.ControlledBy ChosenPlayer\n"},
    // E1: `ControlledBy ParentTarget` counts the parent target's controller's creatures.
    {"parent", "Name:Test Parent\nManaCost:U\nTypes:Sorcery\n"
               "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | SubAbility$ DBDraw | SpellDescription$ Target "
               "creature gets +1/+1. Draw a card for each creature its controller controls.\n"
               "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ Count$Valid Creature.ControlledBy ParentTarget\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Warden", "Test Venom", "Test Reader", "Test Chooser", "Test Parent", "Test Bear"}) {
        for (int i = 0; i < 10; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ValidPlayerYouTest : public ::testing::Test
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

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    static QString reasonOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }

    Response::ResponseCode answer(int option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }
};

TEST_F(ValidPlayerYouTest, HexproofStaticCardRunsItsAbilityAndUndoesIt)
{
    startGame();
    Server_Card *warden = put(players[0], "Test Warden");
    ASSERT_NE(warden, nullptr);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    Command_ActivateAbility activate;
    activate.set_card_id(warden->getId());
    activate.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, ges), Response::RespOk);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().value(0);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], token, ges2), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1);
    GameEventStorage ges3;
    ASSERT_EQ(undoResolve(players[0], ges3), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
}

TEST_F(ValidPlayerYouTest, HexproofStaticStillStopsOpponentsTargetingItsController)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Warden"), nullptr);
    // Any spell of players[0] on the stack stands in for a targeting object.
    Server_Card *zap = put(players[0], "Test Warden", ZoneNames::STACK);
    ASSERT_NE(zap, nullptr);
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], zap, players[1]).isEmpty());
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[1], zap, players[1]).isEmpty());
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], zap, players[2]).isEmpty());
}

TEST_F(ValidPlayerYouTest, AutomationOffRefusesTheActivation)
{
    startGame(false, false);
    Server_Card *warden = put(players[0], "Test Warden");
    ASSERT_NE(warden, nullptr);
    Command_ActivateAbility activate;
    activate.set_card_id(warden->getId());
    activate.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(players[0]->cmdActivateAbility(activate, rc, ges), Response::RespFunctionNotAllowed);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
}

TEST_F(ValidPlayerYouTest, RemoveCounterFromTargetedPlayerAndUndoesIt)
{
    startGame();
    Server_Player *victim = players[1];
    // A player counter the server tracks by name (the poison counter exists only under commander rules).
    Command_CreateCounter create;
    create.set_counter_name("Energy");
    create.mutable_counter_color()->set_r(190);
    create.mutable_counter_color()->set_g(190);
    create.mutable_counter_color()->set_b(190);
    create.set_radius(20);
    ResponseContainer rc(0);
    GameEventStorage created;
    ASSERT_EQ(victim->cmdCreateCounter(create, rc, created), Response::RespOk);
    int energyId = -1;
    for (const Server_Counter *counter : victim->getCounters()) {
        if (counter->getName() == QLatin1String("Energy")) {
            energyId = counter->getId();
        }
    }
    ASSERT_GE(energyId, 0);
    GameEventStorage before;
    victim->changeCounter(energyId, 2, before);
    ASSERT_EQ(victim->getCounters().value(energyId)->getCount(), 2);
    Server_Card *spell = put(players[0], "Test Venom", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << reasonOf(ges).toStdString();
    EXPECT_EQ(victim->getCounters().value(energyId)->getCount(), 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(victim->getCounters().value(energyId)->getCount(), 2);
}

TEST_F(ValidPlayerYouTest, TargetedControllerCountsTheTargetedPlayersCreatures)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    ASSERT_NE(put(players[2], "Test Bear"), nullptr);
    Server_Card *spell = put(players[0], "Test Reader", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    const int hand = zone(players[1], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand + 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand);
}

TEST_F(ValidPlayerYouTest, ChosenPlayerCountsTheChosenPlayersCreatures)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    ASSERT_NE(put(players[2], "Test Bear"), nullptr);
    Server_Card *spell = put(players[0], "Test Chooser", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage drawn;
    ASSERT_EQ(answer(0, drawn), Response::RespOk); // option 0 is players[1], the first opponent
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 2);
}

TEST_F(ValidPlayerYouTest, ParentTargetCountsTheParentTargetsControllersCreatures)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    ASSERT_NE(put(players[2], "Test Bear"), nullptr);
    Server_Card *host = put(players[1], "Test Bear");
    ASSERT_NE(host, nullptr);
    Server_Card *spell = put(players[0], "Test Parent", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, host), Response::RespOk);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 3);
}

} // namespace
