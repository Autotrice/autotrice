/** @file t8_818c_repeat_late_pass_unless_optional_test.cpp
 *  @brief t8-818c: Optional / UnlessCost links inside a late Repeat pass. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <deque>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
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

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
{
public:
    std::deque<int> queue; ///< the next results, front first; the low end once it runs out
    unsigned int rand(int min, int) override
    {
        if (queue.empty()) {
            return static_cast<unsigned int>(min);
        }
        const int next = queue.front();
        queue.pop_front();
        return static_cast<unsigned int>(next);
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
    // Two passes: each gains 1 and loses 3 unless a card is exiled from the graveyard (it is empty, so the payer can't
    // pay), and the WhenNotPaid sub is the one that counts the loop down.
    {"unlesser", "Name:Test Unlesser\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBPass | "
                 "RepeatCheckSVar$ Left | RepeatSVarCompare$ GE1\nSVar:Left:Number$2\n"
                 "SVar:DBPass:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ DBLose\n"
                 "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 3 | UnlessCost$ ExileFromGrave<1/Card> | "
                 "UnlessPayer$ You | UnlessResolveSubs$ WhenNotPaid | SubAbility$ DBDec\n"
                 "SVar:DBDec:DB$ StoreSVar | SVar$ Left | Type$ CountSVar | Expression$ Left/Minus.1\n"},
    // Two passes, each asks "gain 1?" (Optional$ True); the count-down is the first link so a declined answer can't
    // skip it.
    {"optionist", "Name:Test Optionist\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBDec | "
                  "RepeatCheckSVar$ Left | RepeatSVarCompare$ GE1\nSVar:Left:Number$2\n"
                  "SVar:DBDec:DB$ StoreSVar | SVar$ Left | Type$ CountSVar | Expression$ Left/Minus.1 | "
                  "SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | Optional$ True\n"},
    // A pass of a single optional link: declining it must not drop the loop.
    {"decliner", "Name:Test Decliner\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBGain | "
                 "MaxRepeat$ 3 | RepeatCheckSVar$ One | RepeatSVarCompare$ GE1\nSVar:One:Number$1\n"
                 "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | Optional$ True\n"},
    // Two passes, each loses 3 unless 3 cards are exiled from the graveyard.
    {"frug", "Name:Test Frug\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBDec | "
             "RepeatCheckSVar$ Left | RepeatSVarCompare$ GE1\nSVar:Left:Number$2\n"
             "SVar:DBDec:DB$ StoreSVar | SVar$ Left | Type$ CountSVar | Expression$ Left/Minus.1 | "
             "SubAbility$ DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 3 | "
             "UnlessCost$ ExileFromGrave<3/Card> | UnlessPayer$ You\n"},
    // Two passes, each loses 3 unless {3} is paid (Crooked Scales' payment, on pass 2 too).
    {"payer", "Name:Test Payer\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBDec | "
              "RepeatCheckSVar$ Left | RepeatSVarCompare$ GE1\nSVar:Left:Number$2\n"
              "SVar:DBDec:DB$ StoreSVar | SVar$ Left | Type$ CountSVar | Expression$ Left/Minus.1 | "
              "SubAbility$ DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 3 | UnlessCost$ 3 | "
              "UnlessPayer$ You\n"},
    // Crooked Scales' shape: heads ends the loop with a gain; tails destroys the imprinted card unless {3} is paid, and
    // not paying ends it.
    {"flipper", "Name:Test Flipper\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBFlip | "
                "RepeatCheckSVar$ Left | RepeatSVarCompare$ GE1\nSVar:Left:Number$1\n"
                "SVar:DBFlip:DB$ FlipCoin | WinSubAbility$ DBWin | LoseSubAbility$ DBLose\n"
                "SVar:DBWin:DB$ GainLife | Defined$ You | LifeAmount$ 7 | SubAbility$ DBEnd\n"
                "SVar:DBLose:DB$ Destroy | Defined$ Imprinted | UnlessCost$ 3 | UnlessPayer$ You | "
                "UnlessResolveSubs$ WhenNotPaid | SubAbility$ DBEnd\n"
                "SVar:DBEnd:DB$ StoreSVar | SVar$ Left | Type$ Number | Expression$ 0\n"},
    // Heads/Tails branches (NoCall$): heads loses 3 unless {3} is paid and repeats; tails gains and ends.
    {"headsflip", "Name:Test Headsflip\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBFlip | "
                  "RepeatCheckSVar$ Left | RepeatSVarCompare$ GE1\nSVar:Left:Number$1\n"
                  "SVar:DBFlip:DB$ FlipCoin | NoCall$ True | HeadsSubAbility$ DBHeads | TailsSubAbility$ DBTails\n"
                  "SVar:DBTails:DB$ GainLife | Defined$ You | LifeAmount$ 7 | SubAbility$ DBEnd\n"
                  "SVar:DBHeads:DB$ LoseLife | Defined$ You | LifeAmount$ 3 | UnlessCost$ 3 | UnlessPayer$ You | "
                  "UnlessResolveSubs$ WhenNotPaid | SubAbility$ DBEnd2\n"
                  "SVar:DBEnd2:DB$ StoreSVar | SVar$ Left | Type$ Number | Expression$ 0\n"
                  "SVar:DBEnd:DB$ StoreSVar | SVar$ Left | Type$ Number | Expression$ 0\n"},
    // The same through a die's result branches: 1-3 asks, 4-6 gains and ends.
    {"dieroller", "Name:Test Dieroller\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBRoll | "
                  "RepeatCheckSVar$ Left | RepeatSVarCompare$ GE1\nSVar:Left:Number$1\n"
                  "SVar:DBRoll:DB$ RollDice | Sides$ 6 | ResultSubAbilities$ 1-3:DBLow,4-6:DBHigh\n"
                  "SVar:DBHigh:DB$ GainLife | Defined$ You | LifeAmount$ 7 | SubAbility$ DBEnd\n"
                  "SVar:DBLow:DB$ LoseLife | Defined$ You | LifeAmount$ 3 | UnlessCost$ 3 | UnlessPayer$ You | "
                  "UnlessResolveSubs$ WhenNotPaid | SubAbility$ DBEnd2\n"
                  "SVar:DBEnd2:DB$ StoreSVar | SVar$ Left | Type$ Number | Expression$ 0\n"
                  "SVar:DBEnd:DB$ StoreSVar | SVar$ Left | Type$ Number | Expression$ 0\n"},
    // Lim-Dul's Vault's shape (#4002): look at two, then as often as you like pay 1 life, put them on the bottom and
    // look at the next two.
    {"vault", "Name:Test Vault\nManaCost:B\nTypes:Instant\n"
              "A:SP$ PeekAndReveal | PeekAmount$ 2 | NoReveal$ True | RememberPeeked$ True | SubAbility$ DBRepeat\n"
              "SVar:DBRepeat:DB$ Repeat | RepeatSubAbility$ DBAsk | RepeatCheckSVar$ LifePaid | "
              "RepeatSVarCompare$ EQ0\n"
              "SVar:DBAsk:DB$ StoreSVar | SVar$ LifePaid | Type$ Number | Expression$ 1 | UnlessPayer$ You | "
              "UnlessCost$ PayLife<1> | UnlessResolveSubs$ WhenPaid | SubAbility$ DBForget\n"
              "SVar:DBForget:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBBottom\n"
              "SVar:DBBottom:DB$ Dig | DigNum$ 2 | ChangeNum$ All | DestinationZone$ Library | LibraryPosition$ -1 | "
              "NoLooking$ True | SubAbility$ DBLook\n"
              "SVar:DBLook:DB$ PeekAndReveal | PeekAmount$ 2 | NoReveal$ True | RememberPeeked$ True\n"
              "SVar:LifePaid:Number$0\n"},
    // RepeatDefined$ with a stray RepeatSVarCompare$ EQ0: Forge reads only RepeatCompare$ (default GE1) there, so a
    // pass that remembers no land stops the loop.
    {"scales0",
     "Name:Test Scales0\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | MaxRepeat$ 2 | RepeatSubAbility$ DBClean | "
     "RepeatDefined$ Remembered | RepeatPresent$ Land | RepeatSVarCompare$ EQ0\n"
     "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBDig\n"
     "SVar:DBDig:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Graveyard | "
     "RememberChanged$ True | Reveal$ True | SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Unlesser", "Test Optionist", "Test Decliner", "Test Frug", "Test Scales0",
                             "Test Payer", "Test Flipper", "Test Headsflip", "Test Dieroller", "Test Vault"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T818cFixture : public ::testing::Test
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

TEST_F(T818cFixture, UnpayableUnlessInALatePassRunsAndItsWhenNotPaidSubCountsTheLoopDown)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Unlesser", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    // Two passes (Left 2 -> 1 -> 0), each +1 and -3 (nothing to exile, so nothing asked).
    EXPECT_EQ(p->getLifeTotal(), 40 + 2 * (1 - 3));
}

/// Answers the pending prompt with @p option (0 is yes / pay).
#define ANSWER(player, option)                                                                                         \
    do {                                                                                                               \
        const PendingResolve *pending = game->getPendingResolve();                                                     \
        ASSERT_NE(pending, nullptr);                                                                                   \
        Command_PromptResponse response;                                                                               \
        response.set_prompt_id(pending->promptId);                                                                     \
        if (pending->spec.kind == PromptSpec::PickCards) {                                                             \
            for (int each = 0; each < pending->spec.min; ++each) {                                                     \
                response.add_option(each);                                                                             \
            }                                                                                                          \
        } else {                                                                                                       \
            response.add_option(option);                                                                               \
        }                                                                                                              \
        GameEventStorage answerEvents;                                                                                 \
        ResponseContainer answerRc(0);                                                                                 \
        ASSERT_EQ((player)->cmdPromptResponse(response, answerRc, answerEvents), Response::RespOk);                    \
        answerEvents.sendToGame(game);                                                                                 \
    } while (false)

TEST_F(T818cFixture, AcceptedOptionalInAFirstPassStillAsksInTheSecond)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Optionist", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ANSWER(p, 0); // pass 1: yes
    ANSWER(p, 1); // pass 2 is asked too: no
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p->getLifeTotal(), 41);
}

TEST_F(T818cFixture, DeclinedSingleLinkPassKeepsTheLoop)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Decliner", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ANSWER(p, 1); // pass 1: no
    ANSWER(p, 0); // pass 2: yes
    ANSWER(p, 0); // pass 3: yes, life reaches 42
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p->getLifeTotal(), 42);
}

TEST_F(T818cFixture, LatePassUnlessDoesNotOfferCardsAnEarlierPassExiled)
{
    startGame();
    Server_Player *p = players[0];
    for (int i = 0; i < 4; ++i) {
        ASSERT_NE(put(p, "Test Bear", ZoneNames::GRAVE), nullptr);
    }
    Server_Card *spell = put(p, "Test Frug", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ANSWER(p, 0); // pass 1: pay
    for (int guard = 0; game->getPendingResolve() && guard < 6; ++guard) {
        ANSWER(p, 0); // any pick of the three cards; pass 2 has only one card left and asks nothing
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 3);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 2); // one bear and the spell
    EXPECT_EQ(p->getLifeTotal(), 37);                           // only pass 2's loss
}

TEST_F(T818cFixture, RepeatDefinedReadsRepeatCompareNotRepeatSVarCompare)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Scales0", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 41); // one pass: no land was milled
}

TEST_F(T818cFixture, LatePassUnlessUndoesAsOneUnit)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Unlesser", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 40);
}

TEST_F(T818cFixture, PaidManaUnlessInALatePassIsPlannedAndUndoesWithThePass)
{
    startGame();
    Server_Player *p = players[0];
    const int manaId = ManaTapper::counterIdFor(p, QLatin1Char('G'));
    ASSERT_GE(manaId, 0);
    ASSERT_TRUE(p->getCounters().value(manaId)->setCount(3)); // enough for one {3}, not two
    Server_Card *spell = put(p, "Test Payer", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ANSWER(p, 0); // pass 1: pay {3}
    for (int guard = 0; game->getPendingResolve() && guard < 6; ++guard) {
        ANSWER(p, 1); // pass 2 (nothing left to pay with, or declined): lose 3
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(int(p->getCounters().value(manaId)->getCount()), 0);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(int(p->getCounters().value(manaId)->getCount()), 3); // the payment comes back
}

TEST_F(T818cFixture, LosingTheFlipAndPayingInsideACoinBranchRepeatsThePass)
{
    startGame();
    Server_Player *p = players[0];
    const int manaId = ManaTapper::counterIdFor(p, QLatin1Char('G'));
    ASSERT_GE(manaId, 0);
    ASSERT_TRUE(p->getCounters().value(manaId)->setCount(3));
    testRng.queue = {2, 1}; // tails, then heads
    Server_Card *spell = put(p, "Test Flipper", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ANSWER(p, 0); // tails: pay {3}
    for (int guard = 0; game->getPendingResolve() && guard < 6; ++guard) {
        ANSWER(p, 0);
    }
    EXPECT_TRUE(testRng.queue.empty()) << "the second coin was flipped";
    EXPECT_EQ(p->getLifeTotal(), 47);
    EXPECT_EQ(int(p->getCounters().value(manaId)->getCount()), 0);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(int(p->getCounters().value(manaId)->getCount()), 3);
}

TEST_F(T818cFixture, PayingInsideAHeadsBranchRepeatsThePassAndUndoes)
{
    startGame();
    Server_Player *p = players[0];
    const int manaId = ManaTapper::counterIdFor(p, QLatin1Char('G'));
    ASSERT_GE(manaId, 0);
    ASSERT_TRUE(p->getCounters().value(manaId)->setCount(3));
    testRng.queue = {1, 2};
    Server_Card *spell = put(p, "Test Headsflip", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ANSWER(p, 0); // pay {3}
    for (int guard = 0; game->getPendingResolve() && guard < 6; ++guard) {
        ANSWER(p, 0);
    }
    EXPECT_TRUE(testRng.queue.empty()) << "the second pass did not happen";
    EXPECT_EQ(p->getLifeTotal(), 47);
    EXPECT_EQ(int(p->getCounters().value(manaId)->getCount()), 0);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(int(p->getCounters().value(manaId)->getCount()), 3);
}

TEST_F(T818cFixture, PayingInsideADieResultBranchRepeatsThePassAndUndoes)
{
    startGame();
    Server_Player *p = players[0];
    const int manaId = ManaTapper::counterIdFor(p, QLatin1Char('G'));
    ASSERT_GE(manaId, 0);
    ASSERT_TRUE(p->getCounters().value(manaId)->setCount(3));
    testRng.queue = {1, 5};
    Server_Card *spell = put(p, "Test Dieroller", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ANSWER(p, 0); // pay {3}
    for (int guard = 0; game->getPendingResolve() && guard < 6; ++guard) {
        ANSWER(p, 0);
    }
    EXPECT_TRUE(testRng.queue.empty()) << "the second pass did not happen";
    EXPECT_EQ(p->getLifeTotal(), 47);
    EXPECT_EQ(int(p->getCounters().value(manaId)->getCount()), 0);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(int(p->getCounters().value(manaId)->getCount()), 3);
}

/// The options of the prompt in @p ges as its responder gets it, or as everyone else does with @p toOthers; -1 without
/// one.
int optionsShown(const GameEventStorage &ges, bool toOthers)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
            return event.GetExtension(Event_PromptRequest::ext).prompt().options_size();
        }
    }
    return -1;
}

// #4002: the payment was asked before the first look, and every later look showed the same cards. Now the first look
// runs and the loop is left to the players: nothing is asked, paid or moved by it.
TEST_F(T818cFixture, ALookBetweenPaymentsIsLeftToThePlayerAfterTheFirstLook)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Vault", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<Server_Card *> library = zone(p, ZoneNames::DECK)->getCards();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const PendingResolve *look = game->getPendingResolve();
    ASSERT_NE(look, nullptr);
    EXPECT_EQ(look->spec.kind, PromptSpec::PickCards); // the look itself, not "pay 1 life?"
    EXPECT_EQ(look->spec.max, 0);
    EXPECT_EQ(optionsShown(ges, false), 2);
    EXPECT_LE(optionsShown(ges, true), 0); // nobody else sees a card

    Command_PromptResponse seen;
    seen.set_prompt_id(look->promptId);
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(p->cmdPromptResponse(seen, rc, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    int partial = 0;
    for (const auto *item : done.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        partial +=
            event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::CARD_PARTIALLY_RESOLVED;
    }
    EXPECT_EQ(partial, 1); // "finish by hand"
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards(), library);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 0);

    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards(), library);
}

QStringList reasonsOf(const char *text)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList all;
    for (const auto &ability : s.abilities) {
        all << ability.reasons;
    }
    return all;
}

TEST(T818cLatePassSupport, UnlessOrOptionalLinkInACoinPassRaisesNoSplicedPassReason)
{
    const QStringList r =
        reasonsOf("Name:Test Scales\nManaCost:1\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBFlip | "
                  "RepeatCheckSVar$ Left | RepeatSVarCompare$ GE1\nSVar:Left:Number$1\n"
                  "SVar:DBFlip:DB$ FlipCoin | WinSubAbility$ DBWin | LoseSubAbility$ DBLose\n"
                  "SVar:DBWin:DB$ StoreSVar | SVar$ Left | Type$ Number | Expression$ 0\n"
                  "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1 | UnlessCost$ 3 | UnlessPayer$ You | "
                  "UnlessResolveSubs$ WhenNotPaid\n");
    EXPECT_FALSE(r.contains(QStringLiteral("repeat:until.spliced-pass"))) << r.join(',').toStdString();
}

/// The reason that keeps the loop of Lim-Dul's Vault by hand; the loops without a look are not refused for it.
TEST(T818cLatePassSupport, ALookInAPassThatAsksIsRefused)
{
    const QString look = QStringLiteral("repeat:late-pass:PeekAndReveal");
    for (const auto &[path, text] : kScripts) {
        const QStringList r = reasonsOf(text);
        EXPECT_EQ(r.contains(look), QLatin1String(path) == QLatin1String("vault"))
            << path << ": " << r.join(',').toStdString();
    }
}

TEST(T818cLatePassSupport, TargetCardsRaiseNothingAboutTheLatePass)
{
    const QStringList frugivore = reasonsOf(
        "Name:Test Frug\nManaCost:1\nTypes:Creature Bear\nPT:2/4\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigToken\n"
        "SVar:TrigToken:DB$ Token | TokenOwner$ You | TokenScript$ c_a_food_sac | SubAbility$ DBStoreSVar\n"
        "SVar:DBStoreSVar:DB$ StoreSVar | SVar$ CheckNotPaid | Type$ Number | Expression$ 1 | SubAbility$ DBRepeat\n"
        "SVar:DBRepeat:DB$ Repeat | RepeatSubAbility$ DBToken | RepeatCheckSVar$ CheckNotPaid | RepeatSVarCompare$ "
        "GT0\n"
        "SVar:DBToken:DB$ Token | TokenOwner$ You | UnlessCost$ ExileFromGrave<3/Card> | UnlessPayer$ You | "
        "UnlessSwitched$ True | UnlessResolveSubs$ WhenNotPaid | SubAbility$ DBStoreSVarT | TokenScript$ c_a_food_sac\n"
        "SVar:DBStoreSVarT:DB$ StoreSVar | SVar$ CheckNotPaid | Type$ Number | Expression$ 0\n"
        "SVar:CheckNotPaid:Number$1\n");
    for (const QString &reason : frugivore) {
        EXPECT_FALSE(reason.startsWith(QStringLiteral("repeat:"))) << reason.toStdString() << " [frugivore]";
    }
    const QStringList surge = reasonsOf(
        "Name:Test Surge\nManaCost:1\nTypes:Sorcery\n"
        "A:SP$ Repeat | RepeatSubAbility$ DBDig | RepeatDefined$ Remembered | RepeatPresent$ Permanent | "
        "RepeatCompare$ EQ1\n"
        "SVar:DBDig:DB$ Dig | DigNum$ 1 | ChangeNum$ All | ChangeValid$ Card | DestinationZone$ Exile | "
        "ForgetOtherRemembered$ True | RememberChanged$ True | SubAbility$ DBChangeZone\n"
        "SVar:DBChangeZone:DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | Defined$ Remembered | "
        "ConditionDefined$ Remembered | ConditionPresent$ Permanent | ConditionCompare$ EQ1 | Optional$ True | "
        "RememberChanged$ True | ForgetOtherRemembered$ True\n");
    EXPECT_TRUE(surge.isEmpty()) << surge.join(',').toStdString() << " [surge]";
}

} // namespace
