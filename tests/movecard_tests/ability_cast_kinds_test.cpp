/** @file ability_cast_kinds_test.cpp
 *  @brief CS10: activation record for AbilityCast (33 cards): CS10: activation record for AbilityCast (33 cards)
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"cycler", "Name:Test Cycler\nManaCost:3 G\nTypes:Creature Beast\nPT:3/3\nK:Cycling:2\n"},
    {"martyr", "Name:Test Martyr\nManaCost:1 G\nTypes:Creature Martyr\nPT:1/1\n"
               "A:AB$ Draw | Cost$ Sac<1/CARDNAME> | NumCards$ 1\n"},
    {"tapper", "Name:Test Tapper\nManaCost:1\nTypes:Artifact\nA:AB$ Draw | Cost$ T | NumCards$ 1\n"},
    // Whenever a player activates an ability that isn't a mana ability (any zone).
    {"watchnonmana", "Name:Test Watch NonMana\nManaCost:1\nTypes:Artifact\n"
                     "T:Mode$ AbilityCast | ValidActivatingPlayer$ Player | ValidSA$ SpellAbility.!ManaAbility | "
                     "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // No ValidSA$: any ability, mana abilities included.
    {"watchany", "Name:Test Watch Any\nManaCost:1\nTypes:Artifact\n"
                 "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidCard$ Land | TriggerZones$ Battlefield | "
                 "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"watchtap", "Name:Test Watch Tap\nManaCost:1\nTypes:Artifact\n"
                 "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidCard$ Card | ValidSA$ Activated.hasTapCost | "
                 "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"watchnotap", "Name:Test Watch NoTap\nManaCost:1\nTypes:Artifact\n"
                   "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidCard$ Card | "
                   "ValidSA$ Activated.!hasTapCost+!ManaAbility | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"watchsac", "Name:Test Watch Sac\nManaCost:1\nTypes:Artifact\n"
                 "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidCard$ Card | "
                 "ValidSA$ SpellAbility.!ManaAbility+SacrificedToPay | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Cycler", "Test Martyr", "Test Tapper", "Test Watch NonMana", "Test Watch Any",
                             "Test Watch Tap", "Test Watch NoTap", "Test Watch Sac"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 22; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AbilityCastKindsTest : public ::testing::Test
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

    /// Cards on @p player's stack whose name is @p name (the offered triggers carry their watcher's name).
    static int onStack(Server_Player *player, const QString &name)
    {
        int n = 0;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            n += card->getName() == name;
        }
        return n;
    }

    static Response::ResponseCode activate(Server_Player *player, const Server_Card *source, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(source->getId());
        cmd->set_ability_index(0);
        cmd->set_pay_cost(true);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode cycle(Server_Player *player, const Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_zone(ZoneNames::HAND);
        cmd->set_cycle(true);
        cmd->set_pay_cost(false);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode tapForMana(Server_Player *player, const Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(0);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }
};

TEST_F(AbilityCastKindsTest, CyclingFromHandIsAnActivationOfAnyZone)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Watch NonMana");
    Server_Card *cycler = put(p, "Test Cycler", ZoneNames::HAND);
    ASSERT_NE(cycler, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(cycle(p, cycler, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(onStack(p, "Test Watch NonMana"), 1) << "a keyword activation from the hand is an ability activated";
}

TEST_F(AbilityCastKindsTest, ManaAbilityIsHeardOnlyByAWatcherWithoutValidSaAndUndoWithdrawsIt)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Watch NonMana");
    put(p, "Test Watch Any");
    put(p, "Test Watch Tap");
    Server_Card *forest = put(p, "Forest");
    ASSERT_NE(forest, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(tapForMana(p, forest, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(onStack(p, "Test Watch Any"), 1);
    EXPECT_EQ(onStack(p, "Test Watch NonMana"), 0) << "!ManaAbility never hears a mana ability";
    EXPECT_EQ(onStack(p, "Test Watch Tap"), 1) << "Activated.hasTapCost counts a land's tap ability";
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(onStack(p, "Test Watch Any"), 0) << "undoing the tap withdraws the offers";
    EXPECT_EQ(onStack(p, "Test Watch Tap"), 0);
}

TEST_F(AbilityCastKindsTest, TapCostSeparatesTheAbilities)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Watch Tap");
    put(p, "Test Watch NoTap");
    Server_Card *tapper = put(p, "Test Tapper");
    Server_Card *martyr = put(p, "Test Martyr");
    ASSERT_NE(tapper, nullptr);
    ASSERT_NE(martyr, nullptr);
    GameEventStorage tapEvents;
    ASSERT_EQ(activate(p, tapper, tapEvents), Response::RespOk);
    tapEvents.sendToGame(game);
    EXPECT_EQ(onStack(p, "Test Watch Tap"), 1);
    EXPECT_EQ(onStack(p, "Test Watch NoTap"), 0);
    GameEventStorage sacEvents;
    ASSERT_EQ(activate(p, martyr, sacEvents), Response::RespOk);
    sacEvents.sendToGame(game);
    EXPECT_EQ(onStack(p, "Test Watch Tap"), 1) << "no tap in a sacrifice cost";
    EXPECT_EQ(onStack(p, "Test Watch NoTap"), 1);
}

TEST_F(AbilityCastKindsTest, SacrificedToPayIsReadFromTheCost)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Watch Sac");
    Server_Card *tapper = put(p, "Test Tapper");
    Server_Card *martyr = put(p, "Test Martyr");
    ASSERT_NE(tapper, nullptr);
    ASSERT_NE(martyr, nullptr);
    GameEventStorage tapEvents;
    ASSERT_EQ(activate(p, tapper, tapEvents), Response::RespOk);
    tapEvents.sendToGame(game);
    EXPECT_EQ(onStack(p, "Test Watch Sac"), 0);
    GameEventStorage sacEvents;
    ASSERT_EQ(activate(p, martyr, sacEvents), Response::RespOk);
    sacEvents.sendToGame(game);
    EXPECT_EQ(onStack(p, "Test Watch Sac"), 1);
}

TEST_F(AbilityCastKindsTest, NothingIsOfferedWithAutomationOff)
{
    startGame(false, false);
    Server_Player *p = players[0];
    put(p, "Test Watch Any");
    Server_Card *forest = put(p, "Forest");
    ASSERT_NE(forest, nullptr);
    GameEventStorage ges;
    tapForMana(p, forest, ges);
    ges.sendToGame(game);
    EXPECT_EQ(onStack(p, "Test Watch Any"), 0);
}

} // namespace
