/** @file madness_spell_cost_test.cpp
 *  @brief B6: a card with madness discarded to pay an ability cost, or dragged from hand to graveyard, is exiled and
 * its owner is asked whether to cast it. Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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
    {"madman", "Name:Test Madman\nManaCost:3 B\nTypes:Creature Imp\nPT:2/2\nK:Madness:B\n"},
    {"plainimp", "Name:Test Plain Imp\nManaCost:3 B\nTypes:Creature Imp\nPT:2/2\n"},
    {"pit", "Name:Test Pit\nManaCost:2\nTypes:Artifact\nA:AB$ Draw | Cost$ Discard<1/Card> | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Madman", "Test Plain Imp", "Test Pit"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MadnessSpellCostTest : public ::testing::Test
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

    static int countIn(Server_Player *player, const char *z, const QString &name)
    {
        int n = 0;
        for (const Server_Card *c : zone(player, z)->getCards()) {
            n += c->getName() == name;
        }
        return n;
    }

    /// Player 0 holds exactly @p names in hand, with Test Pit on the battlefield; returns the pit.
    Server_Card *setUpPit(const QStringList &names)
    {
        while (!zone(players[0], ZoneNames::HAND)->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(zone(players[0], ZoneNames::HAND)->getCards().first()->getId());
            GameEventStorage ges;
            EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move},
                                           zone(players[0], ZoneNames::DECK), 0, 0),
                      Response::RespOk);
        }
        Server_Card *pit = put(players[0], QStringLiteral("Test Pit"));
        for (const QString &name : names) {
            put(players[0], name, ZoneNames::HAND);
        }
        return pit;
    }

    /// Activates the pit, pays with the discard of @p discard; returns the payment's response code.
    Response::ResponseCode payWithDiscard(Server_Card *pit, Server_Card *discard)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(pit->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        Server_Card *token = nullptr;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::ABILITY_ACTIVATED) {
                token =
                    zone(players[0], ZoneNames::STACK)->getCard(event.GetExtension(Event_GameLogNotice::ext).card_id());
            }
        }
        EXPECT_NE(token, nullptr);
        if (!token) {
            return Response::RespContextError;
        }
        Command_PayCost pay;
        pay.set_card_id(token->getId());
        ResponseContainer payRc(0);
        GameEventStorage payEvents;
        EXPECT_EQ(players[0]->cmdPayCost(pay, payRc, payEvents), Response::RespOk);
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        if (!pending) {
            return Response::RespContextError;
        }
        GameEventStorage answerEvents;
        const auto code =
            players[0]->answerAltCostPay(*pending, {QStringLiteral("c%1").arg(discard->getId())}, answerEvents);
        answerEvents.sendToGame(game);
        return code;
    }

    Response::ResponseCode answerPrompt(int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        if (!pending) {
            return Response::RespContextError;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        cmd.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc(0);
        const auto code = players[pending->responderId]->cmdPromptResponse(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    QString asked() const
    {
        const PendingResolve *pending = game->getPendingResolve();
        return pending && pending->madness ? pending->cardName : QString();
    }

    Response::ResponseCode drag(Server_Card *card)
    {
        Command_MoveCard cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::HAND);
        cmd.set_target_player_id(players[0]->getPlayerId());
        cmd.set_target_zone(ZoneNames::GRAVE);
        cmd.set_x(0);
        cmd.set_y(0);
        cmd.mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto code = players[0]->cmdMoveCard(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }
};

TEST_F(MadnessSpellCostTest, DiscardingAMadnessCardAsACostExilesItAndAsks)
{
    startGame();
    Server_Card *pit = setUpPit({QStringLiteral("Test Madman")});
    Server_Card *madman = zone(players[0], ZoneNames::HAND)->getCards().first();
    const int id = madman->getId();
    ASSERT_EQ(payWithDiscard(pit, madman), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::EXILE)->getCard(id), nullptr);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, QStringLiteral("Test Madman")), 0);
    EXPECT_EQ(asked(), QStringLiteral("Test Madman"));
    ASSERT_EQ(answerPrompt(1), Response::RespOk); // decline
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, QStringLiteral("Test Madman")), 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(MadnessSpellCostTest, ThePaidCostMadnessCardCanBeCast)
{
    startGame();
    Server_Card *pit = setUpPit({QStringLiteral("Test Madman")});
    Server_Card *madman = zone(players[0], ZoneNames::HAND)->getCards().first();
    ASSERT_EQ(payWithDiscard(pit, madman), Response::RespOk);
    ASSERT_EQ(asked(), QStringLiteral("Test Madman"));
    ASSERT_EQ(answerPrompt(0), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::STACK, QStringLiteral("Test Madman")), 1);
}

TEST_F(MadnessSpellCostTest, ACardWithoutMadnessStillGoesToTheGraveyardAsACost)
{
    startGame();
    Server_Card *pit = setUpPit({QStringLiteral("Test Plain Imp")});
    Server_Card *imp = zone(players[0], ZoneNames::HAND)->getCards().first();
    ASSERT_EQ(payWithDiscard(pit, imp), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, QStringLiteral("Test Plain Imp")), 1);
    EXPECT_EQ(asked(), QString());
}

TEST_F(MadnessSpellCostTest, UndoingThePaymentReturnsTheWaitingCardToHand)
{
    startGame();
    Server_Card *pit = setUpPit({QStringLiteral("Test Madman")});
    Server_Card *madman = zone(players[0], ZoneNames::HAND)->getCards().first();
    const int id = madman->getId();
    ASSERT_EQ(payWithDiscard(pit, madman), Response::RespOk);
    ASSERT_EQ(asked(), QStringLiteral("Test Madman"));
    Command_UndoMana undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoMana(undo, rc, ges), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(id), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCard(id), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(id), nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(MadnessSpellCostTest, DraggingAMadnessCardFromHandToGraveyardIsADiscard)
{
    startGame();
    setUpPit({QStringLiteral("Test Madman")});
    Server_Card *madman = zone(players[0], ZoneNames::HAND)->getCards().first();
    const int id = madman->getId();
    ASSERT_EQ(drag(madman), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::EXILE)->getCard(id), nullptr);
    EXPECT_EQ(asked(), QStringLiteral("Test Madman"));
    ASSERT_EQ(answerPrompt(0), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::STACK, QStringLiteral("Test Madman")), 1);
}

TEST_F(MadnessSpellCostTest, DraggingACardWithoutMadnessIsAnOrdinaryMove)
{
    startGame();
    setUpPit({QStringLiteral("Test Plain Imp")});
    Server_Card *imp = zone(players[0], ZoneNames::HAND)->getCards().first();
    ASSERT_EQ(drag(imp), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, QStringLiteral("Test Plain Imp")), 1);
    EXPECT_EQ(asked(), QString());
}

TEST_F(MadnessSpellCostTest, WithAutomationOffADragIsAnOrdinaryMove)
{
    startGame(false, false);
    setUpPit({QStringLiteral("Test Madman")});
    Server_Card *madman = zone(players[0], ZoneNames::HAND)->getCards().first();
    ASSERT_EQ(drag(madman), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, QStringLiteral("Test Madman")), 1);
    EXPECT_EQ(asked(), QString());
}

} // namespace
