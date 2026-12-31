/** @file train_t8_530_echo_test.cpp
 *  @brief K:Echo expands to an upkeep trigger gated on cameUnderControlSinceLastUpkeep: sacrifice unless the echo cost
 * is paid (KW-ECHO). Scripts are made-up cards in Forge syntax plus real cards when FORGE_CARDSFOLDER is set.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server code's RNG entry point (a standard test defines it here).
RNG_Abstract *rng = nullptr;

namespace
{
// The `RNG_Abstract *rng` global this test sets comes from the shared movecard test library.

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
    {"patrol", "Name:Test Goblin Patrol\nManaCost:2 R\nTypes:Creature Goblin\nPT:2/2\nK:Echo:R\n"},
    {"imp",
     "Name:Test Deepcavern Imp\nManaCost:2 B\nTypes:Creature Imp\nPT:2/2\nK:Echo:Discard<1/Card>:Discard a card.\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Goblin Patrol", "Test Deepcavern Imp"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EchoTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        passAsJudge(command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode
    stackArrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    static int countIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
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

    /// Puts @p name on the battlefield outside any command.
    Server_Card *put(Server_Player *player, const QString &name)
    {
        return place(player, name, ZoneNames::TABLE);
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

    /// Passes the turn round the table back to player 0 and moves to their upkeep.
    void toNextUpkeepOfPlayerZero()
    {
        for (int i = 0; i < 3; ++i) {
            ASSERT_EQ(nextTurnCmd(players[game->getActivePlayer()]), Response::RespOk);
        }
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
        ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    }

    /// Moves @p card from @p from's battlefield to @p to's, as a player dragging it (a control change).
    Response::ResponseCode stealCmd(Server_Player *from, Server_Player *to, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(from, command);
    }

    void floatMana(Server_Player *player, QChar letter, int amount)
    {
        const int id = ManaTapper::counterIdFor(player, letter);
        ASSERT_GE(id, 0);
        EXPECT_TRUE(player->getCounters().value(id)->setCount(amount));
    }

    int pool(Server_Player *player, QChar letter)
    {
        return player->getCounters().value(ManaTapper::counterIdFor(player, letter))->getCount();
    }

    /// Answers the pending UnlessPay prompt: option 0 pays, 1 declines.
    void answer(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        ASSERT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
        EXPECT_EQ(pending->responderId, player->getPlayerId());
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc2(0);
        ASSERT_EQ(player->cmdPromptResponse(response, rc2, ges), Response::RespOk);
        ges.sendToGame(game);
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
};

TEST(EchoParse, ExpandsToAnUpkeepTriggerWithTheEchoCostNotTheManaCost)
{
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral(
        "Name:X\nManaCost:2 R R\nTypes:Creature Goblin\nPT:2/2\nK:Echo:R\nK:Echo:Discard<1/Card>:Discard a card.\n"));
    ASSERT_EQ(script.faces.size(), 1);
    const rules::CardFace &face = script.faces[0];
    ASSERT_EQ(face.triggers.size(), 2);
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Phase")), QStringLiteral("Upkeep"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("ValidPlayer")), QStringLiteral("You"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("IsPresent")),
              QStringLiteral("Card.Self+cameUnderControlSinceLastUpkeep"));
    const rules::ScriptAbility pay =
        rules::ScriptAbility::parse(face.svars.value(face.triggers[0].param(QStringLiteral("Execute"))));
    EXPECT_EQ(pay.api, QStringLiteral("Sacrifice"));
    EXPECT_EQ(pay.param(QStringLiteral("UnlessCost")), QStringLiteral("R"));
    EXPECT_EQ(pay.param(QStringLiteral("UnlessPayer")), QStringLiteral("You"));
    const rules::ScriptAbility second =
        rules::ScriptAbility::parse(face.svars.value(face.triggers[1].param(QStringLiteral("Execute"))));
    EXPECT_EQ(second.param(QStringLiteral("UnlessCost")), QStringLiteral("Discard<1/Card>"))
        << "the description is stripped";

    const rules::FaceSupport support = rules::checkSupport(face);
    ASSERT_EQ(support.keywordLines.size(), 2);
    EXPECT_TRUE(support.keywordLines[0].parsed);
    EXPECT_TRUE(support.keywordLines[1].parsed);
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.reasons.isEmpty())
            << ability.source.toStdString() << ": " << ability.reasons.join(",").toStdString();
    }
}

TEST(EchoParse, EchoXIsNotExpandedAndStaysManual)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:X\nManaCost:2 R R\nTypes:Creature\nPT:2/2\nK:Echo:X\n"));
    const rules::CardFace &face = script.faces[0];
    // X is a bare word the cost reader refuses: the line is not trusted as automated.
    const rules::FaceSupport support = rules::checkSupport(face);
    bool allClean = support.keywordLines.size() == 1 && support.keywordLines[0].parsed;
    for (const rules::AbilitySupport &ability : support.abilities) {
        allClean = allClean && ability.reasons.isEmpty();
    }
    EXPECT_FALSE(allClean);
}

TEST(EchoParse, TheSelectorWordIsReadAndAnUnknownFactIsNeverNo)
{
    using rules::CardFacts;
    const rules::ValidSelector selector =
        rules::ValidSelector::parse(QStringLiteral("Card.Self+cameUnderControlSinceLastUpkeep"));
    ASSERT_TRUE(selector.isSupported());
    CardFacts facts;
    facts.isSource = true;
    EXPECT_EQ(selector.matches(facts), rules::Match::Unknown) << "no stamp: offer it manually";
    facts.cameUnderControlKnown = true;
    EXPECT_EQ(selector.matches(facts), rules::Match::No);
    facts.cameUnderControlSinceUpkeep = true;
    EXPECT_EQ(selector.matches(facts), rules::Match::Yes);
}

TEST_F(EchoTest, EnteredOnYourTurnOwesEchoAtTheNextUpkeepOnly)
{
    startGame();
    Server_Card *patrol = put(players[0], "Test Goblin Patrol");
    ASSERT_NE(patrol, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, patrol)) << "nothing happens before the offer resolves";
    floatMana(players[0], 'R', 3);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(players[0], 0);
    EXPECT_EQ(pool(players[0], 'R'), 2) << "the echo cost {R}, not the mana cost {2}{R}";
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, patrol));

    toNextUpkeepOfPlayerZero();
    EXPECT_EQ(offers(players[0]).size(), 0) << "the upkeep after asks nothing";
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, patrol));
}

TEST_F(EchoTest, DecliningSacrificesAndUndoBringsItBack)
{
    startGame();
    Server_Card *patrol = put(players[0], "Test Goblin Patrol");
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    floatMana(players[0], 'R', 3);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    answer(players[0], 1);
    EXPECT_FALSE(inZone(players[0], ZoneNames::TABLE, patrol));
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, "Test Goblin Patrol"), 1);
    EXPECT_EQ(pool(players[0], 'R'), 3) << "declining spends nothing";

    undoResolve(players[0]);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Test Goblin Patrol"), 1);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the offer is back";
}

TEST_F(EchoTest, PayingThenUndoReturnsTheMana)
{
    startGame();
    Server_Card *patrol = put(players[0], "Test Goblin Patrol");
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    floatMana(players[0], 'R', 3);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    answer(players[0], 0);
    ASSERT_EQ(pool(players[0], 'R'), 2);
    undoResolve(players[0]);
    EXPECT_EQ(pool(players[0], 'R'), 3);
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, patrol));
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(EchoTest, EnteredOnAnOpponentsTurnStillOwesEchoAtYourNextUpkeep)
{
    // The case summoning sickness gets wrong: on player 0's upkeep it is already "controlled since turn start".
    startGame();
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    Server_Card *patrol = put(players[0], "Test Goblin Patrol");
    ASSERT_NE(patrol, nullptr);
    ASSERT_EQ(nextTurnCmd(players[1]), Response::RespOk);
    ASSERT_EQ(nextTurnCmd(players[2]), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
    floatMana(players[0], 'R', 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    answer(players[0], 0);
    EXPECT_EQ(pool(players[0], 'R'), 0);
    toNextUpkeepOfPlayerZero();
    EXPECT_EQ(offers(players[0]).size(), 0);
}

TEST_F(EchoTest, EnteredBeforeALaterUpkeepOwesNothingAtAnEarlierOne)
{
    // It entered during the upkeep itself (after the offers were made): no echo that turn, echo at the next one.
    startGame();
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    Server_Card *patrol = put(players[0], "Test Goblin Patrol");
    ASSERT_NE(patrol, nullptr);
    EXPECT_EQ(offers(players[0]).size(), 0);
    toNextUpkeepOfPlayerZero();
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(EchoTest, AStolenPermanentOwesEchoToItsNewController)
{
    startGame();
    Server_Card *patrol = put(players[0], "Test Goblin Patrol");
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    floatMana(players[0], 'R', 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    answer(players[0], 0);
    ASSERT_EQ(stealCmd(players[0], players[1], patrol), Response::RespOk);
    ASSERT_EQ(countIn(players[1], ZoneNames::TABLE, "Test Goblin Patrol"), 1);
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    ASSERT_EQ(phaseCmd(players[1], 1), Response::RespOk);
    EXPECT_EQ(offers(players[1]).size(), 1) << "the new controller owes echo";
    EXPECT_EQ(offers(players[0]).size(), 0);
}

TEST_F(EchoTest, DiscardIsThePayment)
{
    startGame();
    Server_Card *imp = put(players[0], "Test Deepcavern Imp");
    ASSERT_NE(place(players[0], "Forest", ZoneNames::HAND), nullptr);
    ASSERT_NE(imp, nullptr);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_GT(handBefore, 0);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(players[0], 0);
    // A discard of a chosen card may ask which one.
    for (int guard = 0; guard < 3 && game->getPendingResolve(); ++guard) {
        Command_PromptResponse response;
        response.set_prompt_id(game->getPendingResolve()->promptId);
        response.add_option(0);
        GameEventStorage ges;
        ResponseContainer rc2(0);
        ASSERT_EQ(players[0]->cmdPromptResponse(response, rc2, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, imp));
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore - 1);
}
} // namespace
