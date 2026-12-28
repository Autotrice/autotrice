/** @file t8_pregame_keep_state_test.cpp
 *  @brief Pregame keep state: no game action runs until every player has kept, then opening hands and the starting
 *         player are fixed and opening-hand effects are asked from the starting player.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_keep_hand.pb.h>
#include <libcockatrice/protocol/pb/command_mulligan.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_player_properties_changed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// Standalone test: provides the rng the server library references.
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
            seenEvents.append(event);
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    QList<GameEvent> seenEvents;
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
    {"leyline", "Name:Test Leyline\nManaCost:2 W W\nTypes:Enchantment\nK:MayEffectFromOpeningHand:FromHand\n"
                "SVar:FromHand:DB$ ChangeZone | Defined$ Self | Origin$ Hand | Destination$ Battlefield | "
                "SpellDescription$ Begin the game with it on the battlefield.\n"},
    {"gemstone",
     "Name:Test Gemstone\nManaCost:\nTypes:Land\nK:MayEffectFromOpeningHand:FromOpeningHand:!PlayFirst\n"
     "SVar:FromOpeningHand:DB$ ChangeZone | Defined$ Self | Origin$ Hand | Destination$ Battlefield | "
     "SubAbility$ LuckCounter\n"
     "SVar:LuckCounter:DB$ PutCounter | CounterType$ LUCK | CounterNum$ 1 | Defined$ Self | SubAbility$ ExileFromHand\n"
     "SVar:ExileFromHand:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | "
     "Mandatory$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Leyline", "main");
    deck.addCard("Test Gemstone", "main");
    deck.addCard("Test Bear", "main");
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PregameKeepStateTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[4];
    QuietUserInterface *uis[4] = {};
    Server_Game *game = nullptr;
    Server_Player *players[4] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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

    void startGame(int seats = 2)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = seats,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = true,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        for (int i = 0; i < seats; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        if (seats == 2) {
            game->addPlayer(uis[2], rc, GameRoleInfo{.isJudge = false, .isSpectator = true}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < seats; ++i) {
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the deck to the hand outside any command (a draw).
    Server_Card *toHand(Server_Player *player, const QString &name)
    {
        for (Server_Card *c : zone(player, ZoneNames::HAND)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
            CardToMove cm;
            cm.set_card_id(index);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cm}, zone(player, ZoneNames::HAND), 0, 0),
                      Response::RespOk);
            for (Server_Card *c : zone(player, ZoneNames::HAND)->getCards()) {
                if (!before.contains(c)) {
                    return c;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves @p name from @p player's hand back into their library, if present. Test setup only.
    bool removeFromHand(Server_Player *player, const QString &name)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (Server_Card *card : hand->getCards()) {
            if (card->getName() != name) {
                continue;
            }
            CardToMove cm;
            cm.set_card_id(card->getId());
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, hand, {&cm}, deck, 0, 0), Response::RespOk);
            return true;
        }
        return false;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode keep(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_KeepHand::ext);
        return send(player, command);
    }

    Response::ResponseCode draw(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode moveToBottom(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::HAND);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::DECK);
        move->set_x(-1);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode answer(Server_Player *p, const QList<quint32> &options)
    {
        const PendingResolve *open = game->getPendingResolve();
        EXPECT_NE(open, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(open ? open->promptId : 0);
        for (const quint32 option : options) {
            cmd->add_option(option);
        }
        return send(p, command);
    }
};

TEST_F(PregameKeepStateTest, DrawBeforeTheFirstStepChangeIsNotAnOpeningHandCard)
{
    startGame();
    ASSERT_EQ(keep(players[0]), Response::RespOk);
    ASSERT_EQ(keep(players[1]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no opening hand had a Leyline";

    // The hands were fixed at the keeps; a card drawn before the first step change is not in the opening hand.
    ASSERT_NE(toHand(players[0], "Test Leyline"), nullptr);
    GameCommand phase;
    phase.MutableExtension(Command_SetActivePhase::ext)->set_phase(1);
    ASSERT_EQ(send(players[0], phase), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1) << "the Leyline stayed in hand";
}

TEST_F(PregameKeepStateTest, FirstTurnPassStillAsksTheStartingPlayerFirstAndGemstoneOnlyForOthers)
{
    startGame();
    const int first = game->getActivePlayer();
    const int second = 1 - first;
    const int firstId = players[first]->getPlayerId();
    const int secondId = players[second]->getPlayerId();
    ASSERT_NE(toHand(players[first], "Test Leyline"), nullptr);
    ASSERT_NE(toHand(players[first], "Test Gemstone"), nullptr);
    ASSERT_NE(toHand(players[first], "Test Bear"), nullptr);
    ASSERT_NE(toHand(players[second], "Test Gemstone"), nullptr);
    ASSERT_NE(toHand(players[second], "Test Bear"), nullptr);

    ASSERT_EQ(keep(players[first]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "not everyone has kept";
    ASSERT_EQ(keep(players[second]), Response::RespOk);
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_EQ(open->responderId, firstId) << "the starting player is asked first";
    ASSERT_EQ(open->spec.options.size(), 1) << "the starting player is not offered Gemstone Caverns";
    EXPECT_EQ(open->spec.options.first().label, QString("Test Leyline"));

    // First turn pass moves activePlayer to the second player, but the fixed starting player still comes first and
    // the Gemstone offer still compares against the fixed starting player.
    GameCommand pass;
    pass.MutableExtension(Command_NextTurn::ext);
    ASSERT_EQ(send(players[first], pass), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), secondId);
    EXPECT_EQ(open->responderId, firstId);

    ASSERT_EQ(answer(players[first], {}), Response::RespOk);
    open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_EQ(open->responderId, secondId);
    ASSERT_EQ(open->spec.options.size(), 1);
    EXPECT_EQ(open->spec.options.first().label, QString("Test Gemstone"));
    ASSERT_EQ(answer(players[second], {0}), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the Gemstone asks which card to exile";
    ASSERT_EQ(answer(players[second], {0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[second], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[second], ZoneNames::TABLE)->getCards().first()->getName(), QString("Test Gemstone"));
    EXPECT_EQ(zone(players[first], ZoneNames::TABLE)->getCards().size(), 0);
}

TEST_F(PregameKeepStateTest, MulliganAfterAnotherPlayerKeptAsksAboutTheNewHand)
{
    startGame();
    const int first = game->getActivePlayer();
    const int second = 1 - first;
    ASSERT_EQ(keep(players[first]), Response::RespOk);

    // The second player has not kept yet, so a mulligan is still allowed.
    GameCommand mulligan;
    mulligan.MutableExtension(Command_Mulligan::ext)->set_number(1);
    ASSERT_EQ(send(players[second], mulligan), Response::RespOk);
    EXPECT_EQ(zone(players[second], ZoneNames::HAND)->getCards().size(), 1);

    ASSERT_NE(toHand(players[second], "Test Leyline"), nullptr);
    ASSERT_EQ(keep(players[second]), Response::RespOk);
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_EQ(open->responderId, players[second]->getPlayerId());
    ASSERT_EQ(open->spec.options.size(), 1);
    EXPECT_EQ(open->spec.options.first().label, QString("Test Leyline"));

    // Once a player has kept, or once everyone has kept, another mulligan is refused.
    GameCommand afterKeep;
    afterKeep.MutableExtension(Command_Mulligan::ext)->set_number(1);
    EXPECT_EQ(send(players[first], afterKeep), Response::RespFunctionNotAllowed);
    EXPECT_EQ(send(players[second], afterKeep), Response::RespFunctionNotAllowed);
}

TEST_F(PregameKeepStateTest, OpeningHandDrawIsAcceptedWithoutKeepingAndEffectsStillAskedAfterKeep)
{
    startGame();
    const int first = game->getActivePlayer();
    const int second = 1 - first;
    const int firstId = players[first]->getPlayerId();

    // Released web clients draw their opening hand with Command_DrawCards 7 from an empty hand.
    ASSERT_EQ(draw(players[first], 7), Response::RespOk);
    EXPECT_EQ(zone(players[first], ZoneNames::HAND)->getCards().size(), 7);
    EXPECT_FALSE(game->hasKeptOpeningHand(firstId));
    EXPECT_FALSE(game->isPregameComplete());
    EXPECT_EQ(game->getPendingResolve(), nullptr);

    bool hasLeyline = false;
    for (const Server_Card *card : zone(players[first], ZoneNames::HAND)->getCards()) {
        hasLeyline = hasLeyline || card->getName() == QStringLiteral("Test Leyline");
    }
    if (!hasLeyline) {
        ASSERT_NE(toHand(players[first], "Test Leyline"), nullptr);
    }

    // A real keep still asks the opening-hand effects from the hand drawn before the keep.
    ASSERT_EQ(keep(players[first]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "not everyone has kept";
    ASSERT_EQ(keep(players[second]), Response::RespOk);
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_EQ(open->responderId, firstId);
    bool offeredLeyline = false;
    for (const PromptOption &option : open->spec.options) {
        offeredLeyline = offeredLeyline || option.label == QStringLiteral("Test Leyline");
    }
    EXPECT_TRUE(offeredLeyline);
}

TEST_F(PregameKeepStateTest, MulliganThenMoveToBottomIsAcceptedWithoutKeeping)
{
    startGame();
    const int first = game->getActivePlayer();
    const int second = 1 - first;
    const int firstId = players[first]->getPlayerId();

    GameCommand mulligan;
    mulligan.MutableExtension(Command_Mulligan::ext)->set_number(7);
    ASSERT_EQ(send(players[first], mulligan), Response::RespOk);
    EXPECT_FALSE(game->hasKeptOpeningHand(firstId));
    EXPECT_FALSE(game->isPregameComplete());

    bool hasLeyline = false;
    for (const Server_Card *card : zone(players[first], ZoneNames::HAND)->getCards()) {
        hasLeyline = hasLeyline || card->getName() == QStringLiteral("Test Leyline");
    }
    if (!hasLeyline) {
        ASSERT_NE(toHand(players[first], "Test Leyline"), nullptr);
    }
    Server_Card *bottom = nullptr;
    for (Server_Card *card : zone(players[first], ZoneNames::HAND)->getCards()) {
        if (card->getName() != QStringLiteral("Test Leyline")) {
            bottom = card;
            break;
        }
    }
    ASSERT_NE(bottom, nullptr);
    const int handBefore = zone(players[first], ZoneNames::HAND)->getCards().size();
    const int deckBefore = zone(players[first], ZoneNames::DECK)->getCards().size();
    ASSERT_EQ(moveToBottom(players[first], bottom), Response::RespOk);
    EXPECT_EQ(zone(players[first], ZoneNames::HAND)->getCards().size(), handBefore - 1);
    EXPECT_EQ(zone(players[first], ZoneNames::DECK)->getCards().size(), deckBefore + 1);
    EXPECT_FALSE(game->hasKeptOpeningHand(firstId));
    EXPECT_FALSE(game->isPregameComplete());

    ASSERT_EQ(keep(players[first]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(keep(players[second]), Response::RespOk);
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_EQ(open->responderId, firstId);
    bool offeredLeyline = false;
    for (const PromptOption &option : open->spec.options) {
        offeredLeyline = offeredLeyline || option.label == QStringLiteral("Test Leyline");
    }
    EXPECT_TRUE(offeredLeyline);
}

TEST_F(PregameKeepStateTest, FirstOtherActionRecordsKeepAndIsCarriedOut)
{
    startGame();
    const int first = game->getActivePlayer();
    const int second = 1 - first;
    const int firstId = players[first]->getPlayerId();
    const int secondId = players[second]->getPlayerId();

    // A released client that never sends Command_KeepHand keeps by its first other action, and that action runs.
    GameCommand phase;
    phase.MutableExtension(Command_SetActivePhase::ext)->set_phase(1);
    ASSERT_EQ(send(players[first], phase), Response::RespOk);
    EXPECT_TRUE(game->hasKeptOpeningHand(firstId));
    EXPECT_FALSE(game->hasKeptOpeningHand(secondId)); // the other player still has not kept or acted
    EXPECT_TRUE(game->isPregameComplete());           // the step change fixed the hands and starting player
    EXPECT_EQ(game->getActivePhase(), 1);
    EXPECT_EQ(game->getStartingPlayer(), firstId);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no opening-hand cards in either hand";

    // A kept player can keep acting before the others act.
    GameCommand phaseTwo;
    phaseTwo.MutableExtension(Command_SetActivePhase::ext)->set_phase(2);
    ASSERT_EQ(send(players[first], phaseTwo), Response::RespOk);
    EXPECT_GE(game->getActivePhase(), 2);
    EXPECT_EQ(game->getPendingResolve(), nullptr);

    // The other player's first other action also keeps and runs.
    ASSERT_EQ(draw(players[second], 1), Response::RespOk);
    EXPECT_TRUE(game->hasKeptOpeningHand(secondId));
    EXPECT_EQ(zone(players[second], ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_EQ(game->getStartingPlayer(), firstId);
    EXPECT_EQ(game->getActivePlayer(), firstId);
}

TEST_F(PregameKeepStateTest, FirstTurnPassAsFirstActionStillFixesTheStartingPlayer)
{
    startGame();
    const int first = game->getActivePlayer();
    const int second = 1 - first;
    const int firstId = players[first]->getPlayerId();
    ASSERT_NE(toHand(players[first], "Test Leyline"), nullptr);
    ASSERT_NE(toHand(players[second], "Test Leyline"), nullptr);

    // First other action: keeps and passes the turn before the other player acts. The turn pass fixes the other
    // player's hand too, so the opening-hand question comes now, not turns later; that player has not individually
    // kept yet and can still mulligan.
    GameCommand pass;
    pass.MutableExtension(Command_NextTurn::ext);
    ASSERT_EQ(send(players[first], pass), Response::RespOk);
    EXPECT_TRUE(game->hasKeptOpeningHand(firstId));
    EXPECT_FALSE(game->hasKeptOpeningHand(players[second]->getPlayerId()));
    EXPECT_TRUE(game->isPregameComplete());
    EXPECT_EQ(game->getActivePlayer(), players[second]->getPlayerId());
    EXPECT_EQ(game->getStartingPlayer(), firstId) << "the first turn's player stays the starting player";
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_EQ(open->responderId, firstId) << "offers start with the fixed starting player, not activePlayer";
}

TEST_F(PregameKeepStateTest, LegacyClientsOpeningHandQuestionComesAtFirstStepChange)
{
    startGame();
    const int first = game->getActivePlayer();
    const int second = 1 - first;
    const int firstId = players[first]->getPlayerId();
    const int secondId = players[second]->getPlayerId();

    // Both released clients draw seven. Only the second player holds a Leyline (and no Gemstone), the first holds none.
    ASSERT_EQ(draw(players[first], 7), Response::RespOk);
    ASSERT_EQ(draw(players[second], 7), Response::RespOk);
    removeFromHand(players[first], "Test Leyline");
    removeFromHand(players[second], "Test Gemstone");
    ASSERT_NE(toHand(players[second], "Test Leyline"), nullptr);
    EXPECT_FALSE(game->hasKeptOpeningHand(firstId));
    EXPECT_FALSE(game->hasKeptOpeningHand(secondId));
    EXPECT_EQ(game->getPendingResolve(), nullptr);

    // The first step change fixes both hands and asks the second player now, though the second has not yet kept.
    GameCommand phase;
    phase.MutableExtension(Command_SetActivePhase::ext)->set_phase(1);
    ASSERT_EQ(send(players[first], phase), Response::RespOk);
    EXPECT_TRUE(game->hasKeptOpeningHand(firstId));
    EXPECT_FALSE(game->hasKeptOpeningHand(secondId));
    EXPECT_TRUE(game->isPregameComplete());
    EXPECT_EQ(game->getStartingPlayer(), firstId);
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_EQ(open->responderId, secondId);
    ASSERT_EQ(open->spec.options.size(), 1);
    EXPECT_EQ(open->spec.options.first().label, QStringLiteral("Test Leyline"));

    // A card drawn after the hand was fixed is not added to the question.
    ASSERT_NE(toHand(players[second], "Test Gemstone"), nullptr);
    EXPECT_EQ(open->spec.options.size(), 1);
}

TEST_F(PregameKeepStateTest, MulliganAfterAnotherPlayersStepChangeReplacesTheQuestion)
{
    startGame();
    const int first = game->getActivePlayer();
    const int second = 1 - first;
    const int secondId = players[second]->getPlayerId();
    ASSERT_EQ(draw(players[first], 7), Response::RespOk);
    ASSERT_EQ(draw(players[second], 7), Response::RespOk);
    removeFromHand(players[first], "Test Leyline");
    removeFromHand(players[first], "Test Gemstone");
    removeFromHand(players[second], "Test Gemstone");
    ASSERT_NE(toHand(players[second], "Test Leyline"), nullptr);

    GameCommand phase;
    phase.MutableExtension(Command_SetActivePhase::ext)->set_phase(1);
    ASSERT_EQ(send(players[first], phase), Response::RespOk);
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_EQ(open->responderId, secondId);
    ASSERT_EQ(open->spec.options.size(), 1);
    EXPECT_EQ(open->spec.options.first().label, QStringLiteral("Test Leyline"));

    // The second player has not individually kept yet, so a mulligan after the step change is allowed and replaces
    // their open question with one for the new hand.
    GameCommand mulligan;
    mulligan.MutableExtension(Command_Mulligan::ext)->set_number(7);
    ASSERT_EQ(send(players[second], mulligan), Response::RespOk);
    EXPECT_FALSE(game->hasKeptOpeningHand(secondId));
    QStringList expected;
    for (const Server_Card *card : zone(players[second], ZoneNames::HAND)->getCards()) {
        if (card->getName() == QStringLiteral("Test Leyline") || card->getName() == QStringLiteral("Test Gemstone")) {
            expected.append(card->getName());
        }
    }
    expected.sort();
    open = game->getPendingResolve();
    if (expected.isEmpty()) {
        EXPECT_EQ(open, nullptr) << "the old hand's question was removed";
    } else {
        ASSERT_NE(open, nullptr) << "the new hand's question is asked";
        EXPECT_EQ(open->responderId, secondId);
        QStringList offered;
        for (const PromptOption &option : open->spec.options) {
            offered.append(option.label);
        }
        offered.sort();
        EXPECT_EQ(offered, expected);
    }

    // A second mulligan is still allowed until that player keeps or takes their first other action.
    ASSERT_EQ(send(players[second], mulligan), Response::RespOk);
    ASSERT_EQ(keep(players[second]), Response::RespOk);
    EXPECT_EQ(send(players[second], mulligan), Response::RespFunctionNotAllowed);
}

TEST_F(PregameKeepStateTest, KeptHandSnapshotExcludesCardsDrawnLater)
{
    startGame();
    const int first = game->getActivePlayer();
    const int second = 1 - first;
    const int firstId = players[first]->getPlayerId();

    ASSERT_EQ(draw(players[first], 7), Response::RespOk);
    removeFromHand(players[first], "Test Gemstone");
    ASSERT_NE(toHand(players[first], "Test Leyline"), nullptr);
    ASSERT_EQ(keep(players[first]), Response::RespOk);
    // Drawn after the keep, while waiting for the other player: not an opening-hand card.
    ASSERT_NE(toHand(players[first], "Test Gemstone"), nullptr);
    ASSERT_EQ(keep(players[second]), Response::RespOk);

    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_EQ(open->responderId, firstId);
    ASSERT_EQ(open->spec.options.size(), 1) << "only the Leyline held when the hand was kept";
    EXPECT_EQ(open->spec.options.first().label, QStringLiteral("Test Leyline"));
}

TEST_F(PregameKeepStateTest, FourLegacyClientsDrawAndKeepWithoutStallingTheKeptPlayer)
{
    startGame(4);
    const int first = game->getActivePlayer();
    const int firstId = players[first]->getPlayerId();
    ASSERT_EQ(first, 0);

    // All four legacy clients draw their opening hand through Command_DrawCards 7.
    for (int seat = 0; seat < 4; ++seat) {
        ASSERT_EQ(draw(players[seat], 7), Response::RespOk);
        EXPECT_EQ(zone(players[seat], ZoneNames::HAND)->getCards().size(), 7);
        EXPECT_FALSE(game->hasKeptOpeningHand(players[seat]->getPlayerId()));
    }
    EXPECT_FALSE(game->isPregameComplete());

    // Only the second seat keeps a Leyline in hand, so opening-hand effects are asked after the last keep.
    for (int seat = 0; seat < 4; ++seat) {
        Server_CardZone *hand = zone(players[seat], ZoneNames::HAND);
        for (Server_Card *card : hand->getCards()) {
            if (seat != 1 && card->getName() == QStringLiteral("Test Leyline")) {
                CardToMove move;
                move.set_card_id(card->getId());
                GameEventStorage ges;
                ASSERT_EQ(players[seat]->moveCard(ges, hand, {&move}, zone(players[seat], ZoneNames::DECK), 0, 0),
                          Response::RespOk);
                break;
            }
        }
    }
    ASSERT_NE(toHand(players[1], "Test Leyline"), nullptr);

    // A's first action (the first step change) keeps and runs; it also fixes the hands and asks opening-hand effects
    // for the other legacy clients, though only A has individually kept so far.
    GameCommand phase;
    phase.MutableExtension(Command_SetActivePhase::ext)->set_phase(1);
    ASSERT_EQ(send(players[0], phase), Response::RespOk);
    EXPECT_TRUE(game->hasKeptOpeningHand(firstId));
    for (int seat = 1; seat < 4; ++seat) {
        EXPECT_FALSE(game->hasKeptOpeningHand(players[seat]->getPlayerId())) << "seat " << seat;
    }
    EXPECT_TRUE(game->isPregameComplete());
    EXPECT_EQ(game->getStartingPlayer(), firstId);
    EXPECT_EQ(game->getActivePhase(), 1);
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_EQ(open->responderId, players[1]->getPlayerId());
    bool offeredLeyline = false;
    for (const PromptOption &option : open->spec.options) {
        offeredLeyline = offeredLeyline || option.label == QStringLiteral("Test Leyline");
    }
    EXPECT_TRUE(offeredLeyline);

    // A's second action (playing a land) still runs before B/C/D act.
    Server_Card *land = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        if (card->getName() == QStringLiteral("Forest")) {
            land = card;
            break;
        }
    }
    if (!land) {
        land = toHand(players[0], "Forest");
    }
    ASSERT_NE(land, nullptr);
    GameCommand play;
    auto *move = play.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(firstId);
    move->set_start_zone(ZoneNames::HAND);
    move->set_target_player_id(firstId);
    move->set_target_zone(ZoneNames::TABLE);
    move->set_x(0);
    move->set_y(0);
    move->mutable_cards_to_move()->add_card()->set_card_id(land->getId());
    ASSERT_EQ(send(players[0], play), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().first()->getName(), QStringLiteral("Forest"));
    // B/C/D never acted: their keep came from the first step change and the opening-hand question is still waiting.
    EXPECT_EQ(game->getPendingResolve(), open);
}

TEST_F(PregameKeepStateTest, KeepStatusIsVisibleInPlayerPropertiesAndEvents)
{
    startGame();
    const int first = game->getActivePlayer();
    const int second = 1 - first;
    const int firstId = players[first]->getPlayerId();
    ServerInfo_PlayerProperties props;

    players[first]->getProperties(props, false);
    EXPECT_FALSE(props.kept_opening_hand());
    players[second]->getProperties(props, false);
    EXPECT_FALSE(props.kept_opening_hand());
    for (auto *ui : uis) {
        ui->seenEvents.clear();
    }

    ASSERT_EQ(keep(players[first]), Response::RespOk);
    players[first]->getProperties(props, false);
    EXPECT_TRUE(props.kept_opening_hand());
    players[second]->getProperties(props, false);
    EXPECT_FALSE(props.kept_opening_hand());
    EXPECT_FALSE(game->isPregameComplete());

    int keptEvents = 0;
    for (auto *ui : uis) {
        for (const GameEvent &event : ui->seenEvents) {
            if (!event.HasExtension(Event_PlayerPropertiesChanged::ext)) {
                continue;
            }
            const ServerInfo_PlayerProperties &changed =
                event.GetExtension(Event_PlayerPropertiesChanged::ext).player_properties();
            if (changed.has_kept_opening_hand() && changed.kept_opening_hand()) {
                ++keptEvents;
                EXPECT_EQ(event.player_id(), firstId);
            }
        }
    }
    EXPECT_GT(keptEvents, 0) << "the keep is broadcast as a player property change";

    ASSERT_EQ(keep(players[second]), Response::RespOk);
    players[second]->getProperties(props, false);
    EXPECT_TRUE(props.kept_opening_hand());
    EXPECT_TRUE(game->isPregameComplete());
}

} // namespace
