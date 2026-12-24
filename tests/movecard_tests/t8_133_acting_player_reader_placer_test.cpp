/** @file t8_133_acting_player_reader_placer_test.cpp
 *  @brief Acting-player reader: `Placer$` on PutCounter and PutCounterAll.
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
    // Vorinclex-style: doubles the counters its controller puts.
    {"vorin", "Name:Test Vorin\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
              "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.inZoneBattlefield | "
              "ValidSource$ You | ValidCounterType$ P1P1 | ReplaceWith$ Dbl | Description$ twice\n"
              "SVar:Dbl:DB$ ReplaceCounter | ValidCounterType$ P1P1 | Amount$ X\n"
              "SVar:X:ReplaceCount$CounterNum/Twice\n"},
    // The same put through the counter-defined handler (RememberPut$).
    {"blessr", "Name:Test Bless Remember\nManaCost:1 W\nTypes:Instant\n"
               "A:SP$ PutCounter | ValidTgts$ Creature | Placer$ TargetedController | CounterType$ P1P1 | "
               "CounterNum$ 1 | RememberPut$ True\n"},
    // Several players is not one placer: stays manual.
    {"blessall", "Name:Test Bless All\nManaCost:1 W\nTypes:Instant\n"
                 "A:SP$ PutCounter | ValidTgts$ Creature | Placer$ Player | CounterType$ P1P1 | CounterNum$ 1\n"},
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
        deck.addCard("Test Vorin", "main");
        deck.addCard("Test Bless Remember", "main");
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

// Whether the parser marks a one-ability script supported (the server then has to be able to run it).
bool placerSupported(const QString &placer, const QString &prefix = QString(), const QString &ability = QString())
{
    const QString text = QStringLiteral("Name:T\nManaCost:1\nTypes:Instant\n") + prefix +
                         (ability.isEmpty() ? QStringLiteral("A:SP$ PutCounter | ValidTgts$ Creature | ") : ability) +
                         QStringLiteral("Placer$ ") + placer + QStringLiteral(" | CounterType$ P1P1 | CounterNum$ 1\n");
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

TEST(T8_133PlacerParser, OnePlayerFormsAreSupported)
{
    EXPECT_TRUE(placerSupported(QStringLiteral("You")));
    EXPECT_TRUE(placerSupported(QStringLiteral("TargetedController")));
    EXPECT_TRUE(placerSupported(QStringLiteral("TargetedOwner")));
    EXPECT_TRUE(placerSupported(
        QStringLiteral("ThisTargetedPlayer"), {},
        QStringLiteral("A:SP$ PutCounterAll | ValidTgts$ Player | ValidCards$ Creature | CounterType$ P1P1 | ")));
}

// Quicksilver Fountain's form needs a trigger that names a player; a spell has none, so it stays manual there.
TEST(T8_133PlacerParser, TriggeredPlayerOnASpellStaysManual)
{
    EXPECT_FALSE(placerSupported(QStringLiteral("TriggeredPlayer")));
}

TEST(T8_133PlacerParser, ManyPlayerFormsStayManual)
{
    for (const char *word : {"Player", "Opponent", "Player.Opponent", "TargetedAndYou", "NonTargeted",
                             "NonTargetedController", "Remembered", "Player.OpponentOf You", "You & Opponent",
                             "TriggeredTargets", "RememberedController", "ImprintedController",
                             "ChosenCardController"}) {
        EXPECT_FALSE(placerSupported(QString::fromLatin1(word))) << word;
    }
}

// A targeted-player placer needs a player target: a creature-only ValidTgts$ names no player.
TEST(T8_133PlacerParser, TargetedPlayerNeedsAPlayerTarget)
{
    EXPECT_FALSE(placerSupported(QStringLiteral("TargetedPlayer")));
    EXPECT_TRUE(placerSupported(
        QStringLiteral("TargetedPlayer"), {},
        QStringLiteral("A:SP$ PutCounterAll | ValidTgts$ Player | ValidCards$ Creature | CounterType$ P1P1 | ")));
}

// Counter replacements read `ValidSource$ You` against the placer, not the caster (CR 122.6).
TEST_F(T8_133ActingPlayerReaderPlacerTest, ReplacementSourceIsThePlacer)
{
    for (const char *spellName : {"Test Bless", "Test Bless Remember"}) {
        SCOPED_TRACE(spellName);
        delete game;
        game = nullptr;
        startGame();
        Server_Card *theirs = put(players[1], "Test Bear");
        put(players[1], "Test Vorin");
        Server_Card *spell = put(players[0], QString::fromLatin1(spellName), ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(aim(players[0], spell, theirs), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        // Player 1 is the placer, so their "counters you put" doubler applies: 1 doubled.
        EXPECT_EQ(theirs->getCounter(theirs->counterIdForType(QStringLiteral("+1/+1"))), 2);
        // Undo puts it back.
        Command_UndoResolve undo;
        ResponseContainer rc(0);
        GameEventStorage undoGes;
        EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
        EXPECT_EQ(theirs->getCounter(theirs->counterIdForType(QStringLiteral("+1/+1"))), 0);
    }
}

// The counter-defined handler attributes the placement too: the placer's watcher triggers, the caster's does not.
TEST_F(T8_133ActingPlayerReaderPlacerTest, HandlerPathIsAttributedToThePlacer)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    put(players[0], "Test Watch");
    put(players[1], "Test Watch");
    Server_Card *spell = put(players[0], "Test Bless Remember", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(aim(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    game->offerTriggers(ges);
    EXPECT_EQ(theirs->getCounter(theirs->counterIdForType(QStringLiteral("+1/+1"))), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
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

} // namespace
