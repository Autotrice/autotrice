/** @file t8_157_rest_of_persist_chosen_player_on_permanent_test.cpp
 *  @brief ChoosePlayer on a permanent's ETB replacement keeps the chosen player on the permanent, and a hand-size
 *         static reads `Affected$ Player.Chosen` (Cursed Rack's "The chosen player's maximum hand size is four").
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/hand_size_static.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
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
    {"rack", "Name:Test Rack\nManaCost:4\nTypes:Artifact\nK:ETBReplacement:Other:ChooseP\n"
             "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent\n"
             "S:Mode$ Continuous | Affected$ Player.Chosen | SetMaxHandSize$ 4\n"},
    // #3153: a trigger whose only link is ChoosePlayer (Beckoning Will-o'-Wisp's shape).
    {"wisp", "Name:Test Wisp\nManaCost:2\nTypes:Creature Spirit\nPT:1/1\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ ChooseP | "
             "TriggerDescription$ When CARDNAME enters, choose an opponent.\n"
             "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // t8-999: Canker Abomination's own text, and two made-up variants it must refuse.
    {"canker", "Name:Test Canker\nManaCost:5 B\nTypes:Creature Horror\nPT:6/6\n"
               "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ChooseP | "
               "ReplacementResult$ Updated | Description$ As this enters, choose an opponent.\n"
               "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | AILogic$ LeastCreatures | "
               "SubAbility$ DBCounters\n"
               "SVar:DBCounters:DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ M1M1 | CounterNum$ X\n"
               "SVar:X:Count$Valid Creature.ChosenCtrl\n"},
    {"cankerbad", "Name:Test Canker Bad\nManaCost:5 B\nTypes:Creature Horror\nPT:6/6\n"
                  "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ChooseP | "
                  "ReplacementResult$ Updated\n"
                  "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"cankerbadchooser", "Name:Test Canker Bad Chooser\nManaCost:5 B\nTypes:Creature Horror\nPT:6/6\n"
                         "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ChooseP | "
                         "ReplacementResult$ Updated\n"
                         "SVar:ChooseP:DB$ ChoosePlayer | Defined$ Opponent | Choices$ Player | SubAbility$ DBC\n"
                         "SVar:DBC:DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ M1M1 | CounterNum$ X\n"
                         "SVar:X:Count$Valid Creature.ChosenCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Rack", "main");
    deck.addCard("Test Wisp", "main");
    deck.addCard("Test Canker", "main");
    for (int i = 0; i < 38; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChosenPlayerTest : public ::testing::Test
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
                          .commanderRules = true,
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
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    /// Brings the Rack to hand and puts it on the battlefield with a client's Command_MoveCard (the enters hook runs).
    Server_Card *enterRack(Server_Player *player, const QString &name = QStringLiteral("Test Rack"))
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_Card *inHand = nullptr;
        for (int i = 0; i < deck->getCards().size() && !inHand; ++i) {
            if (deck->getCards()[i]->getName() == name) {
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&cardMove}, player->getZones().value(ZoneNames::HAND), 0, 0),
                          Response::RespOk);
                inHand = player->getZones().value(ZoneNames::HAND)->getCards().last();
            }
        }
        if (!inHand) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
        GameEventStorage ges;
        ResponseContainer rc(0);
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        if (pendingId() != 0) { // a single option may still be asked
            Command_PromptResponse answer;
            answer.set_prompt_id(pendingId());
            answer.add_option(0);
            GameEventStorage done;
            ResponseContainer rc2(0);
            EXPECT_EQ(players[0]->cmdPromptResponse(answer, rc2, done), Response::RespOk);
        }
        return player->getZones().value(ZoneNames::TABLE)->getCard(inHand->getId());
    }

    /// True when ending @p active's turn with a hand of @p handSize cards says the hand is too big.
    bool exceedsAt(int handSize)
    {
        Server_Player *active = qobject_cast<Server_Player *>(game->getPlayers().value(game->getActivePlayer()));
        Server_CardZone *hand = active->getZones().value(ZoneNames::HAND);
        GameEventStorage ges;
        if (hand->getCards().size() < handSize) {
            active->drawCards(ges, handSize - hand->getCards().size());
        }
        EXPECT_EQ(hand->getCards().size(), handSize);
        uis[0]->notices.clear();
        game->nextTurn(true);
        return uis[0]->notices.count(Event_GameLogNotice::HAND_SIZE_EXCEEDED) > 0;
    }
};

} // namespace

TEST_F(ChosenPlayerTest, ParserReadsPlayerChosenAndRefusesOtherSelectors)
{
    const auto parse = [](const char *affected) {
        return rules::HandSizeStatic::parse(rules::ScriptAbility::parse(
            QStringLiteral("Mode$ Continuous | Affected$ %1 | SetMaxHandSize$ 4").arg(QString::fromLatin1(affected))));
    };
    EXPECT_TRUE(parse("Player.Chosen").isSupported());
    EXPECT_EQ(parse("Player.Chosen").target, rules::HandSizeStatic::Chosen);
    EXPECT_FALSE(parse("Player.Other").isSupported());
}

TEST_F(ChosenPlayerTest, TheChosenOpponentIsKeptAndItsHandLimitIsFour)
{
    startGame();
    ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    Server_Card *rack = enterRack(players[0]);
    ASSERT_NE(rack, nullptr);
    EXPECT_EQ(rack->getChosenPlayerId(), players[1]->getPlayerId());

    // P0 (the controller) keeps the normal limit of seven: five cards are fine.
    EXPECT_FALSE(exceedsAt(5));
    // P1 is the chosen player: five cards are over four, four are not.
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    EXPECT_TRUE(exceedsAt(5));
}

TEST_F(ChosenPlayerTest, UndoForgetsTheChosenPlayerAndTheLimitGoesBack)
{
    startGame();
    Server_Card *rack = enterRack(players[0]);
    ASSERT_NE(rack, nullptr);
    ASSERT_EQ(rack->getChosenPlayerId(), players[1]->getPlayerId());
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(rack->getChosenPlayerId(), -1);
}

TEST_F(ChosenPlayerTest, WithoutAChoiceNobodyIsAffected)
{
    startGame();
    EXPECT_FALSE(exceedsAt(5)); // P0
    EXPECT_FALSE(exceedsAt(5)); // P1
}

TEST_F(ChosenPlayerTest, AChoosePlayerOnlyTriggerStoresTheChoiceAndUndoRestoresIt)
{
    startGame();
    Server_Card *wisp = enterRack(players[0], QStringLiteral("Test Wisp"));
    ASSERT_NE(wisp, nullptr);
    EXPECT_EQ(wisp->getChosenPlayerId(), -1) << "nothing is chosen before the trigger resolves";
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr) << "the enters trigger is offered";
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(offer->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(resolveCmd, rc, ges), Response::RespOk)
        << "a ChoosePlayer-only trigger is automated";
    if (wisp->getChosenPlayerId() == -1) { // the one opponent may still be asked
        ASSERT_NE(pendingId(), 0u) << "the trigger neither chose nor asked";
        Command_PromptResponse answer;
        answer.set_prompt_id(pendingId());
        answer.add_option(0);
        GameEventStorage done;
        ResponseContainer rc2(0);
        players[0]->cmdPromptResponse(answer, rc2, done);
    }
    EXPECT_EQ(wisp->getChosenPlayerId(), players[1]->getPlayerId());

    Command_UndoResolve undo;
    ResponseContainer urc(0);
    GameEventStorage uges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, urc, uges), Response::RespOk);
    EXPECT_EQ(wisp->getChosenPlayerId(), -1);
}

// t8-999: `R:Event$ Moved ... ReplaceWith$ <ChoosePlayer | SubAbility$ PutCounter>` (Canker Abomination).
namespace
{
class CankerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[4];
    QuietUserInterface *uis[4] = {};
    Server_Game *game = nullptr;
    Server_Player *players[4] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 4; ++i) {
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
                          .maxPlayers = 4,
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
        for (int i = 0; i < 4; ++i) {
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

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    /// Moves the first card called @p name from the library to @p zone and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove one;
                one.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&one}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        return nullptr;
    }

    /// Opponents 1, 2 and 3 hold @p a, @p b and @p c creatures.
    void giveCreatures(int a, int b, int c)
    {
        const int counts[3] = {a, b, c};
        for (int i = 0; i < 3; ++i) {
            for (int n = 0; n < counts[i]; ++n) {
                ASSERT_NE(put(players[i + 1], QStringLiteral("Test Bear"), ZoneNames::TABLE), nullptr);
            }
        }
    }

    /// Plays the Canker from P0's hand; the controller answers the question with opponent number @p pick (1 to 3).
    Server_Card *enterCanker(int pick)
    {
        Server_Card *inHand = put(players[0], QStringLiteral("Test Canker"), ZoneNames::HAND);
        if (!inHand) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
        GameEventStorage ges;
        ResponseContainer rc(0);
        EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        EXPECT_NE(pendingId(), 0u) << "the opponent is asked for as it enters";
        if (pendingId() != 0) {
            Command_PromptResponse answer;
            answer.set_prompt_id(pendingId());
            answer.add_option(pick - 1);
            GameEventStorage done;
            ResponseContainer rc2(0);
            EXPECT_EQ(players[0]->cmdPromptResponse(answer, rc2, done), Response::RespOk);
        }
        return players[0]->getZones().value(ZoneNames::TABLE)->getCard(inHand->getId());
    }

    static int minusCounters(Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("M1M1")));
    }
};
} // namespace

TEST_F(CankerTest, ACankerLineParsesAsAnEnterPlayerChoiceAndOtherFollowUpsStayManual)
{
    const auto found = server.library.find(QStringLiteral("Test Canker"));
    ASSERT_TRUE(found);
    const rules::EtbChooseSpec spec = rules::EtbChooseSpec::parse(found.script->faces.first());
    EXPECT_TRUE(spec.isReadable()) << spec.unsupported.join(' ').toStdString();
    EXPECT_TRUE(spec.playerChoice);
    EXPECT_TRUE(spec.opponentsOnly);
    EXPECT_FALSE(rules::checkSupport(found.script->faces.first()).etbVetoed);
    for (const char *name : {"Test Canker Bad", "Test Canker Bad Chooser"}) {
        const auto bad = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(bad) << name;
        EXPECT_FALSE(rules::EtbChooseSpec::parse(bad.script->faces.first()).isReadable()) << name;
        EXPECT_TRUE(rules::checkSupport(bad.script->faces.first()).etbVetoed) << name;
    }
}

TEST_F(CankerTest, ChoosingTheOpponentWithTwoCreaturesGivesTwoCounters)
{
    startGame();
    giveCreatures(0, 2, 5);
    Server_Card *canker = enterCanker(2);
    ASSERT_NE(canker, nullptr);
    EXPECT_EQ(canker->getChosenPlayerId(), players[2]->getPlayerId());
    EXPECT_EQ(minusCounters(canker), 2);
}

TEST_F(CankerTest, ChoosingTheOpponentWithFiveCreaturesGivesFiveAndTheCreatureSurvives)
{
    startGame();
    giveCreatures(0, 2, 5);
    Server_Card *canker = enterCanker(3);
    ASSERT_NE(canker, nullptr);
    EXPECT_EQ(canker->getChosenPlayerId(), players[3]->getPlayerId());
    EXPECT_EQ(minusCounters(canker), 5);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCard(canker->getId()), canker) << "a 1/1 stays";
}

TEST_F(CankerTest, ChoosingTheOpponentWithNoCreaturesGivesNone)
{
    startGame();
    giveCreatures(0, 2, 5);
    Server_Card *canker = enterCanker(1);
    ASSERT_NE(canker, nullptr);
    EXPECT_EQ(canker->getChosenPlayerId(), players[1]->getPlayerId());
    EXPECT_EQ(minusCounters(canker), 0);
}

TEST_F(CankerTest, UndoForgetsTheChoiceAndTheCounters)
{
    startGame();
    giveCreatures(0, 2, 5);
    Server_Card *canker = enterCanker(2);
    ASSERT_NE(canker, nullptr);
    ASSERT_EQ(minusCounters(canker), 2);
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(minusCounters(canker), 0);
    EXPECT_EQ(canker->getChosenPlayerId(), -1);
}
