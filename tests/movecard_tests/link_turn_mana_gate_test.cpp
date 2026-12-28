/** @file link_turn_mana_gate_test.cpp
 *  @brief Chain-link gates `ConditionPlayerTurn$ True/False` and `ConditionManaSpent$ <colours>` (rules::LinkGate,
 *         linkgate::check): enforced at resolve, refused when the mana spent is unknown.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"turn_true", "Name:Test Turn Draw\nManaCost:1 U\nTypes:Sorcery\n"
                  "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionPlayerTurn$ True\n"},
    {"turn_false", "Name:Test Off Turn Draw\nManaCost:1 U\nTypes:Instant\n"
                   "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBDraw\n"
                   "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionPlayerTurn$ False\n"},
    {"turn_scry", "Name:Test Turn Scry\nManaCost:1 U\nTypes:Instant\n"
                  "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | SubAbility$ DBScry\n"
                  "SVar:DBScry:DB$ Scry | ScryNum$ 2 | ConditionPlayerTurn$ True\n"},
    {"turn_odd", "Name:Test Odd Turn\nManaCost:1 U\nTypes:Sorcery\n"
                 "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBDraw\n"
                 "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionPlayerTurn$ Opponent\n"},
    {"turn_phases", "Name:Test Turn Phases\nManaCost:1 U\nTypes:Sorcery\n"
                    "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBDraw\n"
                    "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionPlayerTurn$ True | ConditionPhases$ Main1\n"},
    {"turn_bad_phase", "Name:Test Turn Bad Phase\nManaCost:1 U\nTypes:Sorcery\n"
                       "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBDraw\n"
                       "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionPlayerTurn$ True | ConditionPhases$ Bogus\n"},
    {"turn_untap", "Name:Test Turn Untap\nManaCost:1 U\nTypes:Sorcery\n"
                   "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBUntap\n"
                   "SVar:DBUntap:DB$ Untap | Defined$ Self | ConditionPlayerTurn$ True\n"},
    {"mana_u", "Name:Test Blue Spent\nManaCost:1 U\nTypes:Sorcery\n"
               "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionManaSpent$ U\n"},
    {"mana_ub", "Name:Test Both Spent\nManaCost:U B\nTypes:Sorcery\n"
                "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionManaSpent$ U B\n"},
    {"mana_uu", "Name:Test Twice Spent\nManaCost:U U\nTypes:Sorcery\n"
                "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionManaSpent$ U U\n"},
    {"mana_bad", "Name:Test Bad Mana\nManaCost:1 U\nTypes:Sorcery\n"
                 "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBDraw\n"
                 "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionManaSpent$ Q\n"},
    {"mana_and_turn", "Name:Test Both Gates\nManaCost:1 U\nTypes:Sorcery\n"
                      "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBDraw\n"
                      "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionManaSpent$ U | ConditionPlayerTurn$ True\n"},
    {"weird", "Name:Test Etb Weird\nManaCost:2 R\nTypes:Creature Construct\nPT:2/3\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
              "Execute$ TrigDraw | TriggerDescription$ When this enters, draw a card if R was spent to cast it.\n"
              "SVar:TrigDraw:DB$ Draw | NumCards$ 1 | ConditionManaSpent$ R\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Turn Draw", "Test Off Turn Draw", "Test Blue Spent", "Test Both Spent",
                             "Test Twice Spent", "Test Both Gates", "Test Etb Weird"}) {
        for (int copy = 0; copy < 4; ++copy) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class LinkTurnManaGateTest : public ::testing::Test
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

    Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                game->offerTriggers(ges);
                game->recomputeStatics(ges);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void moveToGrave(Server_Player *player, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, player->getZones().value(ZoneNames::TABLE), {&move},
                                   player->getZones().value(ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
        game->offerTriggers(ges);
        game->recomputeStatics(ges);
    }

    static int count(Server_Player *player, const char *zone)
    {
        return static_cast<int>(player->getZones().value(zone)->getCards().size());
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode resolveWith(Server_Player *player, Server_Card *card, GameEventStorage &ges)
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

/// Casts @p name from the stack with @p spent recorded (empty: unknown), on the given active player's turn, and
/// returns how many cards the gated Draw added to the hand (-1 when the resolve was refused).
struct Outcome
{
    int drawn = 0;
    QString refusal;
};

#define RESOLVE_SPELL(NAME, ACTIVE, SPENT, OUT)                                                                        \
    do {                                                                                                               \
        game->setActivePlayer(ACTIVE);                                                                                 \
        Server_Card *spell = put(players[0], NAME, ZoneNames::STACK);                                                  \
        ASSERT_NE(spell, nullptr);                                                                                     \
        spell->setManaSpent(SPENT);                                                                                    \
        const int handBefore = count(players[0], ZoneNames::HAND);                                                     \
        GameEventStorage ges;                                                                                          \
        resolveWith(players[0], spell, ges);                                                                           \
        OUT.drawn = count(players[0], ZoneNames::HAND) - handBefore;                                                   \
        OUT.refusal = refusalOf(ges);                                                                                  \
    } while (false)

TEST_F(LinkTurnManaGateTest, TheGatedShapesAreSupportedAndUnreadableOnesStayRefused)
{
    for (const char *name :
         {"Test Turn Draw", "Test Off Turn Draw", "Test Turn Scry", "Test Blue Spent", "Test Both Spent",
          "Test Twice Spent", "Test Both Gates", "Test Etb Weird", "Test Turn Untap"}) {
        EXPECT_TRUE(reasonsOf(server.library, name).isEmpty())
            << name << ": " << reasonsOf(server.library, name).join(' ').toStdString();
    }
    EXPECT_TRUE(reasonsOf(server.library, "Test Odd Turn").contains("param:Draw.ConditionPlayerTurn"));
    EXPECT_TRUE(reasonsOf(server.library, "Test Bad Mana").contains("param:Draw.ConditionManaSpent"));
    // H8: an Untap of Self no longer reads the keys itself (only the untap of the remembered cards does), so the
    // generic gate takes its turn condition. A second condition the gate reads stands beside the turn: automated by
    // #1921 (ConditionPhases is measured by linkgate::check). One it can't read stays manual.
    EXPECT_TRUE(reasonsOf(server.library, "Test Turn Phases").isEmpty())
        << reasonsOf(server.library, "Test Turn Phases").join(' ').toStdString();
    EXPECT_TRUE(reasonsOf(server.library, "Test Turn Bad Phase").contains("param:Draw.ConditionPhases"))
        << reasonsOf(server.library, "Test Turn Bad Phase").join(' ').toStdString();
}

TEST_F(LinkTurnManaGateTest, YourTurnOnlyDrawsOnYourTurn)
{
    startGame();
    Outcome mine;
    RESOLVE_SPELL("Test Turn Draw", 0, QList<int>(), mine);
    EXPECT_EQ(mine.drawn, 1) << mine.refusal.toStdString();
    Outcome theirs;
    RESOLVE_SPELL("Test Turn Draw", 1, QList<int>(), theirs);
    EXPECT_EQ(theirs.drawn, 0) << theirs.refusal.toStdString();
    EXPECT_TRUE(theirs.refusal.isEmpty());
    EXPECT_EQ(life(players[0]), 42); // the first link ran both times
}

TEST_F(LinkTurnManaGateTest, TheFalseFormDrawsOnlyOnAnotherPlayersTurn)
{
    startGame();
    Outcome mine;
    RESOLVE_SPELL("Test Off Turn Draw", 0, QList<int>(), mine);
    EXPECT_EQ(mine.drawn, 0) << mine.refusal.toStdString();
    EXPECT_TRUE(mine.refusal.isEmpty());
    Outcome theirs;
    RESOLVE_SPELL("Test Off Turn Draw", 1, QList<int>(), theirs);
    EXPECT_EQ(theirs.drawn, 1) << theirs.refusal.toStdString();
}

TEST_F(LinkTurnManaGateTest, OneColourSpentGatesOnThatColour)
{
    startGame();
    Outcome blue;
    RESOLVE_SPELL("Test Blue Spent", 0, (QList<int>{0, 1, 0, 0, 0, 1}), blue);
    EXPECT_EQ(blue.drawn, 1) << blue.refusal.toStdString();
    Outcome red;
    RESOLVE_SPELL("Test Blue Spent", 0, (QList<int>{0, 0, 0, 2, 0, 0}), red);
    EXPECT_EQ(red.drawn, 0);
    EXPECT_TRUE(red.refusal.isEmpty());
}

TEST_F(LinkTurnManaGateTest, TwoColoursNeedBothAndTwoOfOneNeedTwo)
{
    startGame();
    Outcome both;
    RESOLVE_SPELL("Test Both Spent", 0, (QList<int>{0, 1, 1, 0, 0, 0}), both);
    EXPECT_EQ(both.drawn, 1) << both.refusal.toStdString();
    Outcome onlyOne;
    RESOLVE_SPELL("Test Both Spent", 0, (QList<int>{0, 2, 0, 0, 0, 0}), onlyOne);
    EXPECT_EQ(onlyOne.drawn, 0);
    Outcome neither;
    RESOLVE_SPELL("Test Both Spent", 0, (QList<int>{2, 0, 0, 0, 0, 0}), neither);
    EXPECT_EQ(neither.drawn, 0);
    EXPECT_TRUE(neither.refusal.isEmpty());
    Outcome twice;
    RESOLVE_SPELL("Test Twice Spent", 0, (QList<int>{0, 2, 0, 0, 0, 0}), twice);
    EXPECT_EQ(twice.drawn, 1) << twice.refusal.toStdString();
    Outcome once;
    RESOLVE_SPELL("Test Twice Spent", 0, (QList<int>{0, 1, 0, 0, 0, 1}), once);
    EXPECT_EQ(once.drawn, 0);
}

TEST_F(LinkTurnManaGateTest, AManualCastIsRefusedWithAReasonAndChangesNothing)
{
    startGame();
    Outcome manual;
    RESOLVE_SPELL("Test Blue Spent", 0, QList<int>(), manual);
    EXPECT_EQ(manual.drawn, 0);
    EXPECT_TRUE(manual.refusal.contains("by hand")) << manual.refusal.toStdString();
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(LinkTurnManaGateTest, BothGatesOnOneLinkMustHold)
{
    startGame();
    Outcome ok;
    RESOLVE_SPELL("Test Both Gates", 0, (QList<int>{0, 1, 0, 0, 0, 0}), ok);
    EXPECT_EQ(ok.drawn, 1) << ok.refusal.toStdString();
    Outcome wrongTurn;
    RESOLVE_SPELL("Test Both Gates", 1, (QList<int>{0, 1, 0, 0, 0, 0}), wrongTurn);
    EXPECT_EQ(wrongTurn.drawn, 0);
    Outcome wrongMana;
    RESOLVE_SPELL("Test Both Gates", 0, (QList<int>{0, 0, 0, 1, 0, 0}), wrongMana);
    EXPECT_EQ(wrongMana.drawn, 0);
}

TEST_F(LinkTurnManaGateTest, AnEntersTriggerReadsItsOwnPermanentsMana)
{
    startGame();
    Server_Card *weird = put(players[0], "Test Etb Weird", ZoneNames::TABLE);
    ASSERT_NE(weird, nullptr);
    weird->setManaSpent(QList<int>{0, 0, 0, 1, 0, 0});
    ASSERT_EQ(count(players[0], ZoneNames::STACK), 1);
    const int handBefore = count(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    resolveWith(players[0], players[0]->getZones().value(ZoneNames::STACK)->getCards().last(), ges);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore + 1) << refusalOf(ges).toStdString();
}

TEST_F(LinkTurnManaGateTest, AnEntersTriggerWithoutRedManaDrawsNothing)
{
    startGame();
    Server_Card *weird = put(players[0], "Test Etb Weird", ZoneNames::TABLE);
    ASSERT_NE(weird, nullptr);
    weird->setManaSpent(QList<int>{0, 0, 0, 0, 2, 0});
    const int handBefore = count(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    resolveWith(players[0], players[0]->getZones().value(ZoneNames::STACK)->getCards().last(), ges);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore);
    EXPECT_TRUE(refusalOf(ges).isEmpty());
}

} // namespace
