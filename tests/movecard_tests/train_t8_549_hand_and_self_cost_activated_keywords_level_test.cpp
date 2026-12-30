/** @file train_t8_549_hand_and_self_cost_activated_keywords_level_test.cpp
 *  @brief Level up, Transmute, Transfigure and Reinforce expand into activated abilities (KW-HAND-SELF-COST). Made-up
 *         scripts in Forge syntax.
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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/zone_names.h>

// The server code's RNG entry point. Grouped movecard tests share movecard_rng.cpp; a standard test defines it here.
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
    {"student",
     "Name:Test Student\nManaCost:W\nTypes:Creature Human Knight\nPT:1/1\nK:Level up:W\n"
     "S:Mode$ Continuous | AffectedDefined$ Self | SetPower$ 3 | SetToughness$ 3 | AddKeyword$ First Strike | "
     "IsPresent$ Card.Self+counters_GE2_LEVEL+counters_LE6_LEVEL | Description$ LEVEL 2-6 3/3 First strike\n"},
    {"swell", "Name:Test Swell\nManaCost:3 W W\nTypes:Instant\n"
              "A:SP$ PumpAll | ValidCards$ Creature.YouCtrl | NumAtt$ +2 | NumDef$ +2\nK:Reinforce:X:X W W\n"},
    {"krushok", "Name:Test Krushok\nManaCost:2 G\nTypes:Creature Beast\nPT:2/2\nK:Reinforce:2:2 W\n"},
    {"dimir", "Name:Test Dimir\nManaCost:3 B\nTypes:Creature Skeleton\nPT:2/3\nK:Transmute:1 B B\n"},
    {"flesh", "Name:Test Flesh\nManaCost:2 B B\nTypes:Creature Horror\nPT:3/3\nK:Transfigure:1 B B\n"},
    {"four", "Name:Test Four Drop\nManaCost:3 R\nTypes:Creature Goblin\nPT:2/2\n"},
    {"two", "Name:Test Two Drop\nManaCost:1 R\nTypes:Creature Goblin\nPT:1/1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Student", "Test Swell", "Test Krushok", "Test Dimir", "Test Flesh", "Test Four Drop",
                             "Test Two Drop", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class HandCostTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves @p card to @p toZone with a client's Command_MoveCard, as the server sees a played card.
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

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i); // hidden zones address a card by position
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode activateCmd(Server_Player *player, Server_Card *card, int abilityIndex)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_ability_index(abilityIndex);
        cmd->set_pay_cost(true);
        return send(player, command);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    Response::ResponseCode phaseCmd(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        return send(player, command);
    }

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    /// Passes the turn round the table back to player 0 and moves to their upkeep. Each pass halts at the next
    /// upkeep where a phase trigger is due (even another player's, where ValidPlayer$ You offers nothing), so three
    /// passes from a just-resolved upkeep land on player 0's next one.
    void toNextUpkeepOfPlayerZero()
    {
        for (int i = 0; i < 3; ++i) {
            ASSERT_EQ(nextTurnCmd(players[game->getActivePlayer()]), Response::RespOk);
        }
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
        ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    }

    static int countersOf(const Server_Card *card, const char *type)
    {
        const int id = card ? card->counterIdForType(QString::fromLatin1(type)) : -1;
        return id >= 0 ? card->getCounter(id) : 0;
    }

    void undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    static bool inZone(Server_Player *player, const char *zoneName, const Server_Card *card)
    {
        return zone(player, zoneName)->getCards().contains(const_cast<Server_Card *>(card));
    }

    static Server_Card *find(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *c : zone(player, zoneName)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    /// Resolves the one offered trigger whose source is @p card (the upkeep trigger or its sacrifice).
    Response::ResponseCode resolveOfferOf(Server_Player *player, const Server_Card *card, bool decline = false)
    {
        for (Server_Card *offer : offers(player)) {
            if (!card || offer->getOfferedTriggerSource() == card) {
                const Response::ResponseCode code = resolveCmd(player, offer);
                answerPrompts(player, decline);
                return code;
            }
        }
        ADD_FAILURE() << "no offer from the card";
        return Response::RespContextError;
    }

    /// Answers every question the resolution asks with its first option (yes, then the first candidate), or declines
    /// the first when @p decline.
    void answerPrompts(Server_Player *player, bool decline = false)
    {
        for (int guard = 0; game->getPendingResolve() && guard < 10; ++guard) {
            Command_PromptResponse cmd;
            cmd.set_prompt_id(game->getPendingResolve()->promptId);
            if (guard == 0 && decline) {
                cmd.add_option(1); // "No" to the optional exile
            } else {
                cmd.add_option(0);
            }
            ResponseContainer response(0);
            GameEventStorage ges;
            const auto code = player->cmdPromptResponse(cmd, response, ges);
            EXPECT_EQ(code, Response::RespOk);
            ges.sendToGame(game);
        }
    }

    /// Moves the first card called @p name from the library to @p to (hand, battlefield or graveyard).
    Server_Card *take(Server_Player *player, const QString &name, const char *to)
    {
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size(); ++i) {
            if (deck[i]->getName() == name) {
                const int id = deck[i]->getId();
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove}, zone(player, to), 0, 0),
                          Response::RespOk);
                return zone(player, to)->getCard(id);
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void addPool(const char *counter, int n)
    {
        for (Server_Counter *c : players[0]->getCounters()) {
            if (c->getName() == QString::fromLatin1(counter)) {
                (void)c->setCount(c->getCount() + n);
            }
        }
    }

    int poolOf(const char *counter)
    {
        for (Server_Counter *c : players[0]->getCounters()) {
            if (c->getName() == QString::fromLatin1(counter)) {
                return c->getCount();
            }
        }
        return -1;
    }

    Response::ResponseCode activate(Server_Card *card, const char *zoneName, int x = 0, int index = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_zone(zoneName);
        cmd->set_ability_index(index);
        cmd->set_pay_cost(true);
        cmd->set_x(x);
        return send(players[0], command);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    Response::ResponseCode arrow(Server_Card *from, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(from->getId());
        cmd->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(target->getZone()->getName().toStdString());
        cmd->set_target_card_id(target->getId());
        return send(players[0], command);
    }

    void mainPhase()
    {
        ASSERT_EQ(phaseCmd(players[0], 3), Response::RespOk);
    }
};

} // namespace

static void expectKeywordSupported(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(text));
    ASSERT_EQ(script.faces.size(), 1);
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines[0].parsed) << support.keywordLines[0].reasons.join(",").toStdString();
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.reasons.isEmpty())
            << ability.source.toStdString() << ": " << ability.reasons.join(",").toStdString();
    }
}

TEST(HandCostParse, EachKeywordExpandsToASupportedAbility)
{
    expectKeywordSupported(kScripts[0][1]);
    expectKeywordSupported(kScripts[1][1]);
    expectKeywordSupported(kScripts[2][1]);
    expectKeywordSupported(kScripts[3][1]);
    expectKeywordSupported(kScripts[4][1]);
}

TEST(HandCostParse, AnOddCostIsNotExpandedAndStaysManual)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:X\nTypes:Creature\nPT:1/1\nK:Reinforce:Y:1 W\nK:Level up:PayLife<2> | X\n"));
    EXPECT_TRUE(script.faces[0].abilities.isEmpty());
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    ASSERT_EQ(support.keywordLines.size(), 2);
    EXPECT_FALSE(support.keywordLines[0].parsed);
    EXPECT_FALSE(support.keywordLines[1].parsed);
}

TEST(HandCostParse, ASecondLineOfTheSameFamilyIsNotReportedAsAutomated)
{
    for (const char *lines : {"K:Transmute:1 B B\nK:Transmute:2 U U\n", "K:Transfigure:1 B\nK:Transfigure:2 U\n",
                              "K:Reinforce:X:1 W\nK:Reinforce:X:2 W\n"}) {
        const rules::CardScript script =
            rules::CardScript::parse(QStringLiteral("Name:X\nTypes:Creature\nPT:1/1\n") + QString::fromLatin1(lines));
        EXPECT_EQ(script.faces[0].abilities.size(), 1) << lines;
        const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
        ASSERT_EQ(support.keywordLines.size(), 2) << lines;
        EXPECT_FALSE(support.keywordLines[0].parsed) << lines;
        EXPECT_FALSE(support.keywordLines[1].parsed) << lines;
    }
}

TEST_F(HandCostTest, LevelUpPutsALevelCounterAtSorcerySpeed)
{
    startGame();
    Server_Card *student = put(players[0], QStringLiteral("Test Student"));
    ASSERT_NE(student, nullptr);
    mainPhase();
    for (int level = 1; level <= 2; ++level) {
        addPool("w", 1);
        ASSERT_EQ(activate(student, ZoneNames::TABLE), Response::RespOk);
        ASSERT_NE(stackTop(), nullptr);
        ASSERT_EQ(resolveCmd(players[0], stackTop()), Response::RespOk);
        EXPECT_EQ(countersOf(student, "LEVEL"), level);
    }
    EXPECT_EQ(poolOf("w"), 0);
    undoResolve(players[0]);
    EXPECT_EQ(countersOf(student, "LEVEL"), 1);
}

TEST_F(HandCostTest, ReinforceXDiscardsFromHandAndPutsXCounters)
{
    startGame();
    Server_Card *swell = take(players[0], QStringLiteral("Test Swell"), ZoneNames::HAND);
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_NE(swell, nullptr);
    ASSERT_NE(bear, nullptr);
    const int id = swell->getId();
    addPool("w", 4);
    ASSERT_EQ(activate(swell, ZoneNames::HAND, 2, 1), Response::RespOk);
    EXPECT_EQ(poolOf("w"), 0); // X + WW
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(id), nullptr);
    Server_Card *token = stackTop();
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(token, bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], token), Response::RespOk);
    EXPECT_EQ(countersOf(bear, "+1/+1"), 2);
}

TEST_F(HandCostTest, ReinforceWithANumberPutsThatMany)
{
    startGame();
    Server_Card *krushok = take(players[0], QStringLiteral("Test Krushok"), ZoneNames::HAND);
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    addPool("w", 1);
    addPool("g", 2);
    ASSERT_EQ(activate(krushok, ZoneNames::HAND), Response::RespOk);
    Server_Card *token = stackTop();
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(token, bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], token), Response::RespOk);
    EXPECT_EQ(countersOf(bear, "+1/+1"), 2);
}

TEST_F(HandCostTest, TransmuteFindsAMatchingManaValueOnly)
{
    startGame();
    Server_Card *dimir = take(players[0], QStringLiteral("Test Dimir"), ZoneNames::HAND);
    mainPhase();
    addPool("b", 3);
    ASSERT_EQ(activate(dimir, ZoneNames::HAND), Response::RespOk);
    Server_Card *token = stackTop();
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(resolveCmd(players[0], token), Response::RespOk);
    answerPrompts(players[0]);
    const QList<Server_Card *> hand = zone(players[0], ZoneNames::HAND)->getCards();
    EXPECT_TRUE(find(players[0], ZoneNames::HAND, QStringLiteral("Test Four Drop")) ||
                find(players[0], ZoneNames::HAND, QStringLiteral("Test Flesh")));
    EXPECT_EQ(find(players[0], ZoneNames::HAND, QStringLiteral("Test Two Drop")), nullptr);
    EXPECT_NE(find(players[0], ZoneNames::GRAVE, QStringLiteral("Test Dimir")), nullptr);
}

TEST_F(HandCostTest, TransmuteWithNoMatchFindsNothing)
{
    startGame();
    Server_Card *dimir = take(players[0], QStringLiteral("Test Dimir"), ZoneNames::HAND);
    take(players[0], QStringLiteral("Test Four Drop"), ZoneNames::GRAVE);
    take(players[0], QStringLiteral("Test Flesh"), ZoneNames::GRAVE);
    mainPhase();
    addPool("b", 3);
    ASSERT_EQ(activate(dimir, ZoneNames::HAND), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], stackTop()), Response::RespOk);
    answerPrompts(players[0]);
    EXPECT_EQ(find(players[0], ZoneNames::HAND, QStringLiteral("Test Two Drop")), nullptr);
}

TEST_F(HandCostTest, TransfigureSacrificesAndFetchesAMatchingCreature)
{
    startGame();
    Server_Card *flesh = put(players[0], QStringLiteral("Test Flesh"));
    ASSERT_NE(flesh, nullptr);
    const int id = flesh->getId();
    mainPhase();
    addPool("b", 3);
    ASSERT_EQ(activate(flesh, ZoneNames::TABLE), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(id), nullptr);
    ASSERT_NE(stackTop(), nullptr);
    ASSERT_EQ(resolveCmd(players[0], stackTop()), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "no search prompt";
    answerPrompts(players[0]);
    // Test Dimir and Test Four Drop are the other mana value 4 creatures in the library.
    EXPECT_TRUE(find(players[0], ZoneNames::TABLE, QStringLiteral("Test Four Drop")) ||
                find(players[0], ZoneNames::TABLE, QStringLiteral("Test Dimir")));
    EXPECT_EQ(find(players[0], ZoneNames::TABLE, QStringLiteral("Test Two Drop")), nullptr);
    EXPECT_EQ(find(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), nullptr);
}
