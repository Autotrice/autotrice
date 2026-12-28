/** @file train_t5b_repl_etb_tapped_counters_test.cpp
 *  @brief T5B-REPL-ETB-TAPPED-COUNTERS: enters-tapped bodies with count-expression gates, reveal-or-control lines
 *         and enter-with-counters chains that keep a permanent Animate. Scripts are made-up cards in Forge syntax.
 *         (RNG_Abstract *rng is provided by movecard_rng.cpp)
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"soldier", "Name:Test Soldier\nManaCost:1 W\nTypes:Creature Soldier\nPT:2/2\n"},
    // A land that enters tapped while a count expression holds (the shape of Starting Town's turn check).
    {"gate", "Name:Test Gate Land\nManaCost:no cost\nTypes:Land\n"
             "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ GateTapped | "
             "ReplacementResult$ Updated\n"
             "SVar:GateTapped:DB$ Tap | Defined$ Self | ETB$ True | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1\n"
             "SVar:X:Count$Valid Creature.YouCtrl\n"},
    // "You may reveal a Soldier; it enters tapped unless you revealed one or control one" (Fortified Beachhead).
    {"camp", "Name:Test Camp\nManaCost:no cost\nTypes:Land\n"
             "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ CampReveal | "
             "ReplacementResult$ Updated\n"
             "SVar:CampReveal:DB$ Reveal | RevealValid$ Soldier | Optional$ True | RememberRevealed$ True | "
             "SubAbility$ CampTap\n"
             "SVar:CampTap:DB$ Tap | ETB$ True | Defined$ Self | ConditionCheckSVar$ Presence | "
             "ConditionSVarCompare$ EQ0 | SubAbility$ CampCleanup\n"
             "SVar:CampCleanup:DB$ Cleanup | ClearRemembered$ True\n"
             "SVar:Presence:Count$RememberedSize/Plus.SoldierControlled\n"
             "SVar:SoldierControlled:Count$Valid Soldier.inZoneBattlefield+YouCtrl\n"},
    // A creature that enters with counters and keeps a keyword (Pouncing Wurm's kicked body).
    {"wurm", "Name:Test Wurm\nManaCost:1 G\nTypes:Creature Wurm\nPT:1/1\n"
             "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ WurmCounters | "
             "ReplacementResult$ Updated\n"
             "SVar:WurmCounters:DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | "
             "SubAbility$ WurmPump\n"
             "SVar:WurmPump:DB$ Animate | Defined$ Self | Keywords$ Haste | Duration$ Permanent\n"},
    // The same body gated on the kicker (Pouncing Wurm).
    {"kwurm", "Name:Test Kicked Wurm\nManaCost:1 G\nTypes:Creature Wurm\nPT:1/1\n"
              "R:Event$ Moved | ValidCard$ Card.Self+kicked | Destination$ Battlefield | ReplaceWith$ KWurmCounters | "
              "ReplacementResult$ Updated\n"
              "SVar:KWurmCounters:DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ P1P1 | CounterNum$ 3 | "
              "SubAbility$ KWurmPump\n"
              "SVar:KWurmPump:DB$ Animate | Defined$ Self | Keywords$ Haste | Duration$ Permanent\n"},
    // "Creatures entering from your hand enter tapped" (a global line with an Origin$).
    {"hold",
     "Name:Test Hold\nManaCost:no cost\nTypes:Enchantment\n"
     "R:Event$ Moved | ValidCard$ Card.Creature | Origin$ Hand | Destination$ Battlefield | ReplaceWith$ HoldTap | "
     "ActiveZones$ Battlefield | ReplacementResult$ Updated\n"
     "SVar:HoldTap:DB$ Tap | Defined$ ReplacedCard | ETB$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Gate Land", "main");
    deck.addCard("Test Gate Land", "main");
    deck.addCard("Test Camp", "main");
    deck.addCard("Test Camp", "main");
    deck.addCard("Test Wurm", "main");
    deck.addCard("Test Wurm", "main");
    deck.addCard("Test Soldier", "main");
    deck.addCard("Test Soldier", "main");
    deck.addCard("Test Soldier", "main");
    deck.addCard("Test Kicked Wurm", "main");
    deck.addCard("Test Kicked Wurm", "main");
    deck.addCard("Test Hold", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T5ReplEtbTappedCountersTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    Server_Card *fromZone(Server_Player *player, const char *from, const QString &name)
    {
        for (Server_Card *card : zone(player, from)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from the library to hand.
    Server_Card *toHand(Server_Player *player, const QString &name)
    {
        if (Server_Card *already = fromZone(player, ZoneNames::HAND, name)) {
            return already;
        }
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size(); ++i) {
            if (deck[i]->getName() != name) {
                continue;
            }
            CardToMove cardMove;
            cardMove.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove}, zone(player, ZoneNames::HAND), 0, 0),
                Response::RespOk);
            return fromZone(player, ZoneNames::HAND, name);
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_Card *card = toHand(player, name);
        return card ? move(player, card, ZoneNames::TABLE) : nullptr;
    }

    /// Answers the open prompt with @p options.
    Response::ResponseCode answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }
};

// A count-expression gate on the tap body is measured as the card enters.
TEST_F(T5ReplEtbTappedCountersTest, CountGateTapsWhenItHolds)
{
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    Server_Card *gate = put(players[0], "Test Gate Land");
    ASSERT_NE(gate, nullptr);
    EXPECT_TRUE(gate->getTapped());
}

TEST_F(T5ReplEtbTappedCountersTest, CountGateLeavesItUntappedWhenItDoesNot)
{
    Server_Card *gate = put(players[0], "Test Gate Land");
    ASSERT_NE(gate, nullptr);
    EXPECT_FALSE(gate->getTapped());
}

// A matching permanent already controlled is the free half of "reveal one or control one": no question.
TEST_F(T5ReplEtbTappedCountersTest, ControlledMatchKeepsItUntappedWithoutAPrompt)
{
    ASSERT_NE(put(players[0], "Test Soldier"), nullptr);
    Server_Card *camp = put(players[0], "Test Camp");
    ASSERT_NE(camp, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(camp->getTapped());
}

// With nothing controlled, the hand is asked: revealing keeps it untapped.
TEST_F(T5ReplEtbTappedCountersTest, RevealingFromHandKeepsItUntapped)
{
    ASSERT_NE(toHand(players[0], "Test Soldier"), nullptr);
    Server_Card *camp = put(players[0], "Test Camp");
    ASSERT_NE(camp, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(camp->getTapped()) << "nothing is decided while the question waits";
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_FALSE(camp->getTapped());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

// Declining the reveal enters tapped.
TEST_F(T5ReplEtbTappedCountersTest, DecliningTheRevealEntersTapped)
{
    ASSERT_NE(toHand(players[0], "Test Soldier"), nullptr);
    Server_Card *camp = put(players[0], "Test Camp");
    ASSERT_NE(camp, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    const unsigned decline = static_cast<unsigned>(pending->spec.options.size()) - 1;
    ASSERT_EQ(answer(players[0], {decline}), Response::RespOk);
    EXPECT_TRUE(camp->getTapped());
}

// Enter-with-counters applies the counters and the permanent Animate that follows it.
TEST_F(T5ReplEtbTappedCountersTest, EnterWithCountersKeepsTheAnimate)
{
    Server_Card *wurm = put(players[0], "Test Wurm");
    ASSERT_NE(wurm, nullptr);
    EXPECT_EQ(wurm->getCounter(wurm->counterIdForType(QStringLiteral("P1P1"))), 2);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), wurm->getId()).contains(QStringLiteral("Haste")));
}

// A `Card.Self+kicked` body applies when it was kicked ...
TEST_F(T5ReplEtbTappedCountersTest, KickedBodyAppliesWhenKicked)
{
    Server_Card *hand = toHand(players[0], "Test Kicked Wurm");
    ASSERT_NE(hand, nullptr);
    hand->setKickerPaid(1, false);
    Server_Card *wurm = move(players[0], hand, ZoneNames::TABLE);
    ASSERT_NE(wurm, nullptr);
    EXPECT_EQ(wurm->getCounter(wurm->counterIdForType(QStringLiteral("P1P1"))), 3);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), wurm->getId()).contains(QStringLiteral("Haste")));
}

// ... and not when it was cast unkicked: no counters, no haste.
TEST_F(T5ReplEtbTappedCountersTest, KickedBodyDoesNotApplyWhenNotKicked)
{
    Server_Card *hand = toHand(players[0], "Test Kicked Wurm");
    ASSERT_NE(hand, nullptr);
    hand->setKickerPaid(0, false);
    Server_Card *wurm = move(players[0], hand, ZoneNames::TABLE);
    ASSERT_NE(wurm, nullptr);
    EXPECT_EQ(wurm->getCounter(wurm->counterIdForType(QStringLiteral("P1P1"))), 0);
    EXPECT_FALSE(game->eotKeywordsOf(players[0]->getPlayerId(), wurm->getId()).contains(QStringLiteral("Haste")));
}

// A global line with an `Origin$` applies when the entering card came from that zone (the server reads the move's
// origin from the turn history once the card has landed).
TEST_F(T5ReplEtbTappedCountersTest, OriginLineAppliesToTheMatchingOrigin)
{
    ASSERT_NE(put(players[0], "Test Hold"), nullptr);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(bear->getEtbReplacementApplied());
    EXPECT_TRUE(bear->getTapped());
}
} // namespace
