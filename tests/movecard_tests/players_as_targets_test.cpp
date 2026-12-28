/** @file players_as_targets_test.cpp
 *  @brief E4: Players as targets and trigger subjects: E4: Players as targets and trigger subjects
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ward", "Name:Test Ward\nManaCost:2\nTypes:Creature Mouse\nPT:2/2\n"
             "T:Mode$ BecomesTarget | ValidTarget$ You | ValidSource$ SpellAbility.OppCtrl | "
             "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 3\n"},
    {"either", "Name:Test Either\nManaCost:2\nTypes:Creature Mouse\nPT:2/2\n"
               "T:Mode$ BecomesTarget | ValidTarget$ You,Creature.YouCtrl+inZoneBattlefield | "
               "ValidSource$ SpellAbility.OppCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3\n"},
    {"foe", "Name:Test Foe\nManaCost:2\nTypes:Creature Mouse\nPT:2/2\n"
            "T:Mode$ BecomesTarget | ValidTarget$ Opponent | TriggerZones$ Battlefield | Execute$ TrigLife\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
    {"venom", "Name:Test Venom\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ PutCounter | ValidTgts$ Player | CounterType$ POISON | CounterNum$ 2\n"},
    {"rot", "Name:Test Rot\nManaCost:B\nTypes:Sorcery\n"
            "A:SP$ PutCounter | ValidTgts$ Opponent | CounterType$ POISON | CounterNum$ 1\n"},
    {"spark", "Name:Test Spark\nManaCost:R\nTypes:Sorcery\n"
              "A:SP$ PutCounter | ValidTgts$ Player | CounterType$ ENERGY | CounterNum$ 3\n"},
    // The Gideon shape: the counters go on Self, the targeted opponent only feeds the X count.
    {"herald", "Name:Test Herald\nManaCost:2 W\nTypes:Creature Human\nPT:1/1\n"
               "T:Mode$ BecomesTarget | ValidTarget$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigCounters\n"
               "SVar:TrigCounters:DB$ PutCounter | Defined$ Self | ValidTgts$ Opponent | CounterType$ P1P1 | "
               "CounterNum$ X | SubAbility$ DBDraw\n"
               "SVar:X:TargetedPlayer$CreaturesInPlay\n"
               "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i < 4    ? "Test Ward"
                     : i < 8  ? "Test Either"
                     : i < 12 ? "Test Foe"
                     : i < 16 ? "Test Bear"
                     : i < 20 ? "Test Venom"
                     : i < 22 ? "Test Rot"
                     : i < 24 ? "Test Spark"
                              : "Test Bolt",
                     "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Herald", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayersAsTargetsTest : public ::testing::Test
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

static int lifeOf(Server_Player *p)
{
    return p->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
}

/// `from` owns the stack the spell sits on and draws the arrow to the player @p to (a player target has no zone).
Response::ResponseCode arrowToPlayer(Server_Game *game, Server_Player *from, Server_Card *spell, Server_Player *to)
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
    cmd->set_start_player_id(from->getPlayerId());
    cmd->set_start_zone(ZoneNames::STACK);
    cmd->set_start_card_id(spell->getId());
    cmd->set_target_player_id(to->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    const Response::ResponseCode code = from->processGameCommand(command, rc, ges);
    ges.sendToGame(game);
    return code;
}

Response::ResponseCode
arrowToCard(Server_Game *game, Server_Player *from, Server_Card *spell, Server_Player *to, Server_Card *target)
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
    cmd->set_start_player_id(from->getPlayerId());
    cmd->set_start_zone(ZoneNames::STACK);
    cmd->set_start_card_id(spell->getId());
    cmd->set_target_player_id(to->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_target_card_id(target->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    const Response::ResponseCode code = from->processGameCommand(command, rc, ges);
    ges.sendToGame(game);
    return code;
}

Server_Card *offerOf(Server_Player *player)
{
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            return card;
        }
    }
    return nullptr;
}

int offerCount(Server_Player *player)
{
    int n = 0;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        n += card->isOfferedTrigger() ? 1 : 0;
    }
    return n;
}

TEST_F(PlayersAsTargetsTest, OpponentSpellTargetingYouOffersTheTrigger)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Ward"), nullptr);
    Server_Card *theirs = put(players[1], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(game, players[1], theirs, players[0]), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1);
}

TEST_F(PlayersAsTargetsTest, YourOwnSpellOrAnotherPlayerAsTargetOffersNothing)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Ward"), nullptr);
    Server_Card *own = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(game, players[0], own, players[0]), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0) << "ValidSource$ SpellAbility.OppCtrl: your own spell does not count";
    Server_Card *aimed = put(players[1], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(game, players[1], aimed, players[2]), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0) << "a spell aimed at someone else is not aimed at you";
}

TEST_F(PlayersAsTargetsTest, YouAloneIgnoresPermanentTargets)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Ward"), nullptr);
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrowToCard(game, players[1], theirs, players[0], bear), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0);
}

TEST_F(PlayersAsTargetsTest, YouOrYourPermanentJudgesBothKindsOfTarget)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Either"), nullptr);
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *first = put(players[1], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(game, players[1], first, players[0]), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1);
    Server_Card *second = put(players[1], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrowToCard(game, players[1], second, players[0], bear), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 2);
    Server_Card *third = put(players[1], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(game, players[1], third, players[2]), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 2);
}

TEST_F(PlayersAsTargetsTest, OpponentTermNeedsAnotherPlayerAsTarget)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Foe"), nullptr);
    Server_Card *own = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(game, players[0], own, players[0]), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0);
    Server_Card *aimed = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(game, players[0], aimed, players[1]), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1);
}

TEST_F(PlayersAsTargetsTest, ResolvingTheOfferRunsTheEffectAndUndoRestoresIt)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Ward"), nullptr);
    Server_Card *theirs = put(players[1], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(game, players[1], theirs, players[0]), Response::RespOk);
    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr);
    const int life = lifeOf(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 3);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(PlayersAsTargetsTest, AutomationOffMakesNoOffer)
{
    startGame(false, false);
    ASSERT_NE(put(players[0], "Test Ward"), nullptr);
    Server_Card *theirs = put(players[1], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(game, players[1], theirs, players[0]), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0);
}

int counterOf(Server_Player *p, const QString &name)
{
    for (const Server_Counter *c : p->getCounters()) {
        if (c->getName().compare(name, Qt::CaseInsensitive) == 0) {
            return c->getCount();
        }
    }
    return 0;
}

int cardCounterOf(Server_Card *card, const QString &name)
{
    const int id = card ? card->counterIdForType(name) : -1;
    return id >= 0 ? card->getCounter(id) : 0;
}

// Gideon, Champion of Justice: "put a loyalty counter on CARDNAME for each creature target opponent controls". The
// counters land on the source, the count comes from the player the link targeted.
TEST_F(PlayersAsTargetsTest, PutCounterSelfCountsTheTargetedOpponentsCreatures)
{
    startGame(true);
    Server_Card *herald = put(players[0], "Test Herald");
    ASSERT_NE(herald, nullptr);
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    }
    ASSERT_NE(put(players[2], "Test Bear"), nullptr);
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrowToCard(game, players[0], bolt, players[0], herald), Response::RespOk);
    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrowToPlayer(game, players[0], offer, players[1]), Response::RespOk);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_EQ(cardCounterOf(herald, QStringLiteral("P1P1")), 3) << "three creatures of the targeted opponent";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1);
}

// A count that works out to 0 is an ordinary result: the link does nothing and the chain after it still runs.
TEST_F(PlayersAsTargetsTest, ZeroCounterCountStillRunsTheChain)
{
    startGame(true);
    Server_Card *herald = put(players[0], "Test Herald");
    ASSERT_NE(herald, nullptr);
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrowToCard(game, players[0], bolt, players[0], herald), Response::RespOk);
    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrowToPlayer(game, players[0], offer, players[2]), Response::RespOk); // no creatures there
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_EQ(cardCounterOf(herald, QStringLiteral("P1P1")), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1)
        << "the draw link after a 0-count PutCounter still runs";
}

TEST_F(PlayersAsTargetsTest, PutCounterOnATargetedPlayerAndUndo)
{
    startGame(true);
    Server_Card *spell = put(players[0], "Test Venom", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowToPlayer(game, players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(counterOf(players[1], QStringLiteral("poison")), 2);
    EXPECT_EQ(counterOf(players[0], QStringLiteral("poison")), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(counterOf(players[1], QStringLiteral("poison")), 0);
}

TEST_F(PlayersAsTargetsTest, PutCounterCanTargetYourself)
{
    startGame(true);
    Server_Card *spell = put(players[0], "Test Venom", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowToPlayer(game, players[0], spell, players[0]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(counterOf(players[0], QStringLiteral("poison")), 2);
}

TEST_F(PlayersAsTargetsTest, OpponentOnlyTargetTakesAnOpponentNotYou)
{
    startGame(true);
    Server_Card *spell = put(players[0], "Test Rot", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    arrowToPlayer(game, players[0], spell, players[0]);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(counterOf(players[0], QStringLiteral("poison")), 0);
    Server_Card *second = put(players[0], "Test Rot", ZoneNames::STACK);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(arrowToPlayer(game, players[0], second, players[2]), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], second, ges2), Response::RespOk);
    EXPECT_EQ(counterOf(players[2], QStringLiteral("poison")), 1);
}

TEST_F(PlayersAsTargetsTest, EnergyCounterIsCreatedOnTheTargetedPlayer)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Spark", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowToPlayer(game, players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(counterOf(players[1], QStringLiteral("energy")), 3);
}

TEST_F(PlayersAsTargetsTest, PlayerCounterSpellWithoutATargetChangesNothing)
{
    startGame(true);
    Server_Card *spell = put(players[0], "Test Venom", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    for (Server_Player *p : players) {
        EXPECT_EQ(counterOf(p, QStringLiteral("poison")), 0);
    }
}

} // namespace
