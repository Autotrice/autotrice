/** @file t6u_choice_apis_a_test.cpp
 *  @brief Choice APIs with small extra parameters: ChooseColor's `InstantSpeed$`, GenericChoice's `FallbackAbility$`
 *         without `TempRemember$`, `Guess$` and `NumRandomChoices$`, and RollDice's result counts
 *         (`DifferentResults$`, `IgnoreLower$`, `MaxRollsResults$`, `NoteDoubles$`). Made-up cards drive the
 *         mechanics.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Returns the lowest allowed value: a one-choice prompt takes its first option.
class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

/// Hands out the queued values (clamped to the range), then the lowest value.
class SequenceRng : public RNG_Abstract
{
public:
    QList<int> values;
    unsigned int rand(int min, int max) override
    {
        const int v = values.isEmpty() ? min : values.takeFirst();
        return static_cast<unsigned int>(qBound(min, v, max));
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"rollcount",
     "Name:Test Roll Count\nManaCost:B\nTypes:Sorcery\nA:SP$ RollDice | Amount$ 3 | Sides$ 6 | DifferentResults$ True "
     "| SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ DifferentResults\n"},
    {"rollmax", "Name:Test Roll Max\nManaCost:B\nTypes:Sorcery\nA:SP$ RollDice | Amount$ 2 | Sides$ 6 | "
                "MaxRollsResults$ True | SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ "
                "MaxRolls\n"},
    {"rolldouble", "Name:Test Roll Doubles\nManaCost:B\nTypes:Sorcery\nA:SP$ RollDice | Amount$ 2 | Sides$ 6 | "
                   "NoteDoubles$ True | SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ "
                   "Doubles\n"},
    {"rollignore", "Name:Test Roll Ignore\nManaCost:B\nTypes:Sorcery\nA:SP$ RollDice | Amount$ 2 | Sides$ 6 | "
                   "IgnoreLower$ 1 | ResultSVar$ Total | SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ You "
                   "| LifeAmount$ Total\n"},
    {"fallback",
     "Name:Test Fallback\nManaCost:B\nTypes:Sorcery\nA:SP$ GenericChoice | Choices$ Pay1,Pay2 | "
     "FallbackAbility$ Fall\nSVar:Pay1:DB$ GainLife | Defined$ You | LifeAmount$ 3 | UnlessCost$ "
     "Sac<1/Permanent.nonLand> | UnlessPayer$ You\nSVar:Pay2:DB$ GainLife | Defined$ You | LifeAmount$ 4 "
     "| UnlessCost$ Discard<1/Card> | UnlessPayer$ You\nSVar:Fall:DB$ GainLife | Defined$ You | LifeAmount$ "
     "5\n"},
    {"offers", "Name:Test Offers\nManaCost:B\nTypes:Sorcery\nA:SP$ GenericChoice | Choices$ OfA,OfB,OfC | "
               "NumRandomChoices$ 2\nSVar:OfA:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ A\n"
               "SVar:OfB:DB$ GainLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ B\nSVar:OfC:DB$ GainLife | "
               "Defined$ You | LifeAmount$ 3 | SpellDescription$ C\n"},
    {"guess", "Name:Test Guess\nManaCost:B\nTypes:Sorcery\nA:SP$ GenericChoice | Defined$ Opponent | Choices$ "
              "GuessA,GuessB | Guess$ True | ShowChoice$ True\nSVar:GuessA:DB$ GainLife | Defined$ You | LifeAmount$ "
              "1 | SpellDescription$ A\nSVar:GuessB:DB$ GainLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ "
              "B\n"},
};

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Roll Count", "Test Roll Max", "Test Roll Doubles", "Test Roll Ignore",
                             "Test Fallback", "Test Offers", "Test Guess"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChoiceApisTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    SequenceRng seqRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove cardToMove;
                    cardToMove.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0),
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

// ChooseColor's InstantSpeed$ is a timing hint, not a rule the choice does.
TEST(ChoiceApisSupport, ChooseColorInstantSpeedIsATimingHint)
{
    EXPECT_TRUE(
        rules::checkAbilityLink(rules::ScriptAbility::parse(QStringLiteral("DB$ ChooseColor | InstantSpeed$ True")))
            .isEmpty());
    EXPECT_FALSE(
        rules::checkAbilityLink(rules::ScriptAbility::parse(QStringLiteral("DB$ ChooseColor | InstantSpeed$ Maybe")))
            .isEmpty());
}

// The result counts a RollDice stores for the links after it are read; a malformed flag is not.
TEST(ChoiceApisSupport, DiceResultCountsAreRead)
{
    const auto reasons = [](const char *line) {
        return rules::DiceSpec::parse(rules::ScriptAbility::parse(QString::fromLatin1(line))).reasons;
    };
    EXPECT_TRUE(reasons("SP$ RollDice | Amount$ 3 | Sides$ 6 | DifferentResults$ True").isEmpty());
    EXPECT_TRUE(reasons("SP$ RollDice | Amount$ 2 | Sides$ 6 | IgnoreLower$ 1").isEmpty());
    EXPECT_TRUE(reasons("SP$ RollDice | Amount$ 2 | Sides$ 6 | MaxRollsResults$ True").isEmpty());
    EXPECT_TRUE(reasons("SP$ RollDice | Amount$ 2 | Sides$ 6 | NoteDoubles$ True").isEmpty());
    EXPECT_FALSE(reasons("SP$ RollDice | Amount$ 2 | Sides$ 6 | IgnoreLower$ 0").isEmpty());
    EXPECT_FALSE(reasons("SP$ RollDice | Amount$ 2 | Sides$ 6 | NoteDoubles$ Maybe").isEmpty());
}

TEST_F(ChoiceApisTest, DifferentResultsCountsTheDistinctDice)
{
    startGame();
    rng = &seqRng;
    seqRng.values = {2, 2, 5};
    CAST(spell, "Test Roll Count", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 42) << "2,2,5 has two distinct results";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(ChoiceApisTest, IgnoreLowerDropsTheLowestDice)
{
    startGame();
    rng = &seqRng;
    seqRng.values = {1, 6};
    CAST(spell, "Test Roll Ignore", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 46) << "the 1 is ignored, the 6 counts";
}

TEST_F(ChoiceApisTest, MaxRollsCountsTheHighestFace)
{
    startGame();
    rng = &seqRng;
    seqRng.values = {6, 6};
    CAST(spell, "Test Roll Max", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 42) << "both dice showed the highest face";
}

TEST_F(ChoiceApisTest, NoteDoublesStoresOneWhenTheDiceMatched)
{
    startGame();
    rng = &seqRng;
    seqRng.values = {4, 4};
    CAST(spell, "Test Roll Doubles", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 41) << "doubles is stored as 1";
}

TEST_F(ChoiceApisTest, NoteDoublesStoresZeroWhenTheDiceDiffer)
{
    startGame();
    rng = &seqRng;
    seqRng.values = {4, 5};
    CAST(spell, "Test Roll Doubles", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40) << "no doubles adds nothing";
}

TEST_F(ChoiceApisTest, FallbackRunsWithoutTempRememberWhenNoChoiceCanBePaid)
{
    startGame();
    for (Server_Player *p : players) {
        while (!zone(p, ZoneNames::HAND)->getCards().isEmpty()) {
            move(p, zone(p, ZoneNames::HAND)->getCards().first(), ZoneNames::HAND, ZoneNames::GRAVE);
        }
    }
    CAST(spell, "Test Fallback", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing can be paid, so nobody is asked";
    EXPECT_EQ(players[0]->getLifeTotal(), 45) << "the fallback ran";
}

TEST_F(ChoiceApisTest, NumRandomChoicesOffersOnlyThatMany)
{
    startGame();
    rng = &seqRng;
    // The first plan draws A then B. If a re-plan drew again it would show A then C, and the answer B would be
    // refused as stale: the shown subset must be kept on the spell across plans.
    seqRng.values = {0, 0, 0, 1};
    CAST(spell, "Test Offers", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_TRUE(request.has_prompt());
    ASSERT_EQ(request.prompt().options_size(), 2) << "two of the three choices are shown";
    EXPECT_EQ(request.prompt().options(0).label(), "A");
    EXPECT_EQ(request.prompt().options(1).label(), "B");
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {1}, answered), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 42) << "the picked B ran";
}

TEST_F(ChoiceApisTest, GuessIsJustAFlagOnTheOpponentsChoice)
{
    startGame();
    CAST(spell, "Test Guess", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    GameEventStorage answered;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {1}, answered), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 42) << "the guessed branch ran";
}

} // namespace
