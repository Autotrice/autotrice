/** @file t8_1056_plotzone_library_top_test.cpp
 *  @brief t8-1056: Mode$ PlotZone static and Plot granted to the library top (Fblthp, Lost on the Range): t8-1056: Mode$ PlotZone static and Plot granted to the library top (Fblthp, Lost on the Range)
 *         Uses made-up scripts only.
 *  @ingroup Tests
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"fblthp", "Name:Test Fblthp\nManaCost:1 U\nTypes:Creature Homunculus\nPT:1/1\n"
               "S:Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | AffectedZone$ Library | MayLookAt$ You\n"
               "S:Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | AffectedZone$ Library | "
               "AddKeyword$ Plot:CardManaCost\n"
               "S:Mode$ PlotZone | ValidCard$ Card.TopLibrary+YouCtrl+nonLand\n"},
    {"sorcery", "Name:Test Sorcery\nManaCost:2 R\nTypes:Sorcery\nA:SP$ GainLife | Cost$ 2 R | Defined$ You | LifeAmount$ 2\n"},
    {"mountain", "Name:Test Mountain\nTypes:Basic Land Mountain\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 27; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Fblthp", "main");
    deck.addCard("Test Sorcery", "main");
    deck.addCard("Test Mountain", "main");
    return deck.writeToString_Native().toStdString();
}

class T81056PlotzoneLibraryTopTest : public ::testing::Test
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
};

Server_CardZone *zoneOf(Server_Player *player, const char *name)
{
    return player->getZones().value(name, nullptr);
}

/// Puts the named card on top of its owner's library (through the hand when it sits deeper in the library).
Server_Card *toTop(Server_Player *player, const QString &name)
{
    Server_Card *card = nullptr;
    for (Server_Card *c : zoneOf(player, ZoneNames::HAND)->getCards()) {
        card = c->getName() == name ? c : card;
    }
    if (!card) {
        const QList<Server_Card *> cards = zoneOf(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zoneOf(player, ZoneNames::DECK), {&move},
                                           zoneOf(player, ZoneNames::HAND), 0, 0),
                          Response::RespOk);
                card = zoneOf(player, ZoneNames::HAND)->getCards().last();
                break;
            }
        }
    }
    if (!card) {
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage ges;
    EXPECT_EQ(player->moveCard(ges, zoneOf(player, ZoneNames::HAND), {&move},
                               zoneOf(player, ZoneNames::DECK), 0, 0),
              Response::RespOk);
    return zoneOf(player, ZoneNames::DECK)->getCards().first();
}

void setPool(Server_Player *player, const char *name, int value)
{
    for (Server_Counter *c : player->getCounters()) {
        if (c->getName() == QLatin1String(name)) {
            c->setCount(value);
            return;
        }
    }
    ADD_FAILURE() << "no counter " << name;
}

int totalPool(Server_Player *player)
{
    int n = 0;
    for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == QLatin1String(name)) {
                n += c->getCount();
            }
        }
    }
    return n;
}

int plotNotices(const GameEventStorage &ges)
{
    int n = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::COST_PAID) {
            ++n;
        }
    }
    return n;
}

class PlotZoneTest : public T81056PlotzoneLibraryTopTest
{
protected:
    void mainPhase()
    {
        game->setActivePlayer(0);
        game->setActivePhase(3);
    }

    /// Fblthp on the battlefield, @p top on top of the library, the pool set to {2}{R}.
    Server_Card *setUpTop(const QString &top, bool withFblthp = true)
    {
        startGame();
        mainPhase();
        if (withFblthp) {
            put(players[0], QStringLiteral("Test Fblthp"));
        }
        setPool(players[0], "r", 1);
        setPool(players[0], "x", 2);
        return toTop(players[0], top);
    }

    Server_Card *plotTop(GameEventStorage &ges, bool expectOk = true)
    {
        Server_Card *top = zone(players[0], ZoneNames::DECK)->getCards().first();
        Command_MoveCard cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::DECK);
        cmd.set_target_player_id(players[0]->getPlayerId());
        cmd.set_target_zone(ZoneNames::EXILE);
        cmd.set_x(0);
        cmd.set_y(0);
        cmd.set_intent(Command_MoveCard::INTENT_PLOT);
        cmd.mutable_cards_to_move()->add_card()->set_card_id(0);
        ResponseContainer rc(0);
        const Response::ResponseCode code = players[0]->cmdMoveCard(cmd, rc, ges);
        if (expectOk) {
            EXPECT_EQ(code, Response::RespOk);
        } else {
            EXPECT_NE(code, Response::RespOk);
        }
        return top;
    }
};

TEST_F(PlotZoneTest, FblthpShapeIsSupported)
{
    const auto lookup = server.library.find(QStringLiteral("Test Fblthp"));
    ASSERT_TRUE(lookup);
    const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[0]);
    EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(QStringLiteral(", ")).toStdString();
}

TEST_F(PlotZoneTest, TopNonlandIsPlottedForItsManaCost)
{
    ASSERT_NE(setUpTop(QStringLiteral("Test Sorcery")), nullptr);
    GameEventStorage ges;
    Server_Card *card = plotTop(ges);
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(card->getName(), QStringLiteral("Test Sorcery"));
    EXPECT_TRUE(card->isPlotted());
    EXPECT_EQ(card->getPlottedEpoch(), game->getTurnEpoch());
    EXPECT_EQ(totalPool(players[0]), 0) << "{2}{R} spent from the pool";
    EXPECT_EQ(plotNotices(ges), 1);
}

TEST_F(PlotZoneTest, TopLandIsNotPlotted)
{
    ASSERT_NE(setUpTop(QStringLiteral("Test Mountain")), nullptr);
    GameEventStorage ges;
    Server_Card *card = plotTop(ges, /*expectOk=*/false);
    ASSERT_NE(card, nullptr);
    EXPECT_FALSE(card->isPlotted());
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::DECK)) << "a refused plot leaves the top card there";
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first(), card);
    EXPECT_EQ(totalPool(players[0]), 3);
    EXPECT_EQ(plotNotices(ges), 0);
}

TEST_F(PlotZoneTest, WithoutThePlotZoneStaticNothingIsPlotted)
{
    ASSERT_NE(setUpTop(QStringLiteral("Test Sorcery"), false), nullptr);
    GameEventStorage ges;
    Server_Card *card = plotTop(ges, /*expectOk=*/false);
    ASSERT_NE(card, nullptr);
    EXPECT_FALSE(card->isPlotted());
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::DECK));
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first(), card);
    EXPECT_EQ(totalPool(players[0]), 3);
}

TEST_F(PlotZoneTest, OnlyTheTopCardCanBePlotted)
{
    ASSERT_NE(setUpTop(QStringLiteral("Test Sorcery")), nullptr);
    CardToMove move;
    move.set_card_id(1); // the second card of the library
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::DECK), {&move},
                                   zone(players[0], ZoneNames::EXILE), 0, 0),
              Response::RespOk);
    EXPECT_FALSE(zone(players[0], ZoneNames::EXILE)->getCards().last()->isPlotted());
    EXPECT_EQ(totalPool(players[0]), 3);
}

TEST_F(PlotZoneTest, OutsideTheMainPhaseIsNotAPlot)
{
    ASSERT_NE(setUpTop(QStringLiteral("Test Sorcery")), nullptr);
    game->setActivePhase(5);
    GameEventStorage ges;
    Server_Card *card = plotTop(ges, /*expectOk=*/false);
    ASSERT_NE(card, nullptr);
    EXPECT_FALSE(card->isPlotted());
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::DECK));
}

TEST_F(PlotZoneTest, UndoManaPutsTheCardBackOnTopAndRefunds)
{
    ASSERT_NE(setUpTop(QStringLiteral("Test Sorcery")), nullptr);
    GameEventStorage ges;
    ASSERT_NE(plotTop(ges), nullptr);
    EXPECT_EQ(totalPool(players[0]), 0);
    Command_UndoMana undo;
    ResponseContainer rc(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoMana(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 3);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    Server_Card *top = zone(players[0], ZoneNames::DECK)->getCards().first();
    EXPECT_EQ(top->getName(), QStringLiteral("Test Sorcery"));
    EXPECT_FALSE(top->isPlotted());
}

TEST_F(PlotZoneTest, PlottedTopCardIsCastFreeOnALaterTurn)
{
    ASSERT_NE(setUpTop(QStringLiteral("Test Sorcery")), nullptr);
    GameEventStorage ges;
    Server_Card *card = plotTop(ges);
    ASSERT_NE(card, nullptr);
    game->setActivePlayer(1);
    game->setActivePlayer(0);
    game->setActivePhase(3);
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage castGes;
    ASSERT_EQ(players[0]->moveCard(castGes, zone(players[0], ZoneNames::EXILE), {&move},
                                   zone(players[0], ZoneNames::STACK), 0, 0),
              Response::RespOk);
    Server_Card *spell = zone(players[0], ZoneNames::STACK)->getCards().last();
    Command_PayCost pay;
    pay.set_card_id(spell->getId());
    pay.set_preview(true);
    ResponseContainer rc(0);
    GameEventStorage payGes;
    ASSERT_EQ(players[0]->cmdPayCost(pay, rc, payGes), Response::RespOk);
    auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    ASSERT_NE(re, nullptr);
    EXPECT_TRUE(re->cost().empty() || re->cost() == "0") << re->cost();
}

TEST_F(PlotZoneTest, AutomationOffPlotsNothing)
{
    startGame(false, false);
    mainPhase();
    put(players[0], QStringLiteral("Test Fblthp"));
    setPool(players[0], "r", 1);
    setPool(players[0], "x", 2);
    ASSERT_NE(toTop(players[0], QStringLiteral("Test Sorcery")), nullptr);
    GameEventStorage ges;
    Server_Card *card = plotTop(ges, /*expectOk=*/false);
    ASSERT_NE(card, nullptr);
    EXPECT_FALSE(card->isPlotted());
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::DECK));
    EXPECT_EQ(totalPool(players[0]), 3);
}

} // namespace
