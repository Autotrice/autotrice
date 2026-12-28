/** @file t8_187_chooseevenodd_handler_test.cpp
 *  @brief ChooseEvenOdd: the caster picks odd or even, and the later links of the same resolve read the pick as
 *         `cmcChosenEvenOdd` (a mass exile, a mass destroy). The choice alone changes nothing, so it has no undo of
 *         its own; the link reading it undoes as one unit. An unreadable mana value refuses instead of guessing.
 *         Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// Referenced by the server_remote library; this standalone test defines it and points it at its own RNG.
RNG_Abstract *rng = nullptr;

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
    {"one", "Name:Test One\nManaCost:1\nTypes:Creature\nPT:1/1\n"},
    {"two", "Name:Test Two\nManaCost:2\nTypes:Creature\nPT:2/2\n"},
    {"three", "Name:Test Three\nManaCost:3\nTypes:Creature\nPT:3/3\n"},
    {"four", "Name:Test Four\nManaCost:4\nTypes:Creature\nPT:4/4\n"},
    // Mana value 0 is even, like a token's (a token has no mana cost).
    {"zero", "Name:Test Zero\nManaCost:0\nTypes:Creature\nPT:0/1\n"},
    {"exile", "Name:Test Exile\nManaCost:2\nTypes:Sorcery\n"
              "A:SP$ ChooseEvenOdd | SubAbility$ DBNext\n"
              "SVar:DBNext:DB$ ChangeZoneAll | ChangeType$ Creature.cmcChosenEvenOdd | Origin$ Battlefield | "
              "Destination$ Exile\n"},
    {"exileyous", "Name:Test Exile You\nManaCost:2\nTypes:Sorcery\n"
                  "A:SP$ ChooseEvenOdd | Defined$ You | SubAbility$ DBNext\n"
                  "SVar:DBNext:DB$ ChangeZoneAll | ChangeType$ Creature.cmcChosenEvenOdd | Origin$ Battlefield | "
                  "Destination$ Exile\n"},
    {"exileplayer", "Name:Test Exile Player\nManaCost:2\nTypes:Sorcery\n"
                    "A:SP$ ChooseEvenOdd | Defined$ Player | SubAbility$ DBNext\n"
                    "SVar:DBNext:DB$ ChangeZoneAll | ChangeType$ Creature.cmcChosenEvenOdd | Origin$ Battlefield | "
                    "Destination$ Exile\n"},
    {"wipe", "Name:Test Wipe\nManaCost:2\nTypes:Sorcery\n"
             "A:SP$ ChooseEvenOdd | SubAbility$ DBNext\n"
             "SVar:DBNext:DB$ DestroyAll | ValidCards$ Creature.cmcChosenEvenOdd\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Exile", "Test Exile You", "Test Exile Player", "Test Wipe", "Test Mystery"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 8; ++i) {
        for (const char *name : {"Test One", "Test Two", "Test Three", "Test Four", "Test Zero"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ChooseEvenOddTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to @p zone and returns it. A zone that already holds
    /// cards (the stack) may put the newcomer anywhere in its list, so it is found as the card not there before.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                const QList<Server_Card *> before = to->getCards();
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
                ADD_FAILURE() << "no new " << name.toStdString();
                return nullptr;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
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

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    /// Answers the open prompt with the option labelled @p label (Odd or Even).
    Response::ResponseCode choose(const QString &label, GameEventStorage &ges)
    {
        int option = -1;
        if (game->getPendingResolve()) {
            const auto &options = game->getPendingResolve()->spec.options;
            for (int i = 0; i < options.size(); ++i) {
                if (options[i].label == label) {
                    option = i;
                }
            }
        }
        EXPECT_GE(option, 0) << label.toStdString();
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(static_cast<unsigned>(option));
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    /// Resolves @p spell and answers its one prompt with @p label.
    void resolveChoosing(Server_Card *spell, const QString &label)
    {
        GameEventStorage asked;
        ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk) << refusalOf(asked).toStdString();
        ASSERT_NE(pendingId(), 0u) << "odd or even is asked for";
        ASSERT_NE(game->getPendingResolve(), nullptr);
        EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode);
        GameEventStorage ges;
        ASSERT_EQ(choose(label, ges), Response::RespOk) << refusalOf(ges).toStdString();
        ASSERT_EQ(pendingId(), 0u);
    }
};

TEST_F(ChooseEvenOddTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // No Defined$, Defined$ You: the caster picks. Another player picking stays manual.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ ChooseEvenOdd | SubAbility$ DBNext")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ ChooseEvenOdd | Defined$ You | SubAbility$ DBNext")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("AB$ ChooseEvenOdd | Defined$ Player | SubAbility$ DBNext"))
                    .contains("param:ChooseEvenOdd.Defined"));
}

TEST_F(ChooseEvenOddTest, OddExilesOddManaValuesEverywhereAndUndoes)
{
    startGame();
    for (int i = 0; i < 2; ++i) {
        put(players[i], "Test One", ZoneNames::TABLE);
        put(players[i], "Test Two", ZoneNames::TABLE);
        put(players[i], "Test Three", ZoneNames::TABLE);
    }
    Server_Card *spell = put(players[0], "Test Exile", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Odd"));
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::EXILE, "Test One"), 1) << i;
        EXPECT_EQ(count(players[i], ZoneNames::EXILE, "Test Three"), 1) << i;
        EXPECT_EQ(count(players[i], ZoneNames::TABLE, "Test Two"), 1) << i << "the even one stays";
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::TABLE, "Test One"), 1) << i;
        EXPECT_EQ(count(players[i], ZoneNames::TABLE, "Test Three"), 1) << i;
        EXPECT_EQ(count(players[i], ZoneNames::EXILE, "Test One"), 0) << i;
    }
}

TEST_F(ChooseEvenOddTest, EvenExilesEvenManaValuesAndZeroCountsAsEven)
{
    startGame();
    put(players[0], "Test One", ZoneNames::TABLE);
    put(players[0], "Test Two", ZoneNames::TABLE);
    put(players[0], "Test Zero", ZoneNames::TABLE);
    put(players[1], "Test Four", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Exile You", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Even"));
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Two"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Zero"), 1) << "mana value 0 is even";
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test One"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Four"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Two"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Zero"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Four"), 1);
}

TEST_F(ChooseEvenOddTest, ADestroyAllReadsTheChoiceAndUndoes)
{
    startGame();
    put(players[1], "Test One", ZoneNames::TABLE);
    put(players[1], "Test Two", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Wipe", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Odd"));
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test One"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Two"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test One"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test One"), 0);
}

TEST_F(ChooseEvenOddTest, AnUnknownManaValueRefusesAndNothingMoves)
{
    startGame();
    put(players[1], "Test One", ZoneNames::TABLE);
    put(players[1], "Test Mystery", ZoneNames::TABLE); // no script: its mana value is unknown
    Server_Card *spell = put(players[0], "Test Exile", ZoneNames::STACK);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk) << refusalOf(asked).toStdString();
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage answer;
    EXPECT_NE(choose("Odd", answer), Response::RespOk);
    EXPECT_FALSE(refusalOf(answer).isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test One"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Mystery"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test One"), 0);
}

TEST_F(ChooseEvenOddTest, AnotherPlayerChoosingStaysManual)
{
    startGame();
    put(players[1], "Test One", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Exile Player", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(pendingId(), 0u) << "nothing is asked";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test One"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Exile Player"), 1) << "the spell stays for a manual resolve";
}

} // namespace
