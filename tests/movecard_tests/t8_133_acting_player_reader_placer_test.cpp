/** @file t8_133_acting_player_reader_placer_test.cpp
 *  @brief Acting-player reader: `Placer$` on PutCounter and PutCounterAll.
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
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// A standalone test links its own copy of the global the server_remote library reads.
RNG_Abstract *rng = nullptr;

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

// `Placer$` names the player the counters are put by (Shadrix Silverquill: the targeted player puts a counter on
// each creature they control; Quicksilver Fountain: the triggered player puts one on a land of theirs).
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"shadrix", "Name:Test Shadrix\nManaCost:1 B\nTypes:Sorcery\n"
                "A:SP$ PutCounterAll | ValidTgts$ Player | Placer$ TargetedPlayer | "
                "ValidCards$ Creature.TargetedPlayerCtrl | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"watch", "Name:Test Watch\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ CounterAddedOnce | ValidSource$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"bless", "Name:Test Bless\nManaCost:1 W\nTypes:Instant\n"
              "A:SP$ PutCounter | ValidTgts$ Creature | Placer$ TargetedController | CounterType$ P1P1 | "
              "CounterNum$ 1\n"},
    // Several players is not one placer: stays manual.
    {"blessall", "Name:Test Bless All\nManaCost:1 W\nTypes:Instant\n"
                 "A:SP$ PutCounter | ValidTgts$ Creature | Placer$ Player | CounterType$ P1P1 | CounterNum$ 1\n"},
    // Vorinclex, Monstrous Raider: doubles the counters its controller puts, halves the ones an opponent puts.
    {"vorinclex", "Name:Test Vorinclex\nManaCost:4\nTypes:Artifact\n"
                  "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ You | "
                  "ValidObject$ Permanent.inZoneBattlefield,Player | ReplaceWith$ DoubleCounters\n"
                  "SVar:DoubleCounters:DB$ ReplaceCounter | ValidSource$ You | Amount$ X\n"
                  "SVar:X:ReplaceCount$CounterNum/Twice\n"
                  "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ Opponent | "
                  "ValidObject$ Permanent.inZoneBattlefield,Player | ReplaceWith$ HalfCounters\n"
                  "SVar:HalfCounters:DB$ ReplaceCounter | ValidSource$ Opponent | Amount$ Y\n"
                  "SVar:Y:ReplaceCount$CounterNum/HalfDown\n"},
    // The placer beside a Choices$ pick, and beside a player's counters.
    {"nightmare", "Name:Test Nightmare\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ LoseLife | ValidTgts$ Opponent | LifeAmount$ 1 | SubAbility$ DBCounter\n"
                  "SVar:DBCounter:DB$ PutCounter | Choices$ Creature.OppCtrl | Chooser$ TargetedPlayer | "
                  "Placer$ TargetedPlayer | CounterType$ P1P1 | CounterNum$ 2\n"},
    {"battery", "Name:Test Battery\nManaCost:1 B\nTypes:Sorcery\n"
                "A:SP$ LoseLife | ValidTgts$ Opponent | LifeAmount$ 1 | SubAbility$ DBCounter\n"
                "SVar:DBCounter:DB$ PutCounter | Defined$ You | Placer$ TargetedPlayer | CounterType$ ENERGY | "
                "CounterNum$ 2\n"},
    {"meter", "Name:Test Meter\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ CounterAddedOnce | ValidSource$ You | ValidPlayer$ Opponent | CounterType$ ENERGY | "
              "TriggerZones$ Battlefield | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Shadrix", "main");
        deck.addCard("Test Watch", "main");
        deck.addCard("Test Bless", "main");
        deck.addCard("Test Bless All", "main");
        deck.addCard("Test Vorinclex", "main");
        deck.addCard("Test Nightmare", "main");
        deck.addCard("Test Battery", "main");
        deck.addCard("Test Meter", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_133ActingPlayerReaderPlacerTest : public ::testing::Test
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

    static Response::ResponseCode aim(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell from player 0, pointed at player 1, and resolves it.
    Response::ResponseCode resolveAtOpponent(const QString &name, GameEventStorage &ges)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        if (!spell) {
            return Response::RespNameNotFound;
        }
        Command_CreateArrow cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(players[1]->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage arrowGes;
        EXPECT_EQ(players[0]->cmdCreateArrow(cmd, rc, arrowGes), Response::RespOk);
        return resolve(players[0], spell, ges);
    }

    static int plusCounters(Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("+1/+1")));
    }

    static int energy(Server_Player *player)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName().compare(QLatin1String("energy"), Qt::CaseInsensitive) == 0) {
                return counter->getCount();
            }
        }
        return 0;
    }

    static int count(Server_Player *player, const char *zoneName, const char *name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name;
        }
        return n;
    }

    static Server_Card *firstOn(Server_Player *player, const char *name)
    {
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }
};

TEST_F(T8_133ActingPlayerReaderPlacerTest, PutCounterAllPlacedByTheTargetedPlayer)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Shadrix", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow cmd;
    cmd.set_start_player_id(players[0]->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(players[1]->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, arrowGes), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(theirs->getCounter(theirs->counterIdForType(QStringLiteral("+1/+1"))), 1);
    EXPECT_EQ(mine->getCounter(mine->counterIdForType(QStringLiteral("+1/+1"))), 0);
}

// The placement is the placer's: a "whenever you put counters" watcher of the placer is triggered, the caster's is not.
TEST_F(T8_133ActingPlayerReaderPlacerTest, PlacementIsAttributedToThePlacer)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    put(players[0], "Test Watch");
    put(players[1], "Test Watch");
    Server_Card *spell = put(players[0], "Test Bless", ZoneNames::STACK);
    ASSERT_NE(theirs, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(aim(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    game->offerTriggers(ges);
    EXPECT_EQ(theirs->getCounter(theirs->counterIdForType(QStringLiteral("+1/+1"))), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
}

// Placer$ forms that can name several players, none, or a chain-produced set are not one placer: the parser keeps
// them manual instead of refusing the card when it is played. A creature-only target names no player either.
TEST(T8_133PlacerParser, ManyPlayerAndCardOnlyFormsStayManual)
{
    const auto supported = [](const QString &placer) {
        const QString text = QStringLiteral("Name:T\nManaCost:1\nTypes:Instant\n"
                                            "A:SP$ PutCounter | ValidTgts$ Creature | Placer$ ") +
                             placer + QStringLiteral(" | CounterType$ P1P1 | CounterNum$ 1\n");
        const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        return s.abilities.size() == 1 && s.abilities[0].supported;
    };
    for (const char *word :
         {"Player.OpponentOf You", "You & Opponent", "TriggeredTargets", "RememberedController", "RememberedOwner",
          "ImprintedController", "ImprintedOwner", "ChosenCardController", "TargetedPlayer", "TargetedAndYou"}) {
        EXPECT_FALSE(supported(QString::fromLatin1(word))) << word;
    }
    EXPECT_TRUE(supported(QStringLiteral("TargetedController")));
    // The player of a RepeatEach pass; the resolve refuses when it is not exactly one.
    EXPECT_TRUE(supported(QStringLiteral("Player.IsRemembered")));
}

TEST_F(T8_133ActingPlayerReaderPlacerTest, SeveralPlayersAsPlacerStayManual)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Bless All", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(aim(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(theirs->getCounter(theirs->counterIdForType(QStringLiteral("+1/+1"))), 0);
}

// #3071: counter replacements read who puts the counters. The caster's Vorinclex sees an opponent put them.
TEST_F(T8_133ActingPlayerReaderPlacerTest, TheCastersReplacementSeesAnOpponentPutTheCounters)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    put(players[0], "Test Vorinclex");
    GameEventStorage ges;
    ASSERT_EQ(resolveAtOpponent("Test Shadrix", ges), Response::RespOk);
    EXPECT_EQ(plusCounters(theirs), 0); // half of 1, rounded down
}

TEST_F(T8_133ActingPlayerReaderPlacerTest, ThePlacersReplacementSeesItsControllerPutTheCounters)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    put(players[1], "Test Vorinclex");
    GameEventStorage ges;
    ASSERT_EQ(resolveAtOpponent("Test Shadrix", ges), Response::RespOk);
    EXPECT_EQ(plusCounters(theirs), 2);
}

// A pick of the permanent (Choices$) goes through another handler, which has to read the placer too.
TEST_F(T8_133ActingPlayerReaderPlacerTest, WithAChoiceThePlacerPutsTheCounters)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    put(players[0], "Test Watch");
    put(players[1], "Test Watch");
    put(players[0], "Test Vorinclex");
    GameEventStorage ges;
    ASSERT_EQ(resolveAtOpponent("Test Nightmare", ges), Response::RespOk);
    game->offerTriggers(ges);
    EXPECT_EQ(plusCounters(theirs), 1); // half of 2
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
}

TEST_F(T8_133ActingPlayerReaderPlacerTest, ThePlacerPutsAPlayersCounters)
{
    startGame();
    put(players[0], "Test Vorinclex");
    put(players[1], "Test Meter");
    GameEventStorage ges;
    ASSERT_EQ(resolveAtOpponent("Test Battery", ges), Response::RespOk);
    game->offerTriggers(ges);
    EXPECT_EQ(energy(players[0]), 1);                                    // half of 2
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1); // "whenever you put {E} on an opponent"
}

} // namespace
