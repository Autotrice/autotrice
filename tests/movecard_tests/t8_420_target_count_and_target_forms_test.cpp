/** @file t8_420_target_count_and_target_forms_test.cpp
 *  @brief t8-420: target forms the target gate used to refuse. A player target acting on several origin zones at
 *         once (ChangeZoneAll, the Identity Crisis shape) and the no-target `ValidSource$` move of counters onto
 *         the source (MoveCounter, the Spike Cannibal shape). Made-up scripts only.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

// Made-up scripts: the shapes of the blocked cards, kept verbatim apart from the card names.
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wurm", "Name:Test Wurm\nManaCost:5 G\nTypes:Creature Wurm\nPT:6/6\n"},
    // Identity Crisis: a player target exiles from hand and graveyard.
    {"crisis", "Name:Test Crisis\nManaCost:2 B\nTypes:Sorcery\n"
               "A:SP$ ChangeZoneAll | Origin$ Hand,Graveyard | Destination$ Exile | ValidTgts$ Player | "
               "ChangeType$ Card | SpellDescription$ Exile all cards from target player's hand and graveyard.\n"},
    // The same origins on a card target: the move side reads one origin, so it stays manual.
    {"crisiscard", "Name:Test Crisis Card\nManaCost:2 B\nTypes:Sorcery\n"
                   "A:SP$ ChangeZoneAll | Origin$ Hand,Graveyard | Destination$ Exile | ValidTgts$ Creature | "
                   "ChangeType$ Card\n"},
    // Exile is not an origin the targeted-player move reads: stays manual.
    {"crisisexile", "Name:Test Crisis Exile\nManaCost:2 B\nTypes:Sorcery\n"
                    "A:SP$ ChangeZoneAll | Origin$ Hand,Exile | Destination$ Exile | ValidTgts$ Player | "
                    "ChangeType$ Card\n"},
    // Spike Cannibal: every +1/+1 counter from each creature onto itself.
    {"cannibal", "Name:Test Cannibal\nManaCost:1 B\nTypes:Creature Spike\nPT:2/2\n"
                 "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                 "Execute$ TrigMove | TriggerDescription$ When this enters, move all +1/+1 counters from each "
                 "creature onto it.\n"
                 "SVar:TrigMove:DB$ MoveCounter | ValidSource$ Creature | Defined$ Self | CounterType$ P1P1 | "
                 "CounterNum$ All\n"},
    // CounterNum$ Any asks how many come from each source: still manual.
    {"cannibalany", "Name:Test Cannibal Any\nManaCost:1 B\nTypes:Creature Spike\nPT:0/0\n"
                    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                    "Execute$ TrigMove | TriggerDescription$ When this enters, move any number of +1/+1 counters "
                    "from each creature onto it.\n"
                    "SVar:TrigMove:DB$ MoveCounter | ValidSource$ Creature | Defined$ Self | CounterType$ P1P1 | "
                    "CounterNum$ Any\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Crisis", "Test Crisis Card", "Test Crisis Exile", "Test Cannibal", "Test Cannibal Any"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (const char *name : {"Test Bear", "Test Wurm"}) {
        for (int i = 0; i < 8; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class TargetFormsTest : public ::testing::Test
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

    /// Draws the arrow of @p spell at @p target (a card or a player), as a client would.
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

    static int counter(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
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

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
};

QStringList reasonsOf(const rules::CardScriptLibrary &library, const char *name)
{
    QStringList all;
    const auto found = library.find(QString::fromLatin1(name));
    for (const rules::CardFace &face : found.script->faces) {
        for (const auto &ability : rules::checkSupport(face).abilities) {
            all += ability.reasons;
        }
    }
    return all;
}

} // namespace

// Identity Crisis: `Origin$ Hand,Graveyard` on a player target is now read (one move per origin).
TEST_F(TargetFormsTest, ParserAcceptsMultiOriginPlayerTargetedChangeZoneAll)
{
    EXPECT_TRUE(reasonsOf(server.library, "Test Crisis").isEmpty())
        << reasonsOf(server.library, "Test Crisis").join(' ').toStdString();
}

// A card target still moves from one origin only.
TEST_F(TargetFormsTest, ParserStillRefusesMultiOriginOnACardTarget)
{
    EXPECT_TRUE(reasonsOf(server.library, "Test Crisis Card").contains(QStringLiteral("targets:ChangeZoneAll")))
        << reasonsOf(server.library, "Test Crisis Card").join(' ').toStdString();
}

// Exile is not an origin the targeted-player move reads.
TEST_F(TargetFormsTest, ParserStillRefusesAnOriginAPlayerTargetCannotMoveFrom)
{
    EXPECT_TRUE(reasonsOf(server.library, "Test Crisis Exile").contains(QStringLiteral("targets:ChangeZoneAll")))
        << reasonsOf(server.library, "Test Crisis Exile").join(' ').toStdString();
}

// The targeted player's hand and graveyard are both exiled, and one undo puts everything back.
TEST_F(TargetFormsTest, ChangeZoneAllMovesFromEveryOriginOfTheTargetedPlayerAndUndoRestores)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::HAND);
    put(players[1], "Test Wurm", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Crisis", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Wurm"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Wurm"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 0) << "only the targeted player";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Wurm"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 0);
}

// Spike Cannibal: `ValidSource$ Creature | Defined$ Self | CounterType$ P1P1 | CounterNum$ All` has no target.
TEST_F(TargetFormsTest, ParserAcceptsMoveCounterFromValidSourceOntoSelf)
{
    EXPECT_TRUE(reasonsOf(server.library, "Test Cannibal").isEmpty())
        << reasonsOf(server.library, "Test Cannibal").join(' ').toStdString();
}

// CounterNum$ Any asks how many come from each source: not read.
TEST_F(TargetFormsTest, ParserStillRefusesMoveCounterAnyPerSource)
{
    EXPECT_TRUE(reasonsOf(server.library, "Test Cannibal Any").contains(QStringLiteral("targets:MoveCounter")))
        << reasonsOf(server.library, "Test Cannibal Any").join(' ').toStdString();
}

// Every +1/+1 counter of every creature lands on the Cannibal, and one undo puts them back.
TEST_F(TargetFormsTest, MoveCounterTakesAllCountersOfTheKindFromEachCreature)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *wurm = put(players[1], "Test Wurm", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(wurm, nullptr);
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("P1P1"), 2));
    ASSERT_TRUE(wurm->setCounterByType(QStringLiteral("P1P1"), 3));
    Server_Card *cannibal = enter(players[0], "Test Cannibal");
    ASSERT_NE(cannibal, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr) << "the enters trigger";
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(counter(cannibal, "P1P1"), 5);
    EXPECT_EQ(counter(bear, "P1P1"), 0);
    EXPECT_EQ(counter(wurm, "P1P1"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(counter(cannibal, "P1P1"), 0);
    EXPECT_EQ(counter(bear, "P1P1"), 2);
    EXPECT_EQ(counter(wurm, "P1P1"), 3);
}
