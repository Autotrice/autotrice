/**
 * @file train_t8_489_counters_on_players_gained_and_lost_test.cpp
 * @brief Counters on players: a player counter placement raises CounterAddedOnce (ValidPlayer$,
 *        CounterType$), and Count$CountersRemovedThisTurn reads counters taken off players this turn.
 *        Made-up cards in Forge syntax plus a real-card scenario (FORGE_CARDSFOLDER; skipped when unset).
 * @ingroup Tests
 */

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
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// A standard test target has no shared rng object: the server_remote library references this one.
RNG_Abstract *rng = nullptr;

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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

// The energy cards are the real ones' shape: ValidPlayer$ You with CounterType$ ENERGY.
const char *kScripts[][2] = {
    {"energy_watcher",
     "Name:Test Energy Watcher\nManaCost:2\nTypes:Enchantment\n"
     "T:Mode$ CounterAddedOnce | ValidPlayer$ You | CounterType$ ENERGY | TriggerZones$ Battlefield | "
     "Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"energy_turn_watcher", "Name:Test Energy Turn Watcher\nManaCost:2\nTypes:Enchantment\n"
                            "T:Mode$ CounterAddedOnce | ValidPlayer$ You | PlayerTurn$ True | CounterType$ ENERGY | "
                            "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"energy_opp_watcher", "Name:Test Energy Opp Watcher\nManaCost:2\nTypes:Enchantment\n"
                           "T:Mode$ CounterAddedOnce | ValidPlayer$ Opponent | CounterType$ ENERGY | "
                           "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                           "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"poison_watcher",
     "Name:Test Poison Watcher\nManaCost:2\nTypes:Enchantment\n"
     "T:Mode$ CounterAddedOnce | ValidPlayer$ You | CounterType$ POISON | TriggerZones$ Battlefield | "
     "Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"creature_counter_watcher",
     "Name:Test Creature Counter Watcher\nManaCost:2\nTypes:Enchantment\n"
     "T:Mode$ CounterAddedOnce | ValidCard$ Creature | ValidPlayer$ You | TriggerZones$ Battlefield | "
     "Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"energy_giver", "Name:Test Energy Giver\nManaCost:2\nTypes:Artifact\n"
                     "A:AB$ PutCounter | Cost$ 0 | Defined$ You | CounterType$ ENERGY | CounterNum$ 3\n"},
    {"energy_payer", "Name:Test Energy Payer\nManaCost:2\nTypes:Artifact\n"
                     "A:AB$ PutCounter | Cost$ 0 | Defined$ You | CounterType$ ENERGY | CounterNum$ 2 | "
                     "Subtract$ True\n"},
    {"energy_tally", "Name:Test Energy Tally\nManaCost:2\nTypes:Artifact\n"
                     "A:AB$ GainLife | Cost$ 0 | CheckSVar$ Count$CountersRemovedThisTurn ENERGY You | "
                     "SVarCompare$ GE2 | LifeAmount$ 1\n"},
    {"draw_tally", "Name:Test Draw Tally\nManaCost:2\nTypes:Artifact\n"
                   "A:AB$ Draw | Cost$ 0 | CheckSVar$ Count$CountersRemovedThisTurn ENERGY You | "
                   "SVarCompare$ GE2 | NumCards$ 1\n"},
    {"p1p1_giver", "Name:Test P1P1 Giver\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
                   "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

/// The real script of @p file ("b/brotherhood_scribe.txt") from FORGE_CARDSFOLDER, or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Energy Watcher", "Test Energy Turn Watcher", "Test Energy Opp Watcher", "Test Poison Watcher",
          "Test Creature Counter Watcher", "Test Energy Giver", "Test Energy Payer", "Test Energy Tally",
          "Test Draw Tally", "Test P1P1 Giver", "Test Bear", "Brotherhood Scribe"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayerCountersTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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
        if (const QString scribe = realScript("b/brotherhood_scribe.txt"); !scribe.isEmpty()) {
            server.library.addScript("b/brotherhood_scribe.txt", scribe);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        return send(player, command);
    }

    /// Activates ability @p index of @p card and resolves the ability on the stack.
    void activateAndResolve(Server_Player *player, Server_Card *card, int index)
    {
        ASSERT_EQ(activate(player, card, index), Response::RespOk);
        Server_Card *ability = zone(player, ZoneNames::STACK)->getCards().last();
        ASSERT_EQ(resolveCmd(player, ability), Response::RespOk);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    /// The player's counters of @p name, -1 when they have none.
    static int counterOf(Server_Player *player, const QString &name)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName().compare(name, Qt::CaseInsensitive) == 0) {
                return counter->getCount();
            }
        }
        return -1;
    }
};

TEST_F(PlayerCountersTest, GettingEnergyOffersCounterAddedOnceOnceForTheTotal)
{
    startGame();
    place(players[0], "Test Energy Watcher", ZoneNames::TABLE);
    Server_Card *giver = place(players[0], "Test Energy Giver", ZoneNames::TABLE);
    const int life = players[0]->getLifeTotal();
    activateAndResolve(players[0], giver, 0);
    EXPECT_EQ(counterOf(players[0], "energy"), 3);
    ASSERT_EQ(offers(players[0]).size(), 1) << "one offer for three energy, not three";
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 1);
}

TEST_F(PlayerCountersTest, PayingEnergyOffersNothing)
{
    startGame();
    place(players[0], "Test Energy Watcher", ZoneNames::TABLE);
    Server_Card *giver = place(players[0], "Test Energy Giver", ZoneNames::TABLE);
    Server_Card *payer = place(players[0], "Test Energy Payer", ZoneNames::TABLE);
    activateAndResolve(players[0], giver, 0);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    activateAndResolve(players[0], payer, 0);
    EXPECT_EQ(counterOf(players[0], "energy"), 1) << "the payment took the counters off";
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "losing energy is not getting it";
}

TEST_F(PlayerCountersTest, ValidPlayerYouIgnoresAnOpponentsEnergy)
{
    startGame();
    place(players[0], "Test Energy Watcher", ZoneNames::TABLE);
    Server_Card *theirs = place(players[1], "Test Energy Giver", ZoneNames::TABLE);
    activateAndResolve(players[1], theirs, 0);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(PlayerCountersTest, ValidPlayerOpponentWatchesOtherPlayersEnergy)
{
    startGame();
    place(players[0], "Test Energy Opp Watcher", ZoneNames::TABLE);
    Server_Card *own = place(players[0], "Test Energy Giver", ZoneNames::TABLE);
    activateAndResolve(players[0], own, 0);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "your own energy is not an opponent's";
    Server_Card *theirs = place(players[1], "Test Energy Giver", ZoneNames::TABLE);
    activateAndResolve(players[1], theirs, 0);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(PlayerCountersTest, CounterTypeMustMatch)
{
    startGame();
    place(players[0], "Test Poison Watcher", ZoneNames::TABLE);
    Server_Card *giver = place(players[0], "Test Energy Giver", ZoneNames::TABLE);
    activateAndResolve(players[0], giver, 0);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "energy is not a poison counter";
}

TEST_F(PlayerCountersTest, PlayerTurnGateOffersOnlyOnTheWatchersTurn)
{
    startGame();
    place(players[0], "Test Energy Turn Watcher", ZoneNames::TABLE);
    Server_Card *giver = place(players[0], "Test Energy Giver", ZoneNames::TABLE);
    activateAndResolve(players[0], giver, 0);
    ASSERT_EQ(offers(players[0]).size(), 1) << "its controller's turn";
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    ASSERT_TRUE(offers(players[0]).isEmpty());

    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    activateAndResolve(players[0], giver, 0);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "not its controller's turn";
}

TEST_F(PlayerCountersTest, UndoOfTheEnergyGainTakesTheOfferBack)
{
    startGame();
    place(players[0], "Test Energy Watcher", ZoneNames::TABLE);
    Server_Card *giver = place(players[0], "Test Energy Giver", ZoneNames::TABLE);
    activateAndResolve(players[0], giver, 0);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(counterOf(players[0], "energy"), 0);
}

TEST_F(PlayerCountersTest, CardCounterValidPlayerJudgesThePermanentController)
{
    startGame();
    place(players[0], "Test Creature Counter Watcher", ZoneNames::TABLE);
    Server_Card *giver = place(players[0], "Test P1P1 Giver", ZoneNames::TABLE);
    // The giver puts the counter on itself; the watcher's ValidPlayer$ You judges the permanent's controller.
    activateAndResolve(players[0], giver, 0);
    EXPECT_EQ(offers(players[0]).size(), 1) << "own creature";
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    Server_Card *theirs = place(players[1], "Test P1P1 Giver", ZoneNames::TABLE);
    activateAndResolve(players[1], theirs, 0);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "an opponent's creature";
}

TEST_F(PlayerCountersTest, CountersRemovedThisTurnCountsEnergyPaidAndUndoSubtracts)
{
    startGame();
    place(players[0], "Test Energy Tally", ZoneNames::TABLE);
    Server_Card *tally = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Test Energy Tally")) {
            tally = card;
        }
    }
    ASSERT_NE(tally, nullptr);
    Server_Card *giver = place(players[0], "Test Energy Giver", ZoneNames::TABLE);
    Server_Card *payer = place(players[0], "Test Energy Payer", ZoneNames::TABLE);
    const int life = players[0]->getLifeTotal();

    EXPECT_NE(activate(players[0], tally, 0), Response::RespOk) << "nothing removed yet";

    activateAndResolve(players[0], giver, 0);
    activateAndResolve(players[0], payer, 0);         // two energy paid
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk); // the energy payment
    EXPECT_NE(activate(players[0], tally, 0), Response::RespOk) << "undo took the removal back";

    activateAndResolve(players[0], payer, 0);
    activateAndResolve(players[0], tally, 0);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 1) << "two energy removed this turn";
}

TEST_F(PlayerCountersTest, DrawGateAcceptsTheRemovedCountersCount)
{
    startGame();
    Server_Card *drawer = place(players[0], "Test Draw Tally", ZoneNames::TABLE);
    Server_Card *giver = place(players[0], "Test Energy Giver", ZoneNames::TABLE);
    Server_Card *payer = place(players[0], "Test Energy Payer", ZoneNames::TABLE);
    EXPECT_NE(activate(players[0], drawer, 0), Response::RespOk) << "nothing removed yet";

    activateAndResolve(players[0], giver, 0);
    activateAndResolve(players[0], payer, 0);
    const int hand = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    activateAndResolve(players[0], drawer, 0);
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), hand + 1);
}

TEST_F(PlayerCountersTest, RealBrotherhoodScribeSeesItsControllersEnergy)
{
    if (realScript("b/brotherhood_scribe.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    place(players[0], "Brotherhood Scribe", ZoneNames::TABLE);
    Server_Card *giver = place(players[0], "Test Energy Giver", ZoneNames::TABLE);
    activateAndResolve(players[0], giver, 0);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

} // namespace
