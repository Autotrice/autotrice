/** @file t8_809b_restart_request_keep_cards_test.cpp
 *  @brief beginNewGame(&request) is a restart: kept cards leave the rebuilt library and enter the activator's
 *         battlefield as new objects (owner kept), the activator goes first with no d20, and seats stay put.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_restart.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>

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
    void sendProtocolItem(const GameEventContainer &item) override
    {
        for (const GameEvent &event : item.event_list()) {
            events.append(event);
        }
    }
    QList<GameEvent> events; ///< everything this client was sent, in order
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

constexpr int kPlayers = 4;

std::string makeDeck(int relics, bool commander = false)
{
    DeckList deck;
    if (commander) {
        deck.addCard("Chief", "side");
    }
    for (int i = 0; i < 30 - relics; ++i) {
        deck.addCard("Forest", "main");
    }
    for (int i = 0; i < relics; ++i) {
        deck.addCard("Relic", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RestartKeepTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[4];
    QuietUserInterface *uis[4] = {};
    Server_Game *game = nullptr;
    Server_Player *players[4] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        server.library.addScript("relic", "Name:Relic\nManaCost:2\nTypes:Artifact\n"
                                          "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                          "ValidCard$ Card.Self | Execute$ TrigDraw | TriggerDescription$ Draw.\n"
                                          "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n");
        server.library.addScript("walker", "Name:Walker\nManaCost:4\nTypes:Legendary Planeswalker Tester\nLoyalty:4\n");
        server.library.addScript("hydra", "Name:Hydra\nManaCost:2 G\nTypes:Creature Hydra\nPT:1/1\n"
                                          "K:etbCounter:P1P1:3\n");
        server.library.addScript("spirit", "Name:Spirit\nManaCost:2 W\nTypes:Creature Spirit\nPT:2/2\n"
                                           "K:ETBReplacement:Other:ChooseColor\n"
                                           "SVar:ChooseColor:DB$ ChooseColor | Defined$ You\n");
        server.library.addScript("freeze", "Name:Freeze\nManaCost:1 U\nTypes:Enchantment\n"
                                           "R:Event$ BeginPhase | ActiveZones$ Battlefield | Phase$ Untap | "
                                           "Skip$ True\n");
        for (const char *from : {"Exile", "Hand"}) {
            server.library.addScript(QStringLiteral("from%1").arg(from),
                                     QStringLiteral("Name:From %1\nManaCost:2\nTypes:Artifact\n"
                                                    "T:Mode$ ChangesZone | Origin$ %1 | Destination$ Battlefield | "
                                                    "ValidCard$ Card.Self | Execute$ TrigGain | "
                                                    "TriggerDescription$ Gain.\n"
                                                    "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n")
                                         .arg(QLatin1String(from)));
        }
        for (int i = 0; i < kPlayers; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 4,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 20,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = true,
                          .commanderRules = true,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < kPlayers; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck(i == 1 ? 2 : 0, i == 3));
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    int count(Server_Player *player, const char *zoneName, const QString &name) const
    {
        int n = 0;
        Server_CardZone *z = player->getZones().value(zoneName, nullptr);
        for (const Server_Card *c : z ? z->getCards() : QList<Server_Card *>()) {
            n += c->getName() == name;
        }
        return n;
    }

    RestartRequest relicRestart(int activator, int owner) const
    {
        RestartRequest request;
        request.activatorId = activator;
        request.keep.append(RestartKeep{owner, CardRef{QStringLiteral("Relic"), QString()}});
        return request;
    }

    /// A restart by player 0 that keeps @p names, all owned by player 1 (in no deck list, so each is made for it).
    static RestartRequest keeping(const QStringList &names)
    {
        RestartRequest request;
        request.activatorId = 0;
        for (const QString &name : names) {
            request.keep.append(RestartKeep{1, CardRef{name, QString()}});
        }
        return request;
    }

    Server_Card *onTable(Server_Player *player, const QString &name) const
    {
        for (Server_Card *card : player->getZones().value("table")->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static int counterOn(const Server_Card *card, const QString &type)
    {
        return card->getCounter(card->counterIdForType(type));
    }

    int cardsIn(Server_Player *player, const char *zoneName) const
    {
        Server_CardZone *z = player->getZones().value(zoneName, nullptr);
        return z ? z->getCards().size() : -1;
    }
};
} // namespace

TEST_F(RestartKeepTest, KeptCardLeavesTheRebuiltLibraryOnce)
{
    ASSERT_EQ(count(players[1], "deck", "Relic") + count(players[1], "hand", "Relic"), 2);
    const RestartRequest request = relicRestart(0, 1);

    game->beginNewGame(&request);

    // 30 cards minus the one kept; the other Relic copy stays in the deck list's library or opening hand.
    EXPECT_EQ(cardsIn(players[1], "deck") + cardsIn(players[1], "hand"), 29);
    EXPECT_EQ(count(players[1], "deck", "Relic") + count(players[1], "hand", "Relic"), 1);
    EXPECT_EQ(count(players[0], "table", "Relic"), 1);
    EXPECT_EQ(cardsIn(players[0], "deck") + cardsIn(players[0], "hand"), 30);
}

TEST_F(RestartKeepTest, ActivatorGoesFirstWithNoRollAndSeatsStay)
{
    QList<int> before;
    for (auto *p : players) {
        before.append(p->getPlayerId());
    }
    const QList<int> seatsBefore = game->getPlayers().keys();
    const RestartRequest request = relicRestart(2, 1);

    game->beginNewGame(&request);

    EXPECT_EQ(game->getActivePlayer(), 2);
    EXPECT_EQ(game->getTurnNumber(), 1);
    EXPECT_EQ(game->getPlayers().keys(), seatsBefore);
}

TEST_F(RestartKeepTest, KeptCardIsANewObjectOnTheActivatorsTableOwnedByItsOwner)
{
    const RestartRequest request = relicRestart(0, 1);

    game->beginNewGame(&request);

    Server_CardZone *table = players[0]->getZones().value("table");
    ASSERT_EQ(table->getCards().size(), 1);
    const Server_Card *card = table->getCards().first();
    EXPECT_EQ(card->getName(), QStringLiteral("Relic"));
    EXPECT_EQ(card->getOwnerPlayerId(), players[1]->getPlayerId());
    EXPECT_EQ(count(players[1], "table", "Relic"), 0);
    EXPECT_EQ(cardsIn(players[1], "table"), 0);
}

TEST_F(RestartKeepTest, KeptCardNoDeckListHadStaysAnyway)
{
    RestartRequest request;
    request.activatorId = 0;
    request.keep.append(RestartKeep{3, CardRef{QStringLiteral("Outsider"), QString()}});

    game->beginNewGame(&request);

    EXPECT_EQ(count(players[0], "table", "Outsider"), 1);
    EXPECT_EQ(cardsIn(players[3], "deck") + cardsIn(players[3], "hand"), 30);
}

TEST_F(RestartKeepTest, KeptCardsEnterTriggerIsOffered)
{
    const RestartRequest request = relicRestart(0, 1);

    game->beginNewGame(&request);

    bool offered = game->hasPendingTriggerEvents();
    for (auto *p : players) {
        offered = offered || cardsIn(p, "stack") > 0;
    }
    EXPECT_TRUE(offered);
}

TEST_F(RestartKeepTest, KeptCommanderStaysRegisteredWithoutDanglingPointers)
{
    // Player 3's sideboard holds Chief, the commander.
    ASSERT_EQ(players[3]->getCommanders().size(), 1);

    // No manual clearZones(): a restart runs on players still in the game, so beginNewGame clears them itself.
    RestartRequest request;
    request.activatorId = 0;
    request.keep.append(RestartKeep{3, CardRef{QStringLiteral("Chief"), QString()}});
    game->beginNewGame(&request);

    ASSERT_EQ(players[3]->getCommanders().size(), 1);
    const Server_Card *commander = players[3]->getCommanders().first();
    EXPECT_TRUE(commander->isCommander());
    EXPECT_EQ(commander->getZone()->getName(), QStringLiteral("table"));
    EXPECT_EQ(count(players[3], "command", "Chief"), 0);
    EXPECT_EQ(count(players[0], "table", "Chief"), 1);
}

TEST_F(RestartKeepTest, RestartRebuildsPlayersStillInTheGame)
{
    // Mid-game state that a restart must not carry over: a life total and a stale card id counter.
    Server_Counter *life = players[1]->getCounters().value(0);
    ASSERT_NE(life, nullptr);
    (void)life->setCount(3);
    const int countersBefore = players[1]->getCounters().size();

    const RestartRequest request = relicRestart(0, 1);
    game->beginNewGame(&request);

    ASSERT_NE(players[1]->getCounters().value(0), nullptr);
    EXPECT_NE(players[1]->getCounters().value(0)->getCount(), 3);
    EXPECT_EQ(players[1]->getCounters().size(), countersBefore);
    EXPECT_EQ(cardsIn(players[1], "deck") + cardsIn(players[1], "hand"), 29);
}

TEST_F(RestartKeepTest, OwnerActivatorNotesTheEnterOnce)
{
    const RestartRequest request = relicRestart(1, 1);

    game->beginNewGame(&request);

    // One Entered event for the one Relic: a duplicate would offer its draw trigger twice.
    int offers = 0;
    for (auto *p : players) {
        offers += cardsIn(p, "stack");
    }
    EXPECT_LE(offers, 1);
}

// #3932: a restart is for the players still in the game (CR 727.1).
TEST_F(RestartKeepTest, APlayerWhoConcededStaysOutOfTheNewGame)
{
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[3]->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    const RestartRequest request = relicRestart(0, 1);

    game->beginNewGame(&request);

    EXPECT_TRUE(players[3]->getConceded());
    EXPECT_TRUE(players[3]->getZones().isEmpty());
    EXPECT_TRUE(players[3]->getCounters().isEmpty());
    for (int i = 0; i < 3; ++i) {
        EXPECT_FALSE(players[i]->getConceded());
        EXPECT_FALSE(players[i]->getZones().isEmpty());
        for (const Server_Counter *counter : players[i]->getCounters()) {
            EXPECT_FALSE(counter->getName().startsWith("Cmdr dmg")) << "only player 3 had a commander";
        }
    }
    QList<int> turns;
    for (int turn = 0; turn < 4; ++turn) {
        turns.append(game->getActivePlayer());
        game->nextTurn(true);
    }
    EXPECT_EQ(turns.first(), 0);
    EXPECT_FALSE(turns.contains(3));
    EXPECT_TRUE(turns.contains(1));
    EXPECT_TRUE(turns.contains(2));
}

TEST_F(RestartKeepTest, AnOrdinaryNewGameBringsAPlayerWhoConcededBack)
{
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[2]->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);

    game->beginNewGame(nullptr);

    EXPECT_FALSE(players[2]->getConceded());
    EXPECT_EQ(cardsIn(players[2], "deck") + cardsIn(players[2], "hand"), 30);
    int damageCounters = 0;
    for (const Server_Counter *counter : players[2]->getCounters()) {
        damageCounters += counter->getName().startsWith("Cmdr dmg") ? 1 : 0;
    }
    EXPECT_EQ(damageCounters, 1);
    EXPECT_EQ(players[2]->getLifeTotal(), 20);
}

// #3932: no command follows a restart, so the kept cards came in without loyalty and counters.
TEST_F(RestartKeepTest, KeptCardsEnterWithTheirLoyaltyAndCounters)
{
    const RestartRequest request = keeping({"Walker", "Hydra"});

    game->beginNewGame(&request);

    const Server_Card *walker = onTable(players[0], "Walker");
    const Server_Card *hydra = onTable(players[0], "Hydra");
    ASSERT_NE(walker, nullptr);
    ASSERT_NE(hydra, nullptr);
    EXPECT_EQ(counterOn(walker, QStringLiteral("loyalty")), 4);
    EXPECT_EQ(counterOn(hydra, QStringLiteral("P1P1")), 3);
    EXPECT_EQ(cardsIn(players[1], "rfg"), 0);
    EXPECT_EQ(cardsIn(players[1], "hand") + cardsIn(players[1], "deck"), 30);
    EXPECT_FALSE(game->hasResolveHistory()) << "a restart can't be undone";
}

TEST_F(RestartKeepTest, TheActivatorMakesTheChoiceOfAKeptCard)
{
    const RestartRequest request = keeping({"Spirit"});

    game->beginNewGame(&request);

    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->responderId, 0);
    EXPECT_EQ(game->getActivePlayer(), 0);
    Command_PromptResponse response;
    response.set_prompt_id(pending->promptId);
    response.add_option(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPromptResponse(response, rc, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    const Server_Card *spirit = onTable(players[0], "Spirit");
    ASSERT_NE(spirit, nullptr);
    EXPECT_FALSE(spirit->getChosenColor().isEmpty());
}

TEST_F(RestartKeepTest, AKeptCardThatAsksDoesNotHoldTheOthersBack)
{
    const RestartRequest request = keeping({"Spirit", "Hydra"});

    game->beginNewGame(&request);

    EXPECT_NE(game->getPendingResolve(), nullptr);
    const Server_Card *hydra = onTable(players[0], "Hydra");
    ASSERT_NE(hydra, nullptr);
    EXPECT_EQ(counterOn(hydra, QStringLiteral("P1P1")), 3);
}

TEST_F(RestartKeepTest, ASkippedUntapStepStillOffersTheKeptCardsTriggers)
{
    const RestartRequest request = keeping({"Freeze", "From Exile"});

    game->beginNewGame(&request);

    EXPECT_EQ(game->getActivePhase(), 1) << "the untap step was skipped";
    EXPECT_EQ(cardsIn(players[0], "stack"), 1);
}

TEST_F(RestartKeepTest, KeptCardsEnterFromExile)
{
    const RestartRequest request = keeping({"From Exile", "From Hand"});

    game->beginNewGame(&request);

    EXPECT_EQ(count(players[0], "table", "From Exile"), 1);
    EXPECT_EQ(count(players[0], "table", "From Hand"), 1);
    QStringList offered;
    for (const Server_Card *card : players[0]->getZones().value("stack")->getCards()) {
        ASSERT_NE(card->getOfferedTriggerSource(), nullptr);
        offered.append(card->getOfferedTriggerSource()->getName());
    }
    EXPECT_EQ(offered, QStringList{"From Exile"});
}

TEST_F(RestartKeepTest, ARestartTakesTaxDamageAndPoisonAway)
{
    const auto tracked = [](const Server_Counter *counter) {
        return counter->getName().startsWith("Tax:") || counter->getName().startsWith("Cmdr dmg") ||
               counter->getName() == "poison";
    };
    int before = 0;
    for (Server_Player *player : players) {
        for (Server_Counter *counter : player->getCounters()) {
            if (tracked(counter)) {
                (void)counter->setCount(5);
                ++before;
            }
        }
    }
    ASSERT_EQ(before, 4 + 1 + 3); // everyone's poison, one commander's tax, and its damage to the three others

    const RestartRequest request = relicRestart(0, 1);
    game->beginNewGame(&request);

    int after = 0;
    for (Server_Player *player : players) {
        for (const Server_Counter *counter : player->getCounters()) {
            if (tracked(counter)) {
                EXPECT_EQ(counter->getCount(), 0) << counter->getName().toStdString();
                ++after;
            }
        }
        EXPECT_EQ(player->getLifeTotal(), 20);
    }
    EXPECT_EQ(after, before);
}

TEST_F(RestartKeepTest, ClientsSeeAKeptCardInExileBeforeItMoves)
{
    for (auto *ui : uis) {
        ui->events.clear();
    }
    const RestartRequest request = relicRestart(0, 1);

    game->beginNewGame(&request);

    for (auto *ui : uis) {
        int exiled = -1;
        bool moved = false;
        for (const GameEvent &event : ui->events) {
            if (event.HasExtension(Event_GameStateChanged::ext) && !moved) {
                for (const auto &player : event.GetExtension(Event_GameStateChanged::ext).player_list()) {
                    for (const auto &zone : player.zone_list()) {
                        if (player.properties().player_id() == 1 && zone.name() == "rfg" &&
                            zone.card_list_size() == 1) {
                            exiled = zone.card_list(0).id();
                        }
                    }
                }
            } else if (event.HasExtension(Event_MoveCard::ext)) {
                const auto &move = event.GetExtension(Event_MoveCard::ext);
                if (move.start_zone() == "rfg" && move.target_zone() == "table") {
                    moved = true;
                    EXPECT_EQ(move.card_id(), exiled);
                    EXPECT_EQ(move.target_player_id(), 0);
                }
            }
        }
        EXPECT_NE(exiled, -1);
        EXPECT_TRUE(moved);
    }
}
