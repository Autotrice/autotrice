
#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"tapcount", "Name:Test Tap Count\nManaCost:2 U\nTypes:Sorcery\n"
                 "A:SP$ TapAll | ValidCards$ Creature | RememberTapped$ True | SubAbility$ DBGain\n"
                 "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ X | SubAbility$ DBCleanup\n"
                 "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                 "SVar:X:Remembered$Amount\n"},
    {"untapcount", "Name:Test Untap Count\nManaCost:2 U\nTypes:Sorcery\n"
                   "A:SP$ UntapAll | ValidCards$ Creature | RememberUntapped$ True | SubAbility$ DBGain\n"
                   "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ X | SubAbility$ DBCleanup\n"
                   "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                   "SVar:X:Remembered$Amount\n"},
    {"peekhand", "Name:Test Peek Hand\nManaCost:U\nTypes:Sorcery\n"
                 "A:SP$ PeekAndReveal | PeekAmount$ X | NoReveal$ True\n"
                 "SVar:X:Count$ValidHand Card.YouOwn\n"},
    {"peekbears", "Name:Test Peek Bears\nManaCost:U\nTypes:Sorcery\n"
                  "A:SP$ PeekAndReveal | PeekAmount$ X | NoReveal$ True\n"
                  "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"phaseall", "Name:Test Phase All\nManaCost:U\nTypes:Instant\n"
                 "A:SP$ Phases | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ X\n"
                 "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};


std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Tap Count", "Test Untap Count", "Test Peek Hand", "Test Peek Bears", "Test Peek Bears", "Test Phase All",
                       "Test Phase All", "Test Phase All"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 60; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TargetsPeekRestTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .automateCardEffects = true};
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

    static int tappedCount(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getTapped() ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static QList<int> library(Server_Player *player)
    {
        QList<int> result;
        for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static Response::ResponseCode resolveWith(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static bool refused(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return true;
            }
        }
        return false;
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};


TEST_F(TargetsPeekRestTest, SupportChecks)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ TapAll | ValidCards$ Creature | RememberTapped$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ UntapAll | ValidCards$ Creature | RememberUntapped$ True")),
              QStringList{});
    // The wrong key for the API, or a value other than True, stays manual.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ TapAll | ValidCards$ Creature | RememberUntapped$ True"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ UntapAll | ValidCards$ Creature | RememberTapped$ True"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ TapAll | ValidCards$ Creature | RememberTapped$ Maybe"))
                     .isEmpty());

    const QMap<QString, QString> svars = {{"MaxTgts", "Count$Valid Permanent.nonLand+YouCtrl"},
                                          {"Odd", "Count$NoSuchCount"},
                                          {"X", "Count$ValidHand Card.YouOwn"},
                                          {"Bad", "Count$NoSuchCount"}};
    const ScriptAbility phases = ScriptAbility::parse(
        "SP$ Phases | ValidTgts$ Permanent.nonLand+YouCtrl | TargetMin$ 0 | TargetMax$ MaxTgts");
    EXPECT_EQ(checkAbilityLink(phases, false, &svars), QStringList{});
    EXPECT_FALSE(checkAbilityLink(phases).isEmpty()); // without the SVars the count can't be read
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Phases | ValidTgts$ Creature | TargetMin$ 0 | "
                                                       "TargetMax$ Odd"),
                                  false, &svars)
                     .isEmpty());

    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | PeekAmount$ X | NoReveal$ True"), false,
                               &svars),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | PeekAmount$ X"), false, nullptr)
                    .contains(QStringLiteral("expr:PeekAndReveal.PeekAmount")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | PeekAmount$ Bad"), false, &svars)
                    .contains(QStringLiteral("expr:PeekAndReveal.PeekAmount")));
}

TEST_F(TargetsPeekRestTest, TapAllRemembersOnlyWhatItTappedAndUndoes)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE)->setTapped(true); // already tapped: not remembered
    Server_Card *phased = put(players[2], "Test Bear", ZoneNames::TABLE);
    phased->setPhasedOut(true); // does not exist (CR 702.26): not tapped, not remembered
    put(players[2], "Test Bear", ZoneNames::TABLE);
    const int before = life(players[0]);
    Server_Card *spell = put(players[0], "Test Tap Count", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(tappedCount(players[0]) + tappedCount(players[1]) + tappedCount(players[2]), 4);
    EXPECT_FALSE(phased->getTapped());
    EXPECT_EQ(life(players[0]), before + 3); // 1 + 1 + 1 newly tapped
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
    EXPECT_EQ(tappedCount(players[0]), 0);
    EXPECT_EQ(tappedCount(players[1]), 1); // the one tapped before stays tapped
}

TEST_F(TargetsPeekRestTest, CountZeroRemembersNothing)
{
    startGame();
    const int before = life(players[0]);
    Server_Card *spell = put(players[0], "Test Tap Count", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk); // no creatures: remembers none, gains 0
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(TargetsPeekRestTest, UntapAllRemembersOnlyWhatItUntapped)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE)->setTapped(true);
    put(players[1], "Test Bear", ZoneNames::TABLE)->setTapped(true);
    put(players[2], "Test Bear", ZoneNames::TABLE); // untapped already
    const int before = life(players[0]);
    Server_Card *spell = put(players[0], "Test Untap Count", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(tappedCount(players[0]) + tappedCount(players[1]) + tappedCount(players[2]), 0);
    EXPECT_EQ(life(players[0]), before + 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
    EXPECT_EQ(tappedCount(players[0]), 1);
    EXPECT_EQ(tappedCount(players[1]), 1);
}

TEST_F(TargetsPeekRestTest, ComputedPeekAmountShowsOnlyTheCasterAndMovesNothing)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Test Bear", ZoneNames::HAND);
    }
    const int handSize = players[0]->getZones().value(ZoneNames::HAND)->getCards().size();
    ASSERT_GT(handSize, 0);
    ASSERT_LE(handSize, 20);
    Server_Card *spell = put(players[0], "Test Peek Hand", ZoneNames::STACK);
    const QList<int> mine = library(players[0]);
    const QList<int> theirs = library(players[1]);
    const QList<int> third = library(players[2]);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().options_size(), handSize); // the computed count
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // the other two players see no card
    EXPECT_EQ(library(players[0]), mine);
    GameEventStorage done;
    Command_PromptResponse answer;
    answer.set_prompt_id(full.prompt().prompt_id());
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, done), Response::RespOk);
    EXPECT_EQ(library(players[0]), mine);
    EXPECT_EQ(library(players[1]), theirs);
    EXPECT_EQ(library(players[2]), third);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), mine);
}

TEST_F(TargetsPeekRestTest, ComputedPeekAmountOfZeroLooksAtNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Peek Bears", ZoneNames::STACK);
    const QList<int> mine = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u); // no creature: no look, no prompt
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0);
    EXPECT_EQ(library(players[0]), mine);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *again = put(players[0], "Test Peek Bears", ZoneNames::STACK);
    GameEventStorage one;
    ASSERT_EQ(resolveWith(players[0], again, one), Response::RespOk);
    EXPECT_EQ(requestOf(one).prompt().options_size(), 1); // one creature: look at one card
}

TEST_F(TargetsPeekRestTest, ComputedTargetMaxAcceptsUpToTheCountAndRefusesOneMore)
{
    startGame();
    Server_Card *mine1 = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *mine2 = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *third = put(players[2], "Test Bear", ZoneNames::TABLE);

    // Three targets with a count of two: refused, and nothing phases out.
    Server_Card *tooMany = put(players[0], "Test Phase All", ZoneNames::STACK);
    for (const Server_Card *t : {mine1, mine2, theirs}) {
        ASSERT_EQ(arrow(players[0], tooMany, t), Response::RespOk);
    }
    GameEventStorage refusedGes;
    resolveWith(players[0], tooMany, refusedGes);
    EXPECT_TRUE(refused(refusedGes));
    for (const Server_Card *t : {mine1, mine2, theirs, third}) {
        EXPECT_FALSE(t->getPhasedOut());
    }

}

TEST_F(TargetsPeekRestTest, ComputedTargetMaxAcceptsTheCountAndUndoes)
{
    startGame();
    Server_Card *mine1 = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *mine2 = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *third = put(players[2], "Test Bear", ZoneNames::TABLE);
    // Two targets (the count), one of them an opponent's: accepted, and undone as one unit.
    Server_Card *fits = put(players[0], "Test Phase All", ZoneNames::STACK);
    for (const Server_Card *t : {mine1, theirs}) {
        ASSERT_EQ(arrow(players[0], fits, t), Response::RespOk);
    }
    GameEventStorage okGes;
    ASSERT_EQ(resolveWith(players[0], fits, okGes), Response::RespOk);
    EXPECT_FALSE(refused(okGes));
    EXPECT_TRUE(mine1->getPhasedOut());
    EXPECT_TRUE(theirs->getPhasedOut());
    EXPECT_FALSE(mine2->getPhasedOut());
    EXPECT_FALSE(third->getPhasedOut());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(mine1->getPhasedOut());
    EXPECT_FALSE(theirs->getPhasedOut());
}

TEST_F(TargetsPeekRestTest, ComputedTargetMaxOfZeroTakesNoTarget)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Phase All", ZoneNames::STACK); // no creature of yours: count 0
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    resolveWith(players[0], spell, ges);
    EXPECT_TRUE(refused(ges));
    EXPECT_FALSE(theirs->getPhasedOut());
}

} // namespace
